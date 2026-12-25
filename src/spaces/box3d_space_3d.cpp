#include "box3d_space_3d.hpp"

#include "../joints/box3d_joint_impl_3d.hpp"
#include "../misc/box3d_globals.hpp"
#include "../misc/box3d_material.hpp"
#include "../misc/box3d_shape_proxy.hpp"
#include "../misc/type_conversions.hpp"
#include "../objects/box3d_area_impl_3d.hpp"
#include "../objects/box3d_body_impl_3d.hpp"
#include "../objects/box3d_physics_direct_body_state_3d.hpp"
#include "../objects/box3d_shaped_object_impl_3d.hpp"
#include "../servers/box3d_physics_server_3d.hpp"
#include "box3d_physics_direct_space_state_3d.hpp"

#include <box3d/box3d.h>

#include <limits>

namespace {
bool sensor_detects_shape(b3ShapeId p_sensor, b3ShapeId p_visitor, void* p_context) {
	const auto* area = static_cast<Box3DAreaImpl3D*>(static_cast<Box3DShapedObjectImpl3D*>(b3Shape_GetUserData(p_sensor)));
	const auto* other = static_cast<Box3DShapedObjectImpl3D*>(b3Shape_GetUserData(p_visitor));
	return area->detects(*other);
}

bool collect_concave_shape(b3ShapeId p_shape_id, void* p_context) {
	const b3ShapeType type = b3Shape_GetType(p_shape_id);
	if (!b3Shape_IsSensor(p_shape_id) && (type == b3_meshShape || type == b3_heightShape)) {
		static_cast<LocalVector<b3ShapeId>*>(p_context)->push_back(p_shape_id);
	}
	return true;
}
} // namespace

Box3DSpace3D::Box3DSpace3D() {
	b3WorldDef def = b3DefaultWorldDef();
	def.frictionCallback = box3d_mix_friction;
	def.restitutionCallback = box3d_mix_restitution;
	// With no task callbacks set, any count above 1 engages Box3D's internal scheduler.
	def.workerCount = box3d_worker_count();
	box3d_apply_world_settings(def);
	sub_step_count = box3d_sub_step_count();
	world_id = b3CreateWorld(&def);
	b3World_SetCustomFilterCallback(world_id, &sensor_detects_shape, nullptr);

	direct_state = memnew(Box3DPhysicsDirectSpaceState3D);
	direct_state->set_space(this);
}

Box3DSpace3D::~Box3DSpace3D() {
	// RIDs may outlive their space. Detach fixtures/joints before destroying its world.
	for (Box3DBodyImpl3D* body : bodies) {
		body->set_space(nullptr);
	}
	for (Box3DAreaImpl3D* area : areas) {
		area->set_space(nullptr);
	}
	if (direct_state != nullptr) {
		memdelete(direct_state);
		direct_state = nullptr;
	}
	if (B3_IS_NON_NULL(world_id)) {
		b3DestroyWorld(world_id);
		world_id = b3_nullWorldId;
	}
}

b3BodyId Box3DSpace3D::get_world_anchor_body() {
	if (B3_IS_NULL(world_anchor_body)) {
		const b3BodyDef def = b3DefaultBodyDef();
		world_anchor_body = b3CreateBody(world_id, &def);
	}
	return world_anchor_body;
}

double Box3DSpace3D::get_param(PhysicsServer3D::SpaceParameter p_param) const {
	switch (p_param) {
		case PhysicsServer3D::SPACE_PARAM_CONTACT_RECYCLE_RADIUS:
			return b3World_GetContactRecycleDistance(world_id);
		case PhysicsServer3D::SPACE_PARAM_CONTACT_MAX_SEPARATION:
			return 0.0;
		case PhysicsServer3D::SPACE_PARAM_CONTACT_MAX_ALLOWED_PENETRATION:
			return 0.0;
		case PhysicsServer3D::SPACE_PARAM_CONTACT_DEFAULT_BIAS:
			return 0.0;
		case PhysicsServer3D::SPACE_PARAM_BODY_LINEAR_VELOCITY_SLEEP_THRESHOLD:
			return 0.05;
		case PhysicsServer3D::SPACE_PARAM_BODY_ANGULAR_VELOCITY_SLEEP_THRESHOLD:
			return 0.05;
		case PhysicsServer3D::SPACE_PARAM_BODY_TIME_TO_SLEEP:
			return 0.5;
		case PhysicsServer3D::SPACE_PARAM_SOLVER_ITERATIONS:
			return sub_step_count;
		default:
			return 0.0;
	}
}

