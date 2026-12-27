#pragma once
// Meshes from the internet are often broken: holes, corners that don't quite meet, triangles that are there twice or are
// turned the wrong way round, parts pushed into each other. A solid body needs a surface that is closed all the way
// round, so they are put right when the file is opened. A mesh with nothing wrong is left exactly as it is.

#include "MeshImport.h"

#include <string>

struct RepairReport {
    int  gaps = 0;       // corners that were joined to one close by, or to the middle of an edge
    int  doubles = 0;    // triangles that were there twice, or had no size
    int  turned = 0;     // triangles that were the wrong way round
    int  holes = 0;      // holes that were covered
    int  loose = 0;      // scraps that were thrown away
    int  melted = 0;     // pieces that went through each other and were joined to one
    int  pieces = 0;     // separate pieces there are now (the wall of a hollow inside counts for itself)
    bool changed() const { return gaps || doubles || turned || holes || loose || melted; }
    std::string text() const;  // "covered 3 holes, turned 12 triangles the right way", "" when nothing was wrong
};

// False when it can't be made into a closed solid. The mesh is then as it came.
bool repairMesh(ImportedMesh& mesh, RepairReport& report);
// The separate pieces of a closed mesh, the biggest first. A hollow stays with the piece it is in.
std::vector<ImportedMesh> loosePieces(const ImportedMesh& mesh);

// Files round their numbers, so a flat side is often not quite flat. Puts the corners of flat sides back in one plane
// (moves of some thousandths of a mm), and planes that are almost along an axis exactly along it. mm: what one unit of the mesh is. True: something moved.
bool straightenMesh(ImportedMesh& mesh, double mm = 1);
// Fewer triangles. The surface moves at most about this far; sharp edges and flat sides stay where they are.
void reduceMesh(ImportedMesh& mesh, double far);
