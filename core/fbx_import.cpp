// FBX import through ufbx. Geometry is baked into world space; embedded textures are decoded with stb_image.
// A materials.txt beside the FBX (written by the Unity package importer) replaces the FBX's own materials.
#include <cfloat>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <unordered_map>

#include "scene.h"
#include "scene_build.h"
#include "third_party/ufbx.h"

namespace avi {
namespace {

std::string str(const ufbx_string& s) { return std::string(s.data, s.length); }

std::string folderOf(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
}

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

// The texture's embedded bytes, from the texture itself or from the video clip it points to.
ufbx_blob embedded(const ufbx_texture* t) {
    if (!t) return {};
    if (t->content.size) return t->content;
    if (t->video && t->video->content.size) return t->video->content;
    for (size_t i = 0; i < t->file_textures.count; i++) {
        const ufbx_texture* f = t->file_textures.data[i];
        if (f != t) {
            ufbx_blob b = embedded(f);
            if (b.size) return b;
        }
    }
    return {};
}

// One line of materials.txt: node, slot, color, texture file (relative to the folder, "-" for none), name.
struct SlotMaterial {
    std::string name;
    float color[4] = {1, 1, 1, 1};
    std::string texture;
};

std::map<std::pair<std::string, int>, SlotMaterial> readSlots(const std::string& path) {
    std::map<std::pair<std::string, int>, SlotMaterial> out;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        std::vector<std::string> f;
        std::stringstream ss(line);
        std::string cell;
        while (std::getline(ss, cell, '\t')) f.push_back(cell);
        if (f.size() < 5) continue;
        SlotMaterial m;
        std::sscanf(f[2].c_str(), "%f %f %f %f", &m.color[0], &m.color[1], &m.color[2], &m.color[3]);
        m.texture = f[3] == "-" ? std::string() : f[3];
        m.name = f[4];
        out[{f[0], std::atoi(f[1].c_str())}] = m;
    }
    return out;
}

class Builder {
public:
    Builder(Scene& out, std::string folder) : out_(out), folder_(std::move(folder)) {
        slots_ = readSlots(folder_ + "materials.txt");
    }

    void mesh(const ufbx_node* node, const ufbx_mesh* mesh) {
        std::string name = str(node->name);
        if (name.empty()) name = str(mesh->name);
        MeshBuilder b(name);

        // Instance materials win over the mesh's own list when the node has them.
        const ufbx_material_list& mats = node->materials.count == mesh->materials.count && node->materials.count
                                             ? node->materials
                                             : mesh->materials;
        std::vector<uint32_t> tri(mesh->max_face_triangles * 3);

        auto emitPart = [&](const ufbx_uint32_list* faceIndices) {
            size_t count = faceIndices ? faceIndices->count : mesh->faces.count;
            for (size_t f = 0; f < count; f++) {
                uint32_t fi = faceIndices ? faceIndices->data[f] : uint32_t(f);
                uint32_t n = ufbx_triangulate_face(tri.data(), tri.size(), mesh, mesh->faces.data[fi]);
                for (uint32_t t = 0; t < n; t++) {
                    MeshBuilder::Corner c[3];
                    for (int k = 0; k < 3; k++) {
                        uint32_t ix = tri[t * 3 + k];
                        ufbx_vec3 p = ufbx_transform_position(&node->geometry_to_world,
                                                              ufbx_get_vertex_vec3(&mesh->vertex_position, ix));
                        c[k] = {{float(p.x), float(p.y), float(p.z)}, {0.0f, 0.0f}};
                        if (mesh->vertex_uv.exists) {
                            ufbx_vec2 uv = ufbx_get_vertex_vec2(&mesh->vertex_uv, ix);
                            c[k].uv[0] = float(uv.x);
                            c[k].uv[1] = float(uv.y);
                        }
                    }
                    b.addTriangle(c[0], c[1], c[2], fi);
                }
            }
        };

        if (mesh->material_parts.count && mats.count) {
            for (size_t i = 0; i < mesh->material_parts.count; i++) {
                b.beginPart(slot(name, int(i), i < mats.count ? mats.data[i] : nullptr));
                emitPart(&mesh->material_parts.data[i].face_indices);
            }
        } else {
            b.beginPart(slot(name, 0, mats.count ? mats.data[0] : nullptr));
            emitPart(nullptr);
        }
        b.finish(out_);
    }

private:
    // The material for one slot of one node: from materials.txt when it names one, else the FBX's own.
    int slot(const std::string& node, int index, const ufbx_material* m) {
        auto it = slots_.find({node, index});
        if (it != slots_.end()) return listed(it->second);
        return material(m);
    }

