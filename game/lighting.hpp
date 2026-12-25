#pragma once

// Two-channel voxel lighting over a chunk snapshot (P2 block light):
//   * sky light (0..15): seeded at 15 in columns open to the sky,
//     attenuated by water/leaves on the way down, then flood-filled.
//   * block light (0..15): seeded by light-emitting blocks (glowstone),
//     flood-filled with the same attenuation.
// Opaque blocks carry no light and stop propagation; entering water or
// leaves costs 2, everything else costs 1. The mesher samples the max
// of the two channels at each face's neighbour cell and folds the
// result into vertex colours; the day/night tint then grades the sky
// component at render time (v1 simplification: block light inside an
// otherwise sky-lit area still gets the global tint, so its clearest
// wins are indoors/underground where sky light is low).

#include <array>
#include <cstdint>

#include "block.hpp"
#include "chunk_snapshot.hpp"

namespace cubestead::game {

inline constexpr std::uint8_t kMaxLight = 15;

struct ChunkLighting {
    std::array<std::uint8_t, kSnapshotVolume> sky{};
    std::array<std::uint8_t, kSnapshotVolume> block{};

    // Padded-space accessors (same indexing as ChunkSnapshot). Out of
    // range: sky reads 15 above the chunk (open sky) and 0 elsewhere;
    // block reads 0 (above-range reads clamp to the top layer instead,
    // so a glowstone just under the ceiling still lights the top face).
    [[nodiscard]] std::uint8_t sky_at_padded(int px, int py, int pz) const noexcept;
    [[nodiscard]] std::uint8_t block_at_padded(int px, int py,
                                               int pz) const noexcept;

    // World-space sampling for the mesher (neighbour cell of a face).
    [[nodiscard]] std::uint8_t sky_at_world(const ChunkSnapshot& snapshot,
                                            int world_x, int world_y,
                                            int world_z) const noexcept;
    [[nodiscard]] std::uint8_t block_at_world(const ChunkSnapshot& snapshot,
                                              int world_x, int world_y,
                                              int world_z) const noexcept;
};

// Computes both light channels for every cell of `snapshot` (centre +
// halo), so border faces sample correct light across chunk seams.
[[nodiscard]] ChunkLighting compute_lighting(const ChunkSnapshot& snapshot);

}  // namespace cubestead::game
