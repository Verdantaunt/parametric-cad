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
    std::vector<int> owners;  // ids of the shapes it lies between, smallest first
};

// Every closed area bounded by open curves (lines, arcs, splines that are not closed on their own),
// possibly together with closed shapes they cross: four separate lines that meet at their ends make a
// box, a line across a circle splits it in two. Closed shapes that cross, or where one lies in the other
// along a side, are divided as well: two circles that overlap are three areas. Areas that are just a closed shape are left out (the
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

// Extend: the straight end of an open line nearest to p, lengthened until it meets another curve.
// `from` and `to` are the end before and after. False when no straight end is near or nothing is hit.
bool extendAt(const Feature& sketch, Vector2 p, float tol, Shape& out, Vector2& from, Vector2& to);

// Honeycomb: hexagons (`cell` apart, centre to centre, with `wall` between them) filling the closed
// shape or area `shapeId`, keeping `margin` clear of its outline and its holes. Ids are left at 0.
// style 0 = hexagons, 1 = Voronoi (irregular cells round randomly placed points; `seed` picks the layout)
std::vector<Shape> honeycomb(const Feature& sketch, int shapeId, float cell, float wall, float margin, std::string& error,
                             int style = 0, int seed = 1);

// For snapping while drawing: points where shapes cross (cached), and the nearest point on any curve.
const std::vector<Vector2>& sketchCrossings(const Feature& sketch);
bool nearestOnCurve(const Feature& sketch, Vector2 p, float tol, Vector2& out);

// A spur gear outline (involute teeth, 20 degree pressure angle) centred on c: `teeth` teeth, tooth size
// `module` (pitch diameter = module x teeth), plus a bore circle when bore > 0.
// backlash: the play between two meshing teeth (each gear takes half), so printed gears don't bind.
std::vector<Shape> gearShapes(Vector2 c, int teeth, float module, float bore, float backlash = 0.2f);
