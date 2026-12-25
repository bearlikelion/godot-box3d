class_name RayBackFaceLayersTest
extends SceneTree

const LAYERS: Array[float] = [1.0, 2.0, 4.0]

var failures: int = 0


func _initialize() -> void:
	call_deferred("_run")


func _run() -> void:
	var faces: PackedVector3Array = PackedVector3Array()
	for height: float in LAYERS:
		faces.append_array([
			Vector3(-5, height, -5), Vector3(5, height, -5), Vector3(0, height, 5),
		])
	var mesh: ConcavePolygonShape3D = ConcavePolygonShape3D.new()
	mesh.set_faces(faces)
	var body: StaticBody3D = StaticBody3D.new()
	var collision: CollisionShape3D = CollisionShape3D.new()
	collision.shape = mesh
	body.add_child(collision)
	root.add_child(body)
	await physics_frame
	await physics_frame

	_check(_cast(0.0, 10.0).is_empty(), "a one-sided mesh lets rays through from behind")
	mesh.backface_collision = true
	await physics_frame
	for index: int in LAYERS.size():
		var from: float = LAYERS[index] - 0.5
		_expect(_cast(from, 10.0), index, LAYERS[index], Vector3.DOWN)
	_check(_cast(4.5, 10.0).is_empty(), "nothing is hit past the last layer")
	_check(_cast(0.0, 0.9).is_empty(), "nothing is hit short of the first layer")
	_expect(_cast(10.0, 0.0), 2, 4.0, Vector3.UP)

	root.remove_child(body)
	await physics_frame
	_check(_cast(0.0, 10.0).is_empty(), "a removed mesh is not hit")
	root.add_child(body)
	await physics_frame
	_expect(_cast(0.0, 10.0), 0, 1.0, Vector3.DOWN)

	if failures == 0:
		print("RESULT: PASS - rays stop at the nearest back face")
	else:
		print("RESULT: FAIL - ", failures, " back face assertion(s) failed")
	quit(1 if failures > 0 else 0)


func _cast(p_from: float, p_to: float) -> Dictionary:
	var query: PhysicsRayQueryParameters3D = PhysicsRayQueryParameters3D.create(
			Vector3(0, p_from, 0), Vector3(0, p_to, 0))
	return root.world_3d.direct_space_state.intersect_ray(query)


func _expect(p_hit: Dictionary, p_face: int, p_height: float, p_normal: Vector3) -> void:
	var position: Vector3 = p_hit.get("position", Vector3.INF)
	var normal: Vector3 = p_hit.get("normal", Vector3.ZERO)
	_check(p_hit.get("face_index", -1) == p_face, "the ray hits face %d" % p_face)
	_check(absf(position.y - p_height) < 0.001, "the hit is at height %.1f" % p_height)
	_check(normal.is_equal_approx(p_normal), "the normal faces the ray (%s)" % normal)


func _check(p_condition: bool, p_message: String) -> void:
	if p_condition:
		print("PASS: ", p_message)
	else:
		failures += 1
		push_error("FAIL: " + p_message)
