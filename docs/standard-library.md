# The standard library

You can replace the modules in `library/std` with your own library. The compiler resolves runtime bindings from `extern` declarations and checks borrowing against contracts in the source.

- `void register<F>(escapes F callback)` declares that the callback may outlive the call. The compiler checks known captures of local values. Use `new` captures to own state. A wrapper that passes its parameter to this function also declares it `escapes`.
- `void clear() invalidates(Storage)` declares that the call may mutate storage of this type, including concrete generic specializations. The compiler checks live local storage borrows at the call site. `std.ecs` uses this contract for entity deletion and command queues.

## Implemented in Less

| Area | Implementation |
| --- | --- |
| math | clamp, stable lerp, smoothstep, inverseLerp, moveTowards, angle conversion, numeric checks, and libm wrappers |
| random | SplitMix64, uniform double, integer with rejection sampling, Box-Muller, Fisher-Yates |
| list | Doubly linked nodes, allocation and cleanup, insertion and removal, deep copy, and an iteration cursor |
| collections | Circular deque, stack, queue, binary max-heap, open-addressed hash map and set, sorted map and set, bitset, ring buffer, and sparse set |
| hash | FNV-1a; runtime provides only representation of key bytes |
| pool | Slots, free indices, owner and generation checks, and value cleanup |
| event | Subscriber list, virtual callback adapters, one-shot subscriptions, disconnection, reentrant dispatch, and deferred cleanup |
| ecs | World registry, entity generations, component stores, removal notifications, and iteration snapshots |
| range / sequence | Lazy ranges and eager transformations, including owned elements |
| time | Stopwatch, FrameClock, and argument validation for sleep |
| streams / io | MemoryStream, line reading, file data accumulation, size limits, and I/O results |
| http | Responses, bounded reads, get/post, and async wrappers with owned background state |
| window / system | Public wrappers over platform operations |
| task | Owned Task wrapper, public methods, delay/yieldNow, and poll/run/start |
| testing | Assertions and reporting for built-in tests |
| memory | Alignment, allocation headers, size checks, allocation and release, and explicit copying |

The array, text, unicode, console, vector, cframe, color, and game modules are also written in Less. `std.internal.utf8` provides shared UTF-8 primitives, and `std.internal.unicode_case` provides packed Unicode 17.0 case tables.

## Platform bindings

Any module can declare access to compiler-supplied primitives through `extern "runtime.core"`, `"runtime.numeric"`, `"runtime.platform"`, `"runtime.coroutines"`, `"runtime.console"`, `"runtime.text"`, or `"runtime.memory"`. Native adapters in `std` use the `___` prefix. Existing declarations using `__` remain accepted. `Task<T>` is a built-in type with `ready`, `start`, `get`, and `cancel` methods. Public APIs use ordinary names such as `console.writeLine()` and `task.poll()`.

```less
extern "runtime.coroutines" {
    Task<void> ___suspend(double seconds);
}

async int main() {
    await ___suspend(0.01);
    return 0;
}
```

This example builds without the `library` directory. Native builds still require the SDK's runtime headers and the system toolchain. Use `extern "C"` for other native libraries. `as` specifies the exact external symbol name.

The runtime boundary covers these operations.

- Raw memory allocation and release, and operations on value representations.
- Clocks, sleeping, entropy sources, and identifiers.
- libm functions such as sin, sqrt, and exp.
- System files, directories, environment, processes, windows, GDI, input, and WinHTTP handles.
- Starting a system thread with an owning closure.
- Coroutine frames, promises, suspension and resumption, and the scheduler queue.

The backend also implements built-in strings, `T[]`, nullable values, native ABI details, and destructor calls. These are the primitives on which the library runs.

`extern "runtime.memory"` provides `___sizeOf<T>()`, `___alignmentOf<T>()`, `___construct<T>(storage, ...)`, and `___destroy<T>(pointer, count)` for layout and lifetime operations on `T`. In this binding group, `as` sets the Less name, as in `export usize ___sizeOf<T>() as sizeOf;`. `___allocate` and `___create` call the declaring module's `allocateStorage<T>(usize count)`. `___deallocate` and `___dispose` call `releaseStorage<T>(T* storage)`. `std.memory` implements those functions and alignment policies in Less.

## Iterating user-defined collections

`for value in collection` uses the following protocols.

1. `iterate()` returns the cursor with `hasNext()` and `next()` – suitable for connected structures.
2. `values()` returns an array or slice – suitable for continuous storage.
3. `size()` and `at(index)` are index bypasses, including Range.

The collection expression is evaluated once. Indexed iteration with two variables is also available. `List` uses a cursor for O(n) traversal. The cursor borrows elements for reading. Use `at` to mutate an element. Removing or clearing elements while iterating invalidates the cursor.

## Compatibility and limits

- Random uses SplitMix64. A seed produces a reproducible bit stream that differs from the old mt19937_64 sequence. The generator is unsuitable for cryptography.
- List is an owning class. Ordinary parameters borrow it, and an explicit copy creates separate nodes.
- Signal, ObjectPool, World, and ComponentStore have unique identities and private copy constructors. Keep one owner and pass borrows instead of using `new` or `copy`.
- HashMap and HashSet have expected O(1) lookup, insertion, and removal. Numeric, bool, and string keys are supported. Custom hashing remains future work. +0.0 and -0.0 hash alike. Iteration order is unspecified.
- OrderedMap and OrderedSet use sorted arrays with O(log n) lookup and O(n) insertion and removal.
- World validates generation numbers and notifies component stores immediately on removal. World, ComponentStore, and Signal are designed for single-threaded use.
- Compile-time lifetime checks remain partial. Unsafe list and event internals follow the same lifetime contracts as other manual memory operations.
- Canceling a background HTTP task stops waiting. The worker can still finish and owns its arguments and result.
- Numeric corner cases and ABI behavior follow the documented backend rules.

## Tests

```powershell
cmake --build build
ctest --test-dir build --output-on-failure
py -3 tests/std_source.py build/lessc.exe
```

The `std_source` suite exercises resource ownership, list copying, reentrant event dispatch, hash table rehashing and tombstones, extreme ranges, and memory alignment. It also checks that emitted C++ does not alias the old public `less_game` container and game-system implementations.
