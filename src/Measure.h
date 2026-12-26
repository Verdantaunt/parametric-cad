#pragma once
// Measuring between any two things: points, edges, faces, bodies, sketch lines, construction planes and axes.
// Only the arithmetic; what is under the mouse and how it is shown is in AppMeasure.cpp.

#include "raylib.h"
#include <array>
#include <string>
#include <utility>
#include <vector>

struct MeasureThing {
    enum Kind { None, Point, Line, Circle, Curve, Flat, Round, Surface, Body, Plane, Axis };  // Flat: a flat face. Plane, Axis: these go on for ever
    Kind        kind = None;
    std::string name;                                    // "Edge", "Round face", "Lid"
    std::vector<std::pair<Vector3, Vector3>> lines;      // what it is made of: pieces of an edge...
    std::vector<std::array<Vector3, 3>>      tris;       // ... or triangles
    Vector3     at{0, 0, 0}, dir{0, 1, 0};               // a point of it (circle: its centre), and the way it goes: line, axis, the way a face looks
    float       length = 0, area = 0, around = 0, volume = 0, radius = 0;  // 0 = it hasn't got any
    bool        whole = false;                           // Circle: all the way round
    int         key = -1;                                // the same number = the same thing (with the same kind)
    explicit operator bool() const { return kind != None; }
    bool same(const MeasureThing& o) const { return kind == o.kind && key == o.key && key >= 0; }
};

struct MeasureResult {
    float   distance = 0;             // the shortest way from one to the other
    Vector3 a{0, 0, 0}, b{0, 0, 0};   // ... and where that is
    bool    hasAngle = false;
    float   angle = 0;                // 0 = parallel
    bool    hasCentre = false;        // one of them is round: from its centre or axis
    float   centre = 0;
    Vector3 ca{0, 0, 0}, cb{0, 0, 0};
    bool    hasPlane = false;         // straight out from the plane of a face, when that is another distance than the shortest
    float   plane = 0;
};

MeasureResult measureBetween(const MeasureThing& a, const MeasureThing& b);
float angleAt(Vector3 corner, Vector3 a, Vector3 b);  // in degrees
