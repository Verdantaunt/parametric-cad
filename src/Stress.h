// Stress simulation: simple linear finite element analysis (FEA) on a voxel grid.
//
// The body is filled with little cubes (voxels). Each cube is an 8-corner "brick" element of a
// linear elastic material. Corners near the held faces cannot move (or only along the face, for a
// sliding support); each load is shared out over its faces by area. Solving K u = f (Grid.h)
// gives how far every corner moves; from that the stress follows and is painted onto the
// surface. Every load is solved on its own at size 1: because the material is linear, the answer for
// any mix of sizes is just the sum (combine()), so changing a number needs no new solve.
//
// A 3D print is weaker than its plastic in two ways, and both can be switched on: the layers hold
// together less well than the plastic itself (Setup::layers), and the inside is mostly air
// (Setup::infill, walls). The stress shown is the stress in the plastic, also in the infill.
//
// Several parts at once (Setup::parts): each is filled with cubes of its own material. Where two surfaces
// are closer than Setup::join the cubes share corners there, as if the parts were glued; elsewhere they
// move freely. Parts can also only lean on each other (Setup::meet), lean on something solid (Support::lean) and be
// held by screws (Setup::screws). Then what presses where depends on the loads, so there is one answer for just these
// sizes of the loads (Result::whole), found by trying (Contact.h).
//
// Units: millimetres, newtons, megapascals (N/mm^2). This is a quick estimate, not a certified
// analysis: printed parts are weaker across their layers than the material numbers say.
#pragma once

#include "Geometry.h"
#include "Grid.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace fea {

struct Material {
    const char* name;
    float E;        // stiffness (Young's modulus), MPa
    float nu;       // Poisson's ratio
    float yield;    // stress where it starts to give way, MPa
    float density;  // g/cm^3
    float layer = 0;  // printed: how strong the bond between layers is, as a share of `yield`. 0 = not printed
};
const std::vector<Material>& materials();  // printed plastics, then metals

// Faces that are held. Fixed: cannot move at all. Slides: only held square to the face, free to slide
// along it; on a round hole or shaft that is a pin or bearing (free to turn and slide lengthwise).
struct Support {
    std::vector<int> tris;       // indices into Setup::tris, and past its end into Setup::spots
    bool             slide = false;
    bool             lean = false;   // only leans on something solid: it can lift off, and slide as far as the grip lets it
    float            grip = 0;       // ... friction, 0 = slides freely
};

// How two parts meet where they touch.
enum class Meet { Glued, Leans, Slides };  // Leans: with friction (Setup::grip)
struct Pair { int a = 0, b = 0; Meet how = Meet::Glued; };

// A screw through a hole: its head presses on one part, its thread sits in another, or in something solid.
struct Screw {
    std::string name;
    Vector3 head{0, 0, 0};      // the middle of the hole where the head sits
    Vector3 dir{0, -1, 0};      // from the head towards the thread
    float   length = 5;         // how thick the part under the head is there, mm
    float   radius = 1.5f;      // of the hole, mm
    float   tight = 0;          // N
    int     part = 0, into = -1;  // the part under the head, and the one with the thread (-1 = something solid)
    int     support = -1;       // one that stands for it: what it holds back is counted there
    bool    bothWays = false;   // it can't be told which end the head is: holds both ways
};

enum class LoadKind {
    Force,     // N in total, along `dir`
    Pressure,  // MPa (N/mm^2), square into the face
    Twist,     // N mm, right-handed about the face's axis (see faceAxis)
    Weight     // the body's own weight times `amount`, along `dir`
};
struct Load {
    LoadKind         kind = LoadKind::Force;
    std::vector<int> tris;       // not used by Weight
    Vector3          dir{0, -1, 0};
    float            amount = 1;
    std::string      name;       // for messages
    bool             ownAxis = false;  // a twist about this line, not about the axis of its faces
    Vector3          axisAt{0, 0, 0}, axisDir{0, 1, 0};
};

// One of several parts that are tested together.
struct Part {
    std::string name;
    Material    material;
    size_t      tris = 0;      // how many of Setup::tris are its surface; the parts follow each other
    float       infill = 1;    // instead of Setup::infill
    int         index = 0;     // the material's number in materials()
};

