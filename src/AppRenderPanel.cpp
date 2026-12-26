// The settings of the RENDER workspace: the panel on the right with its five tabs, and the window with a finished picture.
// How the pictures are made is in AppRender.cpp.
//
// Ids of the panel: fields 9900-9909, tips 9920-9949 and 990000 + material.

#include "RenderView.h"

#include "Ui.h"

#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace ui;

namespace {
constexpr float kTabRow = 26;
const char* const kTabNames[] = {"Material", "Decals", "Scene", "Camera", "Picture"};
constexpr int kTabCount = 5;

std::string hexOf(Color c) {
    char b[8];
    std::snprintf(b, sizeof(b), "%02X%02X%02X", c.r, c.g, c.b);
    return b;
}
bool hexTo(std::string s, Color& c) {
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    if (s.size() != 6 || s.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
    const unsigned v = (unsigned)std::strtoul(s.c_str(), nullptr, 16);
    c = {(unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v, 255};
    return true;
}
std::string howLong(double s) {
    char b[32];
    if (s < 90) std::snprintf(b, sizeof(b), "%.0f s", s);
    else std::snprintf(b, sizeof(b), "%.0f min", s / 60);
    return b;
}
// The biggest rectangle of this shape inside r
Rectangle fitted(Rectangle r, float w, float h) {
    if (w <= 0 || h <= 0) return r;
    const float k = std::min(r.width / w, r.height / h);
    return {std::round(r.x + (r.width - w * k) / 2), std::round(r.y + (r.height - h * k) / 2), std::round(w * k), std::round(h * k)};
}
Rectangle windowRect() {
    return {0, (float)kToolbarH, ui::screenW() - kRenderPanelW, ui::screenH() - kToolbarH - kStatusBarH};
}
void putPicture(const Texture2D& t, Rectangle r) { DrawTexturePro(t, {0, 0, (float)t.width, (float)t.height}, r, {0, 0}, 0, WHITE); }
}  // namespace

bool App::renderPanelHit() const {
    if (!m_renderWs) return false;
    const Vector2 m = GetMousePosition();
    if (m_rgpu && m_rgpu->bigOpen && CheckCollisionPointRec(m, windowRect())) return true;
    return m_renderDragMat >= 0 || (m.x > ui::screenW() - kRenderPanelW && m.y > kToolbarH);
}

bool App::renderWindowOpen() const { return m_rgpu && m_rgpu->bigOpen; }

std::string App::renderHint() const {
    if (m_build.empty) return "Make a part in DESIGN first.";
    if (m_rgpu && m_rgpu->bigOpen) return "Brightness and colours in the Camera tab change this picture too. Esc closes it.";
    if (m_renderPlace == RenderPlace::Decal) return "Click the face the picture goes on. Esc: cancel.";
    if (m_renderPlace == RenderPlace::Focus) return "Click the point of the part that should be sharp. Esc: cancel.";
    if (m_renderTab == 1) return m_decal >= 0 ? "Drag the decal over its face, or change it in the panel. Del removes it." : "Click a decal to change it, or add one in the panel.";
    if (m_renderPickFaces) return m_renderFaces.empty() ? "Click a face, then a material. Or drag a material onto the face." : "Pick a material for the chosen faces. Shift+click adds faces, Esc clears.";
    return m_selBodies.empty() ? "Click a body, then a material. Or drag a material onto the part. No body picked = every body."
                               : "Pick a material for the chosen bodies. Shift+click adds bodies, Esc clears.";
}

void App::showRenderTab(int tab) {
    if (tab == m_renderTab) return;
    m_renderTab = tab;
    m_renderShift = 0;
    m_renderColour = 0;
    m_renderSlider = -1;
    if (m_focusField >= 9900 && m_focusField <= 9909) m_focusField = -1;
}

// A colour: a square with how strong and how light, a strip with all colours, and the number for those who have one.
bool App::renderColour(Color& c, float x, float& y, float w) {
    const float sh = 104, strip = 16;
    const Rectangle sq = {x, y, w - strip - 8, sh}, hs = {x + w - strip, y, strip, sh};
    const Vector2 mouse = GetMousePosition();
    bool changed = false;
    Vector3 now = ColorToHSV(c);
    if (now.y > 0.001f && now.z > 0.001f && !ColorIsEqual(ColorFromHSV(m_renderHsv.x, m_renderHsv.y, m_renderHsv.z), c)) m_renderHsv = now;
    else if (std::fabs(now.y - m_renderHsv.y) > 0.02f || std::fabs(now.z - m_renderHsv.z) > 0.02f) m_renderHsv = {m_renderHsv.x, now.y, now.z};  // (a grey has no hue: keep the one before)
    const Color full = ColorFromHSV(m_renderHsv.x, 1, 1);
    DrawRectangleGradientEx(sq, WHITE, WHITE, full, full);
    DrawRectangleGradientV((int)sq.x, (int)sq.y, (int)sq.width, (int)sq.height, Color{0, 0, 0, 0}, BLACK);
    for (int i = 0; i < 6; i++) DrawRectangleGradientEx({hs.x, hs.y + i * sh / 6, strip, sh / 6 + 0.5f}, ColorFromHSV(i * 60.0f, 1, 1), ColorFromHSV((i + 1) * 60.0f, 1, 1), ColorFromHSV((i + 1) * 60.0f, 1, 1), ColorFromHSV(i * 60.0f, 1, 1));
    DrawRectangleLinesEx(sq, 1, col::border);
    DrawRectangleLinesEx(hs, 1, col::border);
    const Vector2 at = {sq.x + m_renderHsv.y * sq.width, sq.y + (1 - m_renderHsv.z) * sh};
    DrawRectangleLinesEx({at.x - 5, at.y - 5, 10, 10}, 1, BLACK);
    DrawRectangleLinesEx({at.x - 4, at.y - 4, 8, 8}, 1, WHITE);
    const float hy = hs.y + m_renderHsv.x / 360 * sh;
    DrawRectangleLinesEx({hs.x - 2, hy - 3, strip + 4, 6}, 1, col::text);
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed && !m_menuClickTaken) {
        const int part = CheckCollisionPointRec(mouse, sq) ? 90 : CheckCollisionPointRec(mouse, hs) ? 91 : -1;
        if (part > 0) { m_renderSlider = part; m_mouseUsed = true; beginChange(); }
    }
    if (m_renderSlider == 90 || m_renderSlider == 91) {
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_renderSlider = -1;
        else {
            if (m_renderSlider == 90) { m_renderHsv.y = std::clamp((mouse.x - sq.x) / sq.width, 0.0f, 1.0f); m_renderHsv.z = 1 - std::clamp((mouse.y - sq.y) / sh, 0.0f, 1.0f); }
            else m_renderHsv.x = std::clamp((mouse.y - hs.y) / sh, 0.0f, 0.999f) * 360;
            const Color n = ColorFromHSV(m_renderHsv.x, m_renderHsv.y, m_renderHsv.z);
            if (!ColorIsEqual(n, c)) { c = n; changed = true; }
        }
    }
    y += sh + 6;
    text("Hex", x, y + 4, 14, col::subtle);
    if (m_focusField != 9900) m_renderHex = hexOf(c);
    if (textField(9900, {x + w - kFieldW, y, kFieldW, 24}, m_renderHex)) {
        Color n;
        if (hexTo(m_renderHex, n) && !ColorIsEqual(n, c)) {
            if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
            c = n;
            changed = true;
        }
    }
    y += kRowH;
    if (changed) m_dirty = true;
    return changed;
}

void App::drawRenderPanel() {
    RenderGpu& g = *m_rgpu;
    const Rectangle r = {ui::screenW() - kRenderPanelW, (float)kToolbarH, kRenderPanelW, ui::screenH() - kToolbarH - kStatusBarH};
    const Vector2 mouse = GetMousePosition();
    DrawRectangleRec(r, col::panel);
    DrawLine((int)r.x, (int)r.y, (int)r.x, (int)(r.y + r.height), col::border);
    titleBar({r.x + 1, r.y + 1, r.width - 2, 24}, "RENDER");
    if (!m_build.empty && m_renderRefine && g.viewStarted) {
        const std::string p = g.view.done() ? "Done" : "Tracing  " + std::to_string((int)(g.view.progress() * 100)) + " %";
        text(p, r.x + r.width - 12 - textWidth(p, 12), r.y + 6, 12, col::subtle);
    }
    auto clicked = [&](Rectangle b) { return CheckCollisionPointRec(mouse, b) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed && !m_menuClickTaken; };

    // ---- tabs ----
    const float tw = (r.width - 1) / kTabCount;
    for (int t = 0; t < kTabCount; t++) {
        const Rectangle b = {r.x + 1 + t * tw, r.y + 25, tw, kTabRow};
        const bool on = t == m_renderTab, hover = CheckCollisionPointRec(mouse, b);
        if (on || hover) DrawRectangleRec(b, on ? col::field : col::hover);
        if (on) DrawRectangleRec({b.x, b.y + kTabRow - 2, b.width, 2}, col::accent);
        textCentered(kTabNames[t], b, 12, on ? col::text : col::subtle, on ? Weight::Bold : Weight::Regular);
        if (clicked(b)) { m_mouseUsed = true; showRenderTab(t); }
    }
    DrawLine((int)r.x + 1, (int)(r.y + 25 + kTabRow), (int)(r.x + r.width), (int)(r.y + 25 + kTabRow), col::border);

    // in a low window the settings scroll under the tabs
    const Rectangle in = {r.x + 1, r.y + 26 + kTabRow, r.width - 1, r.height - 26 - kTabRow};
    const float over = std::max(0.0f, m_renderTall - in.height);
    if (CheckCollisionPointRec(mouse, in) && m_menuOpen < 0) m_renderShift -= GetMouseWheelMove() * 60;
    m_renderShift = std::clamp(m_renderShift, 0.0f, over);
    if (over > 0) {
        const float h = in.height * in.height / m_renderTall;
        DrawRectangleRec({r.x + r.width - 4, in.y + (in.height - h) * m_renderShift / over, 3, h}, col::faint);
    }
    clipPanel({in.x, in.y, in.width - 5, in.height});
    const float top = in.y + 10 - m_renderShift, x = r.x + 12, w = r.width - 24;
    float y = top;
    RenderScene& s = m_doc.render;

    // ---- rows ----
    auto label = [&](const char* t) { text(t, x, y + 4, 14, col::subtle); };
    const Rectangle none{};
    auto box = [&]() { return Rectangle{x + w - kFieldW, y, kFieldW, 24}; };
    auto drop = [&](const char* name, const std::vector<std::string>& opts, int v) {
        label(name);
        const int n = dropAt(name, box(), opts, v);
        y += kRowH;
        return n;
    };
    auto dropTo = [&](const char* name, const std::vector<std::string>& opts, int& v) {
        const int n = drop(name, opts, v);
        if (n == v) return false;
        beginChange();
        v = n;
        return true;
    };
    auto tick = [&](const char* name, bool v) {
        label(name);
        const Rectangle b = {x + w - kFieldW, y + 4, 16, 16}, row = {x, y, w, 24};
        tickBox(b, v, CheckCollisionPointRec(mouse, row));
        const bool hit = clicked(row);
        if (hit) m_mouseUsed = true;
        y += kRowH;
        return hit;
    };
    // a slider; `now` true only while it is being dragged to another value. Double click: back to `normal`.
    auto slide = [&](int id, const char* name, float& v, float lo, float hi, const char* fmt, float normal, bool usable = true) {
        label(name);
        char buf[32];
        std::snprintf(buf, sizeof(buf), fmt, v);
        if (usable) text(buf, x + w - textWidth(buf, 13), y + 5, 13, col::text);
        const Rectangle track = {x + 104, y + 10, w - 104 - 54, 4}, hit = {track.x - 6, y, track.width + 12, 24};
        bool changed = false;
        if (usable && clicked(hit)) {
            m_mouseUsed = true;
            beginChange();
            static double last = -1;
            static int lastId = -1;
            if (lastId == id && GetTime() - last < 0.3) { v = normal; changed = true; lastId = -1; }
            else { m_renderSlider = id; last = GetTime(); lastId = id; }
        }
        if (m_renderSlider == id) {
            if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_renderSlider = -1;
            else {
                const float n = lo + std::clamp((mouse.x - track.x) / track.width, 0.0f, 1.0f) * (hi - lo);
                if (n != v) { v = n; changed = true; }
            }
        }
        ui::slider(track, std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f), m_renderSlider == id, usable);
        y += kRowH;
        if (changed) m_dirty = true;
        return changed;
    };
    auto number = [&](int id, const char* name, float& v, float lo, float hi) {
        label(name);
        float n = v;
        m_fieldTarget = nullptr;
        const bool changed = numberField(id, box(), n) && std::clamp(n, lo, hi) != v;
        m_hasPendingExpr = false;
        y += kRowH;
        if (!changed) return false;
        if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
        v = std::clamp(n, lo, hi);
        m_dirty = true;
        return true;
    };
    auto swatch = [&](int id, const char* name, Color c, bool usable = true) {
        label(name);
        const Rectangle b = box();
        DrawRectangleRec(b, usable ? c : col::panel);
        DrawRectangleLinesEx(b, m_renderColour == id ? 2.0f : 1.0f, m_renderColour == id ? col::accent : usable && CheckCollisionPointRec(mouse, b) ? col::text : col::border);
        if (usable && clicked(b)) { m_mouseUsed = true; m_renderColour = m_renderColour == id ? 0 : id; m_renderHsv = ColorToHSV(c); if (m_focusField == 9900) m_focusField = -1; }
        y += kRowH;
    };
    auto note = [&](const std::string& t, Color c) {  // broken into lines
        std::string line, word;
        auto put = [&]() { text(line, x, y, 13, c); y += 17; line.clear(); };
        for (size_t i = 0; i <= t.size(); i++) {
            if (i < t.size() && t[i] != ' ') { word += t[i]; continue; }
            if (!line.empty() && textWidth(line + " " + word, 13) > w) put();
            line += (line.empty() ? "" : " ") + word;
            word.clear();
        }
        put();
        y += 6;
    };
    auto heading = [&](const char* t) {
        y += 4;
        DrawLine((int)r.x + 1, (int)y - 4, (int)(r.x + r.width - 1), (int)y - 4, col::ribbonLine);
        text(t, x, y + 2, 12, col::subtle, Weight::Bold);
        y += 22;
    };

