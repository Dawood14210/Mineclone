#include "chunk_mesher.hpp"

#include <utility>

#include "atlas.hpp"

namespace cubestead::game {
namespace {

// One face of the unit cube as 4 corners. Corners are ordered so that the
// triangles (0,1,2) and (0,2,3) wind counter-clockwise when seen from
// outside the block (OpenGL/raylib front faces), which the tests verify by
// recomputing the geometric normal from the winding.
//
// UVs are in "art space" per tile: u grows left-to-right across the tile as
// seen from outside the block, v grows from the tile's top edge (0) to its
// bottom edge (1). The atlas maps that into raylib texture space (see
// atlas.hpp for why v=0 is the tile top there). On side faces the bottom
// corners therefore carry v=1. Side-face U directions are chosen so art is
// never mirrored when viewed from outside; top/bottom orientation follows
// u = +X, v = +Z (irrelevant for the current top/bottom tiles).
struct FaceDef {
    Face face;
    int dx;
    int dy;
    int dz;
    float normal[3];
    float corners[4][3];
    float uv[4][2];
};

constexpr FaceDef kFaceDefs[] = {
    // Top (+Y)
    {Face::Top, 0, 1, 0, {0.0f, 1.0f, 0.0f},
     {{0.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
     {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}}},
    // Bottom (-Y)
    {Face::Bottom, 0, -1, 0, {0.0f, -1.0f, 0.0f},
     {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}},
     {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}},
    // North (-Z)
    {Face::North, 0, 0, -1, {0.0f, 0.0f, -1.0f},
     {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}},
     {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}}},
    // South (+Z)
    {Face::South, 0, 0, 1, {0.0f, 0.0f, 1.0f},
     {{0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 1.0f}},
     {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}}},
    // East (+X)
    {Face::East, 1, 0, 0, {1.0f, 0.0f, 0.0f},
     {{1.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f}},
     {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}}},
    // West (-X)
    {Face::West, -1, 0, 0, {-1.0f, 0.0f, 0.0f},
     {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}},
     {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}}},
};

[[nodiscard]] std::size_t sanitized_vertex_limit(std::size_t requested) noexcept {
    if (requested < 4u) {
        return 4u;
    }
    if (requested > kMaxSubmeshVertices) {
        requested = kMaxSubmeshVertices;
    }
    const std::size_t rounded = requested - (requested % 4u);
    return rounded == 0u ? 4u : rounded;
}

void append_face(SubMeshData& submesh, const FaceDef& def, const UvRect& rect,
                 float origin_x, float origin_y, float origin_z) {
    const std::uint16_t base = static_cast<std::uint16_t>(submesh.vertex_count());
    for (int i = 0; i < 4; ++i) {
        submesh.positions.push_back(origin_x + def.corners[i][0]);
        submesh.positions.push_back(origin_y + def.corners[i][1]);
        submesh.positions.push_back(origin_z + def.corners[i][2]);
        submesh.normals.push_back(def.normal[0]);
        submesh.normals.push_back(def.normal[1]);
        submesh.normals.push_back(def.normal[2]);
        submesh.texcoords.push_back(rect.u0 + def.uv[i][0] * (rect.u1 - rect.u0));
        submesh.texcoords.push_back(rect.v0 + def.uv[i][1] * (rect.v1 - rect.v0));
    }
    const std::uint16_t indices[6] = {base,
                                      static_cast<std::uint16_t>(base + 1u),
                                      static_cast<std::uint16_t>(base + 2u),
                                      base,
                                      static_cast<std::uint16_t>(base + 2u),
                                      static_cast<std::uint16_t>(base + 3u)};
    submesh.indices.insert(submesh.indices.end(), indices, indices + 6);
}

}  // namespace

bool face_visible(BlockType block, BlockType neighbor) noexcept {
    if (block == BlockType::Air) {
        return false;
    }
    if (is_opaque(neighbor)) {
        return false;
    }
    if (neighbor == BlockType::Air) {
        return true;
    }
    return neighbor != block;
}

ChunkMeshData build_chunk_mesh(const ChunkSnapshot& snapshot,
                               const MesherOptions& options) {
    const std::size_t limit = sanitized_vertex_limit(options.max_vertices_per_submesh);

    ChunkMeshData result;
    SubMeshData current;

    const int origin_x = chunk_origin_coord(snapshot.center.x);
    const int origin_z = chunk_origin_coord(snapshot.center.z);

    for (int y = 0; y < kChunkHeight; ++y) {
        for (int z = 0; z < kChunkDepth; ++z) {
            for (int x = 0; x < kChunkWidth; ++x) {
                const int world_x = origin_x + x;
                const int world_z = origin_z + z;
                const BlockType block =
                    snapshot.block_at_world(world_x, y, world_z);
                if (block == BlockType::Air) {
                    continue;
                }
                for (const FaceDef& def : kFaceDefs) {
                    const BlockType neighbor = snapshot.block_at_world(
                        world_x + def.dx, y + def.dy, world_z + def.dz);
                    if (!face_visible(block, neighbor)) {
                        continue;
                    }
                    if (current.vertex_count() + 4u > limit) {
                        result.submeshes.push_back(std::move(current));
                        current = SubMeshData{};
                    }
                    const UvRect rect =
                        tile_uv_rect(tile_for_face(block, def.face));
                    append_face(current, def, rect,
                                origin_x + static_cast<float>(x),
                                static_cast<float>(y),
                                origin_z + static_cast<float>(z));
                }
            }
        }
    }

    if (!current.indices.empty()) {
        result.submeshes.push_back(std::move(current));
    }
    return result;
}

ChunkMeshData build_chunk_mesh(const Chunk& chunk, const MesherOptions& options) {
    return build_chunk_mesh(make_snapshot_from_chunk(chunk), options);
}

}  // namespace cubestead::game
