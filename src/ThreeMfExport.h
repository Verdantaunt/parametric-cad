#pragma once
#include "Geometry.h"
#include <string>
#include <vector>

// Write triangles to a 3MF file (units: mm, Z up). 3MF keeps the units and the part's colour,
// and most slicers (PrusaSlicer, Bambu Studio, Cura, OrcaSlicer) open it directly.
bool write3mf(const std::string& path, const std::vector<Triangle3>& triangles, Color color);

// Several bodies: each becomes its own object with its own colour.
struct MfBody {
    std::string            name;
    std::vector<Triangle3> tris;
    Color                  color;
};
bool write3mf(const std::string& path, const std::vector<MfBody>& bodies);
