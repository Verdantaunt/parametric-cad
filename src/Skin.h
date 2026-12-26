#pragma once
// The smooth surfaces that the triangles of a loft, a sweep, a coil, a thread or a grip pattern stand in for.
//
// Those steps make their triangles row by row, so they know the shape the triangles follow. They write it down as a net
// of points for each smooth part of the skin (a patch). Only saving a STEP file needs the surfaces: they are worked
// out then (stepBodies), so building a part gets no slower.
//
// RULE: a triangle knows its patch by its faceID in the mesh, and Manifold carries that through everything done to the body.
// A patch must not come round to itself (cut a tube in two halves), and corners belong between patches, not inside one.

#include "StepFile.h"

#include <manifold/manifold.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <vector>

struct SkinPatch {
    enum Way {
        Known,    // flat, or round in a way that saving finds out from the triangles: no net
        Fitted,   // a smooth surface through all the points
        Ruled,    // two rows, with straight lines between them
        Flowing,  // each row flows into the next one as in a loft through several shapes (Catmull-Rom)
    };
    Way                         way = Known;
    int                         rows = 0, cols = 0;
    std::vector<manifold::vec3> at;    // [row][col], in the coordinates of the mesh
    std::vector<double>         u, v;  // where each column and each row is; empty: evenly spaced
    // Patches in one band lie in a row beside each other, and share the line where they meet: band[0] is the same for
    // patches with the same rows, band[1] for those with the same columns.
    int                         band[2] = {0, 0};
};
struct Skin {
    std::vector<SkinPatch> patches;  // by faceID; a faceID past the end is a flat end
    // The surface of each patch (Other: leave the triangles to be looked at)
    std::vector<step::Surface> surfaces() const;
};
// By Manifold's number for the mesh they came with
using Skins = std::map<uint32_t, std::shared_ptr<const Skin>>;

// Adds patches for a net of rows and columns that is cut at some of them (the first and the last too). point(row, column) is
// asked for whole patches only. Returns the faceID of the first: that of the one between row cut g and the next, column cut
// h and the next, is so much + g * (columnCuts.size() - 1) + h.
uint32_t addNet(Skin& skin, const std::vector<int>& rowCuts, const std::vector<int>& columnCuts, const std::function<manifold::vec3(int, int)>& point);

// Gives the mesh a number of its own, and keeps the skin under it.
template <class Mesh>
void wear(Mesh& mesh, std::shared_ptr<const Skin> skin, Skins* skins) {
    if (mesh.runOriginalID.empty()) mesh.runOriginalID = {manifold::Manifold::ReserveIDs(1)};
    mesh.runIndex.assign({0, (decltype(mesh.numProp))mesh.triVerts.size()});
    if (skins) (*skins)[mesh.runOriginalID[0]] = std::move(skin);
}

// Where to cut a ring of `count` columns into patches: at the marked ones, and in more places when there are fewer than two.
// The first is repeated at the end, a whole turn on.
std::vector<int> ringCuts(const std::vector<char>& marked);
