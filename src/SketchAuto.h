#pragma once
// What the program works out by itself in a sketch: the first dimension that sets the size of all of it, and the
// constraints and dimensions that are still missing. No screen and no mouse in here, so --check can test it.

#include "Document.h"

#include <string>

// Everything drawn, k times as big round the origin of the sketch. False (and nothing changed) when something can't be: it
// lies on the part, is held in place, or has a size already.
bool canScaleSketch(const Feature& sk);
bool scaleSketch(Feature& sk, float k);

struct AutoResult {
    int constraints = 0, dimensions = 0;
    int left = 0;  // how much can still change (-1: the sketch is too big to work it out)
};
// Adds what is missing until nothing can move: what is true already or nearly so (flat, square, tangent, level with the
// origin...) as constraints, and the rest as dimensions with the size it has now. away: how far from the shapes the numbers go (mm).
AutoResult autoConstrain(Feature& sk, float away);
