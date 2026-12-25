class_name JointParityTest
extends SceneTree

const SPACING: float = 20.0

var failures: int = 0
var next_x: float = 0.0
var pending: int = 0


func _initialize() -> void:
	call_deferred("_run")


func _run() -> void:
	for check: Callable in [
		_check_pin_swings, _check_hinge_direction, _check_cone_twist,
		_check_sixdof_linear_limit.bind(0), _check_sixdof_linear_limit.bind(1),
		_check_sixdof_linear_limit.bind(2), _check_sixdof_angular_limit.bind(0),
		_check_sixdof_angular_limit.bind(1), _check_sixdof_angular_limit.bind(2),
		_check_sixdof_drives, _check_sixdof_free_axis, _check_sixdof_runtime_changes,
		_check_one_body.bind("node_a"), _check_one_body.bind("node_b"),
		_check_freed_body.bind(Generic6DOFJoint3D.new(), "linear_limit_x/upper_distance"),
		_check_freed_body.bind(ConeTwistJoint3D.new(), "swing_span"),
	]:
		_start(check)
	while pending > 0:
		await physics_frame
	if failures == 0:
		print("RESULT: PASS - joints hold Godot's limits, directions and drives")
	else:
		print("RESULT: FAIL - ", failures, " joint assertion(s) failed")
	quit(1 if failures > 0 else 0)


func _start(p_check: Callable) -> void:
	pending += 1
	await p_check.call()
	pending -= 1


func _check_pin_swings() -> void:
	var pin: PinJoint3D = PinJoint3D.new()
	var body: RigidBody3D = _attach(pin, Vector3(1, 0, 0))
	body.gravity_scale = 1.0
	var lowest: float = 0.0
	for tick: int in 90:
		await physics_frame
		lowest = minf(lowest, body.position.y)
	_check(lowest < -0.95, "a pinned body swings down freely (%.3f)" % lowest)


func _check_hinge_direction() -> void:
	var hinge: HingeJoint3D = HingeJoint3D.new()
	var body: RigidBody3D = _attach(hinge)
	hinge.set_flag(HingeJoint3D.FLAG_ENABLE_MOTOR, true)
	hinge.set_param(HingeJoint3D.PARAM_MOTOR_TARGET_VELOCITY, 1.0)
	hinge.set_param(HingeJoint3D.PARAM_MOTOR_MAX_IMPULSE, 100.0)
	await _ticks(30)
	_near(body.angular_velocity.z, -1.0, 0.05, "a positive hinge motor turns the way Godot's does")
	hinge.set_flag(HingeJoint3D.FLAG_ENABLE_MOTOR, false)
	hinge.set_flag(HingeJoint3D.FLAG_USE_LIMIT, true)
	hinge.set_param(HingeJoint3D.PARAM_LIMIT_LOWER, -0.75)
	hinge.set_param(HingeJoint3D.PARAM_LIMIT_UPPER, 0.25)
	await _push(body, Vector3(0, 0, 2))
	_near(body.rotation.z, 0.75, 0.03, "the lower hinge limit stops counterclockwise rotation")
	await _push(body, Vector3(0, 0, -2))
	_near(body.rotation.z, -0.25, 0.03, "the upper hinge limit stops clockwise rotation")


func _check_cone_twist() -> void:
	var cone: ConeTwistJoint3D = ConeTwistJoint3D.new()
	cone.set_param(ConeTwistJoint3D.PARAM_SWING_SPAN, 0.5)
	cone.set_param(ConeTwistJoint3D.PARAM_TWIST_SPAN, 0.8)
	var body: RigidBody3D = _attach(cone)
	await _push(body, Vector3(2, 0, 0))
	_near(body.rotation.x, 0.8, 0.03, "twist span limits rotation about the joint's X axis")
	body.angular_velocity = Vector3.ZERO
	body.rotation = Vector3.ZERO
	await _push(body, Vector3(0, 2, 0))
	_near(body.rotation.y, 0.5, 0.03, "swing span limits rotation away from the joint's X axis")
	_near(body.position.distance_to(cone.position), 0.0, 0.01, "a cone twist joint holds its anchor")


