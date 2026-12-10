// FBX import through ufbx. Geometry is baked into world space; embedded textures are decoded with stb_image.
#include <algorithm>
#include <cfloat>
#include <unordered_map>

#include "scene.h"
#include "third_party/ufbx.h"

#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STB_IMAGE_IMPLEMENTATION
#include "third_party/stb_image.h"

namespace avi {
namespace {

struct Vertex {
    float p[3];
    float uv[2];
};

std::string str(const ufbx_string& s) { return std::string(s.data, s.length); }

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

class Builder {
public:
    explicit Builder(Scene& out) : out_(out) {}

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

        int index = int(out_.materials.size());
        out_.materials.push_back(std::move(mat));
        materials_[m] = index;
        return index;
    }

    void mesh(const ufbx_node* node, const ufbx_mesh* mesh) {
        Mesh out;
        out.name = str(node->name);
        if (out.name.empty()) out.name = str(mesh->name);

        // Instance materials win over the mesh's own list when the node has them.
        const ufbx_material_list& mats = node->materials.count == mesh->materials.count && node->materials.count
                                             ? node->materials
                                             : mesh->materials;

        std::vector<uint32_t> tri(mesh->max_face_triangles * 3);
        std::vector<Vertex> corners;
        std::vector<uint32_t> faceOfTri;
        std::vector<Submesh> parts;
        corners.reserve(mesh->num_triangles * 3);
        faceOfTri.reserve(mesh->num_triangles);

        auto emitPart = [&](const ufbx_uint32_list* faceIndices, int material) {
            Submesh part;
            part.material = material;
            part.firstIndex = uint32_t(corners.size());
            size_t count = faceIndices ? faceIndices->count : mesh->faces.count;
            for (size_t f = 0; f < count; f++) {
                uint32_t fi = faceIndices ? faceIndices->data[f] : uint32_t(f);
                ufbx_face face = mesh->faces.data[fi];
                uint32_t n = ufbx_triangulate_face(tri.data(), tri.size(), mesh, face);
                for (uint32_t k = 0; k < n * 3; k++) {
                    uint32_t ix = tri[k];
                    ufbx_vec3 p = ufbx_transform_position(&node->geometry_to_world, ufbx_get_vertex_vec3(&mesh->vertex_position, ix));
                    Vertex v{};
                    v.p[0] = float(p.x); v.p[1] = float(p.y); v.p[2] = float(p.z);
                    if (mesh->vertex_uv.exists) {
                        ufbx_vec2 uv = ufbx_get_vertex_vec2(&mesh->vertex_uv, ix);
                        v.uv[0] = float(uv.x); v.uv[1] = float(uv.y);
                    }
                    corners.push_back(v);
                }
                for (uint32_t k = 0; k < n; k++) faceOfTri.push_back(fi);
            }
            part.indexCount = uint32_t(corners.size()) - part.firstIndex;
            if (part.indexCount) parts.push_back(part);
        };

        if (mesh->material_parts.count && mats.count) {
            for (size_t i = 0; i < mesh->material_parts.count; i++) {
                const ufbx_mesh_part& p = mesh->material_parts.data[i];
                int material = i < mats.count ? this->material(mats.data[i]) : -1;
                emitPart(&p.face_indices, material);
            }
        } else {
            emitPart(nullptr, mats.count ? this->material(mats.data[0]) : -1);
        }
        if (corners.empty()) return;

        // Merge corners that share position and uv, so neighbouring triangles share vertices.
        std::vector<uint32_t> indices(corners.size());
        ufbx_vertex_stream stream = {corners.data(), corners.size(), sizeof(Vertex)};
        ufbx_error error;
        size_t unique = ufbx_generate_indices(&stream, 1, indices.data(), indices.size(), nullptr, &error);
        if (error.type != UFBX_ERROR_NONE) return;

        out.positions.resize(unique * 3);
        out.uvs.resize(unique * 2);
        for (size_t i = 0; i < unique; i++) {
            const Vertex& v = corners[i];
            for (int k = 0; k < 3; k++) {
                out.positions[i * 3 + k] = v.p[k];
                out_.boundsMin[k] = std::min(out_.boundsMin[k], v.p[k]);
                out_.boundsMax[k] = std::max(out_.boundsMax[k], v.p[k]);
            }
            out.uvs[i * 2] = v.uv[0];
            out.uvs[i * 2 + 1] = v.uv[1];
        }
        out.indices = std::move(indices);
        out.faces = std::move(faceOfTri);
        out.submeshes = std::move(parts);
        out_.meshes.push_back(std::move(out));
    }

private:
    int texture(const ufbx_texture* t) {
        ufbx_blob blob = embedded(t);
        if (!blob.size) return -1;
        auto it = textures_.find(blob.data);
        if (it != textures_.end()) return it->second;

        int w = 0, h = 0, comp = 0;
        stbi_uc* pixels = stbi_load_from_memory(static_cast<const stbi_uc*>(blob.data), int(blob.size), &w, &h, &comp, 4);
        int index = -1;
        if (pixels) {
            Texture tex;
            tex.name = str(t->name);
            tex.width = w;
            tex.height = h;
            tex.rgba.assign(pixels, pixels + size_t(w) * size_t(h) * 4);
            stbi_image_free(pixels);
            index = int(out_.textures.size());
            out_.textures.push_back(std::move(tex));
        }
        textures_[blob.data] = index;
        return index;
    }

    Scene& out_;
    std::unordered_map<const ufbx_material*, int> materials_;
    std::unordered_map<const void*, int> textures_;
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
    for (int k = 0; k < 3; k++) { scene->boundsMin[k] = FLT_MAX; scene->boundsMax[k] = -FLT_MAX; }
    Builder builder(*scene);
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
