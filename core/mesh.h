// Editable polygon mesh for the Builder. Faces are kept as quads and n-gons (not triangles) so loop cuts and
// face loops work the way modelers expect; triangles are made only for drawing and export.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace avi {

using Vec3 = std::array<float, 3>;

enum class Shape { Box, Plane, Cylinder, Sphere, Cone };

struct PolyMesh {
    std::vector<Vec3> points;
    std::vector<std::vector<int>> faces;  // point indices, counter-clockwise seen from outside

    static PolyMesh make(Shape shape, int segments = 16);

    // ---- queries
    Vec3 faceNormal(int f) const;
    Vec3 faceCenter(int f) const;
    Vec3 center(const std::vector<int>& pointIds) const;
    std::vector<int> pointsOfFaces(const std::vector<int>& faceIds) const;
    // Faces around a quad ring that crosses the edge a-b, in order. Stops at non-quads and open borders.
    std::vector<int> faceRing(int a, int b) const;
    // Edge loop through the edge a-b, as consecutive point pairs. Follows points where four edges meet.
    std::vector<std::array<int, 2>> edgeLoop(int a, int b) const;

    // ---- edits (each is one undo step for the caller)
    void translate(const std::vector<int>& pointIds, const Vec3& d);
    void rotate(const std::vector<int>& pointIds, const Vec3& pivot, const Vec3& axis, float radians);
    void scale(const std::vector<int>& pointIds, const Vec3& pivot, const Vec3& s);
    // Pulls the faces out as one region along their average normal. Returns the moved faces (same ids).
    std::vector<int> extrudeFaces(const std::vector<int>& faceIds, float distance);
    // Shrinks every face inside itself by a fraction 0..1 of the way to its center, with a ring of new faces.
    std::vector<int> insetFaces(const std::vector<int>& faceIds, float amount);
    // Splits every face of the ring through the edge a-b at t (0..1 along a-b). Returns the new points.
    std::vector<int> loopCut(int a, int b, float t);
    // Pulls the edges out into new faces. Returns the new points, moved by `offset`.
    std::vector<int> extrudeEdges(const std::vector<std::array<int, 2>>& edges, const Vec3& offset);
    // Rounds off edges that sit between two faces, `width` in from each side, with `segments` faces across.
    void bevelEdges(const std::vector<std::array<int, 2>>& edges, float width, int segments);
    // Joins the points into one at their center.
    void merge(const std::vector<int>& pointIds);
    void deleteFaces(std::vector<int> faceIds);
    void deletePoints(const std::vector<int>& pointIds);
    void deleteEdges(const std::vector<std::array<int, 2>>& edges);  // and the faces beside them
    // Copies every face to the other side of x = 0, sharing the points that sit on it.
    void mirrorX();
    // Removes points no face uses, renumbering faces.
    void compact();

    // ---- drawing: flat-shaded triangles, 6 floats per vertex (position, normal), plus the face of each triangle.
    void triangulate(std::vector<float>& vertices, std::vector<int>& triangleFace) const;
};

}  // namespace avi
