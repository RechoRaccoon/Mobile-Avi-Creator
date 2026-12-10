// The painter's bridge: builds paintable surfaces from the loaded scene, runs strokes and layer edits, and keeps
// the GL textures in step with the painted composite.
#include <GLES3/gl3.h>
#include <jni.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "camera.h"
#include "png.h"
#include "history.h"
#include "paint.h"
#include "renderer.h"
#include "scene.h"
#include "third_party/stb_image.h"

namespace avi {
Renderer& renderer();
// The polygon selection, when the selection tools are built in (weak, so the painter works without them).
bool hasPolygonSelection() __attribute__((weak));
std::vector<uint8_t> polygonSelectionMask(int mesh) __attribute__((weak));
}  // namespace avi

namespace {

constexpr int kFlatTexture = 1024;  // size of the texture an untextured material gets so it can be painted

struct PaintScene {
    std::mutex mutex;
    std::shared_ptr<avi::Scene> scene;
    std::vector<std::vector<float>> uvs;            // per mesh, v flipped to the painter's rows
    std::vector<std::vector<uint8_t>> selection;    // per mesh, for the stroke in progress
    std::vector<unsigned> uploaded;                 // GL textures last written, to notice a new context
    size_t modelTextures = 0;                       // textures from the model; flat-color ones come after
};

avi::Painter& painter() {
    static avi::Painter p(avi::history());
    return p;
}

PaintScene& paintScene() {
    static PaintScene s;
    return s;
}

// Keeps the GL textures showing the composite. Render thread.
void hook() {
    static std::once_flag once;
    std::call_once(once, [] {
        avi::renderer().addBeforeDraw([](const avi::Scene* drawn, const std::vector<unsigned>& textures) {
            PaintScene& ps = paintScene();
            {
                std::lock_guard<std::mutex> lock(ps.mutex);
                if (!drawn || drawn != ps.scene.get()) return;
                if (ps.uploaded != textures) {
                    ps.uploaded = textures;
                    painter().markAllChanged();
                }
            }
            painter().takeChanges([&](int t, int w, int, const avi::PixelRect& r, const uint8_t* rgba) {
                if (t >= int(textures.size()) || !textures[t]) return;
                glBindTexture(GL_TEXTURE_2D, textures[t]);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                glPixelStorei(GL_UNPACK_ROW_LENGTH, w);
                glPixelStorei(GL_UNPACK_SKIP_PIXELS, r.x0);
                glPixelStorei(GL_UNPACK_SKIP_ROWS, r.y0);
                glTexSubImage2D(GL_TEXTURE_2D, 0, r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
                glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
                glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
                glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
                glGenerateMipmap(GL_TEXTURE_2D);
            });
        });
    });
}

bool hasUvs(const avi::Mesh& m) { return !m.uvs.empty() && m.uvs.size() == m.vertexCount() * 2; }

// Makes the loaded scene paintable: every painted material needs a texture, so an untextured one gets its flat
// color as a texture (it looks the same). Returns false when there is no model.
bool prepare() {
    hook();
    PaintScene& ps = paintScene();
    std::lock_guard<std::mutex> lock(ps.mutex);
    std::shared_ptr<avi::Scene> s = avi::renderer().scene();
    if (s && s == ps.scene) return true;
    ps.scene.reset();
    ps.uvs.clear();
    ps.uploaded.clear();
    painter().reset();
    avi::history().clear();
    if (!s) return false;
    ps.modelTextures = s->textures.size();

    std::vector<char> flat(s->materials.size(), 0);
    bool anyFlat = false;
    for (const avi::Mesh& m : s->meshes) {
        if (!hasUvs(m)) continue;
        for (const avi::Submesh& part : m.submeshes)
            if (part.material >= 0 && part.material < int(s->materials.size()) && s->materials[part.material].texture < 0) {
                flat[part.material] = 1;
                anyFlat = true;
            }
    }
    if (anyFlat) {
        auto copy = std::make_shared<avi::Scene>(*s);
        for (size_t i = 0; i < flat.size(); i++) {
            if (!flat[i]) continue;
            avi::Material& mat = copy->materials[i];
            avi::Texture tex;
            tex.name = mat.name;
            tex.width = tex.height = kFlatTexture;
            uint8_t c[4];
            for (int k = 0; k < 4; k++) c[k] = uint8_t(std::lround(std::fmin(std::fmax(mat.color[k], 0.0f), 1.0f) * 255.0f));
            tex.rgba.resize(size_t(kFlatTexture) * kFlatTexture * 4);
            for (size_t p = 0; p < tex.rgba.size(); p += 4) std::copy(c, c + 4, &tex.rgba[p]);
            mat.texture = int(copy->textures.size());
            copy->textures.push_back(std::move(tex));
        }
        avi::renderer().setScene(copy);
        s = copy;
    }

    for (const avi::Texture& t : s->textures) painter().addTexture(t.width, t.height, t.rgba.empty() ? nullptr : t.rgba.data());
    ps.uvs.resize(s->meshes.size());
    for (size_t i = 0; i < s->meshes.size(); i++) {
        const avi::Mesh& m = s->meshes[i];
        if (!hasUvs(m)) continue;
        // The scene keeps FBX uvs (v up) and draws rows top first; the painter wants row = v * height.
        ps.uvs[i] = m.uvs;
        for (size_t k = 1; k < ps.uvs[i].size(); k += 2) ps.uvs[i][k] = 1.0f - ps.uvs[i][k];
    }
    ps.scene = s;
    return true;
}

// The visible, paintable parts of the model, limited to the polygon selection when there is one.
std::vector<avi::PaintSurface> surfaces() {
    PaintScene& ps = paintScene();
    std::lock_guard<std::mutex> lock(ps.mutex);
    std::vector<avi::PaintSurface> out;
    if (!ps.scene) return out;
    const avi::Scene& s = *ps.scene;
    bool limited = avi::hasPolygonSelection && avi::polygonSelectionMask && avi::hasPolygonSelection();
    ps.selection.assign(s.meshes.size(), {});
    for (size_t i = 0; i < s.meshes.size(); i++) {
        const avi::Mesh& m = s.meshes[i];
        if (!m.visible || ps.uvs[i].empty()) continue;
        if (limited) {
            ps.selection[i] = avi::polygonSelectionMask(int(i));
            ps.selection[i].resize(m.triangleCount(), 0);  // nothing of this mesh selected: paint nothing on it
        }
        for (const avi::Submesh& part : m.submeshes) {
            if (part.material < 0 || part.material >= int(s.materials.size())) continue;
            int tex = s.materials[part.material].texture;
            if (tex < 0) continue;
            avi::PaintSurface surf;
            surf.positions = m.positions.data();
            surf.uvs = ps.uvs[i].data();
            surf.indices = m.indices.data() + part.firstIndex;
            surf.vertexCount = uint32_t(m.vertexCount());
            surf.triangleCount = part.indexCount / 3;
            surf.texture = tex;
            if (limited) surf.selected = ps.selection[i].data() + part.firstIndex / 3;
            out.push_back(surf);
        }
    }
    return out;
}

// Every visible paintable part, without the selection, for finding the surface under the cursor.
const std::vector<avi::PaintSurface>& cursorSurfaces() {
    static std::vector<avi::PaintSurface> out;
    out.clear();
    PaintScene& ps = paintScene();
    std::lock_guard<std::mutex> lock(ps.mutex);
    if (!ps.scene) return out;
    const avi::Scene& s = *ps.scene;
    for (size_t i = 0; i < s.meshes.size(); i++) {
        const avi::Mesh& m = s.meshes[i];
        if (!m.visible || ps.uvs[i].empty()) continue;
        avi::PaintSurface surf;
        surf.positions = m.positions.data();
        surf.uvs = ps.uvs[i].data();
        surf.indices = m.indices.data();
        surf.vertexCount = uint32_t(m.vertexCount());
        surf.triangleCount = uint32_t(m.triangleCount());
        out.push_back(surf);
    }
    return out;
}

}  // namespace

#define AVI_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_rechoraccoon_avicreator_Core_##name

// ---- strokes. UI thread.

// The camera as it is now.
static avi::PaintView currentView(int width, int height) {
    avi::PaintView view;
    avi::renderer().viewProjection(view.viewProjection);
    avi::Camera cam;
    cam.state = avi::renderer().camera();
    cam.eye(view.eye);
    view.width = width;
    view.height = height;
    // Per pixel of the view as the user sees it, which is turned sideways when the phone is.
    view.pixelAngle = 2.0f * std::tan(avi::Camera::kFov * 0.5f) / float(std::max(avi::renderer().uprightHeight(), 1));
    return view;
}

// The model's longest side. Brush sizes are a fraction of it, so any model scale (meters, centimeters) feels the same.
static float modelSize() {
    PaintScene& ps = paintScene();
    std::lock_guard<std::mutex> lock(ps.mutex);
    if (!ps.scene) return 1.0f;
    float m = 0.0f;
    for (int k = 0; k < 3; k++) m = std::max(m, ps.scene->boundsMax[k] - ps.scene->boundsMin[k]);
    return std::isfinite(m) && m > 0.0f ? m : 1.0f;
}

// ---- strokes. UI thread. size is the brush diameter as a fraction of the model's size.

AVI_JNI(jboolean, paintBegin)(JNIEnv*, jclass, jfloat x, jfloat y, jint width, jint height, jint argb, jfloat size) {
    if (!prepare() || width <= 0 || height <= 0) return JNI_FALSE;
    avi::PaintView view = currentView(width, height);
    uint32_t c = uint32_t(argb);
    uint32_t rgba = (c << 8) | (c >> 24);
    return painter().beginStroke(surfaces(), view, x, y, rgba, size * modelSize() * 0.5f) ? JNI_TRUE : JNI_FALSE;
}

// The brush as it lies on the surface under a screen point: a ring of screen points (x, y pairs), or null when the
// point misses the model.
AVI_JNI(jfloatArray, paintCursor)(JNIEnv* env, jclass, jfloat x, jfloat y, jint width, jint height, jfloat size) {
    constexpr int kPoints = 48;
    if (width <= 0 || height <= 0 || !prepare()) return nullptr;
    avi::PaintView view = currentView(width, height);
    float p[3], n[3];
    if (!avi::pickSurface(cursorSurfaces(), view, x, y, p, n)) return nullptr;
    float r = size * modelSize() * 0.5f;
    // Two directions along the surface.
    float a[3] = {std::fabs(n[0]) < 0.9f ? 1.0f : 0.0f, std::fabs(n[0]) < 0.9f ? 0.0f : 1.0f, 0.0f};
    float t1[3] = {a[1] * n[2] - a[2] * n[1], a[2] * n[0] - a[0] * n[2], a[0] * n[1] - a[1] * n[0]};
    float l = std::sqrt(t1[0] * t1[0] + t1[1] * t1[1] + t1[2] * t1[2]);
    for (float& v : t1) v /= l;
    float t2[3] = {n[1] * t1[2] - n[2] * t1[1], n[2] * t1[0] - n[0] * t1[2], n[0] * t1[1] - n[1] * t1[0]};
    const float* m = view.viewProjection;
    std::vector<float> out(kPoints * 2);
    for (int i = 0; i < kPoints; i++) {
        float ang = 6.2831853f * i / kPoints, cs = std::cos(ang) * r, sn = std::sin(ang) * r;
        float q[3];
        for (int k = 0; k < 3; k++) q[k] = p[k] + t1[k] * cs + t2[k] * sn + n[k] * r * 0.02f;
        float cx = m[0] * q[0] + m[4] * q[1] + m[8] * q[2] + m[12];
        float cy = m[1] * q[0] + m[5] * q[1] + m[9] * q[2] + m[13];
        float cw = m[3] * q[0] + m[7] * q[1] + m[11] * q[2] + m[15];
        if (cw <= 1e-6f) return nullptr;
        out[i * 2] = (cx / cw * 0.5f + 0.5f) * width;
        out[i * 2 + 1] = (0.5f - cy / cw * 0.5f) * height;
    }
    jfloatArray arr = env->NewFloatArray(jsize(out.size()));
    if (arr) env->SetFloatArrayRegion(arr, 0, jsize(out.size()), out.data());
    return arr;
}

// The brush diameter in pixels, as it looks at the middle of the model with the camera as it is now.
AVI_JNI(jfloat, paintBrushPixels)(JNIEnv*, jclass, jint height, jfloat size) {
    if (height <= 0 || !prepare()) return 0.0f;
    avi::PaintView view = currentView(1, height);
    float d = std::max(avi::renderer().camera().distance, 1e-6f);
    return size * modelSize() / (view.pixelAngle * d);
}

AVI_JNI(void, paintMove)(JNIEnv*, jclass, jfloat x, jfloat y) { painter().strokeTo(x, y); }
AVI_JNI(void, paintEnd)(JNIEnv*, jclass) { painter().endStroke(); }
AVI_JNI(void, paintCancel)(JNIEnv*, jclass) { painter().cancelStroke(); }

// ---- layers. UI thread.

AVI_JNI(jint, layerCount)(JNIEnv*, jclass) { prepare(); return painter().layerCount(); }
AVI_JNI(jint, activeLayer)(JNIEnv*, jclass) { return painter().activeLayer(); }
AVI_JNI(void, setActiveLayer)(JNIEnv*, jclass, jint i) { painter().setActiveLayer(i); }
AVI_JNI(jboolean, layerVisible)(JNIEnv*, jclass, jint i) { return painter().layerVisible(i) ? JNI_TRUE : JNI_FALSE; }
AVI_JNI(void, setLayerVisible)(JNIEnv*, jclass, jint i, jboolean v) { painter().setLayerVisible(i, v); }
AVI_JNI(void, addLayer)(JNIEnv*, jclass) { if (prepare()) painter().addLayer(); }
AVI_JNI(void, deleteLayer)(JNIEnv*, jclass, jint i) { painter().deleteLayer(i); }
AVI_JNI(void, moveLayer)(JNIEnv*, jclass, jint from, jint to) { painter().moveLayer(from, to); }
AVI_JNI(jint, paintVersion)(JNIEnv*, jclass) { return jint(painter().version()); }

// A size x size ARGB preview of a layer.
AVI_JNI(jintArray, layerThumbnail)(JNIEnv* env, jclass, jint layer, jint size) {
    if (size <= 0) return nullptr;
    std::vector<uint8_t> px(size_t(size) * size * 4);
    painter().thumbnail(layer, size, px.data());
    std::vector<jint> out(size_t(size) * size);
    for (size_t i = 0; i < out.size(); i++) {
        const uint8_t* p = &px[i * 4];
        out[i] = jint((uint32_t(p[3]) << 24) | (uint32_t(p[0]) << 16) | (uint32_t(p[1]) << 8) | p[2]);
    }
    jintArray a = env->NewIntArray(jsize(out.size()));
    if (a) env->SetIntArrayRegion(a, 0, jsize(out.size()), out.data());
    return a;
}

// ---- history, shared by every tool. UI thread.

AVI_JNI(jboolean, undo)(JNIEnv*, jclass) { return avi::history().undo() ? JNI_TRUE : JNI_FALSE; }
AVI_JNI(jboolean, redo)(JNIEnv*, jclass) { return avi::history().redo() ? JNI_TRUE : JNI_FALSE; }

// ---- saving. Any thread.

AVI_JNI(jboolean, paintSave)(JNIEnv* env, jclass, jstring jpath) {
    if (!paintScene().scene) return JNI_FALSE;
    const char* c = env->GetStringUTFChars(jpath, nullptr);
    bool ok = painter().save(c);
    env->ReleaseStringUTFChars(jpath, c);
    return ok ? JNI_TRUE : JNI_FALSE;
}

// Makes the model just loaded paintable and puts back its saved layers, if any.
AVI_JNI(jboolean, paintLoad)(JNIEnv* env, jclass, jstring jpath) {
    if (!prepare()) return JNI_FALSE;
    const char* c = env->GetStringUTFChars(jpath, nullptr);
    bool ok = painter().load(c);
    env->ReleaseStringUTFChars(jpath, c);
    return ok ? JNI_TRUE : JNI_FALSE;
}

// ---- exchange with Unity (.mavi files). Any thread.

namespace {

std::string jstr(JNIEnv* env, jstring s) {
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out(c);
    env->ReleaseStringUTFChars(s, c);
    return out;
}

bool readBytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

bool writeBytes(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    return bool(f);
}

bool anyPaint(const std::vector<uint8_t>& px) {
    for (size_t i = 3; i < px.size(); i += 4)
        if (px[i]) return true;
    return false;
}

}  // namespace

// Puts back the layers a .mavi file brought from Unity: layers/info.txt (one line per layer, 1 visible) and
// layers/{k}_{t}.png for layer k on texture t. The bottom layer is the textures themselves. Call after paintLoad.
AVI_JNI(jboolean, paintImportLayers)(JNIEnv* env, jclass, jstring jfolder) {
    if (!prepare()) return JNI_FALSE;
    std::string folder = jstr(env, jfolder) + "/layers/";
    std::ifstream info(folder + "info.txt");
    if (!info) return JNI_FALSE;
    std::vector<bool> visible;
    std::string line;
    while (std::getline(info, line))
        if (line.find_first_not_of(" \r\t") != std::string::npos) visible.push_back(line.find('0') == std::string::npos);
    if (visible.size() < 2) return JNI_FALSE;

    avi::Painter& p = painter();
    int textures = p.textureCount();
    std::vector<std::vector<std::vector<uint8_t>>> images(visible.size() - 1, std::vector<std::vector<uint8_t>>(textures));
    for (size_t k = 1; k < visible.size(); k++)
        for (int t = 0; t < textures; t++) {
            std::vector<uint8_t> bytes;
            if (!readBytes(folder + std::to_string(k) + "_" + std::to_string(t) + ".png", bytes)) continue;
            int w = 0, h = 0, comp = 0;
            stbi_uc* px = stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &comp, 4);
            if (!px) continue;
            if (w == p.textureWidth(t) && h == p.textureHeight(t)) images[k - 1][t].assign(px, px + size_t(w) * h * 4);
            stbi_image_free(px);
        }
    p.importLayers(visible, images);
    return JNI_TRUE;
}

