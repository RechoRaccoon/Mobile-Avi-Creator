#include "pick.h"

#include <cmath>

namespace avi {

PickHit pick(const std::vector<MeshGeometry>& meshes, const Selection& selection, const float o[3],
             const float d[3]) {
    PickHit best;
    float nearest = INFINITY;
    for (int m = 0; m < int(meshes.size()); m++) {
        const MeshGeometry& g = meshes[m];
        if (!g.positions || !g.indices || selection.meshHidden(m)) continue;
        for (int t = 0; t < g.triangleCount; t++) {
            const float* a = g.positions + g.indices[t * 3] * 3;
            const float* b = g.positions + g.indices[t * 3 + 1] * 3;
            const float* c = g.positions + g.indices[t * 3 + 2] * 3;
            // Moller-Trumbore, two sided.
            float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            float e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
            float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (std::fabs(det) < 1e-12f) continue;
            float inv = 1.0f / det;
            float s[3] = {o[0] - a[0], o[1] - a[1], o[2] - a[2]};
            float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;
            if (u < 0.0f || u > 1.0f) continue;
            float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
            float v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
            if (v < 0.0f || u + v > 1.0f) continue;
            float dist = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
            if (dist <= 0.0f || dist >= nearest) continue;
            nearest = dist;
            best.mesh = m;
            best.triangle = t;
            best.distance = dist;
        }
    }
    return best;
}

}  // namespace avi
