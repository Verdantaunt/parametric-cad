#include "Render.h"

#include "raymath.h"  // also + - * for vectors

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <thread>

namespace rnd {

namespace {
// Metal colours are the measured reflectance of the real metals (sRGB), roughly.
// A design keeps the NAME of a material, so names stay as they are; new ones can go anywhere after the first.
const std::vector<Material> kList = {
    // name                      group       colour                 body   metal rough  coat  pattern   scale  bump  second
    {"Plastic, glossy",         "Plastic",  {200, 204, 210, 255},  true,  0.0f, 0.24f, 0.0f, kPlain},
    {"Plastic, satin",          "Plastic",  {200, 204, 210, 255},  true,  0.0f, 0.42f, 0.0f, kPlain},
    {"Plastic, matte",          "Plastic",  {200, 204, 210, 255},  true,  0.0f, 0.62f, 0.0f, kPlain},
    {"Plastic, grained",        "Plastic",  {58, 60, 64, 255},     true,  0.0f, 0.46f, 0.0f, kGrained, 0.7f, 0.8f},
    {"Plastic, clear",          "Plastic",  {236, 242, 246, 255},  true,  0.0f, 0.04f, 0.0f, kGlass,   1, 1, {60, 45, 35, 255}, 1.49f},
    {"Plastic, milky",          "Plastic",  {238, 242, 244, 255},  true,  0.0f, 0.42f, 0.0f, kGlass,   1, 1, {60, 45, 35, 255}, 1.49f},
    {"Rubber",                  "Plastic",  {38, 38, 40, 255},     false, 0.0f, 0.88f, 0.0f, kPlain},
    {"Silicone",                "Plastic",  {190, 196, 204, 255},  true,  0.0f, 0.55f, 0.0f, kPowder,  0.4f, 0.15f},
    {"PLA print (layers)",      "3D print", {230, 110, 40, 255},   true,  0.0f, 0.38f, 0.0f, kLayers,  0.2f, 1.0f},
    {"PLA silk print",          "3D print", {206, 160, 74, 255},   true,  0.55f, 0.30f, 0.0f, kLayers, 0.2f, 0.9f},
    {"PETG print",              "3D print", {60, 120, 190, 255},   true,  0.0f, 0.16f, 0.4f, kLayers,  0.2f, 0.8f},
    {"Print, coarse layers",    "3D print", {90, 160, 90, 255},    true,  0.0f, 0.42f, 0.0f, kLayers,  0.4f, 1.0f},
    {"Resin print",             "3D print", {120, 126, 134, 255},  true,  0.0f, 0.33f, 0.0f, kLayers,  0.05f, 0.3f},
    {"Nylon, sintered",         "3D print", {214, 212, 206, 255},  true,  0.0f, 0.85f, 0.0f, kPowder,  0.25f, 0.7f},
    {"Car paint",               "Paint",    {180, 20, 30, 255},    true,  0.0f, 0.40f, 1.0f, kPlain},
    {"Car paint, metallic",     "Paint",    {34, 74, 150, 255},    true,  0.75f, 0.42f, 1.0f, kFlakes, 0.12f, 0.35f},
    {"Paint, matte",            "Paint",    {90, 104, 92, 255},    true,  0.0f, 0.75f, 0.0f, kPlain},
    {"Powder coat",             "Paint",    {44, 46, 50, 255},     true,  0.0f, 0.38f, 0.0f, kPowder,  0.7f, 0.6f},
    {"Powder coat, rough",      "Paint",    {40, 42, 46, 255},     true,  0.0f, 0.60f, 0.0f, kGrained, 0.45f, 1.0f},
    {"Hammer paint",            "Paint",    {96, 112, 124, 255},   true,  0.45f, 0.30f, 0.5f, kHammered, 3.0f, 0.35f},
    {"Aluminium, brushed",      "Metal",    {232, 234, 236, 255},  false, 1.0f, 0.34f, 0.0f, kBrushed, 1, 1, {60, 45, 35, 255}, 1.5f, 0, 0.75f},
    {"Aluminium, polished",     "Metal",    {236, 238, 240, 255},  false, 1.0f, 0.08f, 0.0f, kPlain},
    {"Aluminium, blasted",      "Metal",    {214, 216, 219, 255},  false, 1.0f, 0.52f, 0.0f, kPowder,  0.2f, 0.4f},
    {"Aluminium, cast",         "Metal",    {198, 200, 203, 255},  false, 1.0f, 0.48f, 0.0f, kCast,    1.1f, 0.6f},
    {"Aluminium, anodised",     "Metal",    {60, 110, 190, 255},   true,  1.0f, 0.30f, 0.0f, kPlain},
    {"Aluminium, black",        "Metal",    {40, 41, 44, 255},     false, 0.9f, 0.40f, 0.0f, kPlain},
    {"Steel",                   "Metal",    {196, 197, 198, 255},  false, 1.0f, 0.24f, 0.0f, kPlain},
    {"Stainless, brushed",      "Metal",    {204, 203, 200, 255},  false, 1.0f, 0.30f, 0.0f, kBrushed, 1.4f, 1, {60, 45, 35, 255}, 1.5f, 0, 0.85f},
    {"Steel, black oxide",      "Metal",    {52, 52, 56, 255},     false, 0.8f, 0.34f, 0.0f, kPlain},
    {"Steel, galvanised",       "Metal",    {186, 191, 196, 255},  false, 1.0f, 0.42f, 0.0f, kGranite, 6.0f, 1, {150, 156, 164, 255}},
    {"Iron, cast",              "Metal",    {92, 92, 95, 255},     false, 0.85f, 0.58f, 0.0f, kCast,   1.4f, 1.0f},
    {"Titanium",                "Metal",    {182, 176, 170, 255},  false, 1.0f, 0.32f, 0.0f, kPlain},
    {"Chrome",                  "Metal",    {226, 228, 230, 255},  false, 1.0f, 0.03f, 0.0f, kPlain},
    {"Chrome, satin",           "Metal",    {216, 218, 221, 255},  false, 1.0f, 0.27f, 0.0f, kPlain},
    {"Gold",                    "Metal",    {240, 180, 76, 255},   false, 1.0f, 0.14f, 0.0f, kPlain},
    {"Copper",                  "Metal",    {238, 150, 112, 255},  false, 1.0f, 0.20f, 0.0f, kPlain},
    {"Copper, hammered",        "Metal",    {232, 142, 104, 255},  false, 1.0f, 0.20f, 0.0f, kHammered, 6.0f, 0.4f},
    {"Brass",                   "Metal",    {226, 186, 104, 255},  false, 1.0f, 0.22f, 0.0f, kPlain},
    {"Brass, brushed",          "Metal",    {222, 182, 102, 255},  false, 1.0f, 0.32f, 0.0f, kBrushed, 1.2f, 1, {60, 45, 35, 255}, 1.5f, 0, 0.75f},
    {"Bronze",                  "Metal",    {176, 124, 78, 255},   false, 1.0f, 0.34f, 0.0f, kPlain},
    {"Carbon fibre",            "Composite", {46, 48, 52, 255},    false, 0.35f, 0.36f, 1.0f, kCarbon, 2.0f, 0.8f},
    {"Carbon fibre, matte",     "Composite", {50, 52, 56, 255},    false, 0.30f, 0.46f, 0.0f, kCarbon, 2.0f, 0.8f},
    {"Circuit board",           "Composite", {18, 92, 52, 255},    false, 0.0f, 0.30f, 0.5f, kFabric, 0.5f, 0.12f, {14, 78, 44, 255}},
    {"Wood, oak",               "Wood",     {202, 158, 106, 255},  false, 0.0f, 0.55f, 0.0f, kWood,    1, 1, {128, 84, 48, 255}},
    {"Wood, pine",              "Wood",     {226, 190, 138, 255},  false, 0.0f, 0.55f, 0.0f, kWood,    1.3f, 1, {186, 128, 70, 255}},
    {"Wood, birch",             "Wood",     {228, 204, 168, 255},  false, 0.0f, 0.50f, 0.0f, kWood,    1.1f, 1, {204, 172, 128, 255}},
    {"Wood, walnut",            "Wood",     {116, 78, 52, 255},    false, 0.0f, 0.48f, 0.0f, kWood,    1, 1, {58, 36, 24, 255}},
    {"Wood, walnut lacquered",  "Wood",     {112, 70, 44, 255},    false, 0.0f, 0.50f, 0.9f, kWood,    1, 1, {52, 30, 20, 255}},
    {"Wood, black stained",     "Wood",     {52, 48, 46, 255},     false, 0.0f, 0.55f, 0.0f, kWood,    1, 1, {24, 22, 21, 255}},
    {"Cork",                    "Wood",     {196, 150, 102, 255},  false, 0.0f, 0.85f, 0.0f, kGranite, 2.4f, 1, {126, 84, 52, 255}},
    {"Glass",                   "Glass",    {240, 248, 246, 255},  false, 0.0f, 0.01f, 0.0f, kGlass,   1, 1, {60, 45, 35, 255}, 1.52f},
    {"Glass, smoked",           "Glass",    {96, 98, 102, 255},    false, 0.0f, 0.01f, 0.0f, kGlass,   1, 1, {60, 45, 35, 255}, 1.52f},
    {"Glass, frosted",          "Glass",    {236, 244, 244, 255},  false, 0.0f, 0.50f, 0.0f, kGlass,   1, 1, {60, 45, 35, 255}, 1.52f},
    {"Glass, coloured",         "Glass",    {70, 170, 140, 255},   true,  0.0f, 0.01f, 0.0f, kGlass,   1, 1, {60, 45, 35, 255}, 1.52f},
    {"Ceramic, white",          "Stone",    {236, 234, 228, 255},  false, 0.0f, 0.30f, 0.8f, kPlain},
    {"Ceramic, glazed",         "Stone",    {46, 92, 108, 255},    true,  0.0f, 0.35f, 1.0f, kPlain},
    {"Clay",                    "Stone",    {186, 108, 78, 255},   false, 0.0f, 0.85f, 0.0f, kCast,    1.6f, 0.4f},
    {"Concrete",                "Stone",    {176, 174, 168, 255},  false, 0.0f, 0.85f, 0.0f, kConcrete, 1.6f, 0.5f, {118, 116, 112, 255}},
    {"Marble, white",           "Stone",    {236, 234, 230, 255},  false, 0.0f, 0.12f, 0.0f, kMarble,  14.0f, 1, {112, 116, 124, 255}},
    {"Marble, black",           "Stone",    {26, 26, 30, 255},     false, 0.0f, 0.10f, 0.0f, kMarble,  14.0f, 1, {206, 200, 188, 255}},
    {"Granite",                 "Stone",    {168, 162, 158, 255},  false, 0.0f, 0.18f, 0.0f, kGranite, 1.6f, 1, {40, 40, 44, 255}},
    {"Leather, brown",          "Fabric",   {112, 66, 40, 255},    false, 0.0f, 0.50f, 0.0f, kGrained, 1.5f, 1.0f},
    {"Leather, black",          "Fabric",   {34, 33, 34, 255},     false, 0.0f, 0.46f, 0.0f, kGrained, 1.5f, 1.0f},
    {"Fabric",                  "Fabric",   {96, 110, 134, 255},   true,  0.0f, 0.95f, 0.0f, kFabric,  0.8f, 1.0f, {60, 68, 84, 255}},
    {"Canvas",                  "Fabric",   {206, 194, 168, 255},  false, 0.0f, 0.95f, 0.0f, kFabric,  0.9f, 1.0f, {164, 150, 122, 255}},
    {"LED, white",              "Light",    {255, 250, 240, 255},  false, 0.0f, 0.50f, 0.0f, kPlain,   1, 1, {60, 45, 35, 255}, 1.5f, 6.0f},
    {"LED, coloured",           "Light",    {60, 170, 255, 255},   true,  0.0f, 0.50f, 0.0f, kPlain,   1, 1, {60, 45, 35, 255}, 1.5f, 5.0f},
    {"Screen, dim glow",        "Light",    {150, 200, 230, 255},  true,  0.0f, 0.12f, 0.0f, kPlain,   1, 1, {60, 45, 35, 255}, 1.5f, 1.2f},
};
}  // namespace

const std::vector<Material>& kMaterials = kList;
const int kMaterialCount = (int)kList.size();

const Material& material(int index) {
    if (index < 0 || index >= kMaterialCount) index = kDefaultMaterial;
    return kList[index];
}

int findMaterial(const std::string& name) {
    for (int i = 0; i < kMaterialCount; i++)
        if (name == kList[i].name) return i;
    return -1;
}

const std::vector<std::string>& groups() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> g;
        for (const Material& m : kList)
            if (std::find(g.begin(), g.end(), m.group) == g.end()) g.push_back(m.group);
        return g;
    }();
    return names;
}

