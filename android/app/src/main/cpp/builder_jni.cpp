// Bridge between the Builder tool's touch, mouse and key handling and the shared Builder core.
// The UI thread edits the Builder; the render thread draws it. One mutex keeps them apart.
#include <jni.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <locale>
#include <mutex>
#include <sstream>
#include <string>

#include "builder.h"
#include "builder_view.h"
#include "renderer.h"

namespace avi {
Renderer& renderer();
}

namespace {

using avi::Vec3;

avi::Builder gBuilder;
std::mutex gMutex;
int gVersion = 1;  // bumped on every change so the render thread rebuilds its buffers

// The edit in progress: where it started, so every move is measured from there.
struct Edit {
    Vec3 pivot{0, 0, 0};
    Vec3 normal{0, 1, 0};
    int axis = -1;  // locked axis while dragging, -1 for free
} gEdit;
Vec3 gGizmoPivot{0, 0, 0};

constexpr float kPi = 3.14159265358979f;
constexpr float kLockDegrees = 15.0f;
constexpr float kLockAfterPx = 12.0f;
constexpr float kGridStep = 0.05f;  // meters, one snap step when moving

struct Screen { float x, y; bool ok; };

Screen project(const Vec3& p, const float m[16], int w, int h) {
    float cx = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
    float cy = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
    float cw = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
    if (cw <= 1e-6f) return {0, 0, false};
    return {(cx / cw * 0.5f + 0.5f) * float(w), (1.0f - (cy / cw * 0.5f + 0.5f)) * float(h), true};
}

void basis(const avi::CameraState& s, Vec3& f, Vec3& r, Vec3& u) {
    float cp = std::cos(s.pitch);
    f = {-cp * std::sin(s.yaw), -std::sin(s.pitch), -cp * std::cos(s.yaw)};
    r = {f[1] * 0 - f[2] * 1, f[2] * 0 - f[0] * 0, f[0] * 1 - f[1] * 0};  // f x up
    float l = std::hypot(r[0], r[2]);
    r = {r[0] / l, 0, r[2] / l};
    u = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
}

Vec3 add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 mul(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float snapTo(float v, float step) { return std::round(v / step) * step; }

// Screen movement of one world unit along `dir` at the pivot, in pixels.
bool screenOf(const Vec3& dir, const float vp[16], int w, int h, float out[2]) {
    Screen a = project(gEdit.pivot, vp, w, h), b = project(add(gEdit.pivot, dir), vp, w, h);
    if (!a.ok || !b.ok) return false;
    out[0] = b.x - a.x;
    out[1] = b.y - a.y;
    return true;
}

// Turns a finger drag (pixels, from where it started) into a world move: locked to an axis when the drag runs
// close to one on screen, otherwise across the view.
Vec3 dragToWorld(float dx, float dy, int w, int h, bool snap) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    float len = std::hypot(dx, dy);
    gEdit.axis = -1;
    if (len > kLockAfterPx) {
        float best = std::cos(kLockDegrees * kPi / 180.0f);
        for (int k = 0; k < 3; ++k) {
            Vec3 dir{0, 0, 0};
            dir[k] = 1;
            float s[2];
            if (!screenOf(dir, vp, w, h, s)) continue;
            float sl = std::hypot(s[0], s[1]);
            if (sl < 1e-3f) continue;
            float c = std::fabs(dx * s[0] + dy * s[1]) / (len * sl);
            if (c > best) { best = c; gEdit.axis = k; }
        }
    }
    if (gEdit.axis >= 0) {
        Vec3 dir{0, 0, 0};
        dir[gEdit.axis] = 1;
        float s[2];
        screenOf(dir, vp, w, h, s);
        float t = (dx * s[0] + dy * s[1]) / (s[0] * s[0] + s[1] * s[1]);
        if (snap) t = snapTo(t, kGridStep);
        return mul(dir, t);
    }
    // Free: solve the drag as a mix of the camera's right and up directions at the pivot.
    Vec3 f, r, u;
    basis(avi::renderer().camera(), f, r, u);
    float sr[2], su[2];
    if (!screenOf(r, vp, w, h, sr) || !screenOf(u, vp, w, h, su)) return {0, 0, 0};
    float det = sr[0] * su[1] - sr[1] * su[0];
    if (std::fabs(det) < 1e-9f) return {0, 0, 0};
    float a = (dx * su[1] - dy * su[0]) / det;
    float b = (sr[0] * dy - sr[1] * dx) / det;
    Vec3 d = add(mul(r, a), mul(u, b));
    if (snap) for (float& v : d) v = snapTo(v, kGridStep);
    return d;
}

// World size of one pixel at the pivot.
float worldPerPixel(int w, int h) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    Vec3 f, r, u;
    basis(avi::renderer().camera(), f, r, u);
    float s[2];
    if (!screenOf(r, vp, w, h, s)) return 0.001f;
    float l = std::hypot(s[0], s[1]);
    return l > 1e-6f ? 1.0f / l : 0.001f;
}

