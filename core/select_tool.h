// Pointer and key handling of the Select tool (whole meshes) and the Polygon tool (connected parts), shared by
// touch, mouse and keyboard. Mirrors Avi Tools' polygon tool:
//  - A tap on touch adds what is under it, or takes it away when it is already selected. On empty space it
//    deselects everything.
//  - A replacing press (mouse click) selects only what is under it; dragging on adds what it crosses. On empty space
//    it deselects everything.
//  - A toggling press (Shift+click) adds what is under it, or takes it away when it is already
//    selected, and dragging on does the same to what it crosses.
#pragma once

#include <set>
#include <utility>
#include <vector>

#include "pick.h"
#include "selection.h"

namespace avi {

enum class SelectKind { Meshes, Polygons };

class SelectTool {
public:
    enum class Press { Replace, Toggle, Tap };

    // Returns false when nothing was under a toggling press, so the gesture can go to the camera instead.
    bool press(const std::vector<MeshGeometry>& meshes, Selection& sel, SelectKind kind, Press how,
               const float origin[3], const float dir[3]);
    void drag(const std::vector<MeshGeometry>& meshes, Selection& sel, SelectKind kind, const float origin[3],
              const float dir[3]);
    void release(Selection& sel);
    bool active() const { return active_; }

    // The unselected part under a hovering mouse, for the overlay: {mesh, triangle} or {-1, -1}.
    void hover(const std::vector<MeshGeometry>& meshes, Selection& sel, SelectKind kind, const float origin[3],
               const float dir[3]);
    void clearHover() { hoverMesh_ = hoverTriangle_ = -1; }
    int hoverMesh() const { return hoverMesh_; }
    int hoverTriangle() const { return hoverTriangle_; }

    // L / Shift+L in Avi Tools: select or deselect the part under the pointer.
    void linked(const std::vector<MeshGeometry>& meshes, Selection& sel, SelectKind kind, bool select,
                const float origin[3], const float dir[3]);

private:
    void apply(Selection& sel, SelectKind kind, const PickHit& hit);

    bool active_ = false;
    bool selects_ = true;
    std::set<std::pair<int, int>> dragged_;  // parts already handled in this drag
    int hoverMesh_ = -1, hoverTriangle_ = -1;
};

}  // namespace avi
