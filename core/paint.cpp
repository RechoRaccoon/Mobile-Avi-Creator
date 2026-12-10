#include "paint.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <unordered_map>

#include <zlib.h>

namespace avi {
namespace {

constexpr int kTile = 64;             // undo keeps changed pixels in tiles of this size
constexpr int kDepthMax = 640;        // longest side of the occlusion buffer
constexpr float kHardness = 0.8f;     // brush edge: 1 is a hard edge, 0 fades from the center

struct V3 { float x, y, z; };
V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 mul(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 v3(const float* p) { return {p[0], p[1], p[2]}; }

float falloff(float d) {
    float soft = std::max(1.0f - kHardness, 0.02f);
    float t = std::clamp((1.0f - d) / soft, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float segmentDistance(V3 p, V3 a, V3 b) {
    V3 ab = sub(b, a);
    float l2 = dot(ab, ab);
    float t = l2 > 0.0f ? std::clamp(dot(sub(p, a), ab) / l2, 0.0f, 1.0f) : 0.0f;
    return len(sub(p, add(a, mul(ab, t))));
}

// Column-major 4x4 times (x, y, z, 1).
void transform(const float m[16], V3 p, float out[4]) {
    for (int r = 0; r < 4; r++) out[r] = m[r] * p.x + m[4 + r] * p.y + m[8 + r] * p.z + m[12 + r];
}

bool invert(const float m[16], float inv[16]) {
    float t[16];
    t[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    t[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    t[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    t[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    t[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    t[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    t[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    t[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    t[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    t[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    t[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    t[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    t[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    t[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    t[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    t[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    float det = m[0] * t[0] + m[1] * t[4] + m[2] * t[8] + m[3] * t[12];
    if (std::fabs(det) < 1e-20f) return false;
    for (int i = 0; i < 16; i++) inv[i] = t[i] / det;
    return true;
}

// Straight-alpha "src over dst", in place.
inline void over(uint8_t* dst, const uint8_t* src, float coverage) {
    float sa = src[3] / 255.0f * coverage;
    if (sa <= 0.0f) return;
    float da = dst[3] / 255.0f;
    float oa = sa + da * (1.0f - sa);
    if (oa <= 0.0f) return;
    for (int c = 0; c < 3; c++) {
        float v = (src[c] * sa + dst[c] * da * (1.0f - sa)) / oa;
        dst[c] = uint8_t(std::clamp(v + 0.5f, 0.0f, 255.0f));
    }
    dst[3] = uint8_t(std::clamp(oa * 255.0f + 0.5f, 0.0f, 255.0f));
}

int wrap(int v, int n) {
    int r = v % n;
    return r < 0 ? r + n : r;
}

using Tiles = std::unordered_map<int, std::vector<uint8_t>>;

}  // namespace

void PixelRect::add(const PixelRect& r) {
    if (r.empty()) return;
    if (empty()) { *this = r; return; }
    x0 = std::min(x0, r.x0); y0 = std::min(y0, r.y0);
    x1 = std::max(x1, r.x1); y1 = std::max(y1, r.y1);
}

struct Painter::Texture {
    int width = 0, height = 0;
    std::vector<uint8_t> composite;
    PixelRect changed;
};

struct Painter::Layer {
    bool visible = true;
    std::vector<std::vector<uint8_t>> pixels;  // per texture; empty while nothing was painted there
    int lastTexture = -1;                      // for the preview
};

struct Painter::Stroke {
    std::vector<PaintSurface> surfaces;
    PaintView view;
    float inverse[16];
    uint8_t color[4];
    float radius = 0;                          // world units
    float radiusPx = 0;
    std::vector<float> depth;                  // 1 / w of the nearest surface, 0 where there is none
    int dw = 0, dh = 0;
    std::shared_ptr<Layer> layer;
    struct Target {
        std::vector<uint8_t> mask;             // brush coverage, 0..255
        Tiles before;                          // layer pixels before the stroke
    };
    std::unordered_map<int, Target> targets;
    float lastX = 0, lastY = 0;
    V3 last{};
    bool hasLast = false;
};

Painter::Painter(History& history) : history_(history) {}
Painter::~Painter() = default;

// ------------------------------------------------------------------ textures

void Painter::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    textures_.clear();
    layers_.clear();
    layers_.push_back(std::make_shared<Layer>());
    active_ = 0;
    stroke_.reset();
    version_++;
}

int Painter::addTexture(int width, int height, const uint8_t* rgba) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (layers_.empty()) layers_.push_back(std::make_shared<Layer>());
    auto tex = std::make_unique<Texture>();
    tex->width = std::max(width, 1);
    tex->height = std::max(height, 1);
    size_t bytes = size_t(tex->width) * tex->height * 4;
    tex->composite.assign(bytes, 0);
    int index = int(textures_.size());
    for (auto& layer : layers_) layer->pixels.resize(index + 1);
    Layer& base = *layers_.front();
    if (rgba) base.pixels[index].assign(rgba, rgba + bytes);
    else base.pixels[index].assign(bytes, 255);
    // The largest texture is the base layer's preview.
    if (base.lastTexture < 0 || bytes > textures_[base.lastTexture]->composite.size()) base.lastTexture = index;
    textures_.push_back(std::move(tex));
    composite(index, {0, 0, textures_.back()->width, textures_.back()->height});
    version_++;
    return index;
}

int Painter::textureCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return int(textures_.size());
}

std::vector<uint8_t>& Painter::layerPixels(Layer& layer, int texture) {
    if (int(layer.pixels.size()) <= texture) layer.pixels.resize(texture + 1);
    auto& px = layer.pixels[texture];
    if (px.empty()) px.assign(size_t(textures_[texture]->width) * textures_[texture]->height * 4, 0);
    return px;
}

void Painter::composite(int t, const PixelRect& r) {
    Texture& tex = *textures_[t];
    for (int y = r.y0; y < r.y1; y++) {
        uint8_t* row = tex.composite.data() + (size_t(y) * tex.width + r.x0) * 4;
        std::memset(row, 0, size_t(r.x1 - r.x0) * 4);
        for (auto& layer : layers_) {
            if (!layer->visible || int(layer->pixels.size()) <= t || layer->pixels[t].empty()) continue;
            const uint8_t* src = layer->pixels[t].data() + (size_t(y) * tex.width + r.x0) * 4;
            for (int x = 0; x < r.x1 - r.x0; x++) {
                const uint8_t* s = src + x * 4;
                uint8_t* d = row + x * 4;
                if (s[3] == 255) std::memcpy(d, s, 4);
                else if (s[3]) over(d, s, 1.0f);
            }
        }
    }
    tex.changed.add(r);
}

void Painter::takeChanges(const Upload& upload) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (size_t t = 0; t < textures_.size(); t++) {
        Texture& tex = *textures_[t];
        if (tex.changed.empty()) continue;
        upload(int(t), tex.width, tex.height, tex.changed, tex.composite.data());
        tex.changed = PixelRect();
    }
}

void Painter::compositeAll() {
    for (size_t t = 0; t < textures_.size(); t++) composite(int(t), {0, 0, textures_[t]->width, textures_[t]->height});
    version_++;
}

// ------------------------------------------------------------------ layers

int Painter::layerCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return int(layers_.size());
}

int Painter::activeLayer() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_;
}

void Painter::setActiveLayer(int layer) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (layer < 0 || layer >= int(layers_.size())) return;
    active_ = layer;
    version_++;
}

bool Painter::layerVisible(int layer) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return layer >= 0 && layer < int(layers_.size()) && layers_[layer]->visible;
}

uint32_t Painter::version() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return version_;
}

void Painter::setLayerVisible(int index, bool visible) {
    std::shared_ptr<Layer> layer;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (index < 0 || index >= int(layers_.size()) || layers_[index]->visible == visible) return;
        layer = layers_[index];
    }
    auto set = [this, layer](bool v) {
        std::lock_guard<std::mutex> lock(mutex_);
        layer->visible = v;
        compositeAll();
    };
    set(visible);
    history_.push({[set, visible] { set(!visible); }, [set, visible] { set(visible); }, 0});
}

void Painter::addLayer() {
    auto layer = std::make_shared<Layer>();
    int index;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        layer->pixels.resize(textures_.size());
        index = active_ + 1;
    }
    auto insert = [this, layer, index] {
        std::lock_guard<std::mutex> lock(mutex_);
        layers_.insert(layers_.begin() + std::min(index, int(layers_.size())), layer);
        active_ = std::min(index, int(layers_.size()) - 1);
        version_++;  // an empty layer changes no pixels
    };
    auto remove = [this, layer] {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find(layers_.begin(), layers_.end(), layer);
        if (it == layers_.end()) return;
        layers_.erase(it);
        active_ = std::clamp(active_ - 1, 0, int(layers_.size()) - 1);
        compositeAll();
    };
    insert();
    history_.push({remove, insert, 0});
}

void Painter::deleteLayer(int index) {
    std::shared_ptr<Layer> layer;
    size_t bytes = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (layers_.size() <= 1 || index < 0 || index >= int(layers_.size())) return;
        layer = layers_[index];
        for (auto& px : layer->pixels) bytes += px.size();
    }
    auto remove = [this, layer] {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find(layers_.begin(), layers_.end(), layer);
        if (it == layers_.end() || layers_.size() <= 1) return;
        int i = int(it - layers_.begin());
        layers_.erase(it);
        if (active_ >= i) active_ = std::max(active_ - 1, 0);
        active_ = std::min(active_, int(layers_.size()) - 1);
        compositeAll();
    };
    auto insert = [this, layer, index] {
        std::lock_guard<std::mutex> lock(mutex_);
        int i = std::min(index, int(layers_.size()));
        layers_.insert(layers_.begin() + i, layer);
        active_ = i;
        compositeAll();
    };
    remove();
    history_.push({insert, remove, bytes});
}

void Painter::moveLayer(int from, int to) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        int n = int(layers_.size());
        if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
    }
    auto move = [this](int a, int b) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto layer = layers_[a];
        layers_.erase(layers_.begin() + a);
        layers_.insert(layers_.begin() + b, layer);
        active_ = b;
        compositeAll();
    };
    move(from, to);
    history_.push({[move, from, to] { move(to, from); }, [move, from, to] { move(from, to); }, 0});
}

void Painter::thumbnail(int index, int size, uint8_t* out) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::memset(out, 0, size_t(size) * size * 4);
    if (index < 0 || index >= int(layers_.size())) return;
    const Layer& layer = *layers_[index];
    int t = layer.lastTexture;
    if (t < 0 || t >= int(layer.pixels.size()) || layer.pixels[t].empty()) return;
    const Texture& tex = *textures_[t];
    const uint8_t* px = layer.pixels[t].data();
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            // Four samples per preview pixel, weighted by alpha so empty texels don't darken the edges.
            float sum[4] = {0, 0, 0, 0};
            for (int s = 0; s < 4; s++) {
                int sx = std::min(int((x + 0.25f + 0.5f * (s & 1)) * tex.width / size), tex.width - 1);
                int sy = std::min(int((y + 0.25f + 0.5f * (s >> 1)) * tex.height / size), tex.height - 1);
                const uint8_t* p = px + (size_t(sy) * tex.width + sx) * 4;
                float a = p[3];
                for (int c = 0; c < 3; c++) sum[c] += p[c] * a;
                sum[3] += a;
            }
            uint8_t* o = out + (size_t(y) * size + x) * 4;
            if (sum[3] > 0)
                for (int c = 0; c < 3; c++) o[c] = uint8_t(sum[c] / sum[3] + 0.5f);
            o[3] = uint8_t(sum[3] / 4 + 0.5f);
        }
}

// ------------------------------------------------------------------ strokes

bool Painter::inStroke() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stroke_ != nullptr;
}

// The nearest surface under a screen point, both faces. normal is the hit triangle's, facing the eye.
static bool rayHit(const std::vector<PaintSurface>& surfaces, const float inverse[16], int width, int height,
                   float x, float y, float out[3], float normal[3]) {
    float nx = 2.0f * x / width - 1.0f, ny = 1.0f - 2.0f * y / height;
    float n[4], f[4];
    const float pn[4] = {nx, ny, -1, 1}, pf[4] = {nx, ny, 1, 1};
    for (int r = 0; r < 4; r++) {
        n[r] = f[r] = 0;
        for (int k = 0; k < 4; k++) { n[r] += inverse[k * 4 + r] * pn[k]; f[r] += inverse[k * 4 + r] * pf[k]; }
    }
    if (n[3] == 0 || f[3] == 0) return false;
    V3 o{n[0] / n[3], n[1] / n[3], n[2] / n[3]};
    V3 d = sub(V3{f[0] / f[3], f[1] / f[3], f[2] / f[3]}, o);
    float best = 1e30f;
    V3 bestN{0, 0, 1};
    for (const PaintSurface& surf : surfaces) {
        for (uint32_t t = 0; t < surf.triangleCount; t++) {
            const uint32_t* i = surf.indices + t * 3;
            V3 p0 = v3(surf.positions + i[0] * 3), p1 = v3(surf.positions + i[1] * 3), p2 = v3(surf.positions + i[2] * 3);
            // Moller-Trumbore, both faces.
            V3 e1 = sub(p1, p0), e2 = sub(p2, p0);
            V3 p = cross(d, e2);
            float det = dot(e1, p);
            if (std::fabs(det) < 1e-12f) continue;
            float inv = 1.0f / det;
            V3 tv = sub(o, p0);
            float u = dot(tv, p) * inv;
            if (u < 0 || u > 1) continue;
            V3 q = cross(tv, e1);
            float v = dot(d, q) * inv;
            if (v < 0 || u + v > 1) continue;
            float hit = dot(e2, q) * inv;
            if (hit > 0 && hit < best) { best = hit; bestN = cross(e1, e2); }
        }
    }
    if (best >= 1e30f) return false;
    V3 p = add(o, mul(d, best));
    out[0] = p.x; out[1] = p.y; out[2] = p.z;
    if (normal) {
        float l = len(bestN);
        V3 nn = l > 0 ? mul(bestN, 1.0f / l) : V3{0, 0, 1};
        if (dot(nn, d) > 0) nn = mul(nn, -1.0f);
        normal[0] = nn.x; normal[1] = nn.y; normal[2] = nn.z;
    }
    return true;
}

bool Painter::hitTest(float x, float y, float out[3]) const {
    const Stroke& s = *stroke_;
    return rayHit(s.surfaces, s.inverse, s.view.width, s.view.height, x, y, out, nullptr);
}

bool pickSurface(const std::vector<PaintSurface>& surfaces, const PaintView& view, float x, float y,
                 float point[3], float normal[3]) {
    float inverse[16];
    if (view.width <= 0 || view.height <= 0 || !invert(view.viewProjection, inverse)) return false;
    return rayHit(surfaces, inverse, view.width, view.height, x, y, point, normal);
}

bool Painter::beginStroke(const std::vector<PaintSurface>& surfaces, const PaintView& view, float x, float y,
                          uint32_t rgba, float radius) {
    std::lock_guard<std::mutex> lock(mutex_);
    stroke_.reset();
    if (textures_.empty() || layers_.empty() || view.width <= 0 || view.height <= 0) return false;
    auto s = std::make_unique<Stroke>();
    s->view = view;
    if (!invert(view.viewProjection, s->inverse)) return false;
    for (const PaintSurface& surf : surfaces)
        if (surf.positions && surf.uvs && surf.indices && surf.texture >= 0 && surf.texture < int(textures_.size()))
            s->surfaces.push_back(surf);
    s->color[0] = uint8_t(rgba >> 24); s->color[1] = uint8_t(rgba >> 16);
    s->color[2] = uint8_t(rgba >> 8); s->color[3] = uint8_t(rgba);
    s->radius = radius;
    s->layer = layers_[std::clamp(active_, 0, int(layers_.size()) - 1)];
    stroke_ = std::move(s);
    Stroke& st = *stroke_;

    float hit[3];
    if (!hitTest(x, y, hit) || !(radius > 0)) { stroke_.reset(); return false; }
    V3 h = v3(hit);
    // The brush is a fixed size on the model. On screen it is as big as it looks where the stroke starts; strokeTo
    // steps by that, so it stays solid however far the camera is.
    st.radiusPx = std::max(radius / std::max(view.pixelAngle * len(sub(h, v3(view.eye))), 1e-9f), 1.0f);

    // What the camera sees, so paint stays on the surface under the finger and not on what is behind it.
    float scale = std::min(1.0f, float(kDepthMax) / float(std::max(view.width, view.height)));
    st.dw = std::max(1, int(view.width * scale));
    st.dh = std::max(1, int(view.height * scale));
    st.depth.assign(size_t(st.dw) * st.dh, 0.0f);
    for (const PaintSurface& surf : st.surfaces) {
        for (uint32_t t = 0; t < surf.triangleCount; t++) {
            const uint32_t* i = surf.indices + t * 3;
            float sx[3], sy[3], iw[3];
            bool ok = true;
            for (int k = 0; k < 3; k++) {
                float c[4];
                transform(view.viewProjection, v3(surf.positions + i[k] * 3), c);
                if (c[3] <= 1e-6f) { ok = false; break; }
                iw[k] = 1.0f / c[3];
                sx[k] = (c[0] * iw[k] * 0.5f + 0.5f) * st.dw;
                sy[k] = (0.5f - c[1] * iw[k] * 0.5f) * st.dh;
            }
            if (!ok) continue;
            float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
            if (std::fabs(area) < 1e-12f) continue;
            int x0 = std::max(0, int(std::floor(std::min({sx[0], sx[1], sx[2]}))));
            int x1 = std::min(st.dw - 1, int(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
            int y0 = std::max(0, int(std::floor(std::min({sy[0], sy[1], sy[2]}))));
            int y1 = std::min(st.dh - 1, int(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
            for (int py = y0; py <= y1; py++)
                for (int px = x0; px <= x1; px++) {
                    float cx = px + 0.5f, cy = py + 0.5f;
                    float b0 = ((sx[1] - cx) * (sy[2] - cy) - (sx[2] - cx) * (sy[1] - cy)) / area;
                    float b1 = ((sx[2] - cx) * (sy[0] - cy) - (sx[0] - cx) * (sy[2] - cy)) / area;
                    float b2 = 1.0f - b0 - b1;
                    if (b0 < 0 || b1 < 0 || b2 < 0) continue;
                    float w = b0 * iw[0] + b1 * iw[1] + b2 * iw[2];
                    float& d = st.depth[size_t(py) * st.dw + px];
                    if (w > d) d = w;
                }
        }
    }

    st.last = h;
    st.lastX = x; st.lastY = y;
    st.hasLast = true;
    paintSegment(hit, hit);
    return true;
}

void Painter::strokeTo(float x, float y) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!stroke_) return;
    Stroke& s = *stroke_;
    // Steps of a third of the brush on screen, so fast strokes stay solid and gaps in depth are found.
    float dx = x - s.lastX, dy = y - s.lastY;
    int steps = std::max(1, int(std::ceil(std::sqrt(dx * dx + dy * dy) / (s.radiusPx / 3.0f))));
    steps = std::min(steps, 256);
    for (int k = 1; k <= steps; k++) {
        float t = float(k) / steps;
        float hit[3];
        if (!hitTest(s.lastX + dx * t, s.lastY + dy * t, hit)) { s.hasLast = false; continue; }
        V3 p = v3(hit);
        // Joined only when the two points are close on the model: from an arm to the body behind it is a jump.
        bool join = s.hasLast && len(sub(p, s.last)) <= 2.0f * s.radius;
        float a[3] = {s.last.x, s.last.y, s.last.z};
        paintSegment(join ? a : hit, hit);
        s.last = p;
        s.hasLast = true;
    }
    s.lastX = x; s.lastY = y;
}

void Painter::paintSegment(const float af[3], const float bf[3]) {
    Stroke& s = *stroke_;
    V3 a = v3(af), b = v3(bf), eye = v3(s.view.eye);
    float r = s.radius;
    V3 lo{std::min(a.x, b.x) - r, std::min(a.y, b.y) - r, std::min(a.z, b.z) - r};
    V3 hi{std::max(a.x, b.x) + r, std::max(a.y, b.y) + r, std::max(a.z, b.z) + r};
    float depthPixel = s.view.pixelAngle * float(s.view.height) / float(s.dh);

    std::unordered_map<int, PixelRect> touched;
    for (const PaintSurface& surf : s.surfaces) {
        Texture& tex = *textures_[surf.texture];
        const int W = tex.width, H = tex.height;
        for (uint32_t t = 0; t < surf.triangleCount; t++) {
            if (surf.selected && !surf.selected[t]) continue;
            const uint32_t* idx = surf.indices + t * 3;
            V3 p[3] = {v3(surf.positions + idx[0] * 3), v3(surf.positions + idx[1] * 3), v3(surf.positions + idx[2] * 3)};
            if (std::max({p[0].x, p[1].x, p[2].x}) < lo.x || std::min({p[0].x, p[1].x, p[2].x}) > hi.x ||
                std::max({p[0].y, p[1].y, p[2].y}) < lo.y || std::min({p[0].y, p[1].y, p[2].y}) > hi.y ||
                std::max({p[0].z, p[1].z, p[2].z}) < lo.z || std::min({p[0].z, p[1].z, p[2].z}) > hi.z)
                continue;
            V3 n = cross(sub(p[1], p[0]), sub(p[2], p[0]));
            float nl = len(n);
            if (nl <= 0) continue;
            n = mul(n, 1.0f / nl);
            V3 centroid = mul(add(add(p[0], p[1]), p[2]), 1.0f / 3.0f);
            V3 toEye = sub(eye, centroid);
            float ndv = std::fabs(dot(n, toEye)) / std::max(len(toEye), 1e-9f);
            float facing = std::clamp(ndv / 0.08f, 0.0f, 1.0f);
            facing = facing * facing * (3 - 2 * facing);
            if (facing <= 0) continue;

            float u[3], v[3];
            for (int k = 0; k < 3; k++) {
                u[k] = surf.uvs[idx[k] * 2] * W;
                v[k] = surf.uvs[idx[k] * 2 + 1] * H;
            }
            float area = (u[1] - u[0]) * (v[2] - v[0]) - (u[2] - u[0]) * (v[1] - v[0]);
            if (std::fabs(area) < 1e-9f) continue;
            // Texels whose centers are up to ~0.75 texel outside the triangle count too, so seams don't show.
            float m[3];
            for (int k = 0; k < 3; k++) {
                float el = std::hypot(u[(k + 2) % 3] - u[(k + 1) % 3], v[(k + 2) % 3] - v[(k + 1) % 3]);
                m[k] = -0.75f * el / std::fabs(area);
            }
            int x0 = int(std::floor(std::min({u[0], u[1], u[2]}) - 1)), x1 = int(std::ceil(std::max({u[0], u[1], u[2]}) + 1));
            int y0 = int(std::floor(std::min({v[0], v[1], v[2]}) - 1)), y1 = int(std::ceil(std::max({v[0], v[1], v[2]}) + 1));
            if (x1 - x0 > 4 * W || y1 - y0 > 4 * H) continue;

            Stroke::Target* target = nullptr;
            PixelRect* rect = nullptr;
            for (int ty = y0; ty < y1; ty++)
                for (int tx = x0; tx < x1; tx++) {
                    float cx = tx + 0.5f, cy = ty + 0.5f;
                    float b0 = ((u[1] - cx) * (v[2] - cy) - (u[2] - cx) * (v[1] - cy)) / area;
                    float b1 = ((u[2] - cx) * (v[0] - cy) - (u[0] - cx) * (v[2] - cy)) / area;
                    float b2 = 1.0f - b0 - b1;
                    if (b0 < m[0] || b1 < m[1] || b2 < m[2]) continue;
                    b0 = std::max(b0, 0.0f); b1 = std::max(b1, 0.0f); b2 = std::max(b2, 0.0f);
                    float bs = b0 + b1 + b2;
                    V3 w = mul(add(add(mul(p[0], b0), mul(p[1], b1)), mul(p[2], b2)), 1.0f / bs);
                    float d = segmentDistance(w, a, b) / r;
                    if (d >= 1.0f) continue;
                    float cov = falloff(d) * facing;
                    if (cov <= 0) continue;

                    float c[4];
                    transform(s.view.viewProjection, w, c);
                    if (c[3] <= 1e-6f) continue;
                    int sx = int((c[0] / c[3] * 0.5f + 0.5f) * s.dw), sy = int((0.5f - c[1] / c[3] * 0.5f) * s.dh);
                    if (sx < 0 || sy < 0 || sx >= s.dw || sy >= s.dh) continue;
                    float stored = s.depth[size_t(sy) * s.dw + sx];
                    if (stored > 0) {
                        float tol = 2.5f * depthPixel * c[3] / std::max(ndv, 0.2f) + 0.0002f * c[3];
                        if (c[3] > 1.0f / stored + tol) continue;
                    }

                    if (!target) {
                        target = &s.targets[surf.texture];
                        if (target->mask.empty()) target->mask.assign(size_t(W) * H, 0);
                        rect = &touched[surf.texture];
                    }
                    int wx = wrap(tx, W), wy = wrap(ty, H);
                    uint8_t& mk = target->mask[size_t(wy) * W + wx];
                    uint8_t cv = uint8_t(std::min(cov * 255.0f + 0.5f, 255.0f));
                    if (cv > mk) {
                        mk = cv;
                        rect->add({wx, wy, wx + 1, wy + 1});
                    }
                }
        }
    }

    // Layer pixels = what was there before the stroke, with the brush color over it by the stroke's coverage.
    for (auto& [ti, r] : touched) {
        if (r.empty()) continue;
        Texture& tex = *textures_[ti];
        Stroke::Target& target = s.targets[ti];
        Layer& layer = *s.layer;
        auto& px = layerPixels(layer, ti);
        layer.lastTexture = ti;
        int tilesX = (tex.width + kTile - 1) / kTile;
        for (int ty = r.y0 / kTile; ty <= (r.y1 - 1) / kTile; ty++)
            for (int tx = r.x0 / kTile; tx <= (r.x1 - 1) / kTile; tx++) {
                int key = ty * tilesX + tx;
                int bx0 = tx * kTile, by0 = ty * kTile;
                int bw = std::min(kTile, tex.width - bx0), bh = std::min(kTile, tex.height - by0);
                auto it = target.before.find(key);
                if (it == target.before.end()) {
                    std::vector<uint8_t> copy(size_t(bw) * bh * 4);
                    for (int y = 0; y < bh; y++)
                        std::memcpy(copy.data() + size_t(y) * bw * 4, px.data() + (size_t(by0 + y) * tex.width + bx0) * 4, size_t(bw) * 4);
                    it = target.before.emplace(key, std::move(copy)).first;
                }
                int x0 = std::max(r.x0, bx0), x1 = std::min(r.x1, bx0 + bw);
                int y0 = std::max(r.y0, by0), y1 = std::min(r.y1, by0 + bh);
                for (int y = y0; y < y1; y++)
                    for (int x = x0; x < x1; x++) {
                        uint8_t mk = target.mask[size_t(y) * tex.width + x];
                        if (!mk) continue;
                        uint8_t* dst = px.data() + (size_t(y) * tex.width + x) * 4;
                        std::memcpy(dst, it->second.data() + (size_t(y - by0) * bw + (x - bx0)) * 4, 4);
                        over(dst, s.color, mk / 255.0f);
                    }
            }
        composite(ti, r);
    }
    if (!touched.empty()) version_++;
}

void Painter::restoreStroke() {
    Stroke& s = *stroke_;
    for (auto& [ti, target] : s.targets) {
        Texture& tex = *textures_[ti];
        auto& px = layerPixels(*s.layer, ti);
        int tilesX = (tex.width + kTile - 1) / kTile;
        PixelRect all;
        for (auto& [key, tile] : target.before) {
            int bx0 = (key % tilesX) * kTile, by0 = (key / tilesX) * kTile;
            int bw = std::min(kTile, tex.width - bx0), bh = std::min(kTile, tex.height - by0);
            for (int y = 0; y < bh; y++)
                std::memcpy(px.data() + (size_t(by0 + y) * tex.width + bx0) * 4, tile.data() + size_t(y) * bw * 4, size_t(bw) * 4);
            all.add({bx0, by0, bx0 + bw, by0 + bh});
        }
        composite(ti, all);
    }
    version_++;
}

void Painter::cancelStroke() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!stroke_) return;
    restoreStroke();
    stroke_.reset();
}

void Painter::endStroke() {
    std::unique_ptr<Stroke> s;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        s = std::move(stroke_);
    }
    if (!s || s->targets.empty()) return;