// Writes the paint for Unity into a folder: textures.txt (per texture "model-texture material changed", -1 for
// none), info.txt (per layer, 1 visible), and for each changed texture {t}.png (as it looks) and {k}_{t}.png per layer.
AVI_JNI(jboolean, paintExport)(JNIEnv* env, jclass, jstring jfolder) {
    if (!prepare()) return JNI_FALSE;
    std::string folder = jstr(env, jfolder) + "/";
    mkdir(folder.c_str(), 0700);
    std::shared_ptr<avi::Scene> s;
    size_t model;
    {
        PaintScene& ps = paintScene();
        std::lock_guard<std::mutex> lock(ps.mutex);
        s = ps.scene;
        model = ps.modelTextures;
    }
    if (!s) return JNI_FALSE;
    avi::Painter& p = painter();
    int layers = p.layerCount();
    int textures = p.textureCount();

    std::ostringstream info, list;
    for (int k = 0; k < layers; k++) info << (p.layerVisible(k) ? 1 : 0) << '\n';
    for (int t = 0; t < textures; t++) {
        int material = -1;
        for (size_t m = 0; m < s->materials.size(); m++)
            if (s->materials[m].texture == t) { material = int(m); break; }
        bool changed = !p.layerVisible(0);
        std::vector<uint8_t> base = p.layerImage(0, t);
        if (t < int(s->textures.size()) && base != s->textures[t].rgba) changed = true;
        for (int k = 1; k < layers && !changed; k++) changed = anyPaint(p.layerImage(k, t));
        list << (size_t(t) < model ? t : -1) << ' ' << material << ' ' << (changed ? 1 : 0) << '\n';
        if (!changed) continue;

        int w = p.textureWidth(t), h = p.textureHeight(t);
        std::vector<uint8_t> composite = p.compositeImage(t);
        if (!writeBytes(folder + std::to_string(t) + ".png", avi::encodePng(w, h, composite.data()))) return JNI_FALSE;
        for (int k = 0; k < layers; k++) {
            std::vector<uint8_t> px = k == 0 ? std::move(base) : p.layerImage(k, t);
            if (px.empty() || (k > 0 && !anyPaint(px))) continue;
            if (!writeBytes(folder + std::to_string(k) + "_" + std::to_string(t) + ".png", avi::encodePng(w, h, px.data())))
                return JNI_FALSE;
        }
    }
    std::string i = info.str(), l = list.str();
    return writeBytes(folder + "info.txt", {i.begin(), i.end()}) && writeBytes(folder + "textures.txt", {l.begin(), l.end()})
        ? JNI_TRUE : JNI_FALSE;
}
