#include "mesh.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace avi {

namespace {

constexpr float kPi = 3.14159265358979f;

Vec3 add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 mul(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
Vec3 normalize(const Vec3& a) {
    float l = std::sqrt(dot(a, a));
    return l > 1e-12f ? mul(a, 1.0f / l) : Vec3{0, 1, 0};
}
Vec3 lerp(const Vec3& a, const Vec3& b, float t) { return add(a, mul(sub(b, a), t)); }

uint64_t edgeKey(int a, int b) {
    if (a > b) std::swap(a, b);
    return (uint64_t(uint32_t(a)) << 32) | uint32_t(b);
}

// Undirected edge to the faces that use it.
std::unordered_map<uint64_t, std::vector<int>> edgeFaces(const PolyMesh& m) {
    std::unordered_map<uint64_t, std::vector<int>> map;
    for (int f = 0; f < int(m.faces.size()); ++f) {
        const auto& p = m.faces[f];
        for (size_t i = 0; i < p.size(); ++i) map[edgeKey(p[i], p[(i + 1) % p.size()])].push_back(f);
    }
    return map;
}

int indexIn(const std::vector<int>& face, int p) {
    for (size_t i = 0; i < face.size(); ++i)
        if (face[i] == p) return int(i);
    return -1;
}

bool hasEdge(const std::vector<int>& face, int a, int b) {
    int i = indexIn(face, a);
    if (i < 0) return false;
    int n = int(face.size());
    return face[(i + 1) % n] == b || face[(i + n - 1) % n] == b;
}

// Makes every face of a closed convex shape face away from its middle.
void orientOutward(PolyMesh& m) {
    Vec3 mid{0, 0, 0};
    for (const auto& p : m.points) mid = add(mid, p);
    mid = mul(mid, 1.0f / float(m.points.size()));
    for (int f = 0; f < int(m.faces.size()); ++f)
        if (dot(m.faceNormal(f), sub(m.faceCenter(f), mid)) < 0) std::reverse(m.faces[f].begin(), m.faces[f].end());
}

}  // namespace

// ------------------------------------------------------------------ shapes (1 unit across, centered on the origin)

PolyMesh PolyMesh::make(Shape shape, int segments) {
    PolyMesh m;
    int n = std::max(3, segments);
    switch (shape) {
    case Shape::Box:
        for (int i = 0; i < 8; ++i)
            m.points.push_back({(i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f});
        m.faces = {{0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 6, 7, 5}};
        orientOutward(m);
        break;
    case Shape::Plane:
        m.points = {{-0.5f, 0, -0.5f}, {0.5f, 0, -0.5f}, {0.5f, 0, 0.5f}, {-0.5f, 0, 0.5f}};
        m.faces = {{0, 3, 2, 1}};  // faces up
        break;
    case Shape::Cylinder:
    case Shape::Cone: {
        bool cone = shape == Shape::Cone;
        for (int i = 0; i < n; ++i) {
            float a = 2 * kPi * float(i) / float(n);
            m.points.push_back({0.5f * std::cos(a), -0.5f, 0.5f * std::sin(a)});
        }
        if (cone) {
            m.points.push_back({0, 0.5f, 0});
            for (int i = 0; i < n; ++i) m.faces.push_back({i, (i + 1) % n, n});
        } else {
            for (int i = 0; i < n; ++i) m.points.push_back({m.points[i][0], 0.5f, m.points[i][2]});
            for (int i = 0; i < n; ++i) m.faces.push_back({i, (i + 1) % n, n + (i + 1) % n, n + i});
            std::vector<int> top;
            for (int i = 0; i < n; ++i) top.push_back(n + i);
            m.faces.push_back(top);
        }
        std::vector<int> bottom;
        for (int i = 0; i < n; ++i) bottom.push_back(i);
        m.faces.push_back(bottom);
        orientOutward(m);
        break;
    }
    case Shape::Sphere: {
        int rings = std::max(2, n / 2);
        m.points.push_back({0, -0.5f, 0});
        for (int r = 1; r < rings; ++r) {
            float phi = kPi * float(r) / float(rings) - kPi / 2;
            for (int i = 0; i < n; ++i) {
                float a = 2 * kPi * float(i) / float(n);
                m.points.push_back({0.5f * std::cos(phi) * std::cos(a), 0.5f * std::sin(phi),
                                    0.5f * std::cos(phi) * std::sin(a)});
            }
        }
        int top = int(m.points.size());
        m.points.push_back({0, 0.5f, 0});
        auto at = [n](int ring, int i) { return 1 + (ring - 1) * n + (i % n); };
        for (int i = 0; i < n; ++i) m.faces.push_back({0, at(1, i), at(1, i + 1)});
        for (int r = 1; r < rings - 1; ++r)
            for (int i = 0; i < n; ++i) m.faces.push_back({at(r, i), at(r + 1, i), at(r + 1, i + 1), at(r, i + 1)});
        for (int i = 0; i < n; ++i) m.faces.push_back({at(rings - 1, i), top, at(rings - 1, i + 1)});
        orientOutward(m);
        break;
    }
    }
    return m;
}

// ------------------------------------------------------------------ queries

Vec3 PolyMesh::faceNormal(int f) const {
    const auto& p = faces[f];
    Vec3 n{0, 0, 0};
    for (size_t i = 0; i < p.size(); ++i) {
        const Vec3& a = points[p[i]];
        const Vec3& b = points[p[(i + 1) % p.size()]];
        n[0] += (a[1] - b[1]) * (a[2] + b[2]);
        n[1] += (a[2] - b[2]) * (a[0] + b[0]);
        n[2] += (a[0] - b[0]) * (a[1] + b[1]);
    }
    return normalize(n);
}

Vec3 PolyMesh::faceCenter(int f) const { return center(faces[f]); }

Vec3 PolyMesh::center(const std::vector<int>& ids) const {
    Vec3 c{0, 0, 0};
    if (ids.empty()) return c;
    for (int i : ids) c = add(c, points[i]);
    return mul(c, 1.0f / float(ids.size()));
}

std::vector<int> PolyMesh::pointsOfFaces(const std::vector<int>& faceIds) const {
    std::vector<int> out;
    std::unordered_set<int> seen;
    for (int f : faceIds)
        for (int p : faces[f])
            if (seen.insert(p).second) out.push_back(p);
    return out;
}

namespace {

struct RingStep { int face, u, v; };  // the face, and the edge u-v the ring enters it through

// Walks quads across opposite edges, starting in face f through edge u-v. Stops at a border, a non-quad or `stop`.
std::vector<RingStep> walkRing(const PolyMesh& m, const std::unordered_map<uint64_t, std::vector<int>>& ef,
                               int f, int u, int v, int stop) {
    std::vector<RingStep> steps;
    while (f >= 0 && m.faces[f].size() == 4) {
        steps.push_back({f, u, v});
        const auto& q = m.faces[f];
        int iu = indexIn(q, u), iv = indexIn(q, v);
        int dir = (iv == (iu + 1) % 4) ? 1 : 3;
        int u2 = q[(iu + 4 - dir) % 4], v2 = q[(iv + dir) % 4];
        int next = -1;
        auto it = ef.find(edgeKey(u2, v2));
        if (it != ef.end())
            for (int g : it->second)
                if (g != f) next = g;
        if (next == stop || next < 0) break;
        bool seen = false;
        for (const auto& s : steps) seen |= s.face == next;
        if (seen) break;
        f = next; u = u2; v = v2;
    }
    return steps;
}

std::vector<RingStep> fullRing(const PolyMesh& m, int a, int b, bool* closed) {
    auto ef = edgeFaces(m);
    auto it = ef.find(edgeKey(a, b));
    *closed = false;
    if (it == ef.end()) return {};
    const auto& around = it->second;
    auto forward = walkRing(m, ef, around[0], a, b, around[0]);
    if (around.size() < 2) return forward;
    for (const auto& s : forward) if (s.face == around[1]) { *closed = true; return forward; }
    auto back = walkRing(m, ef, around[1], a, b, around[0]);
    std::vector<RingStep> out(back.rbegin(), back.rend());
    out.insert(out.end(), forward.begin(), forward.end());
    return out;
}

}  // namespace

std::vector<int> PolyMesh::faceRing(int a, int b) const {
    bool closed;
    std::vector<int> out;
    for (const auto& s : fullRing(*this, a, b, &closed)) out.push_back(s.face);
    return out;
}

std::vector<std::array<int, 2>> PolyMesh::edgeLoop(int a, int b) const {
    // Faces around each point.
    std::vector<std::vector<int>> pointFaces(points.size());
    for (int f = 0; f < int(faces.size()); ++f)
        for (int p : faces[f]) pointFaces[p].push_back(f);

    // From edge u->v, the edge that leaves v straight across: v must have exactly four edges and four faces.
    auto next = [&](int u, int v) -> int {
        if (pointFaces[v].size() != 4) return -1;
        std::unordered_set<int> neighbors;
        for (int f : pointFaces[v]) {
            const auto& q = faces[f];
            int i = indexIn(q, v), n = int(q.size());
            neighbors.insert(q[(i + 1) % n]);
            neighbors.insert(q[(i + n - 1) % n]);
        }
        if (neighbors.size() != 4) return -1;
        for (int w : neighbors) {
            if (w == u) continue;
            bool sharesFace = false;
            for (int f : pointFaces[v]) sharesFace |= hasEdge(faces[f], u, v) && hasEdge(faces[f], v, w);
            if (!sharesFace) return w;
        }
        return -1;
    };

    std::vector<std::array<int, 2>> loop{{a, b}};
    std::unordered_set<uint64_t> seen{edgeKey(a, b)};
    for (int side = 0; side < 2; ++side) {
        int u = side ? b : a, v = side ? a : b;
        for (int w; (w = next(u, v)) >= 0 && seen.insert(edgeKey(v, w)).second; u = v, v = w) {
            if (side) loop.insert(loop.begin(), {w, v});
            else loop.push_back({v, w});
        }
    }
    return loop;
}

// ------------------------------------------------------------------ edits

void PolyMesh::translate(const std::vector<int>& ids, const Vec3& d) {
    for (int i : ids) points[i] = add(points[i], d);
}

void PolyMesh::rotate(const std::vector<int>& ids, const Vec3& pivot, const Vec3& axis, float radians) {
    Vec3 k = normalize(axis);
    float c = std::cos(radians), s = std::sin(radians);
    for (int i : ids) {
        Vec3 v = sub(points[i], pivot);
        Vec3 r = add(add(mul(v, c), mul(cross(k, v), s)), mul(k, dot(k, v) * (1 - c)));
        points[i] = add(pivot, r);
    }
}

void PolyMesh::scale(const std::vector<int>& ids, const Vec3& pivot, const Vec3& s) {
    for (int i : ids) {
        Vec3 v = sub(points[i], pivot);
        points[i] = add(pivot, {v[0] * s[0], v[1] * s[1], v[2] * s[2]});
    }
}

std::vector<int> PolyMesh::extrudeFaces(const std::vector<int>& faceIds, float distance) {
    std::unordered_set<int> selected(faceIds.begin(), faceIds.end());
    // Count how many selected faces use each edge: the region's border edges are used once.
    std::unordered_map<uint64_t, int> uses;
    Vec3 normal{0, 0, 0};
    for (int f : faceIds) {
        const auto& p = faces[f];
        for (size_t i = 0; i < p.size(); ++i) ++uses[edgeKey(p[i], p[(i + 1) % p.size()])];
        normal = add(normal, faceNormal(f));
    }
    normal = normalize(normal);

    std::unordered_map<int, int> copy;
    for (int p : pointsOfFaces(faceIds)) {
        copy[p] = int(points.size());
        points.push_back(add(points[p], mul(normal, distance)));
    }
    for (int f : faceIds) {
        std::vector<int> old = faces[f];
        for (size_t i = 0; i < old.size(); ++i) {
            int p = old[i], q = old[(i + 1) % old.size()];
            if (uses[edgeKey(p, q)] == 1) faces.push_back({p, q, copy[q], copy[p]});
        }
        for (int& p : faces[f]) p = copy[p];
    }
    compact();
    return faceIds;
}

std::vector<int> PolyMesh::insetFaces(const std::vector<int>& faceIds, float amount) {
    amount = std::clamp(amount, 0.0f, 0.99f);
    for (int f : faceIds) {
        std::vector<int> outer = faces[f];
        Vec3 c = faceCenter(f);
        std::vector<int> inner;
        for (int p : outer) {
            inner.push_back(int(points.size()));
            points.push_back(lerp(points[p], c, amount));
        }
        faces[f] = inner;
        size_t n = outer.size();
        for (size_t i = 0; i < n; ++i)
            faces.push_back({outer[i], outer[(i + 1) % n], inner[(i + 1) % n], inner[i]});
    }
    return faceIds;
}

std::vector<int> PolyMesh::loopCut(int a, int b, float t) {
    bool closed;
    auto ring = fullRing(*this, a, b, &closed);
    if (ring.empty()) return {};

    // Orient each crossing edge so its first point is on a's side, then make one new point per crossing edge.
    std::unordered_map<uint64_t, int> split;
    std::vector<int> made;
    auto splitAt = [&](int u, int v) {
        auto [it, fresh] = split.try_emplace(edgeKey(u, v), int(points.size()));
        if (fresh) {
            points.push_back(lerp(points[u], points[v], t));
            made.push_back(it->second);
        }
        return it->second;
    };
    // The ring's steps were walked from both sides of a-b; re-walk them in one direction to carry "a's side".
    std::vector<std::array<int, 4>> cuts;  // face, u, v (u on a's side), and unused
    {
        int u = a, v = b;
        // Find a-b's step, then go outward each way keeping orientation.
        int start = 0;
        for (size_t i = 0; i < ring.size(); ++i)
            if (edgeKey(ring[i].u, ring[i].v) == edgeKey(a, b)) start = int(i);  // last match: a-b's forward step
        auto oriented = [&](int f, int pu, int pv, int& nu, int& nv) {
            const auto& q = faces[f];
            int iu = indexIn(q, pu), iv = indexIn(q, pv);
            int dir = (iv == (iu + 1) % 4) ? 1 : 3;
            nu = q[(iu + 4 - dir) % 4];
            nv = q[(iv + dir) % 4];
        };
        for (int i = start, cu = u, cv = v; i < int(ring.size()); ++i) {
            cuts.push_back({ring[i].face, cu, cv, 0});
            oriented(ring[i].face, cu, cv, cu, cv);
        }
        for (int i = start - 1, cu = u, cv = v; i >= 0; --i) {
            oriented(ring[i].face, cu, cv, cu, cv);  // cu-cv is now the edge on the far side of face i
            cuts.push_back({ring[i].face, cu, cv, 0});
        }
    }

    std::unordered_set<int> ringFaces;
    for (const auto& c : cuts) {
        int f = c[0];
        ringFaces.insert(f);
        const auto& q = faces[f];
        int iu = indexIn(q, c[1]), iv = indexIn(q, c[2]);
        int dir = (iv == (iu + 1) % 4) ? 1 : 3;
        int u2 = q[(iu + 4 - dir) % 4], v2 = q[(iv + dir) % 4];
        int s1 = splitAt(c[1], c[2]), s2 = splitAt(u2, v2);
        // Insert both new points into the loop, then cut it in two between them.
        std::vector<int> loop;
        for (int i = 0; i < 4; ++i) {
            int p = q[i], n = q[(i + 1) % 4];
            loop.push_back(p);
            if (edgeKey(p, n) == edgeKey(c[1], c[2])) loop.push_back(s1);
            if (edgeKey(p, n) == edgeKey(u2, v2)) loop.push_back(s2);
        }
        int i1 = indexIn(loop, s1), i2 = indexIn(loop, s2);
        if (i1 > i2) std::swap(i1, i2);
        std::vector<int> first(loop.begin() + i1, loop.begin() + i2 + 1);
        std::vector<int> second(loop.begin() + i2, loop.end());
        second.insert(second.end(), loop.begin(), loop.begin() + i1 + 1);
        faces[f] = first;
        faces.push_back(second);
    }
    // Faces beside the ring's open ends get the new point too, so the surface stays closed.
    for (int f = 0; f < int(faces.size()); ++f) {
        if (ringFaces.count(f)) continue;
        auto& p = faces[f];
        std::vector<int> out;
        for (size_t i = 0; i < p.size(); ++i) {
            out.push_back(p[i]);
            auto it = split.find(edgeKey(p[i], p[(i + 1) % p.size()]));
            if (it != split.end()) out.push_back(it->second);
        }
        p = out;
    }
    return made;
}

std::vector<int> PolyMesh::extrudeEdges(const std::vector<std::array<int, 2>>& edges, const Vec3& offset) {
    std::unordered_map<int, int> copy;
    std::vector<int> made;
    auto dup = [&](int p) {
        auto [it, fresh] = copy.try_emplace(p, int(points.size()));
        if (fresh) {
            points.push_back(add(points[p], offset));
            made.push_back(it->second);
        }
        return it->second;
    };
    for (const auto& e : edges) {
        int a = e[0], b = e[1];
        bool forward = false;
        for (const auto& f : faces) {
            int i = indexIn(f, a);
            if (i >= 0 && f[(i + 1) % f.size()] == b) { forward = true; break; }
        }
        if (!forward) std::swap(a, b);  // the new face runs against the face that already has a->b
        faces.push_back({b, a, dup(a), dup(b)});
    }
    return made;
}

void PolyMesh::bevelEdges(const std::vector<std::array<int, 2>>& edges, float width, int segments) {
    auto ef = edgeFaces(*this);
    std::unordered_set<uint64_t> bevel;
    std::unordered_set<int> touched;
    for (const auto& e : edges) {
        auto it = ef.find(edgeKey(e[0], e[1]));
        if (it == ef.end() || it->second.size() != 2) continue;
        bevel.insert(edgeKey(e[0], e[1]));
        touched.insert(e[0]);
        touched.insert(e[1]);
    }
    if (bevel.empty() || width <= 0) return;
    segments = std::clamp(segments, 1, 8);

    // Keep the cut inside the shortest edge it touches, so faces never fold over.
    float shortest = std::numeric_limits<float>::max();
    for (const auto& f : faces)
        for (size_t i = 0; i < f.size(); ++i) {
            int a = f[i], b = f[(i + 1) % f.size()];
            if (touched.count(a) || touched.count(b)) {
                Vec3 d = sub(points[b], points[a]);
                shortest = std::min(shortest, std::sqrt(dot(d, d)));
            }
        }
    float w = std::min(width, shortest * 0.45f);
    size_t oldCount = points.size();
    auto dir = [&](int from, int to) { return normalize(sub(points[to], points[from])); };

    std::unordered_map<uint64_t, int> slide;  // (v, x) as v<<32|x: the point w along v->x
    auto slideAt = [&](int v, int x) {
        uint64_t k = (uint64_t(uint32_t(v)) << 32) | uint32_t(x);
        auto [it, fresh] = slide.try_emplace(k, int(points.size()));
        if (fresh) points.push_back(add(points[v], mul(dir(v, x), w)));
        return it->second;
    };
    // For each beveled edge a->b as a face runs it, the new points standing in for a and b in that face.
    std::unordered_map<uint64_t, std::array<int, 2>> sides;
    auto directed = [](int a, int b) { return (uint64_t(uint32_t(a)) << 32) | uint32_t(b); };

    std::vector<std::vector<int>> rebuilt(faces.size());
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        const auto& f = faces[fi];
        size_t n = f.size();
        std::vector<int> corner(n, -1);
        auto& out = rebuilt[fi];
        for (size_t i = 0; i < n; ++i) {
            int v = f[i], p = f[(i + n - 1) % n], nx = f[(i + 1) % n];
            if (!touched.count(v)) { out.push_back(v); corner[i] = v; continue; }
            bool bp = bevel.count(edgeKey(p, v)) > 0, bn = bevel.count(edgeKey(v, nx)) > 0;
            if (bp && bn) {
                int c = int(points.size());
                points.push_back(add(points[v], mul(add(dir(v, p), dir(v, nx)), w)));
                out.push_back(c);
                corner[i] = c;
            } else if (bp) {
                corner[i] = slideAt(v, nx);
                out.push_back(corner[i]);
            } else if (bn) {
                corner[i] = slideAt(v, p);
                out.push_back(corner[i]);
            } else {
                out.push_back(slideAt(v, p));
                out.push_back(slideAt(v, nx));
            }
        }
        for (size_t i = 0; i < n; ++i) {
            int a = f[i], b = f[(i + 1) % n];
            if (bevel.count(edgeKey(a, b))) sides[directed(a, b)] = {corner[i], corner[(i + 1) % n]};
        }
    }
    faces.swap(rebuilt);

    // A strip of faces along each beveled edge, curving around the old edge when there is more than one.
    for (uint64_t key : bevel) {
        int v = int(key >> 32), x = int(key & 0xffffffffu);
        auto s1 = sides.find(directed(v, x)), s2 = sides.find(directed(x, v));
        if (s1 == sides.end() || s2 == sides.end()) continue;
        auto arc = [&](int a, int b, int around) {
            std::vector<int> ids{a};
            for (int k = 1; k < segments; ++k) {
                float t = float(k) / float(segments);
                Vec3 p = add(add(mul(points[a], (1 - t) * (1 - t)), mul(points[around], 2 * t * (1 - t))),
                             mul(points[b], t * t));
                ids.push_back(int(points.size()));
                points.push_back(p);
            }
            ids.push_back(b);
            return ids;
        };
        auto atV = arc(s1->second[0], s2->second[1], v);
        auto atX = arc(s1->second[1], s2->second[0], x);
        for (int k = 0; k < segments; ++k) faces.push_back({atX[k], atV[k], atV[k + 1], atX[k + 1]});
    }

    // Close the corners: new points' edges that only one face uses get a face on the other side.
    std::unordered_map<uint64_t, int> used;
    for (const auto& f : faces)
        for (size_t i = 0; i < f.size(); ++i) ++used[directed(f[i], f[(i + 1) % f.size()])];
    std::unordered_map<int, int> next;
    for (const auto& f : faces)
        for (size_t i = 0; i < f.size(); ++i) {
            int a = f[i], b = f[(i + 1) % f.size()];
            if (size_t(a) >= oldCount && size_t(b) >= oldCount && !used.count(directed(b, a))) next[b] = a;
        }
    while (!next.empty()) {
        int start = next.begin()->first;
        std::vector<int> loop{start};
        int at = start;
        bool closed = false;
        for (size_t guard = 0, limit = next.size(); guard <= limit; ++guard) {
            auto it = next.find(at);
            if (it == next.end()) break;
            at = it->second;
            next.erase(it);
            if (at == start) { closed = true; break; }
            loop.push_back(at);
        }
        if (closed && loop.size() >= 3) faces.push_back(loop);
    }
    compact();
}

void PolyMesh::deleteEdges(const std::vector<std::array<int, 2>>& edges) {
    std::unordered_set<uint64_t> gone;
    for (const auto& e : edges) gone.insert(edgeKey(e[0], e[1]));
    std::vector<int> ids;
    for (int f = 0; f < int(faces.size()); ++f)
        for (size_t i = 0; i < faces[f].size(); ++i)
            if (gone.count(edgeKey(faces[f][i], faces[f][(i + 1) % faces[f].size()]))) { ids.push_back(f); break; }
    deleteFaces(ids);
}

void PolyMesh::merge(const std::vector<int>& ids) {
    if (ids.size() < 2) return;
    int keep = ids[0];
    points[keep] = center(ids);
    std::unordered_set<int> gone(ids.begin() + 1, ids.end());
    for (auto& face : faces) {
        for (int& p : face) if (gone.count(p)) p = keep;
        std::vector<int> out;
        for (size_t i = 0; i < face.size(); ++i)
            if (face[i] != face[(i + 1) % face.size()]) out.push_back(face[i]);
        face = out;
    }
    faces.erase(std::remove_if(faces.begin(), faces.end(), [](const std::vector<int>& f) { return f.size() < 3; }),
                faces.end());
    compact();
}

void PolyMesh::deleteFaces(std::vector<int> ids) {
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) faces.erase(faces.begin() + *it);
    compact();
}

