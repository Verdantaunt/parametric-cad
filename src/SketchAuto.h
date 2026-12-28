#pragma once
// What the program works out by itself in a sketch: the first dimension that sets the size of all of it, and the
// constraints and dimensions that are still missing. No screen and no mouse in here, so --check can test it.

#include "Document.h"
#include "SketchSolver.h"

#include <string>
#include <vector>

// Everything drawn, k times as big round the origin of the sketch. False (and nothing changed) when something can't be: it
// lies on the part, is held in place, or has a size already.
bool canScaleSketch(const Feature& sk);
bool scaleSketch(Feature& sk, float k);

// What the Offset tool goes beside: a chain of lines and arcs that meet, a whole circle or slot, or a shape that has no such
// lines (a spline, an ellipse...).
struct OffsetPlan {
    std::vector<SketchRef> from;            // the chain, one after the other. A circle or slot: its edge
    int                    shape = -1;      // the shape that was clicked
    bool                   closed = false;  // ends where it starts
    bool                   whole = false;   // a circle or a slot
    bool                   outline = false; // only as an outline that follows (ShapeType::Offset)
    explicit operator bool() const { return shape >= 0; }
};
OffsetPlan planOffset(const Feature& sk, int shape);
// How far p is from it, more than 0 on the left side of the way it runs.
float offsetTo(const Feature& sk, const OffsetPlan& plan, Vector2 p);
// The shape `by` mm to the left (less than 0: to the right), and the constraint that keeps it there. False when a part of it would be gone.
bool makeOffset(const Feature& sk, const OffsetPlan& plan, float by, Shape& out, SketchRule& rule);
// ...and as an outline, which can be as far in as you like, but has no lines of its own. Only for one closed shape.
bool outlineOffset(const Feature& sk, const OffsetPlan& plan, float by, Shape& out);

struct AutoResult {
    int constraints = 0, dimensions = 0;
    int left = 0;  // how much can still change (-1: the sketch is too big to work it out)
};
// Adds what is missing until nothing can move: what is true already or nearly so (flat, square, tangent, level with the
// origin...) as constraints, and the rest as dimensions with the size it has now. away: how far from the shapes the numbers go (mm).
AutoResult autoConstrain(Feature& sk, float away);