    // One undo step: the changed tiles before and after, for every texture the stroke reached.
    struct Change {
        int texture;
        Tiles before, after;
    };
    auto changes = std::make_shared<std::vector<Change>>();
    size_t bytes = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& [ti, target] : s->targets) {
            Texture& tex = *textures_[ti];
            auto& px = layerPixels(*s->layer, ti);
            int tilesX = (tex.width + kTile - 1) / kTile;
            Change c{ti, std::move(target.before), {}};
            for (auto& [key, tile] : c.before) {
                int bx0 = (key % tilesX) * kTile, by0 = (key / tilesX) * kTile;
                int bw = std::min(kTile, tex.width - bx0), bh = std::min(kTile, tex.height - by0);
                std::vector<uint8_t> now(size_t(bw) * bh * 4);
                for (int y = 0; y < bh; y++)
                    std::memcpy(now.data() + size_t(y) * bw * 4, px.data() + (size_t(by0 + y) * tex.width + bx0) * 4, size_t(bw) * 4);
                bytes += tile.size() * 2;
                c.after.emplace(key, std::move(now));
            }
            changes->push_back(std::move(c));
        }
    }
    std::shared_ptr<Layer> layer = s->layer;
    auto apply = [this, layer, changes](bool after) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (Change& c : *changes) {
            if (c.texture >= int(textures_.size())) continue;
            Texture& tex = *textures_[c.texture];
            auto& px = layerPixels(*layer, c.texture);
            int tilesX = (tex.width + kTile - 1) / kTile;
            PixelRect all;
            for (auto& [key, tile] : after ? c.after : c.before) {
                int bx0 = (key % tilesX) * kTile, by0 = (key / tilesX) * kTile;
                int bw = std::min(kTile, tex.width - bx0), bh = std::min(kTile, tex.height - by0);
                for (int y = 0; y < bh; y++)
                    std::memcpy(px.data() + (size_t(by0 + y) * tex.width + bx0) * 4, tile.data() + size_t(y) * bw * 4, size_t(bw) * 4);
                all.add({bx0, by0, bx0 + bw, by0 + bh});
            }
            composite(c.texture, all);
        }
        version_++;
    };
    history_.push({[apply] { apply(false); }, [apply] { apply(true); }, bytes});
}

}  // namespace avi