bool matches(const Material& m, const std::string& search) {
    auto lower = [](std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; };
    const std::string all = lower(std::string(m.name) + " " + m.group);
    std::istringstream words(lower(search));
    for (std::string w; words >> w;)
        if (all.find(w) == std::string::npos) return false;
    return true;
}

Color shownColour(const Material& m, Color body, Color fallback) {
    if (!m.useBodyColour) return m.base;
    if (body.a) return body;
    // no colour of its own: plastics keep the part's normal grey, colour-only materials their own colour
    return m.pattern == 0 && m.coat == 0 && m.metal == 0 && m.glow == 0 && !std::strcmp(m.group, "Plastic") ? fallback : m.base;
}

Vector3 linear(Color c) {
    auto f = [](unsigned char v) { return std::pow(v / 255.0f, 2.2f); };
    return {f(c.r), f(c.g), f(c.b)};
}

// ---------------------------------------------------------------------------
// Surroundings
// ---------------------------------------------------------------------------
const char* const kEnvNames[kEnvCount + 1] = {"Studio", "Outdoor", "Dark studio", "White", "Photo tent", "Strip lights", "Warm light", "Cool light",
                                              "Sunset", "Overcast", "Room with windows", "Neon", "Own HDR picture"};

namespace {

Vector3 mix(Vector3 a, Vector3 b, float t) { return a + (b - a) * t; }
float   dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float   smooth(float a, float b, float v) { const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f); return t * t * (3 - 2 * t); }
float   lum(Vector3 c) { return c.x * 0.2126f + c.y * 0.7152f + c.z * 0.0722f; }

