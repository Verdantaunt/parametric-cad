#pragma once
// The sketch solver: rules between shapes (coincident, tangent, concentric, distances, angles...) for a whole
// sketch, solved together, plus a check of how much every shape can still move (its degrees of freedom).
//
// Rules point at things in the sketch with a SketchRef:
//   Point  = key point `index` of shape `shape` (the same numbering as shapeKeyPoints: polyline points,
//            rect corners 0..3 + centre 4, circle centre 0, slot ends 0/1, polygon corners + centre...)
//   Line   = straight edge `index` of a shape (polyline segment, rect side, polygon side, slot centre line,
//            ellipse axis 0 = long / 1 = short)
//   Circle = circle `index` of a shape (circle, slot end 0/1, polygon's outer circle, gear pitch circle,
//            the arc of polyline segment `index`)
//   Origin, AxisX, AxisY = the sketch origin and its axes (they never move)
// The numbers each shape is made of (points, sizes, turns) are what the solver moves. A number with a
// formula stays as its formula says.

#include "Document.h"
#include <string>
#include <vector>

// A solve of one sketch. `dragShape`/`dragPoint` >= 0: that key point is pulled towards `dragTo`
// (and everything that hangs on it follows). Returns false if the rules can't all be met (the sketch is then
// left as close as the solver got).
bool solveSketchRules(Feature& sketch, int dragShape = -1, int dragPoint = -1, Vector2 dragTo = {0, 0});

// Pulling on several things at once, for dragging a line, a side of a rectangle or the edge of a circle.
// Point: that point goes to `to`. Circle: the circle comes to pass through `to`. The rules always win over a
// pull, and a strong pull wins over a weak one (which only says "stay here if you can").
struct SketchPull {
    SketchRef ref;
    Vector2   to{};
    bool      weak = false;
};
bool solveSketchRules(Feature& sketch, const std::vector<SketchPull>& pulls);

// Dimensions that only show their value (SketchRule::driven): measure them again.
void measureDriven(Feature& sketch);

// Adding a rule: does it change anything, and can it hold together with the others?
enum class RuleFit { Good, Redundant, Conflict };
// Adds the rule if it fits (the sketch is then solved with it). Tangent and value rules get their `flag` first.
// Too big a sketch to check for redundant rules: they are taken as good.
RuleFit addSketchRule(Feature& sketch, SketchRule rule);
void    orientRule(const Feature& sketch, SketchRule& rule);  // which way round it is now (flag)

// How free a sketch still is. Worked out from the rules, the shapes' own line rules and dimensions.
struct SketchFreedom {
    bool             valid = false;   // false when the sketch is too big to check
    int              dof = 0;         // numbers that can still change without breaking a rule
    std::vector<int> fixedShapes;     // ids of shapes that can't move or change at all ("fully constrained")
    // for polylines: per shape id, which points can't move (1) - lines between two fixed points are fixed
    std::vector<std::pair<int, std::vector<char>>> fixedPoints;
    bool shapeFixed(int id) const;
    bool pointFixed(int id, int pt) const;
};
SketchFreedom sketchFreedom(const Feature& sketch);

// Is the rule true for the sketch as it is now?
bool ruleHolds(const Feature& sketch, const SketchRule& rule);

// Resolve refs (for drawing and picking). False if the ref no longer exists.
bool refPoint(const Feature& sketch, const SketchRef& r, Vector2& out);
bool refLine(const Feature& sketch, const SketchRef& r, Vector2& a, Vector2& b);
bool refCircle(const Feature& sketch, const SketchRef& r, Vector2& centre, float& radius);
// Everything in a sketch a rule can point at, worked out in one go (for picking and drawing).
// Point: at a. Line: a to b. Circle: centre a, radius r.
struct SketchEntity {
    SketchRef ref;
    Vector2   a{}, b{};
    float     r = 0;
};
std::vector<SketchEntity> sketchEntities(const Feature& sketch);
int  ruleRefCount(RuleType t);                   // 1..3 things the rule needs
const char* ruleName(RuleType t);
const char* ruleGlyph(RuleType t);               // short mark drawn next to the geometry
bool ruleHasValue(RuleType t);                   // a dimension (distance, angle, diameter)
// Can rule `t` take these refs (in this order)? Used by the rule tools while clicking.
bool ruleAccepts(RuleType t, const std::vector<SketchRef>& refs);
// The value a new dimension rule would get from the sketch as it is now.
float ruleMeasure(const Feature& sketch, const SketchRule& r);
// What a dimension shows for the sketch as it is now (ruleMeasure without its sign, the angle it is set to show).
float ruleShown(const Feature& sketch, const SketchRule& r);
// Remove rules that point at shape `id` (or at points/segments past its end).
void dropRulesFor(Feature& sketch, int shapeId);

// How far the rule is from being true, in mm (its value counts as given).
float ruleError(const Feature& sketch, const SketchRule& rule);
// Which of the offered rules take away freedom that is still there, when they are taken one after the other in this order.
// They must be true, or nearly so. left: how free the sketch is with them (-1 = too big to check).
std::vector<char> rulesThatHelp(const Feature& sketch, const std::vector<SketchRule>& offers, int& left);
// The sketch moved in the way number `which` (0 to dof - 1) that it still can. most: how far the point that goes furthest goes (mm).
bool freeMove(const Feature& sketch, int which, float most, std::vector<Shape>& moved);

// The lines and arcs in `from` (each starts where the one before it ends), moved `by` mm to the left of the way they run.
// False when that can't be done, or a piece would be gone.
bool offsetOutline(const Feature& sketch, const std::vector<SketchRef>& from, bool closed, float by, std::vector<Vector2>& pts, std::vector<float>& bulges);