struct Setup {
    std::vector<Triangle3> tris;       // the body's surface (closed)
    std::vector<Triangle3> spots;      // bits of faces: small places that are held or pushed on
    std::vector<Support>   supports;
    std::vector<Load>      loads;
    Material               material = {"PLA", 3500, 0.36f, 45, 1.24f};
    int                    targetElements = 15000;
    bool                   noLoads = false;   // fine without loads: only the grid is wanted (vibration, heat)
    bool                   free = false;      // nothing holds it: only the grid of the biggest piece (drop test)
    Vector3                layers{0, 0, 0};   // which way the layers are stacked; zero = the same strength every way
    float                  infill = 1;        // share of plastic inside the walls, 0..1
    float                  walls = 1.2f;      // thickness of walls, floors and roofs, mm (only used with infill < 1)
    std::vector<Part>      parts;             // empty: all of `tris` is one part of `material`
    std::vector<int>       spotPart;          // which part each of `spots` lies on (may be empty)
    float                  join = 0.05f;      // parts closer than this are joined, mm
    Meet                   meet = Meet::Glued;  // how parts meet ...
    std::vector<Pair>      pairs;             // ... but these
    float                  grip = 0.3f;       // friction where they lean
    std::vector<Screw>     screws;
    std::string            wrong;             // something that was set up can't be: the reason
    std::vector<std::vector<float>> cases;    // other sizes of the loads to try as well, when they can't be added up
    Meet meets(int a, int b) const { for (const Pair& p : pairs) if ((p.a == a && p.b == b) || (p.a == b && p.b == a)) return p.how; return meet; }
};

// A place where the stress peaks.
struct HotSpot {
    Vector3 at{0, 0, 0};
    float   stress = 0;     // MPa
    float   layer = 0;      // pull between the layers, MPa (0 without layers)
    float   safety = 0;     // the lower of the two safety factors here
    bool    byLayers = false;  // ... and it is the layers that let go first
    int     load = -1;      // the load that causes most of it
    int     part = 0;       // which part it is in
};

// How one part does, for the load sizes last given to combine().
struct PartAnswer {
    std::string name;
    int   material = 0;                // its number in materials()
    float yield = 0, layerYield = 0;   // what it takes, MPa (0 = its layers are not counted)
    float density = 1;                 // g/cm3
    float mass = 0;                    // g
    int   elements = 0;                // 0: not joined to anything that is held, so left out
    float maxStress = 0, maxLayer = 0, maxDisp = 0, safety = 999;
    float gap = -1;                    // left out: how far it is from the nearest other part, mm (-1 = far)
};
// What two parts that are joined do to each other.
struct Joint {
    int     a = 0, b = 0;              // parts
    float   area = 0;                  // mm2
    Vector3 at{0, 0, 0};               // the middle of it
    Vector3 force{0, 0, 0};            // what b pushes a with, N
    float   pull = 0;                  // the part of it that works to pull them apart, N (added up over the joint)
    float   worst = 0;                 // the hardest pull and slide at one place, added up like layerPull, MPa
    struct Bit { int a, b; Vector3 n; };   // corners in each part, and the way out of a
    std::vector<Bit> bits;
    // parts that only lean: `worst` is the highest pressure, and `force` what b pushes a with
    Meet    how = Meet::Glued;
    float   open = 0;                  // share of it that has come apart
};
// What a screw has to hold.
struct ScrewAnswer {
    float   pull = 0;                  // N, tightening included
    Vector3 side{0, 0, 0};             // what pushes it sideways, N
    float   takes = 0;                 // about where the thread is torn out of the plastic, N (0 = not known)
};
// The answer for other load sizes in short, without showing it.
struct Tried { float stress = 0, disp = 0, safety = 999; int load = -1, part = 0; bool byLayers = false; Vector3 at{0, 0, 0}; std::string error; };