// A lamp with a soft edge. turn: round from the key light, height: over the floor (degrees); w, h: half its size, radians.
struct Lamp { float turn, height, w, h; Vector3 light; bool round = false; };

struct Setup {
    Vector3 zenith, horizon, ground;
    Vector3 key;            // what the key light gives a surface facing it / pi
    float   keyLeast, keyMost;  // its radius for softness 0 and 1
    float   exposure;
    std::vector<Lamp> lamps;
    bool    seen = false;
    int     sky = 0;        // 1 clouds, 2 low sun, 3 overcast, 4 a room, 5 city at night
};

Setup setupOf(int env) {
    switch (env) {
    case 1: return {{0.176f, 0.363f, 0.814f}, {0.858f, 0.946f, 1.08f}, {0.374f, 0.363f, 0.33f}, {2.7f, 2.45f, 2.1f}, 0.01f, 0.10f, 0.62f, {}, true, 1};
    case 2: return {{0.025f, 0.025f, 0.03f}, {0.012f, 0.012f, 0.014f}, {0.020f, 0.020f, 0.022f}, {0.85f, 0.83f, 0.80f}, 0.03f, 0.42f, 1.1f,
                    {{150, 25, 0.10f, 0.75f, {9, 9.2f, 9.6f}}, {215, 22, 0.07f, 0.7f, {6, 6.2f, 6.6f}}, {0, 90, 0.5f, 0.5f, {0.4f, 0.4f, 0.42f}}}};
    case 3: return {{1.28f, 1.28f, 1.28f}, {1.26f, 1.26f, 1.26f}, {1.26f, 1.26f, 1.26f}, {1.0f, 0.98f, 0.95f}, 0.05f, 0.9f, 0.82f,
                    {{180, 35, 0.6f, 0.5f, {1.4f, 1.4f, 1.4f}}}};
    case 4: return {{1.15f, 1.15f, 1.17f}, {0.954f, 0.954f, 0.969f}, {1.08f, 1.08f, 1.08f}, {0.9f, 0.9f, 0.9f}, 0.10f, 0.7f, 0.62f,
                    {{0, 90, 0.75f, 0.75f, {2.6f, 2.6f, 2.6f}}, {-95, 20, 0.5f, 0.6f, {2.2f, 2.2f, 2.25f}}, {95, 20, 0.5f, 0.6f, {2.2f, 2.2f, 2.25f}}, {180, 5, 0.02f, 0.9f, {0.02f, 0.02f, 0.02f}}}};
    case 5: return {{0.111f, 0.111f, 0.122f}, {0.222f, 0.222f, 0.244f}, {0.2f, 0.2f, 0.211f}, {1.1f, 1.08f, 1.05f}, 0.02f, 0.25f, 0.47f,
                    {{70, 35, 0.045f, 0.95f, {26, 26, 27}}, {115, 40, 0.045f, 0.95f, {26, 26, 27}}, {200, 30, 0.06f, 0.95f, {17, 17, 18}}, {280, 60, 0.9f, 0.05f, {20, 20, 20.5f}}, {0, 90, 0.35f, 0.05f, {16, 16, 16}}}};
    case 6: return {{0.765f, 0.676f, 0.559f}, {0.676f, 0.559f, 0.441f}, {0.647f, 0.544f, 0.441f}, {2.2f, 1.75f, 1.2f}, 0.03f, 0.42f, 0.63f,
                    {{0, 90, 0.5f, 0.5f, {1.3f, 1.05f, 0.75f}}, {160, 22, 0.45f, 0.4f, {0.9f, 0.85f, 0.85f}}, {245, 45, 0.12f, 0.45f, {6.0f, 4.0f, 2.2f}}}};
    case 7: return {{0.618f, 0.735f, 0.912f}, {0.441f, 0.544f, 0.691f}, {0.471f, 0.559f, 0.691f}, {1.6f, 1.85f, 2.2f}, 0.03f, 0.42f, 0.65f,
                    {{0, 90, 0.5f, 0.5f, {0.9f, 1.15f, 1.5f}}, {160, 22, 0.45f, 0.4f, {0.75f, 0.9f, 1.15f}}, {245, 45, 0.12f, 0.45f, {2.6f, 4.2f, 6.4f}}}};
    case 8: return {{0.108f, 0.173f, 0.389f}, {1.03f, 0.54f, 0.259f}, {0.238f, 0.184f, 0.162f}, {2.6f, 1.35f, 0.55f}, 0.012f, 0.12f, 0.88f, {}, true, 2};
    case 9: return {{0.88f, 0.92f, 0.98f}, {0.70f, 0.74f, 0.80f}, {0.36f, 0.37f, 0.38f}, {0.35f, 0.35f, 0.36f}, 0.3f, 1.0f, 0.92f, {}, true, 3};
    case 10: return {{0.391f, 0.368f, 0.345f}, {0.345f, 0.322f, 0.299f}, {0.23f, 0.184f, 0.149f}, {1.0f, 0.98f, 0.92f}, 0.03f, 0.4f, 0.85f,
                     {{-24, 24, 0.17f, 0.34f, {8.0f, 8.8f, 10}}, {24, 24, 0.17f, 0.34f, {8.0f, 8.8f, 10}}, {72, 24, 0.17f, 0.34f, {6.0f, 6.8f, 8}}, {180, 62, 0.16f, 0.16f, {7, 5.4f, 3.6f}, true}}, true, 4};
    case 11: return {{0.012f, 0.010f, 0.03f}, {0.05f, 0.02f, 0.08f}, {0.022f, 0.016f, 0.035f}, {0.35f, 0.34f, 0.42f}, 0.05f, 0.5f, 1.25f,
                     {{95, 22, 0.10f, 0.85f, {17, 1.2f, 8.5f}}, {-100, 24, 0.10f, 0.85f, {0.8f, 7.5f, 18}}, {180, 40, 0.8f, 0.05f, {8, 2, 15}}, {20, 12, 0.5f, 0.03f, {1, 11, 13}}}, false, 5};
    default: return {{0.833f, 0.85f, 0.883f}, {0.55f, 0.55f, 0.567f}, {0.6f, 0.6f, 0.617f}, {2.3f, 2.2f, 2.08f}, 0.03f, 0.44f, 0.54f,
                     {{0, 90, 0.55f, 0.42f, {1.5f, 1.5f, 1.5f}}, {158, 24, 0.42f, 0.42f, {1.05f, 1.12f, 1.22f}}, {250, 42, 0.14f, 0.55f, {4.6f, 4.6f, 4.7f}}, {78, 18, 0.05f, 0.7f, {3.2f, 3.2f, 3.3f}}}};
    }
}