void Box3DSpace3D::set_param(PhysicsServer3D::SpaceParameter p_param, double p_value) {
	switch (p_param) {
		case PhysicsServer3D::SPACE_PARAM_CONTACT_RECYCLE_RADIUS:
			b3World_SetContactRecycleDistance(world_id, (float)p_value);
			break;
		case PhysicsServer3D::SPACE_PARAM_SOLVER_ITERATIONS:
			sub_step_count = MAX((int)p_value, 1);
			break;
		default:
			// No direct Box3D equivalent for the remaining space parameters.
			break;
	}
}

void Box3DSpace3D::set_default_area(Box3DAreaImpl3D* p_area) {
	default_area = p_area;
}

void Box3DSpace3D::set_hinge_motor_impulse(b3JointId p_joint, float p_impulse) {
	hinge_motor_limits[b3StoreJointId(p_joint)].impulse = p_impulse;
}

void Box3DSpace3D::_update_hinge_motor_limits(float p_step) {
	if (p_step <= 0.0f || !Math::is_finite(p_step)) {
		return;
	}
	const double inverse_step = 1.0 / (double)p_step;
	for (auto it = hinge_motor_limits.begin(); it != hinge_motor_limits.end();) {
		const auto current = it;
		++it;
		const b3JointId joint = b3LoadJointId(current->key);
		if (!b3Joint_IsValid(joint)) {
			hinge_motor_limits.remove(current);
			continue;
		}
		HingeMotorLimit& limit = current->value;
		// The substeps share one Godot-tick impulse budget, using the actual scaled step.
		const float torque = (float)MIN((double)limit.impulse * inverse_step, (double)std::numeric_limits<float>::max());
		if (torque != limit.applied_torque) {
			b3RevoluteJoint_SetMaxMotorTorque(joint, torque);
			limit.applied_torque = torque;
		}
	}
}

void Box3DSpace3D::step(float p_step) {
	last_step = p_step;

	if (default_area != nullptr) {
		b3World_SetGravity(world_id, godot_to_b3(default_area->compute_gravity(Vector3())));
	}

	_apply_area_overrides();

	for (Box3DBodyImpl3D* body : bodies) {
		body->pre_step();
	}
	_step_joints(p_step);

	_update_hinge_motor_limits(p_step);
	b3World_Step(world_id, p_step, sub_step_count);

	_pull_body_events();
	_pull_sensor_events();
	_pull_concave_overlaps();
	_collect_debug_contacts();

	// Manifold pointers are only valid until the next step, so cache contacts now.
	for (Box3DBodyImpl3D* body : bodies) {
		body->refresh_contacts();
	}

	// Drained only so Box3D's per-step event bookkeeping stays consistent; joint events are unused.
	b3World_GetContactEvents(world_id);
	b3World_GetJointEvents(world_id);
}

void Box3DSpace3D::add_stepped_joint(const RID& p_joint) {
	if (!stepped_joints.has(p_joint)) {
		stepped_joints.push_back(p_joint);
	}
}

void Box3DSpace3D::_step_joints(float p_step) {
	for (uint32_t i = 0; i < stepped_joints.size();) {
		Box3DJointImpl3D* joint = Box3DPhysicsServer3D::get_singleton()->get_joint(stepped_joints[i]);
		if (joint == nullptr || !joint->has_joint_id() ||
				b3Joint_GetWorld(joint->get_joint_id()).index1 != world_id.index1) {
			stepped_joints.remove_at_unordered(i);
			continue;
		}
		joint->pre_step(p_step);
		i++;
	}
}

// Godot walks areas highest priority first, so a REPLACE there wins; ties stay stable.
struct AreaPriorityComparator {
	bool operator()(Box3DAreaImpl3D* p_a, Box3DAreaImpl3D* p_b) const {
		if (p_a->get_priority() != p_b->get_priority()) {
			return p_a->get_priority() > p_b->get_priority();
		}
		return p_a->get_rid().get_id() > p_b->get_rid().get_id();
	}
};

