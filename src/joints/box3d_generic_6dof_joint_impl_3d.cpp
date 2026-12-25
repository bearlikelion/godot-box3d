#include "box3d_generic_6dof_joint_impl_3d.hpp"

#include "../misc/type_conversions.hpp"
#include "../objects/box3d_body_impl_3d.hpp"
#include "../spaces/box3d_space_3d.hpp"

#include <box3d/box3d.h>

namespace {
// Added after Godot 4.3, so godot-cpp does not name them yet.
constexpr int LINEAR_DRIVE_FORCE_LIMIT = 22;
constexpr int ANGULAR_DRIVE_TORQUE_LIMIT = 23;

constexpr int ANGULAR_ITERATIONS = 4;
constexpr float ANGULAR_LIMIT_CORRECTION = 0.4f;
constexpr float MIN_SPRING_STIFFNESS = 1e-4f;
constexpr float MIN_EULER_COSINE = 0.02f;

struct Spring {
	float hertz;
	float damping_ratio;
};

// Box3D tunes springs by frequency, Godot by stiffness.
Spring spring_from_stiffness(real_t p_stiffness, real_t p_damping, float p_inverse_mass) {
	const float stiffness = MAX((float)p_stiffness, MIN_SPRING_STIFFNESS);
	const float omega = sqrtf(stiffness * p_inverse_mass);
	if (omega <= 0.0f) {
		return {0.0f, 0.0f};
	}
	return {omega / (2.0f * B3_PI), (float)p_damping * p_inverse_mass / (2.0f * omega)};
}

b3Vec3 unit_axis(int p_axis) {
	return b3Vec3{p_axis == 0 ? 1.0f : 0.0f, p_axis == 1 ? 1.0f : 0.0f, p_axis == 2 ? 1.0f : 0.0f};
}

template <typename TDef>
TDef with_base(TDef p_def, const b3JointDef& p_base) {
	p_def.base = p_base;
	return p_def;
}

// Only the joint handed back to the base class decides whether the bodies collide.
b3JointDef secondary(b3JointDef p_base) {
	p_base.collideConnected = true;
	return p_base;
}

b3JointDef turned(b3JointDef p_base, const b3Quat& p_rotation) {
	p_base.localFrameA.q = b3MulQuat(p_base.localFrameA.q, p_rotation);
	p_base.localFrameB.q = b3MulQuat(p_base.localFrameB.q, p_rotation);
	return p_base;
}
} // namespace

Box3DGeneric6DOFJointImpl3D::Box3DGeneric6DOFJointImpl3D(
		Box3DBodyImpl3D* p_body_a,
		Box3DBodyImpl3D* p_body_b,
		const Transform3D& p_local_frame_a,
		const Transform3D& p_local_frame_b) :
		Box3DJointImpl3D(p_body_a, p_body_b, p_local_frame_a, p_local_frame_b) {
}

Box3DGeneric6DOFJointImpl3D::~Box3DGeneric6DOFJointImpl3D() {
	_destroy_parts();
}

Box3DGeneric6DOFJointImpl3D::AxisState Box3DGeneric6DOFJointImpl3D::Axis::get_state(bool p_angular) const {
	if (!limit_enabled || lower > upper || (p_angular && lower <= -Math_PI && upper >= Math_PI)) {
		return AxisState::FREE;
	}
	return Math::is_equal_approx(lower, upper) ? AxisState::LOCKED : AxisState::LIMITED;
}

void Box3DGeneric6DOFJointImpl3D::_destroy_parts() {
	for (const b3JointId& part : parts) {
		if (b3Joint_IsValid(part)) {
			b3DestroyJoint(part, true);
		}
	}
	parts.clear();
	for (int i = 0; i < 3; i++) {
		linear_parts[i] = b3_nullJointId;
		limit_parts[i] = b3_nullJointId;
		solved_angular[i] = false;
	}
	solve_angular_limits = false;
	native_axis = NativeAxis::NONE;
}