void changed() { ++gVersion; }

}  // namespace

namespace avi {
// For the render thread: runs `draw` with the Builder locked, passing the change counter.
void withBuilder(const std::function<void(const Builder&, int version)>& draw) {
    std::lock_guard<std::mutex> l(gMutex);
    draw(gBuilder, gVersion);
}
}

#define AVI_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_rechoraccoon_avicreator_BuilderCore_##name
#define LOCK std::lock_guard<std::mutex> lock(gMutex)

AVI_JNI(void, setup)(JNIEnv*, jclass) {
    static bool done = false;
    if (done) return;
    done = true;
    avi::renderer().addOverlay([](const float vp[16]) { avi::drawBuilder(vp); });
}

// Shapes: 0 box, 1 plane, 2 cylinder, 3 sphere, 4 cone. Added at the middle of the view, a third of it across.
AVI_JNI(void, add)(JNIEnv*, jclass, jint shape) {
    avi::CameraState c = avi::renderer().camera();
    float size = c.distance * 0.3f;
    LOCK;
    gBuilder.add(avi::Shape(std::clamp(int(shape), 0, 4)), {c.target[0], c.target[1], c.target[2]}, size);
    changed();
}

// Parts: 0 object, 1 face, 2 edge, 3 point.
AVI_JNI(jint, part)(JNIEnv*, jclass) { LOCK; return jint(gBuilder.part); }

AVI_JNI(void, setPart)(JNIEnv*, jclass, jint part) {
    LOCK;
    auto p = avi::Part(std::clamp(int(part), 0, 3));
    if (p == gBuilder.part) return;
    // Keep working on the same object: leaving object mode edits the one last touched.
    if (gBuilder.part == avi::Part::Object && !gBuilder.selected.empty()) gBuilder.active = gBuilder.selected.back();
    gBuilder.part = p;
    gBuilder.clear();
    if (p == avi::Part::Object && gBuilder.active >= 0) gBuilder.selected = {gBuilder.active};
    changed();
}

AVI_JNI(jboolean, mirror)(JNIEnv*, jclass) { LOCK; return gBuilder.mirror; }
AVI_JNI(void, setMirror)(JNIEnv*, jclass, jboolean on) { LOCK; gBuilder.mirror = on; changed(); }

AVI_JNI(jboolean, hasObjects)(JNIEnv*, jclass) { LOCK; return !gBuilder.objects.empty(); }

AVI_JNI(jboolean, hasSelection)(JNIEnv*, jclass) {
    LOCK;
    return !gBuilder.selected.empty() || !gBuilder.edges.empty();
}

// Tap at x, y (pixels): toggles what is there, or clears on empty space. Returns true if anything was hit.
AVI_JNI(jboolean, tap)(JNIEnv*, jclass, jfloat x, jfloat y, jint w, jint h, jfloat radius, jboolean add) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    LOCK;
    avi::Pick p = gBuilder.pick(x, y, vp, w, h, radius);
    gBuilder.tap(p, add);
    changed();
    return p.object >= 0;
}

AVI_JNI(void, selectLoop)(JNIEnv*, jclass, jfloat x, jfloat y, jint w, jint h, jfloat radius) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    LOCK;
    gBuilder.selectLoop(gBuilder.pick(x, y, vp, w, h, radius));
    changed();
}

