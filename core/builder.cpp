#include "builder.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace avi {

namespace {

constexpr size_t kUndoSteps = 64;

struct Screen { float x, y, depth; bool ok; };

Screen project(const Vec3& p, const float m[16], int w, int h) {
    float cx = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
    float cy = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
    float cz = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
    float cw = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
    if (cw <= 1e-6f) return {0, 0, 1, false};
    return {(cx / cw * 0.5f + 0.5f) * float(w), (1.0f - (cy / cw * 0.5f + 0.5f)) * float(h), cz / cw * 0.5f + 0.5f,
            true};
}

float segmentDistance(float px, float py, const Screen& a, const Screen& b, float* t) {
    float dx = b.x - a.x, dy = b.y - a.y;
    float len = dx * dx + dy * dy;
    *t = len > 0 ? std::clamp(((px - a.x) * dx + (py - a.y) * dy) / len, 0.0f, 1.0f) : 0.0f;
    return std::hypot(px - (a.x + dx * *t), py - (a.y + dy * *t));
}

template <class T> void toggle(std::vector<T>& v, const T& x, bool add) {
    auto it = std::find(v.begin(), v.end(), x);
    if (!add) { v.assign(1, x); return; }
    if (it != v.end()) v.erase(it);
    else v.push_back(x);
}

std::array<int, 2> ordered(std::array<int, 2> e) {
    if (e[0] > e[1]) std::swap(e[0], e[1]);
    return e;
}

}  // namespace

void Builder::add(Shape shape, const Vec3& at, float size) {
    checkpoint();
    PolyMesh m = PolyMesh::make(shape);
    std::vector<int> all(m.points.size());
    for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
    m.scale(all, {0, 0, 0}, {size, size, size});
    m.translate(all, at);
    objects.push_back(std::move(m));
    active = int(objects.size()) - 1;
    part = Part::Object;
    selected = {active};
    edges.clear();
}

Pick Builder::pick(float x, float y, const float vp[16], int w, int h, float radius) const {
    Pick best;
    best.depth = std::numeric_limits<float>::max();
    std::vector<Screen> s;
    // The face under the finger, nearest first.
    for (int o = 0; o < int(objects.size()); ++o) {
        const PolyMesh& m = objects[o];
        s.resize(m.points.size());
        for (size_t i = 0; i < s.size(); ++i) s[i] = project(m.points[i], vp, w, h);
        for (int f = 0; f < int(m.faces.size()); ++f) {
            const auto& p = m.faces[f];
            for (size_t i = 1; i + 1 < p.size(); ++i) {
                const Screen &a = s[p[0]], &b = s[p[i]], &c = s[p[i + 1]];
                if (!a.ok || !b.ok || !c.ok) continue;
                float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
                if (std::fabs(d) < 1e-9f) continue;
                float l0 = ((b.y - c.y) * (x - c.x) + (c.x - b.x) * (y - c.y)) / d;
                float l1 = ((c.y - a.y) * (x - c.x) + (a.x - c.x) * (y - c.y)) / d;
                float l2 = 1 - l0 - l1;
                if (l0 < 0 || l1 < 0 || l2 < 0) continue;
                float z = l0 * a.depth + l1 * b.depth + l2 * c.depth;
                if (z < best.depth) { best.depth = z; best.object = o; best.id = f; }
            }
        }
    }
    float faceDepth = best.depth;
    const float kInFront = 0.002f;

    // The nearest edge of the hit face, used for loops in every mode.
    if (best.object >= 0) {
        const PolyMesh& m = objects[best.object];
        const auto& p = m.faces[best.id];
        float near = std::numeric_limits<float>::max();
        for (size_t i = 0; i < p.size(); ++i) {
            int a = p[i], b = p[(i + 1) % p.size()];
            float t, d = segmentDistance(x, y, project(m.points[a], vp, w, h), project(m.points[b], vp, w, h), &t);
            if (d < near) { near = d; best.edge = {a, b}; }
        }
    }

    if (part == Part::Point || part == Part::Edge) {
        // A point or edge close to the finger that is not behind the surface.
        float near = radius;
        Pick found;
        for (int o = 0; o < int(objects.size()); ++o) {
            const PolyMesh& m = objects[o];
            s.resize(m.points.size());
            for (size_t i = 0; i < s.size(); ++i) s[i] = project(m.points[i], vp, w, h);
            if (part == Part::Point) {
                for (int i = 0; i < int(s.size()); ++i) {
                    if (!s[i].ok || s[i].depth > faceDepth + kInFront) continue;
                    float d = std::hypot(s[i].x - x, s[i].y - y);
                    if (d < near) { near = d; found = {}; found.object = o; found.id = i; found.depth = s[i].depth; }
                }
            } else {
                for (const auto& p : m.faces) {
                    for (size_t i = 0; i < p.size(); ++i) {
                        int a = p[i], b = p[(i + 1) % p.size()];
                        if (!s[a].ok || !s[b].ok) continue;
                        float t, d = segmentDistance(x, y, s[a], s[b], &t);
                        float z = s[a].depth + (s[b].depth - s[a].depth) * t;
                        if (z > faceDepth + kInFront || d >= near) continue;
                        near = d; found = {}; found.object = o; found.edge = {a, b}; found.depth = z;
                    }
                }
            }
        }
        if (found.object >= 0) {
            if (part == Part::Point && best.object == found.object) found.edge = best.edge;
            return found;
        }
        if (best.object >= 0) best.id = -1;  // on the surface, but not near a point or edge
    }
    if (best.object < 0) best.depth = 1;
    return best;
}

