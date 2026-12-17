# Less 1.7 implementation status

This page describes the experimental compiler against `spec/less_language_standard.md`. The tests verify selected behavior. Full conformance and comprehensive memory-safety guarantees remain future work.

| Area | Implemented | Limits |
| --- | --- | --- |
| Source files | UTF-8 validation, BOM handling, `.les`, `.lss`, and `.less` files, `#` comments, and source locations in diagnostics | Identifiers currently use ASCII |
| Literals | Decimal, hexadecimal, binary, separators, floating-point, character, byte string, and interpolated string literals | Nested quotation marks in interpolation need further work |
| Operators | Arithmetic, comparisons, logical and bitwise operators, exponentiation, ranges, assignments, primitive `as string`, and custom `Type operator as()` | The C++ backend handles mixed numeric conversions. [Conversion rules](conversions.md) |
| Precedence | Right-associative `^`, `-2 ^ 2 == -4`, ranges below arithmetic, and `^^` for XOR | The backend can accept some operations beyond those specified |
| Primitives | Fixed-width integers and aliases, bool, float, double, usize, isize | Execution verified on Windows x64 |
| Nested and self types | Nested classes and structs, separate scopes, generic shadowing, and `this`, `this*`, and `&this` in fields, parameters, and explicit returns. [Examples](this-return.md) | Partial lifetime analysis of reference fields. Qualified names for nested types are unsupported outside their class |
| Aliases | `export type Vec2f = Vector2<float>;`, transparent aliases, construction, parameters, returns, imports, and JSON definitions. [Rules](type-aliases.md) | Module scope only. Generic aliases and multiple levels of pointer declarators are unsupported |
| Manual memory | Aligned allocation, placement construction, destruction, create/dispose, size overflow and null checks, generic nodes containing strings and class owners. [API](memory.md) | The caller tracks active slots and aliases, pairs allocations with the correct deallocator, and destroys each object once |
| Tuples | Unit, one-element `(x,)`, multiple elements, and `.0` access | Uses C++ tuples. The ABI is unspecified |
| Collections | Fixed and dynamic arrays, maps, slices, and nested and partial initializer lists. Nonempty lists can infer a common element type. [Array rules](array-initializers.md) | Minimal built-in container methods. Empty lists need a contextual type |
| Bounds | Index checks for arrays, strings, vectors, and slices, plus slice-range checks | Violations terminate the process with a diagnostic |
| Nullable values | `T?`, `null`, `??`, `?.`, and narrowing in simple checks and logical expressions | Partial analysis of aliases and mutations through calls |
| Functions | Signatures, calls, recursion, forward declarations, defaults, generic free functions, contextual result inference for a single candidate, and linked overload diagnostics. [Rules](overloads-and-conditionals.md) | Some dependent generic calls, constructors, and operators are checked by the C++ backend |
| Conditional expressions | `condition ? yes : no`, nesting, lazy branches with throws, common numeric types, nullable results, and move checks. Stored borrows can track multiple origins | Stored borrows require trackable storage |
| String parameters | `string` borrows for reading, `&string` borrows for writing, and `new string` makes a copy. Applies to methods, constructors, and lambdas | Containers of strings retain their normal passing rules. C FFI uses the declared signature |
| Control flow | if/else, while, C-style for with multiple initializers, range and collection loops, indexed iteration, return/break/continue, and throwing calls in conditions and increments | Conservative move analysis in loops |
| Structs | Fields, methods, constructors, destructors, copies, generics, and operators | Backend can reject copying a struct with unique owners |
| Classes | Unique ownership, automatic moves at ownership transfers, RAII, `const` methods, and use-after-move and partial-move checks | Conservative control-flow analysis |
| Inheritance | One base class, virtual/override/final/abstract, and `super(...)` at the start of a constructor | Uses the C++ object model |
| Returning `this` | Borrowed receiver, implicit return, early `return;`, const, generics, virtual overrides, and throws. [Rules](this-return.md) | Inherited methods retain the declaring class's static type. `?.` is unsupported. Throwing calls on temporaries require a local variable |
| Access | public/private/protected and access blocks | Top-level visibility uses `export` |
| Static classes | Restrictions on instantiation, generics, inheritance, lifecycle operations, and members | Emitted as a struct with a deleted constructor |
| Properties | get/set, expression and block accessors, compound assignments with a single receiver evaluation | Complex custom operator effects need further checks |
| Extensions | Generic receivers and method type parameters, specialization, overloads, const, `&this` and `this*` returns, JSON metadata, and VS Code completions. [Rules](extensions.md) | Methods only. Private fields remain inaccessible. Selective and transitive imports do not activate extensions |
| References | `T&` and `const T&` borrow without moving. Legacy prefix syntax is accepted | Conflict and lifetime checks remain partial |
| Escape analysis | Rejects selected dangling returns and escaping closures, tracks origins across calls, loop aliases, and throwing paths, and can release a local borrow after its last statement-level use | Compound statements remain conservative. Safe code rejects untracked borrowed field initialization. General aggregate and alias analysis remains incomplete |
| Lambdas | Reference captures, `[this]`, `[&this]`, `[new value]`, and typed parameters | Partial escape checks and incomplete function and closure types |
| `new` parameters | String copies and deep copies of classes and supported containers | Complex user aggregates may need more support |
| Layout | `packed`, `alignas`, `sizeof`, and `offsetof` | The backend controls external layout and ABI |
| Unsafe operations | Pointer types, address-of and dereference in unsafe contexts, and pointer casts | Raw-pointer isolation remains incomplete |
| Enums | Payload variants, construction, switch expressions and statements, guards, and exhaustiveness checks | Uses C++ variant storage. Nested patterns and explicit discriminants are unsupported |
| Errors | `exception`, `throws E`, `throws (E, F)`, `throw`, explicit result lowering, scope catch, try/catch, and RAII cleanup | The specified register ABI is unimplemented. Handlers match exact types |
| Async/await | `async R` returns `Task<R>`. Includes await, start/get/cancel, cooperative scheduling, timers, joinAll, pollReady, and typed background reads | Async instance methods, borrowed payloads, and configurable frame allocators are unavailable. Scheduling does not parallelize computation automatically |
| Comptime | Compile-time functions and expressions lowered through C++ `consteval` | No dedicated interpreter or general first-class `type` model |
| FFI | `extern "C"`, imports via `__name(...) as native_symbol`, and linking native objects and libraries | C-compatible signatures only |
| Modules | Search roots, explicit aliases, full qualifiers such as `std.console`, and sibling qualifiers such as `.input`. Exports remain visible by their unqualified names | Separate compilation caches, type-name collisions, and transitive re-exports need work |
| Standard library | KMP search, split/trim/replace, nullable parsers, and string extensions. [Text API](text.md). UTF-8 and code-point operations, Windows console I/O, and UTF-8 streams. [Unicode API](unicode.md). Library arrays. [Array API](array.md) | No grapheme segmentation, normalization, or case folding. Element reference analysis is partial. Floating-point parsing crosses the native boundary |

