#pragma once

// The 9-slot block hotbar (PRD P0): slot 1..9 by number keys, cycled with
// the mouse wheel. Defaults hold the nine placeable block types.

#include <array>
#include <cstddef>

#include "block.hpp"

namespace cubestead::game {

inline constexpr std::size_t kHotbarSlotCount = 9;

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

private:
    std::array<BlockType, kHotbarSlotCount> slots_{};
    std::size_t selected_ = 0;
};

}  // namespace cubestead::game
