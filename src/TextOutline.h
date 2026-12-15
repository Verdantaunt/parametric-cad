#pragma once
// Letter outlines from the built-in font, as closed polygons (in mm).
#include "Geometry.h"
#include <string>
#include <vector>

// height = distance from the lowest descender to the highest ascender, in mm.
// Origin is the start of the baseline. Inner loops (holes of letters like O) come out too;
// filled with the even-odd rule they give the right shapes.
// `font`: the name of a font registered with registerFont, or "" for the built-in one (also used when
// the name is unknown or the font can't be read).
// `spans` (optional) gets one entry per letter: its first loop and where it starts and ends along the baseline.
struct GlyphSpan { int firstLoop; float x0, x1; };
std::vector<Polygon2> textOutline(const std::string& text, float height, const std::string& font = "",
                                  std::vector<GlyphSpan>* spans = nullptr);
// Make a TrueType/OpenType font file's bytes usable under `name`. False if it isn't a font.
bool registerFont(const std::string& name, const std::string& bytes);
