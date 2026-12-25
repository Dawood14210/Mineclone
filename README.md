# Cubestead

Cubestead is a single-player, offline voxel sandbox in C++20 with [raylib](https://www.raylib.com/),
built toward a reusable engine layer in `engine/` (independent of `game/`) plus the game itself in
`game/`. The full brief lives in [docs/PRD.md](docs/PRD.md). All names, textures, and sounds are
original — no Mojang assets.

**Status: M2 (world streaming).** A window titled *Cubestead* over an endless seeded voxel world.
Chunks (16 × 128 × 16) generate and mesh on worker threads around the camera and upload on the main
thread; out-of-radius chunks unload so memory stays bounded. Terrain is a FastNoiseLite heightmap:
grass, dirt, and stone, with sand beaches and water below sea level 48 — the same seed always
produces the same world (the seed is fixed at 1337 for now; choosing it in a menu arrives in M5).
Only chunks inside the view frustum are drawn. Free-flying camera, FPS/chunk-stats HUD, and unit
tests included. Player physics, editing, and saving arrive in later milestones (M3–M5).

## Build

Prerequisites:

- CMake 3.25 or newer, a C++20 compiler (GCC 12+, Clang 16+, or MSVC v143+)
- Git (raylib 6.0, FastNoiseLite v1.1.1, and doctest are fetched with CMake's FetchContent at configure time)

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

## Controls (free camera)

You spawn above the origin looking north. Chunks stream in around the camera (render radius
4 chunks, i.e. 9 × 9) and unload behind you, so fly any direction as far as you like — new terrain
appears at the edges instead of the view freezing. The HUD shows the FPS, meshed/wanted chunk
counts, how many chunks were drawn (the rest were frustum-culled), total faces, and in-flight jobs.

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
  (yaw/pitch free-fly camera), `fps_counter` (smoothed FPS for the HUD), `vec3` (small vector maths),
  `job_system` (thread pool with futures), and `frustum` (camera frustum planes for culling).
- `game/` — Cubestead itself, built as the platform-independent `cubestead_game` library plus the
  app-only raylib glue: `block` (block types/properties), `chunk` (16 × 128 × 16 block storage and
  world/chunk coordinate conversion), `atlas` (procedural 128 × 128 placeholder atlas: eleven
  16 × 16 tiles in a 4 × 4 padded grid), `chunk_mesher` (pure face-culled mesh builder, split before
  raylib's 65,536-vertex limit), `chunk_snapshot` (centre chunk + neighbour halo, the mesher input),
  `worldgen` (seeded FastNoiseLite heightmap terrain), `world` (loaded-chunk store), `chunk_streamer`
  (coordinates worker generation/meshing around the player and bounds memory by unloading far
  chunks), `sample_chunk` (the handcrafted M1 demo chunk, now only a mesher test fixture),
  `world_renderer` (shared atlas texture/material, per-chunk GPU meshes, frustum-culled draws — app
  build only), and `main.cpp`. Player, UI, and saves will join them.
- `tests/` — doctest unit tests for the engine and game logic (`ctest`).
- `docs/PRD.md` — product requirements and milestone plan.

Only the main thread calls raylib graphics functions (including mesh upload/unload); workers build
vertex data from generated chunk snapshots and hand plain mesh data back through futures. See the
rules in `docs/PRD.md`.

Third-party dependencies (fetched at configure time, pinned in `CMakeLists.txt`): raylib 6.0,
FastNoiseLite v1.1.1 (MIT, Jordan Peck / Auburn University workspace), doctest 2.4.12 (MIT). All
game art is generated procedurally at runtime — no external assets.