b3JointId Box3DGeneric6DOFJointImpl3D::_create_joint_id(b3WorldId p_world_id, b3BodyId p_body_a, b3BodyId p_body_b, b3Transform p_local_frame_a, b3Transform p_local_frame_b) {
	_destroy_parts();
	get_body_a()->get_space()->add_stepped_joint(get_rid());

	frame_a = p_local_frame_a;
	frame_b = p_local_frame_b;

	int locked_linear = 0;
	int locked_angular = 0;
	int open_linear = 0;
	int open_angular = 0;
	Vector3 locked_angles;
	for (int i = 0; i < 3; i++) {
		if (axes[i].get_state(false) == AxisState::LOCKED) {
			locked_linear++;
			frame_a.p = b3MulAdd(frame_a.p, (float)axes[i].lower, b3RotateVector(p_local_frame_a.q, unit_axis(i)));
		} else {
			open_linear = i;
		}
		if (axes[ANGULAR + i].get_state(true) == AxisState::LOCKED) {
			locked_angular++;
			locked_angles[i] = axes[ANGULAR + i].lower;
		} else {
			open_angular = i;
		}
	}
	real_t tightest = Math_INF;
	for (int i = 0; i < 3; i++) {
		const Axis& axis = axes[ANGULAR + i];
		const AxisState state = axis.get_state(true);
		const bool held = state == AxisState::LOCKED && locked_angular >= 2;
		const real_t reach = held ? 0.0 : state == AxisState::FREE ? Math_TAU : MAX(ABS(axis.lower), ABS(axis.upper));
		if (reach < tightest) {
			tightest = reach;
			middle_axis = i;
		}
	}
	if (locked_angular >= 2) {
		// Turned on frame B so that frame A keeps the linear axes.
		frame_b.q = b3MulQuat(frame_b.q, godot_to_b3(Basis::from_euler(locked_angles).get_quaternion().inverse()));
	}

	b3JointDef base = b3DefaultWeldJointDef().base;
	base.bodyIdA = p_body_a;
	base.bodyIdB = p_body_b;
	base.localFrameA = frame_a;
	base.localFrameB = frame_b;

	b3JointId primary;
	if (locked_linear == 3 && locked_angular == 3) {
		const b3WeldJointDef def = with_base(b3DefaultWeldJointDef(), base);
		primary = b3CreateWeldJoint(p_world_id, &def);
	} else if (locked_linear == 3 && locked_angular == 2) {
		const b3RevoluteJointDef def = with_base(b3DefaultRevoluteJointDef(), turned(base, b3_joint_axis_to_z(open_angular)));
		primary = b3CreateRevoluteJoint(p_world_id, &def);
		native_axis = NativeAxis::REVOLUTE;
		native_axis_index = ANGULAR + open_angular;
	} else if (locked_linear == 3) {
		primary = _create_ball_parts(p_world_id, base);
	} else if (locked_linear == 2 && locked_angular == 3 && !axes[open_linear].is_spring_capped()) {
		// Prismatic joints cannot cap their spring force.
		const b3PrismaticJointDef def = with_base(b3DefaultPrismaticJointDef(), turned(base, b3_joint_axis_to_x(open_linear)));
		primary = b3CreatePrismaticJoint(p_world_id, &def);
		native_axis = NativeAxis::PRISMATIC;
		native_axis_index = open_linear;
	} else {
		primary = _create_open_parts(p_world_id, base, locked_angular, open_angular);
	}

	topology_dirty = false;
	tuning_dirty = true;
	return primary;
}

b3JointId Box3DGeneric6DOFJointImpl3D::_create_ball_parts(b3WorldId p_world_id, const b3JointDef& p_base) {
	b3JointId primary = b3_nullJointId;
	for (int i = 0; i < 3; i++) {
		const Axis& axis = axes[ANGULAR + i];
		solved_angular[i] = axis.is_driven();
		if (axis.get_state(true) == AxisState::FREE) {
			continue;
		}
		const bool is_primary = B3_IS_NULL(primary);
		b3SphericalJointDef def = with_base(b3DefaultSphericalJointDef(), is_primary ? p_base : secondary(p_base));
		def.enableTwistLimit = true;
		limit_parts[i] = b3CreateSphericalJoint(p_world_id, &def);
		if (is_primary) {
			primary = limit_parts[i];
		} else {
			parts.push_back(limit_parts[i]);
		}
	}
	if (B3_IS_NULL(primary)) {
		const b3SphericalJointDef def = with_base(b3DefaultSphericalJointDef(), p_base);
		primary = b3CreateSphericalJoint(p_world_id, &def);
	}
	return primary;
}

