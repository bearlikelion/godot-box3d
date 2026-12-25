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

	if failures == 0:
		print("RESULT: PASS - Box3D server extras work")
	else:
		print("RESULT: FAIL - ", failures, " server assertion(s) failed")
	quit(1 if failures > 0 else 0)


func _check(p_condition: bool, p_message: String) -> void:
	if p_condition:
		print("PASS: ", p_message)
	else:
		failures += 1
		push_error("FAIL: " + p_message)