// Triangles with the answer painted on their corners (3 per triangle).
struct Skin {
    std::vector<Triangle3> tris;
    std::vector<unsigned char> part;  // per triangle: which part it is on
    std::vector<int>       node;      // 8 nodes per corner (-1 = no element there)
    std::vector<Vector3>   at;        // ... and where in that element, 0..1
    std::vector<float>     stress;    // von Mises, MPa
    std::vector<float>     layer;     // pull between the layers, MPa
    std::vector<float>     use;       // share of the strength used up: 1 / safety factor
    std::vector<Vector3>   disp;      // movement, mm
    std::vector<float>     warmth;    // degrees C (heat study)
};

struct Result {
    bool        ok = false;
    std::string error;
    // grid
    float   h = 1;                 // voxel size, mm
    int     nx = 0, ny = 0, nz = 0;
    Vector3 origin{0, 0, 0};
    int     elements = 0, iterations = 0;
    // answers for the load sizes last given to combine()
    float maxStress = 0;   // MPa
    float maxDisp   = 0;   // mm
    float maxLayer  = 0;   // highest pull between the layers, MPa
    float safety    = 0;   // the lowest safety factor anywhere, layers included
    float mass      = 0;   // g, with the infill as it is
    Vector3 maxAt{0, 0, 0};           // where the highest stress is
    std::vector<HotSpot> spots;       // the highest peaks, worst first (at most 3, well apart)

    Skin skin;             // the surface cut into small triangles, so peaks inside a big flat face show
    std::vector<Vector3> reactions;   // what each support pushes back with, N

    // what combine() works from: the answer to each load on its own, at size 1
    struct Unit {
        std::vector<float> stress;    // 6 per node: xx yy zz xy yz zx
        std::vector<float> disp;      // 3 per node
        std::vector<Vector3> react;   // per support, N
        std::vector<float> force;     // 3 per node: what the load pushes with
        bool everywhere = false;      // the body's own weight: pulls in all of it, not on a face
        std::vector<Vector3> pass;    // what goes through the joints: one per Joint::Bit, joint after joint, N
    };
    std::vector<Unit>    units;
    // Corners. Where joined parts meet, each part has a corner of its own (its stress is its own); those
    // extra ones come after the corners of the grid, and cornerNode says which of these they move with.
    std::vector<Vector3> nodeAt;
    std::vector<int>     cornerNode;
    std::vector<unsigned char> cornerPart, elemPart;
    std::vector<char>    nodeHeld;
    std::vector<int>     nodeNext;    // 26 neighbours per node, -1 = none
    std::vector<int>     cellElem;    // element per grid cell, -1 = air
    std::vector<int>     elemNode;    // 8 per element
    std::vector<float>   tensor;      // 6 per node, all loads together
    std::vector<float>   nodeStress, nodeDisp, nodeLayer;  // per node (movement: 3)
    Vector3              layers{0, 0, 0};
    float                layerYield = 0;  // what the bond between layers takes, MPa (0 = no layers)
    float                yield = 0;
    // the cubes themselves, for the studies in Studies.h
    std::shared_ptr<const Grid> grid;
    std::vector<float>   nodeTemp;        // degrees C (heat study)
    std::vector<float>   plastic;         // share of plastic in each cube
    std::vector<float>   fill;            // how much of each cube is inside the part: less than 1 where a slanted or round surface cuts it
    // Corners a bit outside the real surface: their stress is read at the closest place on it.
    struct Pull { int corner; int from[8]; float w[8]; };
    std::vector<Pull>    pulls;
    float                volume = 0;      // of the part, mm3
    float                density = 1;     // g/cm3
    std::vector<PartAnswer> parts;        // at least one
    std::vector<Joint>   joints;
    bool                 whole = false;   // one unit, for all loads together at the sizes they had: they can't be added up
    std::vector<ScrewAnswer> screws;
    std::vector<std::string> screwNames;
    std::vector<float>   lifted;          // per support that only leans: the share that has lifted off
    std::vector<Tried>   tried;           // Setup::cases
    std::vector<int>     trisPart;        // part of each of Setup::tris and Setup::spots (-1 = not known)
    float yieldAt(size_t corner) const { return parts[cornerPart[corner]].yield; }
    float layerYieldAt(size_t corner) const { return parts[cornerPart[corner]].layerYield; }
    float useAt(size_t corner) const;     // share of the strength used up, 1 = gives way
};

