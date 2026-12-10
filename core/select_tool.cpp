#include "select_tool.h"

namespace avi {
namespace {

bool isSelected(Selection& sel, SelectKind kind, const PickHit& h) {
    return kind == SelectKind::Meshes ? sel.meshSelected(h.mesh) : sel.triangleSelected(h.mesh, h.triangle);
}

}  // namespace

bool SelectTool::press(const std::vector<MeshGeometry>& meshes, Selection& sel, SelectKind kind, Press how,
                       const float o[3], const float d[3]) {
    release(sel);
    clearHover();
    PickHit hit = pick(meshes, sel, o, d);
    if (!hit) {
        if (how == Press::Toggle) return false;  // a tap falls through: empty space deselects everything
        // A click on empty space deselects everything.
        if (kind == SelectKind::Meshes) sel.clearMeshes();
        else sel.clearPolygons();
        return true;
    }
    if (how == Press::Tap) {
        selects_ = !isSelected(sel, kind, hit);
        dragged_.clear();
        apply(sel, kind, hit);
        return true;
    }
    dragged_.clear();
    sel.beginGroup();
    active_ = true;
    if (how == Press::Toggle) {
        selects_ = !isSelected(sel, kind, hit);
    } else {
        selects_ = true;
        if (kind == SelectKind::Meshes) sel.clearMeshes();
        else sel.clearPolygons();
    }
    apply(sel, kind, hit);
    return true;
}

void SelectTool::drag(const std::vector<MeshGeometry>& meshes, Selection& sel, SelectKind kind, const float o[3],
                      const float d[3]) {
    if (!active_) return;
    PickHit hit = pick(meshes, sel, o, d);
    if (hit) apply(sel, kind, hit);
}

void SelectTool::release(Selection& sel) {
    if (!active_) return;
    active_ = false;
    dragged_.clear();
    sel.endGroup();
}

void SelectTool::apply(Selection& sel, SelectKind kind, const PickHit& hit) {
    int part = kind == SelectKind::Meshes ? 0 : sel.islandOf(hit.mesh, hit.triangle);
    if (!dragged_.insert({hit.mesh, part}).second) return;  // each part once per drag
    if (isSelected(sel, kind, hit) == selects_) return;
    if (kind == SelectKind::Meshes) sel.setMesh(hit.mesh, selects_);
    else sel.setIsland(hit.mesh, hit.triangle, selects_);
}

void SelectTool::hover(const std::vector<MeshGeometry>& meshes, Selection& sel, SelectKind kind, const float o[3],
                       const float d[3]) {
    clearHover();
    if (active_) return;
    PickHit hit = pick(meshes, sel, o, d);
    // Selected parts get no highlight, so selecting changes a part's shade once instead of flashing.
    if (!hit || isSelected(sel, kind, hit)) return;
    hoverMesh_ = hit.mesh;
    hoverTriangle_ = hit.triangle;
}

void SelectTool::linked(const std::vector<MeshGeometry>& meshes, Selection& sel, SelectKind kind, bool select,
                        const float o[3], const float d[3]) {
    PickHit hit = pick(meshes, sel, o, d);
    if (!hit) return;
    if (kind == SelectKind::Meshes) sel.setMesh(hit.mesh, select);
    else sel.setIsland(hit.mesh, hit.triangle, select);
    hover(meshes, sel, kind, o, d);
}

}  // namespace avi