namespace avi {

void Painter::markAllChanged() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& tex : textures_) tex->changed = {0, 0, tex->width, tex->height};
}

// ------------------------------------------------------------------ exchange with Unity

int Painter::textureWidth(int t) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return t >= 0 && t < int(textures_.size()) ? textures_[t]->width : 0;
}

int Painter::textureHeight(int t) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return t >= 0 && t < int(textures_.size()) ? textures_[t]->height : 0;
}

std::vector<uint8_t> Painter::compositeImage(int t) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (t < 0 || t >= int(textures_.size())) return {};
    return textures_[t]->composite;
}

std::vector<uint8_t> Painter::layerImage(int layer, int t) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (layer < 0 || layer >= int(layers_.size()) || t < 0 || t >= int(layers_[layer]->pixels.size())) return {};
    return layers_[layer]->pixels[t];
}

void Painter::importLayers(const std::vector<bool>& visible, const std::vector<std::vector<std::vector<uint8_t>>>& images) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (layers_.empty()) layers_.push_back(std::make_shared<Layer>());
    layers_.resize(1);
    for (const auto& perTexture : images) {
        auto layer = std::make_shared<Layer>();
        layer->pixels.resize(textures_.size());
        for (size_t t = 0; t < textures_.size() && t < perTexture.size(); t++) {
            size_t bytes = size_t(textures_[t]->width) * textures_[t]->height * 4;
            if (perTexture[t].size() != bytes) continue;
            layer->pixels[t] = perTexture[t];
            if (layer->lastTexture < 0) layer->lastTexture = int(t);
        }
        layers_.push_back(std::move(layer));
    }
    for (size_t k = 0; k < layers_.size() && k < visible.size(); k++) layers_[k]->visible = visible[k];
    active_ = int(layers_.size()) - 1;
    stroke_.reset();
    compositeAll();
}

