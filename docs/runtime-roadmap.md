# Release readiness roadmap

## Implemented and tested

- Coroutines, `Task<T>`, await, scheduling, cancellation with frame destruction, and typed errors at await or get.
- LIFO cleanup with `defer` on control-flow exits and Less errors.
- Isolated test blocks, success and failure reporting, and omission of test bodies from normal builds.
- Native Windows windows, 2D drawing, keyboard and mouse input, streams, and synchronous and asynchronous HTTP.
- Math, random, time, containers, object pools, ECS, ranges, sequences, and colors.
- CFrame transforms, quaternion slerp, and six Euler rotation orders.
- Component method forwarding alongside inheritance and interfaces.
- Typed IR and additional checks for moves and reference origins.
- Experimental scalar LLVM and GCC object-file caching. [Native build guide](native-build.md).
- Scalar LLVM division, the JSON import graph, and the `run` command.
- Call, index, shift, and other operator overloads, including assignment through a mutable reference returned by a call.
- Selective component method forwarding, queued ECS deletion, a scoped child task, and versioned saves.
- Generation and import of C declarations for a Windows x64 ABI subset. [Mixed builds](native-build.md).
- Scalar LLVM support for `?:`, `&&`, and `||`, aliases of generic specializations, and resolution of C `typedef` chains.
- Local TOML project manifests and commands to build, run, test, and package assets.
- ECS joins over two stores, joining two tasks, and loading versioned saves for migration.
- Scalar LLVM imports, locked local dependencies, callback-based save migration, and joins of two `Task<void>` values.
- C ABI definitions, linking GCC and LLVM objects together, and per-unit caching for `build.units`.
- More-specific generic overload selection, an ECS index that preserves ordering, mixed-result `Task.join`, and asynchronous WAV playback via WinMM.
- Typed `catch` chains, `throws` operators, and explicit IR edges for throwing calls, `await`, and `throw`.
- Short `async R` declarations, joins of homogeneous tasks, completion-driven races, canceling timeouts, and budgeted ready-task polling.
- Racing task arrays with the winner's index, timeout fallback values, background writes, and asynchronous versioned saves.
- Integer shifts, complements, and exponentiation in LLVM, `W_SHIFT_COUNT` and `W_INTEGER_NARROWING`, and Windows x64 C ABI checks for `bool`.
- Four native object variants cached per output and JSON timings for build stages.
- Deterministic ECS scheduling over declared accesses, `scopedAll`, and statistics over the last 120 frames.

## Open milestones

| Area | Remaining work |
| --- | --- |
| 6. Backend | LLVM lowering for aggregates, ownership, and errors. Comparable optimization benchmarks on game projects |
| 7. Build system | Automatic module separation, semantic and generic specialization caches, external package and toolchain management |
| 8. Language | Generic contracts, full function types, nested patterns, and dedicated comptime support |
| 9. Composition | Execute the ECS plan and validate actual component access before parallel execution |
| 10. Async | Groups with typed errors, cancellation of in-progress I/O, and checked cross-thread state transfer |
| 11. Game stack | GPU rendering, multichannel sound, physics, asset tools, and debugging distributable games |
| 12. Compatibility | Aggregate ABIs, generated C++ adapters, and debugging across language boundaries |

## Compiler work

- Complete frontend typing for dependent generics and operators.
- Move code generation to typed IR, model exceptional edges precisely, and extend lifetime and alias analysis to aggregates containing references.
- Resolve cross-module type-name ambiguity and complete re-exports.
- Finish function and closure types, pointer declarators, and remaining patterns and syntax.
- Specify numeric conversions and the ABI, including layouts for enums, interfaces, and errors.
- Add dedicated comptime and reflection support, coroutine-frame allocator control, and safe async instance receivers.
- Automate testing of the installed SDK, exercise GitHub CI, and fuzz parsing, semantic analysis, runtime, and diagnostics.

## Game stack

- GPU rendering, audio, assets, gamepads, physics, profiling, and debugging.
- Stable container APIs and custom hashing, equality, and ordering.
- Determinism policy for fixed time steps, system ordering, portable RNGs, and state preservation.
- Package management, project manifests, incremental builds, and game distribution.

See the [game development guide](game-development.md) and [implementation status](implementation-status.md) for current behavior and limits.
