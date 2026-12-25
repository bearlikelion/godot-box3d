#include "box3d_cone_twist_joint_impl_3d.hpp"

#include <box3d/box3d.h>

namespace {
// Box3D clamps wider limits to these, so anything wider is left free instead.
constexpr real_t MAX_SWING_SPAN = Math_PI * 0.5;
constexpr real_t MAX_TWIST_SPAN = Math_PI * 0.99;
} // namespace

Box3DConeTwistJointImpl3D::Box3DConeTwistJointImpl3D(
		Box3DBodyImpl3D* p_body_a,
		Box3DBodyImpl3D* p_body_b,
		const Transform3D& p_local_frame_a,
		const Transform3D& p_local_frame_b) :
		Box3DJointImpl3D(p_body_a, p_body_b, p_local_frame_a, p_local_frame_b) {
}

b3JointId Box3DConeTwistJointImpl3D::_create_joint_id(b3WorldId p_world_id, b3BodyId p_body_a, b3BodyId p_body_b, b3Transform p_local_frame_a, b3Transform p_local_frame_b) {
	const b3Quat twist_to_z = b3_joint_axis_to_z(Vector3::AXIS_X);
	b3SphericalJointDef def = b3DefaultSphericalJointDef();
	def.base.bodyIdA = p_body_a;
	def.base.bodyIdB = p_body_b;
	def.base.localFrameA = b3Transform{p_local_frame_a.p, b3MulQuat(p_local_frame_a.q, twist_to_z)};
	def.base.localFrameB = b3Transform{p_local_frame_b.p, b3MulQuat(p_local_frame_b.q, twist_to_z)};
	def.enableConeLimit = swing_span >= 0.0 && swing_span <= MAX_SWING_SPAN;
	def.coneAngle = (float)CLAMP(swing_span, (real_t)0.0, MAX_SWING_SPAN);
	def.enableTwistLimit = twist_span >= 0.0 && twist_span <= MAX_TWIST_SPAN;
	def.upperTwistAngle = (float)CLAMP(twist_span, (real_t)0.0, MAX_TWIST_SPAN);
	def.lowerTwistAngle = -def.upperTwistAngle;
	return b3CreateSphericalJoint(p_world_id, &def);
}

real_t Box3DConeTwistJointImpl3D::get_param(Param p_param) const {
	switch (p_param) {
		case PhysicsServer3D::CONE_TWIST_JOINT_SWING_SPAN:
			return swing_span;
		case PhysicsServer3D::CONE_TWIST_JOINT_TWIST_SPAN:
			return twist_span;
		case PhysicsServer3D::CONE_TWIST_JOINT_BIAS:
			return bias;
		case PhysicsServer3D::CONE_TWIST_JOINT_SOFTNESS:
			return softness;
		case PhysicsServer3D::CONE_TWIST_JOINT_RELAXATION:
			return relaxation;
		default:
			return 0.0;
	}
}

void Box3DConeTwistJointImpl3D::set_param(Param p_param, real_t p_value) {
	switch (p_param) {
		case PhysicsServer3D::CONE_TWIST_JOINT_SWING_SPAN:
			swing_span = p_value;
			_apply_limits();
			break;
		case PhysicsServer3D::CONE_TWIST_JOINT_TWIST_SPAN:
			twist_span = p_value;
			_apply_limits();
			break;
		case PhysicsServer3D::CONE_TWIST_JOINT_BIAS:
			bias = p_value;
			BOX3D_WARN_IGNORED(p_value, 0.3, "ConeTwistJoint3D's bias");
			break;
		case PhysicsServer3D::CONE_TWIST_JOINT_SOFTNESS:
			softness = p_value;
			BOX3D_WARN_IGNORED(p_value, 0.8, "ConeTwistJoint3D's softness");
			break;
		case PhysicsServer3D::CONE_TWIST_JOINT_RELAXATION:
			relaxation = p_value;
			BOX3D_WARN_IGNORED(p_value, 1.0, "ConeTwistJoint3D's relaxation");
			break;
		default:
			break;
	}
}

void Box3DConeTwistJointImpl3D::_apply_limits() {
	if (!has_joint_id()) {
		return;
	}
	const b3JointId id = get_joint_id();
	const bool limit_swing = swing_span >= 0.0 && swing_span <= MAX_SWING_SPAN;
	const bool limit_twist = twist_span >= 0.0 && twist_span <= MAX_TWIST_SPAN;
	b3SphericalJoint_EnableConeLimit(id, limit_swing);
	if (limit_swing) {
		b3SphericalJoint_SetConeLimit(id, (float)swing_span);
	}
	b3SphericalJoint_EnableTwistLimit(id, limit_twist);
	if (limit_twist) {
		b3SphericalJoint_SetTwistLimits(id, (float)-twist_span, (float)twist_span);
	}
	b3Joint_WakeBodies(id);
}
