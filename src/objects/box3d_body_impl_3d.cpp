#include "box3d_body_impl_3d.hpp"
#include "../joints/box3d_joint_impl_3d.hpp"
#include "../spaces/box3d_space_3d.hpp"

#include "../misc/type_conversions.hpp"
#include "../misc/box3d_material.hpp"
#include "box3d_physics_direct_body_state_3d.hpp"

#include <box3d/box3d.h>

Box3DBodyImpl3D::~Box3DBodyImpl3D() {
	while (!joints.is_empty()) {
		(*joints.begin())->remove_body(this);
	}
	if (direct_state != nullptr) {
		memdelete(direct_state);
		direct_state = nullptr;
	}
}

void Box3DBodyImpl3D::set_space(Box3DSpace3D* p_space) {
	if (get_space() == p_space) {
		return;
	}
	Box3DShapedObjectImpl3D::set_space(p_space);
	for (Box3DJointImpl3D* joint : joints) {
		joint->rebuild();
	}
}

Box3DPhysicsDirectBodyState3D* Box3DBodyImpl3D::get_direct_state_or_null() {
	if (direct_state == nullptr) {
		direct_state = memnew(Box3DPhysicsDirectBodyState3D);
		direct_state->set_body(this);
	}
	return direct_state;
}

namespace {
b3BodyType to_box3d_body_type(PhysicsServer3D::BodyMode p_mode) {
	switch (p_mode) {
		case PhysicsServer3D::BODY_MODE_STATIC:
			return b3_staticBody;
		case PhysicsServer3D::BODY_MODE_KINEMATIC:
			return b3_kinematicBody;
		case PhysicsServer3D::BODY_MODE_RIGID:
		case PhysicsServer3D::BODY_MODE_RIGID_LINEAR:
		default:
			return b3_dynamicBody;
	}
}
} // namespace

b3BodyId Box3DBodyImpl3D::_create_body_id(b3WorldId p_world_id) {
	b3BodyDef def = b3DefaultBodyDef();
	const b3Transform t = godot_to_b3_transform(get_transform());
	def.type = to_box3d_body_type(mode);
	def.position = t.p;
	def.rotation = t.q;
	def.linearVelocity = godot_to_b3(initial_linear_velocity);
	def.angularVelocity = godot_to_b3(initial_angular_velocity);
	def.linearDamping = omit_force_integration ? 0.0f : (float)linear_damping;
	def.angularDamping = omit_force_integration ? 0.0f : (float)angular_damping;
	def.gravityScale = omit_force_integration ? 0.0f : (float)gravity_scale;
	def.sleepThreshold = (float)sleep_threshold;
	def.userData = this;
	def.enableSleep = sleep_enabled;
	def.isAwake = true;
	def.isBullet = ccd_enabled;
	def.isEnabled = true;
	def.fixedRotation = _is_rotation_fixed();

	// Mass data is not applied here: shape creation right after (rebuild_shapes) makes
	// Box3D recompute it from shape density, so _shapes_changed() re-applies it then.
	return b3CreateBody(p_world_id, &def);
}

void Box3DBodyImpl3D::set_mode(BodyMode p_mode) {
	if (mode == p_mode) {
		return;
	}
	mode = p_mode;
	kinematic_target_pending = false;
	target_driven = false;
	kinematic_transform_initialized = false;
	if (has_body_id()) {
		b3Body_SetType(body_id, to_box3d_body_type(mode));
		_update_motion_locks();
		_refresh_mass_data();
	}
}

