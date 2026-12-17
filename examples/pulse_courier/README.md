# Pulse Courier

Pilot a courier through a patrol zone. Collect the seven glowing packets in order, then reach the exit on the right. You have 65 seconds and three integrity points. A dash crosses patrols safely and takes 1.2 seconds to recharge. The third patrol arrives after the fourth packet.

## Controls

| Input | Action |
| --- | --- |
| WASD or arrow keys | Move |
| Space | Start, dash, or retry |
| P | Pause or resume |
| Escape | Quit |

## Build on Windows

Run these commands from the Less repository root with a C++20-capable GCC toolchain available.

```powershell
.\build\lessc.exe .\examples\pulse_courier\main.les -I .\examples -I .\library -o .\build\pulse-courier.exe
.\build\pulse-courier.exe
```

The smoke run opens a hidden window, draws six frames, checks the back buffer, and verifies movement. The Less tests exercise the simulation independently of the window.

```powershell
.\build\pulse-courier.exe --smoke
.\build\lessc.exe test .\examples\pulse_courier\tests.les -I .\examples -I .\library -o .\build\pulse-courier-tests.exe
```

`simulation.les` owns the rules and fixed-step state. `presentation.les` draws that state using `std.window`. `main.les` turns keyboard input into movement and dash commands.
