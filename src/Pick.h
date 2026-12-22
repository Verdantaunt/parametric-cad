#pragma once
// Finding the triangle of the part that a ray (the mouse) hits first. Large parts have hundreds of
// thousands of triangles and this is asked every frame, so each body gets a tree of boxes: whole
// groups of triangles are skipped when the ray misses their box.

#include "Modeler.h"
#include <functional>

struct TriangleHit {
    int     tri = -1;  // index in BuildResult::tris, -1 = nothing there
    int     body = 0;
    float   distance = 1e30f;
    Vector3 point{0, 0, 0};
    explicit operator bool() const { return tri >= 0; }
};

// Points it returns false for are looked through (hidden bodies, the cut-away half of a section view).
using PickFilter = std::function<bool(int body, Vector3 point)>;

// The nearest hit on body number `index` (its place in bodyIds), closer than `maxDistance`.
TriangleHit hitBody(const BuildResult& r, size_t index, Ray ray, const PickFilter& visible = {}, float maxDistance = 1e30f);
// The nearest hit on any body.
TriangleHit hitPart(const BuildResult& r, Ray ray, const PickFilter& visible = {});

// The outline of the flat face that triangle `tri` belongs to, the loop with the most points first.
// `area` gets the area of the face and `members` its triangles.
std::vector<std::vector<Vector3>> flatFaceLoops(const BuildResult& r, int tri, float* area = nullptr, std::vector<int>* members = nullptr);
// The middle of that face, and the body the triangle is part of
Vector3 faceCentre(const BuildResult& b, int tri);
int bodyOfTri(const BuildResult& b, int tri);