// ------------------------------------------------------------------ saving

namespace {
constexpr uint32_t kMagic = 0x50495641;  // "AVIP"
constexpr uint32_t kVersion = 1;

void put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; i++) out.push_back(uint8_t(v >> (i * 8)));
}

bool get32(const std::vector<uint8_t>& in, size_t& at, uint32_t& v) {
    if (at + 4 > in.size()) return false;
    v = 0;
    for (int i = 0; i < 4; i++) v |= uint32_t(in[at + i]) << (i * 8);
    at += 4;
    return true;
}
}  // namespace

bool Painter::save(const char* path) const {
    std::vector<uint8_t> out;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        put32(out, kMagic);
        put32(out, kVersion);
        put32(out, uint32_t(textures_.size()));
        for (auto& t : textures_) { put32(out, uint32_t(t->width)); put32(out, uint32_t(t->height)); }
        put32(out, uint32_t(layers_.size()));
        put32(out, uint32_t(active_));
        for (auto& layer : layers_) {
            put32(out, layer->visible ? 1 : 0);
            put32(out, uint32_t(layer->lastTexture));
            for (size_t t = 0; t < textures_.size(); t++) {
                const std::vector<uint8_t>* px = t < layer->pixels.size() ? &layer->pixels[t] : nullptr;
                if (!px || px->empty()) { put32(out, 0); continue; }
                uLongf size = compressBound(uLong(px->size()));
                std::vector<uint8_t> z(size);
                if (compress2(z.data(), &size, px->data(), uLong(px->size()), 3) != Z_OK) return false;
                put32(out, uint32_t(size));
                out.insert(out.end(), z.begin(), z.begin() + long(size));
            }
        }
    }
    std::string tmp = std::string(path) + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    ok = std::fflush(f) == 0 && ok;
    ok = std::fclose(f) == 0 && ok;
    if (!ok || std::rename(tmp.c_str(), path) != 0) { std::remove(tmp.c_str()); return false; }
    return true;
}

