# Game development with Less

The target platform is Windows x64 with a GCC C++20 toolchain. Less can build small 2D games with native windows, input, fixed simulation steps, events, and components. The library and compiler are experimental, with the implementation and safety limits documented separately.

## First game

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
.\build\lessc.exe examples\game.les -I library -o build\game.exe
.\build\game.exe
```

Use the arrow keys to move the square and Escape to close the window. `game.exe --smoke` renders three frames in a hidden window and exits. The example uses `FrameClock` with a fixed step of 1/60 second and limits rendering to about 120 frames per second.

Install the compiler, runtime headers, library, and licenses with the following command.

```powershell
cmake --install build --prefix build/sdk
.\build\sdk\lessc.exe examples\game.les -o build\installed-game.exe
```

The installed compiler looks for the standard library in the adjacent `library` directory. Explicit `-I` paths take precedence.

## Modules

Public modules in `library/std` use `.les` and `.lss`. The VS Code extension bundles the same modules.

- `WorldCommands.destroyLater(entity)` queues an entity for deletion. `apply(world)` deletes matching live entities and returns the number removed. Live entities in other worlds remain queued.
- `delegate component.method;` forwards one overload set. Use `delegate component.method as alias;` to rename it when component method names collide.
- `task.scoped(child, callback)` owns one child task during a synchronous callback and cancels it if it remains unfinished when the callback exits.
- `std.save` stores payloads with a format version. `writeSave` writes to a temporary file before replacing the destination. `readSave` checks the version and size.
- `ComponentStore.eachJoined(other, callback)` passes an entity and copies of both components. It iterates over the IDs from the first store and checks that both components still exist before each call.
- `task.join(left, right)` starts two value-returning tasks without typed errors before awaiting either one. It returns their results as a tuple in argument order. Canceling the join releases both unfinished children.
- `save.readSaveRecord(path, maxBytes)` validates the format and returns the version and payload. Game code can read an older version, migrate the data, and write the new format.
- `save.readMigrated(path, targetVersion, callback)` passes older data and its version to the callback. A matching version bypasses the callback, and a newer version is rejected. Save the migrated result with a separate write.
- `save.readSaveChecked(path, version, maxBytes)` returns the payload or reports `FileNotFound`, `FileReadError`, or `InvalidSave`. `io.readTextChecked(path, maxBytes)` distinguishes a missing file from other read errors, including the size limit. The [save-loading example](../examples/save_errors.lss) starts a new game when the file is absent. It uses separate `catch` handlers for corrupt data and read failures, leaving the original file available for recovery.
- `task.join` can also join two nonthrowing `Task<void>` values and return `Task<void>`.
- If one task returns a value and the other is `Task<void>`, `task.join` waits for both and returns the single value.
- `ComponentStore` indexes components by world and entity ID. Deletion preserves the order of other entries. Reusing an entity slot does not restore the old component.
- `std.audio.playWav(path, loop)` starts asynchronous playback of a single WAV on Windows. `audio.stop()` stops playback. Mixing and positional audio remain future work. [WinMM PlaySound](https://learn.microsoft.com/en-us/windows/win32/multimedia/using-playsound-to-loop-sounds)

| Module | Features |
| --- | --- |
| `std.math` | Trigonometry, roots, powers, logarithms, rounding, clamp, lerp, smoothstep, angle conversions, and NaN and finite checks |
| `std.random` | `Random(seed)`, integer and real values, probability, normal distribution, shuffle |
| `std.vector` | `Vector2<T>`, `Vector3<T>`, arithmetic, length, normalization, dot/cross, lerp |
| `std.cframe` | Three-dimensional rigid transformations in the style of Roblox CFrame |
| `std.color` | RGBA, RGB/hex/HSV, interpolation, and packing into `u32`. `Color3` aliases `Color` |
| `std.time` | Monotonic time, Unix milliseconds, sleep, Stopwatch, FrameClock, and FrameProfiler |
| `std.task` | Owned `Task<T>`, cooperative scheduling, timeouts, races, and scoped task groups |
| `std.event` | `Signal<T>`, subscriptions, one-shot handlers, disconnection, and event queues |
| `std.window` | Win32 windows, keyboard and mouse input, double-buffered GDI drawing, shapes, and Unicode text |
| `std.io` | Read and write files, size limits, directories, fileSize, rename/remove |
| `std.streams` | MemoryStream and FileStream: read/write/seek/tell, readLine, flush, close |
| `std.http` | WinHTTP client for HTTP(S), with request, get, post, and background getAsync |
| `std.system` | Command-line arguments, environment variables, working directory, PID, CPU count, and process exit |
| `std.list` | Doubly linked `List<T>` with insertion, removal, iteration, and indexed access |
| `std.collections` | Stack, Queue, Deque, PriorityQueue, HashMap, OrderedMap, HashSet, OrderedSet, BitSet, RingBuffer, SparseSet |
| `std.pool` | ObjectPool with owned elements and handles checked by pool identity and slot generation |
| `std.ecs` | World, Entity, ComponentStore<T>, automatic component cleanup, and system planning |
| `std.range` | Lazy ranges with a signed step, including negative steps, with no intermediate array |
| `std.sequence` | Eager map/filter/reduce, take/skip/reversed, any/all/each, and borrowed views |
| `std.game` | Transform component and Updatable interface |
| `std.testing` | expect, expectEqual, expectNear, fail for built-in tests |

Public modules are written in Less, including containers, events, ECS, Random, Sequence, and FrameClock. OS operations, libm, and coroutines use backend interfaces. See the [standard library reference](standard-library.md) for compatibility changes and complexity.

`PriorityQueue` removes the maximum element. Hash containers have no guaranteed iteration order. The standard hash functions support primitive values and strings. A custom hashing and equality protocol remains future work. RingBuffer rejects pushes when full and `pop` returns `T?`. Where provided, use `contains` to check for a missing element before using `at` or `get`, which terminate on invalid access.

References to container elements can become invalid when elements are removed or storage moves. The compiler catches some cases. Sequence runs transformations eagerly, owns the resulting elements, and provides a borrowed view through `values`.

## Async and await

```less
import std.task as task;
import std.http as http;