void Builder::tap(const Pick& p, bool add) {
    if (p.object < 0) { clear(); return; }
    if (part == Part::Object) {
        active = p.object;
        toggle(selected, p.object, add);
        return;
    }
    if (p.object != active) { active = p.object; selected.clear(); edges.clear(); }
    if (part == Part::Edge) {
        if (p.edge[0] >= 0) toggle(edges, ordered(p.edge), add);
    } else if (p.id >= 0) {
        toggle(selected, p.id, add);
    }
}

void Builder::selectLoop(const Pick& p) {
    if (p.object < 0 || p.edge[0] < 0 || part == Part::Object) return;
    if (p.object != active) { active = p.object; selected.clear(); edges.clear(); }
    const PolyMesh& m = objects[active];
    if (part == Part::Face) {
        for (int f : m.faceRing(p.edge[0], p.edge[1]))
            if (std::find(selected.begin(), selected.end(), f) == selected.end()) selected.push_back(f);
        return;
    }
    for (auto e : m.edgeLoop(p.edge[0], p.edge[1])) {
        if (part == Part::Edge) {
            if (std::find(edges.begin(), edges.end(), ordered(e)) == edges.end()) edges.push_back(ordered(e));
        } else {
            for (int q : e)
                if (std::find(selected.begin(), selected.end(), q) == selected.end()) selected.push_back(q);
        }
    }
}

void Builder::clear() {
    selected.clear();
    edges.clear();
}

std::vector<int> Builder::selectedPoints() const {
    if (active < 0 || active >= int(objects.size())) return {};
    const PolyMesh& m = objects[active];
    switch (part) {
    case Part::Object: {
        std::vector<int> all(m.points.size());
        for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
        return all;
    }
    case Part::Face: return m.pointsOfFaces(selected);
    case Part::Point: return selected;
    case Part::Edge: {
        std::vector<int> out;
        std::unordered_set<int> seen;
        for (const auto& e : edges)
            for (int q : e)
                if (seen.insert(q).second) out.push_back(q);
        return out;
    }
    }
    return {};
}

std::vector<int> Builder::selectedFaces() const {
    if (active < 0 || active >= int(objects.size())) return {};
    const PolyMesh& m = objects[active];
    if (part == Part::Face) return selected;
    std::vector<int> pts = selectedPoints();
    std::unordered_set<int> in(pts.begin(), pts.end());
    std::vector<int> out;
    for (int f = 0; f < int(m.faces.size()); ++f) {
        bool all = true;
        for (int q : m.faces[f]) all &= in.count(q) > 0;
        if (all) out.push_back(f);
    }
    return out;
}

