#include "renderer.h"

#include <GLES3/gl3.h>

#include <algorithm>
#include <cmath>

namespace avi {
namespace {

// Unlit: a textured material shows its texture as is, an untextured one its flat color. No lighting, no tint.
const char* kVertex = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUv;
uniform mat4 uMvp;
out vec2 vUv;
void main() {
    vUv = vec2(aUv.x, 1.0 - aUv.y);
    gl_Position = uMvp * vec4(aPos, 1.0);
})";

const char* kFragment = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTexture;
uniform bool uUseTexture;
uniform vec4 uColor;
out vec4 fragColor;
void main() {
    vec4 c = uUseTexture ? texture(uTexture, vUv) : uColor;
    if (c.a < 0.5) discard;
    fragColor = vec4(c.rgb, 1.0);
})";

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    return s;
}

}  // namespace

void Renderer::surfaceCreated() {
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);  // avatar meshes are often single sided cards seen from both sides

    // A new GL context: anything on the old one is gone.
    meshes_.clear();
    textures_.clear();
    drawn_.reset();

    GLuint vs = compile(GL_VERTEX_SHADER, kVertex);
    GLuint fs = compile(GL_FRAGMENT_SHADER, kFragment);
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);
    uMvp_ = glGetUniformLocation(program_, "uMvp");
    uColor_ = glGetUniformLocation(program_, "uColor");
    uUseTexture_ = glGetUniformLocation(program_, "uUseTexture");
    uTexture_ = glGetUniformLocation(program_, "uTexture");
}

void Renderer::resize(int width, int height) {
    std::lock_guard<std::mutex> lock(mutex_);
    width_ = width > 0 ? width : 1;
    height_ = height > 0 ? height : 1;
    glViewport(0, 0, width_, height_);
}

void Renderer::release() {
    for (GpuMesh& m : meshes_) {
        glDeleteVertexArrays(1, &m.vao);
        glDeleteBuffers(1, &m.vbo);
        glDeleteBuffers(1, &m.ibo);
    }
    if (!textures_.empty()) glDeleteTextures(GLsizei(textures_.size()), textures_.data());
    meshes_.clear();
    textures_.clear();
}

void Renderer::upload() {
    release();
    if (!drawn_) return;
    const Scene& s = *drawn_;

    textures_.resize(s.textures.size());
    if (!textures_.empty()) glGenTextures(GLsizei(textures_.size()), textures_.data());
    for (size_t i = 0; i < s.textures.size(); i++) {
        const Texture& t = s.textures[i];
        glBindTexture(GL_TEXTURE_2D, textures_[i]);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        // Rows are stored top first; the shader flips v to match.
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, t.width, t.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, t.rgba.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    }

    meshes_.resize(s.meshes.size());
    for (size_t i = 0; i < s.meshes.size(); i++) {
        const Mesh& m = s.meshes[i];
        GpuMesh& g = meshes_[i];
        size_t n = m.vertexCount();
        std::vector<float> interleaved(n * 5);
        for (size_t v = 0; v < n; v++) {
            std::copy_n(&m.positions[v * 3], 3, &interleaved[v * 5]);
            std::copy_n(&m.uvs[v * 2], 2, &interleaved[v * 5 + 3]);
        }
        glGenVertexArrays(1, &g.vao);
        glBindVertexArray(g.vao);
        glGenBuffers(1, &g.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(interleaved.size() * sizeof(float)), interleaved.data(), GL_STATIC_DRAW);
        glGenBuffers(1, &g.ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(m.indices.size() * sizeof(uint32_t)), m.indices.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), nullptr);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    }
    glBindVertexArray(0);
}

void Renderer::draw() {
    float vp[16];
    std::shared_ptr<Scene> scene;
    std::vector<char> visible;
    std::vector<Overlay> overlays;
    std::vector<BeforeDraw> beforeDraw;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        camera_.viewProjection(float(width_) / float(height_), vp);
        scene = scene_;
        visible = visible_;
        overlays = overlays_;
        beforeDraw = beforeDraw_;
    }
    if (scene != drawn_) {
        drawn_ = scene;
        upload();
    }
    for (BeforeDraw& hook : beforeDraw) hook(drawn_.get(), textures_);

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (drawn_) {
        glUseProgram(program_);
        glUniformMatrix4fv(uMvp_, 1, GL_FALSE, vp);
        glUniform1i(uTexture_, 0);
        glActiveTexture(GL_TEXTURE0);
        const Scene& s = *drawn_;
        for (size_t i = 0; i < meshes_.size(); i++) {
            if (i < visible.size() && !visible[i]) continue;
            glBindVertexArray(meshes_[i].vao);
            for (const Submesh& part : s.meshes[i].submeshes) {
                const Material* mat = part.material >= 0 ? &s.materials[part.material] : nullptr;
                unsigned tex = mat && mat->texture >= 0 ? textures_[mat->texture] : 0;
                glUniform1i(uUseTexture_, tex ? 1 : 0);
                if (tex) glBindTexture(GL_TEXTURE_2D, tex);
                static const float kWhite[4] = {1, 1, 1, 1};
                glUniform4fv(uColor_, 1, mat ? mat->color : kWhite);
                int cull = mat ? mat->cull : kCullOff;
                if (cull == kCullOff) glDisable(GL_CULL_FACE);
                else {
                    glEnable(GL_CULL_FACE);
                    glCullFace(cull == kCullFront ? GL_FRONT : GL_BACK);
                }
                glDrawElements(GL_TRIANGLES, GLsizei(part.indexCount), GL_UNSIGNED_INT,
                               reinterpret_cast<void*>(size_t(part.firstIndex) * sizeof(uint32_t)));
            }
        }
        glBindVertexArray(0);
        glDisable(GL_CULL_FACE);  // overlays draw both sides
    }
    for (Overlay& o : overlays) o(vp);
}

