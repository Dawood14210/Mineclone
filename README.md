# Cubestead

Cubestead is a single-player, offline voxel sandbox in C++20 with [raylib](https://www.raylib.com/),
built toward a reusable engine layer in `engine/` (independent of `game/`) plus the game itself in
`game/`. The full brief lives in [docs/PRD.md](docs/PRD.md). All names, textures, and sounds are
original — no Mojang assets.

**Status: M1 (one chunk).** A window titled *Cubestead* showing one textured 16 × 128 × 16 chunk —
stepped grass terrain with a pond, dock, tree, and hut — drawn through a procedural placeholder
atlas with hidden faces culled. Free-flying camera, FPS counter, and unit tests included. World
streaming, editing, and saving arrive in later milestones (M2–M6).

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

## Controls (free camera)

Fly up to the chunk, then around it — the chunk spans x/z ∈ [0, 16] with its terrain surface around
y = 62–64. The HUD shows the FPS and the chunk's face/vertex counts (4,816 faces in M1).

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
- `game/` — Cubestead itself, built as the platform-independent `cubestead_game` library plus the
  app-only raylib glue: `block` (block types/properties), `chunk` (16 × 128 × 16 block storage and
  world/chunk coordinate conversion), `atlas` (procedural 128 × 128 placeholder atlas: eleven
  16 × 16 tiles in a 4 × 4 padded grid), `chunk_mesher` (pure face-culled mesh builder),
  `sample_chunk` (the handcrafted M1 demo chunk), `chunk_renderer` (main-thread GPU upload/draw,
  app build only), and `main.cpp`. World generation, player, UI, and saves will join them.
- `tests/` — doctest unit tests for the engine and game logic (`ctest`).
- `docs/PRD.md` — product requirements and milestone plan.

Only the main thread calls raylib graphics functions (including mesh upload), workers (from M2)
will build vertex data from copied chunk snapshots, and chunk meshes are split before raylib's
65,536-vertex limit (16-bit indices) — see the rules in `docs/PRD.md`. The M1 demo chunk is
handcrafted; seeded terrain generation replaces it in M2.