Vector3 direction(float turnDeg, float heightDeg) {
    const float t = turnDeg * DEG2RAD, h = heightDeg * DEG2RAD;
    return {std::cos(h) * std::sin(t), std::sin(h), std::cos(h) * std::cos(t)};
}

// Smooth random heights for clouds and the like
float hash3(int x, int y, int z) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffffff) / 16777215.0f;
}
float noise(Vector3 p) {
    const int x = (int)std::floor(p.x), y = (int)std::floor(p.y), z = (int)std::floor(p.z);
    const float fx = smooth(0, 1, p.x - x), fy = smooth(0, 1, p.y - y), fz = smooth(0, 1, p.z - z);
    auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
    auto row = [&](int j, int k) { return lerp(hash3(x, y + j, z + k), hash3(x + 1, y + j, z + k), fx); };
    return lerp(lerp(row(0, 0), row(1, 0), fy), lerp(row(0, 1), row(1, 1), fy), fz);
}
float clouds(Vector3 p) {
    float v = 0, a = 0.5f;
    for (int k = 0; k < 5; k++) { v += a * noise(p); p = p * 2.07f + Vector3{3.1f, 1.7f, 5.3f}; a *= 0.5f; }
    return v;
}

// The sky, room or city without lamps, in the direction d (the key light's side is z)
Vector3 plainSky(const Setup& s, Vector3 d) {
    if (d.y <= 0) return mix(s.horizon, s.ground, smooth(0.0f, 0.3f, -d.y));
    Vector3 c = mix(s.horizon, s.zenith, smooth(0.0f, 0.9f, d.y));
    if (s.sky == 1 || s.sky == 2 || s.sky == 3) {
        const Vector3 on = {d.x / (d.y + 0.12f) * 1.3f, 2, d.z / (d.y + 0.12f) * 1.3f};
        const float f = clouds(on);
        if (s.sky == 3) return c * (0.72f + 0.55f * f);
        const float cover = smooth(0.50f, 0.74f, f) * smooth(0.02f, 0.2f, d.y);
        const Vector3 lit = s.sky == 1 ? Vector3{1.25f, 1.26f, 1.28f} : mix({1.5f, 0.62f, 0.34f}, {0.42f, 0.28f, 0.36f}, smooth(0.05f, 0.55f, d.y));
        const Vector3 shade = s.sky == 1 ? Vector3{0.72f, 0.76f, 0.84f} : Vector3{0.30f, 0.20f, 0.26f};
        c = mix(c, mix(lit, shade, smooth(0.62f, 0.95f, f)), cover * 0.85f);
        if (s.sky == 2) c = c + Vector3{1.5f, 0.55f, 0.14f} * (std::pow(std::max(0.0f, d.z / std::sqrt(d.x * d.x + d.z * d.z + 1e-6f)), 6.0f) * std::exp(-d.y * 7));
    } else if (s.sky == 4) {  // a room: walls, a darker line where the ceiling starts
        const float top = std::max(std::fabs(d.x), std::fabs(d.z)) * 0.9f;
        if (d.y > top) c = s.zenith * 1.35f;
        else c = s.horizon * (0.8f + 0.4f * d.y / top) * (std::fabs(d.x) > std::fabs(d.z) ? 1.0f : 0.82f);
    }
    return c;
}