void Box3DBodyImpl3D::set_transform(const Transform3D& p_transform) {
	if (mode == PhysicsServer3D::BODY_MODE_KINEMATIC && has_body_id() && kinematic_transform_initialized && state_sync_callback.is_valid()) {
		// Queued so the next step moves it with a velocity that carries riders, instead of teleporting.
		kinematic_target = p_transform;
		kinematic_target_pending = true;
		target_driven = true;
		return;
	}
	// Characters publish collision-tested transforms, so other queries must see them immediately.
	kinematic_target_pending = false;
	target_driven = false;

	// Box3D leaves a transformed body asleep; compare native poses to ignore rotation round-off.
	const bool sleeping_rigid = (mode == PhysicsServer3D::BODY_MODE_RIGID ||
			mode == PhysicsServer3D::BODY_MODE_RIGID_LINEAR) && is_sleeping();
	const Transform3D previous_pose = sleeping_rigid ? get_transform() : Transform3D();
	Box3DShapedObjectImpl3D::set_transform(p_transform);
	_update_motion_locks();
	if (sleeping_rigid) {
		const Transform3D pose = get_transform();
		if (pose.origin != previous_pose.origin || !pose.basis.is_equal_approx(previous_pose.basis)) {
			set_sleeping(false);
		}
	}
	kinematic_transform_initialized = mode == PhysicsServer3D::BODY_MODE_KINEMATIC;
}

void Box3DBodyImpl3D::set_mass(real_t p_mass) {
	mass = p_mass;
	_refresh_mass_data();
}

Vector3 Box3DBodyImpl3D::get_inertia() const {
	if (has_body_id()) {
		const b3Matrix3 tensor = b3Body_GetLocalRotationalInertia(body_id);
		return Vector3(tensor.cx.x, tensor.cy.y, tensor.cz.z);
	}
	return inertia;
}

void Box3DBodyImpl3D::set_inertia(const Vector3& p_inertia) {
	inertia = p_inertia;
	use_custom_inertia = p_inertia != Vector3();
	_refresh_mass_data();
}

Vector3 Box3DBodyImpl3D::get_center_of_mass() const {
	if (has_body_id()) {
		return b3_to_godot(b3Body_GetLocalCenter(body_id));
	}
	return center_of_mass_custom;
}

void Box3DBodyImpl3D::set_center_of_mass(const Vector3& p_center) {
	center_of_mass_custom = p_center;
	use_custom_center_of_mass = true;
	_refresh_mass_data();
}

void Box3DBodyImpl3D::apply_mass_from_shapes() {
	// Godot's body_reset_mass_properties: inertia and center of mass return to automatic
	// calculation, mass stays explicit.
	use_custom_inertia = false;
	use_custom_center_of_mass = false;
	_refresh_mass_data();
}

void Box3DBodyImpl3D::_refresh_mass_data() {
	if (!has_body_id() ||
			(mode != PhysicsServer3D::BODY_MODE_RIGID && mode != PhysicsServer3D::BODY_MODE_RIGID_LINEAR)) {
		return;
	}
	// Godot bodies have an explicit mass (default 1.0) regardless of shape volume, so
	// restore the pristine shape-derived data, scale its inertia to the explicit mass,
	// then layer any custom inertia/center on top.
	b3Body_ApplyMassFromShapes(body_id);
	b3MassData mass_data = b3Body_GetMassData(body_id);
	if (mass_data.mass > 0.0f) {
		const float scale = (float)mass / mass_data.mass;
		mass_data.inertia.cx = b3MulSV(scale, mass_data.inertia.cx);
		mass_data.inertia.cy = b3MulSV(scale, mass_data.inertia.cy);
		mass_data.inertia.cz = b3MulSV(scale, mass_data.inertia.cz);
	}
	mass_data.mass = (float)mass;
	if (use_custom_inertia) {
		mass_data.inertia = b3Mat3_zero;
		mass_data.inertia.cx.x = (float)inertia.x;
		mass_data.inertia.cy.y = (float)inertia.y;
		mass_data.inertia.cz.z = (float)inertia.z;
	}
	if (use_custom_center_of_mass) {
		mass_data.center = godot_to_b3(center_of_mass_custom);
	}
	b3Body_SetMassData(body_id, mass_data);
	_update_motion_locks();
}

void Box3DBodyImpl3D::set_linear_damping(real_t p_damping) {
	linear_damping = p_damping;
	if (has_body_id()) {
		b3Body_SetLinearDamping(body_id, omit_force_integration ? 0.0f : (float)p_damping);
	}
}