Box3DSpace3D::AreaOverrides Box3DSpace3D::compute_area_overrides(Box3DBodyImpl3D* p_body) const {
	AreaOverrides result;

	LocalVector<Box3DAreaImpl3D*> overlapping;
	for (Box3DAreaImpl3D* area : areas) {
		if (area->get_gravity_mode() == PhysicsServer3D::AREA_SPACE_OVERRIDE_DISABLED &&
				area->get_linear_damp_mode() == PhysicsServer3D::AREA_SPACE_OVERRIDE_DISABLED &&
				area->get_angular_damp_mode() == PhysicsServer3D::AREA_SPACE_OVERRIDE_DISABLED) {
			continue;
		}
		if (area->get_overlaps().has(p_body->get_rid())) {
			overlapping.push_back(area);
		}
	}
	overlapping.sort_custom<AreaPriorityComparator>();

	bool gravity_done = false;
	bool linear_done = false;
	bool angular_done = false;

	for (Box3DAreaImpl3D* area : overlapping) {
		const PhysicsServer3D::AreaSpaceOverrideMode gravity_mode = area->get_gravity_mode();
		if (!gravity_done && gravity_mode != PhysicsServer3D::AREA_SPACE_OVERRIDE_DISABLED) {
			const Vector3 gravity = area->compute_gravity(p_body->get_transform().origin);
			result.affects_gravity = true;
			switch (gravity_mode) {
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_COMBINE:
					result.gravity += gravity;
					break;
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_COMBINE_REPLACE:
					result.gravity += gravity;
					result.replaces_world_gravity = true;
					gravity_done = true;
					break;
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_REPLACE:
					result.gravity = gravity;
					result.replaces_world_gravity = true;
					gravity_done = true;
					break;
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_REPLACE_COMBINE:
					result.gravity = gravity;
					result.replaces_world_gravity = true;
					break;
				default:
					break;
			}
		}

		const PhysicsServer3D::AreaSpaceOverrideMode linear_mode = area->get_linear_damp_mode();
		if (!linear_done && linear_mode != PhysicsServer3D::AREA_SPACE_OVERRIDE_DISABLED) {
			const real_t damp = area->get_linear_damp();
			switch (linear_mode) {
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_COMBINE:
					result.linear_damp += damp;
					break;
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_COMBINE_REPLACE:
					result.linear_damp += damp;
					linear_done = true;
					break;
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_REPLACE:
					result.linear_damp = damp;
					linear_done = true;
					break;
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_REPLACE_COMBINE:
					result.linear_damp = damp;
					break;
				default:
					break;
			}
		}

		const PhysicsServer3D::AreaSpaceOverrideMode angular_mode = area->get_angular_damp_mode();
		if (!angular_done && angular_mode != PhysicsServer3D::AREA_SPACE_OVERRIDE_DISABLED) {
			const real_t damp = area->get_angular_damp();
			switch (angular_mode) {
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_COMBINE:
					result.angular_damp += damp;
					break;
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_COMBINE_REPLACE:
					result.angular_damp += damp;
					angular_done = true;
					break;
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_REPLACE:
					result.angular_damp = damp;
					angular_done = true;
					break;
				case PhysicsServer3D::AREA_SPACE_OVERRIDE_REPLACE_COMBINE:
					result.angular_damp = damp;
					break;
				default:
					break;
			}
		}
	}

	if (!linear_done && default_area != nullptr) {
		result.linear_damp += default_area->get_linear_damp();
	}
	if (!angular_done && default_area != nullptr) {
		result.angular_damp += default_area->get_angular_damp();
	}

	if (p_body->get_linear_damp_mode() == PhysicsServer3D::BODY_DAMP_MODE_REPLACE) {
		result.linear_damp = p_body->get_linear_damping();
	} else {
		result.linear_damp += p_body->get_linear_damping();
	}
	if (p_body->get_angular_damp_mode() == PhysicsServer3D::BODY_DAMP_MODE_REPLACE) {
		result.angular_damp = p_body->get_angular_damping();
	} else {
		result.angular_damp += p_body->get_angular_damping();
	}

	return result;
}

