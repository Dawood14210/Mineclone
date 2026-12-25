#include "chunk_renderer.hpp"

#include <cstdlib>
#include <cstring>

#include "atlas.hpp"
#include "chunk_mesher.hpp"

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

}  // namespace

ChunkRenderer::ChunkRenderer(const Chunk& chunk) {
    // Atlas texture (procedural placeholder art, generated in CPU memory).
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

    // Chunk geometry: pure CPU data from the mesher, uploaded here.
    const ChunkMeshData data = build_chunk_mesh(chunk);
    face_count_ = data.total_face_count();
    vertex_count_ = data.total_vertex_count();
    meshes_.reserve(data.submeshes.size());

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
        meshes_.push_back(mesh);
    }
}

ChunkRenderer::~ChunkRenderer() {
    for (const Mesh& mesh : meshes_) {
        UnloadMesh(mesh);  // frees the CPU arrays and the GPU buffers
    }
    UnloadMaterial(material_);
    UnloadTexture(texture_);
}

void ChunkRenderer::draw() const {
    // Identity transform (the positional layout raymath's MatrixIdentity()
    // returns). Spelled out to avoid including raymath.h, whose definition
    // bodies trigger -Wmissing-field-initializers noise under -Wextra.
    const Matrix identity{1.0f, 0.0f, 0.0f, 0.0f,
                          0.0f, 1.0f, 0.0f, 0.0f,
                          0.0f, 0.0f, 1.0f, 0.0f,
                          0.0f, 0.0f, 0.0f, 1.0f};
    for (const Mesh& mesh : meshes_) {
        DrawMesh(mesh, material_, identity);
    }
}

}  // namespace cubestead::game
