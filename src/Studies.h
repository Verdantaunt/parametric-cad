// More studies on the same cubes as the stress study (Stress.h): vibration, buckling, wear from repeated
// loads, heat and the stress it makes, how far the answer can be trusted, and which material does no work.
// They all start from a fea::Result, so what is held, the infill and the material are the same everywhere.
#pragma once

#include "Stress.h"

#include <atomic>
#include <string>
#include <vector>

namespace fea {

using Progress = std::atomic<float>*;
using Cancel = std::atomic<bool>*;

// --- Vibration: the ways a held part shakes by itself ---
struct Mode {
    float hz = 0;
    float share[3] = {0, 0, 0};   // of the part's weight that moves along X, Y, Z
    std::vector<float> shape;     // 3 per node; the farthest corner moves 1
};
struct Modes { bool ok = false; std::string error; std::vector<Mode> modes; };  // slowest first
Modes vibration(const Result& r, int count, Progress p = nullptr, Cancel c = nullptr);

// --- Buckling: slender parts jump out to the side long before the material gives way ---
struct Buckle {
    float factor = 0;             // times the loads as they are now; under 1 = buckles
    std::vector<float> shape;     // as in Mode
};
// No modes and ok = nothing in the part is squeezed, or it takes more than 1000 times the loads.
struct Buckles { bool ok = false; std::string error; std::vector<Buckle> modes; };  // the first to go first
Buckles buckling(const Result& r, int count, Progress p = nullptr, Cancel c = nullptr);

// --- Repeated loads ---
// What a load from nothing to full may use of the strength to last a million times, and how fast that grows
// for fewer times (use = share * (times / 1e6)^slope). Metals last for ever below `never`.
struct Wear { float share, slope, never; };
const Wear& wearOf(int material);  // index into materials()
// How many times the part takes the load when that uses up `use` of the strength (1 / safety factor).
// bothWays: pushed as hard the other way each time. At most 1e7; 0 = it breaks the first time.
double timesItHolds(const Wear& w, float use, bool bothWays);
std::string timesText(double times);  // "about 20 000 times", "over 10 million times"

// --- Heat ---
struct Thermal { float conduct, grow, soft; };  // W/mK, millionths per degree, degrees C where it goes soft
const Thermal& thermalOf(int material);
struct HeatSource {
    std::vector<int> tris;        // into the tris given to heat()
    bool  fixed = true;           // held at `amount` degrees C; else `amount` watts flow in
    float amount = 60;
};
struct HeatSetup {
    std::vector<HeatSource> sources;
    float air = 20;               // degrees C, on every face that has no fixed temperature
    float cooling = 10;           // W/m2K: about 10 in still air, 50 with a fan, 0 = none
    float start = 20;             // the temperature the part was made to fit at
    Thermal material{0.13f, 68, 55};
    std::vector<Thermal> parts;   // one per part when there are several
    const Thermal& of(int part) const { return part < (int)parts.size() ? parts[part] : material; }
};
struct Heat {
    bool ok = false;
    std::string error;
    std::vector<float> temp;      // per corner of the grid, degrees C
    float lowest = 0, highest = 0;
    float in = 0, toAir = 0;      // W: what the sources give, and what the air takes away
};
Heat heat(const Result& r, const std::vector<Triangle3>& tris, const HeatSetup& s, Cancel c = nullptr);
// Adds the stress from growing with the heat to r as one more load (amount 1 = this heat). Call combine() after.
bool addHeatStress(Result& r, const Heat& h, const HeatSetup& s, Progress p = nullptr, Cancel c = nullptr);

// --- Drop test: the part falls on a hard floor ---
struct Drop {
    bool ok = false;
    std::string error;
    float speed = 0;              // m/s when it lands
    float time = 0;               // ms on the floor
    float force = 0;              // N, the hardest push from the floor
    float g = 0;                  // how hard it brakes, in times its own weight
    float dent = 0;               // mm: about how deep the place it lands on is squeezed flat (0 = not)
    Vector3 at{0, 0, 0};          // where the floor pushes
    int   steps = 0;
    bool  slow = false;           // it was still bending when the counting stopped
};
double speedFrom(double height);  // mm/s after a fall of so many mm
Vector3 weightMiddle(const Result& r);
// r: from a setup with Setup::free. way = down, as the part lies when it lands; height in mm. Afterwards r holds the
// hardest strain each place was under at any time, and the movement when it was bent the most.
Drop drop(Result& r, Vector3 way, float height, Progress p = nullptr, Cancel c = nullptr);

// --- Can the answer be trusted? The same study with smaller cubes. ---
struct Trust {
    bool  ok = false;
    float moveChange = 0, stressChange = 0;  // share the answers moved by, 0.05 = 5 %
    float move = 0, stress = 0;              // the finer answers
    bool  sharp = false;                     // the stress keeps rising: a sharp inner corner, no true answer there
};
Trust trust(const Setup& s, const Result& r, Progress p = nullptr, Cancel c = nullptr);

// --- Which material does no work ---
struct Lighter {
    bool ok = false;
    std::string error;
    std::vector<float> keep;      // per cube, 0 (can go) .. 1 (needed)
    float share = 1;              // of the material left
    float softer = 1;             // how much more it gives way under the loads than the whole part
    float safety = 0;             // the lowest safety factor with only the kept cubes
    int   rounds = 0;
};
// share: how much to keep, 0.1..0.95. Cubes at held and loaded faces always stay.
Lighter lighter(const Result& r, const std::vector<float>& amounts, float share, Progress p = nullptr, Cancel c = nullptr);
// What is left as a closed solid (LighterShape.cpp); part = the triangles that were solved.
std::vector<Triangle3> lighterShape(const Result& r, const Lighter& l, const std::vector<Triangle3>& part);

}  // namespace fea
