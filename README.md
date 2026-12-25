# Cubestead

Cubestead is a single-player, offline voxel sandbox in C++20 with [raylib](https://www.raylib.com/),
built toward a reusable engine layer in `engine/` (independent of `game/`) plus the game itself in
`game/`. The full brief lives in [docs/PRD.md](docs/PRD.md). All names, textures, and sounds are
original — no Mojang assets.

**Status: M0 (setup).** A window titled *Cubestead*, a free-flying camera over a debug grid, an FPS
counter, and unit tests. Chunks, terrain, editing, and saving arrive in later milestones (M1–M6).

## Build

Prerequisites:

- CMake 3.25 or newer, a C++20 compiler (GCC 12+, Clang 16+, or MSVC v143+)
- Git (raylib 6.0 and doctest are fetched with CMake's FetchContent at configure time)

On **Linux** (Debian/Ubuntu), raylib also needs OpenGL/X11 development libraries:

```sh
sudo apt install build-essential cmake git \
  libgl1-mesa-dev libx11-dev libxcursor-dev libxext-dev \
  libxfixes-dev libxi-dev libxinerama-dev libxrandr-dev
```

On **Windows**, install Visual Studio 2022 with the “Desktop development with C++” workload
(includes CMake and the Windows SDK) plus Git for Windows.

Then, from a clean clone, two commands build everything:

```sh
cmake -B build
cmake --build build
```

Run the game with `./build/Cubestead` (Linux) or `build\RelWithDebInfo\Cubestead.exe` / `build\Debug\Cubestead.exe`
(Windows, depending on configuration).

Run the tests with:

```sh
ctest --test-dir build
```

> **Headless machines:** a box without OpenGL/X11 headers or a display cannot link the graphical
> app. Configure with `cmake -B build -DCUBESTEAD_BUILD_APP=OFF` to build and test only the
> platform-independent engine code and tests. Leave the option at its default (`ON`) for normal play.

## Controls (M0 free camera)

| Input | Action |
| --- | --- |
| Mouse | Look around (cursor captured) |
| `W` / `A` / `S` / `D` | Move forward / left / back / right |
| `Space` or `E` | Fly up |
| `Q` | Fly down |
| Left `Shift` | Boost (3× speed) |
| `Esc` or window close button | Quit |

## Layout

- `engine/` — reusable, game-independent code: `window` (RAII raylib window), `free_camera`
  (yaw/pitch free-fly camera), `fps_counter` (smoothed FPS for the HUD), `vec3` (small vector maths).
- `game/` — Cubestead itself; currently just `main.cpp` (M0 scene). Blocks, chunks, world
  generation, player, UI, and saves will live here.
- `tests/` — doctest unit tests for the engine logic (`ctest`).
- `docs/PRD.md` — product requirements and milestone plan.

Only the main thread calls raylib graphics functions, workers (later milestones) will build vertex
data from copied chunk snapshots, and chunk meshes will be split to respect raylib's 16-bit index
limit — see the rules in `docs/PRD.md`.
