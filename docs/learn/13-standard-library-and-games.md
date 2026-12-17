# 13. Standard library and game development

[Previous](12-reflection-and-annotations.md) · [Course index](../tutorial.md) · [Next](14-combat-project.md)

The standard library is organized as imports. Start by identifying whether your code needs data storage, I/O, scheduling, a rendering surface, or gameplay math.

## Choose the appropriate module

| Need | Modules and where to start |
| --- | --- |
| Text and input | `std.console` for output and reading, `std.text` for search and parsing, `std.unicode` for code points |
| Containers | `std.array` for resizable arrays, `std.list` for linked lists, `std.collections` for queues, heaps, maps, sets, and buffers |
| Pipelines and iteration | `std.range` for step-based lazy ranges, `std.sequence` for eager transformations |
| Numerical work | `std.math`, `std.random`, `std.integer`, `std.vector`, `std.color` |
| World and object transforms | `std.cframe` for transforms and `std.game` for reusable gameplay interfaces |
| Runtime and platform | `std.window`, `std.time`, `std.system`, and `std.audio` |
| Storage and network | `std.io`, `std.streams`, `std.save`, and `std.http` |
| Entities, callbacks, and temporary objects | `std.ecs`, `std.event`, and `std.pool` |
| Synchronization with asynchronous work | `std.task` for delays, readiness polling, and task groups |

Consult the [standard library reference](../standard-library.md) and the [game module guide](../game-development.md#modules) for concrete signatures, complexity, and platform limits. Public modules live in `library/std`. Their explicit runtime declarations define the platform boundary.

## Separate the simulation from the frame

The [game example](../../examples/game.les) uses this sequence:

1. Poll the window and capture key state.
2. Advance a `FrameClock` and process as many fixed steps as are ready.
3. Update the player position in its `ComponentStore<Position>`.
4. Give ready asynchronous work a chance to run.
5. Draw the current state and present the back buffer.

Multiply speed by the fixed step. At 220 units per second and a step of `1.0 / 60.0` second, movement is about 3.67 units per step. Frame timing can change without changing the physics step. Use a window smoke test for a short automated render.

```powershell
.\build\lessc.exe run examples\game.les -I library -o build\game-course.exe -- --smoke
```

## Choose between composition, ECS, and signals

Use class composition for stable behavior such as a player delegating motion to a movement field. Use ECS to associate data with entities dynamically. An entity handle includes a generation so a released slot does not silently refer to its replacement. `ComponentStore<Position>` can hold the position for a player and several opponents. Destroying an entity removes its registered components.

A `Signal<T>` notifies current subscribers during an emission. For events you need to process later, use an event queue. A custom annotation dispatcher discovers functions from loaded modules. These interfaces differ in when handlers are registered and how their lifetimes are managed.

`CFrame` combines translation and orientation. Think of it as a coordinate transform. Composing a parent's frame with a local frame produces the world frame. Transform a point to include position. Transform a direction vector when only orientation should affect the result. The [CFrame guide](../game-development.md#cframe) gives the constructors and operators.

## Practice

- Add acceleration to the movement example and apply it in the fixed simulation step.
- Seed `std.random` once to reproduce the same encounter in tests.
- Store the player's position and health separately. Destroy an entity and verify both stores discard its data.
- Sketch a save format and version number. Decide how you would migrate a previous version using `std.save`.

---

[Previous](12-reflection-and-annotations.md) · [Course index](../tutorial.md) · [Next](14-combat-project.md)
