---
title: Installation
---

# Installation

## Requirements

- Godot 4.3 or newer (the demo project targets 4.7)

## From a release

Download the addon zip from [Releases](https://github.com/bearlikelion/godot-box3d/releases) and copy `addons/godot-box3d/` into your project:

```
your-project/
  addons/godot-box3d/
    godot-box3d.gdextension
    bin/
      libgodot-box3d.so      (Linux)
      godot-box3d.dll        (Windows)
      libgodot-box3d.dylib   (macOS)
```

Then set **Project Settings → Physics → 3D → Physics Engine** to `Box3D Physics` and restart Godot.

The restart is required: the physics server is constructed once during engine startup, so changing the setting has no effect until the process restarts.

## Worker threads

The solver is multithreaded and defaults to one worker per physical core (efficiency cores and hyperthreads are excluded, since they slow the solver's synchronised stages down).
To override it, set `physics/box3d/worker_count` (visible with Advanced Settings on) to an explicit count; `0` means auto.
Worker count changes also need a restart, and simulation results are identical at any worker count.

## Length units

Box3D's internal tolerances (contact slop, speculative distance, AABB margins) assume one unit is one meter.
If your game uses another scale, set `physics/box3d/length_units_per_meter` to the number of units in a meter, for example `100` for centimeters.
This also needs a restart.

## Simulation settings

These live under **Project Settings → Physics → Box3D** and apply the next time the project runs.

| Setting | Default | What it does |
|---|---|---|
| `simulation/sub_steps` | 4 | Solver sub-steps per physics tick; more is stiffer and slower |
| `simulation/allow_sleep` | on | Lets resting bodies fall asleep |
| `simulation/continuous_collision` | on | Stops fast bodies tunneling through static geometry |
| `simulation/contact_hertz` | 30 | How quickly overlap is pushed out; high values can jitter |
| `simulation/contact_damping_ratio` | 10 | Lower values separate overlaps faster but add energy |
| `simulation/contact_push_speed` | 3 m/s | Cap on the speed used to push overlaps apart |
| `simulation/bounce_velocity_threshold` | 1 m/s | Impacts slower than this do not bounce |
| `limits/max_linear_velocity` | 400 m/s | Speed cap for every body |

## Box3D-only features

A few Box3D features have no Godot API, so they are on a `Box3DPhysicsServer3D` singleton that only exists while this backend is running:

```gdscript
if Engine.has_singleton("Box3DPhysicsServer3D"):
	var box3d: Object = Engine.get_singleton("Box3DPhysicsServer3D")
	# radius, falloff distance, impulse per square meter facing the blast, optional collision mask
	box3d.space_explode(get_world_3d().space, global_position, 3.0, 2.0, 10.0)
	var force: Vector3 = box3d.joint_get_applied_force(%Hinge.get_rid())
	var torque: Vector3 = box3d.joint_get_applied_torque(%Hinge.get_rid())
```

Call these from the physics thread if **Run on Separate Thread** is enabled.

## Platform support

| Platform | Status |
|---|---|
| Linux x86_64 | Tested |
| Windows x86_64 | Tested |
| macOS arm64 | Compiles, untested |
| macOS x86_64 | Not built |

macOS is a work in progress. Builds are Apple Silicon only and are not notarized, so Intel Macs cannot load the library and Gatekeeper will need convincing on any Mac.

## Verifying it loaded

The setting records what you *asked* for, not what actually loaded, so reading it back is not a real check. Print the active server instead:

```gdscript
func _ready() -> void:
	print(ProjectSettings.get_setting("physics/3d/physics_engine"))
	print(PhysicsServer3D.get_class())
```

If the extension failed to load, Godot silently falls back to `GodotPhysics3D` and logs a warning at startup. A missing or mismatched library is the usual cause, so check the console output first.

## Uninstalling

Set the physics engine back to `DEFAULT`, restart, then delete `addons/godot-box3d/`. Scenes need no changes, since they only ever used stock Godot nodes.
