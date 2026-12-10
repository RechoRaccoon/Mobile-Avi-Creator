// The Builder's scene: meshes made in the app, what is selected in them, and their undo history.
// Picking works in screen space so touch, mouse and stylus all hit the same things.
#pragma once

#include <array>
#include <vector>

#include "mesh.h"

namespace avi {

enum class Part { Object, Face, Edge, Point };

struct Pick {
    int object = -1;
    int id = -1;                 // face or point id
    std::array<int, 2> edge{-1, -1};
    float depth = 0;             // 0 near .. 1 far, for telling what is in front
};

class Builder {
public:
    std::vector<Mesh> objects;
    Part part = Part::Object;
    bool mirror = false;

    // Selection lives in one object at a time; in object mode `selected` holds object ids.
    int active = -1;
    std::vector<int> selected;                  // object, face or point ids
    std::vector<std::array<int, 2>> edges;      // selected edges (point pairs) in edge mode

    // Adds a shape centered at `at`, `size` across, and selects it.
    void add(Shape shape, const Vec3& at, float size);

    // x, y in pixels; viewProjection is column-major; radius is the touch size in pixels.
    Pick pick(float x, float y, const float viewProjection[16], int width, int height, float radius) const;
    // Tap: toggles what is under the finger, or clears on empty space. Double tap selects a loop.
    void tap(const Pick& p, bool add);
    void selectLoop(const Pick& p);
    void clear();

    // Points that edits move: the selection, expanded to points.
    std::vector<int> selectedPoints() const;
    std::vector<int> selectedFaces() const;
    Vec3 pivot() const;

    // Edits of the selection. With mirror on, the matching points on the other side of x = 0 follow.
    void move(const Vec3& d);
    void rotate(const Vec3& axis, float radians);
    void scale(const Vec3& s);

    // Each edit is preceded by checkpoint() so undo can step back over it.
    void checkpoint();
    bool undo();
    bool redo();

private:
    struct Snapshot {
        std::vector<Mesh> objects;
        int active;
        std::vector<int> selected;
        std::vector<std::array<int, 2>> edges;
    };
    Snapshot snap() const;
    std::vector<int> twins(const Mesh& m, const std::vector<int>& ids) const;
    void restore(const Snapshot& s);
    std::vector<Snapshot> undo_, redo_;
};

}  // namespace avi
