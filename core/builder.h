// The Builder's scene: meshes made in the app, what is selected in them, and their undo history.
// Picking works in screen space so touch, mouse and stylus all hit the same things.
#pragma once

#include <array>
#include <vector>

#include "mesh.h"

namespace avi {

enum class Part { Object, Face, Edge, Point };

// Modeling actions for the current selection. The numbers are shared with the app, so new ones go at the end.
enum class Op {
    Extrude, Inset, Bevel, LoopCut, Merge, Delete,
    Subdivide, Smooth, Duplicate, Fill, Bridge, Connect, Flip, Join, Separate,
};

struct Pick {
    int object = -1;
    int id = -1;                 // face or point id
    std::array<int, 2> edge{-1, -1};
    float depth = 0;             // 0 near .. 1 far, for telling what is in front
};

class Builder {
public:
    std::vector<PolyMesh> objects;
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
    // Everything in the current part, or nothing when everything already is.
    void selectAll();
    void invert();
    // Grows the selection to every face joined to it.
    void selectLinked();

    // Points that edits move: the selection, expanded to points.
    std::vector<int> selectedPoints() const;
    std::vector<int> selectedFaces() const;
    Vec3 pivot() const;

    // Edits of the selection. With mirror on, the matching points on the other side of x = 0 follow.
    void move(const Vec3& d);
    void rotate(const Vec3& axis, float radians);
    void scale(const Vec3& s);

    // Actions that make sense for the current selection.
    std::vector<Op> ops() const;

    // A live edit: begin() remembers the scene, each set...() redoes the edit from there with a new amount,
    // end() keeps it as one undo step and cancel() puts the scene back.
    void begin();
    void end();
    void cancel();
    bool editing() const { return editing_; }
    void setMove(const Vec3& d);
    void setRotate(const Vec3& axis, float radians);
    void setScale(const Vec3& s);
    void setExtrude(float distance, const Vec3& offset);  // faces go out by distance, edges by offset
    void setInset(float amount);
    void setBevel(float width, int segments);
    void setLoopCut(int a, int b, float t);
    void merge();
    void remove();
    // Splits the selected faces `levels` times, `smooth` 0..1 toward a rounded surface. Edges alone are halved.
    void setSubdivide(int levels, float smooth);
    // Evens out the selected points toward their neighbors, `amount` 0..1.
    void setSmooth(float amount);
    // The rest are one step each; the caller checkpoints first.
    void duplicate();  // copies the selection and selects the copy
    void fill();       // a face through the selected points or edge loop
    void bridge();     // quads between two selected edge loops
    void connect();    // cuts faces between selected points
    void flip();       // turns the selected faces inside out
    void join();       // selected objects into one
    void separate();   // selected faces into their own object
    // Average normal of the selected faces (or of the faces beside the selection), for extrude.
    Vec3 normal() const;

    // Each edit is preceded by checkpoint() so undo can step back over it.
    void checkpoint();
    bool undo();
    bool redo();

private:
    struct Snapshot {
        std::vector<PolyMesh> objects;
        int active;
        std::vector<int> selected;
        std::vector<std::array<int, 2>> edges;
    };
    Snapshot snap() const;
    std::vector<int> twins(const PolyMesh& m, const std::vector<int>& ids) const;
    void restore(const Snapshot& s);
    std::vector<Snapshot> undo_, redo_;
    Snapshot base_;
    bool editing_ = false;
    void fromBase();
    std::vector<int> twinFaces(const PolyMesh& m, const std::vector<int>& faceIds) const;
    std::vector<std::array<int, 2>> selectedEdges() const;
    // Makes `faces` of the active object the selection in the current part.
    void selectFaces(const std::vector<int>& faces);
};

}  // namespace avi