void Box3DSpace3D::_apply_area_overrides() {
	for (Box3DBodyImpl3D* body : bodies) {
		if (!body->has_body_id() || body->is_omitting_force_integration()) {
			continue;
		}

		const AreaOverrides overrides = compute_area_overrides(body);

		b3Body_SetLinearDamping(body->get_body_id(), (float)overrides.linear_damp);
		b3Body_SetAngularDamping(body->get_body_id(), (float)overrides.angular_damp);

		if (!overrides.affects_gravity) {
			b3Body_SetGravityScale(body->get_body_id(), (float)body->get_gravity_scale());
			continue;
		}

		// Box3D has no per-body gravity vector, so contribute the area gravity as an
		// equivalent velocity delta. A force would divide by mass and damp differently.
		const float world_scale = overrides.replaces_world_gravity ? 0.0f : (float)body->get_gravity_scale();
		b3Body_SetGravityScale(body->get_body_id(), world_scale);
		const Vector3 delta = overrides.gravity * body->get_gravity_scale() * last_step;
		const b3Vec3 velocity = b3Body_GetLinearVelocity(body->get_body_id());
		b3Body_SetLinearVelocity(body->get_body_id(), b3Add(velocity, godot_to_b3(delta)));
	}
}

void Box3DSpace3D::_pull_body_events() {
	// event.userData is set to the raw C++ object pointer at body creation time (see
	// Box3DBodyImpl3D::_create_body_id / Box3DAreaImpl3D::_create_body_id), but both
	// regular bodies AND area-backing kinematic bodies generate move events (areas move
	// too). The two are sibling classes under Box3DShapedObjectImpl3D, not related to
	// each other, so a blind static_cast<Box3DBodyImpl3D*> on an area's userData produces
	// a garbage pointer and crashes. dynamic_cast safely yields nullptr for area bodies.
	const b3BodyEvents events = b3World_GetBodyEvents(world_id);
	for (int i = 0; i < events.moveCount; i++) {
		const b3BodyMoveEvent& event = events.moveEvents[i];
		auto* body = dynamic_cast<Box3DBodyImpl3D*>(static_cast<Box3DShapedObjectImpl3D*>(event.userData));
		if (body == nullptr || !body->get_state_sync_callback().is_valid()) {
			continue;
		}
		body->set_needs_state_sync(true);
	}
}

void Box3DSpace3D::_pull_sensor_events() {
	const b3SensorEvents events = b3World_GetSensorEvents(world_id);

	for (int i = 0; i < events.beginCount; i++) {
		const b3SensorBeginTouchEvent& event = events.beginEvents[i];
		if (b3Shape_IsValid(event.sensorShapeId) && b3Shape_IsValid(event.visitorShapeId)) {
			_begin_overlap({b3StoreShapeId(event.sensorShapeId), b3StoreShapeId(event.visitorShapeId)},
					event.sensorShapeId, event.visitorShapeId);
		}
	}

	for (int i = 0; i < events.endCount; i++) {
		const b3SensorEndTouchEvent& event = events.endEvents[i];
		_end_overlap({b3StoreShapeId(event.sensorShapeId), b3StoreShapeId(event.visitorShapeId)});
	}
}

void Box3DSpace3D::_pull_concave_overlaps() {
	SWAP(concave_overlaps, previous_concave_overlaps);
	concave_overlaps.clear();
	step_count++;

	bool has_concave_bodies = false;
	for (const Box3DBodyImpl3D* body : bodies) {
		if (body->has_concave_shapes()) {
			has_concave_bodies = true;
			break;
		}
	}
	if (!has_concave_bodies && previous_concave_overlaps.is_empty()) {
		return;
	}

	for (const Box3DAreaImpl3D* area : areas) {
		const Transform3D area_transform = area->get_transform();
		for (int32_t i = 0; i < area->get_shape_count(); i++) {
			if (!area->has_shape_id(i)) {
				continue;
			}
			const Box3DShapeProxy3D proxy(area->get_shape(i), area_transform * area->get_shape_transform(i));
			if (!proxy.is_supported()) {
				continue;
			}
			concave_hits.clear();
			b3World_OverlapShape(world_id, b3Pos_zero, &proxy.get_proxy(),
					godot_to_b3_query_filter(area->get_collision_mask()), &collect_concave_shape, &concave_hits);
			for (const b3ShapeId& hit : concave_hits) {
				const SensorPairKey key{b3StoreShapeId(area->get_shape_id(i)), b3StoreShapeId(hit)};
				if (!sensor_pairs.has(key) && !_begin_overlap(key, area->get_shape_id(i), hit)) {
					continue;
				}
				sensor_pairs[key].seen_step = step_count;
				concave_overlaps.push_back(key);
			}
		}
	}

	for (const SensorPairKey& key : previous_concave_overlaps) {
		const SensorPair* pair = sensor_pairs.getptr(key);
		if (pair != nullptr && pair->seen_step != step_count) {
			_end_overlap(key);
		}
	}
}

