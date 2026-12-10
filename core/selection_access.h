// Read access to the open model's selection for other tools, from any thread. The painter uses it to keep strokes
// inside the polygon selection, as Avi Tools does.
#pragma once

#include <cstdint>
#include <vector>

namespace avi {

// True when any polygon of the open model is selected. When false, painting goes everywhere.
bool hasPolygonSelection();
// One byte per triangle of scene mesh `mesh` (index = triangle in Mesh::indices), nonzero = selected.
// Empty when nothing of that mesh is selected.
std::vector<uint8_t> polygonSelectionMask(int mesh);
// Goes up on every selection change, so a reader can cache masks.
uint64_t selectionVersion();

}  // namespace avi