b3JointId Box3DGeneric6DOFJointImpl3D::_create_open_parts(b3WorldId p_world_id, const b3JointDef& p_base, int p_locked_angular, int p_open_angular) {
	const int free_axis = p_locked_angular == 2 ? p_open_angular : Vector3::AXIS_Z;
	b3MotionLockJointDef lock = with_base(b3DefaultMotionLockJointDef(), turned(p_base, b3_joint_axis_to_z(free_axis)));
	lock.lockLinearX = axes[(free_axis + 1) % 3].get_state(false) == AxisState::LOCKED;
	lock.lockLinearY = axes[(free_axis + 2) % 3].get_state(false) == AxisState::LOCKED;
	lock.lockLinearZ = axes[free_axis].get_state(false) == AxisState::LOCKED;
	lock.lockAngularXY = p_locked_angular >= 2;
	const b3JointId primary = b3CreateMotionLockJoint(p_world_id, &lock);

	if (p_locked_angular == 3) {
		b3MotionLockJointDef last = with_base(
				b3DefaultMotionLockJointDef(), turned(secondary(p_base), b3_joint_axis_to_z(Vector3::AXIS_X)));
		last.lockAngularXY = true;
		parts.push_back(b3CreateMotionLockJoint(p_world_id, &last));
	}

	solve_angular_limits = true;
	for (int i = 0; i < 3; i++) {
		if (axes[i].get_state(false) == AxisState::LIMITED || (axes[i].get_state(false) == AxisState::FREE && axes[i].is_driven())) {
			_create_linear_part(p_world_id, p_base, i);
		}
		const Axis& angular = axes[ANGULAR + i];
		const bool held = p_locked_angular >= 2 && angular.get_state(true) == AxisState::LOCKED;
		solved_angular[i] = !held && (angular.get_state(true) != AxisState::FREE || angular.is_driven());
	}
	return primary;
}

// Measured from an anchor far down the axis, a distance joint acts on that axis alone.
void Box3DGeneric6DOFJointImpl3D::_create_linear_part(b3WorldId p_world_id, const b3JointDef& p_base, int p_axis) {
	const Axis& axis = axes[p_axis];
	real_t extent = ABS(axis.equilibrium);
	if (axis.get_state(false) == AxisState::LIMITED) {
		extent = MAX(extent, MAX(ABS(axis.lower), ABS(axis.upper)));
	}
	linear_reach[p_axis] = (float)(10.0 + 2.0 * extent);

	b3DistanceJointDef def = with_base(b3DefaultDistanceJointDef(), secondary(p_base));
	def.base.localFrameA.p = b3MulSub(frame_a.p, linear_reach[p_axis], b3RotateVector(frame_a.q, unit_axis(p_axis)));
	def.length = linear_reach[p_axis];
	// A distance joint without a spring is rigid, so zero hertz is what leaves the axis open.
	def.enableSpring = true;
	def.hertz = 0.0f;
	linear_parts[p_axis] = b3CreateDistanceJoint(p_world_id, &def);
	parts.push_back(linear_parts[p_axis]);
}

