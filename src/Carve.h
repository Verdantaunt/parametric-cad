// What the lighter and the stronger shape (Studies.h) have in common.
#pragma once

#include "Grid.h"
#include "Studies.h"

#include "manifold/manifold.h"

namespace fea {

// Spreads material over the cubes so the part gives way as little as possible: x per cube goes from nothing (0) to
// solid (1) and adds up to `want`. Cubes that stay keep 1. full = the stiffness of solid cubes. x holds the start and gets the answer; u is the last movement.
bool carve(GridSolver& solver, const std::vector<float>& full, const std::vector<int>& cellElem, const Vec& f, const std::vector<char>& stays, double want,
           std::vector<float>& x, Vec& u, int& rounds, std::string& error, Progress p, Cancel c);
// The best `count` of the cubes that may go, and how sure each is: `keep` is over 0.5 for those.
std::vector<char> bestCubes(const std::vector<float>& x, const std::vector<char>& stays, size_t count, std::vector<float>& keep);
// The lowest safety factor in the middle of the cubes that are on; corners in `skip` are too close to a clamp to count.
float cubeSafety(const Result& R, const GridSolver& solver, const Vec& u, const std::vector<char>& on, const std::vector<char>& skip);

// A smooth solid round the cells where v is over a half. v has nx x ny x nz cells; `corner` is the middle of cell 0.
manifold::Manifold smoothSolid(std::vector<float> v, int nx, int ny, int nz, float h, Vector3 corner);
manifold::Manifold solidOf(const std::vector<Triangle3>& tris);
std::vector<Triangle3> trianglesOf(const manifold::Manifold& m);
manifold::Manifold withoutCrumbs(const manifold::Manifold& m);

}  // namespace fea
