# Contributing to Less

Less is experimental. Before changing language behavior, consult the specification in `spec/` and the implementation table in `docs/implementation-status.md`.

## Compiler

The build requires Windows x64, GCC with C++20 support, CMake 3.20+, Ninja, and Python 3. Keep GCC on `PATH` when running tests.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure -j 1
```

If CMake cannot find Python, pass `-DPython3_EXECUTABLE=...` with the interpreter path. Check that CTest discovered the suite before interpreting the result.

For bug fixes, include a minimal `.les` example and add a check to the relevant group in `tests/`. For changes to type or ownership rules, cover both successful execution and diagnostics for invalid code.

## VS Code extension

After building the compiler, run the following from `editors/vscode-less` using Node.js 24 and pnpm 11.

```powershell
pnpm install --frozen-lockfile
pnpm run build
pnpm test
pnpm run package
```

Some extension tests use `build/lessc.exe` and skip those cases when the binary is unavailable. Building the extension updates the bundled standard library and dependency license notices. Keep those notices when distributing the VSIX.

## Maintaining the course

Update [Learn Less](docs/tutorial.md) in the same change that adds or changes user-facing language behavior. Put the feature in the chapter where a reader will first need it. Explain what the code does, when to use it, and any restrictions that affect the reader's example. Use English for prose, examples, and diagnostics.

Mark features that require current compiler sources as **Development build**. When a release includes the feature, review the chapter against its SDK before removing the label. Mark executable Less blocks with a `course-example` comment, following the existing examples. Keep exercises and their answers in the same chapter.

From the repository root, run `py -3 tools/check_course.py` to compile and execute the course examples with the current compiler. To verify only the release-compatible examples, use `py -3 tools/check_course.py --compiler path/to/sdk/lessc.exe --release`.

## Preparing a release

Run `git status --short` and `git diff --cached` before committing. `.gitignore` excludes local IDE settings, dependencies, and build outputs. Keep personal experiments and backups in the ignored `.local/` directory.

Write user-facing documentation, release notes, editor messages, and diagnostics in English. Document implemented behavior and known limitations. The game and platform modules are experimental. See `docs/game-development.md` for details. When preparing a release, include the GCC requirements, runtime headers, and Less standard library.

GitHub Actions builds and tests on Windows. After publishing a repository change, check the workflow on GitHub to verify the runner and Actions configuration.
