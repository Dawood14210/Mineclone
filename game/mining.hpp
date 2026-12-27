#pragma once

// Hold-to-mine tracking (P2 extra): accumulates break progress while the
// break button is held on one targeted cell, reporting the frame the
// block should break. Soft blocks (leaves) break instantly; hard ones
// (stone) take a fraction of a second, with crack stages (see
// atlas.hpp's generate_crack_strip) driving the overlay + tick sounds
// in the app. Pure state machine — the app supplies the raycast target
// and the held flag each frame.

#include <cstdint>

#include "block.hpp"

namespace cubestead::game {

// One raycast cell being mined (world coords + the type actually there,
// so a block swap mid-hold restarts progress).
struct MineTarget {
    int x = 0;
    int y = 0;
    int z = 0;
    BlockType type = BlockType::Air;
    bool valid = false;

    [[nodiscard]] bool same_cell(const MineTarget& other) const noexcept {
        return valid && other.valid && x == other.x && y == other.y &&
               z == other.z && type == other.type;
    }
};

class MiningTracker {
public:
    static constexpr int kCrackStageCount = 10;  // keep in sync with atlas strip

    // Seconds of holding needed to break `type` (0 = instant).
    [[nodiscard]] static constexpr float break_seconds(BlockType type) noexcept {
        switch (type) {
            case BlockType::Leaves:
                return 0.08f;
            case BlockType::Glass:
                return 0.15f;
            case BlockType::Snow:
                return 0.15f;
            case BlockType::Grass:
            case BlockType::Dirt:
            case BlockType::Sand:
                return 0.25f;
            case BlockType::Sandstone:
                return 0.35f;
            case BlockType::Cobblestone:
                return 0.55f;
            case BlockType::Brick:
                return 0.6f;
            case BlockType::Planks:
            case BlockType::Log:
                return 0.45f;
            case BlockType::Glowstone:
                return 0.5f;
            case BlockType::Stone:
                return 0.6f;
            case BlockType::Air:
            case BlockType::Water:
            case BlockType::Count:
                return 0.0f;
        }
        return 0.0f;
    }

    // Advances one frame. Returns true exactly on the frame the held
    // block finishes breaking (instant types: the first held frame).
    // Releasing, losing the target, or changing cell/type resets progress.
    bool update(float dt, bool held, const MineTarget& target) noexcept;

    // 0..1 mining progress (0 when idle or on instant blocks).
    [[nodiscard]] float progress() const noexcept;
    // -1 = no overlay; otherwise 0..kCrackStageCount-1.
    [[nodiscard]] int crack_stage() const noexcept;

    void reset() noexcept {
        current_ = MineTarget{};
        progress_seconds_ = 0.0f;
        needed_seconds_ = 0.0f;
    }

private:
    MineTarget current_{};
    float progress_seconds_ = 0.0f;
    float needed_seconds_ = 0.0f;
};

}  // namespace cubestead::game
