#include "worldgen.hpp"

#include <cmath>

namespace cubestead::game {
namespace {

constexpr int kMinTerrainHeight = 2;
constexpr int kMaxTerrainHeight = 120;

[[nodiscard]] int clamp_int(int value, int lo, int hi) noexcept {
    return value < lo ? lo : (value > hi ? hi : value);
}

}  // namespace

WorldGenerator::WorldGenerator(WorldGenParams params)
    : params_(params), noise_(params.seed) {
    noise_.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
    noise_.SetFractalType(FastNoiseLite::FractalType_FBm);
    noise_.SetFrequency(params_.frequency > 0.0f ? params_.frequency : 0.01f);
    noise_.SetFractalOctaves(params_.octaves > 0 ? params_.octaves : 1);
    noise_.SetFractalLacunarity(2.0f);
    noise_.SetFractalGain(0.5f);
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
            const bool sandy = height <= sea + 1;

            for (int y = 0; y <= height; ++y) {
                BlockType block = BlockType::Stone;
                if (y == height) {
                    block = sandy ? BlockType::Sand : BlockType::Grass;
                } else if (y >= height - 3) {
                    block = sandy ? BlockType::Sand : BlockType::Dirt;
                }
                chunk.set(local_x, y, local_z, block);
            }
            for (int y = height + 1; y <= sea; ++y) {
                chunk.set(local_x, y, local_z, BlockType::Water);
            }
        }
    }
    return chunk;
}

}  // namespace cubestead::game