bool Box3DSpace3D::_begin_overlap(const SensorPairKey& p_key, b3ShapeId p_sensor, b3ShapeId p_visitor) {
	auto* area = static_cast<Box3DAreaImpl3D*>(b3Body_GetUserData(b3Shape_GetBody(p_sensor)));
	auto* other = static_cast<Box3DShapedObjectImpl3D*>(b3Body_GetUserData(b3Shape_GetBody(p_visitor)));
	if (area == nullptr || other == nullptr || other == area || !area->detects(*other)) {
		return false;
	}

	SensorPair pair;
	pair.area = area->get_rid();
	pair.other = other->get_rid();
	pair.other_instance_id = other->get_instance_id();
	pair.other_shape = other->find_shape_index(p_visitor);
	pair.area_shape = area->find_shape_index(p_sensor);
	pair.other_is_area = dynamic_cast<Box3DAreaImpl3D*>(other) != nullptr;
	sensor_pairs.insert(p_key, pair);

	if (area->add_overlap(pair.other, pair.other_instance_id, pair.other_is_area, pair.other_shape, pair.area_shape)) {
		pending_area_events.push_back({pair, PhysicsServer3D::AREA_BODY_ADDED});
	}
	return true;
}

void Box3DSpace3D::_end_overlap(const SensorPairKey& p_key) {
	const SensorPair* pair = sensor_pairs.getptr(p_key);
	if (pair == nullptr) {
		return;
	}
	Box3DAreaImpl3D* area = Box3DPhysicsServer3D::get_singleton()->get_area(pair->area);
	if (area != nullptr && area->remove_overlap(pair->other, pair->other_shape, pair->area_shape)) {
		pending_area_events.push_back({*pair, PhysicsServer3D::AREA_BODY_REMOVED});
	}
	sensor_pairs.erase(p_key);
}

void Box3DSpace3D::restart_area_events(const Box3DAreaImpl3D& p_area, bool p_areas) {
	for (uint32_t i = pending_area_events.size(); i > 0; i--) {
		const SensorPair& pair = pending_area_events[i - 1].pair;
		if (pair.area == p_area.get_rid() && pair.other_is_area == p_areas) {
			pending_area_events.remove_at(i - 1);
		}
	}
	for (const KeyValue<RID, Box3DAreaImpl3D::Overlap>& overlap : p_area.get_overlaps()) {
		if (overlap.value.is_area != p_areas) {
			continue;
		}
		for (const Box3DAreaImpl3D::ShapeOverlap& shapes : overlap.value.shapes) {
			SensorPair pair;
			pair.area = p_area.get_rid();
			pair.other = overlap.key;
			pair.other_instance_id = overlap.value.instance_id;
			pair.other_shape = shapes.other_shape;
			pair.area_shape = shapes.area_shape;
			pair.other_is_area = p_areas;
			pending_area_events.push_back({pair, PhysicsServer3D::AREA_BODY_ADDED});
		}
	}
}