struct DownloadError { u32 code; };

async string download(new string url) throws(DownloadError) {
    var response = await http.getAsync(url);
    if !response.ok() { throw DownloadError(response.error); }
    return response.body;
}

async int main() {
    try {
        var text = await download("https://example.com/");
        return text.length() > 0 ? 0 : 1;
    } catch (DownloadError error) {
        return 1;
    }
}
```

A task starts lazily on `start`, `get`, or `await`. An `async int work()` declaration returns `Task<int>` to callers and accepts an `int` in `return`. The spelling `async Task<int> work()` is equivalent. An `async void` call returns `Task<void>`. `Task<T>`, `async`, and `await` are built in. Import `std.task` for timers and task groups.

`task.joinAll(children)` starts all input tasks and returns results in input order. For `Task<void>[]` it returns `Task<void>`. Group helpers accept tasks with no unhandled typed errors. Canceling the group destroys unfinished children. In a game loop, `task.pollReady(budget)` runs up to `budget` ready steps without waiting for timers. Synchronous `get()` inside an async function triggers a warning and suggests `await`.

`task.scopedAll(children, callback)` starts an array of tasks and passes it to a synchronous callback. Any unfinished tasks in the array are canceled when the callback exits. The callback can get individual results with `get()` or run a limited number of ready steps through `pollReady`.

`io.readTextAsync(path, maxBytes)` reads a file on a worker thread and reports `FileNotFound` or `FileReadError` at `await` or `get()`. Canceling the task stops waiting. An in-progress read may finish on the worker using its own copy of the path.

`io.writeTextAsync(path, text, append)` writes on a worker thread and reports `FileWriteError`. For saves, use `save.writeSaveAsync(path, version, payload)` and `save.readSaveAsync(path, version, maxBytes)`. A write uses a temporary file before replacing the destination. A read checks the same header and version as the synchronous API. Canceling the wait can leave an in-progress write running and does not roll it back.

`task.race(first, second)` returns the first completed result and cancels the other task. Two `Task<void>` values produce `void`. When both are ready, their observed completion order determines the result. Child completion wakes the waiting task without a polling loop.

`task.raceAll(children)` does the same for an array. With `Task<T>[]` it returns an `(index, value)` tuple using a zero-based index. With `Task<void>[]` it returns only the index. An empty array reports `EmptyTaskGroup`.

`task.withTimeout(child, seconds)` returns the child result or reports `TaskTimeout` at `await` or `get()`. On timeout, the child is canceled and its `defer` statements run. A zero timeout accepts only an already finished result. The helpers accept tasks that have handled their own typed errors. Cooperative cancellation takes effect at suspension points.

`task.withTimeoutOr(child, seconds, fallback)` returns the fallback on timeout. For `Task<void>`, `task.completesWithin(child, seconds)` returns `true` on completion and `false` on timeout. Both cancel the timed-out child.

```less
import std.task as task;