float lampShape(const Lamp& l, Vector3 d) {
    const Vector3 c = direction(l.turn, l.height);
    const float along = dot(d, c);
    if (along <= 0.02f) return 0;
    const float t = l.turn * DEG2RAD;
    const Vector3 side = {std::cos(t), 0, -std::sin(t)};
    const Vector3 up = {c.y * side.z - c.z * side.y, c.z * side.x - c.x * side.z, c.x * side.y - c.y * side.x};
    const float x = std::fabs(dot(d, side)) / along / std::tan(std::min(l.w, 1.4f)), y = std::fabs(dot(d, up)) / along / std::tan(std::min(l.h, 1.4f));
    if (l.round) return 1 - smooth(0.85f, 1.1f, std::sqrt(x * x + y * y));
    const float soft = 0.16f;
    return (1 - smooth(1 - soft, 1 + soft * 0.4f, x)) * (1 - smooth(1 - soft, 1 + soft * 0.4f, y)) * (1 - 0.25f * (x * x + y * y) * 0.5f);
}

Vector3 dirOf(int x, int y, int w, int h) {
    const float turn = ((x + 0.5f) / w - 0.5f) * 2 * PI, down = (y + 0.5f) / h * PI;
    return {std::sin(down) * std::sin(turn), std::cos(down), std::sin(down) * std::cos(turn)};
}
float pixelSize(int y, int w, int h) { return std::sin((y + 0.5f) / h * PI) * (PI / h) * (2 * PI / w); }  // steradians

