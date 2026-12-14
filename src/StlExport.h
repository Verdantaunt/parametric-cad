#pragma once
#include "Geometry.h"
#include <string>
#include <vector>

// Write triangles to a binary STL file (units: mm, Z up, as slicers expect).
bool writeStl(const std::string& path, const std::vector<Triangle3>& triangles);