func _check_sixdof_linear_limit(p_axis: int) -> void:
	var letter: String = "xyz"[p_axis]
	var joint: Generic6DOFJoint3D = Generic6DOFJoint3D.new()
	joint.set("linear_limit_%s/lower_distance" % letter, -0.5)
	joint.set("linear_limit_%s/upper_distance" % letter, 1.0)
	var body: RigidBody3D = _attach(joint)
	body.constant_force[p_axis] = 10.0
	await _ticks(90)
	_near((body.position - joint.position)[p_axis], 1.0, 0.02, "%s upper distance" % letter)
	body.constant_force[p_axis] = -10.0
	await _ticks(90)
	_near((body.position - joint.position)[p_axis], -0.5, 0.02, "%s lower distance" % letter)


func _check_sixdof_angular_limit(p_axis: int) -> void:
	var letter: String = "xyz"[p_axis]
	var joint: Generic6DOFJoint3D = Generic6DOFJoint3D.new()
	joint.set("angular_limit_%s/lower_angle" % letter, -0.3)
	joint.set("angular_limit_%s/upper_angle" % letter, 0.6)
	var body: RigidBody3D = _attach(joint)
	var torque: Vector3 = Vector3.ZERO
	torque[p_axis] = 2.0
	await _push(body, torque)
	_near(body.rotation[p_axis], 0.3, 0.03, "%s lower angle" % letter)
	await _push(body, -torque)
	_near(body.rotation[p_axis], -0.6, 0.03, "%s upper angle" % letter)


func _check_sixdof_drives() -> void:
	var motor: Generic6DOFJoint3D = Generic6DOFJoint3D.new()
	motor.set("linear_limit_x/enabled", false)
	motor.set("linear_motor_x/enabled", true)
	motor.set("linear_motor_x/target_velocity", 1.0)
	motor.set("linear_motor_x/force_limit", 100.0)
	var driven: RigidBody3D = _attach(motor)
	await _ticks(30)
	_near(driven.linear_velocity.x, 1.0, 0.02, "linear motor reaches its target velocity")

	var spring: Generic6DOFJoint3D = Generic6DOFJoint3D.new()
	spring.set("linear_limit_y/enabled", false)
	spring.set("linear_spring_y/enabled", true)
	spring.set("linear_spring_y/stiffness", 50.0)
	spring.set("linear_spring_y/damping", 10.0)
	spring.set("linear_spring_y/equilibrium_point", 0.4)
	var hung: RigidBody3D = _attach(spring)
	hung.constant_force = Vector3(0, 5, 0)
	await _ticks(180)
	var sag: float = hung.position.y - spring.position.y
	_near(sag, 0.5, 0.01, "linear spring settles where stiffness balances the load")

	var twist: Generic6DOFJoint3D = Generic6DOFJoint3D.new()
	twist.set("linear_limit_x/enabled", false)
	twist.set("angular_limit_x/enabled", false)
	twist.set("angular_spring_x/enabled", true)
	twist.set("angular_spring_x/stiffness", 20.0)
	twist.set("angular_spring_x/damping", 3.0)
	twist.set("angular_spring_x/equilibrium_point", 0.3)
	var turned: RigidBody3D = _attach(twist)
	await _ticks(180)
	_near(turned.rotation.x, -0.3, 0.02, "angular spring turns to its equilibrium point")


# A free axis past a half turn used to flip the angle of the limited ones.
func _check_sixdof_free_axis() -> void:
	var joint: Generic6DOFJoint3D = Generic6DOFJoint3D.new()
	joint.set("angular_limit_x/enabled", false)
	joint.set("angular_limit_y/lower_angle", -0.2)
	joint.set("angular_limit_y/upper_angle", 0.2)
	var body: RigidBody3D = _attach(joint)
	body.angular_velocity = Vector3(8, 0, 0)
	body.constant_torque = Vector3(0, 0.5, 0.5)
	var worst: float = 0.0
	for tick: int in 180:
		await physics_frame
		worst = maxf(worst, body.global_basis.x.angle_to(Vector3.RIGHT))
	_check(worst < 0.25, "limited axes hold while a free axis spins (%.3f)" % worst)


