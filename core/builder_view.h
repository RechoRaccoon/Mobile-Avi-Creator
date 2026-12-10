// Draws the Builder's meshes over the model: shaded faces, their edges, and points in point mode, with the
// selection in white. Render thread only.
#pragma once

#include <functional>

#include "builder.h"

namespace avi {

void drawBuilder(const float viewProjection[16]);

// Runs `draw` with the Builder locked. `version` changes whenever the Builder does.
void withBuilder(const std::function<void(const Builder&, int version)>& draw);

}  // namespace avi