bool Painter::load(const char* path) {
    std::vector<uint8_t> in;
    {
        FILE* f = std::fopen(path, "rb");
        if (!f) return false;
        uint8_t buf[1 << 16];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) in.insert(in.end(), buf, buf + n);
        std::fclose(f);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    size_t at = 0;
    uint32_t magic, version, count, layers, active;
    if (!get32(in, at, magic) || magic != kMagic || !get32(in, at, version) || version != kVersion) return false;
    if (!get32(in, at, count) || count != textures_.size()) return false;
    for (auto& t : textures_) {
        uint32_t w, h;
        if (!get32(in, at, w) || !get32(in, at, h) || int(w) != t->width || int(h) != t->height) return false;
    }
    if (!get32(in, at, layers) || !get32(in, at, active) || layers == 0 || layers > 1024) return false;
    std::vector<std::shared_ptr<Layer>> loaded;
    for (uint32_t l = 0; l < layers; l++) {
        auto layer = std::make_shared<Layer>();
        uint32_t visible, last;
        if (!get32(in, at, visible) || !get32(in, at, last)) return false;
        layer->visible = visible != 0;
        layer->lastTexture = int(last) < int(count) ? int(int32_t(last)) : -1;
        layer->pixels.resize(count);
        for (uint32_t t = 0; t < count; t++) {
            uint32_t size;
            if (!get32(in, at, size)) return false;
            if (!size) continue;
            if (at + size > in.size()) return false;
            uLongf raw = uLongf(textures_[t]->width) * textures_[t]->height * 4;
            layer->pixels[t].resize(raw);
            if (uncompress(layer->pixels[t].data(), &raw, in.data() + at, size) != Z_OK || raw != layer->pixels[t].size())
                return false;
            at += size;
        }
        loaded.push_back(std::move(layer));
    }
    layers_ = std::move(loaded);
    active_ = std::min(int(active), int(layers_.size()) - 1);
    stroke_.reset();
    compositeAll();
    return true;
}

}  // namespace avi
