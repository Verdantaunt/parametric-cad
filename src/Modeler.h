#pragma once
// Rebuilds the solid part from the document's features, in order.

#include "Document.h"
#include <string>
#include <utility>
#include <vector>

struct BuildResult {
    std::vector<Triangle3>                    tris;
    std::vector<std::pair<Vector3, Vector3>> edges;   // sharp edges, for drawing outlines
    std::vector<Vector3>                      vertices; // corner points (for measuring/snapping)
    std::vector<std::string>                  errors;   // one per feature, "" when fine
    Vector3 boundsMin{0, 0, 0}, boundsMax{0, 0, 0};
    bool    empty = true;
};

BuildResult buildModel(const Document& doc);
