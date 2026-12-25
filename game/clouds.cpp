#include "clouds.hpp"

#include <algorithm>
#include <cmath>

namespace cubestead::game {
namespace {

// Integer lattice hash -> [0, 1). Splitmix-style finalizer over a
// coordinate/seed mix; deterministic across runs and platforms.
[[nodiscard]] float lattice_value(int x, int z, std::uint32_t seed) noexcept {
    std::uint32_t h = seed + 0x9E3779B9u;
    h ^= static_cast<std::uint32_t>(x) * 0x85EBCA6Bu;
    h ^= static_cast<std::uint32_t>(z) * 0xC2B2AE35u;
    h ^= h >> 16u;
    h *= 0x7FEB352Du;
    h ^= h >> 15u;
    h *= 0x846CA68Bu;
    h ^= h >> 16u;
    return static_cast<float>(h >> 8u) * (1.0f / 16777216.0f);
}

[[nodiscard]] float smoothstep(float t) noexcept {
    return t * t * (3.0f - 2.0f * t);
}

// Bilinearly interpolated lattice noise at fractional coords.
[[nodiscard]] float value_noise(float fx, float fz, std::uint32_t seed) noexcept {
    const int x0 = static_cast<int>(std::floor(fx));
    const int z0 = static_cast<int>(std::floor(fz));
    const float tx = smoothstep(fx - static_cast<float>(x0));
    const float tz = smoothstep(fz - static_cast<float>(z0));
    const float v00 = lattice_value(x0, z0, seed);
    const float v10 = lattice_value(x0 + 1, z0, seed);
    const float v01 = lattice_value(x0, z0 + 1, seed);
    const float v11 = lattice_value(x0 + 1, z0 + 1, seed);
    const float top = v00 + (v10 - v00) * tx;
    const float bottom = v01 + (v11 - v01) * tx;
    return top + (bottom - top) * tz;
}

[[nodiscard]] float cloud_density(std::uint32_t seed, float fx, float fz) noexcept {
    const float coarse = value_noise(fx / 26.0f, fz / 26.0f, seed);
    const float detail = value_noise(fx / 7.5f, fz / 7.5f, seed ^ 0x51ED27ABu);
    return 0.68f * coarse + 0.32f * detail;
}

inline constexpr float kCloudThreshold = 0.60f;

// Face shading multipliers (top brightest, underside dimmest).
inline constexpr std::uint8_t kShadeTop = 255;
inline constexpr std::uint8_t kShadeSide = 204;
inline constexpr std::uint8_t kShadeBottom = 140;

void push_vertex(std::vector<CloudVertex>& out, float x, float y, float z,
                 std::uint8_t shade) noexcept {
    out.push_back(CloudVertex{x, y, z, shade, shade, shade, kCloudAlpha});
}

// One quad as two triangles (a, b, c) + (a, c, d); the caller supplies
// corners wound so (b-a) x (c-a) faces outward.
void push_quad(std::vector<CloudVertex>& out, float ax, float ay, float az,
               float bx, float by, float bz, float cx, float cy, float cz,
               float dx, float dy, float dz, std::uint8_t shade) {
    push_vertex(out, ax, ay, az, shade);
    push_vertex(out, bx, by, bz, shade);
    push_vertex(out, cx, cy, cz, shade);
    push_vertex(out, ax, ay, az, shade);
    push_vertex(out, cx, cy, cz, shade);
    push_vertex(out, dx, dy, dz, shade);
}

// All six outward faces of the axis-aligned box [x0,x1] x [y0,y1] x [z0,z1].
void push_box(std::vector<CloudVertex>& out, float x0, float y0, float z0,
              float x1, float y1, float z1) {
    // Top (+Y) and bottom (-Y).
    push_quad(out, x0, y1, z0, x0, y1, z1, x1, y1, z1, x1, y1, z0, kShadeTop);
    push_quad(out, x0, y0, z0, x1, y0, z0, x1, y0, z1, x0, y0, z1, kShadeBottom);
    // South (+Z) and north (-Z).
    push_quad(out, x0, y0, z1, x1, y0, z1, x1, y1, z1, x0, y1, z1, kShadeSide);
    push_quad(out, x1, y0, z0, x0, y0, z0, x0, y1, z0, x1, y1, z0, kShadeSide);
    // East (+X) and west (-X).
    push_quad(out, x1, y0, z1, x1, y0, z0, x1, y1, z0, x1, y1, z1, kShadeSide);
    push_quad(out, x0, y0, z0, x0, y0, z1, x0, y1, z1, x0, y1, z0, kShadeSide);
}

}  // namespace

bool is_cloud_cell(std::uint32_t seed, int cell_x, int cell_z,
                   float drift_cells) noexcept {
    const float density = cloud_density(
        seed, static_cast<float>(cell_x) - drift_cells, static_cast<float>(cell_z));
    return density >= kCloudThreshold;
}

std::vector<CloudVertex> build_cloud_triangles(std::uint32_t seed,
                                               int centre_cell_x,
                                               int centre_cell_z,
                                               float drift_cells) {
    const int diameter = 2 * kCloudRadiusCells + 1;
    std::vector<bool> covered(static_cast<std::size_t>(diameter * diameter), false);
    for (int row = 0; row < diameter; ++row) {
        const int cz = centre_cell_z - kCloudRadiusCells + row;
        for (int col = 0; col < diameter; ++col) {
            const int cx = centre_cell_x - kCloudRadiusCells + col;
            covered[static_cast<std::size_t>(row * diameter + col)] =
                is_cloud_cell(seed, cx, cz, drift_cells);
        }
    }

    const float y0 = kCloudBottomY;
    const float y1 = kCloudBottomY + kCloudThickness;
    std::vector<CloudVertex> triangles;
    for (int row = 0; row < diameter; ++row) {
        const int cz = centre_cell_z - kCloudRadiusCells + row;
        int col = 0;
        while (col < diameter) {
            if (!covered[static_cast<std::size_t>(row * diameter + col)]) {
                ++col;
                continue;
            }
            const int run_start = col;
            while (col < diameter &&
                   covered[static_cast<std::size_t>(row * diameter + col)]) {
                ++col;
            }
            const float x0 = static_cast<float>(centre_cell_x - kCloudRadiusCells + run_start);
            const float x1 = static_cast<float>(centre_cell_x - kCloudRadiusCells + col);
            push_box(triangles, x0, y0, static_cast<float>(cz), x1, y1,
                     static_cast<float>(cz + 1));
        }
    }
    return triangles;
}

}  // namespace cubestead::game
