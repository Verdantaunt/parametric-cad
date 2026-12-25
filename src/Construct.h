#pragma once
// Construction planes, axes and points: helpers that are not part of the solid. Each is a feature in the timeline
// that remembers what it was made from (ConRef in Document.h), so it follows the model. Sketches, mirrors, splits,
// revolves and patterns point at one with Feature::conId.

#include "Document.h"

#include <array>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace refs { class Tracker; }
namespace manifold { class Manifold; }

// Where a construction feature is, worked out while the part is built.
struct ConGeom {
    enum Type { Plane, Axis, Point };
    Type        type = Plane;
    SketchPlane plane;  // Axis: it goes through `origin` along `n`. Point: at `origin`
    // How big to draw it: as big as what it was made from. Not `sized`: as big as the part.
    bool        sized = false;
    Vector3     centre{0, 0, 0};
    float       halfU = 0, halfV = 0;  // Axis: halfU is half its length
    Vector3     around{0, 0, 0};       // Tangent plane: the way the axis of its round face goes
    bool        twoWays = false;       // Midplane: there is another one (Feature::holeFlip)
};

namespace con {

// What a selection can be good for
enum Fits { FitPlane = 1, FitLine = 2, FitPoint = 4, FitRound = 8, FitCircle = 16 };

ConGeom::Type typeOf(ConKind k);
int           slotCount(ConKind k);
int           slotFits(ConKind k, int slot);  // Fits that this selection takes
const char*   baseName(ConKind k);            // "Plane", "Axis" or "Point"
const char*   toolName(ConKind k);            // "Offset plane"...

// A round face: part of a cylinder.
struct Round {
    Vector3 centre{0, 0, 0}, dir{0, 1, 0};  // the middle of its axis, and the way that goes
    float   radius = 0, half = 0;           // half: half its length
};
using Tri = std::array<Vector3, 3>;
// The triangles beside each triangle (-1 = none). Corners in the same place count as one.
std::vector<std::array<int, 3>> neighbours(const std::vector<Tri>& tris);
// Lies against a round face where it touches it at `n`, with x along its axis: the plane of a hole drilled straight in
SketchPlane againstRound(Vector3 touch, Vector3 n, Vector3 axis);
// The cylinder that triangle `seed` is on. False when it is on a flat face or something else.
bool roundAt(const std::vector<Tri>& tris, const std::vector<std::array<int, 3>>& next, int seed, Round& out);

struct Circle { Vector3 centre{0, 0, 0}, normal{0, 1, 0}; float radius = 0; };
// The circle that `picked` is a small piece of, given the pieces of the whole curve in any order.
bool circleOf(const std::vector<std::pair<Vector3, Vector3>>& pieces, std::pair<Vector3, Vector3> picked, Circle& out);

// The same line whichever end it was picked from: the way it goes is up, or along X or Z.
Vector3 steady(Vector3 dir);
// Tangent plane: the angle at which it touches at `point`. 0 is the top of the cylinder, or the X side of an upright one.
float   tangentAngle(const Round& r, Vector3 point);

using Bodies = std::vector<std::pair<int, const manifold::Manifold*>>;
// Works out construction feature `f`. `made` has the earlier ones, `picks` gets f.edges as they are now. False: `error`
// says why, and `lost` has the picks that are gone.
bool resolve(const Document& doc, const Feature& f, const std::map<int, ConGeom>& made, const refs::Tracker& track, const Bodies& bodies,
             ConGeom& out, std::vector<EdgeRef>& picks, std::vector<EdgeRef>& lost, std::string& error);
bool picksPart(const Feature& f);  // does it point at the solid at all?

}  // namespace con
