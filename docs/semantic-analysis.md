# Semantic Analysis and the JSON API

VS Code shows Less diagnostics as you edit. `S_UNSAFE_REQUIRED` marks raw-pointer operations and calls to unsafe functions, including those in `std.memory`. The `unsafe` function modifier applies at the call site. Inside the function, pointer operations still require an unsafe block or prefix.

`W_REDUNDANT_UNSAFE` flags unnecessary unsafe contexts. `W_UNUSED_LOCAL` flags unused local numeric variables. Use a leading `_` for intentionally unused names. On save, VS Code also displays backend warnings from a successful check.

`W_ZERO_DIVISOR` flags a literal zero in integer division or remainder. Analysis of returned references and slices tracks origins through arguments of extension methods.

`S_UNHANDLED_ERROR` marks a call, operator, `await`, or `throw` whose error goes unhandled. Matching accounts for generic specialization and module identity. **Propagate with throws** adds missing error types to the signature. A local fix inserts a handler in an existing `try` or before the throwing statement. Replace the generated `panic` stub with error-specific handling. `main` can use a local handler. `Ctrl+.` also offers fixes for duplicate `catch`, missing or redundant `unsafe`, and intentionally unused variables.

Control-flow analysis tracks the origins of returned slices. Reassignment changes the origin on the current path. At a merge, analysis considers all incoming origins, including loops. A possible origin in local storage produces `S_LIFETIME` on the return expression. Passing a slice by value preserves the origin of its buffer.

The analysis covers ordinary branches, loops, and local variables. Assignments through fields and arbitrary aliases, exceptional edges, and `defer` effects remain partially modeled.

`S_BORROW_CONFLICT` marks an operation that could invalidate a tracked borrow. Its `relatedInformation` list can locate the owner and the expression that created the borrow. VS Code exposes those locations in the diagnostic. When a returned view can originate from multiple arguments, the compiler checks each possible source. A local borrow can expire after its last use at a statement boundary. Compound statements, deferred uses, and operations that may retain a borrow can extend that period.

`S_AMBIGUOUS_OVERLOAD` links the best matching candidate declarations. `S_NO_MATCHING_OVERLOAD` links the available declarations and identifies unresolved generic parameters when applicable.

JSON mode also runs borrowing checks during in-memory AST lowering without launching GCC. These diagnostics use `S_LOWERING`. `W_UNREACHABLE` flags a statement after unconditional control flow. LSP severity `1` means error and `2` means warning. Warnings alone do not cause a failing exit code. This pass reports warnings in the root file and errors in both the root and imports.

Before generating C++, the compiler resolves names, checks types, and binds uses to declarations. The pass handles scopes, imports, member access, and overload selection. It checks initializers, assignments, arguments, return values, arrays, nullable types, and const references. The emitter uses the same overload rules.

```powershell
.\build\lessc.exe examples\core.les --analyze-json
.\build\lessc.exe examples\text.les -I library --analyze-json > build\analysis.json
```

This mode runs without GCC or intermediate C++ and executable files. The exit code is `0` if analysis finds no errors and `1` otherwise. A normal build and `--check` also run emitter and backend checks.

Use `--source-stdin` for unsaved text. The file argument gives the root path, and standard input carries its UTF-8 contents. The root file can be absent from disk. Imports resolve relative to it and to `-I` directories and are read from disk. The compiler leaves the root file untouched and preserves CRLF and Unicode paths on Windows.

## Response format

`schemaVersion: 1` uses `positionEncoding: "utf-16"`. Paths are absolute. Lines and characters are zero-based and range ends are exclusive. Text CLI diagnostics still use one-based lines and UTF-8 byte columns.

| Field | Contents |
| --- | --- |
| `success` | Analysis found no errors. Warnings may still be present |
| `complete` | There are no recovery errors or unresolved dependent types |
| `files` | Source paths and `contentHash`, a 64-bit FNV-1a hash of UTF-8 without an initial BOM, encoded as 16 hex digits |
| `symbols` | ID, name, kind, signature, parameters, module, parent, access, and declaration location |
| `expressions` | Expression type, token range, `target` declaration ID, and `deferred`. Resolved calls also carry the effective signature and parameters |
| `diagnostics` | Path, range, `severity`, `code`, message, and optional `data` field with types, imports, and positions for quick fixes |

Type objects have `name`, `display`, `args`, `arrays`, `reference`, `constant`, `nullable`, `pointer`, and `ownerReference`. Array dimensions run from inner to outer. `""` means dynamic, `".."` means slice, and a number means fixed length. Lambdas have type `function`, with parameters first and the result last in `args`.

An ID binds a use to a declaration, including shadowed locals and overloads. It depends on the path and position and may change after edits. For generic specializations, `target` identifies the original declaration. Types at the use site contain substitutions. Expression ranges identify anchor tokens. `scopeRange` conservatively extends from the enclosing declaration to the end of the file. The editor determines exact nested scopes with its local index.

## VS Code integration

`W_BLOCKING_TASK_GET` flags synchronous waiting in an `async` function. For a simple `job.get()`, **Replace Task.get() with await** substitutes `(await job)`. The parentheses preserve precedence.

Since version 0.2.0, the extension runs analysis after a brief editing pause in trusted projects. It sends unsaved root text through standard input. Completions, hover, signatures, definitions, and references use compiler data when available.

Document versions and dependency hashes invalidate stale results. If an open import differs from disk, save it before analyzing dependents. Compiler processes run sequentially, with time and response size limits and arguments passed directly without a shell.

With incomplete source, an unavailable compiler, or Restricted Mode, the extension uses its tolerant local parser. Unresolved dependent types are provisional. The Problems panel labels semantic diagnostics `lessc analysis`. Saving also runs `lessc --check` and labels its diagnostics `lessc`.

## Current limits

Ownership, lifetime, return coverage, exhaustiveness, and some native generic rules require the emitter or backend. Generic member references may be deferred, in which case `complete` is `false`. Interpolation does not yet provide anchors for nested expressions. Run `--check` or build to validate the full program.


## Typed IR

`lessc source.les --emit-ir output.ir` writes experimental typed IR with control-flow blocks, values, and resolved calls. Additional passes analyze potential moves and returned reference origins. JSON type records may include `taskErrors`. `display` includes deferred task error types. This is an additive schema 1 change, so clients may ignore unknown fields.

`invoke` edges for throwing calls, operators, and `await` list a success path and one path per error. `throw` goes to the nearest matching handler or to `error.propagate`. The C++ emitter still runs `defer` and destroys owners. Analysis of reference fields and call effects remains partial.
