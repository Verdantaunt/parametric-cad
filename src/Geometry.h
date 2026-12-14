#pragma once
// 2D polygon helpers and the extrude operation.
// Sketches live on the ground plane: a 2D point (x, y) is the 3D point (x, 0, y).

#include "raylib.h"
#include <vector>

using Polygon2 = std::vector<Vector2>;

struct Triangle3 {
    Vector3 a, b, c;
    Vector3 normal;
};

float signedArea(const Polygon2& poly);                 // > 0 means counter-clockwise
bool  pointInPolygon(Vector2 p, const Polygon2& poly);
bool  polygonInsidePolygon(const Polygon2& inner, const Polygon2& outer);

// Split a polygon (with optional holes) into triangles. Returns 3 points per triangle.
std::vector<Vector2> triangulate(const Polygon2& outer, const std::vector<Polygon2>& holes);

// Turn a flat profile into a solid, from height 0 up to `height` (negative goes down).
std::vector<Triangle3> extrude(const Polygon2& outer, const std::vector<Polygon2>& holes, float height);

// The outline edges of an extruded solid (for drawing dark edges like a CAD program).
std::vector<std::pair<Vector3, Vector3>> extrudeEdges(const Polygon2& outer,
                                                       const std::vector<Polygon2>& holes, float height);
