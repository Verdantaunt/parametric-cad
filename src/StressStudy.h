#pragma once
// The step between a saved stress study (Document.h) and the maths (Stress.h): finds the picked faces
// on the part as it is now, turns loads into forces, puts it all into words, and writes the report.
// No drawing or window code here, so --check can test it.

#include "Document.h"
#include "Stress.h"

#include <string>
#include <vector>

namespace study {

// Load kinds: 0 force, 1 pressure, 2 twist
const char* kindName(int kind);
const char* unitName(int kind);              // "N", "MPa", "Nm"
float       startAmount(int kind);           // what a new load begins with
int         dirCount(int kind);
const char* dirName(int kind, int dir);      // "Push in", "Down", "Clockwise"
std::string holdName(const StressStudy& s, int index);  // "Held 1"
std::string loadName(const StressStudy& s, int index);  // "Force 1", "Pressure 1", "Force 2"
std::string num3(float v);                   // about 3 digits: "0.0123", "4.56", "245"

// The triangles of tris[first, end) that belong to each picked face; empty = the face is gone.
struct Found {
    std::vector<std::vector<std::vector<int>>> holds, loads;  // [item][face] -> triangles
    bool lost = false;        // at least one face is gone
    std::string firstLost;    // ... in which item
};
// Finds one face again after the part changed: looks along the face's own direction first, so a face
// that moved in or out is followed. Moves the remembered point onto it. -1 = gone.
int   findFace(const std::vector<Triangle3>& tris, size_t first, size_t end, StressFace& f);
Found findFaces(const std::vector<Triangle3>& tris, size_t first, size_t end, StressStudy& s);

// All triangles of one item's faces, each once.
std::vector<int> allTris(const std::vector<std::vector<int>>& faces);
// Which way a force load points (unit length).
Vector3 forceDir(const std::vector<Triangle3>& tris, const std::vector<int>& face, const StressLoad& l);
// The middle of a face (by area).
Vector3 faceMiddle(const std::vector<Triangle3>& tris, const std::vector<int>& face);

// The way the layers are stacked for StressStudy::layers (zero = not counted)
Vector3 layerDir(int layers);

// The whole study as something fea::solve can run (triangle numbers count from `first`).
fea::Setup makeSetup(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, size_t first, size_t end);
// The load sizes in the units makeSetup uses, for fea::combine.
std::vector<float> amounts(const StressStudy& s);

// "holds" (2 and up), "close to the limit", "breaks" (under 1)
const char* verdict(float safety);
std::string factorText(float safety);        // "1.9", rounded down so 1.96 never reads as a safe 2.0; "100+"
// One line per support and load: "Force 1: 100 N, down, on 1 face"
std::string holdText(const StressStudy& s, int index);
std::string loadText(const StressStudy& s, int index);
// The name of load `index` as solved (the own weight comes after the others)
std::string solvedName(const StressStudy& s, int index);

struct Picture {
    int w = 0, h = 0;
    std::vector<unsigned char> rgb;
    std::vector<Vector2> marks;   // where the hot spots are in the picture, 0..1; x < 0 = not in view
};
struct Report {
    std::string part, body, date;
    Picture setup, setupBack, stress;                            // the first is seen from the weakest spot
    std::vector<std::pair<std::string, Picture>> sides;   // the stress from all round, with captions
    std::vector<std::pair<std::string, Picture>> cuts;    // ... and cut open
    Picture safety, layers, move, bent;                   // `layers` only when they count
    float   bend = 1;                                     // how much bigger the bent shape is drawn
    std::vector<Picture> spots;                           // close up, one per weakest spot
};
// How big a load may get before the safety factor is `target`: "96 N", "no limit", "nothing"
std::string mostText(const StressStudy& s, const fea::Result& r, int load, float target);
std::string layerText(int layers);  // "on its side (layers along X)"

// A4 pages: the answer first, then what holds and pushes, the part from all sides, cut open, the weakest
// spots close up, and how other materials and print directions would do. Pictures that are missing are left empty.
// Returns "" when fine, or what went wrong.
std::string reportPdf(const Report& r, const StressStudy& s, const fea::Result& res, std::string& pdf);

}  // namespace study
