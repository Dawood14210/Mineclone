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
// M6 detail pass, still pure functions of (seed, world position):
//   * caves: two-noise "worms" carved in dry-land columns only, from y=2 up
//     to 4 blocks below the surface (the grass/dirt crust always survives,
//     and lakebeds are never eroded from below);
//   * trees: a hashed per-column lottery (spacing-enforced) stamps a log
//     trunk + leaf canopy. Canopies reach 2 blocks past the trunk, so the
//     stamper evaluates trunk columns in a 2-block-expanded neighbourhood
//     of the chunk and writes whatever falls inside it — canopies cross
//     chunk borders identically from either side's generation.
//
// Generation is a pure function of (seed, world x/z): the same seed always
// produces the same world, in any chunk order, on any thread. Workers each
// build their own WorldGenerator from the same parameters (see
// chunk_streamer.cpp), so no mutable state is ever shared between threads.

#include <cstdint>

// GCC false-positive: -Waggressive-loop-optimizations fires inside
// FastNoiseLite's (unused-by-us) cellular kernels when the 3D paths are
// instantiated. Suppress just around the third-party include.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Waggressive-loop-optimizations"
#endif
#include <FastNoiseLite.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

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

    // Slow-varying climate field in [-1, 1] (large regions): cold areas
    // (below -0.35) grow snow, hot areas (above 0.4) turn dry lowlands
    // to desert. Exposed for tests/world queries.
    [[nodiscard]] float climate_at(int world_x, int world_z) const;

    // Generates the full 16 x 128 x 16 chunk at `coord` from the seed.
    [[nodiscard]] Chunk generate(ChunkCoord coord) const;

    // True when a tree trunk grows in this column (same lottery/spacing
    // rules the stamper uses). Lets the app pick a spawn point clear of
    // trunks and canopies.
    [[nodiscard]] bool is_tree_trunk(int world_x, int world_z) const;

    // True when the cave pass carves this cell (see header). Exposed for
    // tests and diagnostics; generate() applies the same predicate.
    [[nodiscard]] bool is_cave_cell(int world_x, int world_y, int world_z) const;

private:
    struct TreeInfo {
        bool present = false;
        int trunk_height = 0;  // number of log blocks (4 or 5)
    };

    [[nodiscard]] TreeInfo tree_info(int world_x, int world_z) const;
    [[nodiscard]] bool cave_noise_hit(int world_x, int world_y, int world_z) const;
    void stamp_tree(Chunk& chunk, int origin_x, int origin_z, int world_x,
                    int world_z, const TreeInfo& info) const;

    WorldGenParams params_{};
    FastNoiseLite noise_;
    FastNoiseLite climate_noise_;
    FastNoiseLite cave_noise_a_;
    FastNoiseLite cave_noise_b_;
};

}  // namespace cubestead::game
