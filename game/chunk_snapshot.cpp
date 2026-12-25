#include "chunk_snapshot.hpp"

#include "world.hpp"

namespace cubestead::game {

ChunkSnapshot make_snapshot(
    ChunkCoord center,
    const std::function<BlockType(int, int, int)>& world_block) {
    ChunkSnapshot snapshot;
    snapshot.center = center;

    const int origin_x = chunk_origin_coord(center.x) - 1;
    const int origin_z = chunk_origin_coord(center.z) - 1;
    for (int py = 0; py < kChunkHeight; ++py) {
        for (int pz = 0; pz < kSnapshotDepth; ++pz) {
            for (int px = 0; px < kSnapshotWidth; ++px) {
                snapshot.blocks[ChunkSnapshot::index(px, py, pz)] =
                    world_block(origin_x + px, py, origin_z + pz);
            }
        }
    }
    return snapshot;
}

ChunkSnapshot make_snapshot_from_chunk(const Chunk& chunk) {
    // Chunk::get already returns Air out of bounds, which fills the halo.
    return make_snapshot(chunk.coord(), [&chunk](int world_x, int world_y, int world_z) {
        return chunk.block_at_world(world_x, world_y, world_z);
    });
}

ChunkSnapshot make_snapshot_from_chunks(ChunkCoord center,
                                        const std::array<Chunk, 9>& chunks) {
    return make_snapshot(center, [&chunks](int world_x, int world_y, int world_z) {
        const ChunkCoord needed{world_to_chunk_coord(world_x),
                                world_to_chunk_coord(world_z)};
        for (const Chunk& chunk : chunks) {
            if (chunk.coord() == needed) {
                return chunk.block_at_world(world_x, world_y, world_z);
            }
        }
        return BlockType::Air;
    });
}

ChunkSnapshot make_snapshot_from_world(const World& world, ChunkCoord center) {
    return make_snapshot(center, [&world](int world_x, int world_y, int world_z) {
        return world.block_at_world(world_x, world_y, world_z);
    });
}

}  // namespace cubestead::game
