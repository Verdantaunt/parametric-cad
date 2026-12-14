#pragma once
// Reads the outlines of an SVG drawing (paths, rectangles, circles, ellipses, lines, polygons)
// as point loops in millimetres, Y up, ready to drop into a sketch.

#include "raylib.h"
#include <string>
#include <vector>

struct SvgLoop {
    std::vector<Vector2> pts;
    bool                 closed = false;
};

// `text` is the SVG file's contents. Sizes in mm come from the file's width/height (mm, cm, in,
// pt or px at 96 per inch, like Inkscape). The drawing is centred on (0, 0).
// Returns false (with `error`) when nothing usable was found.
// `realUnits` tells whether the file gave its size in real units (mm, cm, in, pt).
bool readSvg(const std::string& text, std::vector<SvgLoop>& loops, std::string& error, bool* realUnits = nullptr);
