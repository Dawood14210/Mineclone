# Cubestead — Product Requirements & Agent Brief

> Exported from the project brief by Dawood Qadar (2026-12-25). This file is the
> source of truth for the build. The "Prompt for the AI agent" at the end is the
> standing instruction set the coding agent follows.

## Overview

Cubestead (working title) is a single-player, offline voxel sandbox written in C++
with raylib. The player explores a generated block world, breaks and places blocks,
and returns to it later. It uses its own name, textures and sounds, with no Mojang
assets.

## Goals

- A playable game on Linux and Windows: generate, explore, build, save, reload.
- A steady 60 FPS at a render distance of 8 chunks on a mid-range laptop with
  integrated graphics.
- A reusable engine layer, kept separate from game code, as groundwork for a C++
  engine.

## Scope

- **P0** (required for a playable game): world streaming, terrain, camera/movement,
  editing, rendering, HUD.
- **P1** (completes version 1): saving, menus, world detail, lighting, sound.
- **P2** (optional): creative flight, day/night cycle, block light, inventory screen,
  swimming.

**Not in version 1:** multiplayer, mobs, combat, redstone-style logic, other
dimensions, modding, mobile and web builds.

## Features and requirements

| Priority | Area                | Requirement                                                                                       |
| -------- | ------------------- | ------------------------------------------------------------------------------------------------- |
| P0       | World               | Chunks of 16 × 128 × 16 blocks, one byte per block, loaded and unloaded around the player         |
| P0       | Terrain             | Seeded noise heightmap: grass, dirt, stone, sand, water at sea level 48. Same seed → same world   |
| P0       | Camera and movement | Mouse look, WASD, jump, sprint; player box 0.6 × 1.8 × 0.6 blocks with gravity and collision      |
| P0       | Editing             | Highlight the targeted block within 6 blocks; left click breaks, right click places. No placing inside the player |
| P0       | Rendering           | One texture atlas, hidden faces removed, frustum culling                                          |
| P0       | HUD                 | Crosshair, 9-slot hotbar chosen with number keys or scroll                                        |
| P1       | Saving              | Modified chunks, seed and player position survive a restart                                       |
| P1       | Menus               | New world (name, seed), load world, pause, settings (render distance, sensitivity, FOV)            |
| P1       | World detail        | Trees, caves, transparent water and leaves                                                        |
| P1       | Lighting            | Per-face shading and ambient occlusion                                                            |
| P1       | Sound               | Break, place and footstep sounds                                                                  |
| P2       | Extras              | Creative flight, day and night cycle, block light, inventory screen, swimming                     |

**Block set for version 1:** air, grass, dirt, stone, sand, water, log, leaves, planks,
glass.

## Technical architecture

The code has two layers, and `engine/` never includes anything from `game/`.

| Part                | Choice                                                            |
| ------------------- | ----------------------------------------------------------------- |
| Language and build  | C++20, CMake with FetchContent                                    |
| Libraries           | raylib 6.0 (pinned tag), FastNoiseLite for noise, doctest for tests |
| `engine/`           | Window, input, renderer, camera, job system, voxel raycast, file I/O |
| `game/`             | Blocks, chunks, world generation, player, UI, save format         |
| Simulation          | Fixed 60 Hz physics step, rendering separate                      |

## Rules that prevent common failures

- Only the main thread calls raylib graphics functions, including `UploadMesh` and `UnloadMesh`.
- Workers generate terrain and build vertex data from copied chunk snapshots.
- raylib mesh indices are 16-bit. Split a chunk mesh before 65,536 vertices, or draw it unindexed.
- Editing a border block also rebuilds the neighbouring chunk.
- Block targeting steps through the grid (DDA), not through mesh collision tests.
- Use face culling first. Greedy meshing comes later, because it complicates atlas tiling.

## Milestones and acceptance criteria

Build in order. A milestone is finished only when its check passes on a real run.

| Milestone | Scope                                                                 | Done when                                                                 |
| --------- | --------------------------------------------------------------------- | ------------------------------------------------------------------------- |
| M0 Setup  | CMake project, window, free camera, FPS counter, tests                | A clean clone builds with two commands and tests pass                      |
| M1 One chunk | Block data, atlas, face-culled mesh                                | A textured chunk draws with no hidden faces                               |
| M2 World  | Seeded terrain, chunk streaming, worker threads, frustum culling      | Walking 1,000 blocks causes no visible freezes and memory stays bounded   |
| M3 Player | Gravity, collision, jumping                                           | No falling or clipping through blocks, including at chunk borders         |
| M4 Editing | Raycast, break, place, hotbar                                        | Edits at chunk borders update both meshes                                 |
| M5 Persistence | Save format, menus, settings                                      | Quit and reload restores edits and position                               |
| M6 Polish | Trees, caves, water, ambient occlusion, sound                        | All P0 and P1 rows work and the 60 FPS target holds                       |

## Prompt for the AI agent

*(Verbatim from the brief — the standing instruction set the coding agent follows.)*

Export this doc as Markdown, save it as `docs/PRD.md` in an empty repository, then
paste the prompt below into your coding agent.

> You are a senior C++ game programmer. Build Cubestead, a single-player voxel
> sandbox in C++20 with raylib, as specified in docs/PRD.md. Read that file fully
> before writing code. It is the source of truth.
>
> **About me:** I am a computer science undergraduate building toward my own C++ game
> engine. I want to understand the code, not only run it.
>
> **How to work**
> 1. First reply: summarise your plan for M0, list any gaps or contradictions in the
>    PRD, and ask your questions. Wait for my answer.
> 2. Work on one milestone at a time, in order, M0 to M6.
> 3. Make small commits with clear messages.
> 4. Before calling a milestone done, build it, run the tests, and check its
>    "Done when" line. Say plainly what you could not verify, such as visuals.
> 5. Then stop. Explain what you built, the key design choices, and how I can test it.
>    Wait for my approval before the next milestone.
>
> **Rules**
> - Keep `engine/` independent of `game/`.
> - Only the main thread calls raylib graphics functions.
> - Workers must never read chunk data that another thread can change.
> - Respect raylib's 16-bit mesh index limit.
> - Use RAII for GPU and file resources. No raw owning pointers.
> - Unit test world generation, chunk coordinates (including negative ones), voxel
>   raycast, collision and save/load.
> - Build with warnings enabled and leave none in project code.
> - Add no dependencies beyond the PRD without asking.
> - Check raylib calls against the headers of the pinned version. Do not guess function
>   names or signatures.
> - Use only original or clearly licensed assets and record their sources. No Minecraft
>   names, textures or sounds. Placeholder colours are fine early on.
> - Do not add features that are not in the PRD.
> - Keep `README.md` current with build steps and controls for Linux and Windows.
>
> Start now with step 1.
