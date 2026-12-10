// Finds the triangle under a point of the screen.
#pragma once

#include <vector>

#include "selection.h"

namespace avi {

struct PickHit {
    int mesh = -1;
    int triangle = -1;
    float distance = 0.0f;
    explicit operator bool() const { return mesh >= 0; }
};

// Nearest triangle the ray (origin, direction) hits, from either side, skipping meshes the selection hides.
PickHit pick(const std::vector<MeshGeometry>& meshes, const Selection& selection, const float origin[3],
             const float direction[3]);

}  // namespace avi