    if (m_renderTab == 0) {
        // ================= materials =================
        const int to = drop("Apply to", {"Bodies", "Faces"}, m_renderPickFaces);
        if (to != (int)m_renderPickFaces) {
            m_renderPickFaces = to == 1;
            m_renderColour = 0;
            m_selBodies.clear();
            m_renderFaces.clear();
        }
        // what is picked now, and what it is made of
        int now = -1;
        bool same = true;
        const RenderTweak* tweak = nullptr;
        static const RenderTweak plain;
        int first = -1;  // a body, for its colour
        std::vector<int> bodies;
        auto see = [&](int m, const RenderTweak& t) {
            if (now >= 0 && now != m) same = false;
            if (now < 0) { now = m; tweak = &t; }
        };
        auto bodyLook = [&](int b) {
            auto m = s.materials.find(b);
            auto t = s.tweaks.find(b);
            if (first < 0) first = b;
            see(m == s.materials.end() ? rnd::kDefaultMaterial : m->second, t == s.tweaks.end() ? plain : t->second);
        };
        std::string who;
        if (m_renderPickFaces) {
            for (const RenderPick& p : m_renderFaces) {
                if (first < 0) first = p.body;
                if (const RenderFace* f = renderFaceOf(p)) see(f->material, f->tweak);
                else bodyLook(p.body);
            }
            who = m_renderFaces.empty() ? "No face picked" : m_renderFaces.size() == 1 ? "Face of " + m_doc.bodyName(first) : std::to_string(m_renderFaces.size()) + " faces";
        } else {
            for (int b : m_build.bodyIds) if (m_selBodies.empty() || m_selBodies.count(b)) { bodies.push_back(b); bodyLook(b); }
            who = m_selBodies.empty() ? "Every body" : bodies.size() == 1 ? m_doc.bodyName(bodies[0]) : std::to_string(bodies.size()) + " bodies";
        }
        text(fit(who, w, 14, Weight::Bold), x, y + 2, 14, col::text, Weight::Bold);
        y += 20;
        text(now < 0 ? "Click a face of the part" : same ? rnd::material(now).name : "Different materials", x, y + 2, 14, col::subtle);
        y += 26;
        // (rows that mean nothing now are grey instead of gone, so the library below stays where it is)
        {
            const bool known = now >= 0 && same;
            const rnd::Material& m = rnd::material(known ? now : rnd::kDefaultMaterial);
            RenderTweak t = known ? *tweak : RenderTweak{};
            Color shown = t.colour.a ? t.colour : rnd::shownColour(m, m_doc.bodyColor(first), col::part);
            float gloss = (1 - (t.rough >= 0 ? t.rough : m.rough)) * 100;
            bool changed = false;
            if (!known) m_renderColour = 0;
            swatch(1, "Colour", shown, known);
            if (m_renderColour == 1 && renderColour(shown, x, y, w)) { t.colour = shown; changed = true; }
            if (slide(1, "Gloss", gloss, 0, 100, "%.0f %%", (1 - m.rough) * 100, known)) { t.rough = std::fabs(gloss - (1 - m.rough) * 100) < 0.01f ? -1 : 1 - gloss / 100; changed = true; }
            if (slide(2, "Pattern size", t.scale, 0.2f, 5, "x %.2f", 1, known && m.pattern != rnd::kPlain && m.pattern != rnd::kGlass)) changed = true;
            bool own = false;
            if (m_renderPickFaces) for (const RenderPick& p : m_renderFaces) own = own || renderFaceOf(p);
            if (m_renderPickFaces ? button(box(), "Same as the body", false, own) : button(box(), "Set back", false, known && t.used())) {
                beginChange();
                m_renderColour = 0;
                if (m_renderPickFaces) dropRenderFaces(m_renderFaces);
                else { t = {}; changed = true; }
            }
            y += kRowH + 2;
            if (changed) {
                if (m_renderPickFaces) {
                    const std::vector<RenderPick> faces = m_renderFaces;
                    ownRenderFaces(faces);
                    for (const RenderPick& p : faces) if (RenderFace* f = renderFaceOf(p)) f->tweak = t;
                } else
                    for (int b : bodies) { if (t.used()) s.tweaks[b] = t; else s.tweaks.erase(b); }
                m_dirty = true;
            }
        }

        heading("LIBRARY");
        icon(Icon::Search, {x + 4, y + 4, 16, 16}, col::subtle);
        label("");
        {
            const Rectangle b = {x + 24, y, w - 24, 24};
            textField(9901, b, m_renderSearch);
            if (m_renderSearch.empty() && m_focusField != 9901) text("Search, like oak or blue metal", b.x + 8, b.y + 5, 13, col::faint);
            else if (!m_renderSearch.empty() && closeButton({b.x + b.width - 22, b.y + 1, 21, 22})) { m_renderSearch.clear(); m_focusField = -1; }
            y += kRowH;
        }
        {
            std::vector<std::string> names = {"All"};
            names.insert(names.end(), rnd::groups().begin(), rnd::groups().end());
            m_renderGroup = drop("Kind", names, m_renderGroup);
        }
        const int cols = 5;
        const float gap = 4, cell = std::floor((w - (cols - 1) * gap) / cols);
        int n = 0, hoverMat = -1;
        const std::string group = m_renderGroup > 0 ? rnd::groups()[m_renderGroup - 1] : "";
        for (int m = 0; m < rnd::kMaterialCount; m++) {
            const rnd::Material& mt = rnd::material(m);
            if (!group.empty() && group != mt.group) continue;
            if (!rnd::matches(mt, m_renderSearch)) continue;
            const Rectangle c = {x + (n % cols) * (cell + gap), y + (n / cols) * (cell + gap), cell, cell};
            n++;
            if (c.y + cell < in.y || c.y > in.y + in.height) continue;
            const bool hover = CheckCollisionPointRec(mouse, c), used = same && now == m;
            DrawRectangleRec(c, col::field);
            if (g.balls.id && m < g.ballsShown) DrawTexturePro(g.balls, {(float)(m % kBallCols * kBall), (float)(m / kBallCols * kBall), (float)kBall, (float)kBall}, c, {0, 0}, 0, WHITE);
            else DrawRectangleRec({c.x + cell * 0.2f, c.y + cell * 0.2f, cell * 0.6f, cell * 0.6f}, mt.base);  // its picture is being made
            DrawRectangleLinesEx(c, used ? 2.0f : 1.0f, used ? col::accent : hover ? col::text : col::border);
            if (!hover || m_renderDragMat >= 0) continue;
            hoverMat = m;
            setTip(990000 + m, c, mt.name, m_renderPickFaces ? "Click: put it on the chosen faces. Or drag it onto a face." : m_selBodies.empty() ? "Click: put it on every body. Or drag it onto one." : "Click: put it on the chosen bodies. Or drag it onto one.");
            if (clicked(c)) { m_mouseUsed = true; m_renderDragMat = m; m_renderDragFrom = mouse; m_renderDragged = false; }
        }
        (void)hoverMat;
        if (!n) { text("Nothing like that here", x, y + 4, 14, col::subtle); y += kRowH; }
        y += (n + cols - 1) / cols * (cell + gap) + 4;
    } else if (m_renderTab == 1) {
        // ================= decals =================
        if (button({x, y, w, 28}, m_renderPlace == RenderPlace::Decal ? "Click a face of the part..." : "Add a picture...", m_renderPlace == RenderPlace::Decal, !m_build.empty)) {
            if (m_renderPlace == RenderPlace::Decal) { m_renderPlace = RenderPlace::None; m_decalNew = {}; }
            else later([this] { addDecal(); });
        }
        y += 36;
        if (s.decals.empty()) note("A logo or a label on a face: PNG, JPG or BMP. What is see-through in the picture stays see-through.", col::subtle);
        int remove = -1;
        for (int i = 0; i < (int)s.decals.size(); i++) {
            const Rectangle b = {x - 4, y, w + 8, 40};
            const bool hover = CheckCollisionPointRec(mouse, b);
            if (i == m_decal || hover) DrawRectangleRec(b, i == m_decal ? col::accentSoft : col::hover);
            const Color ink = i == m_decal ? col::onAccent : col::text;
            const Rectangle pic = {x, y + 4, 32, 32};
            DrawRectangleRec(pic, col::field);
            if (i < (int)g.pics.size() && g.pics[i].tex.id) putPicture(g.pics[i].tex, fitted(pic, (float)g.pics[i].w, (float)g.pics[i].h));
            DrawRectangleLinesEx(pic, 1, col::border);
            const size_t at = s.faces.size() + i;
            const bool lost = at < m_build.lookFaces.size() && !m_build.lookFaces[at].found;
            text(fit(s.decals[i].name, w - 70, 14), x + 40, y + 5, 14, ink);
            text(fit(lost ? "Its face is gone" : "On " + m_doc.bodyName(s.decals[i].body), w - 70, 12), x + 40, y + 21, 12, lost ? col::error : i == m_decal ? col::onAccent : col::subtle);
            if (closeButton({b.x + b.width - 26, y + 9, 22, 22})) remove = i;
            else if (clicked(b)) { m_mouseUsed = true; if (m_decal != i) m_focusField = -1; m_decal = i; }
            y += 42;
        }
        if (m_decal >= 0 && m_decal < (int)s.decals.size()) {
            RenderDecal& d = s.decals[m_decal];
            heading("THIS DECAL");
            number(9902, "Width", d.width, 0.1f, 100000);
            number(9903, "Turn", d.turn, -36000, 36000);
            number(9904, "Move right", d.move.x, -100000, 100000);
            number(9905, "Move up", d.move.y, -100000, 100000);
            slide(20, "Opacity", d.opacity, 0, 100, "%.0f %%", 100);
            if (tick("Mirrored", d.mirrored)) { beginChange(); d.mirrored = !d.mirrored; }
            note("Drag it over its face in the view.", col::subtle);
        }
        if (remove >= 0) removeDecal(remove);
    } else if (m_renderTab == 2) {
        // ================= surroundings =================
        std::vector<std::string> names;
        for (int i = 0; i < rnd::kEnvCount; i++) names.push_back(rnd::kEnvNames[i]);
        if (!s.ownData.empty()) names.push_back(s.ownName.empty() ? "Own picture" : s.ownName);
        dropTo("Light", names, s.env);
        if (button({x + w - kFieldW, y, kFieldW, 24}, "Own HDR picture...")) later([this] { loadSurroundings(); });
        if (CheckCollisionPointRec(mouse, {x + w - kFieldW, y, kFieldW, 24}))
            setTip(9920, {x + w - kFieldW, y, kFieldW, 24}, "Own surroundings", "A picture of a whole room or place, as a Radiance .hdr file.\nIt lights the part and shows in its reflections.");
        y += kRowH + 4;
        slide(3, "Light turn", s.lightTurn, 0, 360, "%.0f\xC2\xB0", 80);
        if (s.env != rnd::kEnvFile) {  // (a photo has its own light)
            slide(4, "Light height", s.lightHeight, 5, 89, "%.0f\xC2\xB0", 50);
            slide(5, "Soft shadows", s.softness, 0, 1, "%.2f", 0.45f);
        }
        heading("BEHIND THE PART");
        dropTo("Backdrop", {"Surroundings", "Plain", "One colour", "See-through"}, s.back);
        if (s.back == rnd::kBackColour) {
            Color c = s.backColour;
            swatch(2, "Colour", c);
            if (m_renderColour == 2 && renderColour(c, x, y, w)) s.backColour = c;
        }
        if (tick("Floor", s.floor)) { beginChange(); s.floor = !s.floor; }
        if (s.floor) dropTo("Reflection", {"Off", "Soft", "Mirror"}, s.reflect);
        heading("THE PART");
        slide(6, "Round edges", s.edge, 0, 2, "%.2f mm", 0.2f);
        note("Sharp corners catch the light as if they were rounded a little, like on a real part. The part itself does not change.", col::subtle);
    } else if (m_renderTab == 3) {
        // ================= camera =================
        number(9908, "Lens (mm)", s.lens, 8, 400);
        note("Short lenses show more depth, long ones less, like a photo from far away. 29 is like the DESIGN workspace.", col::subtle);
        heading("OUT OF FOCUS");
        slide(7, "Blur", s.blur, 0, 100, "%.0f %%", 0);
        label("Sharp at");
        if (button(box(), m_renderPlace == RenderPlace::Focus ? "Click the part..." : s.focusSet ? "Picked point" : "Middle of the view", m_renderPlace == RenderPlace::Focus, !m_build.empty))
            m_renderPlace = m_renderPlace == RenderPlace::Focus ? RenderPlace::None : RenderPlace::Focus;
        y += kRowH;
        if (s.focusSet) {
            if (button(box(), "Back to the middle")) { beginChange(); s.focusSet = false; }
            y += kRowH;
        }
        heading("PICTURE");
        slide(8, "Brightness", s.brightness, 0.3f, 2.5f, "%.2f", 1);
        slide(9, "Contrast", s.contrast, -1, 1, "%.2f", 0);
        slide(10, "Warmth", s.warmth, -1, 1, "%.2f", 0);
        slide(11, "Colour", s.saturation, 0, 2, "%.2f", 1);
        note("Double-click a slider to set it back.", col::subtle);
    } else {
        // ================= picture =================
        dropTo("Size", std::vector<std::string>(rnd::kSizeNames, rnd::kSizeNames + rnd::kSizeCount), s.size);
        if (s.size == rnd::kSizeOwn) {
            float ow = (float)s.ownW, oh = (float)s.ownH;
            if (number(9906, "Width", ow, 16, 8192)) s.ownW = (int)ow;
            if (number(9907, "Height", oh, 16, 8192)) s.ownH = (int)oh;
        }
        dropTo("Quality", std::vector<std::string>(rnd::kQualityNames, rnd::kQualityNames + rnd::kQualityCount), s.quality);
        int pw, ph;
        rnd::sizeOf(s.size, GetScreenWidth(), GetScreenHeight(), pw, ph, s.ownW, s.ownH);
        note(std::to_string(pw) + " x " + std::to_string(ph) + ". " + (s.quality == 0 ? "Quick, with a little grain." : s.quality == 1 ? "Clean for most parts." : s.quality == 2 ? "For glass and dark scenes. Slower." : "As clean as it gets. Takes a while."), col::subtle);
        const bool busy = g.big.active() && !g.big.done();
        if (button({x, y, w, 30}, busy ? "Rendering..." : "Render  (R)", false, !m_build.empty && !busy)) later([this] { startRender(); });
        y += 36;
        if (button({x, y, (w - 6) / 2, 26}, "Gallery")) openGallery();
        if (button({x + (w + 6) / 2, y, (w - 6) / 2, 26}, "Save the view...", false, !m_build.empty)) later([this] { captureView(); });
        y += 34;
        if (busy) {
            const float p = g.big.progress();
            DrawRectangleRec({x, y, w, 6}, col::field);
            DrawRectangleRec({x, y, w * p, 6}, col::accent);
            y += 14;
            const Rectangle b = {x, y, w, 24};
            if (!g.bigOpen && button(b, "Show it")) { g.shown = -1; g.bigOpen = true; }
            y += kRowH;
        }
    }
    (void)none;
    m_renderTall = y - top + 14;
    unclipPanel();

