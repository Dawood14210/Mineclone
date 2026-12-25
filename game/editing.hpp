#pragma once

// Block editing (PRD P0): break the targeted block with left click, place
// the selected block against it with right click. Targeting is the engine
// DDA raycast limited to kEditReach blocks; only solid blocks are
// targeted (water is passed through).
//
// Applying an edit only mutates World block data. The caller is told which
// chunk(s) changed (see affected_chunks) so it can invalidate their meshes
// with the streamer — at chunk borders that includes the neighbour chunk,
// whose border faces against the edited block must be rebuilt too.

#include <vector>

#include "block.hpp"
#include "chunk.hpp"
#include "player.hpp"
#include "vec3.hpp"
#include "voxel_raycast.hpp"

namespace cubestead::game {

class World;

inline constexpr float kEditReach = 6.0f;  // PRD: highlight within 6 blocks

struct BlockEditResult {
    bool changed = false;
    int block_x = 0;  // edited cell (world coordinates)
    int block_y = 0;
    int block_z = 0;
    ChunkCoord chunk{};  // chunk containing the edited cell
    BlockType previous = BlockType::Air;
    BlockType current = BlockType::Air;
};

// Raycasts from the player's eye against solid blocks in `world`.
[[nodiscard]] engine::RaycastHit raycast_from_eye(const World& world,
                                                  engine::Vec3 eye,
                                                  engine::Vec3 direction,
                                                  float max_distance = kEditReach);

// Can a block be placed at this cell (world coordinates)? The cell must be
// replaceable (air or water), its chunk must be loaded, and the new block
// must not overlap the player's box (PRD: no placing inside the player).
[[nodiscard]] bool can_place_block(const World& world, int block_x, int block_y,
                                   int block_z, const Player& player);

// Breaks the hit block (solid blocks only). No-op when nothing was hit or
// the cell no longer holds a solid block.
[[nodiscard]] BlockEditResult break_block(World& world,
                                          const engine::RaycastHit& hit);

// Places `type` in the cell adjacent to the hit face (hit.place_*).
// Rejected (changed == false) for air placement, occupied cells, unloaded
// chunks, and cells overlapping the player.
[[nodiscard]] BlockEditResult place_block(World& world,
                                          const engine::RaycastHit& hit,
                                          BlockType type, const Player& player);

// Chunks whose meshes a change at this cell can affect: the containing
// chunk, plus the orthogonal neighbour chunk when the cell sits on a
// chunk border (local x/z == 0 or == 15). Ordered centre, west, east,
// north, south. When `affects_light` is set (see
// block_change_affects_light), the flood-fill glow/shadow reaches
// further, so the full 5x5 neighbourhood is included instead.
[[nodiscard]] std::vector<ChunkCoord> affected_chunks(int block_x, int block_z,
                                                      bool affects_light = false);

}  // namespace cubestead::game
