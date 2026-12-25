#pragma once

// Turns one chunk of blocks into draw-ready triangle data (face culling).
//
// This is pure logic: it reads a Chunk and fills plain vectors. It never
// touches raylib or the GPU, so it is safe to run on a worker thread later
// (M2) provided the caller hands it a snapshot copy of the chunk, and it is
// unit-testable headlessly today. Uploading to the GPU happens on the main
// thread only (see chunk_renderer.cpp in the app build).
//
// raylib mesh indices are 16-bit (unsigned short), so a single GPU mesh may
// address at most 65,536 vertices. A chunk is therefore emitted as one or
// more sub-meshes, split on face boundaries so no quad ever straddles two
// sub-meshes. Each face is its own 4 vertices (no sharing between faces),
// which keeps splitting trivial: 4 vertices and 6 indices per face.
//
// M6 lighting, baked into per-vertex colours (the renderer's default
// material multiplies texture by vertex colour): a per-face brightness by
// direction (top brightest, bottom darkest) times a 4-level ambient
// occlusion term from the blocks crowding each face corner. Faces whose
// block is transparent (water, glass, fancy leaves) are emitted into
// `transparent_submeshes` for the renderer's blended second pass; the
// classic same-type culling rule keeps their counts bounded. Block light
// (P2) is folded in the same way: both channels flood-fill over the
// snapshot (see lighting.hpp) and the stronger one at each face's
// neighbour cell scales the baked brightness via a curve that keeps
// fully sky-lit surfaces unchanged.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "block.hpp"
#include "chunk.hpp"
#include "chunk_snapshot.hpp"

namespace cubestead::game {

// Hard ceiling from raylib's 16-bit indices: vertex indices 0..65535.
inline constexpr std::size_t kMaxSubmeshVertices = 65536;

struct SubMeshData {
    std::vector<float> positions;   // 3 per vertex (world space)
    std::vector<float> normals;     // 3 per vertex (flat face normal)
    std::vector<float> texcoords;   // 2 per vertex (atlas UV)
    std::vector<std::uint8_t> colors;    // 4 per vertex RGBA (shading x AO;
                                         // renderer uploads as Mesh.colors)
    std::vector<std::uint16_t> indices;  // 6 per face, local to this sub-mesh

    [[nodiscard]] std::size_t vertex_count() const noexcept {
        return positions.size() / 3u;
    }
    [[nodiscard]] std::size_t face_count() const noexcept {
        return indices.size() / 6u;
    }
};

struct ChunkMeshData {
    std::vector<SubMeshData> submeshes;             // opaque blocks
    std::vector<SubMeshData> transparent_submeshes;  // water/glass/leaves

    [[nodiscard]] std::size_t total_vertex_count() const noexcept {
        return count_vertices(submeshes) + count_vertices(transparent_submeshes);
    }

    [[nodiscard]] std::size_t total_face_count() const noexcept {
        return count_faces(submeshes) + count_faces(transparent_submeshes);
    }

private:
    [[nodiscard]] static std::size_t count_vertices(
        const std::vector<SubMeshData>& groups) noexcept {
        std::size_t total = 0;
        for (const SubMeshData& submesh : groups) {
            total += submesh.vertex_count();
        }
        return total;
    }

    [[nodiscard]] static std::size_t count_faces(
        const std::vector<SubMeshData>& groups) noexcept {
        std::size_t total = 0;
        for (const SubMeshData& submesh : groups) {
            total += submesh.face_count();
        }
        return total;
    }
};

struct MesherOptions {
    // Split sub-meshes before exceeding this many vertices. Values below 4
    // are clamped to 4 (one face), values above kMaxSubmeshVertices are
    // clamped down, and the effective limit is rounded down to a multiple
    // of 4 (one face is 4 vertices).
    std::size_t max_vertices_per_submesh = kMaxSubmeshVertices;
};

// Should the face of `block` towards a neighbouring `neighbor` block be
// drawn? Rules:
//   * air blocks have no faces;
//   * a face against an opaque neighbour is hidden (face culling);
//   * a face against air is drawn;
//   * a face between two transparent blocks of the same type (water-water,
//     glass-glass) is hidden, otherwise it is drawn (e.g. stone next to
//     water keeps its face).
[[nodiscard]] bool face_visible(BlockType block, BlockType neighbor) noexcept;

// Builds the face-culled mesh for the centre chunk of `snapshot`. Border
// faces are culled against the snapshot's halo blocks, so streaming worlds
// mesh seamlessly across chunk borders. This is the worker-thread entry
// point: the snapshot is an owned copy, safe to hand to any thread.
[[nodiscard]] ChunkMeshData build_chunk_mesh(const ChunkSnapshot& snapshot,
                                             const MesherOptions& options = {});

// Builds the mesh for a lone chunk (halo reads as Air, so border faces are
// drawn). Kept for the M1 demo chunk and tests.
[[nodiscard]] ChunkMeshData build_chunk_mesh(const Chunk& chunk,
                                             const MesherOptions& options = {});

}  // namespace cubestead::game