AVI_JNI(void, clear)(JNIEnv*, jclass) { LOCK; gBuilder.clear(); changed(); }

// Is the selection under x, y? A press there edits it; anywhere else the camera moves.
AVI_JNI(jboolean, onSelection)(JNIEnv*, jclass, jfloat x, jfloat y, jint w, jint h, jfloat radius) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    LOCK;
    const avi::Builder& b = gBuilder;
    avi::Pick p = b.pick(x, y, vp, w, h, radius);
    if (p.object < 0) return false;
    auto has = [](const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); };
    if (b.part == avi::Part::Object) return has(b.selected, p.object);
    if (p.object != b.active) return false;
    if (b.part == avi::Part::Face && p.id >= 0 && has(b.selected, p.id)) return true;
    if (b.part == avi::Part::Point && p.id >= 0 && has(b.selected, p.id)) return true;
    if (b.part == avi::Part::Edge && p.edge[0] >= 0) {
        std::array<int, 2> e{std::min(p.edge[0], p.edge[1]), std::max(p.edge[0], p.edge[1])};
        if (std::find(b.edges.begin(), b.edges.end(), e) != b.edges.end()) return true;
    }
    // A face whose points are all selected also counts, so a selected area can be grabbed anywhere inside it.
    auto pts = b.selectedPoints();
    if (pts.empty()) return false;
    avi::Part keep = gBuilder.part;
    gBuilder.part = avi::Part::Face;
    avi::Pick f = gBuilder.pick(x, y, vp, w, h, radius);
    gBuilder.part = keep;
    if (f.object != b.active || f.id < 0) return false;
    for (int q : b.objects[f.object].faces[f.id])
        if (!has(pts, q)) return false;
    return true;
}

// The edge under x, y as [a, b], for a loop cut. Empty when there is none on the active object.
AVI_JNI(jintArray, edgeAt)(JNIEnv* env, jclass, jfloat x, jfloat y, jint w, jint h, jfloat radius) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    LOCK;
    avi::Pick p = gBuilder.pick(x, y, vp, w, h, radius);
    if (p.object < 0 || p.object != gBuilder.active || p.edge[0] < 0) return env->NewIntArray(0);
    jint v[2] = {p.edge[0], p.edge[1]};
    jintArray a = env->NewIntArray(2);
    env->SetIntArrayRegion(a, 0, 2, v);
    return a;
}

// Actions on the hold ring: 0 extrude, 1 inset, 2 bevel, 3 loop cut, 4 merge, 5 delete.
AVI_JNI(jintArray, ops)(JNIEnv* env, jclass) {
    LOCK;
    auto ops = gBuilder.ops();
    std::vector<jint> v;
    for (avi::Op o : ops) v.push_back(jint(o));
    jintArray a = env->NewIntArray(jsize(v.size()));
    env->SetIntArrayRegion(a, 0, jsize(v.size()), v.data());
    return a;
}

AVI_JNI(void, begin)(JNIEnv*, jclass) {
    LOCK;
    gBuilder.begin();
    gEdit.pivot = gBuilder.pivot();
    gEdit.normal = gBuilder.normal();
    gEdit.axis = -1;
}

AVI_JNI(void, end)(JNIEnv*, jclass) { LOCK; gBuilder.end(); gEdit.axis = -1; changed(); }
AVI_JNI(void, cancel)(JNIEnv*, jclass) { LOCK; gBuilder.cancel(); gEdit.axis = -1; changed(); }

AVI_JNI(void, drag)(JNIEnv*, jclass, jfloat dx, jfloat dy, jint w, jint h, jboolean snap) {
    Vec3 d = dragToWorld(dx, dy, w, h, snap);
    LOCK;
    gBuilder.setMove(d);
    changed();
}

// Two fingers on the selection: twist turns it around the view direction, pinch scales it.
AVI_JNI(void, twist)(JNIEnv*, jclass, jfloat radians, jfloat scale, jboolean snap) {
    Vec3 f, r, u;
    basis(avi::renderer().camera(), f, r, u);
    float a = snap ? snapTo(radians, kPi / 12) : radians;
    float s = snap ? std::max(0.1f, snapTo(scale, 0.1f)) : scale;
    LOCK;
    gBuilder.setRotate(f, a);
    gBuilder.scale({s, s, s});
    changed();
}

