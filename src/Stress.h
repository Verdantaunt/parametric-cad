// Stress simulation: simple linear finite element analysis (FEA) on a voxel grid.
//
// The body is filled with little cubes (voxels). Each cube is an 8-corner "brick" element of a
// linear elastic material. Corners near the fixed faces cannot move; the force is shared out over
// the corners near the load faces. Solving K u = f (conjugate gradients) gives how far every corner
// moves; from that each cube's stress (von Mises) is worked out and painted onto the surface.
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

struct Setup {
    std::vector<Triangle3> tris;       // the body's surface (closed)
    std::vector<int>       fixedTris;  // indices into tris that are held still
    std::vector<int>       loadTris;   // indices into tris the force pushes on
    Vector3                force{0, 0, 0};  // total force, N
    Material               material = {"PLA", 3500, 0.36f, 45, 1.24f};
    int                    targetElements = 15000;
};

struct Result {
    bool        ok = false;
    std::string error;
    // grid
    float   h = 1;                 // voxel size, mm
    int     nx = 0, ny = 0, nz = 0;
    Vector3 origin{0, 0, 0};
    int     elements = 0, iterations = 0;
    // answers
    std::vector<float>   elemStress;  // von Mises per element, MPa
    std::vector<float>   vertStress;  // per corner of each input triangle (3 per triangle)
    std::vector<Vector3> vertDisp;    // movement of each corner of each input triangle, mm
    float maxStress = 0;   // MPa
    float maxDisp   = 0;   // mm
    float safety    = 0;   // yield / maxStress
    Vector3 maxAt{0, 0, 0};  // where the highest stress is
};

// Runs the whole study. `progress` (0..1) and `cancel` may be watched/set from another thread.
Result solve(const Setup& s, std::atomic<float>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

// The triangles of the smooth face around triangle `seed`: grows across shared edges while the
// surface bends less than ~20 degrees from one triangle to the next (a flat face, or a whole
// cylinder wall). Only looks at triangles in [first, end).
std::vector<int> smoothFace(const std::vector<Triangle3>& tris, size_t first, size_t end, int seed);

// Colour for a stress value: blue (0) - cyan - green - yellow - red (at `top`).
Color stressColor(float v, float top);

}  // namespace fea
