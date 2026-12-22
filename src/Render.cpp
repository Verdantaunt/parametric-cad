#include "Render.h"
#include <algorithm>

namespace rnd {

// Metal colours are the measured reflectance of the real metals (sRGB), roughly.
const Material kMaterials[kMaterialCount] = {
    // name                     group      colour                 body   metal rough coat  pattern
    {"Plastic, glossy",        "Plastic", {200, 204, 210, 255},  true,  0.0f, 0.28f, 0.0f, 0},
    {"Plastic, matte",         "Plastic", {200, 204, 210, 255},  true,  0.0f, 0.62f, 0.0f, 0},
    {"PLA print (layers)",     "Plastic", {230, 110, 40, 255},   true,  0.0f, 0.45f, 0.0f, 3},
    {"Rubber",                 "Plastic", {38, 38, 40, 255},     false, 0.0f, 0.88f, 0.0f, 0},
    {"Car paint",              "Plastic", {180, 20, 30, 255},    true,  0.0f, 0.40f, 1.0f, 0},
    {"Ceramic, white",         "Plastic", {236, 234, 228, 255},  false, 0.0f, 0.18f, 0.6f, 0},
    {"Aluminium, brushed",     "Metal",   {232, 234, 236, 255},  false, 1.0f, 0.34f, 0.0f, 2},
    {"Aluminium, polished",    "Metal",   {236, 238, 240, 255},  false, 1.0f, 0.10f, 0.0f, 0},
    {"Aluminium, anodised",    "Metal",   {60, 110, 190, 255},   true,  1.0f, 0.30f, 0.0f, 0},
    {"Steel",                  "Metal",   {196, 197, 198, 255},  false, 1.0f, 0.24f, 0.0f, 0},
    {"Chrome",                 "Metal",   {226, 228, 230, 255},  false, 1.0f, 0.03f, 0.0f, 0},
    {"Gold",                   "Metal",   {240, 180, 76, 255},   false, 1.0f, 0.16f, 0.0f, 0},
    {"Copper",                 "Metal",   {238, 150, 112, 255},  false, 1.0f, 0.22f, 0.0f, 0},
    {"Brass",                  "Metal",   {226, 186, 104, 255},  false, 1.0f, 0.26f, 0.0f, 0},
    {"Wood, oak",              "Other",   {196, 148, 96, 255},   false, 0.0f, 0.55f, 0.0f, 1},
    {"Glass",                  "Other",   {225, 240, 236, 255},  false, 0.0f, 0.02f, 0.0f, 4},
};

const Material& material(int index) {
    if (index < 0 || index >= kMaterialCount) index = kDefaultMaterial;
    return kMaterials[index];
}

int findMaterial(const std::string& name) {
    for (int i = 0; i < kMaterialCount; i++)
        if (name == kMaterials[i].name) return i;
    return -1;
}

Color shownColour(const Material& m, Color body, Color fallback) {
    if (!m.useBodyColour) return m.base;
    if (body.a) return body;
    // no colour of its own: plastics keep the part's normal grey, colour-only materials their own colour
    return m.pattern == 0 && m.coat == 0 && m.metal == 0 ? fallback : m.base;
}

const char* const kEnvNames[kEnvCount] = {"Studio", "Outdoor", "Dark studio", "White"};

const char* const kSizeNames[kSizeCount] = {"View x2", "1280x720", "1920x1080", "2560x1440", "3840x2160"};

void sizeOf(int index, int viewW, int viewH, int& w, int& h) {
    static const int sizes[kSizeCount][2] = {{0, 0}, {1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
    index = std::clamp(index, 0, kSizeCount - 1);
    if (index == 0) { w = std::max(16, viewW * 2); h = std::max(16, viewH * 2); }
    else { w = sizes[index][0]; h = sizes[index][1]; }
}

const char* const kQualityNames[kQualityCount] = {"Draft", "Good", "Best"};

int samplesFor(int quality) {
    static const int s[kQualityCount] = {16, 64, 256};
    return s[std::clamp(quality, 0, kQualityCount - 1)];
}

}  // namespace rnd