// Rotate around one axis (0..2) or the view (-1). `radians` is the turn seen on screen (y down), so the model
// turns the way the finger or mouse went whichever way the axis faces.
AVI_JNI(void, rotateAxis)(JNIEnv*, jclass, jint axis, jfloat radians) {
    Vec3 f, r, u;
    basis(avi::renderer().camera(), f, r, u);
    Vec3 a = f;
    float turn = radians;
    if (axis >= 0 && axis < 3) {
        a = {0, 0, 0};
        a[axis] = 1;
        if (f[axis] < 0) turn = -turn;  // the axis points at the viewer
    }
    LOCK;
    gEdit.axis = axis;
    gBuilder.setRotate(a, turn);
    changed();
}

AVI_JNI(void, scaleAxis)(JNIEnv*, jclass, jint axis, jfloat s) {
    Vec3 v{s, s, s};
    if (axis >= 0 && axis < 3) { v = {1, 1, 1}; v[axis] = s; }
    LOCK;
    gEdit.axis = axis;
    gBuilder.setScale(v);
    changed();
}

AVI_JNI(void, moveAxis)(JNIEnv*, jclass, jfloat dx, jfloat dy, jint w, jint h, jint axis, jboolean snap) {
    Vec3 d = dragToWorld(dx, dy, w, h, snap);
    if (axis >= 0 && axis < 3) {
        float vp[16];
        avi::renderer().viewProjection(vp);
        Vec3 dir{0, 0, 0};
        dir[axis] = 1;
        float s[2];
        float t = 0;
        if (screenOf(dir, vp, w, h, s) && s[0] * s[0] + s[1] * s[1] > 1e-6f)
            t = (dx * s[0] + dy * s[1]) / (s[0] * s[0] + s[1] * s[1]);
        if (snap) t = snapTo(t, kGridStep);
        d = mul(dir, t);
        gEdit.axis = axis;
    }
    LOCK;
    gBuilder.setMove(d);
    changed();
}

// Extrude: faces follow the drag along their normal; edges follow it across the view, like a move.
AVI_JNI(void, extrude)(JNIEnv*, jclass, jfloat dx, jfloat dy, jint w, jint h, jboolean snap) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    float distance = 0;
    Vec3 offset{0, 0, 0};
    float s[2];
    bool faces;
    { LOCK; faces = gBuilder.part == avi::Part::Face; }
    if (faces) {
        if (screenOf(gEdit.normal, vp, w, h, s) && s[0] * s[0] + s[1] * s[1] > 1e-6f) {
            distance = (dx * s[0] + dy * s[1]) / (s[0] * s[0] + s[1] * s[1]);
        } else {
            distance = -dy * worldPerPixel(w, h);  // looking straight down the normal: up pulls out
        }
        if (snap) distance = snapTo(distance, kGridStep);
    } else {
        offset = dragToWorld(dx, dy, w, h, snap);
    }
    LOCK;
    gBuilder.setExtrude(distance, offset);
    changed();
}

AVI_JNI(void, inset)(JNIEnv*, jclass, jfloat px, jfloat sizePx, jboolean snap) {
    float a = std::clamp(px / std::max(sizePx, 1.0f), 0.0f, 0.95f);
    if (snap) a = snapTo(a, 0.1f);
    LOCK;
    gBuilder.setInset(a);
    changed();
}

AVI_JNI(void, bevel)(JNIEnv*, jclass, jfloat px, jint segments, jint w, jint h, jboolean snap) {
    float width = std::max(0.0f, px) * worldPerPixel(w, h);
    if (snap) width = snapTo(width, kGridStep * 0.2f);
    LOCK;
    gBuilder.setBevel(width, segments);
    changed();
}

