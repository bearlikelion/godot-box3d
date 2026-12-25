#pragma once

#include "box3d_joint_impl_3d.hpp"

#include <godot_cpp/templates/local_vector.hpp>

#include <box3d/math_functions.h>

#include <cfloat>

// Box3D has no 6DOF joint, so this combines native joints chosen by which axes are locked.
class Box3DGeneric6DOFJointImpl3D final : public Box3DJointImpl3D {
public:
	using Param = PhysicsServer3D::G6DOFJointAxisParam;
	using Flag = PhysicsServer3D::G6DOFJointAxisFlag;

	Box3DGeneric6DOFJointImpl3D(Box3DBodyImpl3D* p_body_a, Box3DBodyImpl3D* p_body_b, const Transform3D& p_local_frame_a, const Transform3D& p_local_frame_b);

	~Box3DGeneric6DOFJointImpl3D() override;

	PhysicsServer3D::JointType get_type() const override { return PhysicsServer3D::JOINT_TYPE_6DOF; }

	real_t get_param(Vector3::Axis p_axis, Param p_param) const;

	void set_param(Vector3::Axis p_axis, Param p_param, real_t p_value);

	bool get_flag(Vector3::Axis p_axis, Flag p_flag) const;

	void set_flag(Vector3::Axis p_axis, Flag p_flag, bool p_enabled);

	void pre_step(float p_step) override;

	Vector3 get_applied_force() const override;

	Vector3 get_applied_torque() const override;

protected:
	b3JointId _create_joint_id(b3WorldId p_world_id, b3BodyId p_body_a, b3BodyId p_body_b, b3Transform p_local_frame_a, b3Transform p_local_frame_b) override;

private:
	enum class AxisState { FREE, LIMITED, LOCKED };

	// How the single axis left open by the native joint is driven.
	enum class NativeAxis { NONE, REVOLUTE, PRISMATIC };

	// One axis in Box3D's sign convention, where angular axes run opposite to Godot's.
	struct Axis {
		real_t lower = 0.0;
		real_t upper = 0.0;
		real_t motor_speed = 0.0;
		real_t motor_limit = FLT_MAX;
		real_t drive_limit = FLT_MAX;
		real_t stiffness = 0.0;
		real_t damping = 0.0;
		real_t equilibrium = 0.0;
		bool limit_enabled = false;
		bool motor_enabled = false;
		bool spring_enabled = false;
		bool drive_limit_set = false;

		AxisState get_state(bool p_angular) const;

		float get_motor_limit() const { return (float)(drive_limit_set ? drive_limit : motor_limit); }

		bool is_driven() const { return motor_enabled || spring_enabled; }

		bool is_spring_capped() const { return spring_enabled && drive_limit_set; }
	};

	static constexpr int ANGULAR = 3;

	void _change_axis(int p_axis, const Axis& p_new);

	void _destroy_parts();

	b3JointId _create_ball_parts(b3WorldId p_world_id, const b3JointDef& p_base);

	b3JointId _create_open_parts(b3WorldId p_world_id, const b3JointDef& p_base, int p_locked_angular, int p_open_angular);

	void _create_linear_part(b3WorldId p_world_id, const b3JointDef& p_base, int p_axis);

	void _apply_tuning();

	void _update_linear_parts();

	void _update_native_spring();

	void _solve_angular_axes(float p_step);

	void _aim_limit_part(int p_axis, const b3Vec3& p_jacobian, float p_angle);

	Axis axes[6];

	b3Transform frame_a{};
	b3Transform frame_b{};
	LocalVector<b3JointId> parts;
	b3JointId linear_parts[3] = {};
	b3JointId limit_parts[3] = {};
	float linear_reach[3] = {};
	bool solved_angular[3] = {};
	bool solve_angular_limits = false;
	int middle_axis = 0;
	NativeAxis native_axis = NativeAxis::NONE;
	int native_axis_index = 0;
	bool topology_dirty = false;
	bool tuning_dirty = false;
};
