#include "hotbar.hpp"

namespace cubestead::game {

Hotbar::Hotbar()
    : slots_{BlockType::Grass, BlockType::Dirt,  BlockType::Stone,
             BlockType::Sand,  BlockType::Planks, BlockType::Log,
             BlockType::Leaves, BlockType::Glass, BlockType::Water} {}

void Hotbar::select(std::size_t index) noexcept {
    if (index < kHotbarSlotCount) {
        selected_ = index;
    }
}

void Hotbar::select_relative(int delta) noexcept {
    const int count = static_cast<int>(kHotbarSlotCount);
    int next = static_cast<int>(selected_) + delta;
    next %= count;
    if (next < 0) {
        next += count;
    }
    selected_ = static_cast<std::size_t>(next);
}

}  // namespace cubestead::game
