#pragma once

// Block types and their static properties.
//
// One byte per block in a chunk (see chunk.hpp), so the numeric values here
// are part of the on-disk... in-memory layout: don't reorder casually. The
// set is exactly the PRD v1 block set.

#include <cstdint>

namespace cubestead::game {

enum class BlockType : std::uint8_t {
    Air = 0,
    Grass,
    Dirt,
    Stone,
    Sand,
    Water,
    Log,
    Leaves,
    Planks,
    Glass,
    Glowstone,  // P2: light emitter (appended; older values unchanged)
    Snow,       // P2 biomes: cold lands and high peaks (appended)
    Sandstone,  // P2 biomes: under sand and desert crusts (appended)
    Brick,      // P2: building block (appended)
    Cobblestone,// P2: building block (appended)
    Count,      // sentinel: number of block types (never stored in a chunk)
};

// The six faces of a block. North/South/East/West follow the usual voxel
// convention with raylib's right-handed, +Y-up world:
//   North = -Z, South = +Z, East = +X, West = -X.
enum class Face : std::uint8_t { Top, Bottom, North, South, East, West };

struct BlockProps {
    bool opaque = false;  // fully hides neighbouring faces (face culling)
    bool solid = false;   // collides with the player (used from M3 onwards)
    const char* name = "air";
    std::uint8_t light_emission = 0;  // block-light source strength 0..15
};

[[nodiscard]] constexpr BlockProps block_props(BlockType block) noexcept {
    switch (block) {
        case BlockType::Grass:
            return BlockProps{true, true, "grass"};
        case BlockType::Dirt:
            return BlockProps{true, true, "dirt"};
        case BlockType::Stone:
            return BlockProps{true, true, "stone"};
        case BlockType::Sand:
            return BlockProps{true, true, "sand"};
        case BlockType::Water:
            // Transparent and non-solid. Rendered fully opaque for now; real
            // transparency (alpha + a second pass) arrives with P1/M6.
            return BlockProps{false, false, "water"};
        case BlockType::Log:
            return BlockProps{true, true, "log"};
        case BlockType::Leaves:
            // Transparent for face culling (M6 "fancy" leaves: the atlas
            // tile has see-through holes, and same-type culling keeps the
            // face count sane). Solid for collision.
            return BlockProps{false, true, "leaves"};
        case BlockType::Planks:
            return BlockProps{true, true, "planks"};
        case BlockType::Glass:
            // Transparent for face culling, but solid for collision.
            return BlockProps{false, true, "glass"};
        case BlockType::Glowstone:
            // Opaque light source: full block-light emission (15).
            return BlockProps{true, true, "glowstone", 15};
        case BlockType::Snow:
            return BlockProps{true, true, "snow"};
        case BlockType::Sandstone:
            return BlockProps{true, true, "sandstone"};
        case BlockType::Brick:
            return BlockProps{true, true, "brick"};
        case BlockType::Cobblestone:
            return BlockProps{true, true, "cobblestone"};
        case BlockType::Air:
        case BlockType::Count:
        default:
            return BlockProps{false, false, "air"};
    }
}

[[nodiscard]] constexpr bool is_opaque(BlockType block) noexcept {
    return block_props(block).opaque;
}

[[nodiscard]] constexpr bool is_solid(BlockType block) noexcept {
    return block_props(block).solid;
}

[[nodiscard]] constexpr const char* block_name(BlockType block) noexcept {
    return block_props(block).name;
}

// Light lost when propagation *enters* a cell of this type (see
// lighting.cpp). Opaque cells are never entered; their cost is moot.
[[nodiscard]] constexpr int block_light_cost(BlockType block) noexcept {
    switch (block) {
        case BlockType::Water:
        case BlockType::Leaves:
            return 2;
        default:
            return 1;
    }
}

// Does swapping `before` -> `after` change how light flows here (so
// neighbouring chunk meshes must remesh too)? True when opacity,
// emission, or attenuation cost changes.
[[nodiscard]] constexpr bool block_change_affects_light(
    BlockType before, BlockType after) noexcept {
    const BlockProps a = block_props(before);
    const BlockProps b = block_props(after);
    return a.opaque != b.opaque || a.light_emission != b.light_emission ||
           block_light_cost(before) != block_light_cost(after);
}

}  // namespace cubestead::game
