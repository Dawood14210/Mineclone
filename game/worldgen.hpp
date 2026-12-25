#pragma once

// Seeded terrain generation (PRD P0): a noise heightmap decides each
// column's surface height, then the column is filled top-to-bottom as
//
//   surface block:  sand when at/below sea level + 1 (lakebeds, beaches),
//                   grass above that
//   next 3 down:    sand under beaches/lakebeds, dirt elsewhere
//   below that:     stone
//   water:          fills from the surface up to sea level in columns whose
//                   surface is below sea level
//
// Generation is a pure function of (seed, world x/z): the same seed always
// produces the same world, in any chunk order, on any thread. Workers each
// build their own WorldGenerator from the same parameters (see
// chunk_streamer.cpp), so no mutable state is ever shared between threads.

#include <cstdint>

#include <FastNoiseLite.h>

#include "chunk.hpp"

namespace cubestead::game {

struct WorldGenParams {
    std::int32_t seed = 1337;
    int sea_level = 48;              // PRD: water at sea level 48
    float frequency = 0.01f;         // noise feature scale (~100 blocks)
    int octaves = 4;                 // fractal octaves
    float base_height = 52.0f;       // mean terrain height (noise ~0)
    float height_amplitude = 16.0f;  // +/- spread of the heightmap
};

class WorldGenerator {
public:
    explicit WorldGenerator(WorldGenParams params = {});

    [[nodiscard]] const WorldGenParams& params() const noexcept { return params_; }
    [[nodiscard]] int sea_level() const noexcept;

    // Height of the highest solid block in a column: in [2, 120]. Pure
    // function of the world column, so neighbouring chunks agree on the
    // height of shared border columns (smooth seams, no cliffs at borders
    // beyond what the noise itself produces).
    [[nodiscard]] int terrain_height(int world_x, int world_z) const;

    // Generates the full 16 x 128 x 16 chunk at `coord` from the seed.
    [[nodiscard]] Chunk generate(ChunkCoord coord) const;

private:
    WorldGenParams params_{};
    FastNoiseLite noise_;
};

}  // namespace cubestead::game
