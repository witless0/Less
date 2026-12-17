# Native builds

The default build generates C++20 and invokes GCC with `-O2`. Use `-Os` to optimize for size and `--lto` for link-time optimization. On Windows and Linux, `-Os` also places functions and data in separate sections so the linker can discard unused sections.

```powershell
build/lessc.exe examples/hello.les -Os --lto -o build/hello.exe
```

## Incremental builds

```powershell
build/lessc.exe examples/hello.les --incremental --emit-build-info build/hello-build.json -o build/hello.exe
build/lessc.exe run examples/hello.les --emit-deps build/hello-deps.json -o build/hello.exe
```

The compiler caches up to four object-file variants for each output path, in a directory such as `build/hello.exe.less-cache`. This lets you reuse an object when switching optimization levels or restoring earlier source. When the cache fills, it evicts the least recently used variant. Imports, Less checks, and C++ preprocessing still run. The key incorporates the full preprocessed source, flags, and GCC driver information. The linker rereads the supplied libraries on each build. Delete the cache directory after changing toolchains.

`--emit-build-info` writes JSON after a successful native build with `--incremental`. The `cache` field reports `hit` or `miss`. Preprocessing, cache lookup, compilation, and linking or object publication times are in milliseconds. On a cache hit, `compileMs` is zero.

`run` starts the compiled program and returns its exit code. Put program arguments after `--`. `--emit-deps` writes module names, absolute paths, and direct import edges as JSON.

## Projects and archives

`tools/less.py` reads `less.toml` and requires Python 3.11 or later. Paths are relative to the manifest directory.

```toml
[project]
entry = "src/main.lss"

[build]
include = ["library"]
output = "build/game.exe"

[package]
assets = ["assets"]
output = "build/game.zip"
```

```powershell
py -3 tools/less.py build
py -3 tools/less.py run -- --smoke
py -3 tools/less.py test
py -3 tools/less.py package
```

`build` writes the import graph alongside the executable. `test` builds a separate test executable. `package` bundles the program and listed assets into a ZIP. Set `--compiler` or `build.compiler` to select another compiler. The project manifest references local dependencies.

```toml
[dependencies]
physics = "vendor/physics"
```

`py -3 tools/less.py lock` records the names and SHA-256 hashes of Less sources in local dependencies. A build verifies `less.lock` and adds dependency directories to the import path. Rerun `lock` after deliberately updating a dependency.

## Experimental LLVM backend

```powershell
build/lessc.exe numbers.les --emit-llvm build/numbers.ll
build/lessc.exe numbers.les --llvm -O2 -o build/numbers.exe
```

`--emit-llvm` writes textual LLVM IR from the typed control-flow graph without launching an external tool. Native builds with `--llvm` require Clang on `PATH` or a path passed through `--backend`. The backend supports local variables, ordinary functions with parameters, `int` / `i32`, `bool`, addition, subtraction, multiplication, comparisons, branches, and loops. Assignments are supported as standalone statements. Addition, subtraction, and multiplication wrap modulo 2³².

The LLVM backend also supports integer division and remainder. A zero divisor terminates the program. Dividing the minimum signed value by `-1` returns that same value and a remainder of zero.

For `int` and `i32`, the backend supports `~`, `<<`, `>>`, and integer exponentiation with `^`. Right shift is arithmetic, and the shift count must be between 0 and 31. Exponents must be nonnegative, and results wrap modulo 2³². Leading zeros, as in `008`, do not make an integer literal octal.

`--check` and VS Code analysis diagnose statically invalid `int` or `i32` shift counts and integer literals that are too large for an implicit conversion to a signed 32-bit type.

Scalar expressions support nested `?:` and short-circuit `&&` and `||`. The IR records predecessor blocks for merged values, and LLVM evaluates only the selected branch.

With optimization enabled, the LLVM backend recognizes a scalar summation loop with a nonnegative constant start, a unit increment, and no side effects beyond the sum. It calculates the result in `i64` and truncates to `i32`. For an inclusive `INT_MAX` bound, it preserves the original `int` loop's nontermination. `-O0` keeps the loop.

`--deny-unsafe` rejects explicit `unsafe` blocks, expressions, and declarations in all loaded Less modules, including libraries that use native operations.

Scalar functions can span multiple `.les` and `.lss` modules. The backend supports ordinary, selective, and qualified imports and aliases for scalar declarations. It emits one LLVM file for the loaded modules. Strings, classes, and static storage still require GCC.

## Linking C libraries

Less can define functions with C linkage. Definitions and consumer declarations may live in different compilation units.

```less
extern "C" {
    export int addOne(int value) { return value + 1; }
}
```

```powershell
build/lessc.exe unit.lss -c --incremental -o build/unit.obj
build/lessc.exe main.lss --llvm --link build/unit.obj -o build/main.exe
```

The consumer declares `int addOne(int value);` in `extern "C"`. The LLVM backend supports `i32` and `bool` parameters and `i32`, `bool`, or `void` return types. On Windows x64, Less `bool` corresponds to C `_Bool` with zero extension at the call boundary. The GCC backend also accepts other C-compatible scalar types and raw pointers. The compiler checks signatures against definitions.

To use a different Less name, give the C symbol after `as`.

```less
extern "C" {
    int __absolute(int value) as abs;
}

int main() {
    return __absolute(-7);
}
```

List separate Less units in `build.units` in the TOML file. Each unit gets its own object and cache. The tool links those objects into builds, test executables, and packages. List any required system libraries separately.

```toml
[build]
units = ["native/unit.lss"]
```

```powershell
py -3 tools/generate_c_bindings.py native.h native.lss
gcc -std=c11 -c native.c -o build/native.o
build/lessc.exe run main.lss --link build/native.o -o build/main.exe
```

In Less, load the bindings with `import native as native;`. The generator prefixes the Less name with `__` and uses `as` to keep the original C symbol. `--bare-names` retains the old output format. Call exported functions through the module name or an ordinary import. The generator uses Clang for Windows x64 and supports fixed-width scalar types, one level of pointers, and `typedef` chains. Pointer calls require `unsafe`.
