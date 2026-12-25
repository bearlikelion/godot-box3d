class_name Box3DServerTest
extends SceneTree

const SETTINGS: PackedStringArray = [
	"simulation/sub_steps", "simulation/allow_sleep", "simulation/continuous_collision",
	"simulation/contact_hertz", "simulation/contact_damping_ratio",
	"simulation/contact_push_speed", "simulation/bounce_velocity_threshold",
	"limits/max_linear_velocity",
]

var failures: int = 0


func _initialize() -> void:
	call_deferred("_run")


func _run() -> void:
	for setting: String in SETTINGS:
		_check(ProjectSettings.has_setting("physics/box3d/" + setting), setting + " is a project setting")
	_check(Engine.has_singleton("Box3DPhysicsServer3D"), "the Box3D server is an engine singleton")
	if failures > 0:
		quit(1)
		return
	var server: Object = Engine.get_singleton("Box3DPhysicsServer3D")

	var near: RigidBody3D = _spawn(Vector3(2, 0, 0), 1)
	var masked: RigidBody3D = _spawn(Vector3(-2, 0, 0), 2)
	var far: RigidBody3D = _spawn(Vector3(20, 0, 0), 1)
	await _ticks(2)
	server.call("space_explode", root.world_3d.space, Vector3.ZERO, 3.0, 1.0, 5.0, 1)
	await _ticks(2)
	_check(near.linear_velocity.x > 1.0, "an explosion pushes a body in range away")
	_check(masked.linear_velocity.is_zero_approx(), "an explosion skips layers outside its mask")
	_check(far.linear_velocity.is_zero_approx(), "an explosion leaves bodies out of range alone")

	for joint: Joint3D in [PinJoint3D.new(), Generic6DOFJoint3D.new()]:
		var anchor: StaticBody3D = StaticBody3D.new()
		anchor.position = Vector3(0, 40, 0)
		root.add_child(anchor)
		var hung: RigidBody3D = _spawn(anchor.position, 1)
		hung.mass = 3.0
		hung.gravity_scale = 1.0
		joint.position = anchor.position
		joint.node_a = anchor.get_path()
		joint.node_b = hung.get_path()
		root.add_child(joint)
		await _ticks(30)
		var force: Vector3 = server.call("joint_get_applied_force", joint.get_rid())
		var newtons: float = force.length()
		_check(
				absf(newtons - 29.4) < 0.5,
				"%s carries the body's weight (%.2f)" % [joint.get_class(), newtons])
		hung.free()
		joint.free()

	if failures == 0:
		print("RESULT: PASS - Box3D server extras work")
	else:
		print("RESULT: FAIL - ", failures, " server assertion(s) failed")
	quit(1 if failures > 0 else 0)


func _spawn(p_position: Vector3, p_layer: int) -> RigidBody3D:
	var body: RigidBody3D = RigidBody3D.new()
	body.position = p_position
	body.collision_layer = p_layer
	body.collision_mask = 0
	body.gravity_scale = 0.0
	body.can_sleep = false
	var collision: CollisionShape3D = CollisionShape3D.new()
	collision.shape = BoxShape3D.new()
	body.add_child(collision)
	root.add_child(body)
	return body


func _ticks(p_count: int) -> void:
	for tick: int in p_count:
		await physics_frame


func _check(p_condition: bool, p_message: String) -> void:
	if p_condition:
		print("PASS: ", p_message)
	else:
		failures += 1
		push_error("FAIL: " + p_message)