std::vector<uint8_t> Renderer::readPixels(int* width, int* height) {
    int w, h;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        w = width_; h = height_;
    }
    std::vector<uint8_t> px(size_t(w) * size_t(h) * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    // GL reads bottom row first.
    size_t row = size_t(w) * 4;
    std::vector<uint8_t> tmp(row);
    for (int y = 0; y < h / 2; y++) {
        uint8_t* a = &px[size_t(y) * row];
        uint8_t* b = &px[size_t(h - 1 - y) * row];
        std::copy_n(a, row, tmp.data());
        std::copy_n(b, row, a);
        std::copy_n(tmp.data(), row, b);
    }
    *width = w; *height = h;
    return px;
}

unsigned Renderer::materialTexture(int material) const {
    if (!drawn_ || material < 0 || material >= int(drawn_->materials.size())) return 0;
    int t = drawn_->materials[material].texture;
    return t >= 0 && t < int(textures_.size()) ? textures_[t] : 0;
}

void Renderer::addOverlay(Overlay overlay) {
    std::lock_guard<std::mutex> l(mutex_);
    overlays_.push_back(std::move(overlay));
}

void Renderer::addBeforeDraw(BeforeDraw hook) {
    std::lock_guard<std::mutex> l(mutex_);
    beforeDraw_.push_back(std::move(hook));
}

void Renderer::setScene(std::shared_ptr<Scene> scene) {
    std::lock_guard<std::mutex> l(mutex_);
    scene_ = std::move(scene);
    hasPivot_ = false;
    visible_.assign(scene_ ? scene_->meshes.size() : 0, 1);
    if (scene_) for (size_t i = 0; i < scene_->meshes.size(); i++) visible_[i] = scene_->meshes[i].visible;
}

std::shared_ptr<Scene> Renderer::scene() {
    std::lock_guard<std::mutex> l(mutex_);
    return scene_;
}

void Renderer::setMeshVisible(int mesh, bool visible) {
    std::lock_guard<std::mutex> l(mutex_);
    if (!scene_ || mesh < 0 || mesh >= int(visible_.size())) return;
    visible_[mesh] = visible;
    scene_->meshes[mesh].visible = visible;
}

void Renderer::frameScene() {
    std::lock_guard<std::mutex> l(mutex_);
    if (!scene_) return;
    hasPivot_ = false;
    float r = 0.0f;
    for (int k = 0; k < 3; k++) {
        camera_.state.target[k] = (scene_->boundsMin[k] + scene_->boundsMax[k]) * 0.5f;
        float e = (scene_->boundsMax[k] - scene_->boundsMin[k]) * 0.5f;
        r += e * e;
    }
    r = std::max(std::sqrt(r), 0.01f);
    camera_.state.yaw = 0.0f;
    camera_.state.pitch = 0.0f;
    camera_.state.distance = r / std::sin(Camera::kFov * 0.5f);
}

void Renderer::orbit(float dx, float dy) {
    std::lock_guard<std::mutex> l(mutex_);
    if (hasPivot_) camera_.orbitAround(dx, dy, pivot_);
    else camera_.orbit(dx, dy);
}
void Renderer::orbitTo(float yaw, float pitch) {
    std::lock_guard<std::mutex> l(mutex_);
    if (hasPivot_) { camera_.turnTo(yaw, pitch, pivot_); return; }
    camera_.state.yaw = yaw;
    camera_.state.pitch = pitch;
}
void Renderer::setOrbitPivot(const float pivot[3]) {
    std::lock_guard<std::mutex> l(mutex_);
    for (int k = 0; k < 3; k++) pivot_[k] = pivot[k];
    hasPivot_ = std::isfinite(pivot[0]) && std::isfinite(pivot[1]) && std::isfinite(pivot[2]);
}
void Renderer::clearOrbitPivot() { std::lock_guard<std::mutex> l(mutex_); hasPivot_ = false; }
void Renderer::setRoll(int degrees) {
    std::lock_guard<std::mutex> l(mutex_);
    degrees = ((degrees % 360) + 360) % 360;
    camera_.roll = degrees - degrees % 90;
}
int Renderer::uprightHeight() {
    std::lock_guard<std::mutex> l(mutex_);
    return camera_.roll == 90 || camera_.roll == 270 ? width_ : height_;
}
void Renderer::zoom(float scale) { std::lock_guard<std::mutex> l(mutex_); camera_.zoom(scale); }
void Renderer::pan(float dx, float dy) { std::lock_guard<std::mutex> l(mutex_); camera_.pan(dx, dy); }
void Renderer::zoomAt(float scale, float x, float y) {
    std::lock_guard<std::mutex> l(mutex_);
    float w = float(width_), h = float(height_);
    float sx = x / w * 2.0f - 1.0f, sy = 1.0f - y / h * 2.0f;
    // The point as the user sees it, with the picture turned by the roll.
    switch (camera_.roll) {
    case 90: camera_.zoomAt(scale, sy, -sx, h / w); break;
    case 180: camera_.zoomAt(scale, -sx, -sy, w / h); break;
    case 270: camera_.zoomAt(scale, -sy, sx, h / w); break;
    default: camera_.zoomAt(scale, sx, sy, w / h); break;
    }
}
CameraState Renderer::camera() { std::lock_guard<std::mutex> l(mutex_); return camera_.state; }
void Renderer::setCamera(const CameraState& s) {
    std::lock_guard<std::mutex> l(mutex_);
    camera_.state = s;
    hasPivot_ = false;
}
void Renderer::viewProjection(float out[16]) {
    std::lock_guard<std::mutex> l(mutex_);
    camera_.viewProjection(float(width_) / float(height_), out);
}

}  // namespace avi
