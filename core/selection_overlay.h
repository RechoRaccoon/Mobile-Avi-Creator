// Shades the model to show the selection, drawn right after the model on the render thread:
// everything outside the selection is darkened, and the unselected part under a hovering mouse is lightened,
// with Avi Tools' colors. Nothing is drawn while nothing is selected.
#pragma once

#include <cstdint>
#include <vector>

#include "selection.h"

namespace avi {

class SelectionOverlay {
public:
    // geometryVersion: changes whenever the scene's meshes are replaced or their positions change.
    // kind: 0 none (another tool), 1 meshes, 2 polygons. hoverMesh / hoverTriangle: -1 for none.
    void draw(const float viewProjection[16], const std::vector<MeshGeometry>& meshes, uint64_t geometryVersion,
              Selection& selection, int kind, int hoverMesh, int hoverTriangle);
    // The GL context was lost; forget every GL object without deleting it.
    void surfaceCreated();

private:
    struct Gpu {
        unsigned vbo = 0, dim = 0, hover = 0;
        int dimCount = 0, hoverCount = 0;
    };
    bool ensureProgram();
    void rebuild(const std::vector<MeshGeometry>& meshes, Selection& selection, int kind);
    void rebuildHover(const std::vector<MeshGeometry>& meshes, Selection& selection, int kind);

    unsigned program_ = 0;
    int uMatrix_ = -1, uColor_ = -1;
    std::vector<Gpu> gpu_;
    uint64_t geometryVersion_ = ~0ull, selectionVersion_ = ~0ull;
    int kind_ = -1, hoverMesh_ = -1, hoverPart_ = -1;
};

}  // namespace avi
