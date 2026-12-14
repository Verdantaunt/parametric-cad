#pragma once
// 2D polygon helpers: area, inside tests, triangulation, rounded corners.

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

// Round every corner of a closed polygon with radius r (a "sketch fillet").
Polygon2 roundCorners(const Polygon2& poly, float r);
