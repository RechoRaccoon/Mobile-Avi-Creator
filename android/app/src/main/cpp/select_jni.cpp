// Bridge for the Select and Polygon tools: owns the selection of the open model, its overlay, and Hide Mesh.
#include <EGL/egl.h>
#include <jni.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "history.h"
#include "pick.h"
#include "renderer.h"
#include "scene.h"
#include "select_tool.h"
#include "selection.h"
#include "selection_access.h"
#include "selection_overlay.h"

namespace avi { Renderer& renderer(); }

namespace {

// kind values shared with Kotlin: 0 another tool, 1 Select (meshes), 2 Polygon.
constexpr int kNone = 0, kMeshes = 1, kPolygons = 2;

struct Service {
    std::mutex mutex;                        // guards scene, geometry, tool against the GL thread's overlay
    std::shared_ptr<avi::Scene> scene;       // keeps the arrays geometry points into alive
    std::vector<avi::MeshGeometry> geometry;
    std::vector<std::vector<int>> submeshStarts;
    uint64_t geometryVersion = 0;
    avi::Selection selection;
    avi::SelectTool tool;
    std::atomic<int> kind{kNone};
    // Overlay state, GL thread only.
    avi::SelectionOverlay overlay;
    EGLContext context = EGL_NO_CONTEXT;
};

void applyVisibility(Service& s);

Service& service() {
    static Service* s = [] {
        auto* svc = new Service();
        avi::renderer().addOverlay([svc](const float vp[16]) {
            EGLContext c = eglGetCurrentContext();
            if (c != svc->context) {  // a new GL context: the old buffers are gone
                svc->overlay.surfaceCreated();
                svc->context = c;
            }
            std::lock_guard<std::mutex> l(svc->mutex);
            if (!svc->scene) return;
            svc->overlay.draw(vp, svc->geometry, svc->geometryVersion, svc->selection, svc->kind.load(),
                              svc->tool.hoverMesh(), svc->tool.hoverTriangle());
        });
        // Every selection change and hide is one step of the app's shared undo history.
        svc->selection.setStepSink([svc](const avi::Selection::State& before, const avi::Selection::State& after) {
            auto restore = [svc](const avi::Selection::State& state) {
                std::lock_guard<std::mutex> l(svc->mutex);
                svc->selection.restore(state);
                svc->tool.clearHover();
                applyVisibility(*svc);
            };
            avi::History::Step step;
            step.undo = [restore, before] { restore(before); };
            step.redo = [restore, after] { restore(after); };
            step.bytes = before.bytes() + after.bytes();
            avi::history().push(std::move(step));
        });
        return svc;
    }();
    return *s;
}

// Follows the renderer's scene: a new scene object means new geometry, so the selection starts over.
void sync(Service& s) {
    std::shared_ptr<avi::Scene> scene = avi::renderer().scene();
    if (scene == s.scene) return;
    s.scene = scene;
    s.geometry.clear();
    s.submeshStarts.clear();
    if (scene) {
        s.geometry.resize(scene->meshes.size());
        s.submeshStarts.resize(scene->meshes.size());
        for (size_t i = 0; i < scene->meshes.size(); i++) {
            const avi::Mesh& m = scene->meshes[i];
            avi::MeshGeometry& g = s.geometry[i];
            g.positions = m.positions.data();
            g.vertexCount = int(m.vertexCount());
            g.uvs = m.uvs.size() == m.vertexCount() * 2 ? m.uvs.data() : nullptr;
            g.indices = m.indices.data();
            g.triangleCount = int(m.triangleCount());
            auto& starts = s.submeshStarts[i];
            for (const avi::Submesh& sm : m.submeshes) starts.push_back(int(sm.firstIndex / 3));
            starts.push_back(g.triangleCount);
            if (starts.size() >= 2) {
                g.submeshStart = starts.data();
                g.submeshCount = int(starts.size()) - 1;
            }
        }
    }
    s.selection.reset(s.geometry);
    s.tool.clearHover();
    s.geometryVersion++;
}

// Shows exactly the meshes the selection doesn't hide.
void applyVisibility(Service& s) {
    for (size_t i = 0; i < s.geometry.size(); i++)
        avi::renderer().setMeshVisible(int(i), !s.selection.meshHidden(int(i)));
}

// Ray through a point of the view, x and y from 0 to 1 starting top left, by unprojecting with the frame's matrix.
bool ray(float x, float y, float origin[3], float dir[3]) {
    float m[16];
    avi::renderer().viewProjection(m);
    // Inverse of a column-major 4x4.
    float inv[16];
    inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (det == 0.0f) return false;
    float nx = x * 2.0f - 1.0f, ny = 1.0f - y * 2.0f;
    float p[2][3];
    for (int k = 0; k < 2; k++) {
        float nz = k == 0 ? -1.0f : 1.0f, w = 0.0f, v[3];
        for (int r = 0; r < 3; r++) v[r] = inv[r] * nx + inv[4 + r] * ny + inv[8 + r] * nz + inv[12 + r];
        w = inv[3] * nx + inv[7] * ny + inv[11] * nz + inv[15];
        if (w == 0.0f) return false;
        for (int r = 0; r < 3; r++) p[k][r] = v[r] / w;
    }
    float len = 0.0f;
    for (int r = 0; r < 3; r++) { origin[r] = p[0][r]; dir[r] = p[1][r] - p[0][r]; len += dir[r] * dir[r]; }
    if (len <= 0.0f) return false;
    len = 1.0f / std::sqrt(len);
    for (int r = 0; r < 3; r++) dir[r] *= len;
    return true;
}

avi::SelectKind kindOf(int kind) { return kind == kMeshes ? avi::SelectKind::Meshes : avi::SelectKind::Polygons; }

}  // namespace

