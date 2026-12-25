---
title: Comparison with box3d-godot
---

# Comparison with box3d-godot

[box3d-godot](https://github.com/Stink-O/box3d-godot) is another Box3D binding for Godot. It exposes Box3D as its own nodes (`Box3DWorld`, `Box3DBody`, eleven joint types, character controllers) running alongside Godot's physics. This project replaces Godot's physics instead.

Different projects solving different problems, so this is a comparison rather than a ranking.

| | godot-box3d (this) | box3d-godot |
|---|---|---|
| Approach | Implements `PhysicsServer3D` | Custom `Box3DWorld` / `Box3DBody` nodes |
| Stock Godot nodes | Work unchanged | Not supported; scenes are rewritten |
| Adopting it | Change a project setting | Port every physics node |
| Existing addons | Keep working | Do not apply |
| Joints | All 5 Godot joints | 11 Box3D joints (adds wheel, distance, parallel, motor and others) |
| Vehicles | `VehicleBody3D` (raycast) | `Box3DWheelJoint` (real constraint) |
| Heightfields | Yes | Yes |
| Platforms | Linux, Windows (macOS arm64, untested) | Linux, Windows, macOS, Android, web |
| Box3D-only features | Explosions and joint forces, through a singleton | Explosions, joint forces, wheel joints, solver profiling and more |

## The trade

**box3d-godot exposes more of Box3D. This project keeps your project working.**

The difference is structural, not a matter of effort.
`PhysicsServer3D` has no wheel joint in its `JointType` enum and no hook for solver profiling, so a drop-in backend can only offer such things through a side door like the [`Box3DPhysicsServer3D` singleton]({{ '/installation/' | relative_url }}#box3d-only-features).

Equally, box3d-godot's nodes are a separate type hierarchy. `RigidBody3D`, `CharacterBody3D`, and third-party physics addons do not apply there.

## Which to use

Use **godot-box3d** if you have an existing project, or want stock nodes and addons to keep working.

Use **box3d-godot** if you want Box3D's own feature surface and don't mind building scenes around its nodes.

Neither is production-ready, and both say so.

## Where this project is behind

Box3D's own joint types, soft bodies, profiling, and platforms.
