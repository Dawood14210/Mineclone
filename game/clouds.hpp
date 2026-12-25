#pragma once

// Blocky drifting clouds (P2 extra): a flat layer of box runs high above
// the terrain, sampled from a deterministic two-octave value-noise field
// seeded per world. Pure logic — the coverage predicate and the run
// meshing into plain triangles; the app submits those triangles as one
// translucent batch each frame (depth test on, depth write off).
//
// Clouds are decorative only: no collision and no chunk storage. The
// layer is centred on the camera, so it follows the player anywhere,
// and drifts by sampling the noise field at `cell - drift`.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cubestead::game {

inline constexpr float kCloudBottomY = 112.0f;   // well above terrain/trees
inline constexpr float kCloudThickness = 4.0f;
inline constexpr int kCloudRadiusCells = 96;     // sampled square half-extent
inline constexpr float kCloudDriftCellsPerSecond = 1.5f;
inline constexpr std::uint8_t kCloudAlpha = 184;  // ~0.72 opacity

struct CloudVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    std::uint8_t r = 255;
    std::uint8_t g = 255;
    std::uint8_t b = 255;
    std::uint8_t a = kCloudAlpha;
};

// Deterministic coverage predicate at a world cell, with the pattern
// shifted by `drift_cells` along +X (sampled at cell_x - drift).
[[nodiscard]] bool is_cloud_cell(std::uint32_t seed, int cell_x, int cell_z,
                                 float drift_cells) noexcept;

// Builds cloud triangles for the square of cells
// [centre_cell_x/z ± kCloudRadiusCells] at the given drift. Horizontal
// runs of covered cells merge into single boxes: 6 faces, 36 vertices
// per box, face shading baked into vertex colours (top brightest).
[[nodiscard]] std::vector<CloudVertex> build_cloud_triangles(
    std::uint32_t seed, int centre_cell_x, int centre_cell_z,
    float drift_cells);

}  // namespace cubestead::game
