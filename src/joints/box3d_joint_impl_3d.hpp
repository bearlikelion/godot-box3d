#pragma once

#include <godot_cpp/classes/physics_server3d.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <box3d/id.h>
#include <box3d/math_functions.h>

using namespace godot;

#define BOX3D_WARN_IGNORED(m_value, m_default, m_name)                                          \
	if (!Math::is_equal_approx((real_t)(m_value), (real_t)(m_default))) {                       \
		WARN_PRINT_ONCE("Box3D: " m_name " has no Box3D equivalent and is ignored.");             \
	}

// Turns a joint frame's local Z onto the given axis.
b3Quat b3_joint_axis_to_z(int p_axis);

// Turns a joint frame's local X onto the given axis.
b3Quat b3_joint_axis_to_x(int p_axis);

class Box3DBodyImpl3D;

// Base for joint wrappers. Box3D joints are created eagerly against two
// live b3BodyIds (unlike Godot's PhysicsServer3D API, which allows _joint_make_* to be
// called with bodies that may not yet be attached to a space) so, similar to
// Box3DShapedObjectImpl3D, the b3JointId is only created once the endpoints have
// valid IDs in the same space; until then all construction state is cached here. An empty body B uses
// the space's shared, shapeless static body; its frame is in world coordinates.
class Box3DJointImpl3D {
public:
	virtual ~Box3DJointImpl3D();

	virtual PhysicsServer3D::JointType get_type() const { return PhysicsServer3D::JOINT_TYPE_MAX; }

	RID get_rid() const { return rid; }

	void set_rid(const RID& p_rid) { rid = p_rid; }

	Box3DBodyImpl3D* get_body_a() const { return body_a; }

	Box3DBodyImpl3D* get_body_b() const { return body_b; }

	b3JointId get_joint_id() const { return joint_id; }

	bool has_joint_id() const;

	bool is_collision_disabled() const { return collision_disabled; }

	void set_collision_disabled(bool p_disabled);

	const Transform3D& get_local_frame_a() const { return local_frame_a; }

	const Transform3D& get_local_frame_b() const { return local_frame_b; }

	// Applied to the live joint without rebuilding, so the solver keeps its warm start.
	void set_local_frame_a(const Transform3D& p_frame);

	void set_local_frame_b(const Transform3D& p_frame);

	// Called by the server once both bodies (or either body's space attachment) may have
	// changed, to (re)build the live b3JointId if both bodies now have a b3BodyId.
	void rebuild();

	// Body destruction invalidates the endpoint, not a request to attach to the world.
	void remove_body(Box3DBodyImpl3D* p_body);

	virtual Vector3 get_applied_force() const;

	virtual Vector3 get_applied_torque() const;

	int get_solver_priority() const { return solver_priority; }

	void set_solver_priority(int p_priority) { solver_priority = p_priority; }

	// Called before each step for joints registered with Box3DSpace3D::add_stepped_joint.
	virtual void pre_step(float p_step) {}

protected:
	Box3DJointImpl3D(Box3DBodyImpl3D* p_body_a, Box3DBodyImpl3D* p_body_b, const Transform3D& p_local_frame_a, const Transform3D& p_local_frame_b);

	virtual b3JointId _create_joint_id(b3WorldId p_world_id, b3BodyId p_body_a, b3BodyId p_body_b, b3Transform p_local_frame_a, b3Transform p_local_frame_b) = 0;

	void _destroy_joint_id();

	void _wake_bodies();

	Transform3D local_frame_a;
	Transform3D local_frame_b;

private:
	RID rid;
	Box3DBodyImpl3D* body_a = nullptr;
	Box3DBodyImpl3D* body_b = nullptr;
	b3JointId joint_id = b3_nullJointId;
	bool collision_disabled = false;
	int solver_priority = 1;
	bool endpoints_valid = true;
};
