// Reads an avatar sent from Unity by the Mobile Avi Creator package: the scene.bin of an unpacked .mavi file and
// the textures beside it. Meshes keep Unity's vertex order, so edits can be mapped back onto the original meshes.
//
// scene.bin, little-endian: "MAVS", u32 version; u32 texture count, each a file name; u32 material count, each
// name, rgba floats, i32 texture, and from version 2 i32 cull (Unity's CullMode); u32 mesh count, each name, u32 vertex count, xyz floats, uv floats, u32 part
// count, each i32 material, u32 index count, u32 indices. Strings are a u32 byte count and UTF-8.
// Positions are already in the phone's right-handed space (x negated, triangles reversed by the Unity side).
#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>

#include "scene.h"
#include "scene_build.h"

namespace avi {
namespace {

constexpr uint32_t kVersion = 2;

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    uint8_t buf[1 << 16];
    size_t n;
    out.clear();
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
    std::fclose(f);
    return true;
}

class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& d) : d_(d) {}
    bool ok() const { return ok_; }
    bool bytes(void* out, size_t n) {
        if (!ok_ || n > d_.size() - at_) return ok_ = false;
        std::memcpy(out, d_.data() + at_, n);
        at_ += n;
        return true;
    }
    uint32_t u32() { uint32_t v = 0; bytes(&v, 4); return v; }
    int32_t i32() { int32_t v = 0; bytes(&v, 4); return v; }
    float f32() { float v = 0; bytes(&v, 4); return v; }
    // A count of items of `size` bytes each that must still fit in the data.
    uint32_t count(size_t size) {
        uint32_t n = u32();
        if (ok_ && size && n > (d_.size() - at_) / size) ok_ = false;
        return ok_ ? n : 0;
    }
    std::string str() {
        uint32_t n = count(1);
        std::string s(n, '\0');
        if (n) bytes(&s[0], n);
        return s;
    }

private:
    const std::vector<uint8_t>& d_;
    size_t at_ = 0;
    bool ok_ = true;
};

}  // namespace

std::shared_ptr<Scene> loadMavi(const std::string& path, std::string* error) {
    auto fail = [&](const char* why) -> std::shared_ptr<Scene> {
        if (error) *error = why;
        return nullptr;
    };
    std::vector<uint8_t> data;
    if (!readFile(path, data)) return fail("cannot read scene.bin");
    std::string folder = path.substr(0, path.find_last_of('/') + 1);

    Reader r(data);
    char magic[4] = {};
    r.bytes(magic, 4);
    if (!r.ok() || std::memcmp(magic, "MAVS", 4) != 0) return fail("not a Mobile Avi Creator scene");
    uint32_t version = r.u32();
    if (version > kVersion) return fail("scene from a newer version");

    auto scene = std::make_shared<Scene>();
    resetBounds(*scene);

    uint32_t textures = r.count(4);
    for (uint32_t i = 0; i < textures && r.ok(); i++) {
        std::string file = r.str();
        std::vector<uint8_t> bytes;
        int index = readFile(folder + file, bytes) ? addTexture(*scene, file, bytes.data(), bytes.size()) : -1;
        if (index < 0) {
            // Keep the numbering the same as Unity's, so paint goes back to the right texture.
            Texture blank;
            blank.name = file;
            blank.width = blank.height = 1;
            blank.rgba = {255, 255, 255, 255};
            scene->textures.push_back(std::move(blank));
        }
    }

    uint32_t materials = r.count(24);
    for (uint32_t i = 0; i < materials && r.ok(); i++) {
        Material m;
        m.name = r.str();
        for (float& c : m.color) c = r.f32();
        m.texture = r.i32();
        if (m.texture < -1 || m.texture >= int(scene->textures.size())) m.texture = -1;
        if (version >= 2) {
            int cull = r.i32();
            m.cull = cull == kCullFront || cull == kCullBack ? cull : kCullOff;
        }
        scene->materials.push_back(std::move(m));
    }

    uint32_t meshes = r.count(12);
    for (uint32_t i = 0; i < meshes && r.ok(); i++) {
        Mesh mesh;
        mesh.name = r.str();
        uint32_t vertices = r.count(20);
        mesh.positions.resize(size_t(vertices) * 3);
        mesh.uvs.resize(size_t(vertices) * 2);
        r.bytes(mesh.positions.data(), mesh.positions.size() * 4);
        r.bytes(mesh.uvs.data(), mesh.uvs.size() * 4);
        uint32_t parts = r.count(8);
        for (uint32_t p = 0; p < parts && r.ok(); p++) {
            Submesh part;
            part.material = r.i32();
            if (part.material < -1 || part.material >= int(scene->materials.size())) part.material = -1;
            uint32_t n = r.count(4);
            std::vector<uint32_t> idx(n);
            if (n) r.bytes(idx.data(), size_t(n) * 4);
            n -= n % 3;
            part.firstIndex = uint32_t(mesh.indices.size());
            for (uint32_t k = 0; k < n; k += 3) {
                if (idx[k] >= vertices || idx[k + 1] >= vertices || idx[k + 2] >= vertices) continue;
                mesh.indices.insert(mesh.indices.end(), {idx[k], idx[k + 1], idx[k + 2]});
            }
            part.indexCount = uint32_t(mesh.indices.size()) - part.firstIndex;
            if (part.indexCount) mesh.submeshes.push_back(part);
        }
        if (!r.ok() || mesh.indices.empty()) continue;
        // Unity has no polygons, only triangles: each is its own face.
        mesh.faces.resize(mesh.triangleCount());
        for (size_t t = 0; t < mesh.faces.size(); t++) mesh.faces[t] = uint32_t(t);
        for (size_t v = 0; v < vertices; v++)
            for (int k = 0; k < 3; k++) {
                scene->boundsMin[k] = std::min(scene->boundsMin[k], mesh.positions[v * 3 + k]);
                scene->boundsMax[k] = std::max(scene->boundsMax[k], mesh.positions[v * 3 + k]);
            }
        scene->meshes.push_back(std::move(mesh));
    }
    if (!r.ok()) return fail("damaged scene.bin");
    if (scene->meshes.empty()) return fail("no meshes");
    return scene;
}

}  // namespace avi
