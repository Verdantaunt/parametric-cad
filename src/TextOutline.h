#pragma once
// Letter outlines from the built-in font, as closed polygons (in mm).
#include "Geometry.h"
#include <string>
#include <vector>

// height = distance from the lowest descender to the highest ascender, in mm.
// Origin is the start of the baseline. Inner loops (holes of letters like O) come out too;
// filled with the even-odd rule they give the right shapes.
std::vector<Polygon2> textOutline(const std::string& text, float height);
