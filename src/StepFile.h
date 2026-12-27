#pragma once
// STEP files (.step, .stp): the way to move solids between CAD programs.
//
// Inside this program a body is made of flat triangles. A STEP file describes real surfaces instead: planes,
// cylinders, cones... So saving works out which triangles belong to a round hole, a cone or a ball and writes those
// as the real thing (StepWrite.cpp), and opening covers the real surfaces with triangles (StepRead.cpp).
// All sizes here are in mm, and Z is up, as in the file.

#include "raylib.h"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace step {

// The surface a triangle was cut from. Kept with an opened body, so saving it again gives the same surfaces.
struct Surface {
    enum Type { Other = 0, Plane, Cylinder, Cone, Sphere, Torus, Free };
    int    type = Other;
    double at[3] = {0, 0, 0};     // a point on the plane or the axis; the centre; the tip of a cone
    double axis[3] = {0, 0, 1};   // unit length: the plane's normal, the axis; a cone opens this way
    double r = 0;                 // radius; a cone: half its opening angle (radians); a torus: the big radius;
                                  // a free shape: how far its triangles are from it at most, when that is much
    double r2 = 0;                // a torus: the small radius
    std::vector<double> shape;    // a free shape (B-spline), see FreeIn::pack in StepMath.h
};
// Does something to every control point of a free shape: change(double xyz[3]).
template <class F>
void moveShape(Surface& s, F change) {
    if (s.type != Surface::Free || s.shape.size() < 5) return;
    size_t n = (size_t)s.shape[2] * (size_t)s.shape[3], at = 5 + (size_t)(s.shape[0] + s.shape[2] + 1) + (size_t)(s.shape[1] + s.shape[3] + 1);
    for (size_t k = 0; k < n && at + 3 * k + 2 < s.shape.size(); k++) change(&s.shape[at + 3 * k]);
}
// As one row of numbers, for saving.
std::vector<double>  packSurfaces(const std::vector<Surface>& s);
std::vector<Surface> unpackSurfaces(const std::vector<double>& v);

struct Solid {
    std::string           name;
    std::string           product;            // the component it belongs to in the file
    Color                 color{0, 0, 0, 0};  // a = 0: the file doesn't say
    std::vector<double>   verts;              // x, y, z per corner, shared between triangles
    std::vector<uint32_t> tris;               // three corners per triangle, counter-clockwise from outside
    std::vector<int>      triSurface;         // which of `surfaces` each triangle is on (-1 = not known), or empty
    std::vector<Surface>  surfaces;
};

// What became of the shapes, to tell the user plainly.
struct WriteReport {
    int solids = 0, planes = 0, round = 0, curved = 0;  // faces: flat; cylinder, cone, ball or ring; other smooth curves
    int facets = 0;       // small flat pieces standing in for a curve that wasn't recognised
    int roughBodies = 0;  // bodies written with flat pieces only, because the round version didn't add up
};
struct ReadReport {
    int         faces = 0;
    int         freeform = 0;     // faces that came as free shapes (splines): kept as triangles only
    int         openShells = 0;   // surfaces that don't close: they can't be bodies, so they are left out
    int         badSolids = 0;    // solids with a face that couldn't be worked out, left out
    std::string program;          // what wrote the file
    struct BadFace { int number; double at[3]; };  // which face of the file (0 = the first), and about where on it
    std::vector<BadFace> badFaces;                 // in the solids that were left out, as far as they were looked at
};

constexpr int kMaxFaces = 60000;  // more than this and other programs choke on the file

// The text of a STEP file with these bodies in it. "" (and a reason) when it can't be done.
std::string write(const std::vector<Solid>& bodies, const std::string& name, WriteReport& report, std::string& error);
// Reads every solid in a file, assemblies included (each part where the assembly has it). quick: gives up sooner.
bool read(const std::string& text, std::vector<Solid>& out, ReadReport& report, std::string& error, bool quick = false);

// Gives every solid a name of its own, also different from the `taken` ones. A solid that is only called "Body1" or
// shares its name with one in another component is named after its component, as Fusion calls the body of every
// component Body1.
void nameApart(std::vector<Solid>& solids, std::set<std::string> taken = {});

double volume(const Solid& s);
bool   isStepName(const std::string& path);  // ends in .step, .stp or .p21

}  // namespace step