async int load() {
    await task.delay(0.01);
    return 42;
}

async int main() {
    try {
        int score = await task.withTimeout(load(), 0.5);
        return score == 42 ? 0 : 1;
    } catch (TaskTimeout error) {
        return 2;
    }
}
```

A task owns its coroutine frame. `await`, `get`, and moving a task consume its value. The compiler rejects tracked reuse, and the runtime checks for empty or consumed handles. Canceling a started task and destroying its frame runs destructors and `defer` cleanup.

Async arguments and results must be owned values. Direct references, slices, and known aggregates containing borrowed fields are rejected to protect the frame's lifetime. Use `new` parameters to copy strings and classes. Async instance methods and configurable coroutine-frame allocators are currently unsupported. Pass the required data to a free function.

A task stores its `throws` errors for handling at `await` or `get()`. Use `var` for a local task to retain its error types. Assignment to an explicitly typed `Task<T>` without those error types may be rejected.

The scheduler is cooperative. Computation without suspension points blocks its thread. `http.getAsync` performs network operations on a worker with its own argument copies. Canceling stops the wait, while an in-progress request can continue until completion or timeout. WinHTTP timeouts apply to individual phases. HTTPS certificate verification stays enabled.

`http.Response` contains status, body, and error. `ok()` requires successful transport and a 2xx HTTP status. `io.IOResult` contains ok, text, and error, with reads limited by `maxBytes`. Text reads preserve bytes including NUL. Windows API paths and strings require valid UTF-8 and reject embedded NUL.

## Deferred cleanup and errors

```less
import std.streams;

int main() {
    var file = FileStream("save.txt", "wb");
    if !file.isOpen() { return 1; }
    defer file.close();
    file.write("saved");
    return 0;
}
```

`defer` runs in reverse registration order when leaving the current scope through normal completion, `return`, `break`, `continue`, error propagation, or destruction of a started coroutine. Deferred code reads captured variables when it runs. It cannot execute `return`, `throw`, `await`, or unhandled throwing calls. Abrupt process termination, `panic`, and `system.exit` can bypass cleanup.

Regular `try/catch` and scope-level `catch` use the Less error rules. Async errors use the same explicit result representation.

## Composition and inheritance

```less
struct Movement {
    float x = 0;
    void move(float delta) { x += delta; }
    float position() const { return x; }
};

class Player {
    Movement movement;
    delegate movement;
};
```

Calls to `player.move(10)` and `player.position()` forward to the movement component. The generated methods follow ordinary type, overload, const, and access rules and expose only public component methods. The compiler diagnoses signature conflicts and delegation cycles. It substitutes type arguments for generic fields. The component type must be known.

A component method returning `this` returns a reference to the component. Async methods cannot currently be delegated. Single inheritance and interfaces can coexist with composition.

For game objects whose capabilities change at runtime, use ECS.

```less
import std.ecs as ecs;

struct Health { int value; };

