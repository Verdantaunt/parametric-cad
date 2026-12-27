// The equations behind the stress study, on the grid of cubes that Stress.cpp fills a part with.
//
// Every cube is an 8-corner brick with three extra bending shapes inside it (Wilson's incompatible
// modes), so a thin plate bends as easily as it should even when it is only a cube or two thick.
// GridSolver answers K u = f with conjugate gradients, sped up by multigrid: the same part in ever
// bigger cubes (2, 4, 8 ... times), where the slow, long waves of the answer are quick to find.
// lowestModes() finds the few lowest solutions of A x = l B x (vibration, buckling) with LOBPCG.
#pragma once

#include "raylib.h"

#include <atomic>
#include <functional>
#include <vector>

namespace fea {

using Vec = std::vector<double>;

// Eigenvalues (rising) and vectors (columns of V, row by row) of a symmetric n x n matrix.
void eigenSymmetric(int n, Vec A, Vec& w, Vec& V);

struct GridHold {
    int     node = 0;
    int     n = 0;          // how many directions it cannot move in (3 = none left)
    Vector3 d[3]{};         // ... those directions, square to each other
};

// A spring over any number of corners: it feels e = sum of g . movement, and pulls back with k e.
struct Tie {
    struct End { int node; Vector3 g; };
    double           k = 0;     // N per mm
    std::vector<End> ends;
};

// A part as cubes. Lattice corner (i, j, k) has number i + (nx+1) (j + (ny+1) k); cells likewise with nx, ny.
struct Grid {
    int    nx = 0, ny = 0, nz = 0;
    double h = 1, E = 1, nu = 0.3;  // mm, MPa
    int    nodes = 0;                 // two corners may sit in one place: parts side by side that are not joined
    std::vector<int>      elemCell;   // cell of each cube, rising
    std::vector<int>      elemNode;   // 8 corners per cube: corner a sits at (a&1, a>>1&1, a>>2&1)
    std::vector<int>      nodeLat;    // lattice number of each corner
    std::vector<GridHold> holds;
    std::vector<float>    stiff;      // stiffness of each cube as a share of E
    // Several materials: `elemMix` says which of these each cube is made of. Empty: all E and nu.
    struct Mix { double E = 1, nu = 0.3; };
    std::vector<Mix>           mix;
    std::vector<unsigned char> elemMix;
    int elements() const { return (int)elemCell.size(); }
};

// One cube of the material: stiffness, and the stress its corner movements make. xx yy zz xy yz zx.
struct Brick {
    double K[24][24];        // N per mm
    double corner[8][6][24]; // stress at the corners, MPa per mm
    double gauss[8][6][24];  // ... and at the 8 inner points (same order as the corners)
    double slope[8][8][3];   // at inner point g: how the shape of corner a changes along x, y, z
    double D[6][6];          // stress from strain
    Brick(double E, double nu, double h);
};

class GridSolver {
public:
    explicit GridSolver(const Grid& g);
    void setStiff(const std::vector<float>& stiff);  // other stiffness, same shape
    void setTies(const std::vector<Tie>& ties);      // springs that count in K from now on

    const Grid&  grid() const { return m_g; }
    const Brick& brick() const { return m_bricks[0]; }
    const Brick& brickOf(int cube) const { return m_bricks[m_g.elemMix.empty() ? 0 : m_g.elemMix[cube]]; }
    size_t       size() const { return (size_t)m_g.nodes * 3; }

    void project(Vec& v) const;                                  // takes away what the supports stop
    void apply(const Vec& x, Vec& y, bool free = false) const;   // y = K x (free: supports not counted)
    void precondition(const Vec& r, Vec& z) const;               // z is about K^-1 r
    // Solves K u = f, starting from u. False: cancelled, or it did not get there. watch(0..1) follows along.
    bool solve(const Vec& f, Vec& u, double tol, int& steps, const std::atomic<bool>* cancel = nullptr,
               const std::function<void(float)>& watch = {}) const;
    // Runs each(first, end) over all cubes on several threads; two calls at once never share a corner.
    void overCubes(const std::function<void(int, int)>& each) const { inBlocks(m_levels[0], each); }

private:
    struct Level {
        int nodes = 0, cells = 0;
        std::vector<int>   cellNode;      // 8 per cell
        std::vector<float> K;             // 576 per cell (not kept for the finest)
        Vec                inv;           // 1 / diagonal
        double             top = 1;       // highest eigenvalue of inv K
        std::vector<int>   child;         // fine cells -> cell of this level, and which eighth
        std::vector<char>  eighth;
        std::vector<int>   parent;        // per corner of the next finer level: 8 corners here ...
        std::vector<float> weight;        // ... and their weights
        std::vector<Tie>   ties;
        std::vector<std::pair<int, int>> blocks;  // cells split for threads: evens first, then odds
        mutable Vec x, b, r, d, t;        // work space
    };
    void inBlocks(const Level& L, const std::function<void(int, int)>& each) const;
    void applyLevel(int l, const Vec& x, Vec& y) const;
    void smooth(int l, const Vec& b, Vec& x, bool fromZero) const;
    void cycle(int l) const;
    void finish();  // what follows from K and the springs, on every level
    static void pullTies(const Level& L, const Vec& x, Vec& y);  // y += springs x
    static void cutBlocks(Level& L, const std::vector<int>& layerOf);

    Grid               m_g;
    std::vector<Brick> m_bricks;     // one per material
    std::vector<int>   m_holdOf;   // per corner: index into holds, -1 = free
    std::vector<Level> m_levels;
    std::vector<std::vector<float>> m_eighth;  // P^T K P of one cube in each eighth of a big one, 8 per material
    Vec                m_direct;     // Cholesky factor of the coarsest level
};

// The lowest `want` solutions of A x = l B x. A and B are symmetric, B positive; T is about the inverse of
// whichever of the two is the stiffness. x comes back with x B x = 1. Returns how many were found, -1 = could not.
struct ModeProblem {
    size_t n = 0;
    std::function<void(const Vec&, Vec&)> A, B, T;
    std::function<void(Vec&)>             project;
    double enough = 1e300;   // solutions above this are of no interest
};
int lowestModes(const ModeProblem& p, int want, Vec& values, std::vector<Vec>& modes, const std::atomic<bool>* cancel = nullptr,
                const std::function<void(float)>& watch = {});

}  // namespace fea