void Box3DBodyImpl3D::set_friction(real_t p_friction) {
	ERR_FAIL_COND(!Math::is_finite(p_friction));
	friction = p_friction;
	_update_material();
}

void Box3DBodyImpl3D::set_bounce(real_t p_bounce) {
	ERR_FAIL_COND(!Math::is_finite(p_bounce));
	bounce = p_bounce;
	_update_material();
}

void Box3DBodyImpl3D::_update_material() {
	const b3SurfaceMaterial material = box3d_surface_material((float)friction, (float)bounce);
	for (int32_t i = 0; i < get_shape_count(); i++) {
		if (has_shape_id(i)) {
			b3Shape_SetSurfaceMaterial(get_shape_id(i), material);
		}
	}
}

void Box3DBodyImpl3D::set_angular_damping(real_t p_damping) {
	angular_damping = p_damping;
	if (has_body_id()) {
		b3Body_SetAngularDamping(body_id, omit_force_integration ? 0.0f : (float)p_damping);
	}
}

void Box3DBodyImpl3D::set_gravity_scale(real_t p_scale) {
	gravity_scale = p_scale;
	if (has_body_id()) {
		b3Body_SetGravityScale(body_id, omit_force_integration ? 0.0f : (float)p_scale);
	}
}

void Box3DBodyImpl3D::set_omit_force_integration(bool p_enabled) {
	if (omit_force_integration == p_enabled) {
		return;
	}
	omit_force_integration = p_enabled;
	_sync_force_integration_settings();
}

void Box3DBodyImpl3D::_sync_force_integration_settings() {
	if (!has_body_id()) {
		return;
	}
	b3Body_SetGravityScale(body_id, omit_force_integration ? 0.0f : (float)gravity_scale);
	b3Body_SetLinearDamping(body_id, omit_force_integration ? 0.0f : (float)linear_damping);
	b3Body_SetAngularDamping(body_id, omit_force_integration ? 0.0f : (float)angular_damping);
}

Vector3 Box3DBodyImpl3D::get_linear_velocity() const {
	if (has_body_id()) {
		return b3_to_godot(b3Body_GetLinearVelocity(body_id));
	}
	return initial_linear_velocity;
}

void Box3DBodyImpl3D::set_linear_velocity(const Vector3& p_velocity) {
	target_driven = false;
	kinematic_target_pending = false;
	initial_linear_velocity = p_velocity;
	if (has_body_id()) {
		b3Body_SetLinearVelocity(body_id, godot_to_b3(p_velocity));
	}
}

Vector3 Box3DBodyImpl3D::get_angular_velocity() const {
	if (has_body_id()) {
		return b3_to_godot(b3Body_GetAngularVelocity(body_id));
	}
	return initial_angular_velocity;
}

void Box3DBodyImpl3D::set_angular_velocity(const Vector3& p_velocity) {
	target_driven = false;
	kinematic_target_pending = false;
	initial_angular_velocity = p_velocity;
	if (has_body_id()) {
		b3Body_SetAngularVelocity(body_id, godot_to_b3(p_velocity));
	}
}

bool Box3DBodyImpl3D::is_sleeping() const {
	if (has_body_id()) {
		return !b3Body_IsAwake(body_id);
	}
	return false;
}

void Box3DBodyImpl3D::set_sleeping(bool p_sleeping) {
	if (has_body_id()) {
		b3Body_SetAwake(body_id, !p_sleeping);
	}
}

void Box3DBodyImpl3D::set_sleep_enabled(bool p_enabled) {
	sleep_enabled = p_enabled;
	if (has_body_id()) {
		b3Body_EnableSleep(body_id, p_enabled);
	}
}

void Box3DBodyImpl3D::set_sleep_threshold(real_t p_threshold) {
	sleep_threshold = p_threshold;
	if (has_body_id()) {
		b3Body_SetSleepThreshold(body_id, (float)p_threshold);
	}
}

