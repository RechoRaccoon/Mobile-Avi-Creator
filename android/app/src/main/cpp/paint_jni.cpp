// The painter's bridge: builds paintable surfaces from the loaded scene, runs strokes and layer edits, and keeps
// the GL textures in step with the painted composite.
#include <GLES3/gl3.h>
#include <jni.h>

#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "camera.h"
#include "history.h"
#include "paint.h"
#include "renderer.h"
#include "scene.h"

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

}  // namespace

#define AVI_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_rechoraccoon_avicreator_Core_##name

// ---- strokes. UI thread.

AVI_JNI(jboolean, paintBegin)(JNIEnv*, jclass, jfloat x, jfloat y, jint width, jint height, jint argb, jfloat radiusPx) {
    if (!prepare() || width <= 0 || height <= 0) return JNI_FALSE;
    avi::PaintView view;
    avi::renderer().viewProjection(view.viewProjection);
    avi::Camera cam;
    cam.state = avi::renderer().camera();
    cam.eye(view.eye);
    view.width = width;
    view.height = height;
    view.pixelAngle = 2.0f * std::tan(avi::Camera::kFov * 0.5f) / float(height);
    uint32_t c = uint32_t(argb);
    uint32_t rgba = (c << 8) | (c >> 24);
    return painter().beginStroke(surfaces(), view, x, y, rgba, radiusPx) ? JNI_TRUE : JNI_FALSE;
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