Vec3 Builder::pivot() const {
    if (part == Part::Object) {
        Vec3 c{0, 0, 0};
        int n = 0;
        for (int o : selected) {
            const PolyMesh& m = objects[o];
            std::vector<int> all(m.points.size());
            for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
            Vec3 mc = m.center(all);
            for (int k = 0; k < 3; ++k) c[k] += mc[k];
            ++n;
        }
        if (n) for (float& v : c) v /= float(n);
        return c;
    }
    if (active < 0) return {0, 0, 0};
    return objects[active].center(selectedPoints());
}

std::vector<int> Builder::twins(const PolyMesh& m, const std::vector<int>& ids) const {
    constexpr float kSame = 1e-4f;
    std::unordered_set<int> in(ids.begin(), ids.end());
    std::vector<int> out;
    for (int i : ids) {
        const Vec3& p = m.points[i];
        if (std::fabs(p[0]) < kSame) continue;
        for (int j = 0; j < int(m.points.size()); ++j) {
            const Vec3& q = m.points[j];
            if (!in.count(j) && std::fabs(q[0] + p[0]) < kSame && std::fabs(q[1] - p[1]) < kSame &&
                std::fabs(q[2] - p[2]) < kSame) {
                out.push_back(j);
                break;
            }
        }
    }
    return out;
}

void Builder::move(const Vec3& d) {
    if (part == Part::Object) {
        for (int o : selected) {
            std::vector<int> all(objects[o].points.size());
            for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
            objects[o].translate(all, d);
        }
        return;
    }
    if (active < 0) return;
    PolyMesh& m = objects[active];
    auto ids = selectedPoints();
    auto other = mirror ? twins(m, ids) : std::vector<int>{};
    m.translate(ids, d);
    m.translate(other, {-d[0], d[1], d[2]});
}

void Builder::rotate(const Vec3& axis, float radians) {
    Vec3 c = pivot();
    if (part == Part::Object) {
        for (int o : selected) {
            std::vector<int> all(objects[o].points.size());
            for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
            objects[o].rotate(all, c, axis, radians);
        }
        return;
    }
    if (active < 0) return;
    PolyMesh& m = objects[active];
    auto ids = selectedPoints();
    auto other = mirror ? twins(m, ids) : std::vector<int>{};
    m.rotate(ids, c, axis, radians);
    m.rotate(other, {-c[0], c[1], c[2]}, {-axis[0], axis[1], axis[2]}, -radians);
}

void Builder::scale(const Vec3& s) {
    Vec3 c = pivot();
    if (part == Part::Object) {
        for (int o : selected) {
            std::vector<int> all(objects[o].points.size());
            for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
            objects[o].scale(all, c, s);
        }
        return;
    }
    if (active < 0) return;
    PolyMesh& m = objects[active];
    auto ids = selectedPoints();
    auto other = mirror ? twins(m, ids) : std::vector<int>{};
    m.scale(ids, c, s);
    m.scale(other, {-c[0], c[1], c[2]}, s);
}

std::vector<Op> Builder::ops() const {
    switch (part) {
    case Part::Object: return selected.empty() ? std::vector<Op>{} : std::vector<Op>{Op::Delete};
    case Part::Face:
        return selected.empty() ? std::vector<Op>{}
                                : std::vector<Op>{Op::Extrude, Op::Inset, Op::Bevel, Op::LoopCut, Op::Delete};
    case Part::Edge:
        return edges.empty() ? std::vector<Op>{}
                             : std::vector<Op>{Op::Extrude, Op::Bevel, Op::LoopCut, Op::Merge, Op::Delete};
    case Part::Point:
        return selected.empty() ? std::vector<Op>{} : std::vector<Op>{Op::Bevel, Op::Merge, Op::Delete};
    }
    return {};
}

void Builder::begin() {
    checkpoint();
    base_ = snap();
    editing_ = true;
}

void Builder::end() { editing_ = false; }

void Builder::cancel() {
    if (!editing_) return;
    restore(base_);
    undo_.pop_back();
    editing_ = false;
}

