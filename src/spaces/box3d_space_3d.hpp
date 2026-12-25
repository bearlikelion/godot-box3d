#pragma once

#include <godot_cpp/classes/physics_server3d.hpp>
#include <godot_cpp/templates/hash_map.hpp>
#include <godot_cpp/templates/hash_set.hpp>
#include <godot_cpp/templates/local_vector.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <box3d/id.h>
#include <box3d/types.h>

using namespace godot;

class Box3DAreaImpl3D;
class Box3DBodyImpl3D;
class Box3DPhysicsDirectSpaceState3D;
class Box3DShapedObjectImpl3D;

// Wraps one b3WorldId 1:1. Owns per-step event draining: b3World_Step's event arrays are
// transient (Box3D documents them as becoming invalid once bodies/shapes are destroyed),
// and _step()/_flush_queries() are separate engine-driven calls, so every event is
// converted into a queued descriptor immediately after b3World_Step returns rather than
// held onto across the _step/_flush_queries boundary (see step()).
class Box3DSpace3D {
public:
	explicit Box3DSpace3D();

	~Box3DSpace3D();

	b3WorldId get_world_id() const { return world_id; }

	// Shapeless static body at the origin, created on first use.
	b3BodyId get_world_anchor_body();

	RID get_rid() const { return rid; }

	void set_rid(const RID& p_rid) { rid = p_rid; }

	bool is_active() const { return active; }

	void set_active(bool p_active) { active = p_active; }

	double get_param(PhysicsServer3D::SpaceParameter p_param) const;

	void set_param(PhysicsServer3D::SpaceParameter p_param, double p_value);

	Box3DAreaImpl3D* get_default_area() const { return default_area; }

	void set_default_area(Box3DAreaImpl3D* p_area);

	Box3DPhysicsDirectSpaceState3D* get_direct_state() const { return direct_state; }

	float get_last_step() const { return last_step; }

	bool is_flushing_queries() const { return flushing_queries; }

	void register_body(Box3DBodyImpl3D* p_body) { bodies.insert(p_body); }

	void unregister_body(Box3DBodyImpl3D* p_body) { bodies.erase(p_body); }

	void register_area(Box3DAreaImpl3D* p_area) { areas.insert(p_area); }

	void unregister_area(Box3DAreaImpl3D* p_area) { areas.erase(p_area); }

	bool has_back_faces() const { return back_face_shape_count > 0; }

	void add_back_face_shapes(int32_t p_count) { back_face_shape_count += p_count; }

	void add_stepped_joint(const RID& p_joint);

	// Drops the area's queued events and reports everything it currently overlaps again.
	void restart_area_events(const Box3DAreaImpl3D& p_area, bool p_areas);

	void set_max_debug_contacts(int32_t p_count) { max_debug_contacts = p_count; }

	const PackedVector3Array& get_debug_contacts() const { return debug_contacts; }

	void set_hinge_motor_impulse(b3JointId p_joint, float p_impulse);

	// Applies area gravity/damp overrides + constant-force accumulators, steps the world,
	// then immediately drains every Box3D event array into the pending queues below.
	void step(float p_step);

	// Drains the pending queues, invoking every queued callable directly (this call *is*
	// the deferred point, so callables run synchronously here rather than via
	// call_deferred).
	void flush_queries();

	struct AreaOverrides {
		// Area contribution only; world gravity is added on top unless replaces_world is set.
		Vector3 gravity;
		real_t linear_damp = 0.0;
		real_t angular_damp = 0.0;
		bool affects_gravity = false;
		bool replaces_world_gravity = false;
	};

	// Resolves the areas overlapping a body into the gravity and damping it should feel.
	AreaOverrides compute_area_overrides(Box3DBodyImpl3D* p_body) const;

private:
	struct HingeMotorLimit {
		float impulse = 0.0f;
		float applied_torque = -1.0f;
	};

	struct SensorPair {
		RID area;
		RID other;
		uint64_t other_instance_id = 0;
		int32_t other_shape = 0;
		int32_t area_shape = 0;
		bool other_is_area = false;
		uint32_t seen_step = 0;
	};

	struct PendingAreaEvent {
		SensorPair pair;
		PhysicsServer3D::AreaBodyStatus status = PhysicsServer3D::AREA_BODY_ADDED;
	};

	// End events can name shapes that were already destroyed, so pairs are resolved from begin time.
	struct SensorPairKey {
		uint64_t sensor = 0;
		uint64_t visitor = 0;

		static uint32_t hash(const SensorPairKey& p_key) {
			return hash_fmix32(hash_murmur3_one_64(p_key.visitor, hash_murmur3_one_64(p_key.sensor)));
		}

		bool operator==(const SensorPairKey& p_other) const {
			return sensor == p_other.sensor && visitor == p_other.visitor;
		}
	};

	void _call_body_queries();

	void _apply_area_overrides();

	void _step_joints(float p_step);

	void _update_hinge_motor_limits(float p_step);

	void _pull_body_events();

	void _pull_sensor_events();

	// Box3D sensors never see mesh or height field shapes, so areas query for those.
	void _pull_concave_overlaps();

	bool _begin_overlap(const SensorPairKey& p_key, b3ShapeId p_sensor, b3ShapeId p_visitor);

	void _end_overlap(const SensorPairKey& p_key);

	void _call_area_monitors();

	void _collect_debug_contacts();

	RID rid;
	b3WorldId world_id = b3_nullWorldId;
	b3BodyId world_anchor_body = b3_nullBodyId;
	Box3DPhysicsDirectSpaceState3D* direct_state = nullptr;
	Box3DAreaImpl3D* default_area = nullptr;

	HashSet<Box3DBodyImpl3D*> bodies;
	HashSet<Box3DAreaImpl3D*> areas;
	LocalVector<RID> stepped_joints;
	HashMap<uint64_t, HingeMotorLimit> hinge_motor_limits;

	HashMap<SensorPairKey, SensorPair, SensorPairKey> sensor_pairs;
	LocalVector<PendingAreaEvent> pending_area_events;
	LocalVector<SensorPairKey> concave_overlaps;
	LocalVector<SensorPairKey> previous_concave_overlaps;
	LocalVector<b3ShapeId> concave_hits;
	uint32_t step_count = 0;
	int32_t back_face_shape_count = 0;

	PackedVector3Array debug_contacts;
	LocalVector<b3ContactData> debug_contact_pairs;
	int32_t max_debug_contacts = 0;
	int32_t sub_step_count = 0;

	float last_step = 0.0f;
	bool active = false;
	bool flushing_queries = false;
};