    // ---- a material on its way from the library to the part ----
    if (m_renderDragMat >= 0) {
        if (Vector2Distance(mouse, m_renderDragFrom) > 6) m_renderDragged = true;
        const int m = m_renderDragMat;
        if (m_renderDragged && g.balls.id) {
            const Rectangle c = {mouse.x - 24, mouse.y - 24, 48, 48};
            DrawTexturePro(g.balls, {(float)(m % kBallCols * kBall), (float)(m / kBallCols * kBall), (float)kBall, (float)kBall}, c, {0, 0}, 0, WHITE);
            DrawRectangleLinesEx(c, 1, col::accent);
        }
        if (IsKeyPressed(KEY_ESCAPE)) m_renderDragMat = -1;
        else if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            m_renderDragMat = -1;
            if (!m_renderDragged) applyMaterial(m);
            else if (mouseInViewport()) dropMaterial(m);
        }
    }
    if (CheckCollisionPointRec(mouse, r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_mouseUsed = true;
}

// The window over the view with a render: the one being made, or one from the gallery.
void App::drawRenderWindow() {
    RenderGpu& g = *m_rgpu;
    if (!g.bigOpen) return;
    loadShots();
    const Rectangle r = windowRect();
    const Vector2 mouse = GetMousePosition();
    const bool now = g.shown < 0, busy = now && g.big.active() && !g.big.done();
    DrawRectangleRec(r, col::panel);
    const std::string name = now ? g.bigName : g.shots[g.shown].name;
    titleBar({r.x, r.y + 1, r.width, 24}, fit("RENDER  " + name, r.width - 60, 13, Weight::Bold));
    if (closeButton({r.x + r.width - 26, r.y + 2, 22, 22})) g.bigOpen = false;

    // the finished ones, at the bottom
    const float stripH = g.shots.empty() ? 0.0f : 76.0f, barH = 40;
    const Rectangle strip = {r.x, r.y + r.height - stripH, r.width, stripH};
    int open = -1;
    if (stripH > 0) {
        DrawRectangleRec(strip, col::strip);
        DrawLine((int)strip.x, (int)strip.y, (int)(strip.x + strip.width), (int)strip.y, col::border);
        const float tw = 96, th = 60, all = g.shots.size() * (tw + 6) + 10;
        if (CheckCollisionPointRec(mouse, strip)) m_shotShift -= GetMouseWheelMove() * 80;
        m_shotShift = std::clamp(m_shotShift, 0.0f, std::max(0.0f, all - strip.width));
        BeginScissorMode((int)(strip.x * scale()), (int)(strip.y * scale()), (int)(strip.width * scale()), (int)(strip.height * scale()));
        for (int i = 0; i < (int)g.shots.size(); i++) {
            const Rectangle c = {strip.x + 8 + i * (tw + 6) - m_shotShift, strip.y + 8, tw, th};
            if (c.x > strip.x + strip.width || c.x + tw < strip.x) continue;
            const bool hover = CheckCollisionPointRec(mouse, c), on = now ? g.bigSaved && g.shots[i].name == g.bigName : i == g.shown;
            DrawRectangleRec(c, col::field);
            if (g.shots[i].small.id) putPicture(g.shots[i].small, fitted(c, (float)g.shots[i].small.width, (float)g.shots[i].small.height));
            DrawRectangleLinesEx(c, on ? 2.0f : 1.0f, on ? col::accent : hover ? col::text : col::border);
            if (hover) {
                setTip(9921, c, g.shots[i].name.c_str(), nullptr);
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) { m_mouseUsed = true; open = i; }
            }
        }
        EndScissorMode();
    }
    // the picture itself
    const Rectangle bar = {r.x, r.y + r.height - stripH - barH, r.width, barH}, room = {r.x + 8, r.y + 33, r.width - 16, r.height - stripH - barH - 41};
    const Texture2D& t = now ? g.bigTex : g.shownTex;
    const float pw = now ? (float)g.bigW : (float)t.width, ph = now ? (float)g.bigH : (float)t.height;
    const Rectangle at = fitted(room, pw, ph);
    if (t.id) {
        for (int j = 0; j * 12 < at.height; j++)  // (seen through a picture without backdrop)
            for (int i = 0; i * 12 < at.width; i++)
                DrawRectangleRec({at.x + i * 12, at.y + j * 12, std::min(12.0f, at.width - i * 12), std::min(12.0f, at.height - j * 12)}, (i + j) % 2 ? Color{184, 184, 184, 255} : Color{158, 158, 158, 255});
        putPicture(t, at);
    } else {
        DrawRectangleRec(at, col::field);
        textCentered(busy ? "Getting ready..." : "No picture", at, 14, col::subtle);
    }
    DrawRectangleLinesEx(at, 1, col::border);

    // what can be done with it
    float bx = bar.x + 10;
    const float by = bar.y + 7;
    auto act = [&](const char* label, bool usable = true) {
        const float bw = textWidth(label, 13, Weight::Bold) + 26;
        const bool hit = button({bx, by, bw, 26}, label, false, usable);
        bx += bw + 6;
        return hit;
    };
    if (busy) {
        if (act("Stop here", t.id != 0)) g.big.finish();
        if (act("Cancel")) { stopRender(); return; }
    } else {
        if (act("Save as...", now ? g.bigSaved : true)) later([this] { saveShotAs(); });
        if (act("Delete", now ? g.bigSaved : true)) {
            int i = g.shown;
            if (now) for (int k = 0; k < (int)g.shots.size(); k++) if (g.shots[k].name == g.bigName) i = k;
            if (i >= 0 && i < (int)g.shots.size())
                askConfirm("Delete picture", "Delete " + g.shots[i].name + " for good?\nThis can't be undone.", "Delete", [this, i] { deleteShot(i); });
        }
    }
    std::string info = std::to_string(now ? g.bigW : g.shots[g.shown].w) + " x " + std::to_string(now ? g.bigH : g.shots[g.shown].h);
    if (busy) {
        const float p = std::max(0.0f, g.big.progress());
        const double gone = g.big.seconds();
        info = std::to_string((int)(p * 100)) + " %" + (p > 0.03f && gone > 1 ? "   about " + howLong(gone / p * (1 - p)) + " left" : "") + "   " + info;
        DrawRectangleRec({bar.x, bar.y, bar.width, 3}, col::field);
        DrawRectangleRec({bar.x, bar.y, bar.width * p, 3}, col::accent);
    } else if (now && g.big.done()) info += "   " + howLong(std::max(1.0, g.big.seconds()));
    if (textWidth(info, 13) < bar.x + bar.width - 12 - bx) text(info, bar.x + bar.width - 12 - textWidth(info, 13), by + 6, 13, col::subtle);
    if (open >= 0) openShot(open);
    if (CheckCollisionPointRec(mouse, r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_mouseUsed = true;
}
