#pragma once
// The step between a saved stress study (Document.h) and the maths (Stress.h): finds the picked faces
// on the part as it is now, turns loads into forces, puts it all into words, and writes the report
// (StressReport.cpp).
// No drawing or window code here, so --check can test it.

#include "Document.h"
#include "Stress.h"
#include "Studies.h"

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
std::string heatName(const StressStudy& s, int index);  // "Temperature 1", "Heater 1"
std::string shortNum(float v);               // the same without zeros at the end: "0.05", "0"
std::string num3(float v);                   // about 3 digits: "0.0123", "4.56", "245"

// The bodies that are tested, the first one first, and where their triangles are.
struct Body { int id = -1; std::string name; int material = 0; size_t first = 0, end = 0; };
using Bodies = std::vector<Body>;

// Load cases (StressStudy::cases): the same loads with other sizes. All answers are about the open one.
constexpr int kMostCases = 6;
StressStudy openCase(StressStudy s, int at);  // s with that case open
void addCase(StressStudy& s);                 // a copy of the open case, and opens it (the first time: two cases)
void removeCase(StressStudy& s, int at);
bool anyWeight(const StressStudy& s);         // own weight counts in at least one case
// How the part does in each case.
std::vector<fea::Tried> tryCases(const StressStudy& s, const fea::Result& r);
int  worstCase(const std::vector<fea::Tried>& tried);  // -1 = none

// The triangles of tris[first, end) that belong to each picked face; empty = the face is gone.
struct Found {
    std::vector<std::vector<std::vector<int>>> holds, loads, warm;  // [item][face] -> triangles
    bool lost = false;        // at least one face is gone
    std::string firstLost;    // ... in which item
    // With points among the faces: all triangles and then the small round places. Triangle numbers go into this.
    std::vector<Triangle3> all;
    std::vector<int> placeBody;  // ... and the body (its number in Bodies) that each of the ones at the end is on
    const std::vector<Triangle3>& from(const std::vector<Triangle3>& tris) const { return all.empty() ? tris : all; }
};
// Finds one face again after the part changed: looks along the face's own direction first, so a face
// that moved in or out is followed. Moves the remembered point onto it. -1 = gone.
int   findFace(const std::vector<Triangle3>& tris, size_t first, size_t end, StressFace& f);
Found findFaces(const std::vector<Triangle3>& tris, const Bodies& bodies, StressStudy& s);
Found findFaces(const std::vector<Triangle3>& tris, size_t first, size_t end, StressStudy& s);  // only one body

// The round place `wide` mm across round p on a face, cut out of the face's triangles.
std::vector<Triangle3> spotOn(const std::vector<Triangle3>& tris, const std::vector<int>& face, Vector3 p, Vector3 n, float wide);
// Moves a point typed in as numbers to the closest place on the face it is on. False if that face is gone.
bool putOnFace(const std::vector<Triangle3>& tris, size_t first, size_t end, StressFace& f, Vector3 to);

// All triangles of one item's faces, each once.
std::vector<int> allTris(const std::vector<std::vector<int>>& faces);
// Which way a force load points (unit length).
Vector3 forceDir(const std::vector<Triangle3>& tris, const std::vector<int>& face, const StressLoad& l);
// The middle of a face (by area).
Vector3 faceMiddle(const std::vector<Triangle3>& tris, const std::vector<int>& face);

// The way the layers are stacked for StressStudy::layers (zero = not counted)
Vector3 layerDir(int layers);

// Does anything in it lean, slide or hang in a screw? Then the loads can't be added up afterwards.
bool touching(const StressStudy& s);
int  meets(const StressStudy& s, int bodyA, int bodyB);           // 0 glued, 1 leans, 2 slides
void setMeet(StressStudy& s, int bodyA, int bodyB, int how);
// The screw through a round hole: which end its head is at, and what it is screwed into. "" when fine.
std::string findScrew(const std::vector<Triangle3>& tris, const Bodies& bodies, int body, const std::vector<int>& hole, const StressHold& h, fea::Screw& out);
float startTight(float radius);                                   // what a screw in such a hole is usually tightened with, N
std::string screwText(const fea::Result& r, int screw);           // "120 N, sideways 35 N"

// The whole study as something fea::solve can run (only the triangles of the bodies, one after the other).
fea::Setup makeSetup(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, const Bodies& bodies);
fea::Setup makeSetup(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, size_t first, size_t end);
// Drop test: down, as the part lies when it lands, and what that is called ("on its bottom").
Vector3 dropWay(const StressStudy& s, Vector3 weightMiddle);
std::string dropText(const StressStudy& s);
extern const std::vector<std::string> dropSides;
std::string metres(float mm);                                     // "1.5 m", "80 cm"
// Everything a heat study needs beside that; the same triangles.
fea::HeatSetup makeHeat(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, const Bodies& bodies);
fea::HeatSetup makeHeat(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, size_t first, size_t end);
// The part that is closest to going soft (its warmest place, and what it takes).
struct Softest { int part = 0; float highest = 0, soft = 0; };
Softest softest(const fea::Result& r, const fea::Heat& h);
// How one joint is loaded: "Arm - Base", "98 N, pulls apart with 45 N"
std::string jointName(const fea::Result& r, const fea::Joint& j);
std::string jointText(const fea::Joint& j);
const char* swayText(const fea::Mode& m);   // "up and down", "twists"
// How the answer stood up to smaller cubes, in one line. good: 2 yes, 1 so-so, 0 a sharp corner
std::string trustText(const fea::Trust& t, int& good);
// The load sizes in the units makeSetup uses, for fea::combine.
std::vector<float> amounts(const StressStudy& s);

// "holds" (2 and up), "close to the limit", "breaks" (under 1)
const char* verdict(float safety);
std::string factorText(float safety);        // "1.9", rounded down so 1.96 never reads as a safe 2.0; "100+"
// One line per support and load: "Force 1: 100 N, down, on 1 face"
std::string facesText(const std::vector<StressFace>& faces);  // "2 faces", "1 point", "1 face + 2 points"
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
    // the other studies (StressStudy::kind)
    const fea::Modes*   modes = nullptr;                  // vibration
    const fea::Buckles* buckles = nullptr;                // buckling
    const fea::Heat*    heat = nullptr;                   // heat
    const fea::Drop*    drop = nullptr;                   // drop test
    std::vector<Picture> shapes;                          // how it moves, one per way of shaking or buckling
    Picture warm;                                         // the temperatures ...
    std::vector<std::pair<std::string, Picture>> warmSides;  // ... from all round and cut open, with captions
    std::vector<float> warmest;                           // the highest temperature in each of fea::materials(), or empty
};
const char* reportName(int kind);  // "stress", "vibration"
// How big a load may get before the safety factor is `target`: "96 N", "no limit", "nothing"
std::string mostText(const StressStudy& s, const fea::Result& r, int load, float target);
std::string layerText(int layers);  // "on its side (layers along X)"

// A4 pages: the answer first, then what holds and pushes, the part from all sides, cut open, the weakest
// spots close up, and how other materials and print directions would do. Pictures that are missing are left empty.
// The vibration, buckling and heat studies have pages of their own; the lighter shape has no report.
// Returns "" when fine, or what went wrong. (StressReport.cpp)
std::string reportPdf(const Report& r, const StressStudy& s, const fea::Result& res, std::string& pdf);

}  // namespace study
