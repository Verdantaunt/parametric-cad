// Parts that lean on each other, and screws: things that push but don't pull, or only up to a point.
//
// Every corner where two parts meet without being glued is a Touch. It pushes back when it is pressed together, lets
// go when it is pulled, and drags along the surface with at most `grip` times the push. settle() finds out which of
// them press and which are open by trying: solve, look where the answer pulls or cuts into the other part, change
// those, and solve again until nothing changes.
#pragma once

#include "Grid.h"

namespace fea {

struct Touch {
    int     a = 0, b = -1;      // corners of the grid; b = -1: something solid that never moves
    Vector3 n{0, 1, 0};         // out of a, towards b
    double  gap = 0;            // how far apart they are to begin with, mm
    double  k = 0;              // how hard it is, N/mm
    double  grip = 0;           // friction
};
// A screw pulls its two ends together along itself, and keeps both parts from sliding across it.
struct Bolt {
    std::vector<Tie::End> along, side[2];   // what `along` feels is how much longer the screw gets
    double k = 0, kSide = 0;                // N/mm
    double tight = 0;                       // what it is tightened with, N
    bool   bothWays = false;                // pushes as well as it pulls
};
// Very soft springs that stop a loose part from flying away while it is not yet clear what holds it.
struct Soft { int node = 0; int owner = 0; };

struct Settled {
    bool   ok = false;
    Vec    u;
    std::vector<double>  push;     // per touch: how hard it is pressed, N (0 = open)
    std::vector<Vector3> force;    // ... and all of what works on a there, with the friction
    std::vector<double>  pull;     // per bolt, N
    std::vector<Vector3> side;     // ... across it, N: what works on the part under its head
    std::vector<Vector3> soft;     // per soft spring, N
    Vec    outer;                  // all of those as forces on the corners
    int    rounds = 0;
};
// f: the forces on the corners (with nothing taken away for the supports). u may hold a first guess.
Settled settle(GridSolver& solver, const std::vector<Touch>& touches, const std::vector<Bolt>& bolts, const std::vector<Soft>& soft, double softness,
               const Vec& f, int& steps, const std::atomic<bool>* cancel = nullptr, const std::function<void(float)>& watch = {});

}  // namespace fea
