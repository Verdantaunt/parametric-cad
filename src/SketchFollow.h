#pragma once
// Lines from another sketch: a shape can be tied to a line, or to a whole shape, of a sketch earlier in the timeline
// (EdgeRef::sketch in Shape::link). It lies where that one is, seen straight on to its own sketch, and moves when it does.
// No screen in here, so --check can test it.

#include "Document.h"

#include <string>
#include <vector>

// One line, arc or circle of a shape
struct SketchSide {
    bool    round = false;      // a whole circle: c and r
    bool    arc = false;        // a, b, bulge, c and r
    Vector2 a{}, b{};
    float   bulge = 0;
    Vector2 c{};
    float   r = 0;
};
// The sides of a shape, rounded corners too. None for what is only taken as a whole (splines, letters, gears, ellipses).
std::vector<SketchSide> sketchSides(const Shape& s);

// A shape in the sketch `into`, tied to side `line` of a shape in `from`. line -1: to all of it. No id yet.
// False when it can't be seen from there: `why` says it in words.
bool takeFromSketch(const Feature& from, int shape, int line, const Feature& into, Shape& out, std::string& why);

// `s` is tied to something in `from`: puts it where that is now. When the shapes there were cut or joined it looks for the
// line that lies where the old one was. moved: it wasn't there already. False when it is gone.
bool followSketch(const Feature& from, const Feature& into, Shape& s, bool& moved);
