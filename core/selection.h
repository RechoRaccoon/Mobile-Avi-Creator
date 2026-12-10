// What is selected and hidden in the open model, shared by every tool and platform.
//
// Two kinds of selection, like Avi Tools:
//  - Meshes (Select tool): whole meshes, which the Hide Mesh button hides.
//  - Polygons (Polygon tool): connected parts of a mesh. A part is a UV island inside one material: triangles that
//    share a UV coordinate within the same submesh belong together, the same rule Avi Tools uses.
//
// Every change is one undo step: handed to a step sink (the app's shared history) when one is set, otherwise kept
// in the selection's own history.
#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

namespace avi {

// A read-only view of one mesh of the open model. The scene owns the arrays.
struct MeshGeometry {
    const float* positions = nullptr;     // xyz per vertex, in the space the model is drawn in
    const float* uvs = nullptr;           // uv per vertex, or null when the mesh has none
    int vertexCount = 0;
    const uint32_t* indices = nullptr;    // three per triangle
    int triangleCount = 0;
    const int* submeshStart = nullptr;    // submeshCount + 1 triangle offsets; null means one submesh
    int submeshCount = 1;
};

class Selection {
public:
    // The whole selection at one moment.
    struct State {
        std::vector<uint8_t> meshSelected, meshHidden;
        std::vector<std::vector<uint8_t>> polygons;  // empty vector: nothing of that mesh selected
        bool operator==(const State& o) const {
            return meshSelected == o.meshSelected && meshHidden == o.meshHidden && polygons == o.polygons;
        }
        size_t bytes() const {
            size_t n = meshSelected.size() * 2;
            for (auto& p : polygons) n += p.size();
            return n;
        }
    };
    // Receives each finished change; undo / redo go back with restore(before) / restore(after).
    using StepSink = std::function<void(const State& before, const State& after)>;
    void setStepSink(StepSink sink);
    void restore(const State& state);
    // A copy of the whole selection, for saving it with the project.
    State state() const;

    // Forgets everything and sizes the selection for a newly opened model.
    void reset(const std::vector<MeshGeometry>& meshes);

    // ---- meshes (Select tool)
    bool meshSelected(int mesh) const;
    bool meshHidden(int mesh) const;
    bool anyMeshSelected() const;
    bool anyMeshHidden() const;
    void selectOnlyMesh(int mesh);             // a plain tap / click
    void setMesh(int mesh, bool select);       // part of a drag, see beginGroup
    void clearMeshes();
    void hideSelectedMeshes();                 // hidden meshes are also deselected
    void unhideAllMeshes();

    // ---- polygons (Polygon tool)
    bool triangleSelected(int mesh, int triangle) const;
    int islandOf(int mesh, int triangle);
    bool anyPolygonSelected() const;
    void setIsland(int mesh, int triangle, bool select);
    void clearPolygons();
    // Copy of a mesh's polygon bits (1 = selected), empty when nothing of it is selected.
    std::vector<uint8_t> polygonMask(int mesh) const;

    // Collects every change until endGroup into one history step (a drag across parts).
    void beginGroup();
    void endGroup();

    bool canUndo() const;
    bool canRedo() const;
    void undo();
    void redo();

    // Goes up by one on every change, for the renderer to know when to rebuild its overlay.
    uint64_t version() const;

private:
    void record(State before);
    struct Step { State before, after; };

    template <class F> void change(F&& f);
    std::vector<uint8_t>& writable(int mesh);
    const std::vector<int>& islands(int mesh);
    bool validMesh(int mesh) const { return mesh >= 0 && mesh < int(state_.meshSelected.size()); }

    mutable std::recursive_mutex mutex_;
    std::vector<MeshGeometry> meshes_;
    std::vector<std::vector<int>> islands_;
    State state_;
    std::vector<Step> undo_, redo_;
    int group_ = 0;
    State groupBefore_;
    uint64_t version_ = 0;
    StepSink sink_;
};

}  // namespace avi
