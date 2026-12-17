# Changes

## 0.4.4

Complete full module qualifiers and leading-dot sibling qualifiers. Keep unqualified exports and explicit import aliases available in completion.

## 0.4.3

Complete members inside nested calls, conditions, and indexes. Rank suggestions using known argument and condition types. Include lambda parameters and loop variables in their scopes. Replace the full identifier when completing in the middle of a name.

## 0.4.2

Show constructor parameter hints for record calls, direct initialization, and `new`. Member completion can follow an inferred factory return while the file is incomplete. Watch for changes to `.lss` modules.

## 0.4.1

Compiler diagnostics link to the candidate declarations for ambiguous calls and to the owner and borrow for storage conflicts. Added reflection and annotation completions and updated the bundled standard library.

## 0.4.0

Added string copy/substring, mutable cut and casing extensions with Unicode 17.0 tables. Read-only receivers exclude mutating methods from completion.

Standard library implementations now live in Less. Bundling includes internal backend declarations; internal adapters are excluded from auto-import suggestions. Collection iteration completion follows iterate/values/at protocols.

Framebuffer blitting and opt-in relative mouse capture support the IRON SECTOR raycasting example. Bundled game and platform modules, coroutine tasks, events, pools, ECS, CFrame and colors. Added syntax highlighting for defer, tests and component delegation; test bodies participate in the editor index.


## 0.3.0

Exported transparent type aliases with specialized member completion, alias navigation and hover. Bundled std.memory interface, allocation/lifetime completion and compiler-instantiated constructor signatures.

## 0.2.3

Infer result types through scoped `unsafe` expression prefixes. The compiler also accepts `unsafe` before individual calls, assignments, declarations and control statements.

## 0.2.2

Generic extension receiver matching, nested type deduction, concrete specialization filtering and independent generic method parameters. Compiler-backed navigation and signatures support explicit extension method type arguments.

## 0.2.1

Resolve compiler-scoped nested record types and contextual self types in completion, including `this*` and `&this`.

## 0.2.0

Compiler-backed semantic analysis for unsaved buffers: authoritative variable and operator result types, selected overload definitions, instantiated generic signatures and live frontend diagnostics. Snapshots validate document versions and dependency hashes; incomplete code retains tolerant completion. Execution respects workspace trust, cancellation and timeouts.

## 0.1.0

Initial local release: Less language server, generic and standard-library completions, auto imports, signatures, navigation, local rename, semantic tokens, inlay hints, compiler diagnostics, snippets and build tasks.