template <class F> void rows(int h, F f) {  // f(y) for every row, on several threads
    const int n = std::clamp((int)std::thread::hardware_concurrency(), 1, 8);
    std::vector<std::thread> pool;
    for (int k = 0; k < n; k++) pool.emplace_back([=] { for (int y = k; y < h; y += n) f(y); });
    for (std::thread& t : pool) t.join();
}

}  // namespace

std::shared_ptr<const Around> makeAround(int env, float lightHeight, float softness, const Picture* own) {
    auto out = std::make_shared<Around>();
    Around& a = *out;
    if (env == kEnvFile && own && own->w > 1 && own->h > 1) {
        // The brightest spot of the picture is the key light: found in a small copy, then everything round it that is nearly as bright.
        a.all = a.rest = *own;
        a.seen = true;
        const Picture& p = *own;
        Vector3 sum{0, 0, 0}, low{0, 0, 0}, high{0, 0, 0};
        float area = 0, lowN = 0, highN = 0, best = 0;
        int bx = 0, by = 0;
        for (int y = 0; y < p.h; y++)
            for (int x = 0; x < p.w; x++) {
                const Vector3 c = p.px[(size_t)y * p.w + x];
                const float s = pixelSize(y, p.w, p.h), at = (y + 0.5f) / p.h;
                sum = sum + c * s;
                area += s;
                if (at > 0.5f && at < 0.56f) { low = low + c * s; lowN += s; }
                if (at > 0.6f) { high = high + c * s; highN += s; }
                if (lum(c) > best) { best = lum(c); bx = x; by = y; }
            }
        const float mean = lum(sum) / area;
        const Vector3 to = dirOf(bx, by, p.w, p.h);
        Vector3 key{0, 0, 0};
        float size = 0;
        for (int y = 0; y < p.h; y++) {
            for (int x = 0; x < p.w; x++) {
                Vector3& c = a.rest.px[(size_t)y * p.w + x];
                if (lum(c) < std::max(best * 0.2f, mean * 6)) continue;
                if (dot(dirOf(x, y, p.w, p.h), to) < 0.94f) continue;
                const float s = pixelSize(y, p.w, p.h), keep = mean * 2 / lum(c);
                key = key + c * (s * (1 - keep) / PI);
                size += s;
                c = c * keep;
            }
        }
        a.keyLight = key;
        a.keyTurn = std::atan2(to.x, to.z) * RAD2DEG;
        a.keyHeight = std::asin(to.y) * RAD2DEG;
        a.keySize = std::max(0.01f, std::sqrt(size / PI));
        a.horizon = low * (1 / std::max(lowN, 1e-6f));
        a.ground = high * (1 / std::max(highN, 1e-6f));
        a.zenith = a.horizon;
        a.exposure = std::clamp(0.55f / std::max(mean, 1e-5f), 0.01f, 100.0f);
        return out;
    }
    const Setup s = setupOf(env);
    a.zenith = s.zenith; a.horizon = s.horizon; a.ground = s.ground;
    a.seen = s.seen;
    a.exposure = s.exposure;
    a.keyLight = s.key;
    a.keyHeight = std::clamp(lightHeight, 3.0f, 89.0f);
    a.keySize = s.keyLeast + (s.keyMost - s.keyLeast) * std::clamp(softness, 0.0f, 1.0f);
    Picture& p = a.rest;
    p.w = 1024; p.h = 512;
    p.px.resize((size_t)p.w * p.h);
    const Vector3 key = direction(0, a.keyHeight);
    std::vector<float> spot(p.px.size(), 0.0f);
    rows(p.h, [&](int y) {
        for (int x = 0; x < p.w; x++) {
            const Vector3 d = dirOf(x, y, p.w, p.h);
            Vector3 c = plainSky(s, d);
            for (const Lamp& l : s.lamps)
                if (const float k = lampShape(l, d); k > 0) c = mix(c, l.light, k);
            p.px[(size_t)y * p.w + x] = c;
            const float off = std::acos(std::clamp(dot(d, key), -1.0f, 1.0f));
            spot[(size_t)y * p.w + x] = 1 - smooth(a.keySize * 0.85f - 0.002f, a.keySize * 1.1f + 0.006f, off);
        }
    });
    // the key light gives the same whatever its size
    float all = 0;
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++) all += spot[(size_t)y * p.w + x] * pixelSize(y, p.w, p.h);
    a.all = p;
    for (size_t i = 0; i < p.px.size(); i++)
        if (spot[i] > 0) a.all.px[i] = p.px[i] + s.key * (spot[i] * PI / std::max(all, 1e-6f));
    return out;
}

