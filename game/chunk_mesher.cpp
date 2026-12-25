#include "chunk_mesher.hpp"

#include <utility>

#include "atlas.hpp"
#include "lighting.hpp"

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

// Per-direction brightness (Minecraft-like): sky-facing brightest, floor
// darkest. Multiplied by the per-vertex AO term below.
[[nodiscard]] constexpr float face_shade(Face face) noexcept {
    switch (face) {
        case Face::Top:
            return 1.0f;
        case Face::Bottom:
            return 0.5f;
        case Face::North:
        case Face::South:
            return 0.8f;
        case Face::East:
        case Face::West:
            return 0.62f;
    }
    return 1.0f;
}

// AO level (0 = fully occluded corner .. 3 = open) to brightness.
inline constexpr float kAoBrightness[4] = {0.52f, 0.68f, 0.84f, 1.0f};

// Combined light level (max of sky/block channels, 0..15) to a brightness
// curve: 15 (open surface / beside glowstone) is unchanged at 1.0, total
// darkness still reads at 0.30 so caves are moody but navigable.
inline constexpr float kLightCurve[16] = {
    0.300f, 0.370f, 0.426f, 0.478f, 0.527f, 0.575f, 0.621f, 0.666f,
    0.710f, 0.754f, 0.796f, 0.838f, 0.879f, 0.920f, 0.960f, 1.000f};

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

// Ambient-occlusion level for one face corner: 0 (darkest) .. 3 (brightest).
// The occluders live in the neighbour layer just outside the face; a corner
// touches three of them — two edge neighbours and the diagonal corner cell.
// Edge+edge both solid always means fully occluded, corner or not.
[[nodiscard]] int vertex_ao_level(const ChunkSnapshot& snapshot, int block_x,
                                  int block_y, int block_z, const FaceDef& def,
                                  int corner, int t1, int t2) {
    const int cell[3] = {block_x + def.dx, block_y + def.dy, block_z + def.dz};
    const int s1 = def.corners[corner][t1] > 0.5f ? 1 : -1;
    const int s2 = def.corners[corner][t2] > 0.5f ? 1 : -1;
    const auto occludes = [&](int o1, int o2) {
        int c[3] = {cell[0], cell[1], cell[2]};
        c[t1] += o1;
        c[t2] += o2;
        return is_opaque(snapshot.block_at_world(c[0], c[1], c[2]));
    };
    const bool side1 = occludes(s1, 0);
    const bool side2 = occludes(0, s2);
    if (side1 && side2) {
        return 0;
    }
    const bool diag = occludes(s1, s2);
    return 3 - (static_cast<int>(side1) + static_cast<int>(side2) +
                static_cast<int>(diag));
}

void append_face(SubMeshData& submesh, const FaceDef& def, const UvRect& rect,
                 const ChunkSnapshot& snapshot, const ChunkLighting& lighting,
                 int block_x, int block_y, int block_z) {
    const std::uint16_t base = static_cast<std::uint16_t>(submesh.vertex_count());
    const int axis = def.normal[0] != 0.0f ? 0 : (def.normal[1] != 0.0f ? 1 : 2);
    const int t1 = (axis + 1) % 3;
    const int t2 = (axis + 2) % 3;
    const float shade = face_shade(def.face);
    // Light is sampled in the cell just outside the face (the air the
    // face shines into), so ground beside glowstone lights up correctly.
    const int sky_level =
        lighting.sky_at_world(snapshot, block_x + def.dx, block_y + def.dy,
                              block_z + def.dz);
    const int block_level =
        lighting.block_at_world(snapshot, block_x + def.dx, block_y + def.dy,
                                block_z + def.dz);
    const float light_curve =
        kLightCurve[sky_level > block_level ? sky_level : block_level];
    int ao[4] = {};

    for (int i = 0; i < 4; ++i) {
        submesh.positions.push_back(static_cast<float>(block_x) + def.corners[i][0]);
        submesh.positions.push_back(static_cast<float>(block_y) + def.corners[i][1]);
        submesh.positions.push_back(static_cast<float>(block_z) + def.corners[i][2]);
        submesh.normals.push_back(def.normal[0]);
        submesh.normals.push_back(def.normal[1]);
        submesh.normals.push_back(def.normal[2]);
        submesh.texcoords.push_back(rect.u0 + def.uv[i][0] * (rect.u1 - rect.u0));
        submesh.texcoords.push_back(rect.v0 + def.uv[i][1] * (rect.v1 - rect.v0));
        ao[i] = vertex_ao_level(snapshot, block_x, block_y, block_z, def, i, t1, t2);
        const float brightness = shade * kAoBrightness[ao[i]] * light_curve;
        const auto gray = static_cast<std::uint8_t>(brightness * 255.0f + 0.5f);
        submesh.colors.push_back(gray);
        submesh.colors.push_back(gray);
        submesh.colors.push_back(gray);
        submesh.colors.push_back(255u);
    }

    // Anisotropy fix: run the quad diagonal between the two brighter
    // opposing corners so interpolated AO doesn't form a visible crease.
    // Corners pair diagonally as (0,2) and (1,3).
    const std::uint16_t b1 = static_cast<std::uint16_t>(base + 1u);
    const std::uint16_t b2 = static_cast<std::uint16_t>(base + 2u);
    const std::uint16_t b3 = static_cast<std::uint16_t>(base + 3u);
    std::uint16_t indices[6];
    if (ao[0] + ao[2] > ao[1] + ao[3]) {
        indices[0] = base; indices[1] = b1; indices[2] = b3;
        indices[3] = b1;   indices[4] = b2; indices[5] = b3;
    } else {
        indices[0] = base; indices[1] = b1; indices[2] = b2;
        indices[3] = base; indices[4] = b2; indices[5] = b3;
    }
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
    const ChunkLighting lighting = compute_lighting(snapshot);

    ChunkMeshData result;
    SubMeshData current_opaque;
    SubMeshData current_transparent;

    const int origin_x = chunk_origin_coord(snapshot.center.x);
    const int origin_z = chunk_origin_coord(snapshot.center.z);

    const auto flush = [&](SubMeshData& current, bool transparent) {
        if (current.indices.empty()) {
            return;
        }
        if (transparent) {
            result.transparent_submeshes.push_back(std::move(current));
        } else {
            result.submeshes.push_back(std::move(current));
        }
        current = SubMeshData{};
    };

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
                // Transparent blocks (water, glass, fancy leaves) mesh into
                // the blended second pass; everything opaque into pass one.
                const bool transparent = !is_opaque(block);
                SubMeshData& current =
                    transparent ? current_transparent : current_opaque;
                for (const FaceDef& def : kFaceDefs) {
                    const BlockType neighbor = snapshot.block_at_world(
                        world_x + def.dx, y + def.dy, world_z + def.dz);
                    if (!face_visible(block, neighbor)) {
                        continue;
                    }
                    if (current.vertex_count() + 4u > limit) {
                        flush(current, transparent);
                    }
                    const UvRect rect =
                        tile_uv_rect(tile_for_face(block, def.face));
                    append_face(current, def, rect, snapshot, lighting, world_x,
                                y, world_z);
                }
            }
        }
    }

    flush(current_opaque, false);
    flush(current_transparent, true);
    return result;
}

ChunkMeshData build_chunk_mesh(const Chunk& chunk, const MesherOptions& options) {
    return build_chunk_mesh(make_snapshot_from_chunk(chunk), options);
}

}  // namespace cubestead::game
