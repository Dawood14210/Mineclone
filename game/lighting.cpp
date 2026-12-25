#include "lighting.hpp"

#include <vector>

namespace cubestead::game {
namespace {

void propagate(const ChunkSnapshot& snapshot,
               std::array<std::uint8_t, kSnapshotVolume>& light) {
    // FIFO flood fill: values only ever rise (bounded by 15), so the
    // queue converges to the greatest fixed point even with cost-2
    // edges (not strictly Dijkstra-ordered, but correct).
    std::vector<int> queue;
    queue.reserve(kSnapshotVolume / 4u);
    for (std::size_t i = 0; i < kSnapshotVolume; ++i) {
        if (light[i] > 0u) {
            queue.push_back(static_cast<int>(i));
        }
    }

    const int dirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
                            {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const int index = queue[head];
        const int py = index / (kSnapshotWidth * kSnapshotDepth);
        const int rem = index % (kSnapshotWidth * kSnapshotDepth);
        const int pz = rem / kSnapshotWidth;
        const int px = rem % kSnapshotWidth;
        const int current = light[static_cast<std::size_t>(index)];

        for (const auto& dir : dirs) {
            const int nx = px + dir[0];
            const int ny = py + dir[1];
            const int nz = pz + dir[2];
            if (!ChunkSnapshot::in_padded(nx, ny, nz)) {
                continue;
            }
            const std::size_t nindex =
                ChunkSnapshot::index(nx, ny, nz);
            const BlockType neighbor = snapshot.blocks[nindex];
            if (is_opaque(neighbor)) {
                continue;
            }
            const int candidate = current - block_light_cost(neighbor);
            if (candidate > static_cast<int>(light[nindex])) {
                light[nindex] = static_cast<std::uint8_t>(candidate);
                queue.push_back(static_cast<int>(nindex));
            }
        }
    }
}

}  // namespace

std::uint8_t ChunkLighting::sky_at_padded(int px, int py, int pz) const noexcept {
    if (py >= kChunkHeight) {
        return kMaxLight;  // above the chunk is open sky
    }
    if (py < 0 || px < 0 || px >= kSnapshotWidth || pz < 0 ||
        pz >= kSnapshotDepth) {
        return 0u;
    }
    return sky[ChunkSnapshot::index(px, py, pz)];
}

std::uint8_t ChunkLighting::block_at_padded(int px, int py, int pz) const noexcept {
    const int clamped_y = py < 0 ? 0 : (py >= kChunkHeight ? kChunkHeight - 1 : py);
    if (px < 0 || px >= kSnapshotWidth || pz < 0 || pz >= kSnapshotDepth) {
        return 0u;
    }
    return block[ChunkSnapshot::index(px, clamped_y, pz)];
}

std::uint8_t ChunkLighting::sky_at_world(const ChunkSnapshot& snapshot,
                                         int world_x, int world_y,
                                         int world_z) const noexcept {
    const int px = world_x - (chunk_origin_coord(snapshot.center.x) - 1);
    const int pz = world_z - (chunk_origin_coord(snapshot.center.z) - 1);
    return sky_at_padded(px, world_y, pz);
}

std::uint8_t ChunkLighting::block_at_world(const ChunkSnapshot& snapshot,
                                           int world_x, int world_y,
                                           int world_z) const noexcept {
    const int px = world_x - (chunk_origin_coord(snapshot.center.x) - 1);
    const int pz = world_z - (chunk_origin_coord(snapshot.center.z) - 1);
    return block_at_padded(px, world_y, pz);
}

ChunkLighting compute_lighting(const ChunkSnapshot& snapshot) {
    ChunkLighting lighting;

    // Sky seeds: walk each column down from the top. Open sky is 15;
    // entering water/leaves costs 2 for that cell and below; the first
    // opaque cell stops the column (it and everything under it seed 0
    // and only receive light laterally via propagation).
    for (int pz = 0; pz < kSnapshotDepth; ++pz) {
        for (int px = 0; px < kSnapshotWidth; ++px) {
            int level = kMaxLight;
            bool blocked = false;
            for (int py = kChunkHeight - 1; py >= 0; --py) {
                const std::size_t index = ChunkSnapshot::index(px, py, pz);
                const BlockType cell = snapshot.blocks[index];
                if (blocked || is_opaque(cell)) {
                    lighting.sky[index] = 0u;
                    blocked = true;
                    continue;
                }
                if (block_light_cost(cell) > 1) {
                    level -= block_light_cost(cell);  // water/leaves attenuate
                }
                if (level < 0) {
                    level = 0;
                }
                lighting.sky[index] = static_cast<std::uint8_t>(level);
            }
        }
    }

    // Block-light seeds: each cell's own emission.
    for (std::size_t i = 0; i < kSnapshotVolume; ++i) {
        lighting.block[i] =
            static_cast<std::uint8_t>(block_props(snapshot.blocks[i]).light_emission);
    }

    propagate(snapshot, lighting.sky);
    propagate(snapshot, lighting.block);
    return lighting;
}

}  // namespace cubestead::game
