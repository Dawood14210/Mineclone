# Cubestead

Cubestead is a single-player, offline voxel sandbox in C++20 with [raylib](https://www.raylib.com/),
built toward a reusable engine layer in `engine/` (independent of `game/`) plus the game itself in
`game/`. The full brief lives in [docs/PRD.md](docs/PRD.md). All names, textures, and sounds are
original — no Mojang assets.

**Status: M6 (polish) — all milestones M0–M6 complete.** You can break and place blocks in an
endless seeded voxel world, and your world survives a restart. Terrain grows trees and hides cave
tunnels; water, glass, and leaves are transparent; faces are shaded per direction with baked
ambient occlusion; and break/place/footstep sounds are synthesized procedurally (no audio assets).
The first P2 extra is in: press E for the inventory picker, which assigns any block to the
currently selected hotbar slot (the arrangement is saved with the world). F toggles creative
flight (Space up / Left Ctrl down, Shift boosts; still collides with blocks, ignores gravity,
and is not persisted — loading a save always starts grounded). Swimming works too: you sink
slowly in water and hold Space to swim up (and out onto a 1-block shore). The sun cycles over
8 minutes through dawn, day, dusk, and night (sky colour and light tint follow, the phase is
saved with the world, and the HUD shows a clock). Glowstone (hotbar slot 9, or assign it
via E) is a light source: place it to light caves and rooms — sky light and lamplight both
flood-fill through the world, so shaded areas, overhangs, and underground tunnels fall dark
while glowstone pools brighten their surroundings. Movement is interpolated between the fixed 60 Hz physics steps,
so the view glides smoothly at any refresh rate. Transparent blocks (water, glass, leaves)
are sorted face-by-face back-to-front, so overlapping translucency blends correctly. Blocky clouds drift across the sky far overhead
(purely decorative; they take the day/night tint like everything else). Breaking and placing blocks kicks up a burst of coloured debris
specks in the block's own colours. Diving underwater brings murk (short sight range into deep
blue) and a breath meter — 10 bubbles over the hotbar drain while your eyes are under;
holding your breath past empty costs health (hearts appear when hurt), and drowning
respawns you on the surface above where you went down. A procedural soundscape fills the air: wind that rises with
altitude and speed, water lapping when you wade or dive, and random birdsong by day
(all muffled underwater). Sprinting widens the view a touch, and hard landings dip the
camera, kick up dust, and thud — falls past ~3 blocks hurt, so watch the drop. The sky itself comes alive: a sun (warm disc with a halo) arcs from dawn
to dusk, the moon rides opposite it, and the seeded star field fades in after dark. The selected block rides in your hand at the bottom-right of the
view — bobbing as you walk and chopping on every break and place. Breaking is now hold-to-mine: keep the left button
down and cracks spider across the block (with a tick per stage) until it gives — leaves
and glass break nearly instantly, stone takes a moment, and holding tunnels onward
through soft rows block by block.
Pigs and sheep wander the surface around you — left-click one to punch it (it squeals off with a knockback and a red flash; two hits is a pink puff). They are not saved, so each visit starts a fresh herd.
The world also has simple biomes now: cold regions and high peaks wear snow, hot lowlands turn to desert sand over sandstone (beaches get the sandstone band too), and brick and cobblestone join the build palette via the inventory (E).
After dark the undead join them: zombies spawn in deep night (up to four), chase you across the surface, and bite for real — punch back (four hits) or outrun them, because at dawn the survivors burn away. Creature kills and zombie bites both send you back to your last dry-land spawn.
Weather rolls in on its own: clear spells give way to rain that eases in and out (40–110 s after opening a world, then 35–90 s of rain and 60–180 s of clear), greying and dimming the sky, with falling streaks and a hiss bed — muffled under roofs, and the drops only show against open sky.
Chunks (16 × 128 × 16) generate and mesh on worker threads around you, upload on the main thread,
and unload out of radius so memory stays bounded. The player is a 0.6 × 1.8 × 0.6 box with gravity,
jumping, and sprinting, collided against the voxel grid at a fixed 60 Hz physics step — including
across chunk borders — so there is no falling or clipping through blocks. Aim with the crosshair:
the targeted block within 6 blocks is highlighted, left click breaks it, right click places the
hotbar's selected block against the highlighted face (never inside your own box), and edits at chunk
borders remesh both chunks. Terrain is a FastNoiseLite heightmap: grass, dirt, and stone, with sand
beaches and water below sea level 48 (choose the seed on the title menu). Only frustum-visible
chunks are drawn. Esc opens the pause menu (Resume / Save /
Save & Title, plus render-distance, mouse-sensitivity, and FOV settings); the title menu starts a
new world from an entered name + seed or continues the saved one. Saves (`cubestead_save.bin` next
to where you run the game) store the seed, name, player position, hotbar selection, settings, and
every edited chunk — terrain itself regenerates from the seed.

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

## Controls

