class_name AreaEventsTest
extends SceneTree

const SPACING: float = 50.0

var failures: int = 0
var next_x: float = 0.0
var events: Dictionary = {}


func _initialize() -> void:
	call_deferred("_run")


func _run() -> void:
	_pair("body masks area", 1, 2, StaticBody3D.new(), 4, 1)
	_pair("area masks body", 1, 2, StaticBody3D.new(), 2, 4)
	_pair("area masked by area", 1, 2, Area3D.new(), 4, 1)
	var hidden: Area3D = Area3D.new()
	hidden.monitorable = false
	_pair("not monitorable", 1, 1, hidden, 1, 1)
	var toggled: Area3D = Area3D.new()
	_pair("monitorable toggled", 1, 1, toggled, 1, 1)
	var masked: Area3D = _pair("mask cleared", 1, 1, StaticBody3D.new(), 1, 1)
	var paused: Area3D = _pair("monitoring toggled", 1, 1, StaticBody3D.new(), 1, 1)

	var mesh: Shape3D = BoxMesh.new().create_trimesh_shape()
	var moved: StaticBody3D = StaticBody3D.new()
	_pair("trimesh moved", 1, 1, moved, 1, 1, mesh)
	var freed: StaticBody3D = StaticBody3D.new()
	_pair("trimesh freed", 1, 1, freed, 1, 1, mesh)
	_pair("trimesh masked", 1, 2, StaticBody3D.new(), 1, 1, mesh)
	_pair("heightmap", 1, 1, StaticBody3D.new(), 1, 1, HeightMapShape3D.new())

	var multi: StaticBody3D = StaticBody3D.new()
	var multi_area: Area3D = _pair("multi", 1, 1, multi, 1, 1)
	_add_shape(multi, BoxShape3D.new(), Vector3(2, 0, 0))
	_add_shape(multi_area, BoxShape3D.new(), Vector3(2, 0, 0))

	await _ticks(10)
	_expect("body masks area", [])
	_expect("area masks body", ["+body", "+0/0"])
	_expect("area masked by area", [])
	_expect("not monitorable", [])
	_expect("monitorable toggled", ["+area"])
	_expect("trimesh moved", ["+body", "+0/0"])
	_expect("trimesh freed", ["+body", "+0/0"])
	_expect("trimesh masked", [])
	_expect("heightmap", ["+body", "+0/0"])
	_expect("multi", ["+body", "+0/0", "+1/1"])

	events.clear()
	toggled.monitorable = false
	masked.collision_mask = 0
	paused.monitoring = false
	moved.position.y = 20.0
	freed.free()
	multi.position.x += 2.0
	await _ticks(10)
	_expect("monitorable toggled", ["-area"])
	_expect("mask cleared", ["-body", "-0/0"])
	_expect("trimesh moved", ["-body", "-0/0"])
	var freed_events: Array = events.get("trimesh freed", [])
	_check(freed_events.has("-0/0"), "freeing a trimesh body reports its shape leaving")
	_expect("multi", ["+0/1", "-0/0", "-1/1"])

	events.clear()
	paused.monitoring = true
	await _ticks(10)
	_expect("monitoring toggled", ["+body", "+0/0"])

	if failures == 0:
		print("RESULT: PASS - area events match Godot's masks, shapes and body types")
	else:
		print("RESULT: FAIL - ", failures, " area event assertion(s) failed")
	quit(1 if failures > 0 else 0)


func _pair(
		p_key: String, p_area_layer: int, p_area_mask: int, p_other: CollisionObject3D,
		p_layer: int, p_mask: int, p_shape: Shape3D = BoxShape3D.new()) -> Area3D:
	next_x += SPACING
	var area: Area3D = Area3D.new()
	area.body_entered.connect(func(_body: Node3D) -> void: _log(p_key, "+body"))
	area.body_exited.connect(func(_body: Node3D) -> void: _log(p_key, "-body"))
	area.area_entered.connect(func(_area: Area3D) -> void: _log(p_key, "+area"))
	area.area_exited.connect(func(_area: Area3D) -> void: _log(p_key, "-area"))
	area.body_shape_entered.connect(
			func(_rid: RID, _body: Node3D, p_body_shape: int, p_area_shape: int) -> void:
				_log(p_key, "+%d/%d" % [p_body_shape, p_area_shape]))
	area.body_shape_exited.connect(
			func(_rid: RID, _body: Node3D, p_body_shape: int, p_area_shape: int) -> void:
				_log(p_key, "-%d/%d" % [p_body_shape, p_area_shape]))
	_place(area, BoxShape3D.new(), p_area_layer, p_area_mask)
	_place(p_other, p_shape, p_layer, p_mask)
	return area


func _place(p_object: CollisionObject3D, p_shape: Shape3D, p_layer: int, p_mask: int) -> void:
	p_object.collision_layer = p_layer
	p_object.collision_mask = p_mask
	p_object.position = Vector3(next_x, 0, 0)
	_add_shape(p_object, p_shape, Vector3.ZERO)
	root.add_child(p_object)


func _add_shape(p_object: CollisionObject3D, p_shape: Shape3D, p_position: Vector3) -> void:
	var collision: CollisionShape3D = CollisionShape3D.new()
	collision.shape = p_shape
	collision.position = p_position
	p_object.add_child(collision)


func _log(p_key: String, p_event: String) -> void:
	if not events.has(p_key):
		events[p_key] = []
	events[p_key].append(p_event)


func _ticks(p_count: int) -> void:
	for tick: int in p_count:
		await physics_frame


func _expect(p_key: String, p_expected: Array) -> void:
	var actual: Array = events.get(p_key, []).duplicate()
	actual.sort()
	p_expected.sort()
	_check(actual == p_expected, "%s: expected %s, got %s" % [p_key, p_expected, actual])


func _check(p_condition: bool, p_message: String) -> void:
	if p_condition:
		print("PASS: ", p_message)
	else:
		failures += 1
		push_error("FAIL: " + p_message)