void Box3DBodyImpl3D::set_ccd_enabled(bool p_enabled) {
	ccd_enabled = p_enabled;
	if (has_body_id()) {
		b3Body_SetBullet(body_id, p_enabled);
	}
}

void Box3DBodyImpl3D::set_axis_lock(PhysicsServer3D::BodyAxis p_axis, bool p_lock) {
	if (get_axis_lock(p_axis) == p_lock) {
		return;
	}
	locked_axes ^= p_axis;
	_update_motion_locks();
}

bool Box3DBodyImpl3D::_is_rotation_fixed() const {
	return mode == PhysicsServer3D::BODY_MODE_RIGID_LINEAR || (locked_axes & ANGULAR_AXES) == ANGULAR_AXES;
}

void Box3DBodyImpl3D::_update_motion_locks() {
	if (!has_body_id()) {
		return;
	}
	if (b3Joint_IsValid(lock_joint_id)) {
		b3DestroyJoint(lock_joint_id, true);
	}
	lock_joint_id = b3_nullJointId;
	b3Body_SetFixedRotation(body_id, _is_rotation_fixed());
	lock_rotation = b3_to_godot(b3Body_GetRotation(body_id));
	lock_drift = 0.0;

	if (to_box3d_body_type(mode) != b3_dynamicBody) {
		return;
	}
	const uint32_t angular = locked_axes & ANGULAR_AXES;
	const bool spin_only = !_is_rotation_fixed() && !_is_single_axis(angular);
	if ((locked_axes & LINEAR_AXES) == 0 && !spin_only) {
		return;
	}

	// The joint can only leave rotation about its Z axis free, so Z is aimed at the unlocked axis.
	int free_axis = 2;
	if (spin_only) {
		free_axis = (angular & PhysicsServer3D::BODY_AXIS_ANGULAR_X) == 0 ? 0 : (angular & PhysicsServer3D::BODY_AXIS_ANGULAR_Y) == 0 ? 1 : 2;
	}
	const int x_axis = (free_axis + 1) % 3;
	const int y_axis = (free_axis + 2) % 3;
	const Basis identity;
	const Basis frame(identity[x_axis], identity[y_axis], identity[free_axis]);

	b3MotionLockJointDef def = b3DefaultMotionLockJointDef();
	def.base.bodyIdA = get_space()->get_world_anchor_body();
	def.base.bodyIdB = body_id;
	def.base.localFrameA = {b3Body_GetWorldCenter(body_id), godot_to_b3(frame.get_quaternion())};
	def.base.localFrameB = {b3Body_GetLocalCenter(body_id), b3InvMulQuat(b3Body_GetRotation(body_id), def.base.localFrameA.q)};
	def.lockLinearX = (locked_axes & (PhysicsServer3D::BODY_AXIS_LINEAR_X << x_axis)) != 0;
	def.lockLinearY = (locked_axes & (PhysicsServer3D::BODY_AXIS_LINEAR_X << y_axis)) != 0;
	def.lockLinearZ = (locked_axes & (PhysicsServer3D::BODY_AXIS_LINEAR_X << free_axis)) != 0;
	def.lockAngularXY = spin_only;
	lock_joint_id = b3CreateMotionLockJoint(get_space()->get_world_id(), &def);
}

void Box3DBodyImpl3D::apply_central_impulse(const Vector3& p_impulse) {
	if (has_body_id()) {
		b3Body_ApplyLinearImpulseToCenter(body_id, godot_to_b3(p_impulse), true);
	}
}

void Box3DBodyImpl3D::apply_impulse(const Vector3& p_impulse, const Vector3& p_position) {
	if (has_body_id()) {
		// p_position is an offset from the body origin in global coordinates, not a local point.
		const Vector3 world_point = get_transform().origin + p_position;
		b3Body_ApplyLinearImpulse(body_id, godot_to_b3(p_impulse), godot_to_b3(world_point), true);
	}
}

void Box3DBodyImpl3D::apply_torque_impulse(const Vector3& p_impulse) {
	if (has_body_id()) {
		b3Body_ApplyAngularImpulse(body_id, godot_to_b3(p_impulse), true);
	}
}

