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
    // ... and automatic also leaves room for the widest ribbon (SKETCH, about 1240)
    if (g_scaleSetting == 0) fit = std::min(fit, GetScreenWidth() / 1240.0f);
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
    col::overlay      = {250, 251, 252, 245};
    col::label        = {250, 251, 252, 235};
    col::dimension    = {38, 122, 50, 255};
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
    col::error        = {226, 86, 72, 255};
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
    col::overlay      = {60, 70, 82, 245};
    col::label        = {60, 70, 82, 235};
    col::dimension    = {130, 214, 120, 255};
    col::shadow       = {0, 0, 0, 0};
}

struct Preset {
    const char* name;
    bool dark, floating, colorIcons, navBar;
};
const Preset kPresets[] = {
    {"Dark", true, true, false, true},
    {"Light", false, true, false, true},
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
    theme.colorIcons = p.colorIcons;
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
void titleBar(Rectangle r, const std::string& title) {
    DrawRectangleRec(r, col::title);
    DrawRectangle((int)r.x, (int)(r.y + r.height) - 1, (int)r.width, 1, col::border);
    text(title, r.x + 11, r.y + (r.height - 13) / 2 - 1, 13, col::text, Weight::Bold);
}

Color iconTint(int which) {
    switch ((Icon)which) {
    case Icon::Sketch: case Icon::Line: case Icon::Rect: case Icon::Circle: case Icon::Slot:
    case Icon::Polygon: case Icon::LookAt:
        return {242, 146, 32, 255};    // sketch: amber
    case Icon::Extrude: case Icon::Revolve: case Icon::Pattern: case Icon::Mirror: case Icon::Body:
        return {64, 140, 232, 255};    // create: blue
    case Icon::Fillet: case Icon::Chamfer: case Icon::Shell:
        return {38, 170, 150, 255};    // modify: teal
    case Icon::Cut: case Icon::Delete:
        return {226, 82, 70, 255};     // remove: red
    case Icon::Measure:
        return {238, 196, 40, 255};    // inspect: yellow
    case Icon::Export: case Icon::Save:
        return {80, 170, 110, 255};
    default:
        return {120, 150, 190, 255};
    }
}

// ---------------------------------------------------------------------------
// Icons: simple line drawings on a 24x24 grid, scaled into the rectangle.
// ---------------------------------------------------------------------------
namespace {
struct Pen {
    Rectangle r;
    Color     c;
    float     s;
    float     w;
    Vector2 p(float x, float y) const { return {r.x + x * s, r.y + y * s}; }
    void line(float x1, float y1, float x2, float y2) const { DrawLineEx(p(x1, y1), p(x2, y2), w, c); }
    void rect(float x, float y, float ww, float hh) const {
        line(x, y, x + ww, y); line(x + ww, y, x + ww, y + hh);
        line(x + ww, y + hh, x, y + hh); line(x, y + hh, x, y);
    }
    void fillRect(float x, float y, float ww, float hh, Color fc) const { DrawRectangleV(p(x, y), {ww * s, hh * s}, fc); }
    void circle(float x, float y, float rad) const { DrawRing(p(x, y), rad * s - w / 2, rad * s + w / 2, 0, 360, 48, c); }
    void arc(float x, float y, float rad, float a0, float a1) const {
        DrawRing(p(x, y), rad * s - w / 2, rad * s + w / 2, a0, a1, 32, c);
    }
    void fillCircle(float x, float y, float rad) const { DrawCircleV(p(x, y), rad * s, c); }
    void tri(float x1, float y1, float x2, float y2, float x3, float y3) const {
        Vector2 a = p(x1, y1), b = p(x2, y2), cc = p(x3, y3);
        // raylib wants counter-clockwise order; draw both to be safe
        DrawTriangle(a, b, cc, c);
        DrawTriangle(a, cc, b, c);
    }
    void arrowHead(float x, float y, float dx, float dy) const {  // tip at (x,y), pointing along (dx,dy)
        float l = std::sqrt(dx * dx + dy * dy);
        dx /= l; dy /= l;
        float bx = x - dx * 4, by = y - dy * 4;
        tri(x, y, bx - dy * 3, by + dx * 3, bx + dy * 3, by - dx * 3);
    }
};
}  // namespace

void icon(Icon which, Rectangle r, Color c) {
    if (filledIcon(which, r, c)) return;
    float s = std::min(r.width, r.height) / 24.0f;
    Rectangle sq = {r.x + (r.width - 24 * s) / 2, r.y + (r.height - 24 * s) / 2, 24 * s, 24 * s};
    Pen p{sq, c, s, std::max(1.4f, 1.6f * s)};
    // Disabled icons come in faint: keep those flat and grey.
    bool tinted = theme.colorIcons && !(c.r == col::faint.r && c.g == col::faint.g && c.b == col::faint.b);
    Color tint = iconTint((int)which);
    Color soft = tinted ? Fade(tint, theme.dark ? 0.55f : 0.42f) : Fade(c, 0.18f);
    Color blue = tinted ? tint : (c.r == col::faint.r && c.g == col::faint.g ? c : col::accent);
    if (tinted && (which == Icon::Extrude || which == Icon::Revolve)) blue = col::accent;

    switch (which) {
    case Icon::New:
        p.line(6, 3, 14, 3); p.line(14, 3, 19, 8); p.line(19, 8, 19, 21); p.line(19, 21, 6, 21); p.line(6, 21, 6, 3);
        p.line(14, 3, 14, 8); p.line(14, 8, 19, 8);
        break;
    case Icon::Open:
        p.line(3, 6, 9, 6); p.line(9, 6, 11, 8); p.line(11, 8, 20, 8); p.line(20, 8, 20, 11);
        p.line(3, 6, 3, 19); p.line(3, 19, 18, 19); p.line(18, 19, 21, 11); p.line(21, 11, 6, 11); p.line(6, 11, 3, 19);
        break;
    case Icon::Save:
        if (tinted) p.fillRect(4, 4, 16, 16, Fade(soft, 0.5f));
        p.line(4, 4, 17, 4); p.line(17, 4, 20, 7); p.line(20, 7, 20, 20); p.line(20, 20, 4, 20); p.line(4, 20, 4, 4);
        p.rect(8, 4, 8, 5); p.rect(7, 13, 10, 7);
        break;
    case Icon::Export:
        p.line(4, 10, 4, 20); p.line(4, 20, 20, 20); p.line(20, 20, 20, 10);
        p.line(12, 15, 12, 4); p.arrowHead(12, 3, 0, -1);
        break;
    case Icon::Undo:
        p.arc(13, 13, 7, 200, 450);
        p.arrowHead(5, 12, -0.4f, 1);
        break;
    case Icon::Redo:
        p.arc(11, 13, 7, -90, 160 + 180);
        p.arrowHead(19, 12, 0.4f, 1);
        break;
    case Icon::Sketch:
        if (tinted) p.fillRect(3, 6, 13, 13, Fade(soft, 0.6f));
        p.rect(3, 6, 13, 13);
        p.line(10, 15, 20, 5); p.line(20, 5, 22, 7); p.line(22, 7, 12, 17); p.line(12, 17, 9, 18); p.line(9, 18, 10, 15);
        break;
    case Icon::Extrude: {
        // a box rising from a flat outline
        p.fillRect(5, 11, 12, 9, soft);
        p.rect(5, 11, 12, 9);
        p.line(5, 11, 9, 7); p.line(17, 11, 21, 7); p.line(9, 7, 21, 7); p.line(21, 7, 21, 16); p.line(17, 20, 21, 16);
        Pen b = p; b.c = blue;
        b.line(13, 15, 13, 2); b.arrowHead(13, 1, 0, -1);
        break;
    }
    case Icon::Revolve: {
        p.line(12, 2, 12, 22);
        p.arc(12, 12, 8, 200, 520);
        Pen b = p; b.c = blue;
        b.arrowHead(4.5f, 9, -0.3f, -1);
        p.fillRect(14, 8, 4, 8, soft);
        p.rect(14, 8, 4, 8);
        break;
    }
    case Icon::Pattern:
        p.fillRect(3, 9, 5, 6, soft); p.rect(3, 9, 5, 6);
        p.rect(10, 9, 5, 6); p.rect(17, 9, 5, 6);
        p.line(3, 19, 21, 19); p.arrowHead(22, 19, 1, 0);
        break;
    case Icon::Mirror:
        if (tinted) { DrawTriangle(p.p(21, 18), p.p(14, 7), p.p(14, 18), soft); DrawTriangle(p.p(21, 18), p.p(14, 18), p.p(14, 7), soft); }
        for (int i = 0; i < 6; i++) p.line(12, 2 + i * 3.6f, 12, 3.8f + i * 3.6f);
        p.tri(3, 18, 10, 18, 10, 7);
        p.line(21, 18, 14, 18); p.line(14, 18, 14, 7); p.line(14, 7, 21, 18);
        break;
    case Icon::Measure:
        if (tinted) {
            DrawTriangle(p.p(3, 16), p.p(9, 22), p.p(21, 10), soft);
            DrawTriangle(p.p(3, 16), p.p(21, 10), p.p(15, 4), soft);
        }
        p.line(3, 16, 15, 4); p.line(15, 4, 21, 10); p.line(21, 10, 9, 22); p.line(9, 22, 3, 16);
        p.line(7, 12, 9, 14); p.line(10, 9, 13, 12); p.line(13, 6, 15, 8);
        break;
    case Icon::Fit:
        p.line(3, 8, 3, 3); p.line(3, 3, 8, 3); p.line(16, 3, 21, 3); p.line(21, 3, 21, 8);
        p.line(21, 16, 21, 21); p.line(21, 21, 16, 21); p.line(8, 21, 3, 21); p.line(3, 21, 3, 16);
        p.rect(8, 8, 8, 8);
        break;
    case Icon::Home:
        p.line(3, 12, 12, 4); p.line(12, 4, 21, 12); p.line(6, 10, 6, 20); p.line(18, 10, 18, 20);
        p.line(6, 20, 18, 20); p.rect(10, 14, 4, 6);
        break;
    case Icon::Line:
        p.line(4, 19, 20, 5); p.fillCircle(4, 19, 2.2f); p.fillCircle(20, 5, 2.2f);
        break;
    case Icon::Sweep:
        // a pipe bending along a path, with its round end
        p.arc(4, 4, 14, 0, 90); p.arc(4, 4, 8, 0, 90);
        p.circle(6, 19, 3);
        break;
    case Icon::Hole:
        // a plate seen at an angle with a drilled, counterbored hole
        p.line(2, 9, 22, 9); p.line(2, 9, 2, 19); p.line(22, 9, 22, 19); p.line(2, 19, 22, 19);
        p.line(7, 9, 7, 12); p.line(17, 9, 17, 12); p.line(7, 12, 9.5f, 12); p.line(14.5f, 12, 17, 12);
        p.line(9.5f, 12, 9.5f, 19); p.line(14.5f, 12, 14.5f, 19);
        p.line(12, 3, 12, 7); p.line(10.5f, 5.5f, 12, 7); p.line(13.5f, 5.5f, 12, 7);
        break;
    case Icon::Params:
        // a little table: names on the left, values on the right
        p.rect(3, 4, 18, 16); p.line(10, 4, 10, 20); p.line(3, 9.3f, 21, 9.3f); p.line(3, 14.6f, 21, 14.6f);
        break;
    case Icon::Loft:
        // square at the bottom blending into a circle on top
        p.line(4, 15, 12, 19); p.line(12, 19, 20, 15); p.line(4, 15, 12, 12); p.line(12, 12, 20, 15);
        p.circle(12, 6, 5);
        p.line(4, 15, 7, 6); p.line(20, 15, 17, 6);
        break;
    case Icon::Arc:
        p.arc(12, 19, 9, 200, 340);
        p.fillCircle(12 + 9 * std::cos(200 * DEG2RAD), 19 + 9 * std::sin(200 * DEG2RAD), 2);
        p.fillCircle(12 + 9 * std::cos(340 * DEG2RAD), 19 + 9 * std::sin(340 * DEG2RAD), 2);
        break;
    case Icon::Rect:
        if (tinted) p.fillRect(3, 6, 18, 12, soft);
        p.rect(3, 6, 18, 12); p.fillCircle(3, 6, 2); p.fillCircle(21, 18, 2);
        break;
    case Icon::Circle:
        if (tinted) DrawCircleV(p.p(12, 12), 8.5f * s, soft);
        p.circle(12, 12, 8.5f); p.fillCircle(12, 12, 1.8f);
        break;
    case Icon::Slot:
        p.arc(7, 12, 5, 90, 270); p.arc(17, 12, 5, -90, 90);
        p.line(7, 7, 17, 7); p.line(7, 17, 17, 17);
        p.fillCircle(7, 12, 1.5f); p.fillCircle(17, 12, 1.5f);
        break;
    case Icon::Polygon: {
        if (tinted) DrawPoly(p.p(12, 12), 6, 9 * s, 30, soft);
        for (int i = 0; i < 6; i++) {
            float a0 = (90 + i * 60) * DEG2RAD, a1 = (90 + (i + 1) * 60) * DEG2RAD;
            p.line(12 + 9 * std::cos(a0), 12 + 9 * std::sin(a0), 12 + 9 * std::cos(a1), 12 + 9 * std::sin(a1));
        }
        p.fillCircle(12, 12, 1.5f);
        break;
    }
    case Icon::Select:
        p.tri(6, 3, 6, 19, 11, 14);
        p.tri(6, 3, 11, 14, 17, 14);
        p.line(10, 14, 14, 21);
        break;
    case Icon::Delete:
        p.line(4, 6, 20, 6); p.line(9, 6, 9, 3); p.line(9, 3, 15, 3); p.line(15, 3, 15, 6);
        p.line(6, 6, 7, 21); p.line(7, 21, 17, 21); p.line(17, 21, 18, 6);
        p.line(10, 10, 10, 17); p.line(14, 10, 14, 17);
        break;
    case Icon::LookAt:
        p.rect(4, 4, 16, 16); p.fillRect(4, 4, 16, 16, soft);
        p.line(12, 8, 12, 16); p.line(8, 12, 16, 12);
        break;
    case Icon::Finish: {
        Pen g = p; g.c = {40, 150, 80, 255}; g.w *= 1.6f;
        g.line(4, 13, 10, 19); g.line(10, 19, 20, 5);
        break;
    }
    case Icon::Plane:
        p.line(3, 16, 9, 7); p.line(9, 7, 21, 7); p.line(21, 7, 15, 16); p.line(15, 16, 3, 16);
        break;
    case Icon::Body:
        p.fillRect(5, 9, 11, 11, soft); p.rect(5, 9, 11, 11);
        p.line(5, 9, 9, 5); p.line(16, 9, 20, 5); p.line(9, 5, 20, 5); p.line(20, 5, 20, 16); p.line(16, 20, 20, 16);
        break;
    case Icon::Eye:
        p.arc(12, 17, 10, 210, 330); p.arc(12, 7, 10, 30, 150); p.fillCircle(12, 12, 2.6f);
        break;
    case Icon::EyeOff:
        p.arc(12, 17, 10, 210, 330); p.arc(12, 7, 10, 30, 150); p.line(5, 19, 19, 5);
        break;
    case Icon::Folder:
        p.line(3, 6, 9, 6); p.line(9, 6, 11, 8); p.line(11, 8, 21, 8); p.line(21, 8, 21, 19);
        p.line(21, 19, 3, 19); p.line(3, 19, 3, 6);
        break;
    case Icon::Fillet: {
        if (tinted) { p.fillRect(4, 12, 16, 8, soft); p.fillRect(12, 4, 8, 8, soft); DrawCircleSector(p.p(12, 12), 8 * s, 180, 270, 16, soft); }
        p.line(4, 20, 4, 12); p.line(12, 4, 20, 4); p.line(4, 20, 20, 20); p.line(20, 20, 20, 4);
        Pen b = p; b.c = blue;
        b.arc(12, 12, 8, 180, 270);
        break;
    }
    case Icon::Chamfer: {
        if (tinted) { p.fillRect(4, 11, 16, 9, soft); p.fillRect(13, 4, 7, 7, soft); DrawTriangle(p.p(4, 11), p.p(13, 11), p.p(13, 4), soft); }
        p.line(4, 20, 4, 11); p.line(13, 4, 20, 4); p.line(4, 20, 20, 20); p.line(20, 20, 20, 4);
        Pen b = p; b.c = blue;
        b.line(4, 11, 13, 4);
        break;
    }
    case Icon::Shell:
        p.line(3, 6, 3, 20); p.line(3, 20, 21, 20); p.line(21, 20, 21, 6);
        p.line(6, 6, 6, 17); p.line(6, 17, 18, 17); p.line(18, 17, 18, 6);
        p.line(3, 6, 6, 6); p.line(18, 6, 21, 6);
        p.fillRect(3, 17, 18, 3, soft);
        break;
    case Icon::Orbit: {
        p.arc(12, 12, 9, 200, 340);
        p.arc(12, 12, 9, 20, 160);
        p.arrowHead(20.5f, 9, 0.3f, 1);
        p.arrowHead(3.5f, 15, -0.3f, -1);
        p.fillCircle(12, 12, 2.2f);
        break;
    }
    case Icon::ZoomIn:
    case Icon::ZoomOut:
        if (tinted) DrawCircleV(p.p(10, 10), 6.5f * s, Fade(col::accent, 0.15f));
        p.circle(10, 10, 6.5f);
        p.line(15, 15, 21, 21);
        p.line(7, 10, 13, 10);
        if (which == Icon::ZoomIn) p.line(10, 7, 10, 13);
        break;
    case Icon::Grid:
        p.rect(3, 3, 18, 18);
        p.line(9, 3, 9, 21); p.line(15, 3, 15, 21);
        p.line(3, 9, 21, 9); p.line(3, 15, 21, 15);
        break;
    case Icon::Edges:
        p.fillRect(5, 9, 11, 11, tinted ? Fade(col::accent, 0.25f) : soft);
        p.rect(5, 9, 11, 11);
        p.line(5, 9, 9, 5); p.line(16, 9, 20, 5); p.line(9, 5, 20, 5); p.line(20, 5, 20, 16); p.line(16, 20, 20, 16);
        break;
    case Icon::XRay:
        // a see-through box: all twelve edges, the hidden ones dashed
        p.rect(4, 9, 11, 11);
        p.line(4, 9, 9, 4); p.line(15, 9, 20, 4); p.line(9, 4, 20, 4); p.line(20, 4, 20, 15); p.line(15, 20, 20, 15);
        for (int k = 0; k < 3; k++) { p.line(9, 5 + k * 4, 9, 7 + k * 4); p.line(10 + k * 4, 15, 12 + k * 4, 15); }
        break;
    case Icon::Ortho:
        // parallel lines (orthographic) next to lines meeting (perspective)
        p.line(3, 6, 10, 6); p.line(3, 12, 10, 12); p.line(3, 18, 10, 18);
        p.line(14, 6, 21, 10); p.line(14, 12, 21, 12); p.line(14, 18, 21, 14);
        break;
    case Icon::Settings: {
        // a gear: ring, hub and eight teeth
        p.circle(12, 12, 6.5f);
        p.circle(12, 12, 2.5f);
        Pen t = p; t.w = p.w * 2.2f;
        for (int k = 0; k < 8; k++) {
            float a = k * 45.0f * DEG2RAD;
            t.line(12 + 6.5f * cosf(a), 12 + 6.5f * sinf(a), 12 + 9.5f * cosf(a), 12 + 9.5f * sinf(a));
        }
        break;
    }
    case Icon::History: {
        // a clock with an arrow running back round it
        p.arc(12, 12, 8.5f, 200, 500);
        p.line(12, 12, 12, 7); p.line(12, 12, 15.5f, 14);
        p.line(2.2f, 8.5f, 4.2f, 11.8f); p.line(4.2f, 11.8f, 7.6f, 10.6f);
        break;
    }
    case Icon::Theme: {
        p.circle(12, 12, 9);
        DrawCircleSector(p.p(12, 12), 9 * s, 0, 180, 24, c);
        break;
    }
    case Icon::Text:
        p.line(5, 5, 19, 5); p.line(12, 5, 12, 20); p.line(9, 20, 15, 20); p.line(5, 5, 5, 8); p.line(19, 5, 19, 8);
        break;
    case Icon::Spline: {
        // an S curve through three dots
        p.arc(8, 12, 5, 180, 360); p.arc(16, 12, 5, 0, 180);
        Pen b = p; b.c = blue;
        b.rect(2, 11, 2, 2); b.rect(11, 11, 2, 2); b.rect(20, 11, 2, 2);
        break;
    }
    case Icon::Thread: {
        // a bolt: slanted thread lines between two upright sides
        p.line(7, 3, 7, 21); p.line(17, 3, 17, 21);
        Pen b = p; b.c = blue;
        for (int k = 0; k < 4; k++) b.line(7, 6.0f + k * 4, 17, 4.0f + k * 4);
        break;
    }
    case Icon::Paint: {
        // a paint drop over a swatch
        Pen b = p; b.c = blue;
        b.rect(4, 15, 16, 5);
        p.line(12, 3, 7, 10); p.line(12, 3, 17, 10); p.arc(12, 11, 5, 0, 180);
        break;
    }
    case Icon::Joint: {
        // a block lowered onto another, with the meeting point in blue
        p.rect(4, 14, 16, 7);
        p.rect(8, 3, 8, 6);
        p.line(12, 9, 12, 12);
        p.line(10, 10, 12, 12); p.line(14, 10, 12, 12);
        Pen b = p; b.c = blue;
        b.fillCircle(12, 14, 1.8f);
        break;
    }
    case Icon::LayFlat: {
        // a wedge tipped over onto its big face, the bed line below, a blue turning arrow
        p.line(2, 21, 22, 21);
        p.line(5, 19, 19, 19); p.line(5, 19, 12, 12); p.line(12, 12, 19, 19);
        Pen b = p; b.c = blue;
        b.arc(12, 12, 8, 200, 300);
        b.arrowHead(16.5f, 5.5f, 1, 0.4f);
        break;
    }
    case Icon::Sheet: {
        // a thin plate seen at an angle, its thickness picked out in blue
        p.line(3, 13, 13, 7); p.line(13, 7, 21, 11); p.line(21, 11, 11, 17); p.line(11, 17, 3, 13);
        Pen b = p; b.c = blue;
        b.line(3, 13, 3, 15); b.line(3, 15, 11, 19); b.line(11, 19, 21, 13); b.line(21, 13, 21, 11); b.line(11, 17, 11, 19);
        break;
    }
    case Icon::Flange: {
        // a plate with a blue flange bent up from its right edge
        p.line(2, 19, 15, 19); p.line(2, 16, 14, 16); p.line(2, 16, 2, 19);
        Pen b = p; b.c = blue;
        b.arc(14, 13, 3, 0, 90); b.arc(14, 13, 6, 0, 90);
        b.line(17, 13, 17, 3); b.line(20, 13, 20, 3); b.line(17, 3, 20, 3);
        break;
    }
    case Icon::Bend: {
        // a plate folded along a dashed blue line, the folded part tipped up
        p.line(2, 19, 12, 19); p.line(12, 19, 20, 9); p.line(2, 19, 6, 15); p.line(6, 15, 14, 15); p.line(14, 15, 22, 5); p.line(20, 9, 22, 5);
        Pen b = p; b.c = blue;
        b.line(12, 19, 12.7f, 17.6f); b.line(13.3f, 16.4f, 14, 15);
        b.arc(13, 17, 6, 280, 330);
        break;
    }
    case Icon::Unfold: {
        // a folded L opening out flat, a blue arrow showing which way
        p.line(3, 4, 3, 18); p.line(3, 18, 12, 18);
        p.line(12, 20, 22, 20);
        Pen b = p; b.c = blue;
        b.arc(3, 18, 11, 270, 360);
        b.arrowHead(14, 18, 0, 1);
        break;
    }
    case Icon::Rib: {
        // an L bracket seen from the side with a blue triangular web in its corner
        p.line(4, 3, 4, 21); p.line(4, 21, 21, 21); p.line(8, 3, 8, 17); p.line(8, 17, 21, 17);
        p.line(4, 3, 8, 3); p.line(21, 17, 21, 21);
        Pen b = p; b.c = blue;
        b.line(8, 7, 17, 17); b.line(10, 7, 19, 16);
        break;
    }
    case Icon::Honeycomb: {
        // three hexagons in a cluster, one in blue
        auto hex = [](const Pen& q, float cx, float cy, float r) {
            for (int k = 0; k < 6; k++) {
                float a0 = PI / 2 + k * PI / 3, a1 = a0 + PI / 3;
                q.line(cx + r * std::cos(a0), cy + r * std::sin(a0), cx + r * std::cos(a1), cy + r * std::sin(a1));
            }
        };
        hex(p, 7.5f, 8, 4.5f);
        hex(p, 16.5f, 8, 4.5f);
        Pen b = p; b.c = blue;
        hex(b, 12, 16, 4.5f);
        break;
    }
    case Icon::Extend: {
        // a wall on the right, a line running up to it, the added bit in blue with an arrow
        p.line(20, 3, 20, 21);
        p.line(3, 12, 10, 12);
        Pen b = p; b.c = blue;
        b.line(10, 12, 19, 12);
        b.arrowHead(19, 12, 1, 0);
        break;
    }
    case Icon::Coil: {
        // a spring seen from the side: slanted loops, the front strokes in blue
        Pen b = p; b.c = blue;
        for (int k = 0; k < 4; k++) {
            float y = 5 + k * 4;
            p.line(6, y + 2, 18, y);
            b.line(18, y, 6, y + 4);
        }
        p.line(6, 21, 18, 21);
        break;
    }
    case Icon::Trim: {
        // two crossing lines, one end beyond the crossing cut away (dashed, blue scissors cut)
        p.line(3, 20, 21, 4);
        p.line(3, 8, 12, 12);
        Pen b = p; b.c = blue;
        b.line(14, 13, 16, 14); b.line(18, 15, 20, 16);
        b.line(15, 18, 19, 11);
        break;
    }
    case Icon::PressPull: {
        // a block with its top face lifted, a blue arrow pulling it up
        p.line(3, 14, 11, 18); p.line(11, 18, 19, 14); p.line(3, 14, 3, 19); p.line(19, 14, 19, 19);
        p.line(3, 19, 11, 23); p.line(11, 23, 19, 19); p.line(11, 18, 11, 23);
        Pen b = p; b.c = blue;
        b.line(3, 11, 11, 7); b.line(11, 7, 19, 11); b.line(19, 11, 11, 15); b.line(11, 15, 3, 11);
        b.line(11, 11, 11, 1);
        b.arrowHead(11, 1, 0, -1);
        break;
    }
    case Icon::Stress: {
        // a beam held in a wall, bending under an orange arrow, coloured blue to red
        p.line(3, 3, 3, 21);
        p.line(3, 6, 1, 8); p.line(3, 11, 1, 13); p.line(3, 16, 1, 18);
        Pen hot = p; hot.c = Color{225, 60, 50, 255}; hot.w = p.w * 2.2f;
        hot.line(4, 10, 9, 10.5f);
        Pen mid = hot; mid.c = Color{240, 200, 50, 255};
        mid.line(9, 10.5f, 14, 11.5f);
        Pen cold = hot; cold.c = Color{60, 130, 230, 255};
        cold.line(14, 11.5f, 20, 13.5f);
        Pen o = p; o.c = Color{236, 140, 40, 255};
        o.line(20, 3, 20, 9);
        o.arrowHead(20, 10, 0, 1);
        break;
    }
    case Icon::Mass: {
        // a weight with a handle, "g" in blue
        p.line(7, 8, 17, 8); p.line(7, 8, 4, 21); p.line(17, 8, 20, 21); p.line(4, 21, 20, 21);
        p.circle(12, 5, 2.5f);
        Pen b = p; b.c = blue;
        b.circle(12, 14.5f, 2.6f);
        b.line(14.6f, 13, 14.6f, 18.5f);
        b.arc(12, 18.5f, 2.6f, 0, 180);
        break;
    }
    case Icon::Overhang: {
        // a mushroom-shaped part on the bed, its overhanging underside in orange
        p.line(2, 21, 22, 21);
        p.line(9, 21, 9, 12); p.line(15, 21, 15, 12);
        p.line(3, 12, 21, 12); p.line(3, 12, 3, 6); p.line(21, 12, 21, 6); p.line(3, 6, 21, 6);
        Pen o = p; o.c = Color{236, 140, 40, 255}; o.w = p.w * 1.8f;
        o.line(3, 12, 9, 12); o.line(15, 12, 21, 12);
        break;
    }
    case Icon::Split: {
        // a block with a blue cut line through it and the halves pulled apart
        p.rect(3, 4, 18, 6);
        p.rect(3, 14, 18, 6);
        Pen b = p; b.c = blue;
        b.line(1, 12, 23, 12);
        break;
    }
    case Icon::Scale: {
        // a small box and a big box from the same corner, a blue arrow between them
        p.rect(3, 13, 8, 8);
        p.rect(3, 3, 18, 18);
        Pen b = p; b.c = blue;
        b.line(11, 13, 18, 6);
        b.arrowHead(18, 6, 1, -1);
        break;
    }
    case Icon::Mesh: {
        // a faceted dome made of triangles, one facet in blue
        p.line(3, 20, 21, 20);
        p.line(3, 20, 7, 9); p.line(7, 9, 12, 4); p.line(12, 4, 17, 9); p.line(17, 9, 21, 20);
        p.line(7, 9, 17, 9); p.line(3, 20, 12, 9); p.line(12, 9, 21, 20); p.line(12, 4, 12, 9);
        Pen b = p; b.c = blue;
        b.tri(12, 9, 3, 20, 21, 20);
        break;
    }
    case Icon::Interference: {
        // two overlapping boxes, the part they share filled in red
        p.rect(3, 4, 12, 12);
        p.rect(9, 9, 12, 12);
        p.fillRect(9.8f, 9.8f, 4.4f, 5.4f, Color{214, 64, 52, 255});
        break;
    }
    case Icon::Motion: {
        // a hinge: a fixed plate and a swinging plate, the swing shown by a blue arc with an arrow
        p.line(4, 20, 20, 20);
        p.line(4, 20, 14, 7);
        p.fillCircle(4, 20, 1.8f);
        Pen b = p; b.c = blue;
        b.arc(4, 20, 13, 290, 350);
        b.arrowHead(16.2f, 9.5f, 0.6f, -0.8f);
        break;
    }
    case Icon::Hinge: {
        // a door hinge seen from the front: two leaves with screw holes, the knuckles in blue
        p.rect(2, 5, 8, 14);
        p.rect(14, 5, 8, 14);
        p.fillCircle(6, 9, 1.1f); p.fillCircle(6, 15, 1.1f);
        p.fillCircle(18, 9, 1.1f); p.fillCircle(18, 15, 1.1f);
        Pen b = p; b.c = blue;
        b.rect(10, 3, 4, 5); b.rect(10, 10, 4, 4); b.rect(10, 16, 4, 5);
        break;
    }
    case Icon::Play: {
        // a play triangle with a small swinging arc above it
        Pen b = p; b.c = blue;
        b.tri(8, 6, 8, 20, 19, 13);
        p.arc(12, 13, 10.5f, 200, 340);
        break;
    }
    // Sketch rules: grey geometry, the rule itself in blue
    case Icon::Coincident: {
        // two lines whose ends meet in a blue dot
        p.line(3, 19, 12, 10); p.line(12, 10, 21, 16);
        Pen b = p; b.c = blue;
        b.fillCircle(12, 10, 2.6f);
        break;
    }
    case Icon::Tangent: {
        // a circle with a straight line just touching it
        p.circle(11, 13, 6.5f);
        Pen b = p; b.c = blue;
        b.line(2, 6.5f, 22, 6.5f);
        break;
    }
    case Icon::Parallel: {
        p.line(4, 19, 14, 5);
        Pen b = p; b.c = blue;
        b.line(10, 19, 20, 5);
        break;
    }
    case Icon::Perpendicular: {
        p.line(4, 20, 20, 20);
        Pen b = p; b.c = blue;
        b.line(12, 20, 12, 4);
        p.line(12, 15, 17, 15); p.line(17, 15, 17, 20);
        break;
    }
    case Icon::HorizVert: {
        // a line laid flat and one stood upright
        Pen b = p; b.c = blue;
        b.line(3, 18, 15, 18);
        b.line(19, 4, 19, 20);
        p.fillCircle(3, 18, 1.6f); p.fillCircle(15, 18, 1.6f);
        p.fillCircle(19, 4, 1.6f); p.fillCircle(19, 20, 1.6f);
        break;
    }
    case Icon::Equal: {
        p.line(3, 6, 13, 6); p.line(11, 18, 21, 18);
        Pen b = p; b.c = blue;
        b.line(15, 9, 21, 9); b.line(15, 13, 21, 13);
        break;
    }
    case Icon::Concentric: {
        p.circle(12, 12, 9);
        Pen b = p; b.c = blue;
        b.circle(12, 12, 4.5f);
        b.fillCircle(12, 12, 1.4f);
        break;
    }
    case Icon::Midpoint: {
        p.line(3, 16, 21, 16);
        p.line(3, 13, 3, 19); p.line(21, 13, 21, 19);
        Pen b = p; b.c = blue;
        b.tri(12, 12, 8.5f, 18, 15.5f, 18);
        b.line(12, 4, 12, 11);
        break;
    }
    case Icon::Symmetric: {
        // two dots mirrored across a dashed centre line
        Pen b = p; b.c = blue;
        b.line(12, 2, 12, 6); b.line(12, 9, 12, 13); b.line(12, 16, 12, 20);
        p.fillCircle(5, 11, 2.2f); p.fillCircle(19, 11, 2.2f);
        p.line(7, 11, 10, 11); p.line(14, 11, 17, 11);
        break;
    }
    case Icon::Fix: {
        // a padlock
        Pen b = p; b.c = blue;
        b.arc(12, 10, 4.5f, 180, 360);
        b.line(7.5f, 10, 7.5f, 12); b.line(16.5f, 10, 16.5f, 12);
        p.rect(5, 12, 14, 9);
        p.fillCircle(12, 16, 1.4f);
        break;
    }
    case Icon::Search: {
        // a magnifying glass
        p.circle(10, 10, 6);
        p.line(14.5f, 14.5f, 20.5f, 20.5f);
        break;
    }
    case Icon::Combine: {
        // two overlapping boxes, the shared part in blue
        p.rect(3, 3, 12, 12);
        Pen b = p; b.c = blue;
        b.rect(9, 9, 12, 12);
        b.fillRect(9, 9, 6, 6, Fade(blue, 0.5f));
        break;
    }
    case Icon::Move: {
        // four arrows out of a centre
        p.line(12, 3, 12, 21); p.line(3, 12, 21, 12);
        p.line(12, 3, 9, 6); p.line(12, 3, 15, 6); p.line(12, 21, 9, 18); p.line(12, 21, 15, 18);
        p.line(3, 12, 6, 9); p.line(3, 12, 6, 15); p.line(21, 12, 18, 9); p.line(21, 12, 18, 15);
        break;
    }
    case Icon::Render: {
        // a lit ball on a floor, with its shadow and a light above
        if (tinted) { Pen f = p; f.c = Fade(soft, 0.35f); f.fillCircle(11, 12, 6); }
        p.circle(11, 12, 6);
        Pen b = p; b.c = blue;
        b.fillCircle(9, 10, 1.6f);      // highlight
        p.line(3, 20, 21, 20);
        Pen sh = p; sh.c = Fade(p.c, 0.45f);
        sh.line(12, 20, 19, 20); sh.line(13, 21.5f, 18, 21.5f);
        b.line(19, 2, 19, 5); b.line(17.5f, 3.5f, 20.5f, 3.5f);
        break;
    }
    case Icon::Material: {
        // a shaded ball: dark side, light side, a sharp highlight
        p.circle(12, 12, 8);
        p.arc(12, 12, 5.5f, 200, 340);
        Pen b = p; b.c = blue;
        b.fillCircle(9, 8.5f, 2.0f);
        break;
    }
    case Icon::Drawing: {
        // a sheet of paper with two views and a title block in the corner
        if (tinted) p.fillRect(3, 5, 18, 14, Fade(soft, 0.35f));
        p.rect(3, 5, 18, 14);
        Pen b = p; b.c = blue;
        b.rect(5, 7, 5, 4); b.rect(5, 13, 5, 4); b.rect(12, 7, 3, 4);
        p.line(13, 15, 21, 15); p.line(13, 15, 13, 19);
        break;
    }
    case Icon::Dimension: {
        // a dimension: two extension lines, the line between them with arrows, a number above
        p.line(4, 8, 4, 20); p.line(20, 8, 20, 20);
        Pen b = p; b.c = blue;
        b.line(5, 16, 19, 16);
        b.arrowHead(5, 16, -1, 0); b.arrowHead(19, 16, 1, 0);
        b.line(9, 6, 9, 12); b.line(13, 6, 15, 6); b.line(15, 6, 13, 12);
        break;
    }
    case Icon::Section: {
        // a box cut in half, the cut face in blue
        p.line(4, 9, 12, 5); p.line(12, 5, 20, 9); p.line(4, 9, 4, 18); p.line(4, 18, 12, 22);
        p.line(12, 22, 12, 13); p.line(4, 9, 12, 13);
        Pen b = p; b.c = blue;
        b.line(12, 13, 20, 9); b.line(20, 9, 20, 18); b.line(20, 18, 12, 22); b.line(12, 13, 12, 22);
        b.line(12, 17, 20, 13);
        break;
    }
    case Icon::Project: {
        // a face up high, dropped (arrows) onto the sketch line below
        p.line(5, 6, 19, 6); p.line(5, 6, 8, 3); p.line(19, 6, 22, 3); p.line(8, 3, 22, 3);
        Pen b = p; b.c = blue;
        b.line(4, 20, 20, 20);
        p.line(9, 9, 9, 16); p.line(7, 14, 9, 16); p.line(11, 14, 9, 16);
        p.line(15, 9, 15, 16); p.line(13, 14, 15, 16); p.line(17, 14, 15, 16);
        break;
    }
    case Icon::Offset: {
        p.rect(8, 8, 8, 8);
        Pen b = p; b.c = blue;
        b.arc(8, 8, 4, 180, 270); b.arc(16, 8, 4, 270, 360); b.arc(16, 16, 4, 0, 90); b.arc(8, 16, 4, 90, 180);
        b.line(8, 4, 16, 4); b.line(20, 8, 20, 16); b.line(16, 20, 8, 20); b.line(4, 16, 4, 8);
        break;
    }
    case Icon::Bulb:
    {
        // a light bulb: glass, collar and base; lit bulbs get a warm fill
        if (which == Icon::Bulb && tinted) DrawCircleV(p.p(12, 10), 6.5f * s, Color{255, 206, 70, 255});
        p.arc(12, 10, 6.5f, 135, 405);
        p.line(7.4f, 14.6f, 9, 17); p.line(16.6f, 14.6f, 15, 17);
        p.line(9, 17, 15, 17); p.line(9.5f, 19.5f, 14.5f, 19.5f); p.line(10.5f, 22, 13.5f, 22);
        break;
    }
    default: break;  // filled only
    case Icon::Cut:
        if (tinted) p.fillRect(4, 4, 16, 16, Fade(tint, 0.18f));
        p.rect(4, 4, 16, 16);
        { Pen rr = p; rr.c = {210, 60, 50, 255}; rr.line(8, 12, 16, 12); }
        break;
    }
}

}  // namespace ui