    int listed(const SlotMaterial& s) {
        std::string key = s.name + "\n" + s.texture;
        auto it = byKey_.find(key);
        if (it != byKey_.end()) return it->second;
        Material mat;
        mat.name = s.name;
        for (int k = 0; k < 4; k++) mat.color[k] = s.color[k];
        if (!s.texture.empty()) mat.texture = fileTexture(s.texture);
        return byKey_[key] = add(std::move(mat));
    }

    int material(const ufbx_material* m) {
        if (!m) return -1;
        auto it = materials_.find(m);
        if (it != materials_.end()) return it->second;

        Material mat;
        mat.name = str(m->name);
        // Prefer the classic diffuse slot, which is what most avatar exporters fill; fall back to PBR base color.
        const ufbx_material_map* color = &m->fbx.diffuse_color;
        if (!color->has_value && !color->texture && (m->pbr.base_color.has_value || m->pbr.base_color.texture))
            color = &m->pbr.base_color;
        if (color->has_value) {
            mat.color[0] = float(color->value_vec4.x);
            mat.color[1] = float(color->value_vec4.y);
            mat.color[2] = float(color->value_vec4.z);
            mat.color[3] = color->value_components >= 4 ? float(color->value_vec4.w) : 1.0f;
        }
        const ufbx_texture* tex = color->texture;
        if (!tex && color == &m->fbx.diffuse_color) tex = m->pbr.base_color.texture;
        mat.texture = texture(tex);
        return materials_[m] = add(std::move(mat));
    }

    int add(Material mat) {
        out_.materials.push_back(std::move(mat));
        return int(out_.materials.size()) - 1;
    }

    int texture(const ufbx_texture* t) {
        ufbx_blob blob = embedded(t);
        if (!blob.size) return -1;
        auto it = embedded_.find(blob.data);
        if (it != embedded_.end()) return it->second;
        int index = addTexture(out_, str(t->name), static_cast<const uint8_t*>(blob.data), blob.size);
        return embedded_[blob.data] = index;
    }

    int fileTexture(const std::string& file) {
        auto it = files_.find(file);
        if (it != files_.end()) return it->second;
        std::vector<uint8_t> bytes;
        int index = readFile(folder_ + file, bytes) ? addTexture(out_, file, bytes.data(), bytes.size()) : -1;
        return files_[file] = index;
    }

    Scene& out_;
    std::string folder_;
    std::map<std::pair<std::string, int>, SlotMaterial> slots_;
    std::unordered_map<const ufbx_material*, int> materials_;
    std::unordered_map<std::string, int> byKey_;
    std::unordered_map<const void*, int> embedded_;
    std::unordered_map<std::string, int> files_;
};

}  // namespace

std::shared_ptr<Scene> loadFbx(const std::string& path, std::string* error) {
    ufbx_load_opts opts = {};
    opts.target_axes = ufbx_axes_right_handed_y_up;
    opts.target_unit_meters = 1.0f;
    opts.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
    opts.ignore_missing_external_files = true;

    ufbx_error err;
    ufbx_scene* fbx = ufbx_load_file(path.c_str(), &opts, &err);
    if (!fbx) {
        if (error) *error = std::string(err.description.data, err.description.length);
        return nullptr;
    }

    auto scene = std::make_shared<Scene>();
    resetBounds(*scene);
    Builder builder(*scene, folderOf(path));
    for (size_t i = 0; i < fbx->nodes.count; i++) {
        const ufbx_node* node = fbx->nodes.data[i];
        if (node->mesh) builder.mesh(node, node->mesh);
    }
    ufbx_free_scene(fbx);

    if (scene->meshes.empty()) {
        if (error) *error = "no meshes";
        return nullptr;
    }
    return scene;
}

}  // namespace avi