namespace avi {

bool hasPolygonSelection() {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    return s.selection.anyPolygonSelected();
}

std::vector<uint8_t> polygonSelectionMask(int mesh) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    return s.selection.polygonMask(mesh);
}

uint64_t selectionVersion() {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    return s.selection.version();
}

}  // namespace avi

#define AVI_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_rechoraccoon_avicreator_Core_##name

// The selected tool, so the overlay only shows while a selecting tool is out.
AVI_JNI(void, selectSetTool)(JNIEnv*, jclass, jint kind) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    if (kind != s.kind.load()) {
        s.tool.release(s.selection);
        s.tool.clearHover();
    }
    s.kind = kind;
}

// how: 0 replace (click), 1 toggle (Shift+click), 2 tap (touch: toggles one part). x, y from 0 to 1, top left first.
AVI_JNI(jboolean, selectPress)(JNIEnv*, jclass, jint kind, jint how, jfloat x, jfloat y) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    float o[3], d[3];
    if (!s.scene || !ray(x, y, o, d)) return JNI_FALSE;
    auto press = how == 1 ? avi::SelectTool::Press::Toggle
                 : how == 2 ? avi::SelectTool::Press::Tap
                            : avi::SelectTool::Press::Replace;
    return s.tool.press(s.geometry, s.selection, kindOf(kind), press, o, d) ? JNI_TRUE : JNI_FALSE;
}

AVI_JNI(void, selectDrag)(JNIEnv*, jclass, jfloat x, jfloat y) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    float o[3], d[3];
    if (!s.scene || !s.tool.active() || !ray(x, y, o, d)) return;
    s.tool.drag(s.geometry, s.selection, kindOf(s.kind.load()), o, d);
}

AVI_JNI(void, selectRelease)(JNIEnv*, jclass) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    s.tool.release(s.selection);
}

AVI_JNI(void, selectHover)(JNIEnv*, jclass, jint kind, jfloat x, jfloat y) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    float o[3], d[3];
    if (!s.scene || !ray(x, y, o, d)) { s.tool.clearHover(); return; }
    s.tool.hover(s.geometry, s.selection, kindOf(kind), o, d);
}

AVI_JNI(void, selectClearHover)(JNIEnv*, jclass) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    s.tool.clearHover();
}

AVI_JNI(void, selectLinked)(JNIEnv*, jclass, jint kind, jboolean select, jfloat x, jfloat y) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    float o[3], d[3];
    if (!s.scene || !ray(x, y, o, d)) return;
    s.tool.linked(s.geometry, s.selection, kindOf(kind), select, o, d);
}

AVI_JNI(void, hideSelectedMeshes)(JNIEnv*, jclass) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    s.selection.hideSelectedMeshes();
    s.tool.clearHover();
    applyVisibility(s);
}

AVI_JNI(void, unhideAllMeshes)(JNIEnv*, jclass) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    s.selection.unhideAllMeshes();
    applyVisibility(s);
}

AVI_JNI(jboolean, anyMeshSelected)(JNIEnv*, jclass) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    return s.selection.anyMeshSelected() ? JNI_TRUE : JNI_FALSE;
}

AVI_JNI(jboolean, anyMeshHidden)(JNIEnv*, jclass) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    return s.selection.anyMeshHidden() ? JNI_TRUE : JNI_FALSE;
}

// ---- orbit pivot