int main() {
    World world;
    ComponentStore<Health> health;
    var player = world.create();
    health.set(player, Health(100));
    health.get(player).value -= 10;
    world.destroy(player);
    return health.contains(player) ? 1 : 0;
}
```

An `Entity` contains a world ID and a generation number. Destroying an entity immediately removes its components from attached stores. Destroying a `World` removes the components of all its entities. A store does not extend the world's lifetime. `each` uses a snapshot of IDs and copies of values, so the callback can modify the store. To update the original components, use `get` and `set`.

`ecs.planSystems(systems)` returns ordered groups of indices into the original `SystemSpec[]`. List dependencies in `after` and declare access with `store.readAccess()` and `store.writeAccess()`. Reads of the same store can share a group, while writes conflict with all access to that store. Registration order breaks ties among ready systems. Duplicate names, unknown dependencies, and cycles return `SystemPlanError`. The plan reflects declared accesses. `World` and `ComponentStore` are currently single-threaded.

`FrameProfiler.record(seconds)` saves the last 120 frame durations. For negative values, NaN and infinities, the method returns `false` and skips the measurement. `stats()` calculates the mean, 95th percentile and maximum. Measurements are stored in a fixed buffer without allocating memory per frame.

ObjectPool checks pool identity and slot generation. A handle to a released slot cannot resolve to a replacement object. Raw pointers and references to the released object still expire.

Signal calls handlers synchronously on the emitter's thread and borrows the payload for the duration of dispatch. A task returned by a handler does not start automatically. New subscriptions wait for the next emission. Disconnected subscriptions are skipped, and one-shot subscriptions are removed before invocation, including for reentrant emissions. Retained callbacks must own local state through explicit `new` captures. Signals and containers are single-threaded.

## Built-in tests

```less
import std.testing as testing;

test "addition" {
    testing.expectEqual(2 + 2, 4);
}
```

```powershell
.\build\lessc.exe test examples\builtin_tests.les -I library -o build\tests.exe
```

`--test` is also accepted. Tests run in separate processes so a panic in one does not hide the remaining results. A failure produces a nonzero exit code. Normal builds omit test bodies. The suite includes tests in loaded modules. Whole-project discovery, allocator leak reports, and per-test timeouts are currently unavailable.

## CFrame

The API follows [Roblox CFrame](https://create.roblox.com/docs/reference/engine/datatypes/CFrame), a Roblox engine type exposed to Luau.

Constructors accept positions, position and target pairs, quaternions, or matrices. Additional constructors include `lookAt`, `lookAlong`, `fromMatrix`, `fromAxisAngle`, `fromRotationBetweenVectors`, `Angles`, and `fromOrientation`, with six Euler rotation orders. The API exposes position, rotation, coordinates, basis vectors, and operations such as `Inverse`, `Lerp`, `Orthonormalize`, point and vector transforms, `GetComponents`, Euler and axis-angle conversion, `FuzzyEq`, and `AngleBetween`.

The basis stores right, up, and back as columns. `LookVector` is the negation of back. `a*b` composes transforms, and `frame*point` transforms a point with translation. Use `VectorToWorldSpace` and `VectorToObjectSpace` for directions without translation. Angles are in radians. `Lerp` follows the shortest quaternion arc and interpolates position linearly.

Construct a frame with `CFrame(...)` or `CFrame.identity()`, and select an Euler order such as `RotationOrder.XYZ`. Methods take a single operand without Luau-style varargs. Less stores floats and has its own binary layout. A zero direction or axis produces neutral rotation. A degenerate up vector selects a fallback basis. `Inverse` assumes an orthonormal basis. Use `Orthonormalize` to repair a basis with scale or shear first. See the root third-party notice for the Euler extraction formulas.

## Software framebuffer and mouse

`Window.blit(const &u32[] pixels, sourceWidth, sourceHeight, x, y, width, height)` copies a software-rendered frame to the back buffer. Pixels use `0x00RRGGBB` and rows are top to bottom. The method checks the array size and scales with nearest-neighbor sampling. It borrows the array only for the call. Call `present` afterward.

`captureMouse(true)` enables relative raw input for the focused window, hides and confines the cursor, and reports success. `captureMouse(false)` releases capture. Focus loss or window destruction also releases it. Mouse deltas accumulate per poll and reset on the next poll. `hasFocus` and `isMouseCaptured` report state. The adapter permits one captured window per process.

[IRON SECTOR](../examples/doom/README.md) demonstrates raycasting, sprites, weapons, and enemy AI written in Less, with English source comments and gameplay tests.

## Remaining work for a stable release

`--emit-ir FILE` writes a typed IR with control-flow blocks, call bindings, move analysis, and summaries of returned reference origins. The C++ backend still generates from the typed AST. Tracking references in complex aggregates, aliases, and mutations across calls remains incomplete.

Remaining language work includes a dedicated comptime and reflection implementation, the specified ABI for enums, interfaces, and errors, complete function and closure types, and syntax compatibility. Game tooling still needs GPU rendering, fuller audio, texture and model loading, gamepad support, physics, packaging, and debugging. The window module uses GDI for 2D drawing. CFrame provides 3D math.
