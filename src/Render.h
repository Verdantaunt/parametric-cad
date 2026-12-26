#pragma once
// RENDER workspace: the material library, the surroundings that light the part, and scene choices. No drawing code here,
// so --check can test it. The ray tracer is in RenderTrace.cpp, the workspace on the screen in AppRender.cpp.
#include "raylib.h"
#include <memory>
#include <string>
#include <vector>

namespace rnd {

enum Pattern {
    kPlain, kWood, kBrushed, kLayers, kGlass, kCarbon, kGrained, kPowder, kConcrete, kMarble, kFlakes, kHammered, kFabric, kGranite, kCast
};

// How a material looks. Colours are sRGB like everywhere else in the program.
struct Material {
    const char* name;
    const char* group;      // the library is sorted by it
    Color base;             // colour (ignored when useBodyColour is set and the body has a colour)
    bool  useBodyColour;    // plastics and paint take the body's own colour
    float metal;            // 0 = plastic/paint/wood, 1 = metal (reflections take the metal's colour)
    float rough;            // 0 = mirror, 1 = completely dull
    float coat;             // clear coat on top (car paint): a second, sharp reflection
    int   pattern;          // Pattern
    float scale = 1;        // size of the pattern in mm
    float bump = 1;         // how much it stands out
    Color second = {60, 45, 35, 255};  // the pattern's other colour
    float ior = 1.5f;       // how strongly glass bends light
    float glow = 0;         // gives light itself (LED, screen)
    float along = 0;        // -1..1: reflections drawn out along the brush lines
};

extern const std::vector<Material>& kMaterials;
extern const int kMaterialCount;

// The material a body gets when nothing was picked: glossy plastic in the body's colour.
constexpr int kDefaultMaterial = 0;
const Material& material(int index);   // out-of-range indices give the default
int  findMaterial(const std::string& name);  // -1 if unknown
const std::vector<std::string>& groups();    // of the library, in order
bool matches(const Material& m, const std::string& search);  // every word is in its name or group

// The colour the material really shows on a body with colour `body` (alpha 0 = no colour of its own).
Color shownColour(const Material& m, Color body, Color fallback);

// Surroundings: the light around the part. It lights the part and shows up in its reflections.
constexpr int kEnvCount = 12;
constexpr int kEnvFile = kEnvCount;  // the user's own .hdr picture
extern const char* const kEnvNames[kEnvCount + 1];

// What is behind the part
enum Back { kBackAround, kBackPlain, kBackColour, kBackNone };

struct Picture { int w = 0, h = 0; std::vector<Vector3> px; };  // linear light
// Everything about the light: a picture of all directions, seen from the middle. Row 0 is straight up, column w/2 is the way
// the key light comes from; turning the light turns the picture.
struct Around {
    Picture all;                     // with every lamp in it
    Picture rest;                    // without the key light, for the quick view that adds it by itself
    Vector3 keyLight{0, 0, 0};       // what the key light gives a surface that faces it, divided by pi
    float   keyHeight = 50;          // degrees over the floor
    float   keyTurn = 0;             // ... and round from the middle column
    float   keySize = 0.1f;          // its radius, radians
    Vector3 zenith, horizon, ground; // backdrop
    bool    seen = false;            // the picture itself is a backdrop (outdoors); studio lamps are kept out of sight
    float   exposure = 1;
};
std::shared_ptr<const Around> makeAround(int env, float lightHeight, float softness, const Picture* own = nullptr);
Vector3 lookUp(const Picture& p, Vector3 dir, float turnDeg);        // the light from a direction
Vector3 backdrop(const Around& a, Vector3 dir, float turnDeg, int back, Vector3 colour);  // over the horizon
Vector3 floorColour(const Around& a, Vector3 dir, int back, Vector3 colour);              // under it
// The same blurred for surfaces from smooth (level 0) to dull (level n-1), n pictures w wide; the last one is for matt colour.
std::vector<Picture> blurred(const Picture& p, int levels, int w);
Vector3 keyDirection(const Around& a, float turnDeg);                // towards the key light

bool readHdr(const std::string& bytes, Picture& out, std::string& error);  // Radiance .hdr
std::string writeHdr(const Picture& p);

// Picture sizes for "Render"
constexpr int kSizeCount = 10;
constexpr int kSizeOwn = kSizeCount - 1;
extern const char* const kSizeNames[kSizeCount];
void sizeOf(int index, int viewW, int viewH, int& w, int& h, int ownW = 1920, int ownH = 1080);  // index 0 = like the view, twice as big

// Quality = how many passes are averaged (smoother shadows and edges, slower)
constexpr int kQualityCount = 4;
extern const char* const kQualityNames[kQualityCount];
int   samplesFor(int quality);
float cleanFor(int quality);   // parts with less grain than this need no more passes

Vector3 linear(Color c);       // sRGB -> light

}  // namespace rnd
