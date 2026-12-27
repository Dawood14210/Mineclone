#include "worldgen.hpp"

#include <cmath>

namespace cubestead::game {
namespace {

constexpr int kMinTerrainHeight = 2;
constexpr int kMaxTerrainHeight = 120;
// Canopy reach past the trunk column (leaves at |dx|<=2, |dz|<=2). The
// stamper expands its search by this margin around the chunk.
constexpr int kTreeCanopyReach = 2;
// Chance a given land column wins the tree lottery (~1.03%).
constexpr std::uint64_t kTreeColumnModulus = 97u;
// Cave noise threshold: both worm noises must exceed it (see header).
constexpr float kCaveThreshold = 0.62f;
// Biome thresholds on the climate field (see climate_at).
constexpr float kColdClimate = -0.35f;
constexpr float kDesertClimate = 0.4f;
constexpr int kSnowlineAboveSea = 14;  // peaks at/above sea+14 are snowy

[[nodiscard]] int clamp_int(int value, int lo, int hi) noexcept {
    return value < lo ? lo : (value > hi ? hi : value);
}

// Splitmix-style hash of (seed, x, z): the tree lottery and canopy corner
// trimming. Pure and order-independent, like the heightmap noise.
[[nodiscard]] std::uint64_t column_hash(std::int32_t seed, int x, int z) noexcept {
    std::uint64_t h = static_cast<std::uint64_t>(static_cast<std::uint32_t>(seed)) *
                          0x9E3779B97F4A7C15ull +
                      0x2545F4914F6CDD1Dull;
    h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) *
         0xBF58476D1CE4E5B9ull;
    h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(z)) *
         0x94D049BB133111EBull;
    h ^= h >> 29;
    h *= 0x4CF5AD432745937Full;
    h ^= h >> 32;
    return h;
}

}  // namespace

WorldGenerator::WorldGenerator(WorldGenParams params)
    : params_(params),
      noise_(params.seed),
      climate_noise_(params.seed + 4242),
      cave_noise_a_(params.seed + 777),
      cave_noise_b_(params.seed + 131) {
    noise_.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    noise_.SetFractalType(FastNoiseLite::FractalType_FBm);
    noise_.SetFrequency(params_.frequency > 0.0f ? params_.frequency : 0.01f);
    noise_.SetFractalOctaves(params_.octaves > 0 ? params_.octaves : 1);
    noise_.SetFractalLacunarity(2.0f);
    noise_.SetFractalGain(0.5f);

    // Climate: one very slow field, so biomes span hundreds of blocks.
    climate_noise_.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    climate_noise_.SetFractalType(FastNoiseLite::FractalType_None);
    climate_noise_.SetFrequency(0.004f);

    // Cave "worms": two independent 3D OpenSimplex2 fields at slightly
    // different scales (features a few blocks across). Independent seeds
    // via the constructor; the intersection of their >threshold regions
    // forms connected tunnels.
    cave_noise_a_.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    cave_noise_a_.SetFractalType(FastNoiseLite::FractalType_None);
    cave_noise_a_.SetFrequency(0.055f);
    cave_noise_b_.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    cave_noise_b_.SetFractalType(FastNoiseLite::FractalType_None);
    cave_noise_b_.SetFrequency(0.045f);
}

int WorldGenerator::sea_level() const noexcept {
    return clamp_int(params_.sea_level, 1, kChunkHeight - 2);
}

int WorldGenerator::terrain_height(int world_x, int world_z) const {
    const float noise = noise_.GetNoise(static_cast<float>(world_x),
                                        static_cast<float>(world_z));
    const float height = params_.base_height + noise * params_.height_amplitude;
    const int floored = static_cast<int>(std::floor(height));
    return clamp_int(floored, kMinTerrainHeight,
                     kMaxTerrainHeight < kChunkHeight - 1 ? kMaxTerrainHeight
                                                          : kChunkHeight - 1);
}

float WorldGenerator::climate_at(int world_x, int world_z) const {
    return climate_noise_.GetNoise(static_cast<float>(world_x),
                                   static_cast<float>(world_z));
}

