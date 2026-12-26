#pragma once
// Making parts that come out well on a 3D printer: roofs for holes that lie on their side, pockets for nuts, pegs across
// a cut, room between parts that fit together, and the print check that finds the spots that will go wrong.

#include "Document.h"
#include "Modeler.h"
#include "TimeLimit.h"

#include <manifold/manifold.h>
#include <string>
#include <vector>

namespace print {

// A hole along z from 0 to `height`. roof as in Feature::holeRoof, `up` (length 1) is where up is, seen along z.
manifold::Manifold bore(double r, double height, int roof, manifold::vec2 up, int segs);
// The pocket for a nut, `flats` across. A flat side looks at `up`: on its side the pocket has a short
// bridge on top, between two steep sides.
manifold::Manifold nutPocket(double flats, double height, manifold::vec2 up);

// Pegs across a flat cut
struct PegSizes { int kind = 0, count = 2; double d = 5, deep = 8, room = 0.2; };  // (as in Feature)
struct Pegged {
    manifold::Manifold keep, other, pegs;
    int         placed = 0;
    std::string error;
};
// The cut lies where dot(n, p) = at; `keep` is the half that n points into. sameBody: the half was thrown away, only holes in `keep`.
Pegged pegs(const manifold::Manifold& keep, const manifold::Manifold& other, manifold::vec3 n, double at, const PegSizes& size);
// Everything within `room` of `part`, as far as it matters for something the size of `box`.
manifold::Manifold grown(const manifold::Manifold& part, const manifold::Box& box, double room, const TimeLimit& limit);

// The print check --------------------------------------------------------------------------------------------------------
struct Rules {
    float bedX = 220, bedY = 220, bedZ = 250;  // what the printer can make
    float angle = 45;                          // how far past upright a face may lean
    float wall = 0.8f;                         // two lines of a 0.4 mm nozzle
    float bridge = 10;                         // how far it can print through the air from one side to the other
    float room = 0.2f;                         // between parts that fit together
};
enum class Trouble { TooBig, Overhang, ThinWall, SmallFoot, TightFit };
enum class Fix { None, CutInTwo, Teardrop, Skin, Bevel, Chamfer, TurnIt, Edit, MakeRoom };
struct Issue {
    Trouble            kind = Trouble::Overhang;
    Fix                fix = Fix::None;
    int                body = 0, other = 0;   // other: the second part of a tight fit
    int                feature = -1;          // the step that made the spot
    std::string        what, advice;          // one line each
    double             size = 0;              // to sort by: mm2 for faces
    Vector3            at{0, 0, 0}, out{0, 1, 0};  // the spot, and the way it looks
    float              reach = 5;             // how big it is, for the view
    std::vector<size_t> tris;                 // in BuildResult::tris
    std::vector<std::pair<Vector3, Vector3>> hold;  // overhang: the inside edges along what carries it
};
// Every body as it stands, each on its own bed. skip: hidden bodies.
std::vector<Issue> check(const Document& doc, const BuildResult& r, const Rules& rules, const std::set<int>& skip = {});

}  // namespace print
