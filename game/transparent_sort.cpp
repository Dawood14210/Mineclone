#include "transparent_sort.hpp"

#include <algorithm>
#include <cstdint>

namespace cubestead::game {
namespace {

// View depth of one quad: projection of its centre onto the view axis.
// The centre averages the quad's corner vertices (deduplicated from the
// 6 indices, which reference 4 distinct vertices in either winding).
[[nodiscard]] float face_view_depth(const SubMeshData& submesh,
                                    std::size_t face_index, engine::Vec3 eye,
                                    engine::Vec3 forward) noexcept {
    std::uint16_t corners[4] = {};
    int corner_count = 0;
    const std::size_t base = face_index * 6u;
    for (int k = 0; k < 6; ++k) {
        const std::uint16_t vertex = submesh.indices[base + static_cast<std::size_t>(k)];
        bool seen = false;
        for (int c = 0; c < corner_count; ++c) {
            seen = seen || (corners[c] == vertex);
        }
        if (!seen) {
            corners[corner_count++] = vertex;
        }
    }

    engine::Vec3 centre{};
    for (int c = 0; c < corner_count; ++c) {
        const std::size_t p = static_cast<std::size_t>(corners[c]) * 3u;
        centre += engine::Vec3{submesh.positions[p], submesh.positions[p + 1u],
                               submesh.positions[p + 2u]};
    }
    if (corner_count > 0) {
        centre *= 1.0f / static_cast<float>(corner_count);
    }

    const engine::Vec3 relative = centre - eye;
    return relative.x * forward.x + relative.y * forward.y +
           relative.z * forward.z;
}

}  // namespace

std::vector<TransparentFace> sort_transparent_faces(
    std::span<const SubMeshData* const> submeshes, engine::Vec3 eye,
    engine::Vec3 forward) {
    std::size_t total_faces = 0;
    for (const SubMeshData* submesh : submeshes) {
        if (submesh != nullptr) {
            total_faces += submesh->face_count();
        }
    }

    std::vector<TransparentFace> faces;
    faces.reserve(total_faces);
    for (const SubMeshData* submesh : submeshes) {
        if (submesh == nullptr) {
            continue;
        }
        for (std::size_t f = 0; f < submesh->face_count(); ++f) {
            faces.push_back(TransparentFace{
                submesh, f, face_view_depth(*submesh, f, eye, forward)});
        }
    }

    std::stable_sort(faces.begin(), faces.end(),
                     [](const TransparentFace& a, const TransparentFace& b) {
                         return a.view_depth > b.view_depth;  // far first
                     });
    return faces;
}

}  // namespace cubestead::game
