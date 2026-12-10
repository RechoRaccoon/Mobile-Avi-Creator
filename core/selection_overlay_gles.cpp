#include "selection_overlay.h"

#include <GLES3/gl3.h>

namespace avi {
namespace {

// Avi Tools' Scene view shades.
constexpr float kDim[4] = {0.07f, 0.07f, 0.08f, 0.66f};
constexpr float kHover[4] = {1.0f, 1.0f, 1.0f, 0.08f};

const char* kVertex = R"(#version 300 es
uniform mat4 uMatrix;
layout(location = 0) in vec3 aPos;
void main() { gl_Position = uMatrix * vec4(aPos, 1.0); }
)";

const char* kFragment = R"(#version 300 es
precision mediump float;
uniform vec4 uColor;
out vec4 oColor;
void main() { oColor = uColor; }
)";

unsigned compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { glDeleteShader(s); return 0; }
    return s;
}

void upload(unsigned& buffer, GLenum target, const void* data, size_t bytes) {
    if (!buffer) glGenBuffers(1, &buffer);
    glBindBuffer(target, buffer);
    glBufferData(target, GLsizeiptr(bytes), data, GL_STATIC_DRAW);
}

}  // namespace

void SelectionOverlay::surfaceCreated() {
    program_ = 0;
    gpu_.clear();
    geometryVersion_ = selectionVersion_ = ~0ull;
    hoverMesh_ = hoverPart_ = -1;
}

bool SelectionOverlay::ensureProgram() {
    if (program_) return true;
    unsigned vs = compile(GL_VERTEX_SHADER, kVertex), fs = compile(GL_FRAGMENT_SHADER, kFragment);
    if (!vs || !fs) return false;
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) { glDeleteProgram(program_); program_ = 0; return false; }
    uMatrix_ = glGetUniformLocation(program_, "uMatrix");
    uColor_ = glGetUniformLocation(program_, "uColor");
    return true;
}

// Index lists of every visible triangle outside the selection.
void SelectionOverlay::rebuild(const std::vector<MeshGeometry>& meshes, Selection& sel, int kind) {
    bool any = kind == 1 ? sel.anyMeshSelected() : kind == 2 ? sel.anyPolygonSelected() : false;
    std::vector<uint32_t> idx;
    for (size_t m = 0; m < meshes.size(); m++) {
        const MeshGeometry& g = meshes[m];
        Gpu& gpu = gpu_[m];
        gpu.dimCount = 0;
        if (!any || sel.meshHidden(int(m)) || !g.indices) continue;
        idx.clear();
        if (kind == 1) {
            if (!sel.meshSelected(int(m))) idx.assign(g.indices, g.indices + size_t(g.triangleCount) * 3);
        } else {
            std::vector<uint8_t> mask = sel.polygonMask(int(m));
            for (int t = 0; t < g.triangleCount; t++)
                if (mask.empty() || !mask[t]) idx.insert(idx.end(), g.indices + t * 3, g.indices + t * 3 + 3);
        }
        if (idx.empty()) continue;
        upload(gpu.dim, GL_ELEMENT_ARRAY_BUFFER, idx.data(), idx.size() * 4);
        gpu.dimCount = int(idx.size());
    }
}

void SelectionOverlay::rebuildHover(const std::vector<MeshGeometry>& meshes, Selection& sel, int kind) {
    for (auto& g : gpu_) g.hoverCount = 0;
    if (hoverMesh_ < 0 || hoverMesh_ >= int(meshes.size())) return;
    const MeshGeometry& g = meshes[hoverMesh_];
    std::vector<uint32_t> idx;
    if (kind == 1) {
        idx.assign(g.indices, g.indices + size_t(g.triangleCount) * 3);
    } else {
        for (int t = 0; t < g.triangleCount; t++)
            if (sel.islandOf(hoverMesh_, t) == hoverPart_) idx.insert(idx.end(), g.indices + t * 3, g.indices + t * 3 + 3);
    }
    if (idx.empty()) return;
    upload(gpu_[hoverMesh_].hover, GL_ELEMENT_ARRAY_BUFFER, idx.data(), idx.size() * 4);
    gpu_[hoverMesh_].hoverCount = int(idx.size());
}

void SelectionOverlay::draw(const float vp[16], const std::vector<MeshGeometry>& meshes, uint64_t geometryVersion,
                            Selection& sel, int kind, int hoverMesh, int hoverTriangle) {
    if (kind != 1 && kind != 2) return;
    if (!ensureProgram()) return;

    if (geometryVersion != geometryVersion_ || gpu_.size() != meshes.size()) {
        for (auto& g : gpu_) {
            unsigned b[3] = {g.vbo, g.dim, g.hover};
            glDeleteBuffers(3, b);
        }
        gpu_.assign(meshes.size(), {});
        for (size_t m = 0; m < meshes.size(); m++)
            if (meshes[m].positions)
                upload(gpu_[m].vbo, GL_ARRAY_BUFFER, meshes[m].positions, size_t(meshes[m].vertexCount) * 12);
        geometryVersion_ = geometryVersion;
        selectionVersion_ = ~0ull;
        hoverMesh_ = hoverPart_ = -1;
    }
    uint64_t version = sel.version();
    bool rebuilt = false;
    if (version != selectionVersion_ || kind != kind_) {
        rebuild(meshes, sel, kind);
        selectionVersion_ = version;
        kind_ = kind;
        rebuilt = true;
    }
    int part = hoverMesh < 0 ? -1 : kind == 1 ? 0 : sel.islandOf(hoverMesh, hoverTriangle);
    if (part < 0) hoverMesh = -1;
    if (rebuilt || hoverMesh != hoverMesh_ || part != hoverPart_) {
        hoverMesh_ = hoverMesh;
        hoverPart_ = part;
        rebuildHover(meshes, sel, kind);
    }

    glUseProgram(program_);
    glUniformMatrix4fv(uMatrix_, 1, GL_FALSE, vp);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -1.0f);
    glEnableVertexAttribArray(0);
    for (int pass = 0; pass < 2; pass++) {
        glUniform4fv(uColor_, 1, pass == 0 ? kDim : kHover);
        for (auto& g : gpu_) {
            int count = pass == 0 ? g.dimCount : g.hoverCount;
            if (!count || !g.vbo) continue;
            glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, pass == 0 ? g.dim : g.hover);
            glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, nullptr);
        }
    }
    glDisableVertexAttribArray(0);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}

}  // namespace avi