bool WorldGenerator::cave_noise_hit(int world_x, int world_y, int world_z) const {
    const float x = static_cast<float>(world_x);
    const float y = static_cast<float>(world_y);
    const float z = static_cast<float>(world_z);
    return cave_noise_a_.GetNoise(x, y, z) > kCaveThreshold &&
           cave_noise_b_.GetNoise(x, y, z) > kCaveThreshold;
}

bool WorldGenerator::is_cave_cell(int world_x, int world_y, int world_z) const {
    if (world_y < 2) {
        return false;  // keep a solid floor under the world
    }
    const int height = terrain_height(world_x, world_z);
    if (height <= sea_level() + 1) {
        return false;  // dry columns only: never under lakes/beaches
    }
    if (climate_at(world_x, world_z) > kDesertClimate &&
        height <= sea_level() + 8) {
        return false;  // desert crust stays solid, like lakebeds
    }
    if (world_y > height - 4) {
        return false;  // grass + dirt crust always survives
    }
    return cave_noise_hit(world_x, world_y, world_z);
}

WorldGenerator::TreeInfo WorldGenerator::tree_info(int world_x, int world_z) const {
    const int height = terrain_height(world_x, world_z);
    // Grass land only (sandy columns are height <= sea+1) with headroom
    // for a trunk plus canopy under the chunk ceiling.
    if (height <= sea_level() + 1 || height > kChunkHeight - kTreeCanopyReach - 8) {
        return TreeInfo{};
    }
    // No trees in cold snowfields or hot deserts (the spacing lottery
    // below would happily plant them there otherwise).
    const float climate = climate_at(world_x, world_z);
    if (climate < kColdClimate || climate > kDesertClimate) {
        return TreeInfo{};
    }
    const std::uint64_t roll = column_hash(params_.seed, world_x, world_z);
    if (roll % kTreeColumnModulus != 0u) {
        return TreeInfo{};
    }
    // Spacing: no other winning trunk in the 8-neighbourhood.
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dz == 0) {
                continue;
            }
            const int nx = world_x + dx;
            const int nz = world_z + dz;
            if (terrain_height(nx, nz) <= sea_level() + 1) {
                continue;
            }
            if (column_hash(params_.seed, nx, nz) % kTreeColumnModulus == 0u) {
                return TreeInfo{};
            }
        }
    }
    TreeInfo info;
    info.present = true;
    info.trunk_height = 4 + static_cast<int>((roll >> 16) % 2u);  // 4 or 5
    return info;
}

bool WorldGenerator::is_tree_trunk(int world_x, int world_z) const {
    return tree_info(world_x, world_z).present;
}