void Box3DGeneric6DOFJointImpl3D::_apply_tuning() {
	for (int i = 0; i < 3; i++) {
		const b3JointId id = linear_parts[i];
		if (B3_IS_NULL(id)) {
			continue;
		}
		const Axis& axis = axes[i];
		const float reach = linear_reach[i];
		const bool limited = axis.get_state(false) == AxisState::LIMITED;
		const float spring_limit = axis.drive_limit_set ? (float)axis.drive_limit : FLT_MAX;
		b3DistanceJoint_SetLength(id, reach + (float)axis.equilibrium);
		b3DistanceJoint_EnableLimit(id, limited);
		if (limited) {
			b3DistanceJoint_SetLengthRange(id, reach + (float)axis.lower, reach + (float)axis.upper);
		}
		b3DistanceJoint_SetSpringForceRange(id, -spring_limit, spring_limit);
		b3DistanceJoint_EnableMotor(id, axis.motor_enabled);
		b3DistanceJoint_SetMotorSpeed(id, (float)axis.motor_speed);
		b3DistanceJoint_SetMaxMotorForce(id, axis.get_motor_limit());
	}

	const Axis& axis = axes[native_axis_index];
	const b3JointId id = get_joint_id();
	if (native_axis == NativeAxis::REVOLUTE) {
		const bool limited = axis.get_state(true) == AxisState::LIMITED;
		b3RevoluteJoint_EnableLimit(id, limited);
		if (limited) {
			b3RevoluteJoint_SetLimits(id, (float)axis.lower, (float)axis.upper);
		}
		b3RevoluteJoint_EnableMotor(id, axis.motor_enabled);
		b3RevoluteJoint_SetMotorSpeed(id, (float)axis.motor_speed);
		b3RevoluteJoint_SetMaxMotorTorque(id, axis.get_motor_limit());
		b3RevoluteJoint_EnableSpring(id, axis.spring_enabled);
		b3RevoluteJoint_SetTargetAngle(id, (float)axis.equilibrium);
		b3RevoluteJoint_SetMaxSpringTorque(id, axis.drive_limit_set ? (float)axis.drive_limit : FLT_MAX);
	} else if (native_axis == NativeAxis::PRISMATIC) {
		const bool limited = axis.get_state(false) == AxisState::LIMITED;
		b3PrismaticJoint_EnableLimit(id, limited);
		if (limited) {
			b3PrismaticJoint_SetLimits(id, (float)axis.lower, (float)axis.upper);
		}
		b3PrismaticJoint_EnableMotor(id, axis.motor_enabled);
		b3PrismaticJoint_SetMotorSpeed(id, (float)axis.motor_speed);
		b3PrismaticJoint_SetMaxMotorForce(id, axis.get_motor_limit());
		b3PrismaticJoint_EnableSpring(id, axis.spring_enabled);
		b3PrismaticJoint_SetTargetTranslation(id, (float)axis.equilibrium);
	}
	tuning_dirty = false;
}

void Box3DGeneric6DOFJointImpl3D::_update_linear_parts() {
	const b3BodyId body_a = b3Joint_GetBodyA(get_joint_id());
	const b3BodyId body_b = b3Joint_GetBodyB(get_joint_id());
	const b3WorldTransform transform_a = b3Body_GetTransform(body_a);
	const b3WorldTransform transform_b = b3Body_GetTransform(body_b);
	const b3Vec3 anchor_b = b3TransformPoint(transform_b, frame_b.p);
	const b3Vec3 offset = b3Sub(b3InvTransformPoint(transform_a, anchor_b), frame_a.p);

	for (int i = 0; i < 3; i++) {
		if (B3_IS_NULL(linear_parts[i])) {
			continue;
		}
		// Keep the far anchor level with body B so sideways travel does not count as axial.
		const b3Vec3 axis = b3RotateVector(frame_a.q, unit_axis(i));
		const b3Vec3 sideways = b3MulSub(offset, b3Dot(offset, axis), axis);
		b3Transform frame = frame_a;
		frame.p = b3MulSub(b3Add(frame_a.p, sideways), linear_reach[i], axis);
		b3Joint_SetLocalFrameA(linear_parts[i], frame);

		if (!axes[i].spring_enabled) {
			continue;
		}
		const b3Vec3 world_axis = b3RotateVector(transform_a.q, axis);
		const b3Vec3 arm_a = b3Cross(b3Sub(anchor_b, b3Body_GetWorldCenter(body_a)), world_axis);
		const b3Vec3 arm_b = b3Cross(b3Sub(anchor_b, b3Body_GetWorldCenter(body_b)), world_axis);
		const float inverse_mass = b3Body_GetInverseMass(body_a) + b3Body_GetInverseMass(body_b) +
				b3Dot(arm_a, b3MulMV(b3Body_GetWorldInverseRotationalInertia(body_a), arm_a)) +
				b3Dot(arm_b, b3MulMV(b3Body_GetWorldInverseRotationalInertia(body_b), arm_b));
		const Spring spring = spring_from_stiffness(axes[i].stiffness, axes[i].damping, inverse_mass);
		b3DistanceJoint_SetSpringHertz(linear_parts[i], spring.hertz);
		b3DistanceJoint_SetSpringDampingRatio(linear_parts[i], spring.damping_ratio);
	}
}

