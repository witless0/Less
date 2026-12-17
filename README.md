# Less compiler

Less is a compiled programming language for Windows x64. The compiler accepts `.les`, `.lss`, and `.less` files and produces native `.exe` and `.obj` files. See the [0.1.0-alpha.5 notes](docs/releases/v0.1.0-alpha.5.md) for the SDK and the compatible VS Code extension, version 0.4.3.

[Learn Less](docs/tutorial.md) is a chapter-by-chapter course from your first executable to a tested, multi-file combat simulation.

The standard library is written in Less in `library/std`. Alternative libraries can access platform operations through `extern "runtime.*"`. See the [standard library reference](docs/standard-library.md).

**The compiler implements part of the Less 1.7 specification.** It supports the core language, move semantics and RAII for classes, generics, collections, modules, error handling, tasks, `async`/`await`, `defer`, built-in tests, and a game library. Full lifetime analysis and a fixed Less ABI are still in development. See the [implementation status](docs/implementation-status.md) for details.

The [Less Programming Language extension for VS Code](editors/vscode-less/README.md) provides completion, generic type information, standard library support, signature help, navigation, and compiler diagnostics. Its README explains how to build the VSIX.

The [Less fundamentals guide](docs/foundation.md) covers comparisons with C++, checked arithmetic, and allocation diagnostics.

The [game development guide](docs/game-development.md) covers Win32 windows, input, fixed time steps, events, ECS, CFrame, containers, HTTP, async, and built-in tests. See `examples/game.les` for a runnable game and the [runtime roadmap](docs/runtime-roadmap.md) for the remaining work toward a stable release.

[IRON SECTOR](examples/doom/README.md) is a Doom-style shooter written in Less with a software renderer, enemies, doors, and a shotgun. Run `examples/doom/run.ps1` from PowerShell.

## Run a prebuilt compiler

From the repository root in PowerShell, run the following commands.

```powershell
.\build\lessc.exe examples\unicode.les -I library -o build\unicode.exe
.\build\unicode.exe
```

Expected output from the Unicode example follows. The greeting and the extracted word are Cyrillic test data.

```text
Привет, мир! 🚀
Bytes: 26, code points: 14
мир
```

The program then prompts for a name. The [Unicode and console guide](docs/unicode.md) covers UTF-8, invalid text, and Windows I/O. The [pointer guide](docs/pointers.md) explains `T*`, references, slices, and `unsafe`.

```powershell
.\build\lessc.exe examples\core.les -o build\core.exe
.\build\core.exe
$LASTEXITCODE
```

`core.exe` exits with code `60`. The example combines recursion, a generic struct, an array, a slice, a tuple, nullable values, a lambda, and loops.

[Returning `this`](docs/this-return.md) lets you chain method calls without copying the object or writing `return this;`. See `examples/this_return.les`.

[Overloads and conditional expressions](docs/overloads-and-conditionals.md) covers functions and methods with the same name, ambiguity diagnostics, and `condition ? yes : no`. See `examples/overloads.les`.

[Dynamic arrays](docs/array.md) covers `Array<T>` from `std.array`, a library wrapper around `T[]` with indexing, iteration, capacity management, insertion, and removal. See `examples/array.les`.

[Text processing](docs/text.md) covers searching, splitting, trimming, replacing, parsing primitive values, string methods, and Unicode operations. See `examples/text.les`.

[Generic extensions](docs/extensions.md) covers receiver and method type parameters, specializations, `const`, references to `this`, and import rules. See `examples/generic_extensions.les`.

[Low-level memory](docs/pointers.md) covers raw addresses, `null`, pointer arithmetic, bytes, allocation via the C ABI, and implementation limits. See `examples/pointers_low_level.les`.

[`std.memory`](docs/memory.md) covers aligned allocation and explicit construction and destruction. See `examples/memory.les`.

[Type aliases](docs/type-aliases.md) covers `export type Vec2f = Vector2<float>;`, imports, generic specializations, and editor navigation.

See [array initializer lists](docs/array-initializers.md) for inferred fixed lengths and [annotations and type queries](docs/annotations-reflection.md) for custom annotations, event dispatch, and live instance queries.

## Build from source

You need CMake 3.20+, Ninja, and a Windows x64 GCC toolchain with C++20 support. Add the MinGW-w64 `bin` directory to `PATH` and make sure `g++`, `cmake`, and `ninja` are available in PowerShell.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Keep the full `include` directory beside `lessc.exe`. CMake copies the runtime headers there automatically. Compiling Less programs also requires GCC. The standard library sources are in `library` and can be found with `-I library`. An installed SDK finds the library next to the compiler. To stage an SDK, run `cmake --install build --prefix build/sdk`.

## Commands

The [semantic analysis and JSON API guide](docs/semantic-analysis.md) covers name resolution, type checks, VS Code integration, and analysis of unsaved files without running the native backend.

```powershell
# Check the source, including type checks by the native backend
.\build\lessc.exe examples\core.les --check

# Emit an object file
.\build\lessc.exe examples\core.les -c -o build\core.obj

# Emit the generated C++
.\build\lessc.exe examples\core.les --emit-cpp build\core.cpp

# Keep the generated C++ after a build
.\build\lessc.exe examples\core.les -o build\core.exe --keep-cpp

# Print tokens
.\build\lessc.exe examples\core.les --tokens

# Add an import directory and link a native object
.\build\lessc.exe main.les -I modules --link external.obj -o build\app.exe

.\build\lessc.exe --help
```

The compiler defaults to `-O2`. Use `-Os` to optimize for size, `--lto` to enable GCC link-time optimization, and `-g` to emit debug information. You can combine these flags.

The [native build guide](docs/native-build.md) covers incremental builds with `--incremental` and the experimental `--llvm` backend.

`--backend` selects a GCC-compatible C++20 compiler. The arguments used by Less are incompatible with MSVC `cl.exe`. The compiler does not use the LLVM C++ API or emit machine instructions directly.

## Project structure

```text
source → UTF-8 validation and lexing → tokens → parser → AST
       → semantic analysis and lowering → generated C++20
       → GCC → machine code and linking → .exe or .obj
```

- `src/lexer.cpp` handles UTF-8, comments, literals, operators, and source locations.
- `src/parser.cpp` parses the grammar, types, and expression precedence.
- `src/compiler.hpp` declares the AST and shared compiler types.
- `src/semantic.cpp` resolves names and checks types. `src/analysis_json.cpp` exposes editor data as JSON.
- `src/emitter.cpp` checks ownership and generates types and control flow.
- `src/main.cpp` implements the CLI, loads modules, and invokes the backend directly.
- `include/less_runtime.hpp` provides owners, containers, nullable values, arithmetic, and error results.
- `spec/less_language_standard.md` contains version 1.7 of the language specification.

Module functions and variables live in separate namespaces. The loader processes dependencies before the root module and rejects import cycles. Consult the implementation status before relying on syntax that the parser recognizes.

## Tests

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure -j 1
```

The tests build and run native executables, check exit codes and compiler diagnostics, and cover paths with spaces. Python is required for the tests.

To run CTest, configure with `BUILD_TESTING=ON`. If CMake cannot locate Python, provide the interpreter path as `Python3_EXECUTABLE`.

## Contributing and license

See [CONTRIBUTING.md](CONTRIBUTING.md) for the change and test workflow. The compiler, runtime, Less modules, and VS Code extension use the [MIT license](LICENSE). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for the CFrame Euler formulas and [the extension notices](editors/vscode-less/THIRD_PARTY_NOTICES.txt) for bundled third-party components.