You spawn standing on the terrain near the origin looking north. Chunks stream in around you
(render radius 4 chunks, i.e. 9 × 9) and unload behind you as you walk — new terrain appears at
the edges instead of the view freezing. Physics steps at a fixed 60 Hz regardless of framerate, with the camera pose interpolated
between steps so motion looks smooth on high-refresh displays too.
The HUD shows the FPS, meshed/wanted chunk counts, drawn (frustum-culled) chunks, total faces,
in-flight jobs, and your position/speed/grounded state. The targeted block within 6 blocks is
wireframe-highlighted around the centre crosshair, and the 9-slot hotbar sits at the bottom centre
with the selected slot outlined and its block name shown above. The HUD also counts edited chunks
and marks unsaved edits with `*unsaved`. Esc opens the pause menu instead of quitting; saving is
explicit there (Save / Save & Title), with a safety net that auto-saves if you close the window
with unsaved edits. (The old free-fly camera is retired.)

| Input | Action |
| --- | --- |
| Mouse | Look around (cursor captured) |
| `W` / `A` / `S` / `D` | Walk forward / left / back / right |
| `Space` | Jump |
| Left `Shift` | Sprint (1.8× speed) |
| Left mouse button | Break the highlighted block (hold to mine; cracks show progress) |
| Right mouse button | Place the selected block against the highlighted face |
| `1`–`9` | Select hotbar slot 1–9 |
| Mouse wheel | Cycle the hotbar selection (wraps around) |
| `E` | Inventory: assign the clicked block to the selected hotbar slot |
| `F` | Toggle creative flight (Space up / Left Ctrl down, Shift boosts) |
| `Space` (in water) | Swim up (release to sink slowly) |
| `Esc` | Pause menu (in game) / quit (on the title menu) |
| Window close button | Quit (auto-saves unsaved edits) |

## Layout

- `engine/` — reusable, game-independent code: `window` (RAII raylib window), `free_camera`
  (yaw/pitch free-fly camera), `fps_counter` (smoothed FPS for the HUD), `vec3` (small vector maths),
  `job_system` (thread pool with futures), `frustum` (camera frustum planes for culling), and
  `voxel_raycast` (DDA grid traversal for targeting blocks), and `day_cycle` (sun phase to
  sky colour/light tint maths for the day-night cycle, sun/moon direction, and the deterministic star field).
- `game/` — Cubestead itself, built as the platform-independent `cubestead_game` library plus the
  app-only raylib glue: `block` (block types/properties), `chunk` (16 × 128 × 16 block storage and
  world/chunk coordinate conversion), `atlas` (procedural 128 × 128 placeholder atlas: twelve
  16 × 16 tiles in a 4 × 4 padded grid), `chunk_mesher` (pure face-culled mesh builder — per-face shading and ambient occlusion baked into
  vertex colours, transparent blocks split into a second pass, submeshes split before raylib's
  65,536-vertex limit), `chunk_snapshot` (centre chunk + neighbour halo, the mesher input),
  `transparent_sort` (per-face back-to-front ordering for the transparent pass),
  `clouds` (deterministic seeded cloud-layer pattern + run-merged box meshing),
  `particles` (block break/place debris bursts: deterministic spawner + simulation),
  `ambient` (soundscape director: wind/water bed levels + birdsong scheduling),
  `viewmodel` (held-block walk bob, idle sway, and chop-swing animation),
  `mining` (hold-to-mine progress tracker + per-block hardness),
  `lighting` (two-channel sky/block-light flood fill over the snapshot, folded into the
  mesher's vertex colours),
  `worldgen` (seeded FastNoiseLite heightmap terrain with cave worms and hashed tree placement),
  `world` (loaded-chunk store), `chunk_streamer`
  (coordinates worker generation/meshing around the player, remeshes edited chunks, replays
  edited-chunk overlays when chunks regenerate, and bounds memory by unloading far chunks), `player` (fixed-step character controller: gravity, jumping, sprinting, and axis-separated AABB collision against the voxel world), `editing` (6-block DDA targeting from the
  eye, break/place rules including no-placing-inside-the-player, and which chunks an edit affects),
  `hotbar` (the 9-slot hotbar: keys 1–9, wheel, and inventory reassignment), `save` (the binary world
  save: name, seed, player transform, hotbar slot, settings, and every edited chunk — the format
  is documented in the header), `sfx` (procedural break/place/footstep sounds plus seamless wind/water ambience loops and birdsong chirps, all synthesized (filtered noise / swept sine)
  bursts — app build only), `sample_chunk` (the handcrafted M1 demo chunk, now only a mesher test fixture),
  `world_renderer` (shared atlas texture/material, per-chunk GPU meshes, frustum-culled draws in an
  opaque pass plus a blended transparent pass sorted per-face back-to-front — app build only), and `main.cpp`
  (title/pause menus, settings, and the state machine tying it
  together).
- `tests/` — doctest unit tests for the engine and game logic (`ctest`).
- `docs/PRD.md` — product requirements and milestone plan.

Only the main thread calls raylib graphics functions (including mesh upload/unload); workers build
vertex data from generated chunk snapshots and hand plain mesh data back through futures. See the
rules in `docs/PRD.md`.

Third-party dependencies (fetched at configure time, pinned in `CMakeLists.txt`): raylib 6.0,
FastNoiseLite v1.1.1 (MIT, Jordan Peck / Auburn University workspace), doctest 2.4.12 (MIT). All
game art is generated procedurally at runtime — no external assets.
