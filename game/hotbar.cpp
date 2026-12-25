#include "hotbar.hpp"

namespace cubestead::game {

Hotbar::Hotbar() : slots_(default_hotbar_slots()) {}

void Hotbar::set_slot(std::size_t index, BlockType block) noexcept {
    if (index >= kHotbarSlotCount || block == BlockType::Air ||
        block == BlockType::Count) {
        return;
    }
    slots_[index] = block;
}

void Hotbar::set_slots(
    const std::array<BlockType, kHotbarSlotCount>& slots) noexcept {
    for (std::size_t i = 0; i < kHotbarSlotCount; ++i) {
        set_slot(i, slots[i]);
    }
}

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
