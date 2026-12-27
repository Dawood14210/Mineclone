#include "atlas.hpp"

#include <cmath>

namespace cubestead::game {
namespace {

struct Rgb {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;  // most art is opaque; water/glass/leaves use alpha
};

// Small integer hash: same (x, y, seed) always yields the same value, which
// keeps the placeholder art stable between runs. The +1s keep (0, 0) from
// hashing to the seed alone.
[[nodiscard]] std::uint32_t hash2d(int x, int y, std::uint32_t seed) noexcept {
    std::uint32_t h = seed * 2654435761u;
    h ^= static_cast<std::uint32_t>(x + 1) * 374761393u;
    h ^= static_cast<std::uint32_t>(y + 1) * 668265263u;
    h ^= h >> 13;
    h *= 1274126177u;
    return h ^ (h >> 16);
}

[[nodiscard]] std::uint8_t clamp_add(std::uint8_t value, int delta) noexcept {
    const int result = static_cast<int>(value) + delta;
    if (result < 0) {
        return 0;
    }
    if (result > 255) {
        return 255;
    }
    return static_cast<std::uint8_t>(result);
}

[[nodiscard]] Rgb shaded(Rgb color, int delta) noexcept {
    return Rgb{clamp_add(color.r, delta), clamp_add(color.g, delta),
               clamp_add(color.b, delta), color.a};
}

// Speckle variation in [-12, +12] applied to most tiles.
[[nodiscard]] int speckle(int x, int y, std::uint32_t seed) noexcept {
    return static_cast<int>(hash2d(x, y, seed) % 25u) - 12;
}

[[nodiscard]] Rgb grass_top_pixel(int x, int y) noexcept {
    const std::uint32_t h = hash2d(x, y, 11u);
    if (h % 11u == 0u) {
        return Rgb{72, 124, 40};  // dark blade clump
    }
    if (h % 13u == 0u) {
        return Rgb{122, 186, 68};  // sunlit tip
    }
    return shaded(Rgb{96, 160, 54}, speckle(x, y, 11u));
}

[[nodiscard]] Rgb dirt_pixel(int x, int y) noexcept {
    const std::uint32_t h = hash2d(x, y, 22u);
    if (h % 7u == 0u) {
        return Rgb{105, 73, 50};  // dark clod
    }
    if (h % 9u == 0u) {
        return Rgb{160, 122, 88};  // pale grit
    }
    return shaded(Rgb{134, 96, 67}, speckle(x, y, 22u));
}

// One pixel of tile art. (x, y) are tile-local: (0, 0) is the tile's top-left
// art pixel, y grows downwards (matching the atlas image layout).
[[nodiscard]] Rgb tile_pixel(Tile tile, int x, int y) noexcept {
    switch (tile) {
        case Tile::GrassTop:
            return grass_top_pixel(x, y);
        case Tile::GrassSide: {
            // Dirt with a jagged grass strip hanging from the top edge. The
            // strip depth depends only on x so it forms vertical drips.
            const int depth = 3 + static_cast<int>(hash2d(x, 99, 33u) % 3u);  // 3..5
            return (y < depth) ? grass_top_pixel(x, y) : dirt_pixel(x, y);
        }
        case Tile::Dirt:
            return dirt_pixel(x, y);
        case Tile::Stone: {
            const std::uint32_t h = hash2d(x, y, 44u);
            if (h % 8u == 0u) {
                return Rgb{104, 104, 104};
            }
            if (h % 17u == 0u) {
                return Rgb{150, 150, 150};
            }
            return shaded(Rgb{128, 128, 128}, speckle(x, y, 44u));
        }
        case Tile::Sand: {
            const std::uint32_t h = hash2d(x, y, 55u);
            if (h % 9u == 0u) {
                return Rgb{196, 182, 135};
            }
            if (h % 11u == 0u) {
                return Rgb{234, 222, 182};
            }
            return shaded(Rgb{219, 206, 162}, speckle(x, y, 55u) / 2);
        }
        case Tile::Water: {
            // Diagonal wave bands drifting with x.
            const int wave = (y + x / 6) % 5;
            if (wave == 0) {
                return shaded(Rgb{96, 150, 232, 185}, speckle(x, y, 66u) / 2);
            }
            return shaded(Rgb{56, 105, 214, 185}, speckle(x, y, 66u) / 2);
        }
        case Tile::LogSide: {
            if (x % 4 == 0) {
                return shaded(Rgb{82, 63, 38}, speckle(x, y, 77u) / 2);
            }
            if (x % 4 == 2) {
                return shaded(Rgb{122, 100, 62}, speckle(x, y, 77u) / 2);
            }
            return shaded(Rgb{106, 84, 50}, speckle(x, y, 77u) / 2);
        }
        case Tile::LogTop: {
            if (x == 0 || y == 0 || x == kTileSizePx - 1 || y == kTileSizePx - 1) {
                return shaded(Rgb{92, 72, 44}, speckle(x, y, 88u) / 2);  // bark rim
            }
            const int dx = 2 * x - (kTileSizePx - 1);
            const int dy = 2 * y - (kTileSizePx - 1);
            const int ring = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy)
                                 ? (dx < 0 ? -dx : dx)
                                 : (dy < 0 ? -dy : dy);
            const Rgb base = ((ring / 4) % 2 == 0) ? Rgb{177, 148, 90} : Rgb{140, 114, 66};
            return shaded(base, speckle(x, y, 88u) / 2);
        }
        case Tile::Leaves: {
            const std::uint32_t h = hash2d(x, y, 99u);
            if (h % 4u == 3u) {
                return Rgb{0, 0, 0, 0};  // see-through hole between leaves
            }
            if (h % 5u == 0u) {
                return Rgb{34, 74, 26};  // deep shade between leaves
            }
            if (h % 7u == 0u) {
                return Rgb{82, 144, 54};
            }
            return shaded(Rgb{58, 118, 40}, speckle(x, y, 99u));
        }
        case Tile::Planks: {
            const Rgb seam{128, 102, 56};
            const int board = y / 4;
            if (y % 4 == 3) {
                return seam;  // horizontal board gap
            }
            const int joint_x = (board * 7 + 3) % kTileSizePx;
            if (x == joint_x) {
                return seam;  // staggered butt joint
            }
            if (hash2d(x, y, 111u) % 13u == 0u) {
                return shaded(Rgb{150, 120, 70}, speckle(x, y, 111u) / 2);
            }
            return shaded(Rgb{170, 138, 80}, speckle(x, y, 111u) / 2);
        }
        case Tile::Glass: {
            if (x == 0 || y == 0 || x == kTileSizePx - 1 || y == kTileSizePx - 1) {
                return Rgb{168, 204, 212};  // frame
            }
            if (x - y == 2 || x - y == 3) {
                return Rgb{232, 246, 250, 200};  // shine streak
            }
            // Near-clear interior: glass you see through, frame sells it.
            return shaded(Rgb{198, 228, 233, 35}, speckle(x, y, 122u) / 3);
        }
        case Tile::Glowstone: {
            const std::uint32_t h = hash2d(x, y, 133u);
            if (h % 7u == 0u) {
                return Rgb{255, 232, 160};  // hot crystal facet
            }
            if (h % 5u == 0u) {
                return Rgb{196, 128, 44};  // dark crack
            }
            return shaded(Rgb{232, 176, 72}, speckle(x, y, 133u));
        }
        case Tile::Snow: {
            const std::uint32_t h = hash2d(x, y, 144u);
            if (h % 11u == 0u) {
                return Rgb{255, 255, 255};  // sparkle
            }
            if (h % 7u == 0u) {
                return Rgb{214, 228, 240};  // blue-grey shadow patch
            }
            return shaded(Rgb{242, 248, 252}, speckle(x, y, 144u) / 2);
        }
        case Tile::Sandstone: {
            if (y % 4 == 3) {
                return shaded(Rgb{198, 182, 130}, speckle(x, y, 155u) / 3);
            }
            if (hash2d(x, y, 155u) % 13u == 0u) {
                return Rgb{232, 220, 182};
            }
            return shaded(Rgb{221, 206, 162}, speckle(x, y, 155u) / 2);
        }
        case Tile::Brick: {
            const Rgb mortar{186, 172, 164};
            const int course = y / 4;
            if (y % 4 == 3) {
                return mortar;  // mortar bed joint
            }
            const int offset = (course % 2 == 0) ? 0 : 8;
            if ((x + offset) % 8 == 7) {
                return mortar;  // vertical joint, staggered per course
            }
            const std::uint32_t id =
                static_cast<std::uint32_t>((x + offset) / 8 + course * 3);
            switch (id % 3u) {
                case 0:
                    return shaded(Rgb{156, 86, 68}, speckle(x, y, 166u) / 2);
                case 1:
                    return shaded(Rgb{148, 80, 64}, speckle(x, y, 166u) / 2);
                default:
                    return shaded(Rgb{166, 96, 76}, speckle(x, y, 166u) / 2);
            }
        }
        case Tile::Cobblestone: {
            if ((x % 4 == 0) || (y % 4 == 0)) {
                return shaded(Rgb{92, 92, 92}, speckle(x, y, 177u) / 2);
            }
            const std::uint32_t cell = hash2d(x / 4, y / 4, 177u) % 4u;
            const Rgb base = cell == 0u ? Rgb{128, 128, 128}
                                 : cell == 1u ? Rgb{116, 116, 116}
                                 : cell == 2u ? Rgb{142, 142, 142}
                                              : Rgb{106, 106, 106};
            return shaded(base, speckle(x, y, 177u));
        }
        case Tile::Count:
        default:
            return Rgb{255, 0, 255};  // magenta flags "no art" bugs
    }
}

[[nodiscard]] int clamp_int(int value, int lo, int hi) noexcept {
    if (value < lo) {
        return lo;
    }
    if (value > hi) {
        return hi;
    }
    return value;
}

void write_pixel(AtlasPixels& atlas, int px, int py, Rgb color) noexcept {
    const std::size_t offset =
        (static_cast<std::size_t>(py) * static_cast<std::size_t>(atlas.width) +
         static_cast<std::size_t>(px)) *
        4u;
    atlas.rgba[offset] = color.r;
    atlas.rgba[offset + 1] = color.g;
    atlas.rgba[offset + 2] = color.b;
    atlas.rgba[offset + 3] = color.a;
}

}  // namespace