void Builder::fromBase() {
    if (editing_) restore(base_);
}

void Builder::setMove(const Vec3& d) { fromBase(); move(d); }
void Builder::setRotate(const Vec3& axis, float radians) { fromBase(); rotate(axis, radians); }
void Builder::setScale(const Vec3& s) { fromBase(); scale(s); }

std::vector<int> Builder::twinFaces(const PolyMesh& m, const std::vector<int>& faceIds) const {
    std::vector<int> out;
    std::unordered_set<int> in(faceIds.begin(), faceIds.end());
    for (int f : faceIds) {
        // The twin face uses the twins of this face's points (points on x = 0 are their own twin).
        std::unordered_set<int> want;
        for (int p : m.faces[f]) {
            auto tw = twins(m, {p});
            want.insert(tw.empty() ? p : tw[0]);
        }
        for (int g = 0; g < int(m.faces.size()); ++g) {
            if (in.count(g) || m.faces[g].size() != want.size()) continue;
            bool same = true;
            for (int p : m.faces[g]) same &= want.count(p) > 0;
            if (same) { out.push_back(g); in.insert(g); break; }
        }
    }
    return out;
}

std::vector<std::array<int, 2>> Builder::selectedEdges() const {
    if (active < 0) return {};
    if (part == Part::Edge) return edges;
    // Faces and points: every edge whose two points are selected.
    auto pts = selectedPoints();
    std::unordered_set<int> in(pts.begin(), pts.end());
    std::vector<std::array<int, 2>> out;
    std::unordered_set<uint64_t> seen;
    for (const auto& f : objects[active].faces)
        for (size_t i = 0; i < f.size(); ++i) {
            int a = f[i], b = f[(i + 1) % f.size()];
            uint64_t k = (uint64_t(uint32_t(std::min(a, b))) << 32) | uint32_t(std::max(a, b));
            if (in.count(a) && in.count(b) && seen.insert(k).second) out.push_back(ordered({a, b}));
        }
    return out;
}

Vec3 Builder::normal() const {
    if (active < 0) return {0, 1, 0};
    const PolyMesh& m = objects[active];
    std::vector<int> faces = selectedFaces();
    if (faces.empty()) {
        auto pts = selectedPoints();
        std::unordered_set<int> in(pts.begin(), pts.end());
        for (int f = 0; f < int(m.faces.size()); ++f)
            for (int p : m.faces[f])
                if (in.count(p)) { faces.push_back(f); break; }
    }
    Vec3 n{0, 0, 0};
    for (int f : faces) {
        Vec3 fn = m.faceNormal(f);
        for (int k = 0; k < 3; ++k) n[k] += fn[k];
    }
    float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    return l > 1e-6f ? Vec3{n[0] / l, n[1] / l, n[2] / l} : Vec3{0, 1, 0};
}

void Builder::setExtrude(float distance, const Vec3& offset) {
    fromBase();
    if (active < 0) return;
    PolyMesh& m = objects[active];
    if (part == Part::Face) {
        auto other = mirror ? twinFaces(m, selected) : std::vector<int>{};
        m.extrudeFaces(selected, distance);
        if (!other.empty()) m.extrudeFaces(other, distance);
    } else if (part == Part::Edge) {
        std::vector<std::array<int, 2>> mirrored;
        if (mirror)
            for (const auto& e : edges) {
                auto a = twins(m, {e[0]}), b = twins(m, {e[1]});
                if (!a.empty() || !b.empty())
                    mirrored.push_back({a.empty() ? e[0] : a[0], b.empty() ? e[1] : b[0]});
            }
        std::vector<int> made = m.extrudeEdges(edges, offset);
        if (!mirrored.empty()) m.extrudeEdges(mirrored, {-offset[0], offset[1], offset[2]});
        // The new edges become the selection, so the next drag keeps pulling them.
        std::vector<std::array<int, 2>> fresh;
        size_t k = 0;
        std::unordered_map<int, int> copy;
        for (const auto& e : edges)
            for (int p : e)
                if (!copy.count(p) && k < made.size()) copy[p] = made[k++];
        for (const auto& e : edges) fresh.push_back(ordered({copy[e[0]], copy[e[1]]}));
        edges = fresh;
    }
}

