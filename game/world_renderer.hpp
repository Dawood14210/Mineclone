#pragma once

// GPU side of the streamed world: owns the shared atlas texture/material
// plus one set of raylib meshes per uploaded chunk (opaque pass), and
// draws only the chunks inside the view frustum. Transparent geometry
// stays on the CPU (per-chunk SubMeshData copies) because it is drawn
// per-face sorted back-to-front each frame as one immediate-mode batch
// (see sort_transparent_faces).
//
// Main thread only: upload_chunk calls UploadMesh and remove_chunk calls
// UnloadMesh, which raylib requires on the thread owning the GL context.
// Workers produce plain ChunkMeshData; results are queued to this class by
// the streamer and uploaded here.
//
// This header is only compiled into the graphical app
// (CUBESTEAD_BUILD_APP=ON); the pure game library stays raylib-free so its
// tests run headlessly.

#include <cstddef>
#include <unordered_map>
#include <vector>

#include <raylib.h>

#include "chunk.hpp"
#include "chunk_mesher.hpp"
#include "frustum.hpp"
#include "vec3.hpp"
#include "world.hpp"  // ChunkCoordHash

namespace cubestead::game {

class WorldRenderer {
public:
    WorldRenderer();
    ~WorldRenderer();

    WorldRenderer(const WorldRenderer&) = delete;
    WorldRenderer& operator=(const WorldRenderer&) = delete;
    WorldRenderer(WorldRenderer&&) = delete;
    WorldRenderer& operator=(WorldRenderer&&) = delete;

    // Uploads (or replaces) the GPU meshes for one chunk. `data` is taken
    // by value and consumed. Main thread only.
    void upload_chunk(ChunkCoord coord, ChunkMeshData&& data);

    // Frees a chunk's GPU meshes. Returns false when the chunk was not
    // uploaded. Main thread only.
    bool remove_chunk(ChunkCoord coord);

    // Draws every uploaded chunk whose bounds intersect `frustum`.
    // Vertices are already in world space, so the transform is identity.
    // Call between BeginMode3D/EndMode3D. Opaque meshes draw first;
    // transparent faces (water/glass/leaves) draw second, blended and
    // sorted per-face back-to-front along `camera_forward` (unit).
    void draw(const engine::Frustum& frustum, engine::Vec3 camera_position,
              engine::Vec3 camera_forward) const;

    [[nodiscard]] bool has_chunk(ChunkCoord coord) const {
        return chunks_.find(coord) != chunks_.end();
    }
    [[nodiscard]] std::size_t chunk_count() const noexcept { return chunks_.size(); }
    // Atlas texture id for immediate-mode draws (held-block viewmodel).
    [[nodiscard]] unsigned int texture_id() const noexcept {
        return texture_.id;
    }
    [[nodiscard]] std::size_t total_faces() const noexcept { return total_faces_; }
    // Sets the material diffuse tint multiplied into every fragment
    // (day/night cycle). White (the default) leaves colours untouched.
    void set_tint(Color tint) {
        material_.maps[MATERIAL_MAP_DIFFUSE].color = tint;
    }

    // Chunks drawn by the most recent draw() call (for HUD diagnostics).
    [[nodiscard]] std::size_t last_drawn_count() const noexcept {
        return drawn_last_frame_;
    }

private:
    struct GpuChunk {
        std::vector<Mesh> meshes;  // opaque pass (GPU resident)
        // Transparent pass: CPU copies retained for the per-face sorted
        // immediate-mode draw (no GPU mesh is built for these).
        std::vector<SubMeshData> transparent_data;
        std::size_t face_count = 0;  // opaque + transparent (HUD total)
        engine::Vec3 bounds_min{};
        engine::Vec3 bounds_max{};
    };

    Texture2D texture_{};
    Material material_{};
    std::unordered_map<ChunkCoord, GpuChunk, ChunkCoordHash> chunks_;
    std::size_t total_faces_ = 0;
    mutable std::size_t drawn_last_frame_ = 0;
};

}  // namespace cubestead::game
