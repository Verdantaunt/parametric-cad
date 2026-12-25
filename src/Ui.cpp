#include "Ui.h"
#include "Desktop.h"
#include "raymath.h"
#include "rlgl.h"

#include <cmath>
#include <algorithm>
#include <cstddef>
#include <map>
#include <vector>

extern const unsigned char font_ui[];
extern const std::size_t   font_ui_size;
extern const unsigned char font_ui_bold[];
extern const std::size_t   font_ui_bold_size;

namespace ui {

static std::map<int, Font> g_regular, g_bold;
static const int kSizes[] = {12, 13, 14, 15, 16, 18, 20, 22, 26};

// ---------------------------------------------------------------------------
// UI size
// ---------------------------------------------------------------------------
static float g_scale = 1.0f;
static int   g_scaleSetting = 0;  // 0 = auto
static int   g_fontOversample = 2;  // font pictures are made at this many times their size

float scale() { return g_scale; }
int   scaleSetting() { return g_scaleSetting; }
void  setScaleSetting(int percent) { g_scaleSetting = percent <= 0 ? 0 : std::clamp(percent, 50, 300); }

float autoScale() {
    // The monitor's own scale (Windows "Display > Scale", 125%, 150%...)
    float d = desk::screenScale();
    // The layout was made for a window of about 1500 x 900. A bigger window (fullscreen on a
    // 1440p or 4K screen) grows the UI with it, half as fast as the window, so it gets bigger
    // without wasting the extra room.
    float w = GetScreenWidth() / d, h = GetScreenHeight() / d;
    float f = std::min(w / 1600.0f, h / 950.0f);
    float grow = f > 1 ? 1 + (f - 1) * 0.5f : 1.0f;
    float s = d * grow;
    return std::round(s * 20) / 20;  // steps of 5%, so it doesn't jitter while resizing
}

void updateScale() {
    float s = g_scaleSetting > 0 ? g_scaleSetting / 100.0f : autoScale();
    // Never so big that the UI no longer fits in the window (about 1000 x 620 UI pixels at least)
    float fit = std::min(GetScreenWidth() / 1000.0f, GetScreenHeight() / 620.0f);
    // ... and automatic also leaves room for the widest ribbon (SOLID, about 1320)
    if (g_scaleSetting == 0) fit = std::min(fit, GetScreenWidth() / 1320.0f);
    if (fit > 0) s = std::min(s, std::max(fit, 0.75f));
    s = std::clamp(s, 0.75f, 3.0f);
    g_scale = s;
    SetMouseScale(1.0f / s, 1.0f / s);
    // Big UI: make the font pictures sharper
    int over = s <= 1.34f ? 2 : (s <= 2.01f ? 3 : 4);
    if (over != g_fontOversample && !g_regular.empty()) {
        g_fontOversample = over;
        unloadFonts();
        loadFonts();
    }
    g_fontOversample = over;
}

void beginUiSpace() {
    rlDrawRenderBatchActive();
    rlMatrixMode(RL_PROJECTION);
    rlLoadIdentity();
    rlOrtho(0, screenW(), screenH(), 0, 0.0, 1.0);
    rlMatrixMode(RL_MODELVIEW);
    rlLoadIdentity();
}

float screenW() { return GetScreenWidth() / g_scale; }
float screenH() { return GetScreenHeight() / g_scale; }
int   screenWi() { return (int)std::ceil(screenW() - 0.01f); }
int   screenHi() { return (int)std::ceil(screenH() - 0.01f); }

static float g_viewShift = 0;
void setViewShift(float px) { g_viewShift = px; }
void beginShiftedView() {
    if (g_viewShift != 0) rlViewport((int)std::lround(g_viewShift * g_scale), 0, GetRenderWidth(), GetRenderHeight());
}
void endShiftedView() {
    if (g_viewShift != 0) rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
}
void hideMouse(bool hide) { SetMouseOffset(hide ? -100000 : 0, hide ? -100000 : 0); }

Vector2 toScreen(Vector3 p, Camera c) {
    Vector2 s = GetWorldToScreenEx(p, c, (int)std::lround(screenW()), (int)std::lround(screenH()));
    return {s.x + g_viewShift, s.y};
}
ScreenView::ScreenView(Camera c) : m_w(std::round(screenW())), m_h(std::round(screenH())), m_shift(g_viewShift) {
    double aspect = m_w / m_h;
    Matrix proj = MatrixIdentity();
    if (c.projection == CAMERA_ORTHOGRAPHIC) {
        double top = c.fovy / 2.0, right = top * aspect;
        proj = MatrixOrtho(-right, right, -top, top, rlGetCullDistanceNear(), rlGetCullDistanceFar());
    } else {
        proj = MatrixPerspective(c.fovy * DEG2RAD, aspect, rlGetCullDistanceNear(), rlGetCullDistanceFar());
    }
    m_m = MatrixMultiply(MatrixLookAt(c.position, c.target, c.up), proj);
}
Vector2 ScreenView::operator()(Vector3 p) const {
    float x = m_m.m0 * p.x + m_m.m4 * p.y + m_m.m8 * p.z + m_m.m12;
    float y = m_m.m1 * p.x + m_m.m5 * p.y + m_m.m9 * p.z + m_m.m13;
    float w = m_m.m3 * p.x + m_m.m7 * p.y + m_m.m11 * p.z + m_m.m15;
    if (w <= 1e-6f) return {-1e7f, -1e7f};
    return {(x / w + 1) / 2 * m_w + m_shift, (1 - y / w) / 2 * m_h};
}
Ray toWorldRay(Vector2 p, Camera c) {
    return GetScreenToWorldRayEx({p.x - g_viewShift, p.y}, c, (int)std::lround(screenW()), (int)std::lround(screenH()));
}

void loadFonts() {
    std::vector<int> cps;
    for (int c = 32; c < 256; c++) cps.push_back(c);
    for (int c : {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC}) cps.push_back(c);  // dashes, quotes, bullet, ..., euro (pasted into notes)
    for (int s : kSizes) {
        int px = s * g_fontOversample;
        Font r = LoadFontFromMemory(".ttf", font_ui, (int)font_ui_size, px, cps.data(), (int)cps.size());
        Font b = LoadFontFromMemory(".ttf", font_ui_bold, (int)font_ui_bold_size, px, cps.data(), (int)cps.size());
        // The condensed font's own space is so narrow that small text runs together
        for (Font* f : {&r, &b}) f->glyphs[GetGlyphIndex(*f, ' ')].advanceX += (int)std::lround(px * 0.055f);
        // Rendered bigger than needed and scaled down: crisp and smooth.
        SetTextureFilter(r.texture, TEXTURE_FILTER_BILINEAR);
        SetTextureFilter(b.texture, TEXTURE_FILTER_BILINEAR);
        g_regular[s] = r;
        g_bold[s]    = b;
    }
}

void unloadFonts() {
    for (auto& [s, f] : g_regular) UnloadFont(f);
    for (auto& [s, f] : g_bold) UnloadFont(f);
    g_regular.clear();
    g_bold.clear();
    unloadIcons();  // (another UI size needs them in other sizes too)
}

static const Font& pick(int size, Weight w) {
    auto& m = (w == Weight::Bold) ? g_bold : g_regular;
    if (m.empty()) {
        static Font def = GetFontDefault();
        return def;
    }
    auto it = m.lower_bound(size);
    if (it == m.end()) --it;
    return it->second;
}

void text(const std::string& s, float x, float y, int size, Color c, Weight w) {
    // land on whole screen pixels so the letters stay sharp
    DrawTextEx(pick(size, w), s.c_str(), {std::round(x * g_scale) / g_scale, std::round(y * g_scale) / g_scale}, (float)size, 0.0f, c);
}

const Font& font(int size, Weight w) { return pick(size, w); }

float textWidth(const std::string& s, int size, Weight w) {
    return MeasureTextEx(pick(size, w), s.c_str(), (float)size, 0.0f).x;
}

std::string fit(std::string s, float w, int size, Weight weight) {
    if (textWidth(s, size, weight) <= w) return s;
    while (!s.empty() && textWidth(s + "...", size, weight) > w) {
        while (!s.empty() && (s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    }
    return s + "...";
}

void textCentered(const std::string& s, Rectangle r, int size, Color c, Weight w) {
    float tw = textWidth(s, size, w);
    text(s, r.x + (r.width - tw) / 2, r.y + (r.height - size) / 2 - 1, size, c, w);
}

// ---------------------------------------------------------------------------
// Themes
// ---------------------------------------------------------------------------
namespace {
int g_theme = 0;

void lightColors() {
    // The same flat look on light grey.
    col::appBar       = {207, 212, 218, 255};
    col::strip        = {207, 212, 218, 255};
    col::tabBar       = {243, 244, 246, 255};
    col::ribbon       = {243, 244, 246, 255};
    col::tabActive    = {243, 244, 246, 255};
    col::ribbonLine   = {180, 188, 198, 255};
    col::appBarText   = {34, 39, 45, 255};
    col::appBarFaint  = {163, 171, 181, 255};
    col::appBarHover  = {219, 227, 236, 255};
    col::panel        = {250, 251, 252, 255};
    col::panelHeader  = {250, 251, 252, 255};
    col::dialog       = {250, 251, 252, 255};
    col::dialogHeader = {250, 251, 252, 255};
    col::tooltip      = {250, 251, 252, 255};
    col::title        = {225, 230, 236, 255};
    col::chip         = {219, 227, 236, 255};
    col::border       = {180, 188, 198, 255};
    col::borderHover  = {11, 127, 208, 255};
    col::text         = {34, 39, 45, 255};
    col::subtle       = {89, 99, 110, 255};
    col::faint        = {163, 171, 181, 255};
    col::dialogTitle  = {34, 39, 45, 255};
    col::tooltipText  = {34, 39, 45, 255};
    col::tooltipWarn  = {168, 78, 0, 255};
    col::accent       = {11, 127, 208, 255};
    col::accentSoft   = {11, 116, 192, 255};
    col::onAccent     = {255, 255, 255, 255};
    col::hover        = {219, 227, 236, 255};
    col::field        = {255, 255, 255, 255};
    col::fieldSelect  = {169, 210, 242, 255};
    col::bgTop        = {233, 237, 241, 255};
    col::bgBottom     = {233, 237, 241, 255};
    col::error        = {210, 60, 50, 255};
    col::warning      = {196, 124, 0, 255};
    col::ok           = {40, 150, 80, 255};
    col::sketch       = {28, 84, 200, 255};
    col::highlight    = {245, 130, 20, 255};
    col::gridMinor    = {214, 219, 225, 255};
    col::gridMajor    = {183, 190, 199, 255};
    col::part         = {214, 218, 224, 255};
    col::partSketch   = {200, 206, 216, 255};
    col::edge         = {40, 44, 52, 255};
    col::openLine     = {120, 120, 130, 255};
    col::cubeFace     = {230, 233, 236, 255};
    col::cubeHover    = {168, 205, 242, 255};
    col::cubeEdge     = {128, 134, 146, 255};
    col::cubeText     = {36, 40, 45, 255};
    col::labelBorder  = {180, 188, 198, 255};
    col::overlay      = {250, 251, 252, 255};
    col::label        = {250, 251, 252, 235};
    col::dimension    = {38, 122, 50, 255};
    col::constraint   = {212, 42, 57, 255};
    col::shadow       = {0, 0, 0, 0};
}

void darkColors() {
    // Blue-grey like Fusion: one flat tone for every panel, a darker view, blue for whatever is chosen.
    col::appBar       = {31, 31, 31, 255};
    col::strip        = {60, 70, 82, 255};
    col::tabBar       = {60, 70, 82, 255};
    col::ribbon       = {60, 70, 82, 255};
    col::tabActive    = {60, 70, 82, 255};
    col::ribbonLine   = {84, 96, 110, 255};
    col::appBarText   = {255, 255, 255, 255};
    col::appBarFaint  = {120, 124, 130, 255};
    col::appBarHover  = {66, 66, 68, 255};
    col::panel        = {60, 70, 82, 255};
    col::panelHeader  = {60, 70, 82, 255};
    col::dialog       = {60, 70, 82, 255};
    col::dialogHeader = {60, 70, 82, 255};
    col::tooltip      = {45, 53, 63, 255};
    col::title        = {60, 70, 82, 255};
    col::chip         = {78, 91, 106, 255};
    col::border       = {90, 103, 118, 255};
    col::borderHover  = {46, 163, 242, 255};
    col::text         = {255, 255, 255, 255};
    col::subtle       = {200, 210, 222, 255};
    col::faint        = {134, 146, 160, 255};
    col::dialogTitle  = {255, 255, 255, 255};
    col::tooltipText  = {255, 255, 255, 255};
    col::tooltipWarn  = {255, 184, 92, 255};
    col::accent       = {46, 163, 242, 255};
    col::accentSoft   = {27, 111, 176, 255};
    col::onAccent     = {255, 255, 255, 255};
    col::hover        = {80, 94, 110, 255};
    col::field        = {45, 49, 61, 255};
    col::fieldSelect  = {27, 111, 176, 255};
    col::bgTop        = {47, 51, 63, 255};
    col::bgBottom     = {41, 45, 57, 255};
    col::error        = {255, 128, 112, 255};
    col::warning      = {246, 190, 72, 255};
    col::ok           = {96, 186, 96, 255};
    col::sketch       = {120, 180, 255, 255};
    col::highlight    = {255, 170, 40, 255};
    col::gridMinor    = {60, 66, 80, 255};
    col::gridMajor    = {86, 94, 111, 255};
    col::part         = {178, 182, 188, 255};
    col::partSketch   = {118, 122, 130, 255};
    col::edge         = {0, 0, 0, 255};
    col::openLine     = {170, 170, 176, 255};
    col::cubeFace     = {230, 233, 236, 255};
    col::cubeHover    = {90, 160, 220, 255};
    col::cubeEdge     = {58, 63, 69, 255};
    col::cubeText     = {36, 40, 45, 255};
    col::labelBorder  = {90, 103, 118, 255};
    col::overlay      = {60, 70, 82, 255};
    col::label        = {60, 70, 82, 235};
    col::dimension    = {130, 214, 120, 255};
    col::constraint   = {250, 85, 99, 255};
    col::shadow       = {0, 0, 0, 0};
}

struct Preset {
    const char* name;
    bool dark, floating, navBar;
};
const Preset kPresets[] = {
    {"Dark", true, true, true},
    {"Light", false, true, true},
};
}  // namespace

int themeCount() { return (int)(sizeof(kPresets) / sizeof(kPresets[0])); }
const char* themeName(int index) { return kPresets[index].name; }
int currentTheme() { return g_theme; }

void applyTheme(int index) {
    if (index < 0 || index >= themeCount()) index = 0;
    g_theme = index;
    const Preset& p = kPresets[index];
    theme.name = p.name;
    theme.dark = p.dark;
    theme.floatingBrowser = p.floating;
    theme.navBar = p.navBar;
    if (p.dark) darkColors();
    else lightColors();
}

// The look is square on purpose: radius is kept in the signature for later themes.
void box(Rectangle r, float radius, Color c) {
    (void)radius;
    DrawRectangleRec(r, c);
}
void boxLines(Rectangle r, float radius, float thick, Color c) {
    (void)radius;
    DrawRectangleLinesEx(r, thick, c);
}
void hoverOutline(Rectangle r, bool usable) { DrawRectangleLinesEx(r, 2.0f, usable ? col::accent : Fade(col::subtle, 0.5f)); }

void bevel(Rectangle r, bool sunken) { DrawRectangleLinesEx(r, 1.0f, sunken ? col::faint : col::border); }
void tickBox(Rectangle r, bool on, bool hover) {
    DrawRectangleRec(r, on ? col::accentSoft : col::field);
    DrawRectangleLinesEx(r, 1.0f, on || hover ? col::accent : col::faint);
    if (!on) return;
    const float u = r.width / 16;
    DrawLineEx({r.x + 3 * u, r.y + 8 * u}, {r.x + 7 * u, r.y + 12 * u}, 2, col::onAccent);
    DrawLineEx({r.x + 6.6f * u, r.y + 12 * u}, {r.x + 13 * u, r.y + 4 * u}, 2, col::onAccent);
}

void slider(Rectangle track, float t, bool held, bool usable) {
    DrawRectangleRec(track, col::faint);
    DrawRectangleRec({track.x, track.y, track.width * t, track.height}, usable ? col::accent : col::subtle);
    DrawRectangleRec({std::round(track.x + track.width * t) - 4, track.y + track.height / 2 - 8, 8, 16}, !usable ? col::subtle : held ? col::accent : col::text);
}

void cross(Rectangle r, float size, Color c) {
    const float x = r.x + r.width / 2, y = r.y + r.height / 2, h = size / 2;
    DrawLineEx({x - h, y - h}, {x + h, y + h}, 1.6f, c);
    DrawLineEx({x - h, y + h}, {x + h, y - h}, 1.6f, c);
}

void titleBar(Rectangle r, const std::string& title) {
    DrawRectangleRec(r, col::title);
    DrawRectangle((int)r.x, (int)(r.y + r.height) - 1, (int)r.width, 1, col::border);
    text(title, r.x + 11, r.y + (r.height - 13) / 2 - 1, 13, col::text, Weight::Bold);
}

}  // namespace ui