AtlasPixels generate_placeholder_atlas() {
    AtlasPixels atlas;
    atlas.width = kAtlasWidthPx;
    atlas.height = kAtlasHeightPx;
    atlas.rgba.assign(static_cast<std::size_t>(atlas.width) *
                          static_cast<std::size_t>(atlas.height) * 4u,
                      0u);

    const int tile_count = static_cast<int>(Tile::Count);
    for (int cell = 0; cell < kAtlasColumns * kAtlasRows; ++cell) {
        const int col = cell % kAtlasColumns;
        const int row = cell / kAtlasColumns;
        const Tile tile = (cell < tile_count) ? static_cast<Tile>(cell)
                                              : Tile::Count;  // unused: magenta
        for (int py = row * kTileCellPx; py < (row + 1) * kTileCellPx; ++py) {
            // Padding texels stretch the nearest edge art pixel.
            const int local_y =
                clamp_int(py - row * kTileCellPx - kTilePaddingPx, 0, kTileSizePx - 1);
            for (int px = col * kTileCellPx; px < (col + 1) * kTileCellPx; ++px) {
                const int local_x = clamp_int(px - col * kTileCellPx - kTilePaddingPx, 0,
                                              kTileSizePx - 1);
                write_pixel(atlas, px, py, tile_pixel(tile, local_x, local_y));
            }
        }
    }
    return atlas;
}