// Runs the whole study. `progress` (0..1) and `cancel` may be watched/set from another thread.
Result solve(const Setup& s, std::atomic<float>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

// Stress at the corners, 6 numbers each, taken to the real surface (Result::pulls).
void pullIn(const Result& r, std::vector<float>& tensor);

// Fills in what follows from the movement u (3 per corner of the grid): movement, stress and what goes through
// the joints. pushed: 3 per corner, what works on the part itself there. press: per cube, the stress that would
// keep it from growing in the heat (or empty).
void fillUnit(const Result& r, const GridSolver& solver, const Vec& u, const Vec& pushed, const std::vector<double>& press, Result::Unit& unit);

// Works the answers out again for other load sizes (one per load of the setup). Quick: no new solve.
void combine(Result& r, const std::vector<float>& amounts);

// Shows another movement (3 per node) in place of the one from the loads: how the part shakes or buckles.
void showShape(Result& r, const std::vector<float>& shape);

// Paints the answer on other triangles of the same part, such as one that is cut open.
// `part` says which part each triangle is of; empty with only one.
Skin paint(const Result& r, const std::vector<Triangle3>& tris, const std::vector<int>& part = {});

// The answer at one point of the surface (n = outward there). ok = false outside the part.
struct Sample { bool ok = false; float stress = 0, layer = 0, safety = 0; Vector3 disp{0, 0, 0}; };
Sample sampleAt(const Result& r, Vector3 p, Vector3 n, int part = -1);

// The pull that works to separate layers stacked along d: straight pull and sliding, added up the way
// von Mises does. Pressing the layers together does no harm. q = xx yy zz xy yz zx.
float layerPull(const float* q, Vector3 d);
// The safety factor if the layers were stacked along d and took layerYield.
float safetyWithLayers(const Result& r, Vector3 d, float yield, float layerYield);
// ... with every part in its own material.
float safetyStacked(const Result& r, Vector3 d, const std::vector<Material>& of);
// One load by itself: the highest stress and movement it makes.
struct Alone { float stress = 0, disp = 0; };
Alone loadAlone(const Result& r, int l, float amount);
Tried tryAmounts(const Result& r, const std::vector<float>& amounts);
// How much of the part has a safety factor under each limit (rising), then over the last. Adds up to 1.
std::vector<float> useShares(const Result& r, const std::vector<float>& limits);
// How big load l may get, the others as they are, before the safety factor drops to `target`.
// -1 = the other loads alone are already too much; 1e9 = as good as no limit.
float mostAmount(const Result& r, const std::vector<float>& amounts, int l, float target);

// A face cut into bits no bigger than a cube, each with the cube behind it and where in that (0..1).
// `tris` are the setup's triangles and then its spots.
struct FaceBit { int elem; Vector3 in, at, n; float area; };
std::vector<FaceBit> faceBits(const Result& r, const std::vector<Triangle3>& tris, const std::vector<int>& face);

// The axis a twist on these faces turns about: the middle of a round face (hole, shaft), or straight
// out of the middle of a flat one. radius = 0 for flat faces. False if the faces are neither.
bool faceAxis(const std::vector<Triangle3>& tris, const std::vector<int>& face, Vector3& point, Vector3& dir, float& radius);

// The triangles of the smooth face around triangle `seed`: grows across shared edges while the
// surface bends less than ~20 degrees from one triangle to the next (a flat face, or a whole
// cylinder wall). Only looks at triangles in [first, end).
std::vector<int> smoothFace(const std::vector<Triangle3>& tris, size_t first, size_t end, int seed);

// How far a point is from a triangle, mm.
float pointTriangle(Vector3 p, const Triangle3& t);
Vector3 closestOnTriangle(Vector3 p, const Triangle3& t);

// Colour for a stress value: blue (0) - cyan - green - yellow - red (at `top`).
Color stressColor(float v, float top);

// Colour for a safety factor: red (1 or less: breaks) - orange - yellow (2) - green (3) - blue (8 and up).
Color safetyColor(float safety);

}  // namespace fea