// Picks what the next orbit turns around: the model under the point (x, y from 0 to 1, top left first), or the middle
// of every shown mesh when the point misses the model.
AVI_JNI(void, orbitPivot)(JNIEnv*, jclass, jfloat x, jfloat y) {
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    if (!s.scene) { avi::renderer().clearOrbitPivot(); return; }
    float o[3], d[3];
    if (ray(x, y, o, d)) {
        avi::PickHit hit = avi::pick(s.geometry, s.selection, o, d);
        if (hit) {
            float p[3] = {o[0] + d[0] * hit.distance, o[1] + d[1] * hit.distance, o[2] + d[2] * hit.distance};
            avi::renderer().setOrbitPivot(p);
            return;
        }
    }
    float lo[3] = {INFINITY, INFINITY, INFINITY}, hi[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (size_t m = 0; m < s.geometry.size(); m++) {
        const avi::MeshGeometry& g = s.geometry[m];
        if (!g.positions || s.selection.meshHidden(int(m))) continue;
        for (int v = 0; v < g.vertexCount; v++)
            for (int k = 0; k < 3; k++) {
                float c = g.positions[v * 3 + k];
                lo[k] = std::min(lo[k], c);
                hi[k] = std::max(hi[k], c);
            }
    }
    if (!(lo[0] <= hi[0])) { avi::renderer().clearOrbitPivot(); return; }
    float mid[3] = {(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
    avi::renderer().setOrbitPivot(mid);
}

// ---- saving: the selection and what is hidden, kept with the project.

namespace {

// Ids where a mask is set, as runs: "a" or "a-b".
void putRuns(std::ostringstream& out, const std::vector<uint8_t>& mask) {
    size_t i = 0;
    while (i < mask.size()) {
        if (!mask[i]) { i++; continue; }
        size_t j = i;
        while (j + 1 < mask.size() && mask[j + 1]) j++;
        out << ' ' << i;
        if (j > i) out << '-' << j;
        i = j + 1;
    }
}

// Reads runs back into a mask of `size`; false if any id is out of range.
bool getRuns(std::istringstream& in, std::vector<uint8_t>& mask, size_t size) {
    mask.assign(size, 0);
    std::string run;
    while (in >> run) {
        size_t dash = run.find('-');
        long a = -1, b = -1;
        try {
            a = std::stol(run.substr(0, dash));
            b = dash == std::string::npos ? a : std::stol(run.substr(dash + 1));
        } catch (...) { return false; }
        if (a < 0 || b < a || size_t(b) >= size) return false;
        for (long k = a; k <= b; k++) mask[size_t(k)] = 1;
    }
    return true;
}

}  // namespace

// "selection 1", "meshes n", then "hidden ...", "selected ..." (mesh ids) and "polygons m ..." (triangle ids).
AVI_JNI(jstring, selectionSave)(JNIEnv* env, jclass) {
    Service& s = service();
    std::ostringstream out;
    {
        std::lock_guard<std::mutex> l(s.mutex);
        sync(s);
        if (!s.scene) return env->NewStringUTF("");
        avi::Selection::State st = s.selection.state();
        out << "selection 1\n";
        out << "meshes " << st.meshSelected.size() << '\n';
        out << "hidden";
        putRuns(out, st.meshHidden);
        out << "\nselected";
        putRuns(out, st.meshSelected);
        out << '\n';
        for (size_t m = 0; m < st.polygons.size(); m++) {
            bool any = false;
            for (auto v : st.polygons[m]) if (v) { any = true; break; }
            if (!any) continue;
            out << "polygons " << m;
            putRuns(out, st.polygons[m]);
            out << '\n';
        }
    }
    return env->NewStringUTF(out.str().c_str());
}

// Puts a saved selection back on the model just loaded, without an undo step. Anything that doesn't fit the model
// (a different mesh count) is ignored. Any thread.
AVI_JNI(jboolean, selectionLoad)(JNIEnv* env, jclass, jstring jtext) {
    const char* c = env->GetStringUTFChars(jtext, nullptr);
    std::istringstream in(c);
    env->ReleaseStringUTFChars(jtext, c);
    Service& s = service();
    std::lock_guard<std::mutex> l(s.mutex);
    sync(s);
    if (!s.scene) return JNI_FALSE;
    size_t meshes = s.geometry.size();
    avi::Selection::State st;
    st.meshSelected.assign(meshes, 0);
    st.meshHidden.assign(meshes, 0);
    st.polygons.assign(meshes, {});
    std::string line;
    bool header = false;
    while (std::getline(in, line)) {
        std::istringstream l2(line);
        std::string tag;
        l2 >> tag;
        if (tag == "selection") header = true;
        else if (tag == "meshes") {
            size_t n = 0;
            if (!(l2 >> n) || n != meshes) return JNI_FALSE;
        } else if (tag == "hidden") {
            if (!getRuns(l2, st.meshHidden, meshes)) return JNI_FALSE;
        } else if (tag == "selected") {
            if (!getRuns(l2, st.meshSelected, meshes)) return JNI_FALSE;
        } else if (tag == "polygons") {
            long m = -1;
            if (!(l2 >> m) || m < 0 || size_t(m) >= meshes) return JNI_FALSE;
            if (!getRuns(l2, st.polygons[size_t(m)], size_t(s.geometry[size_t(m)].triangleCount))) return JNI_FALSE;
        }
    }
    if (!header) return JNI_FALSE;
    for (size_t m = 0; m < meshes; m++)
        if (st.meshHidden[m]) { st.meshSelected[m] = 0; st.polygons[m].clear(); }
    s.selection.restore(st);
    s.tool.clearHover();
    applyVisibility(s);
    return JNI_TRUE;
}
