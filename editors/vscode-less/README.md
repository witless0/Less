# Less Programming Language — VS Code

Less language support for VS Code. The extension runs a separate language server and works with unsaved and incomplete source.

## Installation

Build the VSIX by following the Development section. The package is written to `build/less-language-tools-0.4.4.vsix` at the repository root.

From the repository root, run the following command.

```powershell
code --install-extension build/less-language-tools-0.4.4.vsix
```

You can also run **Extensions: Install from VSIX…** from the Command Palette (`Ctrl+Shift+P`). Open a `.les` file and look for **Less (Programming Language)** in the status bar. Run **Developer: Reload Window** if needed.

For `.less` files, select the language manually or add this association to your project settings.

```json
{
  "files.associations": {
    "*.less": "less-lang"
  }
}
```

The extension associates `.les` and `.lss` by default. Files for the Less stylesheet language keep their existing `.less` association.

## Game modules and coroutines

The extension bundles `std.math`, `std.random`, `std.time`, `std.task`, `std.event`, `std.window`, `std.io`, `std.http`, `std.system`, `std.streams`, `std.list`, `std.collections`, `std.pool`, `std.ecs`, `std.sequence`, `std.range`, `std.color`, `std.cframe`, and `std.game`. Native modules require a compatible `lessc` and its runtime headers.

Syntax highlighting supports `async`, `await`, `defer`, `test`, and `delegate`. Test blocks are indexed as function scopes. Semantic information comes from the compiler. The fallback parser does not expand delegated methods.

## Features

- Context-aware completion for variables, parameters, types, fields, methods, imports, and standard library APIs.
- Specialized members, hover, Outline, and go to definition for type aliases such as `export type Vec2f = Vector2<float>;`. `std.memory` provides allocation, deallocation, construction, and destruction with compiler-provided constructor signatures.
- Generic substitution in signatures such as `Array<int>.push(int value)`, element types for `array[index]`, and inference for `var`, results, and `this` method chains.
- Overloads and default parameters, with signature help at `(` and `,`.
- Source-based completion for `std.array`, `std.text`, `std.unicode`, `std.console`, `std.vector`, and `std.memory`. The server uses the project library when available and the bundled library outside a project.
- Automatic imports for exported types, functions, and string extensions. Selecting `split` also suggests importing `Array`.
- Hover information with signatures and preceding `#` comments.
- F12 for definition, Shift+F12 for references, and highlighting of symbol occurrences.
- F2 to rename local variables and parameters with conflict checks.
- Outline, workspace symbol search, block folding, and semantic highlighting.
- Inlay hints for inferred types and argument names.
- TextMate highlighting, bracket matching, comments, indentation, and snippets.
- Compiler analysis of unsaved text, including types, definitions, chosen overloads, and diagnostics. A full `lessc --check` runs on save.
- Quick Fix (`Ctrl+.`) for unhandled errors, including adding a `catch` stub or extending a `throws` signature.
- Commands to check or build files and restart the server, plus support for `less` tasks.

Use `Ctrl+Space` for completion and `Ctrl+Shift+Space` for signature help. Use Tab to move among arguments in inserted calls.

## Settings

The extension checks `build/lessc.exe` and `cmake-build-debug/lessc.exe`, then `PATH`. Set the compiler path explicitly for another project.

```json
{
  "lessLanguage.compilerPath": "C:/path/to/Less/build/lessc.exe",
  "lessLanguage.backendPath": "",
  "lessLanguage.includePaths": ["${workspaceFolder}/library"],
  "lessLanguage.diagnostics.mode": "onSave",
  "lessLanguage.diagnostics.timeout": 15000,
  "lessLanguage.completion.autoImports": true,
  "lessLanguage.inlayHints.enabled": true,
  "lessLanguage.index.maxFiles": 5000
}
```

`backendPath` is optional when VS Code can find `g++`. Keep the compiler's `include` directory with its runtime headers. Relative paths resolve against the project directory. The index covers `library/`, configured import roots, and the bundled library. It skips build directories, `.git`, dependencies, and symlinks, and limits indexed files to 1 MiB each.

Compiler analysis and builds require a trusted workspace. Live analysis uses `lessc --analyze-json --source-stdin`. The server sends the open buffer on standard input and the compiler reads imports from disk. Document versions and dependency hashes reject stale results. Save imported files before analyzing dependents. Restricted Mode supports completion, navigation, and local parsing. The server passes arguments directly without a shell. See `docs/semantic-analysis.md` in the compiler repository.

Saving runs a check. **Less: Build Current File** saves the active buffer and builds `build/<name>.exe` without running it.

```json
{
  "version": "2.0.0",
  "tasks": [
    {
      "type": "less",
      "file": "${file}",
      "label": "Build Less file",
      "group": "build"
    }
  ]
}
```

Command Palette entries

- **Less: Check Current File** checks the saved file.
- **Less: Build Current File** builds the current file.
- **Less: Restart Language Server** restarts the server and reindexes the workspace.
- **Less: Show Language Server Output** opens the log, including compiler discovery errors and timeouts.

## Analysis limits

The server uses compiler bindings and types, including operator overloads and inferred generic arguments. A tolerant parser and approximate inference cover incomplete source, an unavailable compiler, and dependent generic expressions. Full ownership checks and some backend rules require `--check`. Signatures for incomplete calls can be provisional. The editor highlights interpolation, with completion inside `{...}` still unavailable.

Rename is limited to local variables and parameters. Refer to `lessc` diagnostics for type and ownership errors. A full formatter and debugger are outside the extension's current scope.

Completion and navigation run locally and require no cloud service.

## Development

Source is in `src/`, tests in `test/`, the grammar in `syntaxes/`, and snippets in `snippets/`. Building refreshes the bundled library from `library/std`.

Development is tested with Node.js 24 and pnpm 11. An installed VSIX uses the runtime supplied by VS Code.

```powershell
pnpm install --frozen-lockfile
pnpm run build
pnpm test
pnpm run package
```

With npm, run `npm install`, `npm run build`, `npm test`, and `npm run package`. To debug the extension, open this directory and run **Less Extension** with F5.

Unit tests cover scope, generics, private members, call chains, overloads, automatic imports, Unicode positions, and safe compiler invocation. A separate test runs the language server over standard I/O. `test/extension-host.cjs` checks providers, quick fixes, and real `lessc` diagnostics on save. Its fixture needs `main.les` and compiler settings.

See the [Language Server Extension Guide](https://code.visualstudio.com/api/language-extensions/language-server-extension-guide) and [LSP 3.17 specification](https://microsoft.github.io/language-server-protocol/specifications/lsp/3.17/specification/). Bundled third-party licenses are in `THIRD_PARTY_NOTICES.txt`.