// Loop cut through edge a-b, landing where the finger is along that edge.
AVI_JNI(void, loopCut)(JNIEnv*, jclass, jint a, jint b, jfloat x, jfloat y, jint w, jint h, jboolean snap) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    LOCK;
    if (gBuilder.active < 0) return;
    const auto& pts = gBuilder.objects[gBuilder.active].points;
    if (a < 0 || b < 0 || a >= int(pts.size()) || b >= int(pts.size())) return;
    Screen sa = project(pts[a], vp, w, h), sb = project(pts[b], vp, w, h);
    float t = 0.5f;
    float ex = sb.x - sa.x, ey = sb.y - sa.y, l = ex * ex + ey * ey;
    if (sa.ok && sb.ok && l > 1e-6f) t = std::clamp(((x - sa.x) * ex + (y - sa.y) * ey) / l, 0.02f, 0.98f);
    if (snap) t = std::clamp(snapTo(t, 0.25f), 0.25f, 0.75f);
    gBuilder.setLoopCut(a, b, t);
    changed();
}

AVI_JNI(void, merge)(JNIEnv*, jclass) { LOCK; gBuilder.checkpoint(); gBuilder.merge(); changed(); }
AVI_JNI(void, delete)(JNIEnv*, jclass) { LOCK; gBuilder.checkpoint(); gBuilder.remove(); changed(); }

AVI_JNI(void, subdivide)(JNIEnv*, jclass, jfloat px, jfloat sizePx, jint levels, jboolean snap) {
    float a = std::clamp(px / std::max(sizePx, 1.0f), 0.0f, 1.0f);
    if (snap) a = snapTo(a, 0.25f);
    LOCK;
    gBuilder.setSubdivide(levels, a);
    changed();
}

AVI_JNI(void, smooth)(JNIEnv*, jclass, jfloat px, jfloat sizePx, jboolean snap) {
    float a = std::clamp(px / std::max(sizePx * 2, 1.0f), 0.0f, 1.0f);
    if (snap) a = snapTo(a, 0.25f);
    LOCK;
    gBuilder.setSmooth(a);
    changed();
}

// One-step actions, by OP_ number: duplicate, fill, bridge, connect, flip, join, separate, merge, delete.
AVI_JNI(void, run)(JNIEnv*, jclass, jint op) {
    LOCK;
    gBuilder.checkpoint();
    switch (avi::Op(op)) {
    case avi::Op::Duplicate: gBuilder.duplicate(); break;
    case avi::Op::Fill: gBuilder.fill(); break;
    case avi::Op::Bridge: gBuilder.bridge(); break;
    case avi::Op::Connect: gBuilder.connect(); break;
    case avi::Op::Flip: gBuilder.flip(); break;
    case avi::Op::Join: gBuilder.join(); break;
    case avi::Op::Separate: gBuilder.separate(); break;
    case avi::Op::Merge: gBuilder.merge(); break;
    case avi::Op::Delete: gBuilder.remove(); break;
    default: break;
    }
    changed();
}

// Selection helpers: 0 all (or none), 1 invert, 2 linked.
AVI_JNI(void, select)(JNIEnv*, jclass, jint how) {
    LOCK;
    if (how == 0) gBuilder.selectAll();
    else if (how == 1) gBuilder.invert();
    else gBuilder.selectLinked();
    changed();
}

// The gizmo: [pivot x, pivot y, then per axis x, y, z: screen x, y of a point `lengthPx` along it, and 1 when it
// points away from the viewer], or empty with nothing selected.
AVI_JNI(jfloatArray, gizmo)(JNIEnv* env, jclass, jint w, jint h, jfloat lengthPx) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    Vec3 f, r, u;
    basis(avi::renderer().camera(), f, r, u);
    {
        LOCK;
        if (gBuilder.selected.empty() && gBuilder.edges.empty()) return env->NewFloatArray(0);
        // While an edit runs the gizmo stays where it started, so a drag along it is measured from a fixed place.
        gGizmoPivot = gBuilder.editing() ? gEdit.pivot : gBuilder.pivot();
    }
    float scale = worldPerPixel(w, h) * lengthPx;
    Screen c = project(gGizmoPivot, vp, w, h);
    if (!c.ok) return env->NewFloatArray(0);
    float out[11] = {c.x, c.y};
    for (int k = 0; k < 3; ++k) {
        Vec3 d{0, 0, 0};
        d[k] = scale;
        Screen e = project(add(gGizmoPivot, d), vp, w, h);
        out[2 + k * 3] = e.ok ? e.x : c.x;
        out[3 + k * 3] = e.ok ? e.y : c.y;
        out[4 + k * 3] = f[k] > 0 ? 1.0f : 0.0f;
    }
    jfloatArray a = env->NewFloatArray(11);
    env->SetFloatArrayRegion(a, 0, 11, out);
    return a;
}

