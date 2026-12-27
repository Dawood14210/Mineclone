#pragma once

// The block texture atlas definition and its procedural placeholder art.
//
// Layout: a 4 x 4 grid of cells. Each cell is kTileCellPx square: the actual
// 16 x 16 tile art sits in the middle with kTilePaddingPx of padding around
// it, filled by stretching the tile's edge pixels. The padding exists so
// mipmapped/trilinear filtering at a distance blends a tile with copies of
// itself instead of bleeding into neighbouring tiles.
//
// Temporary art: pixels are generated procedurally at runtime (no files),
// one solid-ish colour pattern per tile. Real PNG art replaces this in P1;
// the tile grid and UV mapping stay the same.
//
// Texture-space convention (verified against raylib 6.0): raylib uploads
// image data without flipping, so v = 0 is the FIRST row of image data (the
// top row of the atlas as we generate it) and v grows downwards through the
// image. UvRect::v0 is therefore a tile's top edge (smaller v) and v1 its
// bottom edge (larger v).

#include <cstdint>
#include <vector>

#include "block.hpp"

namespace cubestead::game {

enum class Tile : std::uint8_t {
    GrassTop = 0,
    GrassSide,
    Dirt,
    Stone,
    Sand,
    Water,
    LogSide,
    LogTop,
    Leaves,
    Planks,
    Glass,
    Glowstone,
    Snow,
    Sandstone,
    Brick,
    Cobblestone,
    Count,  // sentinel (all 16 tiles of the 4x4 grid are now used)
};

inline constexpr int kTileSizePx = 16;
inline constexpr int kTilePaddingPx = 8;
inline constexpr int kTileCellPx = kTileSizePx + 2 * kTilePaddingPx;  // 32
inline constexpr int kAtlasColumns = 4;
inline constexpr int kAtlasRows = 4;
inline constexpr int kAtlasWidthPx = kAtlasColumns * kTileCellPx;   // 128
inline constexpr int kAtlasHeightPx = kAtlasRows * kTileCellPx;     // 128

struct UvRect {
    float u0 = 0.0f;
    float v0 = 0.0f;  // tile top edge (smaller v, see header comment)
    float u1 = 0.0f;
    float v1 = 0.0f;  // tile bottom edge (larger v)
};

// UV rectangle of a tile's 16 x 16 art area (padding excluded).
[[nodiscard]] constexpr UvRect tile_uv_rect(Tile tile) noexcept {
    const int index = static_cast<int>(tile);
    const int col = index % kAtlasColumns;
    const int row = index / kAtlasColumns;
    const float w = static_cast<float>(kAtlasWidthPx);
    const float h = static_cast<float>(kAtlasHeightPx);
    const float cell_u = static_cast<float>(col * kTileCellPx + kTilePaddingPx);
    const float cell_v = static_cast<float>(row * kTileCellPx + kTilePaddingPx);
    const float tile_px = static_cast<float>(kTileSizePx);
    return UvRect{cell_u / w, cell_v / h, (cell_u + tile_px) / w,
                  (cell_v + tile_px) / h};
}

// Which tile a block face uses. Air has no tile (the mesher never asks);
// GrassTop is returned as a harmless placeholder in that case.
[[nodiscard]] constexpr Tile tile_for_face(BlockType block, Face face) noexcept {
    switch (block) {
        case BlockType::Grass:
            if (face == Face::Top) {
                return Tile::GrassTop;
            }
            if (face == Face::Bottom) {
                return Tile::Dirt;
            }
            return Tile::GrassSide;
        case BlockType::Dirt:
            return Tile::Dirt;
        case BlockType::Stone:
            return Tile::Stone;
        case BlockType::Sand:
            return Tile::Sand;
        case BlockType::Water:
            return Tile::Water;
        case BlockType::Log:
            return (face == Face::Top || face == Face::Bottom) ? Tile::LogTop
                                                                : Tile::LogSide;
        case BlockType::Leaves:
            return Tile::Leaves;
        case BlockType::Planks:
            return Tile::Planks;
        case BlockType::Glass:
            return Tile::Glass;
        case BlockType::Glowstone:
            return Tile::Glowstone;
        case BlockType::Snow:
            return Tile::Snow;
        case BlockType::Sandstone:
            return Tile::Sandstone;
        case BlockType::Brick:
            return Tile::Brick;
        case BlockType::Cobblestone:
            return Tile::Cobblestone;
        case BlockType::Air:
        case BlockType::Count:
        default:
            return Tile::GrassTop;
    }
}

struct AtlasPixels {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;  // row-major, top row first, 4 bytes/pixel
};

// Generates the placeholder atlas. Deterministic: the same input (there is
// none) always produces byte-identical pixels. Most tiles are fully
// opaque; three use alpha for the M6 transparent pass: water (~73%),
// glass (opaque frame, near-clear interior), and leaves (fully
// transparent holes punched through the speckle).
[[nodiscard]] AtlasPixels generate_placeholder_atlas();

// Mining crack strip (P2 extra): 10 stages side by side (160x16), each a
// 16x16 radial crackle growing from the centre. Dark pixels at alpha 215
// on transparency elsewhere; stage k's cracks are a superset of stage
// k-1's. Used by the hold-to-mine overlay in the app.
[[nodiscard]] AtlasPixels generate_crack_strip();

}  // namespace cubestead::game
