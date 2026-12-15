#pragma once
// Turn a picture (a logo, a drawing, a silhouette) into closed outlines for a sketch.
#include "Geometry.h"
#include <raylib.h>
#include <vector>

// Dark parts of the picture (transparent counts as light) become solid. threshold is 0..1 brightness,
// or below 0 to pick one from the picture itself. The outlines come out widthMm across, centred on the
// origin, Y up, simplified to about a fifth of a pixel. Returns no loops when nothing dark was found.
std::vector<Polygon2> traceImage(const Image& img, float threshold, float widthMm, float* usedThreshold = nullptr);