void PolyMesh::deletePoints(const std::vector<int>& ids) {
    std::unordered_set<int> gone(ids.begin(), ids.end());
    faces.erase(std::remove_if(faces.begin(), faces.end(),
                               [&](const std::vector<int>& f) {
                                   for (int p : f) if (gone.count(p)) return true;
                                   return false;
                               }),
                faces.end());
    compact();
}

void PolyMesh::mirrorX() {
    constexpr float kOnMiddle = 1e-4f;
    std::vector<int> twin(points.size());
    size_t count = points.size();
    for (size_t i = 0; i < count; ++i) {
        if (std::fabs(points[i][0]) < kOnMiddle) {
            points[i][0] = 0;
            twin[i] = int(i);
        } else {
            twin[i] = int(points.size());
            points.push_back({-points[i][0], points[i][1], points[i][2]});
        }
    }
    size_t faceCount = faces.size();
    for (size_t f = 0; f < faceCount; ++f) {
        std::vector<int> m;
        for (auto it = faces[f].rbegin(); it != faces[f].rend(); ++it) m.push_back(twin[*it]);
        faces.push_back(m);
    }
}

void PolyMesh::compact() {
    std::vector<int> remap(points.size(), -1);
    for (const auto& f : faces) for (int p : f) remap[p] = 0;
    std::vector<Vec3> kept;
    for (size_t i = 0; i < points.size(); ++i)
        if (remap[i] == 0) { remap[i] = int(kept.size()); kept.push_back(points[i]); }
    points.swap(kept);
    for (auto& f : faces) for (int& p : f) p = remap[p];
}