The [game and platform guide](game-development.md) covers math, random, time, CFrame, color, Win32, HTTP, I/O, pools, ECS, and ranges, plus `defer`, tests, and delegation. `--emit-ir FILE` writes typed IR for additional analysis. The C++ emitter uses checked AST types.

## Differences from the full specification

The [semantic analysis and JSON API](semantic-analysis.md) resolves names and bindings, checks arguments, returns, and assignments, and provides editor data. It can defer dependent generic expressions. `--check` also runs emitter and backend checks.

1. The default backend generates C++20 and invokes GCC for native output. An experimental LLVM backend supports a scalar subset.
2. Native calls follow the platform ABI. Ordinary Less parameters of concrete class, struct, or string type borrow for reading. `T&` allows mutation, `new T` copies, and legacy `&T` remains accepted. External calls use the platform C ABI.
3. Errors lower to an explicit result with optional values and variant errors. The fixed register-pair ABI is unfinished.
4. Struct implementations of interfaces use C++ virtual dispatch. The specified fat-pointer layout `[data, vtable]` is unfinished.
5. Enums use variant storage. Their layout is unstable for FFI.
6. Classes use unique owners and RAII. Lifetime, alias, conditional move, reference field, and returned view checks remain incomplete.
7. GCC uses `-fwrapv` for signed arithmetic. Basic expressions check zero divisors, negative integer exponents, and invalid shifts. Some edge cases still need language-level rules.
8. Class declarations produce valid unique owners by default. The specification still needs to reconcile zero initialization of reference fields with non-nullability.
9. Diagnostics from GCC can show generated names such as `ls_*` and C++ types. `#line` preserves the Less source location.

## Remaining compiler work

Complete the typed representation and control-flow lifetime analysis, async frame allocators and safe receivers, interface ABI, enum and error layout, comptime and reflection, and remaining grammar gaps.

The public libraries are written in Less and use explicit runtime bindings for native operations. See [standard-library.md](standard-library.md).