void Builder::setInset(float amount) {
    fromBase();
    if (active < 0 || part != Part::Face) return;
    PolyMesh& m = objects[active];
    auto all = selected;
    if (mirror) for (int f : twinFaces(m, selected)) all.push_back(f);
    m.insetFaces(all, amount);
}

void Builder::setBevel(float width, int segments) {
    fromBase();
    if (active < 0) return;
    PolyMesh& m = objects[active];
    auto list = selectedEdges();
    if (mirror) {
        size_t n = list.size();
        for (size_t i = 0; i < n; ++i) {
            auto a = twins(m, {list[i][0]}), b = twins(m, {list[i][1]});
            if (!a.empty() || !b.empty()) list.push_back({a.empty() ? list[i][0] : a[0], b.empty() ? list[i][1] : b[0]});
        }
    }
    m.bevelEdges(list, width, segments);
    selected.clear();
    edges.clear();
}

void Builder::setLoopCut(int a, int b, float t) {
    fromBase();
    if (active < 0) return;
    PolyMesh& m = objects[active];
    auto made = m.loopCut(a, b, t);
    if (made.empty()) return;
    // Select the new loop, so it can be slid or beveled next.
    selected.clear();
    edges.clear();
    if (part == Part::Point) selected = made;
    else if (part == Part::Edge || part == Part::Face) {
        std::unordered_set<int> in(made.begin(), made.end());
        for (const auto& f : m.faces)
            for (size_t i = 0; i < f.size(); ++i) {
                int p = f[i], q = f[(i + 1) % f.size()];
                if (p < q && in.count(p) && in.count(q)) edges.push_back({p, q});
            }
        if (part == Part::Face) part = Part::Edge;
    }
}

void Builder::merge() {
    if (active < 0) return;
    PolyMesh& m = objects[active];
    auto pts = selectedPoints();
    // Merging renumbers points, so the mirrored side is found again by position afterwards.
    std::vector<Vec3> twinAt;
    if (mirror)
        for (int p : twins(m, pts)) twinAt.push_back(m.points[p]);
    m.merge(pts);
    if (twinAt.size() >= 2) {
        std::vector<int> again;
        for (int i = 0; i < int(m.points.size()); ++i)
            for (const Vec3& q : twinAt)
                if (m.points[i] == q) { again.push_back(i); break; }
        m.merge(again);
    }
    selected.clear();
    edges.clear();
}

void Builder::remove() {
    if (part == Part::Object) {
        std::vector<int> ids = selected;
        std::sort(ids.rbegin(), ids.rend());
        for (int o : ids) objects.erase(objects.begin() + o);
        selected.clear();
        active = -1;
        return;
    }
    if (active < 0) return;
    PolyMesh& m = objects[active];
    if (part == Part::Face) {
        auto all = selected;
        if (mirror) for (int f : twinFaces(m, selected)) all.push_back(f);
        m.deleteFaces(all);
    } else if (part == Part::Edge) {
        auto list = selectedEdges();
        m.deleteEdges(list);
    } else {
        auto pts = selectedPoints();
        if (mirror) for (int p : twins(m, pts)) pts.push_back(p);
        m.deletePoints(pts);
    }
    selected.clear();
    edges.clear();
}

Builder::Snapshot Builder::snap() const { return {objects, active, selected, edges}; }

void Builder::restore(const Snapshot& s) {
    objects = s.objects;
    active = s.active;
    selected = s.selected;
    edges = s.edges;
}

void Builder::checkpoint() {
    undo_.push_back(snap());
    if (undo_.size() > kUndoSteps) undo_.erase(undo_.begin());
    redo_.clear();
}

bool Builder::undo() {
    if (undo_.empty()) return false;
    redo_.push_back(snap());
    restore(undo_.back());
    undo_.pop_back();
    return true;
}

bool Builder::redo() {
    if (redo_.empty()) return false;
    undo_.push_back(snap());
    restore(redo_.back());
    redo_.pop_back();
    return true;
}

}  // namespace avi
