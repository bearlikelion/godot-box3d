---
title: Behavior differences
---

# Behavior differences

Places where the underlying engine or current adapter behaves differently from Godot's built-in physics.

How `CharacterBody3D` recovers from overlaps is covered separately in [Character motion recovery]({{ '/character-motion/' | relative_url }}).

## Separation rays are query-only

`SeparationRayShape3D` participates in direct shape queries and in `body_test_motion`, including `CharacterBody3D` floor snap and `slide_on_slope`.
It does not create a Box3D fixture, so attaching one to a `RigidBody3D` or `Area3D` does not add ordinary contacts or monitoring events.

This keeps the zero-width ray from changing body mass or generating regular collision response.
Use it for character motion, which is its intended Godot use; use a finite convex shape when a simulated body or area needs contacts.

An embedded ray endpoint still participates in overlap recovery when `collide_separation_ray` is false.
That flag only gates the requested-motion cast for non-sliding rays; `slide_on_slope` rays also participate in casting.

## `Area3D` pays extra to detect trimesh and heightmap bodies

Box3D sensors never report concave shapes, so the adapter runs its own overlap query for them.
Every `Area3D` in a space that contains a trimesh or heightmap body costs one extra query per step, roughly a microsecond each.

An `Area3D` whose own shape is a trimesh or heightmap detects convex bodies only.

## Direct shape query contacts

`collide_shape()` returns world-space query/target surface pairs for convex queries against primitives, trimeshes and heightmaps.
Overlapping pairs encode the penetration vector; positive-distance contacts within the query margin use closest surface points.

`get_rest_info()` checks the supplied pose and ignores motion.
It selects the deepest contact, reports a target-surface point and normal, and includes angular velocity at that point.
These queries honor result limits, masks and exclusions without changing live bodies.

`intersect_shape()` and `cast_motion()` honor the supplied margin.
Cast safe fractions back off by native linear slop and can differ from unsafe fractions.

## Direct ray queries

`intersect_ray()` honors `hit_from_inside`; enabled inside hits report the ray origin and a zero normal.
Concave ray hits return the original input triangle index, even though Box3D reorders its mesh triangles.
Backface ray hits require both the query's `hit_back_faces` flag and the concave resource's `backface_collision` setting; heightmaps use the query flag.
If two backfaces of the same shape are within 5 mm of each other along the ray, the farther one may be reported.
These query flags do not make simulated concave contacts or character recovery two-sided.

## Shape queries need a convex query shape

`intersect_shape`, `cast_motion`, `collide_shape`, `rest_info`, and `body_test_motion` build a point-cloud proxy of the shape being queried *with*. Trimesh, heightmap, and world-boundary shapes have no finite point cloud.

Passing one of those as the query shape returns no results. They work normally as targets in the world.

## Locking a single angular axis is approximate

Box3D can lock all rotation or leave one axis free, but it has no constraint that locks exactly one angular axis.
That case is corrected once per physics step, so a body under steady contact torque can wobble by a fraction of a degree.

## Viewport picking and scripted rays

Viewport physics picking honors `CollisionObject3D.input_ray_pickable` for bodies and areas, including changes at runtime. Unpickable objects do not block picking an eligible object behind them. This flag does not filter ordinary scripted `intersect_ray()` queries or change physical collisions.

## Hinge motor impulse budget

`HingeJoint3D.motor/max_impulse` is an angular impulse cap per full Godot physics
tick. The adapter uses the actual step to convert it to Box3D torque:
`torque = max_impulse / step_seconds`. The native substeps share this tick budget.
Tick-rate/time-scale changes and live cap edits do not require re-creating the joint;
the getter retains the requested impulse. Unchanged native torque limits are not
rewritten each tick, and the conversion does not wake sleeping bodies.

This changes the previous direct torque mapping: at 60 Hz / time scale 1, a value
of 1 permits 1 angular impulse per tick (60 Nm), not 1 Nm. Retune scenes that relied
on the older strength. For constant torque use an impulse of
`desired_torque * step_seconds`. This does not reproduce GodotPhysics3D's solver
iteration quirks or promise identical cross-engine trajectories.

## Physics materials

The adapter supplies Box3D mixing callbacks matching Godot's `PhysicsMaterial`
contract. Ordinary friction takes the lower coefficient; a rough material takes
precedence, and two rough materials take the higher coefficient. Restitution is
the sum clamped to 0..1, with absorbent materials subtracting their bounce.
The callbacks use only native coefficient/flag values and can run on physics workers.

Changing a material resource or replacing an override updates existing fixtures,
without rebuilding their geometry, mass or contact-monitor ownership. Future
attachments and re-enabled shapes use the same current material.

This changes older addon behavior, which used Box3D's geometric-mean friction and
maximum restitution. Revisit material tuning made specifically for those rules.
Matching these combine rules does not promise identical trajectories across solvers.

## Joint tuning

Godot's joint API exposes parameters Box3D has no equivalent for: the bias, softness, relaxation, restitution and damping values, `PinJoint3D`'s `impulse_clamp`, and everything on `SliderJoint3D` except its linear limits.
Changing one from its default logs a warning and is otherwise ignored.
`solver_priority` is stored but has no effect.

`ConeTwistJoint3D` treats a swing span above 90 degrees as unlimited, because Box3D's cone limit stops there.

## World-anchored joints

Any joint can attach a body to the world by leaving either `Joint3D` body NodePath empty.
The world takes the place of node A, as it does in Jolt by default.
Godot Physics puts the world in place of node B, which reverses the joint's limits and motors.

Direct server calls require body A and an empty body B RID; frame B is in world coordinates.
Construction before space attachment is deferred, and two-body pairs remain deferred while their bodies occupy different spaces.

Joints rebuild when the endpoints share a space.
Freeing a connected body invalidates the joint until explicitly rebound; it does not silently turn the deleted endpoint into a world anchor.
Space destruction detaches surviving body and area RIDs before destroying the native world.

## `Generic6DOFJoint3D` is built from several joints

Box3D has no six degree of freedom joint, so the adapter combines native ones according to which axes are locked, limited or free.
Limits, motors and springs work on every axis, with these differences:

- Angular limits are Euler angles measured around the most tightly limited axis, so a free axis can turn any number of times without disturbing the others.
- Angular limits are softer when any linear axis is unlocked, because they are then corrected once per step instead of inside the solver.
- Changing a limit or a flag rebuilds the joint and wakes its bodies.
- The angular target rotation added in Godot 4.8 is not supported.