void Box3DBodyImpl3D::apply_central_force(const Vector3& p_force) {
	if (has_body_id()) {
		applied_force += p_force;
		b3Body_SetAwake(body_id, true);
	}
}

void Box3DBodyImpl3D::apply_force(const Vector3& p_force, const Vector3& p_position) {
	if (has_body_id()) {
		applied_force += p_force;
		applied_torque += (p_position - get_transform().basis.xform(get_center_of_mass())).cross(p_force);
		b3Body_SetAwake(body_id, true);
	}
}

void Box3DBodyImpl3D::apply_torque(const Vector3& p_torque) {
	if (has_body_id()) {
		applied_torque += p_torque;
		b3Body_SetAwake(body_id, true);
	}
}

void Box3DBodyImpl3D::add_constant_central_force(const Vector3& p_force) {
	constant_force += p_force;
}

void Box3DBodyImpl3D::add_constant_force(const Vector3& p_force, const Vector3& p_position) {
	// Godot's constant force API allows an off-center application point but stores a
	// single accumulated force+torque pair; approximate by converting to an equivalent
	// force+torque about the center of mass, reapplied every step in pre_step().
	constant_force += p_force;
	const Vector3 com_offset = p_position - get_transform().basis.xform(get_center_of_mass());
	constant_torque += com_offset.cross(p_force);
}

void Box3DBodyImpl3D::add_constant_torque(const Vector3& p_torque) {
	constant_torque += p_torque;
}

void Box3DBodyImpl3D::set_constant_force(const Vector3& p_force) {
	constant_force = p_force;
}

void Box3DBodyImpl3D::set_constant_torque(const Vector3& p_torque) {
	constant_torque = p_torque;
}

void Box3DBodyImpl3D::refresh_contacts() {
	contacts.clear();
	// Godot has no separate contact-monitor enable call; max_contacts_reported is the signal.
	if (max_contacts_reported <= 0 || !has_body_id()) {
		return;
	}

	// max_contacts_reported counts points, not pairs, so fetch every pair and truncate below.
	const int pair_capacity = b3Body_GetContactCapacity(body_id);
	if (pair_capacity <= 0) {
		return;
	}

	contact_pairs.resize(pair_capacity);
	const int pair_count = b3Body_GetContactData(body_id, contact_pairs.ptr(), pair_capacity);

	const b3Vec3 self_center = b3Body_GetWorldCenter(body_id);

	for (int i = 0; i < pair_count && (int32_t)contacts.size() < max_contacts_reported; i++) {
		const b3ContactData& pair = contact_pairs[i];
		if (!b3Shape_IsValid(pair.shapeIdA) || !b3Shape_IsValid(pair.shapeIdB)) {
			continue;
		}

		const b3BodyId body_a = b3Shape_GetBody(pair.shapeIdA);
		const b3BodyId body_b = b3Shape_GetBody(pair.shapeIdB);
		auto* object_a = static_cast<Box3DShapedObjectImpl3D*>(b3Body_GetUserData(body_a));
		const bool self_is_a = object_a == this;
		const b3BodyId other_id = self_is_a ? body_b : body_a;
		const b3ShapeId self_shape_id = self_is_a ? pair.shapeIdA : pair.shapeIdB;
		const b3ShapeId other_shape_id = self_is_a ? pair.shapeIdB : pair.shapeIdA;

		// Areas share the userData slot as a sibling class, so a static_cast would yield garbage.
		auto* other_object = static_cast<Box3DShapedObjectImpl3D*>(b3Body_GetUserData(other_id));
		auto* other = dynamic_cast<Box3DBodyImpl3D*>(other_object);

		const b3Vec3 other_center = b3Body_GetWorldCenter(other_id);

		for (int m = 0; m < pair.manifoldCount && (int32_t)contacts.size() < max_contacts_reported; m++) {
			const b3Manifold& manifold = pair.manifolds[m];
			// Godot points the normal from the collider back toward this body, opposite Box3D's A to B.
			const Vector3 normal = self_is_a
					? -b3_to_godot(manifold.normal)
					: b3_to_godot(manifold.normal);

			for (int p = 0; p < manifold.pointCount && (int32_t)contacts.size() < max_contacts_reported; p++) {
				const b3ManifoldPoint& point = manifold.points[p];

				// Anchors are relative to each body's center of mass.
				const b3Vec3 self_point = b3Add(self_center, self_is_a ? point.anchorA : point.anchorB);
				const b3Vec3 other_point = b3Add(other_center, self_is_a ? point.anchorB : point.anchorA);

				Box3DContactPoint3D contact;
				contact.local_position = b3_to_godot(self_point);
				contact.local_normal = normal;
				// totalNormalImpulse covers every sub-step; normalImpulse is only the last.
				contact.impulse = normal * (real_t)point.totalNormalImpulse;
				contact.local_velocity = b3_to_godot(b3Body_GetWorldPointVelocity(body_id, self_point));
				contact.collider_position = b3_to_godot(other_point);
				contact.local_shape = find_shape_index(self_shape_id);
				contact.collider_shape = other_object != nullptr ? other_object->find_shape_index(other_shape_id) : -1;
				if (other != nullptr) {
					contact.collider_velocity = b3_to_godot(b3Body_GetWorldPointVelocity(other_id, other_point));
					contact.collider_rid = other->get_rid();
					contact.collider_instance_id = other->get_instance_id();
				}
				contacts.push_back(contact);
			}
		}
	}
}