void Box3DGeneric6DOFJointImpl3D::_update_native_spring() {
	const Axis& axis = axes[native_axis_index];
	if (native_axis == NativeAxis::NONE || !axis.spring_enabled) {
		return;
	}
	const b3JointId id = get_joint_id();
	const b3BodyId body_a = b3Joint_GetBodyA(id);
	const b3BodyId body_b = b3Joint_GetBodyB(id);
	if (native_axis == NativeAxis::REVOLUTE) {
		const b3Quat frame = b3MulQuat(b3Body_GetRotation(body_a), frame_a.q);
		const b3Vec3 world_axis = b3RotateVector(frame, unit_axis(native_axis_index - ANGULAR));
		const b3Matrix3 inverse_inertia = b3AddMM(
				b3Body_GetWorldInverseRotationalInertia(body_a), b3Body_GetWorldInverseRotationalInertia(body_b));
		const float inverse_mass = b3Dot(world_axis, b3MulMV(inverse_inertia, world_axis));
		const Spring spring = spring_from_stiffness(axis.stiffness, axis.damping, inverse_mass);
		b3RevoluteJoint_SetSpringHertz(id, spring.hertz);
		b3RevoluteJoint_SetSpringDampingRatio(id, spring.damping_ratio);
	} else {
		const float inverse_mass = b3Body_GetInverseMass(body_a) + b3Body_GetInverseMass(body_b);
		const Spring spring = spring_from_stiffness(axis.stiffness, axis.damping, inverse_mass);
		b3PrismaticJoint_SetSpringHertz(id, spring.hertz);
		b3PrismaticJoint_SetSpringDampingRatio(id, spring.damping_ratio);
	}
}

// Turns the part's twist axis onto the axis being limited, with the current angle as zero twist.
void Box3DGeneric6DOFJointImpl3D::_aim_limit_part(int p_axis, const b3Vec3& p_jacobian, float p_angle) {
	const b3JointId id = limit_parts[p_axis];
	const Axis& axis = axes[ANGULAR + p_axis];
	const float length = b3Length(p_jacobian);
	const b3Quat aim = b3ComputeQuatBetweenUnitVectors(b3Vec3_axisZ, b3MulSV(1.0f / length, p_jacobian));
	const b3Quat rotation_a = b3Body_GetRotation(b3Joint_GetBodyA(id));
	const b3Quat rotation_b = b3Body_GetRotation(b3Joint_GetBodyB(id));
	b3Joint_SetLocalFrameA(id, b3Transform{frame_a.p, b3InvMulQuat(rotation_a, aim)});
	b3Joint_SetLocalFrameB(id, b3Transform{frame_b.p, b3InvMulQuat(rotation_b, aim)});
	b3SphericalJoint_SetTwistLimits(id, ((float)axis.lower - p_angle) / length, ((float)axis.upper - p_angle) / length);
}

