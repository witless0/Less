# Less fundamentals and comparison with C++

These measurements and implementation checks target Windows x64 with GCC.

| Area | What you can verify today | Remaining work |
| --- | --- | --- |
| 1. Measurements | Matched Less and C++ kernels for arithmetic, arrays, and line reading, with correctness checks, execution time, build time, and executable size | Add ECS, memory, frame-time, and rebuild measurements |
| 2. Semantics | Checked `i64` arithmetic and documented conventions | Unify numeric conversions, evaluation order, and edition compatibility |
| 3. Compiler | Shared symbol index, optional textual IR, parser backtracking without copying the token stream | Unify typing and code generation around a representation that models errors and cleanup precisely |
| 4. Safety | Mutation checks, argument-based reference origins, and control-flow analysis of reassigned return slices | Track aliases, partial moves, and lifetimes of fields and closures, including error paths |
| 5. Cost | Counters for owners, raw allocations, and array buffers, plus a fixed-capacity stack and an arena | Configurable container allocators, accounting for copies, and a checked allocation-free mode |

## Comparative measurements

```powershell
cmake --build build
py -3 benchmarks/compare.py --runs 7
```

Both versions use the same GCC toolchain with `-O2`. The C++ array kernel uses checked `at` access. The benchmark excludes warm-up, alternates program order, and verifies matching checksums. Programs measure their own runtime. Build time includes invoking the driver and linking. `build/benchmark.json` records measurements, medians, and tool versions.

To compare changes, run on the same machine and choose a new path with `--output`. Avoid background tests during sampling. These three kernels measure only the selected programs. The text kernel processes the same bytes, including NUL, and excludes string construction from timing. Executable size includes runtime and static library differences.

`--rebuilds 7` also measures a cold build and seven rebuilds with confirmed native cache hits. Rebuild time includes the frontend, preprocessor, and linker. The report stores individual results and medians in `build.lessIncremental`.

## Numbers and ownership

A parameter with a concrete struct, class, or string type borrows its argument for reading. `void inspect(Point point)` accepts a read-only reference without copying. `Point& point` permits changes to the original and `new Point point` makes a copy. `const Point&` spells out the read-only case. The older `&Point` syntax is accepted for compatibility. The address-of operator remains `&value`.

Primitive types, pointers, built-in arrays, and bare generic parameters retain their existing passing rules. Coroutine handles retain ownership transfer. The borrowing default applies to parameters. A local `Point point` still stores a value. Use `new` to request a mutable local copy of a struct parameter.

`std.integer` provides `checkedAdd`, `checkedSub`, `checkedMul`, and `checkedDiv` for `long` (`i64`). Each returns `long?`, with `null` for overflow or division by zero. Successful division truncates toward zero. The functions check bounds before performing arithmetic.

`checkedInt(long)` and `checkedU32(long)` return `null` if the value cannot be represented in `int` or `u32` respectively.

An explicit floating-point-to-integer conversion truncates toward zero. A result outside the target type's range, infinity, or NaN causes a runtime diagnostic. Conversion to `bool` follows its own rules.

The GCC backend uses `-fwrapv` for ordinary arithmetic. Mixed types and potentially narrowing conversions still need a Less-specific contract. See [implementation status](implementation-status.md) for the current rules.

A mutable method or an `&T` parameter can potentially change storage. The compiler rejects the call if it can see a live view of that storage. This conservative check can also reject calls that happen to leave the buffer unchanged. Built-in container operations are modeled separately. Analysis of arbitrary aliases, external code, and unknown reference origins remains limited.

## Memory costs

`lessc source.les --allocation-stats` enables counters for the current thread. `memory.allocationCounts()` reports cumulative counts of owners (`owners`), raw blocks (`rawBlocks`), dynamic array buffers (`arrayBlocks`), and bytes requested (`requestedBytes`). Take snapshots around the code under measurement. Raw bytes include allocator alignment overhead. These counters track allocation requests. String buffers, coroutines, and native library allocations are outside their scope. With the flag disabled, counters stay zero and `memory.allocationStatsEnabled()` returns `false`.

`std.arena.Arena` owns one fixed-size raw block. `allocate(bytes, alignment)` returns an address or `null`, leaving the arena unchanged on failure. Addresses expire when the arena is reset or destroyed. The caller is responsible for destroying objects constructed in the raw storage.

`std.fixed_stack.FixedStack32<T>` holds up to 32 items in inline slots. `push` returns `false` when full, and `pop` returns `null` when empty. The buffer has fixed capacity. The cost of moving, copying, or destroying an item depends on its type.

## Tests

```powershell
ctest --test-dir build -R "^foundation$" --output-on-failure
```

The test checks arithmetic limits, counters in both modes, stack capacity, and rejection of mutation while a live view exists.