func _check_sixdof_runtime_changes() -> void:
	var joint: Generic6DOFJoint3D = Generic6DOFJoint3D.new()
	var body: RigidBody3D = _attach(joint)
	body.can_sleep = true
	body.constant_force = Vector3(4, 0, 0)
	await _ticks(90)
	_near(body.position.x, joint.position.x, 0.01, "a fully locked joint holds against a force")
	joint.set("linear_limit_x/upper_distance", 0.7)
	await _ticks(120)
	_near(body.position.x - joint.position.x, 0.7, 0.02, "raising a limit wakes the body and applies")
	joint.set("linear_limit_x/enabled", false)
	await _ticks(60)
	_check(body.position.x - joint.position.x > 1.5, "disabling a limit frees the axis")


# An empty node is the world in slot A, whichever slot was left empty.
func _check_one_body(p_slot: String) -> void:
	var joint: Generic6DOFJoint3D = Generic6DOFJoint3D.new()
	joint.set("linear_limit_x/lower_distance", -0.5)
	joint.set("linear_limit_x/upper_distance", 1.0)
	var body: RigidBody3D = _spawn_body(Vector3.ZERO)
	joint.position = body.position
	joint.set(p_slot, body.get_path())
	root.add_child(joint)
	body.constant_force.x = 10.0
	await _ticks(90)
	_near(body.position.x - joint.position.x, 1.0, 0.02, "world joint upper distance, " + p_slot)
	body.constant_force.x = -10.0
	await _ticks(90)
	_near(body.position.x - joint.position.x, -0.5, 0.02, "world joint lower distance, " + p_slot)


func _check_freed_body(p_joint: Joint3D, p_property: String) -> void:
	var body: RigidBody3D = _attach(p_joint)
	await _ticks(5)
	body.free()
	p_joint.set(p_property, 0.4)
	await _ticks(5)
	p_joint.set(p_property, 0.2)
	p_joint.free()
	await _ticks(5)
	_check(true, "a joint can be changed and freed after its body")


func _attach(p_joint: Joint3D, p_offset: Vector3 = Vector3.ZERO) -> RigidBody3D:
	var body: RigidBody3D = _spawn_body(p_offset)
	var anchor: StaticBody3D = StaticBody3D.new()
	anchor.position = Vector3(next_x, 0, 0)
	root.add_child(anchor)
	p_joint.position = anchor.position
	p_joint.node_a = anchor.get_path()
	p_joint.node_b = body.get_path()
	root.add_child(p_joint)
	return body


func _spawn_body(p_offset: Vector3) -> RigidBody3D:
	next_x += SPACING
	var body: RigidBody3D = RigidBody3D.new()
	body.position = Vector3(next_x, 0, 0) + p_offset
	body.gravity_scale = 0.0
	body.can_sleep = false
	var collision: CollisionShape3D = CollisionShape3D.new()
	collision.shape = BoxShape3D.new()
	body.add_child(collision)
	root.add_child(body)
	return body


func _push(p_body: RigidBody3D, p_torque: Vector3) -> void:
	p_body.constant_torque = p_torque
	await _ticks(90)
	p_body.constant_torque = Vector3.ZERO


func _ticks(p_count: int) -> void:
	for tick: int in p_count:
		await physics_frame


func _near(p_value: float, p_expected: float, p_tolerance: float, p_message: String) -> void:
	_check(absf(p_value - p_expected) <= p_tolerance, "%s (%.3f)" % [p_message, p_value])


func _check(p_condition: bool, p_message: String) -> void:
	if p_condition:
		print("PASS: ", p_message)
	else:
		failures += 1
		push_error("FAIL: " + p_message)