void Box3DGeneric6DOFJointImpl3D::_solve_angular_axes(float p_step) {
	const b3BodyId body_a = b3Joint_GetBodyA(get_joint_id());
	const b3BodyId body_b = b3Joint_GetBodyB(get_joint_id());
	const b3Matrix3 inertia_a = b3Body_GetWorldInverseRotationalInertia(body_a);
	const b3Matrix3 inertia_b = b3Body_GetWorldInverseRotationalInertia(body_b);
	const b3Matrix3 inertia = b3AddMM(inertia_a, inertia_b);
	const b3Quat rotation_a = b3MulQuat(b3Body_GetRotation(body_a), frame_a.q);
	const b3Quat rotation_b = b3MulQuat(b3Body_GetRotation(body_b), frame_b.q);

	struct Row {
		b3Vec3 jacobian = b3Vec3_zero;
		float angle = 0.0f;
		float inverse_mass = 0.0f;
		float lower = 0.0f;
		float upper = 0.0f;
		float motor = 0.0f;
		float spring = 0.0f;
	};
	Row rows[3];

	// Euler angles: the first axis is fixed to body A, the last to body B, and only the middle one is singular.
	const int middle = middle_axis;
	const int first = (middle + 1) % 3;
	const int last = (middle + 2) % 3;
	const b3Vec3 first_axis = b3RotateVector(rotation_a, unit_axis(first));
	const b3Vec3 last_axis = b3RotateVector(rotation_b, unit_axis(last));
	const b3Vec3 cross = b3Cross(first_axis, last_axis);
	const float cosine = b3Length(cross);
	if (cosine < MIN_EULER_COSINE) {
		return;
	}
	const b3Vec3 middle_direction = b3MulSV(1.0f / cosine, cross);
	rows[middle].jacobian = middle_direction;
	rows[middle].angle = b3Atan2(-b3Dot(first_axis, last_axis), cosine);
	rows[first].jacobian = b3MulSV(1.0f / cosine, b3Cross(last_axis, middle_direction));
	rows[first].angle = b3Atan2(b3Dot(last_axis, b3RotateVector(rotation_a, unit_axis(middle))),
			b3Dot(last_axis, b3RotateVector(rotation_a, unit_axis(last))));
	rows[last].jacobian = b3MulSV(1.0f / cosine, b3Cross(middle_direction, first_axis));
	rows[last].angle = b3Atan2(b3Dot(first_axis, b3RotateVector(rotation_b, unit_axis(middle))),
			b3Dot(first_axis, b3RotateVector(rotation_b, unit_axis(first))));
	for (int i = 0; i < 3; i++) {
		if (solved_angular[i]) {
			rows[i].inverse_mass = b3Dot(rows[i].jacobian, b3MulMV(inertia, rows[i].jacobian));
		}
		if (B3_IS_NON_NULL(limit_parts[i])) {
			_aim_limit_part(i, rows[i].jacobian, rows[i].angle);
		}
	}

	b3Vec3 velocity = b3Sub(b3Body_GetAngularVelocity(body_b), b3Body_GetAngularVelocity(body_a));
	b3Vec3 impulse = b3Vec3_zero;
	const auto apply = [&](const Row& p_row, float p_impulse) {
		impulse = b3MulAdd(impulse, p_impulse, p_row.jacobian);
		velocity = b3MulAdd(velocity, p_impulse, b3MulMV(inertia, p_row.jacobian));
	};

	for (int iteration = 0; iteration < ANGULAR_ITERATIONS; iteration++) {
		for (int i = 0; i < 3; i++) {
			Row& row = rows[i];
			if (row.inverse_mass <= 0.0f) {
				continue;
			}
			const Axis& axis = axes[ANGULAR + i];
			if (axis.spring_enabled) {
				// Implicit in both terms, so a stiff spring stays stable at one solve per step.
				const float softness = 1.0f / (p_step * ((float)axis.damping + p_step * (float)axis.stiffness) + FLT_EPSILON);
				const float bias = (row.angle - (float)axis.equilibrium) * p_step * (float)axis.stiffness * softness;
				const float limit = axis.drive_limit_set ? (float)axis.drive_limit * p_step : FLT_MAX;
				const float previous = row.spring;
				const float change = -(b3Dot(velocity, row.jacobian) + bias + softness * previous) / (row.inverse_mass + softness);
				row.spring = b3ClampFloat(previous + change, -limit, limit);
				apply(row, row.spring - previous);
			}
			if (axis.motor_enabled) {
				const float limit = axis.get_motor_limit() * p_step;
				const float previous = row.motor;
				const float change = ((float)axis.motor_speed - b3Dot(velocity, row.jacobian)) / row.inverse_mass;
				row.motor = b3ClampFloat(previous + change, -limit, limit);
				apply(row, row.motor - previous);
			}
			if (solve_angular_limits && axis.get_state(true) != AxisState::FREE) {
				const float below = row.angle - (float)axis.lower;
				const float lower_bias = below * (below > 0.0f ? 1.0f : ANGULAR_LIMIT_CORRECTION) / p_step;
				float previous = row.lower;
				row.lower = MAX(0.0f, previous - (b3Dot(velocity, row.jacobian) + lower_bias) / row.inverse_mass);
				apply(row, row.lower - previous);

				const float above = (float)axis.upper - row.angle;
				const float upper_bias = above * (above > 0.0f ? 1.0f : ANGULAR_LIMIT_CORRECTION) / p_step;
				previous = row.upper;
				row.upper = MAX(0.0f, previous + (b3Dot(velocity, row.jacobian) - upper_bias) / row.inverse_mass);
				apply(row, previous - row.upper);
			}
		}
	}

	b3Body_ApplyAngularImpulse(body_a, b3Neg(impulse), false);
	b3Body_ApplyAngularImpulse(body_b, impulse, false);
}

