#pragma once

// Per-face back-to-front ordering for the transparent pass (P2).
//
// Chunk-granular sorting (the previous behaviour) mis-blends whenever
// transparent faces from different depths share the screen: looking
// through a water surface at leaves behind glass, say. Sorting every
// quad individually by its view depth — the projection of its centre
// onto the camera forward axis — and drawing far-to-near makes the
// painter's algorithm correct per face (within the usual caveat that
// intersecting transparent faces can never be perfectly ordered).
//
// Pure logic over plain SubMeshData: the renderer keeps each chunk's
// transparent submeshes on the CPU and submits the sorted faces as one
// immediate-mode batch (see world_renderer.cpp).

#include <cstddef>
#include <span>
#include <vector>

#include "chunk_mesher.hpp"
#include "vec3.hpp"

namespace cubestead::game {

struct TransparentFace {
    const SubMeshData* submesh = nullptr;
    std::size_t face_index = 0;   // quad index within `submesh`
    float view_depth = 0.0f;      // dot(centre - eye, forward); larger = farther
};

// Collects every face of every given submesh (nullptrs skipped) and
// returns them far-to-near along `forward` (assumed unit length).
// Stable: equal-depth faces keep their input order.
[[nodiscard]] std::vector<TransparentFace> sort_transparent_faces(
    std::span<const SubMeshData* const> submeshes, engine::Vec3 eye,
    engine::Vec3 forward);

}  // namespace cubestead::game