void Box3DBodyImpl3D::pre_step() {
	if (!has_body_id()) {
		applied_force = Vector3();
		applied_torque = Vector3();
		return;
	}
	if (mode == PhysicsServer3D::BODY_MODE_KINEMATIC && target_driven) {
		if (kinematic_target_pending && get_space()->get_last_step() > 0.0f) {
			// Animated targets must not inherit the mover API's sleep dead zone.
			b3Body_SetSleepThreshold(body_id, 0.0f);
			b3Body_SetTargetTransform(body_id, godot_to_b3_transform(kinematic_target), get_space()->get_last_step(), true);
			b3Body_SetSleepThreshold(body_id, (float)sleep_threshold);
		} else {
			b3Body_SetLinearVelocity(body_id, b3Vec3_zero);
			b3Body_SetAngularVelocity(body_id, b3Vec3_zero);
		}
		kinematic_target_pending = false;
	}
	if (!omit_force_integration) {
		const Vector3 total_force = applied_force + constant_force;
		const Vector3 total_torque = applied_torque + constant_torque;
		if (total_force != Vector3()) {
			b3Body_ApplyForceToCenter(body_id, godot_to_b3(total_force), false);
		}
		if (total_torque != Vector3()) {
			b3Body_ApplyTorque(body_id, godot_to_b3(total_torque), false);
		}
	}
	applied_force = Vector3();
	applied_torque = Vector3();
	_hold_single_angular_lock();
}

void Box3DBodyImpl3D::_hold_single_angular_lock() {
	const uint32_t angular = locked_axes & ANGULAR_AXES;
	const float step = get_space()->get_last_step();
	if (angular == 0 || !_is_single_axis(angular) || step <= 0.0f || is_sleeping()) {
		return;
	}
	const int axis = angular == PhysicsServer3D::BODY_AXIS_ANGULAR_X ? 0 : angular == PhysicsServer3D::BODY_AXIS_ANGULAR_Y ? 1 : 2;
	const Quaternion rotation = b3_to_godot(b3Body_GetRotation(body_id));
	const Quaternion delta = rotation * lock_rotation.inverse();
	lock_rotation = rotation;
	lock_drift += 2.0 * (delta.w < 0.0 ? -delta[axis] : delta[axis]);

	// Box3D has no constraint for this, so undo what the last step let through.
	Vector3 velocity = b3_to_godot(b3Body_GetAngularVelocity(body_id));
	velocity[axis] = -lock_drift / step;
	b3Body_SetAngularVelocity(body_id, godot_to_b3(velocity));
}