Vector3 keyDirection(const Around& a, float turnDeg) { return direction(turnDeg + a.keyTurn, a.keyHeight); }

Vector3 lookUp(const Picture& p, Vector3 d, float turnDeg) {
    float u = (std::atan2(d.x, d.z) - turnDeg * DEG2RAD) / (2 * PI) + 0.5f;
    u -= std::floor(u);
    const float v = std::acos(std::clamp(d.y, -1.0f, 1.0f)) / PI;
    const float x = u * p.w - 0.5f, y = std::clamp(v * p.h - 0.5f, 0.0f, p.h - 1.0f);
    const int xi = (int)std::floor(x), y0 = (int)y, y1 = std::min(y0 + 1, p.h - 1);
    const int x0 = (xi + p.w) % p.w, x1 = (xi + 1) % p.w;
    const float fx = x - xi, fy = y - y0;
    const Vector3* r0 = &p.px[(size_t)y0 * p.w]; const Vector3* r1 = &p.px[(size_t)y1 * p.w];
    return mix(mix(r0[x0], r0[x1], fx), mix(r1[x0], r1[x1], fx), fy);
}

Vector3 backdrop(const Around& a, Vector3 d, float turnDeg, int back, Vector3 colour) {
    if (back == kBackColour) return colour;
    if (back == kBackAround && a.seen) return lookUp(a.all, d, turnDeg);
    const float far = back == kBackPlain ? 0.5f : 1.0f;
    return mix(a.horizon, a.zenith, far * smooth(0.0f, back == kBackPlain ? 1.0f : 0.9f, std::max(d.y, 0.0f)));
}

Vector3 floorColour(const Around& a, Vector3 d, int back, Vector3 colour) {
    if (back == kBackColour) return colour;
    return mix(a.horizon, a.ground, smooth(0.0f, 0.3f, -d.y));
}

std::vector<Picture> blurred(const Picture& p, int levels, int w) {
    // a small copy first: every pixel of the result looks at all of it
    Picture small;
    small.w = 64; small.h = 32;
    small.px.assign(64 * 32, {0, 0, 0});
    std::vector<float> weight(64 * 32, 0.0f);
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++) {
            const int k = (int)((int64_t)y * small.h / p.h) * small.w + (int)((int64_t)x * small.w / p.w);
            const float s = pixelSize(y, p.w, p.h);
            small.px[k] = small.px[k] + p.px[(size_t)y * p.w + x] * s;
            weight[k] += s;
        }
    std::vector<Vector3> dirs(small.px.size());
    for (int y = 0; y < small.h; y++)
        for (int x = 0; x < small.w; x++) {
            const int k = y * small.w + x;
            small.px[k] = small.px[k] * (1 / std::max(weight[k], 1e-9f));
            dirs[k] = dirOf(x, y, small.w, small.h);
        }
    std::vector<Picture> out(levels);
    for (int l = 0; l < levels; l++) {
        Picture& o = out[l];
        o.w = w; o.h = w / 2;
        o.px.resize((size_t)o.w * o.h);
        if (l == 0) {  // sharp: just smaller
            rows(o.h, [&](int y) {
                for (int x = 0; x < o.w; x++) {
                    Vector3 c{0, 0, 0};
                    int n = 0;
                    const int x0 = (int)((int64_t)x * p.w / o.w), x1 = std::max(x0 + 1, (int)((int64_t)(x + 1) * p.w / o.w));
                    const int y0 = (int)((int64_t)y * p.h / o.h), y1 = std::max(y0 + 1, (int)((int64_t)(y + 1) * p.h / o.h));
                    for (int j = y0; j < y1; j++)
                        for (int i = x0; i < x1; i++) { c = c + p.px[(size_t)j * p.w + i]; n++; }
                    o.px[(size_t)y * o.w + x] = c * (1.0f / n);
                }
            });
            continue;
        }
        const bool matt = l == levels - 1;
        const float r = (float)l / (levels - 2), a = std::max(0.02f, r * r * r * r);  // roughness -> width of the blur
        rows(o.h, [&, matt, a](int y) {
            for (int x = 0; x < o.w; x++) {
                const Vector3 d = dirOf(x, y, o.w, o.h);
                Vector3 c{0, 0, 0};
                float sum = 0;
                for (int j = 0; j < small.h; j++) {
                    const float s = pixelSize(j, small.w, small.h);
                    for (int i = 0; i < small.w; i++) {
                        const int k = j * small.w + i;
                        const float nl = dot(d, dirs[k]);
                        if (nl <= 0) continue;
                        float f = nl;
                        if (!matt) {  // the GGX shape for a surface seen straight on, half way between
                            const float nh2 = (1 + nl) / 2, q = nh2 * (a - 1) + 1;
                            f *= a / (q * q);
                        }
                        c = c + small.px[k] * (f * s);
                        sum += f * s;
                    }
                }
                o.px[(size_t)y * o.w + x] = c * (1 / std::max(sum, 1e-9f));
            }
        });
    }
    return out;
}

