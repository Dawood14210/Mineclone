#include "world_renderer.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <utility>

#include <rlgl.h>

#include "atlas.hpp"
#include "transparent_sort.hpp"

namespace cubestead::game {
namespace {

// raylib's UnloadMesh frees the CPU arrays with free() (RL_FREE), so mesh
// array ownership passes to raylib: allocate with malloc and memcpy.
template <typename T>
[[nodiscard]] T* copy_to_malloc(const std::vector<T>& source) {
    if (source.empty()) {
        return nullptr;
    }
    T* copy = static_cast<T*>(RL_MALLOC(source.size() * sizeof(T)));
    if (copy != nullptr) {
        std::memcpy(copy, source.data(), source.size() * sizeof(T));
    }
    return copy;
}

inline constexpr float kChunkWorldHeight = static_cast<float>(kChunkHeight);

// Uploads `source` submeshes into `out` (static draw), counting faces.
// Failed allocations skip their submesh (UnloadMesh tolerates the nulls).
void upload_submeshes(const std::vector<SubMeshData>& source,
                      std::vector<Mesh>& out, std::size_t& face_count) {
    for (const SubMeshData& submesh : source) {
        Mesh mesh{};
        mesh.vertexCount = static_cast<int>(submesh.vertex_count());
        mesh.triangleCount = static_cast<int>(submesh.face_count() * 2u);
        mesh.vertices = copy_to_malloc(submesh.positions);
        mesh.texcoords = copy_to_malloc(submesh.texcoords);
        mesh.normals = copy_to_malloc(submesh.normals);
        mesh.colors = copy_to_malloc(submesh.colors);
        mesh.indices = copy_to_malloc(submesh.indices);
        if (mesh.vertices == nullptr || mesh.texcoords == nullptr ||
            mesh.normals == nullptr || mesh.colors == nullptr ||
            mesh.indices == nullptr) {
            UnloadMesh(mesh);
            continue;
        }
        UploadMesh(&mesh, false);  // static geometry
        face_count += submesh.face_count();
        out.push_back(mesh);
    }
}

void unload_meshes(const std::vector<Mesh>& meshes) {
    for (const Mesh& mesh : meshes) {
        UnloadMesh(mesh);  // frees the CPU arrays and the GPU buffers
    }
}

}  // namespace

WorldRenderer::WorldRenderer() {
    // Shared atlas texture (procedural placeholder art, generated in CPU
    // memory), uploaded once for all chunks.
    const AtlasPixels atlas = generate_placeholder_atlas();
    Image image{};
    image.data = const_cast<std::uint8_t*>(atlas.rgba.data());
    image.width = atlas.width;
    image.height = atlas.height;
    image.mipmaps = 1;
    image.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    texture_ = LoadTextureFromImage(image);
    GenTextureMipmaps(&texture_);
    SetTextureFilter(texture_, TEXTURE_FILTER_TRILINEAR);

    material_ = LoadMaterialDefault();
    SetMaterialTexture(&material_, MATERIAL_MAP_DIFFUSE, texture_);
}

WorldRenderer::~WorldRenderer() {
    for (const auto& entry : chunks_) {
        unload_meshes(entry.second.meshes);
    }
    UnloadMaterial(material_);
    UnloadTexture(texture_);
}

void WorldRenderer::upload_chunk(ChunkCoord coord, ChunkMeshData&& data) {
    // Replace any previous upload for this coord.
    if (chunks_.contains(coord)) {
        (void)remove_chunk(coord);
    }

    GpuChunk gpu;
    gpu.face_count = 0;  // counted per successfully uploaded sub-mesh below
    const float origin_x = static_cast<float>(chunk_origin_coord(coord.x));
    const float origin_z = static_cast<float>(chunk_origin_coord(coord.z));
    gpu.bounds_min = engine::Vec3{origin_x, 0.0f, origin_z};
    gpu.bounds_max =
        engine::Vec3{origin_x + static_cast<float>(kChunkWidth), kChunkWorldHeight,
                     origin_z + static_cast<float>(kChunkDepth)};

    gpu.meshes.reserve(data.submeshes.size());
    upload_submeshes(data.submeshes, gpu.meshes, gpu.face_count);
    // Transparent faces are drawn from CPU data sorted per face (see
    // draw), so they are stored rather than uploaded. Face counting
    // stays identical for the HUD total.
    for (const SubMeshData& submesh : data.transparent_submeshes) {
        gpu.face_count += submesh.face_count();
    }
    gpu.transparent_data = std::move(data.transparent_submeshes);

    total_faces_ += gpu.face_count;
    chunks_.emplace(coord, std::move(gpu));
}

bool WorldRenderer::remove_chunk(ChunkCoord coord) {
    const auto it = chunks_.find(coord);
    if (it == chunks_.end()) {
        return false;
    }
    unload_meshes(it->second.meshes);
    total_faces_ -= it->second.face_count;
    chunks_.erase(it);
    return true;
}

void WorldRenderer::draw(const engine::Frustum& frustum,
                         engine::Vec3 camera_position,
                         engine::Vec3 camera_forward) const {
    // Identity transform (the positional layout raymath's MatrixIdentity()
    // returns). Spelled out to avoid including raymath.h, whose definition
    // bodies trigger -Wmissing-field-initializers noise under -Wextra.
    const Matrix identity{1.0f, 0.0f, 0.0f, 0.0f,
                          0.0f, 1.0f, 0.0f, 0.0f,
                          0.0f, 0.0f, 1.0f, 0.0f,
                          0.0f, 0.0f, 0.0f, 1.0f};
    drawn_last_frame_ = 0;

    // Pass 1: opaque. Visible chunks' transparent submeshes are gathered
    // for pass 2, where every face is sorted individually far-to-near
    // (chunk-granular sorting mis-blends overlapping translucency).
    std::vector<const SubMeshData*> transparent_submeshes;
    for (const auto& entry : chunks_) {
        const GpuChunk& gpu = entry.second;
        if (!frustum.intersects_aabb(gpu.bounds_min, gpu.bounds_max)) {
            continue;  // frustum culling: chunk cannot be visible
        }
        ++drawn_last_frame_;
        for (const Mesh& mesh : gpu.meshes) {
            DrawMesh(mesh, material_, identity);
        }
        for (const SubMeshData& submesh : gpu.transparent_data) {
            transparent_submeshes.push_back(&submesh);
        }
    }

    if (!transparent_submeshes.empty()) {
        const std::vector<TransparentFace> faces = sort_transparent_faces(
            transparent_submeshes, camera_position, camera_forward);

        // The day/night tint multiplies vertex colours here (the same
        // role material diffuse plays in the opaque pass).
        const Color tint = material_.maps[MATERIAL_MAP_DIFFUSE].color;
        const auto mul = [](unsigned char a, unsigned char b) {
            return static_cast<unsigned char>(
                (static_cast<unsigned>(a) * static_cast<unsigned>(b)) / 255u);
        };

        BeginBlendMode(BLEND_ALPHA);
        rlDisableDepthMask();  // transparent faces must not occlude peers
        rlSetTexture(texture_.id);
        rlBegin(RL_TRIANGLES);
        for (const TransparentFace& face : faces) {
            const SubMeshData& submesh = *face.submesh;
            const std::size_t index_base = face.face_index * 6u;
            for (std::size_t k = 0; k < 6u; ++k) {
                const std::size_t v =
                    static_cast<std::size_t>(submesh.indices[index_base + k]);
                rlColor4ub(mul(submesh.colors[v * 4u + 0u], tint.r),
                           mul(submesh.colors[v * 4u + 1u], tint.g),
                           mul(submesh.colors[v * 4u + 2u], tint.b),
                           mul(submesh.colors[v * 4u + 3u], tint.a));
                rlNormal3f(submesh.normals[v * 3u], submesh.normals[v * 3u + 1u],
                           submesh.normals[v * 3u + 2u]);
                rlTexCoord2f(submesh.texcoords[v * 2u],
                             submesh.texcoords[v * 2u + 1u]);
                rlVertex3f(submesh.positions[v * 3u],
                           submesh.positions[v * 3u + 1u],
                           submesh.positions[v * 3u + 2u]);
            }
        }
        rlEnd();
        rlSetTexture(0);
        rlEnableDepthMask();
        EndBlendMode();
    }
}

}  // namespace cubestead::game
