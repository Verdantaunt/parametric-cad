// Stress simulation: simple linear finite element analysis (FEA) on a voxel grid.
//
// The body is filled with little cubes (voxels). Each cube is an 8-corner "brick" element of a
// linear elastic material. Corners near the held faces cannot move (or only along the face, for a
// sliding support); each load is shared out over its faces by area. Solving K u = f (conjugate
// gradients) gives how far every corner moves; from that the stress follows and is painted onto the
// surface. Every load is solved on its own at size 1: because the material is linear, the answer for
// any mix of sizes is just the sum (combine()), so changing a number needs no new solve.
//
// Units: millimetres, newtons, megapascals (N/mm^2). This is a quick estimate, not a certified
// analysis: printed parts are weaker across their layers than the material numbers say.
#pragma once

#include "Geometry.h"

#include <atomic>
#include <string>
#include <vector>

namespace fea {

struct Material {
    const char* name;
    float E;        // stiffness (Young's modulus), MPa
    float nu;       // Poisson's ratio
    float yield;    // stress where it starts to give way, MPa
    float density;  // g/cm^3
};
const std::vector<Material>& materials();  // PLA, PETG, ABS, Steel

// Faces that are held. Fixed: cannot move at all. Slides: only held square to the face, free to slide
// along it; on a round hole or shaft that is a pin or bearing (free to turn and slide lengthwise).
struct Support {
    std::vector<int> tris;       // indices into Setup::tris
    bool             slide = false;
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
};

struct Setup {
    std::vector<Triangle3> tris;       // the body's surface (closed)
    std::vector<Support>   supports;
    std::vector<Load>      loads;
    Material               material = {"PLA", 3500, 0.36f, 45, 1.24f};
    int                    targetElements = 15000;
};

// A place where the stress peaks.
struct HotSpot {
    Vector3 at{0, 0, 0};
    float   stress = 0;     // MPa
    int     load = -1;      // the load that causes most of it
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
    std::vector<float>   vertStress;  // von Mises per corner of `skin` (3 per triangle), MPa
    std::vector<Vector3> vertDisp;    // movement of each corner of `skin`, mm
    float maxStress = 0;   // MPa
    float maxDisp   = 0;   // mm
    float safety    = 0;   // yield / maxStress
    Vector3 maxAt{0, 0, 0};           // where the highest stress is
    std::vector<HotSpot> spots;       // the highest peaks, worst first (at most 3, well apart)

    std::vector<Triangle3> skin;      // the surface cut into small triangles, so peaks inside a big flat face show

    // what combine() works from: the answer to each load on its own, at size 1
    struct Unit {
        std::vector<float> stress;    // 6 per node: xx yy zz xy yz zx
        std::vector<float> disp;      // 3 per node
    };
    std::vector<Unit>    units;
    std::vector<Vector3> nodeAt;
    std::vector<char>    nodeHeld;
    std::vector<int>     nodeNext;    // 26 neighbours per node, -1 = none
    std::vector<int>     surfNode;    // 8 nodes per corner of `skin` (-1 = no element there)
    std::vector<Vector3> surfAt;      // ... and where in that element, 0..1
    float                yield = 0;
};

// Runs the whole study. `progress` (0..1) and `cancel` may be watched/set from another thread.
Result solve(const Setup& s, std::atomic<float>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

// Works the answers out again for other load sizes (one per load of the setup). Quick: no new solve.
void combine(Result& r, const std::vector<float>& amounts);

// The axis a twist on these faces turns about: the middle of a round face (hole, shaft), or straight
// out of the middle of a flat one. radius = 0 for flat faces. False if the faces are neither.
bool faceAxis(const std::vector<Triangle3>& tris, const std::vector<int>& face, Vector3& point, Vector3& dir, float& radius);

// The triangles of the smooth face around triangle `seed`: grows across shared edges while the
// surface bends less than ~20 degrees from one triangle to the next (a flat face, or a whole
// cylinder wall). Only looks at triangles in [first, end).
std::vector<int> smoothFace(const std::vector<Triangle3>& tris, size_t first, size_t end, int seed);

// How far a point is from a triangle, mm.
float pointTriangle(Vector3 p, const Triangle3& t);

// Colour for a stress value: blue (0) - cyan - green - yellow - red (at `top`).
Color stressColor(float v, float top);

// Colour for a safety factor: red (1 or less: breaks) - orange - yellow (2) - green (3) - blue (8 and up).
Color safetyColor(float safety);

}  // namespace fea
