#pragma once
// Rebuilds the solid part from the document's features, in order.

#include "Document.h"
#include <map>
#include <string>
#include <utility>
#include <vector>

struct BuildResult {
    std::vector<Triangle3>                    tris;
    std::vector<std::pair<Vector3, Vector3>> edges;   // sharp edges, for drawing outlines
    std::vector<std::pair<Vector3, Vector3>> edgeNormals; // the two face normals beside each edge (0 if odd)
    std::vector<bool>                         edgeConvex;
    std::vector<int>                          edgeBody;    // which body each edge belongs to  // outside corner (can be rounded by cutting)
    std::vector<Vector3>                      vertices; // corner points (for measuring/snapping)
    std::vector<std::string>                  errors;   // one per feature, "" when fine
    std::vector<int>                          bodyIds;  // the bodies that have material, in number order
    std::vector<std::pair<size_t, size_t>>    bodyTris; // each body's range in tris [first, end)
    std::map<int, SketchPlane>                 sketchPlanes; // sketches on faces that moved with their face
    std::map<int, std::pair<Vector3, Vector3>> jointFaces; // joint id -> where its two face centres are now
    Vector3 boundsMin{0, 0, 0}, boundsMax{0, 0, 0};
    bool    empty = true;
};

BuildResult buildModel(const Document& doc);
// For a joint with motion: how its body moves from where the model puts it to turn (or gap) `value`.
Matrix jointMotion(const Feature& joint, float value);
// The shell feature being edited: it is built rougher so typing stays quick. -1 = none.
extern int g_previewShell;
// The part as it was just before feature `beforeId` (for picking its edges).
BuildResult buildModelBefore(const Document& doc, int beforeId);