AtlasPixels generate_crack_strip() {
    constexpr int kStages = 10;  // keep in sync with MiningTracker
    constexpr int kTile = 16;
    AtlasPixels out;
    out.width = kStages * kTile;
    out.height = kTile;
    out.rgba.assign(static_cast<std::size_t>(out.width * out.height * 4), 0);

    for (int stage = 0; stage < kStages; ++stage) {
        const float threshold = static_cast<float>(stage + 1) / 9.0f * 1.05f;
        for (int py = 0; py < kTile; ++py) {
            for (int px = 0; px < kTile; ++px) {
                const float dx = static_cast<float>(px) - 7.5f;
                const float dy = static_cast<float>(py) - 7.5f;
                const float dist = std::sqrt(dx * dx + dy * dy) / 8.0f;
                const float angle = std::atan2(dy, dx);
                const float branch =
                    0.75f + 0.25f * std::sin(angle * 5.0f + 1.3f);
                const float jitter = static_cast<float>(hash2d(px, py, 991u) % 1000u) /
                                     1000.0f;
                const float birth = dist * branch + (jitter - 0.5f) * 0.35f;
                if (birth >= threshold) {
                    continue;
                }
                const std::size_t idx = static_cast<std::size_t>(
                    (py * out.width + stage * kTile + px) * 4);
                out.rgba[idx + 0] = 25;
                out.rgba[idx + 1] = 25;
                out.rgba[idx + 2] = 25;
                out.rgba[idx + 3] = 215;
            }
        }
    }
    return out;
}

}  // namespace cubestead::game