// ---------------------------------------------------------------------------
// Radiance .hdr: a line of text or more, the size, then rows of red, green, blue and a shared exponent
// ---------------------------------------------------------------------------
bool readHdr(const std::string& b, Picture& out, std::string& error) {
    error = "That is not a Radiance .hdr picture";
    if (b.rfind("#?", 0) != 0) return false;
    size_t at = 0;
    int w = 0, h = 0;
    while (at < b.size()) {
        const size_t end = b.find('\n', at);
        if (end == std::string::npos) return false;
        const std::string line = b.substr(at, std::min<size_t>(end - at, 200));
        at = end + 1;
        if (std::sscanf(line.c_str(), "-Y %d +X %d", &h, &w) == 2) break;
    }
    if (w < 2 || h < 2 || w > 32768 || h > 16384) { error = "The size of that picture can't be read"; return false; }
    // an 8K picture is more than a backdrop needs: keep every second (or fourth) pixel of the big ones
    const int step = std::max(1, (w + 4095) / 4096);
    out.w = w / step; out.h = h / step;
    out.px.assign((size_t)out.w * out.h, {0, 0, 0});
    std::vector<unsigned char> row((size_t)w * 4);
    auto need = [&](size_t n) { return b.size() - at >= n; };
    error = "That picture is damaged: it stops too early";
    for (int y = 0; y < h; y++) {
        if (!need(4)) return false;
        const unsigned char* q = (const unsigned char*)b.data() + at;
        if (w >= 8 && w < 32768 && q[0] == 2 && q[1] == 2 && (q[2] << 8 | q[3]) == w) {  // packed, one colour at a time
            at += 4;
            for (int c = 0; c < 4; c++)
                for (int x = 0; x < w;) {
                    if (!need(2)) return false;
                    int n = (unsigned char)b[at++];
                    const bool same = n > 128;
                    if (same) n -= 128;
                    if (n == 0 || x + n > w || !need(same ? 1 : n)) return false;
                    for (int k = 0; k < n; k++) row[(size_t)(x + k) * 4 + c] = (unsigned char)b[same ? at : at + k];
                    at += same ? 1 : n;
                    x += n;
                }
        } else {
            if (!need((size_t)w * 4)) return false;
            std::memcpy(row.data(), q, (size_t)w * 4);
            at += (size_t)w * 4;
        }
        const int oy = y / step;
        if (oy >= out.h) continue;
        for (int x = 0; x < out.w * step; x++) {
            const unsigned char* c = &row[(size_t)x * 4];
            if (!c[3]) continue;
            const float f = std::ldexp(1.0f, c[3] - 136) / (step * step);
            Vector3& o = out.px[(size_t)oy * out.w + x / step];
            o = o + Vector3{c[0] * f, c[1] * f, c[2] * f};
        }
    }
    error.clear();
    return true;
}

std::string writeHdr(const Picture& p) {
    std::string s = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " + std::to_string(p.h) + " +X " + std::to_string(p.w) + "\n";
    for (const Vector3& c : p.px) {
        const float m = std::max({c.x, c.y, c.z});
        char q[4] = {0, 0, 0, 0};
        if (m > 1e-32f) {
            int e;
            const float f = std::frexp(m, &e) * 256.0f / m;
            q[0] = (char)(unsigned char)(c.x * f); q[1] = (char)(unsigned char)(c.y * f); q[2] = (char)(unsigned char)(c.z * f); q[3] = (char)(unsigned char)(e + 128);
        }
        s.append(q, 4);
    }
    return s;
}

// ---------------------------------------------------------------------------
// Size and quality
// ---------------------------------------------------------------------------
const char* const kSizeNames[kSizeCount] = {"View x2", "1280 x 720", "1920 x 1080", "2560 x 1440", "3840 x 2160", "Square 1080", "Square 2160", "Portrait 1080 x 1350", "Phone 1080 x 1920", "Own size"};

void sizeOf(int index, int viewW, int viewH, int& w, int& h, int ownW, int ownH) {
    static const int sizes[kSizeCount][2] = {{0, 0}, {1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}, {1080, 1080}, {2160, 2160}, {1080, 1350}, {1080, 1920}, {0, 0}};
    index = std::clamp(index, 0, kSizeCount - 1);
    if (index == 0) { w = std::max(16, viewW * 2); h = std::max(16, viewH * 2); }
    else if (index == kSizeOwn) { w = std::clamp(ownW, 16, 8192); h = std::clamp(ownH, 16, 8192); }
    else { w = sizes[index][0]; h = sizes[index][1]; }
}

const char* const kQualityNames[kQualityCount] = {"Draft", "Good", "Best", "Final"};

int samplesFor(int quality) {
    static const int s[kQualityCount] = {24, 96, 384, 1500};
    return s[std::clamp(quality, 0, kQualityCount - 1)];
}
float cleanFor(int quality) {
    static const float s[kQualityCount] = {0.03f, 0.016f, 0.007f, 0.003f};
    return s[std::clamp(quality, 0, kQualityCount - 1)];
}

}  // namespace rnd
