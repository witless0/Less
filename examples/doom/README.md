# IRON SECTOR

A standalone Doom-inspired shooter written in Less. It uses a textured CPU raycaster, original procedural pixel art, nine enemies, sliding doors, shotgun combat, projectiles, pickups, toxic floors, and a key-locked exit. The map is a flat grid rather than a Doom sector/BSP engine; WAD loading, audio, jumping, and variable-height floors are outside this example.

All gameplay, collision, AI, assets, font rasterization, and rendering are Less code. The standard window adapter supplies the OS window, raw mouse input, and a single framebuffer transfer. Comments in the source explain units, ownership, algorithms, and update order.

## Build and run

From the repository root, with the current compiler and MinGW-w64 in PATH:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
.\build\lessc.exe examples\doom\main.les -I examples -I library -o build\doom.exe
.\build\doom.exe
```

The convenience script performs the same build and launches the game:

```powershell
.\examples\doom\run.ps1
.\examples\doom\run.ps1 -BuildOnly
.\examples\doom\run.ps1 -Smoke -Capture build\doom.ppm
```

Use this checkout's `library` and runtime headers: the game extends `std.window` with framebuffer presentation and relative mouse capture. A previously installed SDK may have older window declarations.

## Controls and objective

| Control | Action |
| --- | --- |
| W / S | Forward / backward |
| A / D | Strafe |
| Mouse / left and right arrows | Turn |
| Shift | Sprint |
| Left mouse button / Space | Fire the shotgun |
| E | Operate a nearby door |
| Tab, held | Show the map |
| P | Pause / resume |
| M | Release / capture the mouse |
| R | Restart the level |
| Escape / Alt+F4 | Quit |

Click the window to focus and capture the mouse. Losing focus releases capture and freezes simulation. Release capture with M before resizing the window or using the desktop. Vertical look is cosmetic; shotgun targeting follows horizontal Doom-style auto-aim.

Collect the gold access key, eliminate all nine hostiles, then enter the green exit tile. Ammo crates contain eight shells; medical kits restore 30 health, armor restores 40 armor. Useful pickups remain on the floor while inventory is full. Green sludge damages the player periodically. Closed doors block sight and pellets; partially retracted doors expose a real gap.

## Architecture

```mermaid
flowchart TD
    App[main: lifecycle and fixed timestep] --> Input[input: platform to commands]
    App --> Sim[simulation: authoritative updates]
    App --> Render[render: read-only game state]
    Sim --> Model[model: player, actors, commands]
    Sim --> Level[level: geometry and navigation]
    Sim --> Rays[raycast: shared geometry queries]
    Render --> Rays
    Render --> Frame[frame: pixels, depth, draw list]
    Assets[assets: procedural atlases] --> Frame
    Render --> Font[font: packed bitmap glyphs]
    Frame --> Window[std.window: RGB blit]
```

| File | Responsibility |
| --- | --- |
| `config.les` | World/pixel units, projection constants, phase identifiers |
| `model.les` | Data records, input commands, owned game state; no OS handles |
| `level.les` | Authored map, bounds, circular collision, thin doors, BFS flow field |
| `world.les` | Reproducible reset, spawn definitions, fixed projectile pool |
| `raycast.les` | Bounded DDA, door-plane intersections, line of sight |
| `simulation.les` | Movement, combat, AI, damage, pickups, death and victory |
| `frame.les` | Framebuffer, reusable draw list, texture caches, clipped primitives, PPM export |
| `assets.les` | Original wall/floor textures and animated sprite atlas generation |
| `font.les` | Platform-independent 5x7 bitmap font |
| `render.les` | Perspective floors/ceilings, walls, sprite occlusion, weapon and HUD |
| `input.les` | Keyboard/raw-mouse adapter to a plain command value |
| `main.les` | Resources, CLI, focus/pause, tick scheduling, interpolation, letterboxing |
| `tests.les` | Built-in behavioral tests using the actual game systems |

### Architectural invariants

1. **One writer for game state.** Systems explicitly request `&DoomState` when mutating it; rendering receives an immutable borrow. Pixels live in a separate resource.
2. **One geometry definition.** Movement, visibility, hitscan, and drawing query the same level and door opening values. Raycasting returns a parametric depth, avoiding fish-eye distortion.
3. **Fixed simulation, interpolated rendering.** Movement and AI run at 60 ticks per second. Render interpolation handles the gap between ticks. Mouse displacement and button edges survive render frames without a simulation tick and are consumed exactly once.
4. **Bounded work and stable identities.** The projectile pool has 48 slots. Dead enemies become corpses instead of being erased, preserving indices. DDA has a traversal limit, and the app limits catch-up simulation work per frame.
5. **Reuse expensive resources.** Texture generation and framebuffer allocation happen at startup. The draw list reserves capacity. Rendering touches contiguous arrays and presents them with one nearest-neighbor blit; text and procedural art require no external assets.
6. **Deterministic systems.** The app supplies time and commands. Reset supplies the RNG seed. Replay is deterministic within the same runtime; it is not a cross-platform lockstep guarantee.

The renderer sorts billboards by camera depth, clips them, skips transparent texels, and checks each column against wall depth. Floor/ceiling casting amortizes perspective division across scanlines. AI shares a BFS flow field rebuilt five times per second and uses local separation near other actors.

For a larger game, add new levels/data loading separately from simulation; add sprite kinds through the atlas generator; keep HUD drawing separate from world projection. A GPU renderer could consume the same state without changing collision or combat.

## Tests and captures

```powershell
.\build\lessc.exe test examples\doom\tests.les -I examples -I library -o build\doom-tests.exe
py -3 tests\doom.py build\lessc.exe
ctest --test-dir build -R "^(doom|game)$" --output-on-failure -j 1
```

There are 25 isolated Less test blocks. They cover map connectivity, valid spawns, collision, door gaps, wall shielding, hitscan/cooldowns, inventory, damage, death/restart, victory, AI, projectiles, deterministic replay, sprite occlusion, and real Win32 framebuffer channel order/scaling.

The Python integration test also compiles the real application, runs hidden six-frame scenarios, checks repeatable RGB captures, verifies a shot changes the image, tests CLI failures, and writes `build/doom-preview.png` and `build/doom-firing.png`. It uses only the Python standard library.

```powershell
.\build\doom.exe --help
.\build\doom.exe --smoke --capture build\doom.ppm
.\build\doom.exe --smoke --fire --capture build\doom-shot.ppm
```

Headless mode uses a fixed script and a fixed HUD FPS value so screenshots are reproducible. It never captures the desktop mouse. Interactive raw mouse/focus behavior still needs testing on the user's actual desktop and input hardware; hidden tests do not synthesize hardware movement.

## Platform boundary

The small additions to `std.window` are `blit`, `hasFocus`, `captureMouse`, `isMouseCaptured`, and relative mouse deltas. Capturing is opt-in, process-wide for this window adapter, and automatically released on focus loss or destruction. Raw input registration belongs to one window at a time. References: [Win32 raw input registration](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerrawinputdevices), [WM_INPUT cleanup](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-input), [StretchDIBits](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-stretchdibits).

The prototype inherits the compiler's documented lifetime and generic limitations. It uses ordinary checked arrays and explicit borrows in game code, without raw-pointer gameplay code.

## License

Source and original procedural art are covered by the repository's MIT license. No original Doom textures, sprites, sounds, or level data are included.