void Box3DSpace3D::_collect_debug_contacts() {
	debug_contacts.clear();
	if (max_debug_contacts <= 0) {
		return;
	}
	for (const Box3DBodyImpl3D* body : bodies) {
		if (!body->has_body_id()) {
			continue;
		}
		const int capacity = b3Body_GetContactCapacity(body->get_body_id());
		debug_contact_pairs.resize(capacity);
		const int count = b3Body_GetContactData(body->get_body_id(), debug_contact_pairs.ptr(), capacity);
		for (int i = 0; i < count; i++) {
			const b3ContactData& pair = debug_contact_pairs[i];
			const b3BodyId body_a = b3Shape_GetBody(pair.shapeIdA);
			// Both bodies list the same contact.
			if (!B3_ID_EQUALS(body_a, body->get_body_id())) {
				continue;
			}
			const b3Vec3 center_a = b3Body_GetWorldCenter(body_a);
			const b3Vec3 center_b = b3Body_GetWorldCenter(b3Shape_GetBody(pair.shapeIdB));
			for (int m = 0; m < pair.manifoldCount; m++) {
				const b3Manifold& manifold = pair.manifolds[m];
				for (int p = 0; p < manifold.pointCount; p++) {
					if (debug_contacts.size() + 2 > max_debug_contacts) {
						return;
					}
					debug_contacts.push_back(b3_to_godot(b3Add(center_a, manifold.points[p].anchorA)));
					debug_contacts.push_back(b3_to_godot(b3Add(center_b, manifold.points[p].anchorB)));
				}
			}
		}
	}
}

// Mirrors GodotBody3D::call_queries: force integration then state sync, back to back, so a
// node that applies forces from its state-sync callback has them picked up by the next step.
void Box3DSpace3D::_call_body_queries() {
	LocalVector<RID> body_rids;
	body_rids.reserve(bodies.size());
	for (Box3DBodyImpl3D* body : bodies) {
		body_rids.push_back(body->get_rid());
	}

	// Callbacks may detach or free bodies, so re-resolve each RID instead of holding a
	// pointer across the call.
	for (const RID& body_rid : body_rids) {
		Box3DBodyImpl3D* body = Box3DPhysicsServer3D::get_singleton()->get_body(body_rid);
		if (body == nullptr || body->get_space() != this) {
			continue;
		}

		const Callable integration_callback = body->get_force_integration_callback();
		if (integration_callback.is_valid()) {
			const Variant userdata = body->get_force_integration_userdata();
			Array arguments;
			if (userdata.get_type() == Variant::NIL) {
				arguments.resize(1);
				arguments[0] = body->get_direct_state_or_null();
			} else {
				arguments.resize(2);
				arguments[0] = body->get_direct_state_or_null();
				arguments[1] = userdata;
			}
			integration_callback.callv(arguments);
		}

		body = Box3DPhysicsServer3D::get_singleton()->get_body(body_rid);
		if (body == nullptr || body->get_space() != this) {
			continue;
		}
		// Godot syncs every awake body, not just ones Box3D reported as moved: nodes like
		// VehicleBody3D drive themselves from this callback and would never start moving.
		if (body->is_sleeping() && !body->needs_state_sync()) {
			continue;
		}
		const Callable sync_callback = body->get_state_sync_callback();
		if (sync_callback.is_valid()) {
			Array arguments;
			arguments.resize(1);
			arguments[0] = body->get_direct_state_or_null();
			sync_callback.callv(arguments);
		}
		body->set_needs_state_sync(false);
	}
}

void Box3DSpace3D::flush_queries() {
	flushing_queries = true;

	_call_body_queries();

	_call_area_monitors();

	flushing_queries = false;
}

void Box3DSpace3D::_call_area_monitors() {
	// Callbacks can queue more events, which wait for the next flush.
	LocalVector<PendingAreaEvent> events;
	SWAP(events, pending_area_events);

	for (const PendingAreaEvent& event : events) {
		const Box3DAreaImpl3D* area = Box3DPhysicsServer3D::get_singleton()->get_area(event.pair.area);
		if (area == nullptr) {
			continue;
		}
		const Callable callback =
				event.pair.other_is_area ? area->get_area_monitor_callback() : area->get_body_monitor_callback();
		if (!callback.is_valid()) {
			continue;
		}
		Array arguments;
		arguments.resize(5);
		arguments[0] = event.status;
		arguments[1] = event.pair.other;
		arguments[2] = event.pair.other_instance_id;
		arguments[3] = event.pair.other_shape;
		arguments[4] = event.pair.area_shape;
		callback.callv(arguments);
	}
}
