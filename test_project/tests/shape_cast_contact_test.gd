class_name ShapeCastContactTest
extends SceneTree

var failures: int = 0


func _initialize() -> void:
	call_deferred("_run")


func _run() -> void:
	var ground: StaticBody3D = StaticBody3D.new()
	var collision: CollisionShape3D = CollisionShape3D.new()
	var box: BoxShape3D = BoxShape3D.new()
	box.size = Vector3(20, 1, 20)
	collision.shape = box
	ground.add_child(collision)
	ground.position.y = -0.5
	root.add_child(ground)

	var tilted: Vector3 = Vector3(3, -5, 0)
	for shape: Shape3D in [
		BoxShape3D.new(), CylinderShape3D.new(), SphereShape3D.new(), CapsuleShape3D.new(),
	]:
		for target: Vector3 in [Vector3(0, -5, 0), tilted]:
			var cast: ShapeCast3D = ShapeCast3D.new()
			cast.shape = shape
			cast.position.y = 3.0
			cast.target_position = target
			root.add_child(cast)
			await physics_frame
			await physics_frame
			cast.force_shapecast_update()
			var label: String = "%s cast along %s" % [shape.get_class(), target]
			_check(cast.is_colliding(), label + " reports a contact")
			if cast.is_colliding():
				var alignment: float = cast.get_collision_normal(0).dot(Vector3.UP)
				_check(alignment > 0.99, label + " reports the surface normal")
				_check(absf(cast.get_collision_point(0).y) < 0.05, label + " touches the surface")
			cast.free()

	if failures == 0:
		print("RESULT: PASS - shape casts report contacts for every convex shape")
	else:
		print("RESULT: FAIL - ", failures, " shape cast assertion(s) failed")
	quit(1 if failures > 0 else 0)


func _check(p_condition: bool, p_message: String) -> void:
	if p_condition:
		print("PASS: ", p_message)
	else:
		failures += 1
		push_error("FAIL: " + p_message)
