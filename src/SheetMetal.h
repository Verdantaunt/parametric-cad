#pragma once
// Sheet metal: a plate cut from a closed sketch shape, flanges bent up from its edges and bends
// folded along sketch lines. Everything is worked out on the flat pattern (the plate as it is cut
// from the sheet, before bending) and then folded, so unfolding is exact: the flat pattern is what
// the parts were made from.
//
// Bend allowance: a bend of angle A (radians) with inside radius R in sheet of thickness t takes
// A * (R + k * t) of flat sheet, where k (the K-factor, 0..1) says where the neutral layer sits
// (the layer that neither stretches nor squashes). 0.44 is a common value for steel and aluminium.

#include "Document.h"

#include <manifold/cross_section.h>
#include <manifold/manifold.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sheet {

// An edge a flange can go on, in flat-pattern coordinates (mm, the plate's sketch plane).
// owner 0 = segment `seg` of the plate's outline (of a bent profile: 4 * its side + 0..3), otherwise an edge of that
// flange: 10 * the number of its edge + 0 for the tip, 1 and 2 for its ends.
// The plate is on the left going from a to b.
struct Edge {
    int     owner = 0, seg = 0;
    Vector2 a{0, 0}, b{0, 0};
    bool    used = false;  // a flange is on it already
};

// The middle of a bend zone in the flat pattern: where the bend line goes on a drawing for the press brake.
struct BendLine {
    Vector2 a{0, 0}, b{0, 0};
    float   angle = 90;  // degrees
    bool    down = false;
    float   radius = 0;  // inside radius
    int     featureId = 0;
};

// A solid made into a sheet (SheetConvert.cpp): its flat faces laid out flat, with the bends between them. Everything is in the
// flat pattern, on `plane`, which is the upper side of the sheet.
struct Net {
    SketchPlane plane;
    float t = 1.5f;
    std::vector<manifold::Polygons> faces;  // the first is the one that stays where it is
    struct Bend {
        manifold::vec2 o, a, d;  // starts on the line through o along a, and goes W along d
        double W = 0, theta = 0, R = 0;
        bool   down = false;
        int    parent = 0, child = 0;
        manifold::Polygons strip;
    };
    std::vector<Bend> bends;
    struct Corner {  // a sharp corner of the solid, on the outside of it, and the way its two faces look
        Vector3 a, b;
        bool    bent = false, ripped = false;  // ripped: because somebody said so. Neither: it can't be bent as well as the others
        Vector3 n1, n2;
    };
    std::vector<Corner> corners;
    double volume = 0, lost = 0;    // of the solid, and how much of that is not in the sheet
    int    overlaps = 0, small = 0;  // corners that weren't bent, since that lies on top of something else in the flat pattern, or is too small for the bend
    double base = 0;                 // area of the first face
};
struct ConvertWay {
    manifold::vec3 at, normal;  // the face that stays
    std::vector<std::pair<manifold::vec3, manifold::vec3>> rips;  // corners to open
    double R = 1.5, k = 0.44, gap = 0.5;  // inside radius of the bends at sharp corners, K-factor, gap in the open corners
    int    reliefKind = 0;
    double reliefWidth = 1.5, reliefDepth = 1.5;
};
// whole: which face each triangle is on (refs::Tracker::wholeFaces). Nothing, with a reason, when it isn't a sheet.
std::shared_ptr<const Net> convert(const manifold::Manifold& solid, const std::vector<int>& whole, const ConvertWay& way, std::string& error);

struct Layout {
    int   sheetId = -1;
    float t = 1.5f, R = 1.5f, k = 0.44f;
    SketchPlane plane;       // flat-pattern (x, y) in the world; the plate grows along plane.n
    bool  below = false;     // the plate on the other side of the sketch plane
    std::vector<Polygon2> flatLoops;  // outline of the flat pattern (outer loops and holes)
    std::vector<BendLine> bendLines;
    std::vector<Edge>     edges;      // every edge a flange could go on
    std::map<int, std::string> errors;  // flange / bend feature id -> what is wrong with it
    std::map<int, std::vector<Feature::SheetEdge>> picks;  // the edges of each flange, found again when the outline got more or fewer sides
    double flatArea = 0;              // mm^2
    float  flatW = 0, flatH = 0;      // size of the flat pattern's bounding box
    struct Impl;
    std::shared_ptr<Impl> impl;
};

// Allowance for one bend: flat length it takes.
float bendAllowance(float angleDeg, float R, float k, float t);

// Work out sheet `sheetId` (a SheetMetal feature) with its flanges and bends (suppressed ones and those
// listed in `skip` left out). False (with a reason) if the plate itself can't be made.
bool layout(const Document& doc, int sheetId, Layout& out, std::string& error, int skip = -1, int upTo = -1);  // upTo: without what is done to it after that step (its place in the timeline)

// The edges a flange is on
std::vector<Feature::SheetEdge> sheetEdges(const Feature& flange);
void setSheetEdges(Feature& flange, const std::vector<Feature::SheetEdge>& edges);

// What later steps cut out of the sheet, or added in line with one of its faces: compares it with `body`, the part as it is now (folded, or flat). From then on the
// flat pattern and solid() have those holes too. False: `body` also has material that can't be in a flat pattern.
bool readCuts(Layout& L, const manifold::Manifold& body, bool bodyFlat);

// The solid, folded or flat (the flat pattern t thick, where the plate lies). Empty if it fails.
manifold::Manifold solid(const Layout& L, bool flat);

// Where an edge is in the world (folded), along the middle of the sheet's thickness.
// `out`: the way the sheet would go on there.
bool edgeInWorld(const Layout& L, const Edge& e, Vector3& a, Vector3& b, Vector3* out = nullptr);

// The outlines of the flat pattern with their round parts as real arcs: pts[i] to pts[i + 1], bulges[i] = tan(turn / 4) as in
// DXF (0 = straight). Or a whole circle.
struct Outline {
    std::vector<Vector2> pts;
    std::vector<float>   bulges;
    bool    circle = false;
    Vector2 centre{0, 0};
    float   radius = 0;
};
std::vector<Outline> flatOutlines(const Layout& L);

// "UP 90 R1.5": what the press brake has to do
std::string bendNote(const BendLine& b);

// The flat pattern as a DXF in mm: outline on layer CUT, bend lines on layer BEND (with a note per
// bend such as "UP 90 R1.5").
std::string flatDxf(const Layout& L);

// The sheet a flange or bend belongs to: the last SheetMetal feature before index `before`
// (or the selected one when that is a sheet or part of one). -1 if there is none.
int lastSheet(const Document& doc, int before = -1);

}  // namespace sheet
