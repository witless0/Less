# Compatibility before beta

The Windows x64 SDK tests protect these source and tool behaviors across previews.

| Surface | Behavior checked on the installed SDK |
| --- | --- |
| Project and module loading | Local modules in `.les` and `.lss`, imports and exports, and `less.toml` build, run, test, and package commands |
| Standard library source API | UTF-8 console output, text splitting and trimming, nullable integer parsing, collection iteration, clocks, and basic Win32 input and rendering |
| Core language | Generic record arguments and inference, nullable results, typed exceptions across modules, and fixed-step simulation in a native executable |
| Editor | A matching VSIX uses the extracted compiler for diagnostics and provides completion while the source is incomplete |

The source fixtures in `tests/sdk_projects` run from isolated workspaces in the release workflow. Preserve these fixtures and add a fixture when promoting another API to this list. If an intentional change breaks a fixture, document the migration in the release notes and include a replacement example.

The package and runtime are still in preview. The compatibility checks cover the source behavior listed here. They do not define a stable binary ABI, guarantee memory safety, or cover every standard library module. Where a new diagnostic rejects a previously accepted lifetime error, update the caller to keep the owner alive and avoid invalidating it while a view can still be used.
