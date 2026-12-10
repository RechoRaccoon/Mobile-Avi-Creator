#include "scene_build.h"

#include <algorithm>
#include <cfloat>

#include "third_party/ufbx.h"

#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STB_IMAGE_IMPLEMENTATION
#include "third_party/stb_image.h"

namespace avi {

void MeshBuilder::beginPart(int material) {
    closePart();
    part_ = Submesh();
    part_.material = material;
    part_.firstIndex = uint32_t(corners_.size());
    open_ = true;
}

void MeshBuilder::closePart() {
    if (!open_) return;
    part_.indexCount = uint32_t(corners_.size()) - part_.firstIndex;
    if (part_.indexCount) mesh_.submeshes.push_back(part_);
    open_ = false;
}

void MeshBuilder::addTriangle(const Corner& a, const Corner& b, const Corner& c, uint32_t face) {
    if (!open_) beginPart(-1);
    corners_.push_back(a);
    corners_.push_back(b);
    corners_.push_back(c);
    mesh_.faces.push_back(face);
}

bool MeshBuilder::finish(Scene& scene) {
    closePart();
    if (corners_.empty()) return false;

    std::vector<uint32_t> indices(corners_.size());
    ufbx_vertex_stream stream = {corners_.data(), corners_.size(), sizeof(Corner)};
    ufbx_error error;
    size_t unique = ufbx_generate_indices(&stream, 1, indices.data(), indices.size(), nullptr, &error);
    if (error.type != UFBX_ERROR_NONE) return false;

    mesh_.positions.resize(unique * 3);
    mesh_.uvs.resize(unique * 2);
    for (size_t i = 0; i < unique; i++) {
        const Corner& v = corners_[i];
        for (int k = 0; k < 3; k++) {
            mesh_.positions[i * 3 + k] = v.p[k];
            scene.boundsMin[k] = std::min(scene.boundsMin[k], v.p[k]);
            scene.boundsMax[k] = std::max(scene.boundsMax[k], v.p[k]);
        }
        mesh_.uvs[i * 2] = v.uv[0];
        mesh_.uvs[i * 2 + 1] = v.uv[1];
    }
    mesh_.indices = std::move(indices);
    scene.meshes.push_back(std::move(mesh_));
    corners_.clear();
    return true;
}

int addTexture(Scene& scene, const std::string& name, const uint8_t* bytes, size_t size) {
    if (!bytes || !size) return -1;
    int w = 0, h = 0, comp = 0;
    stbi_uc* pixels = stbi_load_from_memory(bytes, int(size), &w, &h, &comp, 4);
    if (!pixels) return -1;
    Texture tex;
    tex.name = name;
    tex.width = w;
    tex.height = h;
    tex.rgba.assign(pixels, pixels + size_t(w) * size_t(h) * 4);
    stbi_image_free(pixels);
    scene.textures.push_back(std::move(tex));
    return int(scene.textures.size()) - 1;
}

void resetBounds(Scene& scene) {
    for (int k = 0; k < 3; k++) {
        scene.boundsMin[k] = FLT_MAX;
        scene.boundsMax[k] = -FLT_MAX;
    }
}

}  // namespace avi
