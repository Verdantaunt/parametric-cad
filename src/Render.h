#pragma once
// RENDER workspace: the material library and scene choices (no drawing code here, so --check can test it).
// The GPU side (shaders, shadows, the picture itself) is in AppRender.cpp.
#include "raylib.h"
#include <string>

namespace rnd {

// How a material looks. Colours are sRGB like everywhere else in the program.
struct Material {
    const char* name;
    const char* group;      // "Plastic", "Metal", "Other": the library is sorted by it
    Color base;             // colour (ignored when useBodyColour is set and the body has a colour)
    bool  useBodyColour;    // plastics and paint take the body's own colour
    float metal;            // 0 = plastic/paint/wood, 1 = metal (reflections take the metal's colour)
    float rough;            // 0 = mirror, 1 = completely dull
    float coat;             // clear coat on top (car paint): a second, sharp reflection
    int   pattern;          // 0 none, 1 wood grain, 2 brushed lines, 3 3D print layer lines, 4 glass
};

constexpr int kMaterialCount = 16;
extern const Material kMaterials[kMaterialCount];

// The material a body gets when nothing was picked: glossy plastic in the body's colour.
constexpr int kDefaultMaterial = 0;
const Material& material(int index);   // out-of-range indices give the default
int  findMaterial(const std::string& name);  // -1 if unknown

// The colour the material really shows on a body with colour `body` (alpha 0 = no colour of its own).
Color shownColour(const Material& m, Color body, Color fallback);

// Environments: the light around the part. It lights the part and shows up in its reflections.
constexpr int kEnvCount = 4;
extern const char* const kEnvNames[kEnvCount];

// Picture sizes for "Render PNG"
constexpr int kSizeCount = 5;
extern const char* const kSizeNames[kSizeCount];
void sizeOf(int index, int viewW, int viewH, int& w, int& h);  // index 0 = like the view, twice as big

// Quality = how many passes are averaged (smoother shadows and edges, slower)
constexpr int kQualityCount = 3;
extern const char* const kQualityNames[kQualityCount];
int samplesFor(int quality);

}  // namespace rnd
