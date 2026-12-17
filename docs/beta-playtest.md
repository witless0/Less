# Less beta playtest

This preview targets Windows x64. Extract the SDK into a new directory and install the matching VSIX into a separate VS Code profile. Add a Windows x64 GCC toolchain with C++20 support to `PATH`. The `tools/less.py` project command requires Python 3.11 or later. Keep a copy of your source before upgrading a project.

## Try one project

Choose a project and copy its directory from `examples/sdk_projects` into a separate workspace. Try a path containing spaces and, if practical, characters outside ASCII.

| Project | First change to try |
| --- | --- |
| `log_summary` | Add a second text field and report invalid input with a line number |
| `dispatch_board` | Add another route type and handle its error in the main module |
| `pulse_courier` | Add a patrol, adjust its route, and check that the game still completes |

For the first two projects, run the installed project's launcher from the copied project directory. Replace the example SDK path with your own.

```powershell
python C:\LessSDK\tools\less.py test
python C:\LessSDK\tools\less.py run
```

For `log_summary`, use `python C:\LessSDK\tools\less.py run -- "8,-3,5"` and expect `sum=10`. The dispatch board prints `courier=17`. For Pulse Courier, keep the copied directory name `pulse_courier` and run these commands from its parent directory.

```powershell
C:\LessSDK\lessc.exe test .\pulse_courier\tests.les -I . -o .\pulse-tests.exe
C:\LessSDK\lessc.exe .\pulse_courier\main.les -I . -o .\pulse-courier.exe
.\pulse-courier.exe
```

In VS Code, set `lessLanguage.compilerPath` to the SDK compiler and check completion and diagnostics before and after saving.

## Send feedback

- SDK, GCC, and VS Code versions
- Project and change attempted
- Exact build command and smallest reproducing source
- Expected result and actual output or diagnostic
- Time spent getting to the first successful run
- Steps where completion, error messages, or documentation slowed you down
