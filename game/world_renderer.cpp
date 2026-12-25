#include "world_renderer.hpp"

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
        for (const Mesh& mesh : entry.second.meshes) {
            UnloadMesh(mesh);  // frees the CPU arrays and the GPU buffers
        }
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
    for (const SubMeshData& submesh : data.submeshes) {
        Mesh mesh{};
        mesh.vertexCount = static_cast<int>(submesh.vertex_count());
        mesh.triangleCount = static_cast<int>(submesh.face_count() * 2u);
        mesh.vertices = copy_to_malloc(submesh.positions);
        mesh.texcoords = copy_to_malloc(submesh.texcoords);
        mesh.normals = copy_to_malloc(submesh.normals);
        mesh.indices = copy_to_malloc(submesh.indices);
        if (mesh.vertices == nullptr || mesh.texcoords == nullptr ||
            mesh.normals == nullptr || mesh.indices == nullptr) {
            // Allocation failure: hand back whatever succeeded (UnloadMesh
            // tolerates null arrays) and skip uploading this sub-mesh.
            UnloadMesh(mesh);
            continue;
        }
        UploadMesh(&mesh, false);  // static geometry
        gpu.face_count += submesh.face_count();
        gpu.meshes.push_back(mesh);
    }

    total_faces_ += gpu.face_count;
    chunks_.emplace(coord, std::move(gpu));
}

bool WorldRenderer::remove_chunk(ChunkCoord coord) {
    const auto it = chunks_.find(coord);
    if (it == chunks_.end()) {
        return false;
    }
    for (const Mesh& mesh : it->second.meshes) {
        UnloadMesh(mesh);
    }
    total_faces_ -= it->second.face_count;
    chunks_.erase(it);
    return true;
}

void WorldRenderer::draw(const engine::Frustum& frustum) const {
    // Identity transform (the positional layout raymath's MatrixIdentity()
    // returns). Spelled out to avoid including raymath.h, whose definition
    // bodies trigger -Wmissing-field-initializers noise under -Wextra.
    const Matrix identity{1.0f, 0.0f, 0.0f, 0.0f,
                          0.0f, 1.0f, 0.0f, 0.0f,
                          0.0f, 0.0f, 1.0f, 0.0f,
                          0.0f, 0.0f, 0.0f, 1.0f};
    drawn_last_frame_ = 0;
    for (const auto& entry : chunks_) {
        const GpuChunk& gpu = entry.second;
        if (!frustum.intersects_aabb(gpu.bounds_min, gpu.bounds_max)) {
            continue;  // frustum culling: chunk cannot be visible
        }
        ++drawn_last_frame_;
        for (const Mesh& mesh : gpu.meshes) {
            DrawMesh(mesh, material_, identity);
        }
    }
}

}  // namespace cubestead::game
