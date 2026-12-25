#include "editing.hpp"

#include "world.hpp"

namespace cubestead::game {
namespace {

[[nodiscard]] ChunkCoord chunk_of(int block_x, int block_z) noexcept {
    return ChunkCoord{world_to_chunk_coord(block_x), world_to_chunk_coord(block_z)};
}

[[nodiscard]] BlockEditResult make_result(bool changed, int x, int y, int z,
                                          BlockType previous,
                                          BlockType current) {
    BlockEditResult result;
    result.changed = changed;
    result.block_x = x;
    result.block_y = y;
    result.block_z = z;
    result.chunk = chunk_of(x, z);
    result.previous = previous;
    result.current = current;
    return result;
}

}  // namespace

engine::RaycastHit raycast_from_eye(const World& world, engine::Vec3 eye,
                                    engine::Vec3 direction,
                                    float max_distance) {
    return engine::raycast_voxel(eye, direction, max_distance,
                                 [&world](int x, int y, int z) {
                                     return is_solid(world.block_at_world(x, y, z));
                                 });
}

bool can_place_block(const World& world, int block_x, int block_y, int block_z,
                     const Player& player) {
    const BlockType current = world.block_at_world(block_x, block_y, block_z);
    if (current != BlockType::Air && current != BlockType::Water) {
        return false;  // occupied by a non-replaceable block
    }
    if (!world.has_chunk(chunk_of(block_x, block_z))) {
        return false;  // cannot edit chunks that are not loaded
    }

    // Strict AABB overlap between the new block's unit cube and the player.
    const engine::Vec3 player_min = player.bounds_min();
    const engine::Vec3 player_max = player.bounds_max();
    const float bx = static_cast<float>(block_x);
    const float by = static_cast<float>(block_y);
    const float bz = static_cast<float>(block_z);
    const bool overlaps_player = bx < player_max.x && bx + 1.0f > player_min.x &&
                                 by < player_max.y && by + 1.0f > player_min.y &&
                                 bz < player_max.z && bz + 1.0f > player_min.z;
    return !overlaps_player;
}

BlockEditResult break_block(World& world, const engine::RaycastHit& hit) {
    if (!hit.hit) {
        return BlockEditResult{};
    }
    const BlockType current =
        world.block_at_world(hit.block_x, hit.block_y, hit.block_z);
    if (!is_solid(current)) {
        return BlockEditResult{};
    }
    if (!world.set_block_world(hit.block_x, hit.block_y, hit.block_z,
                               BlockType::Air)) {
        return BlockEditResult{};
    }
    return make_result(true, hit.block_x, hit.block_y, hit.block_z, current,
                       BlockType::Air);
}

BlockEditResult place_block(World& world, const engine::RaycastHit& hit,
                            BlockType type, const Player& player) {
    if (!hit.hit || type == BlockType::Air || type == BlockType::Count) {
        return BlockEditResult{};
    }
    const int x = hit.place_x;
    const int y = hit.place_y;
    const int z = hit.place_z;
    if (!can_place_block(world, x, y, z, player)) {
        return BlockEditResult{};
    }
    const BlockType previous = world.block_at_world(x, y, z);
    if (!world.set_block_world(x, y, z, type)) {
        return BlockEditResult{};
    }
    return make_result(true, x, y, z, previous, type);
}

std::vector<ChunkCoord> affected_chunks(int block_x, int block_z,
                                        bool affects_light) {
    const ChunkCoord chunk = chunk_of(block_x, block_z);
    const int local_x = chunk_local_coord(block_x);
    const int local_z = chunk_local_coord(block_z);

    std::vector<ChunkCoord> affected;
    affected.push_back(chunk);
    if (local_x == 0) {
        affected.push_back(ChunkCoord{chunk.x - 1, chunk.z});
    }
    if (local_x == kChunkWidth - 1) {
        affected.push_back(ChunkCoord{chunk.x + 1, chunk.z});
    }
    if (local_z == 0) {
        affected.push_back(ChunkCoord{chunk.x, chunk.z - 1});
    }
    if (local_z == kChunkDepth - 1) {
        affected.push_back(ChunkCoord{chunk.x, chunk.z + 1});
    }
    if (affects_light) {
        // Light propagates past the border: remesh the 5x5 neighbourhood
        // (skipping coords already listed) so glow and freed sky light
        // settle everywhere they reach.
        for (int dz = -2; dz <= 2; ++dz) {
            for (int dx = -2; dx <= 2; ++dx) {
                const ChunkCoord candidate{chunk.x + dx, chunk.z + dz};
                bool seen = false;
                for (const ChunkCoord listed : affected) {
                    seen = seen || (listed == candidate);
                }
                if (!seen) {
                    affected.push_back(candidate);
                }
            }
        }
    }
    return affected;
}

}  // namespace cubestead::game
