#include "world_renderer.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "atlas.hpp"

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
        unload_meshes(entry.second.transparent_meshes);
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
    gpu.transparent_meshes.reserve(data.transparent_submeshes.size());
    upload_submeshes(data.submeshes, gpu.meshes, gpu.face_count);
    upload_submeshes(data.transparent_submeshes, gpu.transparent_meshes,
                     gpu.face_count);

    total_faces_ += gpu.face_count;
    chunks_.emplace(coord, std::move(gpu));
}

bool WorldRenderer::remove_chunk(ChunkCoord coord) {
    const auto it = chunks_.find(coord);
    if (it == chunks_.end()) {
        return false;
    }
    unload_meshes(it->second.meshes);
    unload_meshes(it->second.transparent_meshes);
    total_faces_ -= it->second.face_count;
    chunks_.erase(it);
    return true;
}

void WorldRenderer::draw(const engine::Frustum& frustum,
                         engine::Vec3 camera_position) const {
    // Identity transform (the positional layout raymath's MatrixIdentity()
    // returns). Spelled out to avoid including raymath.h, whose definition
    // bodies trigger -Wmissing-field-initializers noise under -Wextra.
    const Matrix identity{1.0f, 0.0f, 0.0f, 0.0f,
                          0.0f, 1.0f, 0.0f, 0.0f,
                          0.0f, 0.0f, 1.0f, 0.0f,
                          0.0f, 0.0f, 0.0f, 1.0f};
    drawn_last_frame_ = 0;

    // Pass 1: opaque. Transparent chunks are collected for pass 2, where
    // chunk-granular back-to-front sorting keeps blended overlaps mostly
    // sane (depth testing stays on; faces within a chunk draw in mesher
    // order, which is fine for one texture atlas).
    std::vector<const GpuChunk*> transparent_visible;
    for (const auto& entry : chunks_) {
        const GpuChunk& gpu = entry.second;
        if (!frustum.intersects_aabb(gpu.bounds_min, gpu.bounds_max)) {
            continue;  // frustum culling: chunk cannot be visible
        }
        ++drawn_last_frame_;
        for (const Mesh& mesh : gpu.meshes) {
            DrawMesh(mesh, material_, identity);
        }
        if (!gpu.transparent_meshes.empty()) {
            transparent_visible.push_back(&gpu);
        }
    }

    if (!transparent_visible.empty()) {
        const auto distance2 = [&camera_position](const GpuChunk* gpu) {
            const float cx = (gpu->bounds_min.x + gpu->bounds_max.x) * 0.5f;
            const float cy = (gpu->bounds_min.y + gpu->bounds_max.y) * 0.5f;
            const float cz = (gpu->bounds_min.z + gpu->bounds_max.z) * 0.5f;
            const float dx = cx - camera_position.x;
            const float dy = cy - camera_position.y;
            const float dz = cz - camera_position.z;
            return dx * dx + dy * dy + dz * dz;
        };
        std::sort(transparent_visible.begin(), transparent_visible.end(),
                  [&distance2](const GpuChunk* a, const GpuChunk* b) {
                      return distance2(a) > distance2(b);  // far first
                  });
        BeginBlendMode(BLEND_ALPHA);
        for (const GpuChunk* gpu : transparent_visible) {
            for (const Mesh& mesh : gpu->transparent_meshes) {
                DrawMesh(mesh, material_, identity);
            }
        }
        EndBlendMode();
    }
}

}  // namespace cubestead::game
