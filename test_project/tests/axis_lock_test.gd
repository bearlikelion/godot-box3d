class_name AxisLockTest
extends SceneTree

const TICKS: int = 120

var failures: int = 0


func _initialize() -> void:
	call_deferred("_run")


func _run() -> void:
	await _check_linear_lock()
	await _check_teleport()
	await _check_offset_center_of_mass()
	await _check_two_angular_locks()
	await _check_rotation_lock()
	await _check_single_angular_lock()
	await _check_sleep()
	await _check_unlock()
	print("RESULT: ", "PASS" if failures == 0 else "FAIL", " - axis locks hold")
	quit(0 if failures == 0 else 1)


func _check_linear_lock() -> void:
	for axis: int in 3:
		var body: RigidBody3D = _spawn(Vector3(4, 5, 6))
		body.set_axis_lock((1 << axis) as PhysicsServer3D.BodyAxis, true)
		await physics_frame
		body.apply_impulse(Vector3(2, 2, 2), Vector3(0.2, 0.1, -0.3))
		await _ticks(TICKS)
		var moved: Vector3 = body.position - Vector3(4, 5, 6)
		_check(absf(moved[axis]) < 0.01, "linear lock %d holds, drift %f" % [axis, moved[axis]])
		_check(moved[(axis + 1) % 3] > 1.0, "linear lock %d leaves the next axis free" % axis)
		_check(moved[(axis + 2) % 3] > 1.0, "linear lock %d leaves the last axis free" % axis)
		_check(body.angular_velocity.length() > 0.1, "linear lock %d leaves rotation free" % axis)
		body.free()


func _check_teleport() -> void:
	var body: RigidBody3D = _spawn(Vector3.ZERO)
	body.axis_lock_linear_z = true
	await physics_frame
	body.position = Vector3(0, 0, 7)
	await _ticks(TICKS)
	var z: float = body.position.z
	_check(absf(z - 7.0) < 0.01, "a teleport moves the locked plane, z %f" % z)
	body.free()


func _check_offset_center_of_mass() -> void:
	var body: RigidBody3D = _spawn(Vector3(1, 2, 3))
	body.axis_lock_linear_z = true
	body.center_of_mass_mode = RigidBody3D.CENTER_OF_MASS_MODE_CUSTOM
	body.center_of_mass = Vector3(0, 0, 0.5)
	await _ticks(TICKS)
	var moved: float = body.position.distance_to(Vector3(1, 2, 3))
	_check(moved < 0.01, "an offset center of mass stays at rest")
	body.free()


func _check_two_angular_locks() -> void:
	for free_axis: int in 3:
		var body: RigidBody3D = _spawn(Vector3.ZERO)
		body.rotation = Vector3(0.3, 0.4, 0.5)
		var start: Basis = body.basis.orthonormalized()
		for axis: int in 3:
			body.set_axis_lock((8 << axis) as PhysicsServer3D.BodyAxis, axis != free_axis)
		body.set_axis_lock((1 << free_axis) as PhysicsServer3D.BodyAxis, true)
		await physics_frame
		body.apply_torque_impulse(Vector3(0.3, 0.3, 0.3))
		body.apply_central_impulse(Vector3.ONE)
		await _ticks(TICKS)
		var up: Vector3 = Vector3.ZERO
		up[free_axis] = 1.0
		var tilt: float = (body.basis.orthonormalized() * start.inverse() * up).angle_to(up)
		_check(tilt < 0.01, "free angular axis %d keeps its tilt, drift %f" % [free_axis, tilt])
		_check(absf(body.angular_velocity[free_axis]) > 0.5, "angular axis %d still spins" % free_axis)
		_check(absf(body.position[free_axis]) < 0.01, "linear lock follows the rotated lock frame")
		_check(body.position[(free_axis + 1) % 3] > 1.0, "rotated lock frame leaves other axes free")
		body.free()


func _check_rotation_lock() -> void:
	var body: RigidBody3D = _spawn(Vector3.ZERO)
	body.lock_rotation = true
	await physics_frame
	body.apply_torque_impulse(Vector3(1, 2, 3))
	body.apply_central_impulse(Vector3(1, 0, 0))
	await _ticks(TICKS)
	_check(body.basis.is_equal_approx(Basis.IDENTITY), "lock_rotation stops every rotation")
	_check(body.position.x > 1.0, "lock_rotation leaves translation free")
	body.free()


# A tilted box on the floor gets a contact torque every step, which would topple it when unlocked.
func _check_single_angular_lock() -> void:
	var floor_body: StaticBody3D = StaticBody3D.new()
	var floor_shape: CollisionShape3D = CollisionShape3D.new()
	floor_shape.shape = WorldBoundaryShape3D.new()
	floor_body.add_child(floor_shape)
	root.add_child(floor_body)
	for axis: int in 3:
		var body: RigidBody3D = _spawn(Vector3(0, 0.9, 0))
		var start: Vector3 = Vector3.ZERO
		start[axis] = 0.4
		body.rotation = start
		body.gravity_scale = 1.0
		body.set_axis_lock((8 << axis) as PhysicsServer3D.BodyAxis, true)
		await _ticks(TICKS * 3)
		var drift: float = absf(body.rotation[axis] - 0.4)
		_check(drift < 0.05, "single angular lock %d holds, drift %f" % [axis, drift])
		body.free()
	floor_body.free()


func _check_sleep() -> void:
	var floor_body: StaticBody3D = StaticBody3D.new()
	var floor_shape: CollisionShape3D = CollisionShape3D.new()
	floor_shape.shape = WorldBoundaryShape3D.new()
	floor_body.add_child(floor_shape)
	root.add_child(floor_body)
	var bodies: Array[RigidBody3D] = []
	for axis: int in 2:
		var body: RigidBody3D = _spawn(Vector3(axis * 3, 0.6, 0))
		body.gravity_scale = 1.0
		body.can_sleep = true
		bodies.append(body)
	bodies[0].axis_lock_linear_x = true
	bodies[1].axis_lock_angular_x = true
	await _ticks(TICKS * 2)
	_check(bodies[0].sleeping, "a linear lock still lets the body sleep")
	_check(bodies[1].sleeping, "a single angular lock still lets the body sleep")
	bodies[0].free()
	bodies[1].free()
	floor_body.free()


func _check_unlock() -> void:
	var body: RigidBody3D = _spawn(Vector3.ZERO)
	body.axis_lock_linear_x = true
	body.lock_rotation = true
	await _ticks(5)
	body.axis_lock_linear_x = false
	body.lock_rotation = false
	body.apply_central_impulse(Vector3(1, 0, 0))
	body.apply_torque_impulse(Vector3(0, 0.3, 0))
	await _ticks(TICKS)
	_check(body.position.x > 1.0, "clearing a linear lock frees the axis")
	_check(body.angular_velocity.y > 0.5, "clearing lock_rotation frees rotation")
	body.free()


func _spawn(p_position: Vector3) -> RigidBody3D:
	var body: RigidBody3D = RigidBody3D.new()
	body.position = p_position
	body.gravity_scale = 0.0
	body.linear_damp_mode = RigidBody3D.DAMP_MODE_REPLACE
	body.angular_damp_mode = RigidBody3D.DAMP_MODE_REPLACE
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
