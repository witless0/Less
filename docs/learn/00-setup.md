# 00. Set up Less on Windows

[Course index](../tutorial.md) · [Next](01-first-program.md)

Less compiles source into a native executable. The Windows x64 toolchain needs `lessc`, its runtime headers, and a GCC toolchain with C++20 support. If you are using a release SDK, follow the [SDK setup instructions](../beta-playtest.md). If you are building from this repository, use the [build instructions](../../README.md#build-from-source).

The commands in this guide use PowerShell from the repository root. `-I library` tells the compiler where to find modules such as `std.console`. A release SDK finds its bundled library automatically, so commands there use `.\lessc.exe` without `-I library`.

```powershell
.\build\lessc.exe --version
g++ --version
```

You can use any editor to write UTF-8 source files. The [VS Code extension](../../editors/vscode-less/README.md) provides completion, navigation, and diagnostics. This guide uses the `.les` extension.

## Check the toolchain before writing code

Open a new PowerShell window after installing GCC. If PowerShell cannot find `g++`, add the toolchain's `bin` directory to `PATH`. For the current shell, for example:

```powershell
$env:Path = "C:\toolchains\mingw64\bin;$env:Path"
g++ --version
```

Replace the sample directory with the actual installation path. To point at a compiler explicitly, pass `--backend C:\path\to\g++.exe`. Keep `lessc.exe` beside its runtime `include` directory.

If you are using a standalone SDK, open the directory that contains `lessc.exe` and use `.\lessc.exe` in the following lessons. Create `build` before running commands that write files into it:

```powershell
New-Item -ItemType Directory -Force build
```

## Set up VS Code

Install the extension from its VSIX and open a workspace folder containing your code. Set `lessLanguage.compilerPath` to the appropriate `lessc.exe` when the extension cannot discover it. The language indicator should say **Less (Programming Language)**. The extension associates `.les` and `.lss` files by default. The compiler also accepts `.less`, which editors often associate with the Less stylesheet language.

**Check your setup.** Both version commands should report a version before you move to the first program. If command-line compilation works and the editor does not find the compiler, compare the extension's path setting with the command that worked.

---

[Course index](../tutorial.md) · [Next](01-first-program.md)