// ------------------------------------------------------------------ drawing

void PolyMesh::triangulate(std::vector<float>& out, std::vector<int>& triangleFace) const {
    out.clear();
    triangleFace.clear();
    for (int f = 0; f < int(faces.size()); ++f) {
        const auto& p = faces[f];
        if (p.size() < 3) continue;
        Vec3 n = faceNormal(f);
        for (size_t i = 1; i + 1 < p.size(); ++i) {
            for (int k : {p[0], p[i], p[i + 1]}) {
                const Vec3& v = points[k];
                out.insert(out.end(), {v[0], v[1], v[2], n[0], n[1], n[2]});
            }
            triangleFace.push_back(f);
        }
    }
}

}  // namespace avi

namespace avi {

// ------------------------------------------------------------------ more edits

std::vector<int> PolyMesh::subdivide(const std::vector<int>& faceIds, float smooth) {
    smooth = std::clamp(smooth, 0.0f, 1.0f);
    std::unordered_set<int> inSel(faceIds.begin(), faceIds.end());
    if (inSel.empty()) return {};
    auto ef = edgeFaces(*this);

    // Face points for every face beside the selection too, since smoothing reads them.
    std::unordered_map<int, Vec3> facePt;
    auto fp = [&](int f) {
        auto it = facePt.find(f);
        if (it != facePt.end()) return it->second;
        return facePt[f] = faceCenter(f);
    };

    // Edge points: midpoints pulled toward the average of the two face points.
    std::unordered_map<uint64_t, int> edgePt;
    std::vector<Vec3> added;
    size_t base = points.size();
    for (int f : faceIds) {
        const auto& p = faces[f];
        for (size_t i = 0; i < p.size(); ++i) {
            int a = p[i], b = p[(i + 1) % p.size()];
            uint64_t k = edgeKey(a, b);
            if (edgePt.count(k)) continue;
            Vec3 mid = lerp(points[a], points[b], 0.5f);
            Vec3 pos = mid;
            const auto& around = ef[k];
            if (around.size() == 2 && inSel.count(around[0]) && inSel.count(around[1])) {
                Vec3 cc = mul(add(add(points[a], points[b]), add(fp(around[0]), fp(around[1]))), 0.25f);
                pos = lerp(mid, cc, smooth);
            }
            edgePt[k] = int(base + added.size());
            added.push_back(pos);
        }
    }

    // Old points with every face around them selected move toward their smooth position.
    std::vector<Vec3> moved = points;
    if (smooth > 0) {
        std::vector<std::vector<int>> pf(points.size());
        for (int f = 0; f < int(faces.size()); ++f)
            for (int q : faces[f]) pf[q].push_back(f);
        for (int v : pointsOfFaces(faceIds)) {
            bool inside = true;
            for (int f : pf[v]) inside &= inSel.count(f) > 0;
            if (!inside || pf[v].size() < 3) continue;
            // Neighbors through edges, each edge shared by exactly two faces.
            std::unordered_set<int> nb;
            bool closed = true;
            for (int f : pf[v]) {
                const auto& q = faces[f];
                int i = indexIn(q, v), n = int(q.size());
                for (int w : {q[(i + 1) % n], q[(i + n - 1) % n]}) {
                    nb.insert(w);
                    closed &= ef[edgeKey(v, w)].size() == 2;
                }
            }
            if (!closed) continue;
            float n = float(nb.size());
            Vec3 Q{0, 0, 0}, R{0, 0, 0};
            for (int f : pf[v]) Q = add(Q, fp(f));
            Q = mul(Q, 1.0f / float(pf[v].size()));
            for (int w : nb) R = add(R, lerp(points[v], points[w], 0.5f));
            R = mul(R, 1.0f / n);
            Vec3 cc = mul(add(add(Q, mul(R, 2)), mul(points[v], n - 3)), 1.0f / n);
            moved[v] = lerp(points[v], cc, smooth);
        }
    }
    points = moved;
    points.insert(points.end(), added.begin(), added.end());

    // Neighbors of the selection take the new edge points into their outline.
    for (int f = 0; f < int(faces.size()); ++f) {
        if (inSel.count(f)) continue;
        auto& p = faces[f];
        std::vector<int> out;
        for (size_t i = 0; i < p.size(); ++i) {
            out.push_back(p[i]);
            auto it = edgePt.find(edgeKey(p[i], p[(i + 1) % p.size()]));
            if (it != edgePt.end()) out.push_back(it->second);
        }
        p = out;
    }

    std::vector<int> made;
    for (int f : faceIds) {
        std::vector<int> p = faces[f];
        int c = int(points.size());
        points.push_back(fp(f));
        size_t n = p.size();
        for (size_t i = 0; i < n; ++i) {
            int prev = p[(i + n - 1) % n], v = p[i], next = p[(i + 1) % n];
            std::vector<int> q{v, edgePt[edgeKey(v, next)], c, edgePt[edgeKey(prev, v)]};
            if (i == 0) { faces[f] = q; made.push_back(f); }
            else { made.push_back(int(faces.size())); faces.push_back(q); }
        }
    }
    return made;
}

std::vector<int> PolyMesh::splitEdges(const std::vector<std::array<int, 2>>& edges) {
    std::unordered_map<uint64_t, int> split;
    std::vector<int> made;
    for (const auto& e : edges) {
        uint64_t k = edgeKey(e[0], e[1]);
        if (split.count(k)) continue;
        split[k] = int(points.size());
        made.push_back(int(points.size()));
        points.push_back(lerp(points[e[0]], points[e[1]], 0.5f));
    }
    for (auto& p : faces) {
        std::vector<int> out;
        for (size_t i = 0; i < p.size(); ++i) {
            out.push_back(p[i]);
            auto it = split.find(edgeKey(p[i], p[(i + 1) % p.size()]));
            if (it != split.end()) out.push_back(it->second);
        }
        p = out;
    }
    return made;
}

void PolyMesh::relax(const std::vector<int>& ids, float amount, int passes) {
    amount = std::clamp(amount, 0.0f, 1.0f);
    std::vector<std::unordered_set<int>> nb(points.size());
    std::unordered_set<int> want(ids.begin(), ids.end());
    for (const auto& f : faces)
        for (size_t i = 0; i < f.size(); ++i) {
            int a = f[i], b = f[(i + 1) % f.size()];
            if (want.count(a)) nb[a].insert(b);
            if (want.count(b)) nb[b].insert(a);
        }
    for (int pass = 0; pass < passes; ++pass) {
        std::vector<Vec3> next = points;
        for (int v : ids) {
            if (nb[v].empty()) continue;
            Vec3 avg{0, 0, 0};
            for (int w : nb[v]) avg = add(avg, points[w]);
            next[v] = lerp(points[v], mul(avg, 1.0f / float(nb[v].size())), amount);
        }
        points.swap(next);
    }
}

void PolyMesh::flipFaces(const std::vector<int>& ids) {
    for (int f : ids) std::reverse(faces[f].begin(), faces[f].end());
}

std::vector<int> PolyMesh::duplicateFaces(const std::vector<int>& ids) {
    std::unordered_map<int, int> copy;
    std::vector<int> made;
    for (int f : ids) {
        std::vector<int> q;
        for (int p : faces[f]) {
            auto [it, fresh] = copy.try_emplace(p, int(points.size()));
            if (fresh) points.push_back(points[p]);
            q.push_back(it->second);
        }
        made.push_back(int(faces.size()));
        faces.push_back(q);
    }
    return made;
}

int PolyMesh::fill(const std::vector<int>& ids, const std::vector<std::array<int, 2>>& edges) {
    std::vector<int> loop;
    // Edges that make one chain or loop give the order directly.
    if (!edges.empty()) {
        std::unordered_map<int, std::vector<int>> nb;
        for (const auto& e : edges) { nb[e[0]].push_back(e[1]); nb[e[1]].push_back(e[0]); }
        int start = edges[0][0];
        bool ok = true;
        for (auto& [p, list] : nb) {
            ok &= list.size() <= 2;
            if (list.size() == 1) start = p;
        }
        if (ok) {
            int prev = -1, at = start;
            while (at >= 0 && loop.size() <= nb.size()) {
                loop.push_back(at);
                int next = -1;
                for (int w : nb[at]) if (w != prev && w != start) { next = w; break; }
                if (next >= 0 && std::find(loop.begin(), loop.end(), next) != loop.end()) next = -1;
                prev = at;
                at = next;
            }
            if (loop.size() != nb.size()) loop.clear();
        }
    }
    if (loop.empty()) {
        // Order the points by angle around their middle, on the plane they mostly lie in.
        std::vector<int> pts(ids);
        std::sort(pts.begin(), pts.end());
        pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
        if (pts.size() < 3) return -1;
        Vec3 c = center(pts);
        Vec3 n{0, 0, 0};
        for (size_t i = 0; i < pts.size(); ++i) {
            Vec3 a = sub(points[pts[i]], c), b = sub(points[pts[(i + 1) % pts.size()]], c);
            Vec3 x = cross(a, b);
            if (dot(x, n) < 0) x = mul(x, -1);
            n = add(n, x);
        }
        n = normalize(n);
        Vec3 u = sub(points[pts[0]], c);
        u = normalize(sub(u, mul(n, dot(u, n))));
        Vec3 v = cross(n, u);
        std::sort(pts.begin(), pts.end(), [&](int a, int b) {
            Vec3 da = sub(points[a], c), db = sub(points[b], c);
            return std::atan2(dot(da, v), dot(da, u)) < std::atan2(dot(db, v), dot(db, u));
        });
        loop = pts;
    }
    if (loop.size() < 3) return -1;
    // Wind it against any face that already runs one of its edges the same way.
    int agree = 0;
    for (const auto& f : faces)
        for (size_t i = 0; i < f.size(); ++i) {
            int a = f[i], b = f[(i + 1) % f.size()];
            for (size_t j = 0; j < loop.size(); ++j) {
                int p = loop[j], q = loop[(j + 1) % loop.size()];
                if (a == p && b == q) --agree;
                if (a == q && b == p) ++agree;
            }
        }
    if (agree < 0) std::reverse(loop.begin(), loop.end());
    faces.push_back(loop);
    return int(faces.size()) - 1;
}

namespace {

// Splits edges into connected chains, each in walking order, and says whether each closes on itself.
std::vector<std::pair<std::vector<int>, bool>> chains(const std::vector<std::array<int, 2>>& edges) {
    std::unordered_map<int, std::vector<int>> nb;
    for (const auto& e : edges) { nb[e[0]].push_back(e[1]); nb[e[1]].push_back(e[0]); }
    std::unordered_set<int> used;
    std::vector<std::pair<std::vector<int>, bool>> out;
    auto walk = [&](int start) {
        std::vector<int> c{start};
        used.insert(start);
        int at = start;
        for (;;) {
            int next = -1;
            for (int w : nb[at]) if (!used.count(w)) { next = w; break; }
            if (next < 0) break;
            used.insert(next);
            c.push_back(next);
            at = next;
        }
        bool closed = c.size() > 2 && std::find(nb[at].begin(), nb[at].end(), start) != nb[at].end();
        out.push_back({c, closed});
    };
    for (auto& [p, l] : nb) if (l.size() == 1 && !used.count(p)) walk(p);
    for (auto& [p, l] : nb) if (!used.count(p)) walk(p);
    return out;
}

}  // namespace

std::vector<int> PolyMesh::bridge(const std::vector<std::array<int, 2>>& edges) {
    auto cs = chains(edges);
    if (cs.size() != 2 || cs[0].first.size() != cs[1].first.size() || cs[0].second != cs[1].second) return {};
    std::vector<int> a = cs[0].first, b = cs[1].first;
    bool closed = cs[0].second;
    size_t n = a.size();
    auto dist = [&](int p, int q) { Vec3 d = sub(points[p], points[q]); return dot(d, d); };
    // Line b up with a: best direction, and for loops the best starting point, by the shortest total span.
    float best = std::numeric_limits<float>::max();
    std::vector<int> bestB = b;
    for (int flip = 0; flip < 2; ++flip) {
        std::vector<int> bb = b;
        if (flip) std::reverse(bb.begin(), bb.end());
        for (size_t shift = 0; shift < (closed ? n : 1); ++shift) {
            float total = 0;
            for (size_t i = 0; i < n; ++i) total += dist(a[i], bb[(i + shift) % n]);
            if (total < best) {
                best = total;
                bestB.clear();
                for (size_t i = 0; i < n; ++i) bestB.push_back(bb[(i + shift) % n]);
            }
        }
    }
    b = bestB;
    std::vector<int> made;
    size_t count = closed ? n : n - 1;
    for (size_t i = 0; i < count; ++i) {
        size_t j = (i + 1) % n;
        made.push_back(int(faces.size()));
        faces.push_back({a[i], a[j], b[j], b[i]});
    }
    // Wind the strip against the faces already on a's side.
    int agree = 0;
    for (size_t f = 0; f + made.size() < faces.size(); ++f) {
        const auto& q = faces[f];
        for (size_t i = 0; i < q.size(); ++i) {
            int p = q[i], r = q[(i + 1) % q.size()];
            for (size_t k = 0; k < count; ++k) {
                int x = a[k], y = a[(k + 1) % n];
                if (p == x && r == y) --agree;
                if (p == y && r == x) ++agree;
            }
        }
    }
    if (agree < 0)
        for (int f : made) std::reverse(faces[f].begin(), faces[f].end());
    return made;
}

std::vector<std::array<int, 2>> PolyMesh::connect(const std::vector<int>& ids) {
    std::unordered_set<int> want(ids.begin(), ids.end());
    std::vector<std::array<int, 2>> made;
    size_t count = faces.size();
    for (size_t f = 0; f < count; ++f) {
        std::vector<int> q = faces[f];
        std::vector<int> at;
        for (size_t i = 0; i < q.size(); ++i) if (want.count(q[i])) at.push_back(int(i));
        if (at.size() != 2) continue;
        int i = at[0], j = at[1], n = int(q.size());
        if (j - i == 1 || (i == 0 && j == n - 1)) continue;  // side by side: already an edge
        std::vector<int> first(q.begin() + i, q.begin() + j + 1);
        std::vector<int> second(q.begin() + j, q.end());
        second.insert(second.end(), q.begin(), q.begin() + i + 1);
        faces[f] = first;
        faces.push_back(second);
        made.push_back({std::min(q[i], q[j]), std::max(q[i], q[j])});
    }
    return made;
}

std::vector<int> PolyMesh::linkedFaces(const std::vector<int>& ids) const {
    std::vector<std::vector<int>> pf(points.size());
    for (int f = 0; f < int(faces.size()); ++f)
        for (int q : faces[f]) pf[q].push_back(f);
    std::vector<char> seen(faces.size(), 0);
    std::vector<int> todo(ids), out;
    for (int f : ids) seen[f] = 1;
    while (!todo.empty()) {
        int f = todo.back();
        todo.pop_back();
        out.push_back(f);
        for (int q : faces[f])
            for (int g : pf[q])
                if (!seen[g]) { seen[g] = 1; todo.push_back(g); }
    }
    std::sort(out.begin(), out.end());
    return out;
}

void PolyMesh::append(const PolyMesh& o) {
    int base = int(points.size());
    points.insert(points.end(), o.points.begin(), o.points.end());
    for (auto f : o.faces) {
        for (int& p : f) p += base;
        faces.push_back(f);
    }
}

}  // namespace avi
