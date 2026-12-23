#pragma once
// Help while drawing in a sketch: what the mouse snaps to, what the line being drawn lines up with (flat, upright,
// parallel, square, tangent, in line with a point), and the rules that come from it once the shape is there.
// Also: keeping the rules of a shape that was trimmed or filleted, and how a dimension is placed.
// No screen and no mouse in here, so --check can test it.

#include "Document.h"
#include "SketchSolver.h"

#include <functional>
#include <utility>
#include <vector>

// The shape that is being drawn has no id yet. Rules made on the way use this one, and get the real id when it is done.
constexpr int kNewShape = -1;
// Edges of the part that aren't in the sketch (App::withPart) are shapes numbered from here.
constexpr int kPartShape = 500000;

struct SnapHit {
    enum Kind { None, Point, Centre, Origin, Middle, Quarter, Cross, Curve, Corner };  // Corner: of the part, not of a shape
    Kind      kind = None;
    Vector2   pos{};
    SketchRef ref{};                 // the point, line or circle it is on (Middle: the line)
    SketchRef ref2{};                // Cross: the other curve
    bool      hasRef = false, hasRef2 = false;
};

struct SnapOptions {
    std::function<bool(const Shape&)> skip;     // shapes to leave out (the one that is dragged)
    std::vector<Vector2>              corners;  // more points: corners of the part on the sketch plane
    bool curves = true;                         // also anywhere along a line or circle
    bool aids = true;                           // also middles, quarter points and crossings
};

// What is near `p`, within tol (mm). Points win over crossings and middles, those win over "anywhere on a curve".
SnapHit snapToSketch(const Feature& sk, Vector2 p, float tol, const SnapOptions& o = {});

// The line, arc or circle nearest to p within tol (its visible part), and the nearest spot on it.
bool nearestPart(const Feature& sk, const std::vector<SketchEntity>& all, Vector2 p, float tol, SketchEntity& out, Vector2& on,
                 const std::function<bool(const Shape&)>& skip = {});

// The next point of a chain of lines.
struct LineAim {
    Vector2                 to{};
    SnapHit                 hit;       // what `to` sits on, if anything
    std::vector<SketchRule> rules;     // what the new line will keep: flat, upright, square, parallel, tangent
    std::vector<std::pair<Vector2, Vector2>> guides;  // dashed lines to the points it lines up with
};
// `chain`: the points so far (at least one), `bulges` one per finished segment. `near`: lines pointed at lately,
// for parallel and square. step: whole steps to stop at when nothing else is near (0 = none).
LineAim aimLine(const Feature& sk, const std::vector<Vector2>& chain, const std::vector<float>& bulges, Vector2 raw, float tol,
                float step, const std::vector<SketchRef>& near, const SnapOptions& o = {});
// Any other point (a first corner, a centre): on something, or in line with other points.
LineAim aimPoint(const Feature& sk, Vector2 raw, float tol, float step, const SnapOptions& o = {});

// After shape `id` was added: join its ends to what they touch, tie the points in `hits` to what they were snapped
// to, and add `rules` (kNewShape stands for the shape). Rules that change nothing or can't hold are left out.
// Returns how many were added.
int joinShape(Feature& sk, int id, const std::vector<SnapHit>& hits, std::vector<SketchRule> rules);

// Shape `id` of `before` was trimmed, split, extended or filleted, and is now one or more shapes (`now`) in `sk`:
// its rules move to the same line, circle or point there, and those that no longer make sense go.
void carryRules(const Feature& before, Feature& sk, int id, const std::vector<int>& now);

// The same place on the outline, one after the other: every shape reached from `id` through shared ends.
std::vector<int> connectedShapes(const Feature& sk, int id);

// Where a dimension goes. From what was clicked (a line, two points...) and where the mouse is, Fusion picks
// straight, horizontal or vertical, and which of the angles between two lines.
void placeDimension(const Feature& sk, SketchRule& r, Vector2 mouse);

// How a dimension is drawn, in mm on the sketch.
struct DimensionPicture {
    bool    ok = false;
    Vector2 anchor{};           // labelOffset counts from here
    Vector2 label{};            // where the number goes
    Vector2 a{}, b{};           // the dimension line, arrows at both ends (angle: the ends of the arc)
    bool    arrowA = true;
    std::vector<std::pair<Vector2, Vector2>> thin;  // the lines from the shape out to it
    bool    arc = false;        // angle
    Vector2 centre{};
    float   radius = 0, from = 0, sweep = 0;  // radians
};
// away: how far from the shape the default place is (mm).
DimensionPicture pictureOf(const Feature& sk, const SketchRule& r, float away);