// The rotate gizmo's circle around an axis, `radiusPx` across at the pivot: `n` screen points x, y.
AVI_JNI(jfloatArray, ring)(JNIEnv* env, jclass, jint axis, jint w, jint h, jfloat radiusPx, jint n) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    float rad = worldPerPixel(w, h) * radiusPx;
    Vec3 pivot;
    { LOCK; pivot = gGizmoPivot; }
    std::vector<float> out;
    int a = (axis + 1) % 3, b = (axis + 2) % 3;
    for (int i = 0; i < n; ++i) {
        float t = 2 * kPi * float(i) / float(n);
        Vec3 p = pivot;
        p[a] += rad * std::cos(t);
        p[b] += rad * std::sin(t);
        Screen s = project(p, vp, w, h);
        out.push_back(s.x);
        out.push_back(s.y);
    }
    jfloatArray arr = env->NewFloatArray(jsize(out.size()));
    env->SetFloatArrayRegion(arr, 0, jsize(out.size()), out.data());
    return arr;
}

AVI_JNI(jboolean, undo)(JNIEnv*, jclass) { LOCK; bool ok = gBuilder.undo(); changed(); return ok; }
AVI_JNI(jboolean, redo)(JNIEnv*, jclass) { LOCK; bool ok = gBuilder.redo(); changed(); return ok; }

// The selection's middle on screen and its rough size in pixels, for placing the hold ring and sizing inset.
AVI_JNI(jfloatArray, selectionScreen)(JNIEnv* env, jclass, jint w, jint h) {
    float vp[16];
    avi::renderer().viewProjection(vp);
    LOCK;
    float out[3] = {0, 0, 0};
    if (gBuilder.active >= 0 && gBuilder.active < int(gBuilder.objects.size())) {
        Screen c = project(gBuilder.pivot(), vp, w, h);
        float size = 0;
        int n = 0;
        const auto& m = gBuilder.objects[gBuilder.active];
        for (int p : gBuilder.selectedPoints()) {
            Screen s = project(m.points[p], vp, w, h);
            if (s.ok && c.ok) { size += std::hypot(s.x - c.x, s.y - c.y); ++n; }
        }
        out[0] = c.x;
        out[1] = c.y;
        out[2] = n ? size / float(n) : 0;
    }
    jfloatArray a = env->NewFloatArray(3);
    env->SetFloatArrayRegion(a, 0, 3, out);
    return a;
}

// The axis guide while a move is locked: [x0, y0, x1, y1] across the screen, or empty.
AVI_JNI(jfloatArray, guide)(JNIEnv* env, jclass, jint w, jint h) {
    int axis;
    Vec3 pivot;
    { LOCK; axis = gBuilder.editing() ? gEdit.axis : -1; pivot = gEdit.pivot; }
    if (axis < 0) return env->NewFloatArray(0);
    float vp[16];
    avi::renderer().viewProjection(vp);
    Vec3 dir{0, 0, 0};
    dir[axis] = 1;
    Screen a = project(pivot, vp, w, h);
    Screen b = project(add(pivot, mul(dir, 0.01f)), vp, w, h);
    if (!a.ok || !b.ok) return env->NewFloatArray(0);
    float dx = b.x - a.x, dy = b.y - a.y, l = std::hypot(dx, dy);
    if (l < 1e-6f) return env->NewFloatArray(0);
    float reach = float(w + h);
    float v[4] = {a.x - dx / l * reach, a.y - dy / l * reach, a.x + dx / l * reach, a.y + dy / l * reach};
    jfloatArray out = env->NewFloatArray(4);
    env->SetFloatArrayRegion(out, 0, 4, v);
    return out;
}