void Box3DGeneric6DOFJointImpl3D::pre_step(float p_step) {
	if (topology_dirty) {
		rebuild();
	}
	if (!has_joint_id()) {
		return;
	}
	if (tuning_dirty) {
		_apply_tuning();
		b3Joint_WakeBodies(get_joint_id());
	}
	if (p_step <= 0.0f || !b3Joint_IsAwake(get_joint_id())) {
		return;
	}
	_update_linear_parts();
	_update_native_spring();
	for (int i = 0; i < 3; i++) {
		if (solved_angular[i] || B3_IS_NON_NULL(limit_parts[i])) {
			_solve_angular_axes(p_step);
			break;
		}
	}
}

void Box3DGeneric6DOFJointImpl3D::_change_axis(int p_axis, const Axis& p_new) {
	const bool angular = p_axis >= ANGULAR;
	const Axis& old = axes[p_axis];
	const AxisState state = p_new.get_state(angular);
	if (state != old.get_state(angular) || p_new.motor_enabled != old.motor_enabled ||
			p_new.spring_enabled != old.spring_enabled || p_new.is_spring_capped() != old.is_spring_capped() ||
			p_new.lower != old.lower || p_new.upper != old.upper) {
		topology_dirty = true;
	}
	tuning_dirty = true;
	axes[p_axis] = p_new;
}

real_t Box3DGeneric6DOFJointImpl3D::get_param(Vector3::Axis p_axis, Param p_param) const {
	const Axis& linear = axes[p_axis];
	const Axis& angular = axes[ANGULAR + p_axis];
	switch ((int)p_param) {
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_LOWER_LIMIT:
			return linear.lower;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_UPPER_LIMIT:
			return linear.upper;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_LIMIT_SOFTNESS:
			return 0.7;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_RESTITUTION:
			return 0.5;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_DAMPING:
			return 1.0;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_MOTOR_TARGET_VELOCITY:
			return linear.motor_speed;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_MOTOR_FORCE_LIMIT:
			return linear.motor_limit;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_SPRING_STIFFNESS:
			return linear.stiffness;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_SPRING_DAMPING:
			return linear.damping;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_SPRING_EQUILIBRIUM_POINT:
			return linear.equilibrium;
		case LINEAR_DRIVE_FORCE_LIMIT:
			return linear.drive_limit;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_LOWER_LIMIT:
			return 0.0 - angular.upper;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_UPPER_LIMIT:
			return 0.0 - angular.lower;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_LIMIT_SOFTNESS:
			return 0.5;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_DAMPING:
			return 1.0;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_RESTITUTION:
			return 0.0;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_FORCE_LIMIT:
			return 0.0;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_ERP:
			return 0.5;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_MOTOR_TARGET_VELOCITY:
			return 0.0 - angular.motor_speed;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_MOTOR_FORCE_LIMIT:
			return angular.motor_limit;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_SPRING_STIFFNESS:
			return angular.stiffness;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_SPRING_DAMPING:
			return angular.damping;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_SPRING_EQUILIBRIUM_POINT:
			return 0.0 - angular.equilibrium;
		case ANGULAR_DRIVE_TORQUE_LIMIT:
			return angular.drive_limit;
		default:
			return 0.0;
	}
}

