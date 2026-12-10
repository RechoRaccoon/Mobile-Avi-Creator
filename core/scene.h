// A loaded model, shared by every tool. Built once by the importer, then read by the renderer and the tools.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace avi {

// Decoded image, RGBA8, rows top to bottom (row 0 is the top of the picture).
struct Texture {
    std::string name;
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;  // width * height * 4
};

// Which faces a material hides, numbered like Unity's CullMode (a material's _Cull property).
constexpr int kCullOff = 0;    // both sides drawn: the default, since avatar cards are often single sided
constexpr int kCullFront = 1;
constexpr int kCullBack = 2;

// Drawn unlit: a textured material shows its texture exactly, an untextured one shows its flat color.
struct Material {
    std::string name;
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};  // RGBA as stored in the file
    int texture = -1;                             // index into Scene::textures, -1 for none
    int cull = kCullOff;                          // set from Unity materials; other files draw both sides
};

// A run of triangles in Mesh::indices that share one material.
struct Submesh {
    int material = -1;        // index into Scene::materials, -1 for none
    uint32_t firstIndex = 0;  // into Mesh::indices, a multiple of 3
    uint32_t indexCount = 0;  // a multiple of 3
};

struct Mesh {
    std::string name;
    std::vector<float> positions;  // xyz per vertex, in world space (Y up, meters); what the renderer draws
    std::vector<float> uvs;        // uv0 per vertex; v = 0 is the bottom of the texture, as in FBX
    std::vector<uint32_t> indices;  // triangles, ordered by submesh
    std::vector<uint32_t> faces;    // per triangle: the FBX polygon it came from (shared by a quad's two triangles)
    std::vector<Submesh> submeshes;
    bool visible = true;            // change through Renderer::setMeshVisible so the render thread sees it safely

    size_t vertexCount() const { return positions.size() / 3; }
    size_t triangleCount() const { return indices.size() / 3; }
};

struct Scene {
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
    std::vector<Texture> textures;
    float boundsMin[3] = {0.0f, 0.0f, 0.0f};
    float boundsMax[3] = {0.0f, 0.0f, 0.0f};
};

// Reads an FBX file with its embedded textures. Returns null and fills error on failure.
std::shared_ptr<Scene> loadFbx(const std::string& path, std::string* error);
// Reads a .blend file's meshes, materials and packed textures.
std::shared_ptr<Scene> loadBlend(const std::string& path, std::string* error);
// Unpacks a .unitypackage into a folder as model.fbx, its textures and materials.txt, ready for loadFbx.
bool importUnityPackage(const std::string& package, const std::string& folder, std::string* error);
// Reads the scene.bin of an unpacked .mavi file (an avatar sent from Unity) and the textures beside it.
std::shared_ptr<Scene> loadMavi(const std::string& path, std::string* error);
// Picks the reader by file name: .fbx, .blend, or the scene.bin of a .mavi file.
std::shared_ptr<Scene> loadModel(const std::string& path, std::string* error);

}  // namespace avi
