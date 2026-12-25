#pragma once

// The 9-slot block hotbar (PRD P0): slot 1..9 by number keys, cycled with
// the mouse wheel. Defaults hold the nine placeable block types.

#include <array>
#include <cstddef>

#include "block.hpp"

namespace cubestead::game {

inline constexpr std::size_t kHotbarSlotCount = 9;

// Factory contents of a fresh hotbar (also the inventory picker's block
// list, and the default slots in a save).
[[nodiscard]] constexpr std::array<BlockType, kHotbarSlotCount>
default_hotbar_slots() noexcept {
    return std::array<BlockType, kHotbarSlotCount>{
        BlockType::Grass, BlockType::Dirt,  BlockType::Stone,
        BlockType::Sand,  BlockType::Planks, BlockType::Log,
        BlockType::Leaves, BlockType::Glass, BlockType::Glowstone};
}

class Hotbar {
public:
    Hotbar();

    [[nodiscard]] std::size_t selected_index() const noexcept { return selected_; }
    [[nodiscard]] BlockType selected_block() const noexcept {
        return slots_[selected_];
    }
    [[nodiscard]] BlockType block_at(std::size_t index) const noexcept {
        return slots_[index];
    }

    // Selects a slot by index. Out-of-range indices are ignored.
    void select(std::size_t index) noexcept;

    // Moves the selection by `delta` slots (any integer), wrapping around.
    void select_relative(int delta) noexcept;

    // Assigns `block` to a slot (inventory picker). Out-of-range indices
    // and Air/Count are ignored; duplicates across slots are allowed.
    void set_slot(std::size_t index, BlockType block) noexcept;

    // Replaces all slots (save loading), applying set_slot's validation
    // per slot (invalid entries keep the current block).
    void set_slots(const std::array<BlockType, kHotbarSlotCount>& slots) noexcept;

    [[nodiscard]] const std::array<BlockType, kHotbarSlotCount>& slots()
        const noexcept {
        return slots_;
    }

private:
    std::array<BlockType, kHotbarSlotCount> slots_{};
    std::size_t selected_ = 0;
};

}  // namespace cubestead::game
