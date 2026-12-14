#pragma once
// Sketch editing that works on how curves cross each other: closed regions made by separate
// lines and arcs, and trimming a curve back to where it crosses other curves.

#include "Document.h"

#include <vector>

// Regions get made-up shape ids from here up, so they can be picked and extruded like shapes.
constexpr int kRegionIdBase = 1000000;

struct SketchRegion {
    Shape shape;            // a closed polyline (type Polyline, closed, no bulges)
    bool  openOnly = false; // bounded only by open curves (never by the side of a closed shape)
};

// Every closed area bounded by open curves (lines, arcs, splines that are not closed on their own),
// possibly together with closed shapes they cross: four separate lines that meet at their ends make a
// box, a line across a circle splits it in two. Areas that are just a closed shape are left out (the
// shape itself is the profile). The result is cached, so calling this every frame is cheap.
const std::vector<SketchRegion>& sketchRegions(const Feature& sketch);
const SketchRegion*              findRegion(const Feature& sketch, int id);

// Trim: the piece of a shape between the nearest points where it meets other curves (or its own
// corners), around the point p on it. `keep` is what is left of the shape (0, 1 or 2 open polylines,
// the first one keeps the shape's id). `removed` is the piece that goes, as points, for drawing.
struct TrimResult {
    bool               ok = false;
    std::vector<Shape> keep;
    Polygon2           removed;
};
TrimResult trimAt(const Feature& sketch, int shapeId, Vector2 p);
// The trimmable shape whose outline passes nearest to p (within tol), or -1.
int trimPick(const Feature& sketch, Vector2 p, float tol);