void Box3DGeneric6DOFJointImpl3D::set_param(Vector3::Axis p_axis, Param p_param, real_t p_value) {
	if (get_param(p_axis, p_param) == p_value && (int)p_param < LINEAR_DRIVE_FORCE_LIMIT) {
		return;
	}
	Axis linear = axes[p_axis];
	Axis angular = axes[ANGULAR + p_axis];
	switch ((int)p_param) {
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_LOWER_LIMIT:
			linear.lower = p_value;
			break;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_UPPER_LIMIT:
			linear.upper = p_value;
			break;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_MOTOR_TARGET_VELOCITY:
			linear.motor_speed = p_value;
			break;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_MOTOR_FORCE_LIMIT:
			linear.motor_limit = MAX(p_value, (real_t)0.0);
			break;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_SPRING_STIFFNESS:
			linear.stiffness = MAX(p_value, (real_t)0.0);
			break;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_SPRING_DAMPING:
			linear.damping = MAX(p_value, (real_t)0.0);
			break;
		case PhysicsServer3D::G6DOF_JOINT_LINEAR_SPRING_EQUILIBRIUM_POINT:
			linear.equilibrium = p_value;
			break;
		case LINEAR_DRIVE_FORCE_LIMIT:
			linear.drive_limit = MAX(p_value, (real_t)0.0);
			linear.drive_limit_set = true;
			break;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_LOWER_LIMIT:
			angular.upper = -p_value;
			break;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_UPPER_LIMIT:
			angular.lower = -p_value;
			break;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_MOTOR_TARGET_VELOCITY:
			angular.motor_speed = -p_value;
			break;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_MOTOR_FORCE_LIMIT:
			angular.motor_limit = MAX(p_value, (real_t)0.0);
			break;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_SPRING_STIFFNESS:
			angular.stiffness = MAX(p_value, (real_t)0.0);
			break;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_SPRING_DAMPING:
			angular.damping = MAX(p_value, (real_t)0.0);
			break;
		case PhysicsServer3D::G6DOF_JOINT_ANGULAR_SPRING_EQUILIBRIUM_POINT:
			angular.equilibrium = -p_value;
			break;
		case ANGULAR_DRIVE_TORQUE_LIMIT:
			angular.drive_limit = MAX(p_value, (real_t)0.0);
			angular.drive_limit_set = true;
			break;
		default:
			WARN_PRINT_ONCE("Box3D: Generic6DOFJoint3D's softness, restitution, damping, ERP and angular force limit have no Box3D equivalent and are ignored.");
			return;
	}
	_change_axis(p_axis, linear);
	_change_axis(ANGULAR + p_axis, angular);
}

bool Box3DGeneric6DOFJointImpl3D::get_flag(Vector3::Axis p_axis, Flag p_flag) const {
	const Axis& linear = axes[p_axis];
	const Axis& angular = axes[ANGULAR + p_axis];
	switch (p_flag) {
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_LINEAR_LIMIT:
			return linear.limit_enabled;
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_ANGULAR_LIMIT:
			return angular.limit_enabled;
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_ANGULAR_SPRING:
			return angular.spring_enabled;
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_LINEAR_SPRING:
			return linear.spring_enabled;
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_MOTOR:
			return angular.motor_enabled;
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_LINEAR_MOTOR:
			return linear.motor_enabled;
		default:
			return false;
	}
}

void Box3DGeneric6DOFJointImpl3D::set_flag(Vector3::Axis p_axis, Flag p_flag, bool p_enabled) {
	if (get_flag(p_axis, p_flag) == p_enabled) {
		return;
	}
	Axis linear = axes[p_axis];
	Axis angular = axes[ANGULAR + p_axis];
	switch (p_flag) {
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_LINEAR_LIMIT:
			linear.limit_enabled = p_enabled;
			break;
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_ANGULAR_LIMIT:
			angular.limit_enabled = p_enabled;
			break;
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_ANGULAR_SPRING:
			angular.spring_enabled = p_enabled;
			break;
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_LINEAR_SPRING:
			linear.spring_enabled = p_enabled;
			break;
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_MOTOR:
			angular.motor_enabled = p_enabled;
			break;
		case PhysicsServer3D::G6DOF_JOINT_FLAG_ENABLE_LINEAR_MOTOR:
			linear.motor_enabled = p_enabled;
			break;
		default:
			return;
	}
	_change_axis(p_axis, linear);
	_change_axis(ANGULAR + p_axis, angular);
}

Vector3 Box3DGeneric6DOFJointImpl3D::get_applied_force() const {
	Vector3 total = Box3DJointImpl3D::get_applied_force();
	for (const b3JointId& part : parts) {
		if (b3Joint_IsValid(part)) {
			total += b3_to_godot(b3Joint_GetConstraintForce(part));
		}
	}
	return total;
}

Vector3 Box3DGeneric6DOFJointImpl3D::get_applied_torque() const {
	Vector3 total = Box3DJointImpl3D::get_applied_torque();
	for (const b3JointId& part : parts) {
		if (b3Joint_IsValid(part)) {
			total += b3_to_godot(b3Joint_GetConstraintTorque(part));
		}
	}
	return total;
}