// Built meshes as text, saved with the project: "o" starts a mesh, "v x y z" a point, "f a b c ..." a face.
// After the meshes, what the Builder had picked: "part n", "mirror 0|1", "active n", "s ids..." (objects, faces or
// points by part) and "e a b" per selected edge. Unity reads only o, v and f.
AVI_JNI(jstring, save)(JNIEnv* env, jclass) {
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s.precision(9);  // every float comes back exactly
    {
        LOCK;
        s << "builder 1\n";
        for (const auto& m : gBuilder.objects) {
            s << "o\n";
            for (const auto& p : m.points) s << "v " << p[0] << ' ' << p[1] << ' ' << p[2] << '\n';
            for (const auto& f : m.faces) {
                s << 'f';
                for (int i : f) s << ' ' << i;
                s << '\n';
            }
        }
        s << "part " << int(gBuilder.part) << '\n';
        s << "mirror " << (gBuilder.mirror ? 1 : 0) << '\n';
        s << "active " << gBuilder.active << '\n';
        if (!gBuilder.selected.empty()) {
            s << 's';
            for (int i : gBuilder.selected) s << ' ' << i;
            s << '\n';
        }
        for (const auto& e : gBuilder.edges) s << "e " << e[0] << ' ' << e[1] << '\n';
    }
    return env->NewStringUTF(s.str().c_str());
}

AVI_JNI(void, load)(JNIEnv* env, jclass, jstring text) {
    const char* c = env->GetStringUTFChars(text, nullptr);
    std::istringstream in(c);
    env->ReleaseStringUTFChars(text, c);
    in.imbue(std::locale::classic());
    std::vector<avi::PolyMesh> objects;
    int part = 0, active = -1;
    bool mirror = false;
    std::vector<int> selected;
    std::vector<std::array<int, 2>> edges;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream l(line);
        l.imbue(std::locale::classic());
        std::string tag;
        l >> tag;
        if (tag == "o") objects.emplace_back();
        else if (tag == "v" && !objects.empty()) {
            Vec3 p{0, 0, 0};
            l >> p[0] >> p[1] >> p[2];
            objects.back().points.push_back(p);
        } else if (tag == "f" && !objects.empty()) {
            std::vector<int> f;
            int i;
            while (l >> i)
                if (i >= 0 && i < int(objects.back().points.size())) f.push_back(i);
            if (f.size() >= 3) objects.back().faces.push_back(f);
        } else if (tag == "part") l >> part;
        else if (tag == "mirror") { int m = 0; l >> m; mirror = m != 0; }
        else if (tag == "active") l >> active;
        else if (tag == "s") { int i; while (l >> i) selected.push_back(i); }
        else if (tag == "e") {
            std::array<int, 2> e{-1, -1};
            if (l >> e[0] >> e[1]) edges.push_back(e);
        }
    }
    LOCK;
    gBuilder = avi::Builder();
    gBuilder.objects = std::move(objects);
    gBuilder.part = avi::Part(std::clamp(part, 0, 3));
    gBuilder.mirror = mirror;
    // The selection comes back only when it still fits the meshes.
    int count = int(gBuilder.objects.size());
    bool ok = true;
    if (gBuilder.part == avi::Part::Object) {
        for (int i : selected) ok = ok && i >= 0 && i < count;
    } else if (active >= 0 && active < count) {
        const avi::PolyMesh& m = gBuilder.objects[size_t(active)];
        int limit = gBuilder.part == avi::Part::Face ? int(m.faces.size()) : int(m.points.size());
        for (int i : selected) ok = ok && i >= 0 && i < limit;
        for (const auto& e : edges) ok = ok && e[0] >= 0 && e[1] >= 0 && e[0] < int(m.points.size()) && e[1] < int(m.points.size());
    } else {
        ok = selected.empty() && edges.empty();
    }
    if (ok && active < count) {
        gBuilder.active = active;
        gBuilder.selected = std::move(selected);
        gBuilder.edges = std::move(edges);
    }
    changed();
}
