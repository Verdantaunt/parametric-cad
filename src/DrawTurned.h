#pragma once
// Turned parts (shafts, bushings, flanges): the steps of the part, for the sizes that come by themselves on a drawing.
// A diameter belongs on the view from the side, where the lengths are too, not on the rings seen from the end.

#include "Drawing.h"

namespace dwg {

struct TurnedStep {
    float t0 = 0, t1 = 0, r = 0;  // from and to along the middle line (view mm)
    ThreadInfo thread;            // d = 0: smooth
    int   side = 0, row = 0;      // which end of the view its size stands at (0 = where t is small), how far out
    bool  size = true;            // false = the overall size or another step says it already
};
struct Turned {
    int   view = -1;              // the flat view it is seen from the side in, -1 = the part is not turned
    bool  level = true;           // the middle line lies level there, else it stands
    float mid = 0, r = 0;         // across the middle line: where it is, and the biggest radius
    float lo = 0, hi = 0;         // the ends of the part along it
    Vector3 dir{1, 0, 0}, at{0, 0, 0};  // the middle line in space
    std::vector<TurnedStep> steps;  // from lo to hi
    std::vector<float> cuts;      // where the lengths go to, lo and hi too. Fewer than 3: only the overall length
    std::vector<std::pair<float, float>> bevels;  // radii between these are only the rims of chamfers and roundings
    int   rows[2] = {0, 0};       // diameters beside each end
    ThreadInfo whole;             // the thread on the biggest radius, when there is one
    bool  ok() const { return view >= 0; }
    // Is a ring of this radius round the middle line said by the sizes on the side view?
    bool  says(float radius) const;
};
Turned findTurned(const DrawingSheet& sheet, const std::vector<ViewGeom>& g);

// The rows the lengths stand in, one for each piece between two cuts: a number that is wider than its piece goes further out.
// k = sheet mm for each mm of the part
std::vector<int> lengthRows(const Turned& t, float k, const Units& u, int& count);
int longestPiece(const Turned& t);  // it follows from the others and the overall length: written in brackets

}  // namespace dwg