void WorldGenerator::stamp_tree(Chunk& chunk, int origin_x, int origin_z,
                                int world_x, int world_z,
                                const TreeInfo& info) const {
    const int ground = terrain_height(world_x, world_z);
    const int trunk_top = ground + info.trunk_height;  // highest log block

    const auto set_if_air = [&](int wx, int y, int wz, BlockType block) {
        const int lx = wx - origin_x;
        const int lz = wz - origin_z;
        if (lx < 0 || lx >= kChunkWidth || lz < 0 || lz >= kChunkDepth || y < 0 ||
            y >= kChunkHeight) {
            return;
        }
        if (chunk.get(lx, y, lz) == BlockType::Air) {
            chunk.set(lx, y, lz, block);
        }
    };

    // Canopy: two wide layers near the trunk top (5x5, deterministic
    // corner trim), one plus-shaped layer above, one leaf capping the
    // trunk. Leaves only replace Air, so terrain and other trunks win.
    for (int layer = trunk_top - 2; layer <= trunk_top; ++layer) {
        const int reach = layer == trunk_top ? 1 : kTreeCanopyReach;
        for (int dz = -reach; dz <= reach; ++dz) {
            for (int dx = -reach; dx <= reach; ++dx) {
                const bool corner = dx != 0 && dz != 0 &&
                                    (dx == 1 || dx == -1) && (dz == 1 || dz == -1) &&
                                    reach == 1;
                if (corner) {
                    continue;  // plus shape on the top wide layer
                }
                const bool wide_corner = reach == kTreeCanopyReach && dx != 0 &&
                                         dz != 0 &&
                                         (dx == 2 || dx == -2) && (dz == 2 || dz == -2);
                if (wide_corner &&
                    column_hash(params_.seed, world_x + dx * 3, world_z + dz * 3) % 2u ==
                        0u) {
                    continue;  // trimmed canopy corner
                }
                set_if_air(world_x + dx, layer, world_z + dz, BlockType::Leaves);
            }
        }
    }
    set_if_air(world_x, trunk_top + 1, world_z, BlockType::Leaves);

    // Trunk last: logs overwrite Air and canopy leaves (a trunk rising
    // through a neighbour's canopy stays whole).
    for (int y = ground + 1; y <= trunk_top; ++y) {
        const int lx = world_x - origin_x;
        const int lz = world_z - origin_z;
        if (lx < 0 || lx >= kChunkWidth || lz < 0 || lz >= kChunkDepth || y < 0 ||
            y >= kChunkHeight) {
            continue;
        }
        const BlockType current = chunk.get(lx, y, lz);
        if (current == BlockType::Air || current == BlockType::Leaves) {
            chunk.set(lx, y, lz, BlockType::Log);
        }
    }
}

Chunk WorldGenerator::generate(ChunkCoord coord) const {
    Chunk chunk(coord);
    const int origin_x = chunk_origin_coord(coord.x);
    const int origin_z = chunk_origin_coord(coord.z);
    const int sea = sea_level();

    for (int local_z = 0; local_z < kChunkDepth; ++local_z) {
        for (int local_x = 0; local_x < kChunkWidth; ++local_x) {
            const int world_x = origin_x + local_x;
            const int world_z = origin_z + local_z;
            const int height = terrain_height(world_x, world_z);
            const float climate = climate_at(world_x, world_z);
            const bool desert =
                climate > kDesertClimate && height <= sea + 8;
            const bool sandy = height <= sea + 1 || desert;
            const bool snowy =
                !sandy && (climate < kColdClimate ||
                           height >= sea + kSnowlineAboveSea);

            for (int y = 0; y <= height; ++y) {
                BlockType block = BlockType::Stone;
                if (y == height) {
                    block = sandy ? BlockType::Sand
                                  : (snowy ? BlockType::Snow
                                           : BlockType::Grass);
                } else if (sandy && y >= height - 5) {
                    // Sand crust over a sandstone band (beaches/deserts).
                    block = (y >= height - 2) ? BlockType::Sand
                                              : BlockType::Sandstone;
                } else if (!sandy && y >= height - 3) {
                    block = BlockType::Dirt;
                }
                // Cave pass: dry columns only, y in [2, height-4] (the same
                // predicate as is_cave_cell, with height already known).
                if (!sandy && y >= 2 && y <= height - 4 &&
                    cave_noise_hit(world_x, y, world_z)) {
                    continue;
                }
                chunk.set(local_x, y, local_z, block);
            }
            for (int y = height + 1; y <= sea; ++y) {
                chunk.set(local_x, y, local_z, BlockType::Water);
            }
        }
    }

    // Tree pass: every trunk whose canopy can reach this chunk (trunks up
    // to kTreeCanopyReach outside the borders included). Stamping is a
    // pure function of the trunk column, so neighbouring chunks agree.
    for (int wz = origin_z - kTreeCanopyReach;
         wz < origin_z + kChunkDepth + kTreeCanopyReach; ++wz) {
        for (int wx = origin_x - kTreeCanopyReach;
             wx < origin_x + kChunkWidth + kTreeCanopyReach; ++wx) {
            const TreeInfo info = tree_info(wx, wz);
            if (info.present) {
                stamp_tree(chunk, origin_x, origin_z, wx, wz, info);
            }
        }
    }
    return chunk;
}

}  // namespace cubestead::game
