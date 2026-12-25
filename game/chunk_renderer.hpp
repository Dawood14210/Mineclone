#pragma once

// GPU side of one chunk: uploads the mesher's plain vertex data to raylib
// meshes plus the shared atlas texture, and draws them.
//
// Main thread only: the constructor calls UploadMesh/LoadTexture and the
// destructor calls UnloadMesh/UnloadTexture/UnloadMaterial, all of which
// raylib requires on the thread that owns the GL context. Workers (M2+)
// will hand snapshots to build_chunk_mesh off-thread and queue the results
// here for upload on the main thread.
//
// This header is only compiled into the graphical app
// (CUBESTEAD_BUILD_APP=ON); the pure game library stays raylib-free so its
// tests run headlessly.

#include <cstddef>
#include <vector>

#include <raylib.h>

#include "chunk.hpp"

namespace cubestead::game {

class ChunkRenderer {
public:
    explicit ChunkRenderer(const Chunk& chunk);
    ~ChunkRenderer();

    ChunkRenderer(const ChunkRenderer&) = delete;
    ChunkRenderer& operator=(const ChunkRenderer&) = delete;
    ChunkRenderer(ChunkRenderer&&) = delete;
    ChunkRenderer& operator=(ChunkRenderer&&) = delete;

    // Draws every sub-mesh with the atlas material. Vertices are already in
    // world space, so the transform is identity. Call between
    // BeginMode3D/EndMode3D.
    void draw() const;

    [[nodiscard]] std::size_t submesh_count() const noexcept { return meshes_.size(); }
    [[nodiscard]] std::size_t face_count() const noexcept { return face_count_; }
    [[nodiscard]] std::size_t vertex_count() const noexcept { return vertex_count_; }

private:
    Texture2D texture_{};
    Material material_{};
    std::vector<Mesh> meshes_;
    std::size_t face_count_ = 0;
    std::size_t vertex_count_ = 0;
};

}  // namespace cubestead::game
