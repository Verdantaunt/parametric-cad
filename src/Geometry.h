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

// Arcs in a polyline are stored as a "bulge" per segment: tan(sweep / 4).
// 0 = straight, 1 = half circle, positive = counter-clockwise from start to end.
bool circleThrough3(Vector2 a, Vector2 b, Vector2 c, Vector2& centre, float& radius);  // false if the points are in a line
Polygon2 arcPoints(Vector2 a, Vector2 b, float bulge, int pieces = 0);  // points after a, up to and including b (pieces: 0 = 5 degrees each)
Polygon2 expandBulges(const Polygon2& pts, const std::vector<float>& bulges, bool closed, const std::vector<int>& pieces = {});
Vector2  arcEndTangent(Vector2 a, Vector2 b, float bulge);       // direction of travel at b
float    tangentBulge(Vector2 tangent, Vector2 a, Vector2 b);    // arc leaving a along tangent, ending at b
// A smooth curve through the points (centripetal Catmull-Rom), as a dense polyline.
Polygon2 splinePoints(const Polygon2& pts, bool closed);
float    threePointBulge(Vector2 a, Vector2 b, Vector2 through); // arc from a to b passing through a point
