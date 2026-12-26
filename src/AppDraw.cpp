// Drawing: the 3D view, the toolbar, the timeline, the properties panel and small widgets.

#include "App.h"
#include "Desktop.h"
#include "Render.h"
#include "GifWriter.h"
#include "Demos.h"
#include "AppFiles.h"
#include "FileDialog.h"
#include "SketchEdit.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <sstream>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace ui;

// References, so a theme change shows up right away.
static const Color& kBorder    = col::border;
static const Color& kText      = col::text;
static const Color& kSubtle    = col::subtle;
static const Color& kAccent    = col::accent;
static const Color& kSketch    = col::sketch;
static const Color& kOpenLine  = col::openLine;
static const Color  kConstruction = {190, 140, 80, 255};  // dashed helper lines
static const Color& kHighlight = col::highlight;
static const Color& kPartColor = col::part;
static const Color& kEdgeColor = col::edge;
static const Color& kError     = col::error;
static const Color  kSelectBlue = {70, 150, 255, 255};   // selected bodies are tinted with this
static const Color  kSelectEdge = {120, 200, 255, 255};  // ...and their edges drawn in this

// The old raylib-font calls, now drawn with Inter (slightly smaller sizes look right).
static void uiDrawText(const char* s, int x, int y, int size, Color c) {
    int fs = size >= 16 ? size - 3 : size - 1;
    ui::text(s, (float)x, (float)y + 1, fs, c);
}
static int uiMeasure(const char* s, int size) {
    int fs = size >= 16 ? size - 3 : size - 1;
    return (int)ui::textWidth(s, fs);
}

std::string fmt(float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

// ---------------------------------------------------------------------------
// Widgets
// ---------------------------------------------------------------------------
bool App::button(Rectangle r, const char* label, bool active, bool enabled) {
    Vector2 m = GetMousePosition();
    bool hover = enabled && CheckCollisionPointRec(m, r);
    // Flat push button: an outline, filled when it is the chosen one
    DrawRectangleRec(r, active ? col::accentSoft : hover ? col::hover : col::panel);
    DrawRectangleLinesEx(r, 1.0f, active ? col::accentSoft : hover ? col::subtle : enabled ? col::faint : col::border);
    textCentered(label, r, 13, active ? col::onAccent : enabled ? kText : col::faint, Weight::Bold);
    // (a click on an open list is not for the button under it)
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_menuClickTaken) {
        m_mouseUsed = true;
        return true;
    }
    return false;
}

// A cross without a frame: closes a panel, or removes the line it stands on.
bool App::closeButton(Rectangle r, bool enabled) {
    const bool hover = enabled && CheckCollisionPointRec(GetMousePosition(), r);
    if (hover) DrawRectangleRec(r, col::hover);
    cross(r, 8, hover ? col::text : enabled ? col::subtle : col::faint);
    if (!hover || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || m_menuClickTaken) return false;
    m_mouseUsed = true;
    return true;
}

bool App::numberField(int id, Rectangle r, float& value) {
    Vector2 m = GetMousePosition();
    bool hover = CheckCollisionPointRec(m, r);
    bool changed = false;
    // A formula stored for this number (typed earlier, like "width / 2"), if any.
    std::string key;
    std::map<std::string, std::string>* slot = exprSlot(m_doc, m_fieldTarget, key);
    const std::string kept = (slot && slot->count(key)) ? (*slot)[key] : std::string();
    const bool flip = shownFlipped(m_doc, m_fieldTarget);  // along user Y: shown with the other sign
    const std::string stored = flip ? flippedFormula(kept) : kept;
    if (flip) value = flipped(value);
    bool again = false;  // clicked while it was open already
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_menuClickTaken) {
        if (hover) {
            again = m_focusField == id && m_frame != m_focusFrame;
            if (m_focusField != id) {
                m_focusField = id;
                m_boxClickOf = id; m_boxClickTime = GetTime();
                m_fieldBuf   = stored.empty() ? fmt(value) : stored;
                m_fieldFresh = true;
                if (m_mode != Mode::EditFeature) m_fieldUndoTaken = false;
            }
            m_mouseUsed = true;
        } else if (m_focusField == id && m_frame != m_focusFrame) {
            m_focusField = -1;
            if (!m_fieldBad.empty()) message(m_fieldBad + ". It is still " + fmt(value) + ".");  // (OK waits for one more click)
        }
    }
    if (std::find(m_fieldOrder.begin(), m_fieldOrder.end(), id) == m_fieldOrder.end()) m_fieldOrder.push_back(id);
    const bool tabbedHere = m_fieldNext == id && m_focusField < 0;
    if (tabbedHere) {
        m_fieldNext  = -1;
        m_focusField = id;
        m_fieldBuf   = stored.empty() ? fmt(value) : stored;
        m_fieldFresh = true;
        if (m_mode != Mode::EditFeature) m_fieldUndoTaken = false;
    }
    bool focused = m_focusField == id;
    bool bad = false;
    m_hasPendingExpr = false;
    if (focused) {
        m_fieldBad.clear();
        // not the key that opened this field (like E for extrude)
        if (m_frame != m_focusFrame) typeText(id, m_fieldBuf, again ? GetMousePosition().x - r.x - 7 : -1, 15, false);
        if (!m_fieldFresh && !m_fieldBuf.empty() && m_fieldBuf != "-" && m_fieldBuf != ".") {  // (fresh: only shown so far, with fewer decimals)
            // Plain numbers and formulas: "12.5", "40/2+3", "width * 2" (names from Parameters).
            double v = 0;
            std::string err, expr;
            bool ok;
            if (isPlainNumber(m_fieldBuf)) {
                std::string t = m_fieldBuf;
                for (char& c : t) if (c == ',') c = '.';
                v = std::atof(t.c_str());
                ok = true;
            } else {
                ok = evalWithParams(m_doc, m_fieldBuf, v, err);
                // Only keep it as a formula if it uses a parameter; plain maths just gives a number.
                bool usesName = false;
                double alone;
                std::string no;
                if (ok) usesName = !evalExpr(m_fieldBuf, {}, alone, no);  // ("2 cm" is just a number)
                if (ok && usesName) expr = m_fieldBuf;
            }
            if (ok && !(std::fabs(v) <= kMaxNumber)) ok = false;  // (also when it isn't a number at all)
            bad = !ok;
            if (bad) m_fieldBad = "Can't use \"" + m_fieldBuf + "\": " + (err.empty() ? "that number is too big" : err);
            if (ok) {
                if ((float)v != value) { value = (float)v; changed = true; }
                if (const std::string keep = flip ? flippedFormula(expr) : expr; keep != kept) { m_hasPendingExpr = true; m_pendingExpr = keep; changed = true; }
                if (changed) m_typedFrame = m_frame;
            }
        }
        if (IsKeyPressed(KEY_TAB) && !tabbedHere && !bad) {  // on to the next box, or with Shift the one before
            m_focusField = -1;
            const std::vector<int>& all = m_fieldOrderWas;
            if (auto it = std::find(all.begin(), all.end(), id); it != all.end() && all.size() > 1) {
                const size_t at = it - all.begin(), n = all.size();
                m_fieldNext = all[(IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) ? at + n - 1 : at + 1) % n];
            }
        }
    }
    DrawRectangleRec(r, col::field);
    DrawRectangleLinesEx(r, focused ? 2.0f : 1.0f, bad ? kError : focused ? kAccent : (hover ? kSubtle : kBorder));
    std::string text = focused ? m_fieldBuf : fmt(value);
    if (focused && m_fieldFresh) {
        int tw = uiMeasure(text.c_str(), 18);
        DrawRectangle((int)r.x + 5, (int)r.y + 4, tw + 4, (int)r.height - 8, col::fieldSelect);
    }
    uiDrawText(text.c_str(), (int)r.x + 7, (int)(r.y + (r.height - 18) / 2), 18, col::text);
    if (!focused && !stored.empty()) {
        // "fx": this number comes from a formula
        uiDrawText("fx", (int)(r.x + r.width - 22), (int)(r.y + (r.height - 14) / 2), 14, kAccent);
        static std::string s_formula;  // the tooltip keeps a pointer until it is drawn
        if (hover) { s_formula = stored; setTip(id + 5000, r, s_formula.c_str(), "Comes from this formula. Click to change it."); }
    }
    if (focused && !m_fieldFresh && std::fmod(GetTime(), 1.0) < 0.5) {
        int tw = (int)caretX(text, 15);
        DrawLine((int)r.x + 9 + tw, (int)r.y + 5, (int)r.x + 9 + tw, (int)(r.y + r.height - 5), col::text);
    }
    if (flip) value = flipped(value);
    return changed;
}

bool App::textField(int id, Rectangle r, std::string& value, float indent) {
    Vector2 m = GetMousePosition();
    bool hover = CheckCollisionPointRec(m, r);
    bool changed = false, again = false;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_menuClickTaken) {
        if (hover) {
            again = m_focusField == id && m_frame != m_focusFrame;
            if (m_focusField != id) {
                m_focusField = id;
                m_boxClickOf = id; m_boxClickTime = GetTime();
                m_fieldBuf = value;
                m_fieldFresh = true;
                m_fieldUndoTaken = false;
            }
            m_mouseUsed = true;
        } else if (m_focusField == id && m_frame != m_focusFrame) {
            m_focusField = -1;
        }
    }
    bool focused = m_focusField == id;
    if (focused) {
        typeText(id, m_fieldBuf, again ? m.x - r.x - indent - 7 : -1, 14, true);
        if (m_fieldBuf != value) { value = m_fieldBuf; changed = true; }
    }
    DrawRectangleRec(r, col::field);
    DrawRectangleLinesEx(r, focused ? 2.0f : 1.0f, focused ? kAccent : (hover ? kSubtle : kBorder));
    std::string shown = focused ? m_fieldBuf : value;
    if (focused && m_fieldFresh) {
        float tw = textWidth(shown, 14);
        DrawRectangle((int)(r.x + indent) + 5, (int)r.y + 4, (int)tw + 4, (int)r.height - 8, col::fieldSelect);
    }
    text(shown, r.x + indent + 7, r.y + (r.height - 14) / 2 - 1, 14, col::text);
    if (focused && !m_fieldFresh && std::fmod(GetTime(), 1.0) < 0.5) {
        float tw = caretX(shown, 14);
        DrawLine((int)(r.x + indent + 9 + tw), (int)r.y + 5, (int)(r.x + indent + 9 + tw), (int)(r.y + r.height - 5), col::text);
    }
    return changed;
}

bool App::panelTextField(int id, const char* label, std::string& value) {
    uiDrawText(label, (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
    std::string tmp = value;
    bool changed = textField(id, {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24}, tmp);
    m_panelY += kRowH;
    if (changed) {
        if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
        m_dirty = true;
        value = tmp;
        rebuild();
    }
    return changed;
}

void App::beginPanel(float x, float y, float w, const char* title, const std::string& name) {
    (void)x; (void)y; (void)w;
    // The card itself is drawn by drawProperties(); this fills in its header: what it does, and the name of the step.
    Rectangle r = m_dialogRect;
    std::string caps = title;
    for (char& c : caps) c = (char)std::toupper((unsigned char)c);
    titleBar({r.x + 1, r.y + 1, r.width - 2, 24}, caps);
    if (!name.empty()) {
        const std::string shown = fit(name, r.width - 40 - textWidth(caps, 13, Weight::Bold), 13);
        text(shown, r.x + r.width - 12 - textWidth(shown, 13), r.y + 6, 13, kSubtle);
    }
    m_panelX = r.x + 12;
    m_panelW = r.width - 24;
    m_panelY = r.y + 34;
    if (m_dialogOver <= 0) return;
    // too tall for the window: the rows between the title and the buttons scroll
    const Rectangle in = {r.x + 1, r.y + 26, r.width - 2, r.height - 26 - 46};
    clipPanel(in);
    m_panelY -= m_dialogScroll;
}

void App::clipPanel(Rectangle in) {
    m_panelClipped = true;
    const bool dragging = IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !IsMouseButtonPressed(MOUSE_BUTTON_LEFT);  // a slider follows the mouse outside too
    if (!dragging && !CheckCollisionPointRec(GetMousePosition(), in) && GetMousePosition().x > -50000) { ui::hideMouse(true); m_panelMouseOff = true; }
    BeginScissorMode((int)(in.x * ui::scale()), (int)(in.y * ui::scale()), (int)(in.width * ui::scale()), (int)(in.height * ui::scale()));
}

void App::unclipPanel() {
    if (!m_panelClipped) return;
    m_panelClipped = false;
    EndScissorMode();
    if (m_panelMouseOff) ui::hideMouse(false);
    m_panelMouseOff = false;
}

// The rows of a scrolling dialog are done: the buttons stand still at the bottom.
void App::endPanelScroll() {
    if (!m_panelClipped) return;
    unclipPanel();
    const Rectangle r = m_dialogRect;
    const float room = r.height - 26 - 46, all = room + m_dialogOver, h = room * room / all;
    DrawRectangleRec({r.x + r.width - 5, r.y + 26 + (room - h) * m_dialogScroll / m_dialogOver, 3, h}, col::faint);
}

bool App::panelNumber(int id, const char* label, float& value) {
    uiDrawText(label, (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
    Rectangle r = {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24};
    m_panelY += kRowH;
    return numberAt(id, r, value);
}

// A number of the document in a field anywhere in a dialog. `then` runs before the part is built again.
bool App::numberAt(int id, Rectangle r, float& value, const char* unit, const std::function<void(float was)>& then) {
    if (m_panelClipped && m_focusField == id && m_scrollField != id) {  // Tab went to a box that is scrolled away
        m_scrollField = id;
        const float top = m_dialogRect.y + 30, bottom = m_dialogRect.y + m_dialogRect.height - 50;
        if (r.y < top) m_dialogScroll -= top - r.y;
        else if (r.y + r.height > bottom) m_dialogScroll += r.y + r.height - bottom;
    }
    float tmp = value;
    m_numbersShown.push_back({id, &value});
    m_fieldTarget = &value;  // so the field can find (and keep) a formula for this number
    bool changed = numberField(id, r, tmp);
    m_fieldTarget = nullptr;
    if (unit[0]) {
        const std::string shown = m_focusField == id ? m_fieldBuf : fmt(shownNumber(value));
        text(unit, r.x + (unit[0] == (char)0xC2 ? 8 : 12) + uiMeasure(shown.c_str(), 18), r.y + 5, 13, col::subtle);
    }
    if (changed) {
        if (!m_fieldUndoTaken) {
            beginChange();
            m_fieldUndoTaken = true;
        }
        m_dirty = true;
        const float was = value;
        value = tmp;  // still valid: beginChange copies the document, it doesn't move it
        if (m_hasPendingExpr) {
            std::string key;
            if (auto* slot = exprSlot(m_doc, &value, key)) {
                if (m_pendingExpr.empty()) slot->erase(key);
                else (*slot)[key] = m_pendingExpr;
            }
            m_hasPendingExpr = false;
        }
        if (then) then(was);
        rebuild();
    }
    return changed;
}

// One row per line of a polyline: its length (type a number to lock it) and H / V / 90° rules.
void App::polylineConstraints(Shape& s) {
    int nseg = std::min(segmentCount(s), 12);
    if (nseg == 0) return;
    bool picking = m_relShape == s.id && m_relSeg >= 0;
    uiDrawText(picking ? (m_relType == ConstraintType::Equal ? "Now click = on the other line" : "Now click // on the other line")
                       : "Lines: type a length to lock it",
               (int)m_panelX, (int)m_panelY + 2, 16, picking ? kAccent : kSubtle);
    m_panelY += 24;
    size_t n = s.pts.size();
    for (int seg = 0; seg < nseg; seg++) {
        std::string label = std::to_string(seg + 1);
        uiDrawText(label.c_str(), (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
        SketchConstraint* lc = findConstraint(s, ConstraintType::Length, seg);
        float* dim = lc ? nullptr : sizeRule(s, RuleType::Distance, {s.id, RefKind::Line, seg});  // a dimension on this line
        float len = Vector2Distance(s.pts[seg], s.pts[(seg + 1) % n]);
        float tmp = lc ? lc->value : dim ? *dim : len;
        m_fieldTarget = lc ? &lc->value : dim;
        Rectangle fr = {m_panelX + 18, m_panelY, 56, 24};
        bool changed = numberField(600 + seg, fr, tmp);
        m_fieldTarget = nullptr;
        if (lc || dim) {
            // a small lock: this length is a rule now
            DrawRectangleLinesEx({fr.x + fr.width - 15, fr.y + 11, 9, 7}, 1.0f, kAccent);
            DrawRing({fr.x + fr.width - 10.5f, fr.y + 11}, 2.0f, 3.2f, 180, 360, 8, kAccent);
        }
        if (changed) {
            if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
            m_dirty = true;
            if (dim) {
                *dim = std::max(0.01f, tmp);
                if (std::string key; m_hasPendingExpr)
                    if (auto* slot = exprSlot(m_doc, dim, key)) {
                        if (m_pendingExpr.empty()) slot->erase(key);
                        else (*slot)[key] = m_pendingExpr;
                    }
                m_hasPendingExpr = false;
                rebuild();
                return;
            }
            if (!lc) { s.cons.push_back({ConstraintType::Length, seg, tmp}); lc = &s.cons.back(); }
            lc->value = tmp;
            if (m_hasPendingExpr) {
                std::string key = "len" + std::to_string(seg);
                if (m_pendingExpr.empty()) s.exprs.erase(key);
                else s.exprs[key] = m_pendingExpr;
                m_hasPendingExpr = false;
            }
            rebuild();
        }
        float bx = fr.x + fr.width + 4;
        struct Rule { ConstraintType t; const char* label; const char* tip; float w; };
        Rule rules[7] = {{ConstraintType::Horizontal, "H", "Horizontal: keep this line flat", 22},
                         {ConstraintType::Vertical, "V", "Vertical: keep this line upright", 22},
                         {ConstraintType::Perpendicular, "90\xC2\xB0", "Square to the line before it", 30},
                         {ConstraintType::Equal, "=", "Equal length: click here, then = on another line", 22},
                         {ConstraintType::Parallel, "//", "Parallel: click here, then // on another line", 22},
                         {ConstraintType::Tangent, "T", "Tangent: bend the arc so it flows smoothly\nfrom the segment before it", 20},
                         {ConstraintType::Angle, "\xC2\xB0", "Angle: lock the corner with the line before it\n(type the angle in the row below the lines)", 20}};
        for (const Rule& r : rules) {
            bool relation = r.t == ConstraintType::Equal || r.t == ConstraintType::Parallel;
            bool corner = r.t == ConstraintType::Perpendicular || r.t == ConstraintType::Tangent || r.t == ConstraintType::Angle;
            bool enabled = !corner || seg > 0 || s.closed;
            if (r.t == ConstraintType::Tangent && enabled) {
                int prev = seg > 0 ? seg - 1 : nseg - 1;
                auto bulgeAt = [&](int k) { return k < (int)s.bulges.size() ? s.bulges[k] : 0.0f; };
                enabled = bulgeAt(seg) != 0.0f || bulgeAt(prev) != 0.0f;  // needs an arc on one side
            }
            SketchConstraint* c = nullptr;
            for (SketchConstraint& o : s.cons)
                if (o.type == r.t && (o.seg == seg || (relation && o.seg2 == seg))) c = &o;
            // the same rule made while drawing or with the tools
            int made = -1;
            RuleType same = r.t == ConstraintType::Horizontal ? RuleType::Horizontal : r.t == ConstraintType::Vertical ? RuleType::Vertical : r.t == ConstraintType::Perpendicular ? RuleType::Perpendicular
                          : r.t == ConstraintType::Equal ? RuleType::Equal : r.t == ConstraintType::Parallel ? RuleType::Parallel : r.t == ConstraintType::Tangent ? RuleType::Tangent : RuleType::Angle;
            if (const Feature* sk = currentSketch(); sk && !c)
                for (size_t k = 0; k < sk->rules.size(); k++) {
                    const SketchRule& o = sk->rules[k];
                    bool mine = !o.refs.empty() && o.refs.back().shape == s.id && o.refs.back().kind != RefKind::Point && o.refs.back().index == seg;
                    bool prev = o.refs.size() == 2 && o.refs[0].shape == s.id && o.refs[0].index == (seg > 0 ? seg - 1 : nseg - 1);
                    if (o.type == same && mine && (!corner || prev)) made = (int)k;
                }
            bool pendingHere = relation && m_relShape == s.id && m_relSeg == seg && m_relType == r.t;
            Rectangle br = {bx, m_panelY, r.w, 24};
            if (CheckCollisionPointRec(GetMousePosition(), br)) setTip(700 + seg * 8 + (int)r.t, br, r.tip, nullptr, enabled ? "" : seg == 0 && !s.closed ? "The first line has no line before it." : "Needs an arc: this line or the one before it must be bent.");
            if (button(br, r.label, c != nullptr || made >= 0 || pendingHere, enabled)) {
                m_mouseUsed = true;
                if (made >= 0) { deleteRule(made); return; }
                if (relation && !c) {
                    if (m_relShape == s.id && m_relType == r.t && m_relSeg >= 0 && m_relSeg != seg) {
                        beginChange();
                        s.cons.push_back({r.t, m_relSeg, 0, seg});
                        m_relShape = m_relSeg = -1;
                        rebuild();
                        return;
                    }
                    // first of the two lines: remember it, wait for the second click
                    if (pendingHere) m_relShape = m_relSeg = -1;
                    else { m_relShape = s.id; m_relSeg = seg; m_relType = r.t; }
                    return;
                }
                beginChange();
                if (c) {
                    for (size_t i = 0; i < s.cons.size(); i++)
                        if (&s.cons[i] == c) { s.cons.erase(s.cons.begin() + i); break; }
                } else {
                    // H and V on one line can't both hold
                    ConstraintType other = r.t == ConstraintType::Horizontal ? ConstraintType::Vertical : ConstraintType::Horizontal;
                    if (!corner)
                        for (size_t i = 0; i < s.cons.size(); i++)
                            if (s.cons[i].type == other && s.cons[i].seg == seg) { s.cons.erase(s.cons.begin() + i); break; }
                    float value = 0;
                    if (r.t == ConstraintType::Angle || r.t == ConstraintType::Perpendicular) {
                        // 90 degrees and a typed angle on one corner can't both hold
                        ConstraintType clash = r.t == ConstraintType::Angle ? ConstraintType::Perpendicular : ConstraintType::Angle;
                        for (size_t i = 0; i < s.cons.size(); i++)
                            if (s.cons[i].type == clash && s.cons[i].seg == seg) { s.cons.erase(s.cons.begin() + i); break; }
                    }
                    if (r.t == ConstraintType::Angle) {
                        // start from the angle the corner has now
                        int prev = seg > 0 ? seg - 1 : nseg - 1;
                        Vector2 a = s.pts[seg], u = Vector2Subtract(s.pts[prev], a), v = Vector2Subtract(s.pts[(seg + 1) % n], a);
                        float lu = Vector2Length(u), lv = Vector2Length(v);
                        value = lu > 1e-6f && lv > 1e-6f ? std::acos(std::clamp(Vector2DotProduct(u, v) / (lu * lv), -1.0f, 1.0f)) * RAD2DEG : 90.0f;
                        value = std::round(value * 10) / 10;
                    }
                    s.cons.push_back({r.t, seg, value});
                }
                rebuild();
                return;  // the constraint list changed under us; redraw next frame
            }
            bx += r.w + 2;
        }
        if (lc) {
            Rectangle ur = {bx, m_panelY, 18, 24};
            if (CheckCollisionPointRec(GetMousePosition(), ur)) setTip(760 + seg, ur, "Unlock the length", nullptr);
            if (closeButton(ur)) {
                beginChange();
                for (size_t i = 0; i < s.cons.size(); i++)
                    if (&s.cons[i] == lc) { s.cons.erase(s.cons.begin() + i); break; }
                s.exprs.erase("len" + std::to_string(seg));
                rebuild();
                m_mouseUsed = true;
                return;
            }
        }
        m_panelY += 28;
    }
    // Locked corner angles: one row each, type the angle
    for (size_t ci = 0; ci < s.cons.size(); ci++) {
        if (s.cons[ci].type != ConstraintType::Angle) continue;
        int seg = s.cons[ci].seg;
        std::string label = "Corner " + std::to_string(seg + 1) + " angle (deg)";
        uiDrawText(label.c_str(), (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
        float tmp = s.cons[ci].value;
        m_fieldTarget = &s.cons[ci].value;
        Rectangle fr = {m_panelX + m_panelW - 110, m_panelY, 84, 24};
        bool changed = numberField(640 + seg, fr, tmp);
        m_fieldTarget = nullptr;
        if (changed) {
            if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
            m_dirty = true;
            s.cons[ci].value = std::clamp(tmp, 0.5f, 179.5f);
            if (m_hasPendingExpr) {
                std::string key = "ang" + std::to_string(seg);
                if (m_pendingExpr.empty()) s.exprs.erase(key);
                else s.exprs[key] = m_pendingExpr;
                m_hasPendingExpr = false;
            }
            rebuild();
        }
        if (closeButton({m_panelX + m_panelW - 22, m_panelY, 22, 24})) {
            beginChange();
            s.cons.erase(s.cons.begin() + ci);
            s.exprs.erase("ang" + std::to_string(seg));
            m_mouseUsed = true;
            rebuild();
            return;
        }
        m_panelY += 28;
    }
    m_panelY += 2;
}

// What stands in front of a choice in a drop-down list, where a picture helps.
static Icon choiceIcon(const std::string& s, bool& has) {
    static const std::map<std::string, Icon> icons = {
        {"New body", Icon::Body}, {"Join", Icon::Combine}, {"Cut", Icon::Cut}, {"One", Icon::Extrude}, {"Both", Icon::Mirror}, {"Round", Icon::Fillet},
        {"Bevel", Icon::Chamfer}, {"Chamfer", Icon::Chamfer}, {"Hollow", Icon::Shell}, {"Solid", Icon::Body}, {"Hexagons", Icon::Honeycomb}};
    auto it = icons.find(s);
    has = it != icons.end();
    return has ? it->second : Icon::Body;
}

int App::panelDrop(const char* label, const std::vector<std::string>& options, int value) {
    uiDrawText(label, (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
    Rectangle r = {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24};
    m_panelY += kRowH;
    return dropAt(label, r, options, value);
}

// The list itself, anywhere in a dialog. `name` tells the lists of one dialog apart.
int App::dropAt(const char* name, Rectangle r, const std::vector<std::string>& options, int value) {
    value = std::clamp(value, 0, (int)options.size() - 1);
    std::string key = std::to_string(m_featureId) + name;
    bool open = m_menuOpen == 98 && m_dropKey == key, hover = CheckCollisionPointRec(GetMousePosition(), r);
    DrawRectangleRec(r, hover || open ? col::hover : col::field);
    DrawRectangleLinesEx(r, 1.0f, open ? col::accent : col::border);
    bool pic;
    Icon ic = choiceIcon(options[value], pic);
    if (pic) icon(ic, {r.x + 5, r.y + 4, 16, 16}, col::text);
    text(options[value], r.x + (pic ? 27 : 8), r.y + 5, 13, col::text);
    float ax = r.x + r.width - 16, ay = r.y + 10;
    DrawTriangle({ax, ay}, {ax + 4, ay + 5}, {ax + 8, ay}, col::subtle);
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_menuClickTaken) {
        m_mouseUsed = true;
        if (m_dropShut != key) {
            m_menuOpen = 98;
            m_dropKey = key;
            m_dropRow = value;
            m_menuItems.clear();
            for (size_t i = 0; i < options.size(); i++) {
                bool p;
                Icon o = choiceIcon(options[i], p);
                m_menuItems.push_back({8000 + (int)i, o, options[i], "", true, (int)i == value, ""});
            }
            m_menuRect = {r.x, r.y + r.height, r.width, 0};
            m_menuY = r.y + r.height;
        }
    }
    if (m_menuPick >= 8000 && m_menuPick < 8000 + (int)options.size() && m_dropKey == key) {
        value = m_menuPick - 8000;
        m_menuPick = -1;
    }
    return value;
}

// The keyboard in an open list: arrows, Home and End go through it, Enter takes the marked line.
bool App::dropKeys() {
    const int n = (int)m_menuItems.size();
    auto pressed = [](int key) { return IsKeyPressed(key) || IsKeyPressedRepeat(key); };
    int step = pressed(KEY_DOWN) ? 1 : pressed(KEY_UP) ? -1 : 0, to = m_dropRow + step;
    if (IsKeyPressed(KEY_HOME)) { to = 0; step = 1; }
    if (IsKeyPressed(KEY_END)) { to = n - 1; step = -1; }
    if (step) {
        while (to >= 0 && to < n && !m_menuItems[to].enabled) to += step;
        if (to >= 0 && to < n) m_dropRow = to;
        return true;
    }
    if (!IsKeyPressed(KEY_ENTER) && !IsKeyPressed(KEY_KP_ENTER)) return false;
    if (m_dropRow >= 0 && m_dropRow < n && !m_menuItems[m_dropRow].active) m_menuPick = m_menuItems[m_dropRow].id;
    m_menuOpen = -1;
    return true;
}

bool App::panelToggle(const char* label, const char* a, const char* b, int& value) {
    return panelChoice(label, {a, b}, value);
}

bool App::panelChoice(const char* label, const std::vector<const char*>& options, int& value) {
    int now = panelDrop(label, std::vector<std::string>(options.begin(), options.end()), value);
    if (now == value) return false;
    value = now;
    m_dirty = true;
    rebuild();
    return true;
}

// A drop-down list for picking which body a feature works on.
void App::panelBody(Feature& f, const char* label, int& value, bool allowAll, bool allowNew) {
    int top = maxBody(f.id);
    std::vector<int> opts;
    if (allowAll) opts.push_back(0);
    for (int b = 1; b <= top; b++) opts.push_back(b);
    if (allowNew) opts.push_back(top + 1);
    if (std::find(opts.begin(), opts.end(), value) == opts.end()) opts.push_back(value);
    int at = (int)(std::find(opts.begin(), opts.end(), value) - opts.begin());
    std::vector<std::string> names;
    for (int o : opts) names.push_back(o == 0 ? "All bodies" : o > top ? "New body" : m_doc.bodyName(o));
    int next = panelDrop(label, names, at);
    if (next != at) {
        value = opts[next];
        m_dirty = true;
        rebuild();
    }
}

bool App::panelButton(const char* label, const char* why) {
    // OK / Apply and Cancel stand side by side at the bottom right, the rest fill the row
    bool main = !std::strcmp(label, "OK") || !std::strcmp(label, "Apply"), cancel = !std::strcmp(label, "Cancel"), alone = !std::strcmp(label, "Done") || !std::strcmp(label, "Close");
    if (m_panelClipped && (main || alone || cancel)) {
        m_dialogNeeds = m_panelY + m_dialogScroll - m_dialogRect.y;
        endPanelScroll();
        m_panelY = m_dialogRect.y + m_dialogRect.height - 46 + (main ? 0 : -2);
    }
    Rectangle at = {m_panelX, m_panelY, m_panelW, 26};
    if (main) {
        DrawLine((int)m_dialogRect.x + 1, (int)m_panelY, (int)(m_dialogRect.x + m_dialogRect.width - 1), (int)m_panelY, col::ribbonLine);
        m_panelY += 9;
        at = {m_panelX + m_panelW - 170, m_panelY, 82, 26};
    } else if (alone) {
        m_panelY += 2;
        DrawLine((int)m_dialogRect.x + 1, (int)m_panelY, (int)(m_dialogRect.x + m_dialogRect.width - 1), (int)m_panelY, col::ribbonLine);
        m_panelY += 9;
        at = {m_panelX + m_panelW - 82, m_panelY, 82, 26};
    } else if (cancel) {
        if (m_panelY != m_cancelY) {  // no OK beside it
            m_panelY += 2;
            DrawLine((int)m_dialogRect.x + 1, (int)m_panelY, (int)(m_dialogRect.x + m_dialogRect.width - 1), (int)m_panelY, col::ribbonLine);
            m_panelY += 9;
        }
        at = {m_panelX + m_panelW - 82, m_panelY, 82, 26};
    }
    bool on = !why[0], r = button(at, label, main && on, on);
    if (!on && CheckCollisionPointRec(GetMousePosition(), at)) setTip(960, at, label, nullptr, why);
    else if (main && on && CheckCollisionPointRec(GetMousePosition(), at)) DrawRectangleLinesEx(at, 1.0f, col::onAccent);
    if (main) m_cancelY = m_panelY;
    else m_panelY += 31;
    return r;
}

// What kind of step it is, for the title of its dialog
const char* App::stepTypeName(const Feature& f) const {
    switch (f.type) {
    case FeatureType::Sketch:     return "Sketch";
    case FeatureType::Extrude:    return "Extrude";
    case FeatureType::Revolve:    return "Revolve";
    case FeatureType::Pattern:    return "Pattern";
    case FeatureType::Mirror:     return "Mirror";
    case FeatureType::Loft:       return "Loft";
    case FeatureType::Hole:       return "Hole";
    case FeatureType::Sweep:      return f.pipeD > 0 ? "Pipe" : "Sweep";
    case FeatureType::EdgeFillet: return f.edgeChamfer ? "Chamfer" : "Fillet";
    case FeatureType::BodyShell:  return "Shell";
    case FeatureType::Move:       return "Move / Copy";
    case FeatureType::Thread:     return "Thread";
    case FeatureType::Combine:    return "Combine";
    case FeatureType::Joint:      return f.motion == 1 ? "Turn joint" : f.motion == 2 ? "Slider" : f.motion == 3 ? "Hinge" : "Joint";
    case FeatureType::Import:     return !f.linkPath.empty() || !f.parts.empty() ? "Component" : "Imported body";
    case FeatureType::Split:      return "Split body";
    case FeatureType::Scale:      return "Scale body";
    case FeatureType::LayFlat:    return "Lay flat";
    case FeatureType::PressPull:  return "Press pull";
    case FeatureType::Coil:       return "Coil";
    case FeatureType::Rib:        return "Rib";
    case FeatureType::SheetMetal: return "Sheet";
    case FeatureType::Flange:     return f.hem ? "Hem" : "Flange";
    case FeatureType::Unfold:     return "Unfold";
    case FeatureType::Refold:     return "Refold";
    case FeatureType::Bend:       return "Bend";
    case FeatureType::Remove:     return "Remove";
    case FeatureType::DeleteFace: return "Delete face";
    case FeatureType::Draft:      return "Draft";
    case FeatureType::Thicken:    return "Thicken";
    case FeatureType::Emboss:     return "Emboss";
    case FeatureType::SplitFace:  return "Split face";
    case FeatureType::ReplaceFace: return "Replace face";
    case FeatureType::Web:        return "Web";
    case FeatureType::Bounding:   return "Bounding solid";
    case FeatureType::Construct:
        switch (f.conKind) {
        case ConKind::OffsetPlane:  return "Offset plane";
        case ConKind::AnglePlane:   return "Plane at angle";
        case ConKind::TangentPlane: return "Tangent plane";
        case ConKind::MidPlane:     return "Midplane";
        case ConKind::PointsPlane:  return "Plane through points";
        case ConKind::CylinderAxis: return "Axis through cylinder";
        case ConKind::PointsAxis:   return "Axis through points";
        case ConKind::EdgeAxis:     return "Axis through edge";
        case ConKind::VertexPoint:  return "Point at vertex";
        case ConKind::CentrePoint:  return "Point at centre";
        }
    }
    return "Step";
}

// Why the open dialog can't be finished yet ("" = it can): OK is grey and says so.
const char* App::cantFinish() const {
    const Feature* f = m_mode == Mode::EditFeature ? m_doc.find(m_featureId) : nullptr;
    if (!f) return "";
    if (!m_fieldBad.empty()) return m_fieldBad.c_str();
    switch (f->type) {
    case FeatureType::EdgeFillet:
        if (f->edges.empty()) return "Click at least one edge of the part first.";
        return f->edgeSize > 1e-4f && (!f->edgeTwo || f->edgeSize2 > 1e-4f) ? "" : "The size must be more than 0.";
    case FeatureType::Emboss:
        if (f->sketchId < 0) return "Click the text or the shape to emboss first.";
        if (f->edges.empty()) return "Click the face it goes on first.";
        return f->distance > 1e-4f ? "" : "The height must be more than 0.";
    case FeatureType::SplitFace:
        if (f->edges.empty()) return "Click the faces to split first.";
        return f->conId < 0 && f->splitBy == 2 && f->sketchId < 0 ? "Click the line or shape to split along first." : "";
    case FeatureType::ReplaceFace:
        if (f->edges.size() <= firstFace(*f)) return "Click the faces to move first.";
        return firstFace(*f) && Vector3Length(f->edges[0].n1) < 0.5f ? "Click the flat face or the plane they should go to first." : "";
    case FeatureType::Split:
        if (f->conId >= 0) return "";
        return f->splitBy == 2 && f->sketchId < 0 ? "Click the line or shape to split along first." : f->splitBy == 1 && f->edges.empty() ? "Click the flat face to split along first." : "";
    case FeatureType::Web:
        if (f->sketchId < 0) return "Click the line the web stands on first.";
        return f->distance > 1e-4f ? "" : "The thickness must be more than 0.";
    case FeatureType::PressPull:
        if (f->edges.empty()) return "Click a face of the part first.";
        return std::fabs(f->distance) > 1e-4f ? "" : "The distance can't be 0.";
    case FeatureType::DeleteFace: return f->edges.empty() ? "Click the faces to take away first." : "";
    case FeatureType::Draft:
        if (f->edges.size() < 2) return f->edges.empty() ? "Click the flat face that stays first." : "Click the faces that should lean first.";
        return std::fabs(f->angle) > 1e-4f ? "" : "The angle can't be 0.";
    case FeatureType::Thicken:
        if (f->edges.empty()) return "Click a face of the part first.";
        return std::fabs(f->distance) > 1e-4f ? "" : "The thickness can't be 0.";
    case FeatureType::Flange: return f->edgeSeg < 0 ? "Click an edge of the sheet first." : "";
    case FeatureType::Hole: case FeatureType::Move: return toolUnfinished(*f);
    case FeatureType::Revolve: return toolKind(*f) != ToolKind::None ? toolUnfinished(*f) : "";
    case FeatureType::Extrude: if (toolKind(*f) != ToolKind::None) return toolUnfinished(*f);
        if (f->extent) return f->extent == 2 && f->edges.empty() ? "Click the face where it should end first." : "";
        return std::fabs(f->distance) > 1e-4f ? "" : "The distance can't be 0.";
    case FeatureType::Joint: return f->edges.size() >= 2 ? "" : "Click a flat face on each of the two parts first.";
    case FeatureType::BodyShell: return f->wall > 1e-4f ? "" : "The wall must be more than 0.";
    case FeatureType::Construct: {
        if (!conFilled(*f)) return "Click what it is made from first.";
        int at = m_doc.indexOf(f->id);
        return at < (int)m_build.errors.size() ? m_build.errors[at].c_str() : "";
    }
    default: return "";
    }
}

Color App::problemColor(int idx) const {
    return idx >= 0 && idx < (int)m_doc.features.size() && m_build.warning(idx, m_doc.features[idx].id) ? col::warning : col::error;
}

void App::panelText(const char* text, Color c) {
    // Simple word wrap
    std::string line, word, all = text;
    all += ' ';
    for (char ch : all) {
        if (ch == ' ' || ch == '\n') {
            std::string test = line.empty() ? word : line + " " + word;
            if (uiMeasure(test.c_str(), 16) > m_panelW && !line.empty()) {
                uiDrawText(line.c_str(), (int)m_panelX, (int)m_panelY, 16, c);
                m_panelY += 17;
                line = word;
            } else {
                line = test;
            }
            word.clear();
            if (ch == '\n') {
                uiDrawText(line.c_str(), (int)m_panelX, (int)m_panelY, 16, c);
                m_panelY += 17;
                line.clear();
            }
        } else {
            word += ch;
        }
    }
    if (!line.empty()) {
        uiDrawText(line.c_str(), (int)m_panelX, (int)m_panelY, 16, c);
        m_panelY += 17;
    }
    m_panelY += 6;
}

// ---------------------------------------------------------------------------
// 3D drawing
// ---------------------------------------------------------------------------
// Lines with a real width in screen pixels, as flat strips that face the viewer. The graphics card's own lines are one
// pixel wide and leave small gaps where short pieces meet, so round edges looked dashed.
class LinePen {
public:
    LinePen(const Camera& c, float px) : m_eye(c.position), m_look(Vector3Normalize(Vector3Subtract(c.target, c.position))), m_ortho(c.projection == CAMERA_ORTHOGRAPHIC) {
        float h = (float)std::max(1, GetScreenHeight());
        m_half = px / 2 * (m_ortho ? c.fovy / h : 2 * std::tan(c.fovy * DEG2RAD / 2) / h);
    }
    void line(Vector3 a, Vector3 b, Color c) const {
        Vector3 along = Vector3Subtract(b, a);
        float len = Vector3Length(along);
        if (len < 1e-7f) return;
        along = Vector3Scale(along, 1 / len);
        Vector3 back = m_ortho ? Vector3Negate(m_look) : Vector3Subtract(m_eye, Vector3Lerp(a, b, 0.5f));
        Vector3 side = Vector3CrossProduct(back, along);
        float sl = Vector3Length(side);
        if (sl < 1e-7f) return;  // seen exactly from its end
        side = Vector3Scale(side, 1 / sl);
        float wa = half(a), wb = half(b);
        a = Vector3Subtract(a, Vector3Scale(along, wa * 0.7f));  // a little longer, so it overlaps the next piece
        b = Vector3Add(b, Vector3Scale(along, wb * 0.7f));
        Vector3 sa = Vector3Scale(side, wa), sb = Vector3Scale(side, wb);
        rlBegin(RL_QUADS);
        rlColor4ub(c.r, c.g, c.b, c.a);
        for (Vector3 p : {Vector3Subtract(a, sa), Vector3Subtract(b, sb), Vector3Add(b, sb), Vector3Add(a, sa)}) rlVertex3f(p.x, p.y, p.z);
        rlEnd();
    }
private:
    float half(Vector3 p) const { return m_ortho ? m_half : m_half * std::max(0.01f, Vector3DotProduct(Vector3Subtract(p, m_eye), m_look)); }
    Vector3 m_eye, m_look;
    bool    m_ortho;
    float   m_half;
};

void App::drawGrid(const SketchPlane& p, float extent, bool sketchGrid) const {
    float step = pixelSize() > 0.6f ? 50.0f : 10.0f;
    float major = step * 5;
    // A sketch on a face: the lines a little off it, on the side that is seen, or face and line take turns to show.
    // The ground grid goes the other way, so a part that stands on it hides it when seen from below.
    const float side = Vector3DotProduct(Vector3Subtract(m_orbit.camera().position, p.origin), p.n) < 0 ? -1.0f : 1.0f;
    const float lift = (sketchGrid ? side : -side) * std::max(0.02f, pixelSize() * 0.3f);
    if (m_showGrid) for (float i = -extent; i <= extent + 0.01f; i += step) {
        bool isMajor = std::fabs(std::fmod(std::fabs(i), major)) < 0.01f;
        Color c = isMajor ? col::gridMajor : col::gridMinor;
        if (std::fabs(i) < 0.01f) continue;
        DrawLine3D(p.to3D({i, -extent}, lift), p.to3D({i, extent}, lift), c);
        DrawLine3D(p.to3D({-extent, i}, lift), p.to3D({extent, i}, lift), c);
    }
    if (sketchGrid) {
        DrawLine3D(p.to3D({-extent, 0}, lift), p.to3D({extent, 0}, lift), {220, 120, 120, 255});
        DrawLine3D(p.to3D({0, -extent}, lift), p.to3D({0, extent}, lift), {120, 180, 120, 255});
    } else {
        DrawLine3D({0, 0.01f, 0}, {80, 0.01f, 0}, RED);      // X
        DrawLine3D({0, 0.01f, 0}, {0, 0.01f, -80}, GREEN);   // Y
        DrawLine3D({0, 0, 0}, {0, 80, 0}, BLUE);             // Z
    }
}

void App::drawRegionFill(const Feature& sketch, int shapeId, Color c) const {
    // worked out once per shape and kept until the sketch changes
    size_t print = shapesPrint(sketch);
    RegionFill* fill = nullptr;
    for (RegionFill& r : m_regionFills)
        if (r.print == print && r.shape == shapeId) fill = &r;
    if (!fill) {
        if (m_regionFills.size() >= 32) m_regionFills.erase(m_regionFills.begin());
        Polygon2 outer;
        std::vector<Polygon2> holes;
        std::vector<Vector2> tris;
        if (regionFor(sketch, shapeId, outer, holes) || thinRegion(sketch, shapeId, 2.0f, outer, holes)) tris = fillTriangles(outer, holes);
        if (!tris.empty()) holes.push_back(std::move(outer));
        m_regionFills.push_back({print, shapeId, std::move(tris), std::move(holes)});
        fill = &m_regionFills.back();
    }
    const std::vector<Vector2>& tris = fill->tris;
    if (tris.empty()) return;
    rlDrawRenderBatchActive();
    rlDisableBackfaceCulling();
    for (size_t i = 0; i + 2 < tris.size(); i += 3)
        DrawTriangle3D(sketch.plane.to3D(tris[i], 0.06f), sketch.plane.to3D(tris[i + 1], 0.06f),
                       sketch.plane.to3D(tris[i + 2], 0.06f), c);
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
}

// The sketch's picture (canvas), drawn flat on its plane, a little see-through.
void App::drawCanvas(const Feature& sk, bool active) const {
    if (sk.canvasData.empty()) return;
    CanvasTex& c = m_canvasTex[sk.id];
    const std::string* key = &sk.canvasData.get();  // copies of a document share the picture
    if (!c.data || &c.data->get() != key) {
        if (c.tex.id) UnloadTexture(c.tex);
        c = CanvasTex{};
        std::string bytes = fromBase64(sk.canvasData);
        Image img = LoadImageFromMemory(sk.canvasExt.c_str(), (const unsigned char*)bytes.data(), (int)bytes.size());
        if (img.data) {
            c.tex = LoadTextureFromImage(img);
            SetTextureFilter(c.tex, TEXTURE_FILTER_BILINEAR);
            UnloadImage(img);
        }
        c.data = sk.canvasData;  // kept, so its address stays taken
    }
    if (!c.tex.id || c.tex.width <= 0) return;
    float w = sk.canvasWidth, h = w * c.tex.height / c.tex.width;
    Vector2 p = sk.canvasPos;
    float a = std::clamp(sk.canvasOpacity, 0.0f, 100.0f) / 100.0f * (active ? 1.0f : 0.6f);
    Vector3 q[4] = {sk.plane.to3D({p.x - w / 2, p.y + h / 2}, -0.02f), sk.plane.to3D({p.x - w / 2, p.y - h / 2}, -0.02f),
                    sk.plane.to3D({p.x + w / 2, p.y - h / 2}, -0.02f), sk.plane.to3D({p.x + w / 2, p.y + h / 2}, -0.02f)};
    float uv[4][2] = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};
    rlDrawRenderBatchActive();
    rlDisableBackfaceCulling();
    rlSetTexture(c.tex.id);
    rlBegin(RL_QUADS);
    rlColor4ub(255, 255, 255, (unsigned char)(a * 255));
    for (int k = 0; k < 4; k++) {
        rlTexCoord2f(uv[k][0], uv[k][1]);
        rlVertex3f(q[k].x, q[k].y, q[k].z);
    }
    rlEnd();
    rlSetTexture(0);
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
}

void App::drawSketch(const Feature& sk, bool active) const {
    auto nudge = [&](Vector3 p) { return m_orbit.nearer(p, 0.001f); };
    const LinePen pen(m_orbit.camera(), std::max(1.1f, ui::scale()));
    // the open sketch: shapes that can't move any more (fully constrained) are drawn in the text colour
    const SketchFreedom* fr = active && m_mode == Mode::Sketch ? &freedom(sk) : nullptr;
    for (const Shape& s : sk.shapes) {
        bool sel = active && (s.id == m_hoverShape || ((s.id == m_selectedShape || m_selShapes.count(s.id)) && pickedLines(s.id).empty() && !onlyPoints(s.id)));
        bool fixed = fr && fr->valid && fr->shapeFixed(s.id);
        if (active && s.construction && !m_showConstruction) continue;
        Color c = sel ? kHighlight : s.construction ? kConstruction : fixed ? kText : active || shapeClosed(s) ? kSketch : kOpenLine;
        if (!active && m_mode == Mode::Sketch) c = Fade(c, 0.35f);
        double dash = pixelSize() * 6.0;  // construction lines are dashed, a few pixels per dash
        double run = 0;                   // distance along the outline, so dashes carry over short segments
        auto seg = [&](Vector2 a, Vector2 b) {
            if (!s.construction) { pen.line(nudge(sk.plane.to3D(a, 0.05f)), nudge(sk.plane.to3D(b, 0.05f)), c); return; }
            // Dash number k runs from k * dash to (k + 1) * dash along the outline, every other one is
            // drawn. Counted in whole dashes: adding up lengths can stop moving forward by rounding.
            double len = Vector2Distance(a, b), from = run / dash, to = (run + len) / dash;
            run += len;
            if (len <= 0) return;
            if (to - from > 3000) {  // far too many to see: one plain line
                pen.line(nudge(sk.plane.to3D(a, 0.05f)), nudge(sk.plane.to3D(b, 0.05f)), c);
                return;
            }
            for (long long k = (long long)std::floor(from); k < to; k++) {
                if (k % 2 != 0) continue;
                float t0 = (float)std::clamp((k - from) * dash / len, 0.0, 1.0), t1 = (float)std::clamp((k + 1 - from) * dash / len, 0.0, 1.0);
                if (t1 > t0) pen.line(nudge(sk.plane.to3D(Vector2Lerp(a, b, t0), 0.05f)), nudge(sk.plane.to3D(Vector2Lerp(a, b, t1), 0.05f)), c);
            }
        };
        if (!sel && !fixed && fr && fr->valid && s.type == ShapeType::Polyline && !s.spline && !s.construction && s.radius <= 0) {
            // line by line: a straight one between two points that can't move is settled, also when the rest isn't
            size_t n = s.pts.size();
            for (int i = 0; i < segmentCount(s); i++) {
                size_t j = (i + 1) % n;
                float b = i < (int)s.bulges.size() ? s.bulges[i] : 0.0f;
                c = std::fabs(b) < 1e-5f && fr->pointFixed(s.id, i) && fr->pointFixed(s.id, (int)j) ? kText : kSketch;
                Vector2 last = s.pts[i];
                for (Vector2 q : std::fabs(b) < 1e-5f ? Polygon2{s.pts[j]} : arcPoints(s.pts[i], s.pts[j], b)) { seg(last, q); last = q; }
            }
            continue;
        }
        for (const Polygon2& o : shapeLoops(s, sk.shapes)) {
            size_t n = o.size();
            for (size_t i = 0; i + 1 < n; i++) seg(o[i], o[i + 1]);
            if (shapeClosed(s) && n > 2) seg(o[n - 1], o[0]);
        }
    }
    if (active && m_selectedShape >= 0) {
        for (const Shape& s : sk.shapes)
            if ((s.id == m_selectedShape || m_selShapes.count(s.id)) && isProfile(s) && !isMultiLoop(s) && pickedLines(s.id).empty() && !onlyPoints(s.id)) drawRegionFill(sk, s.id, {235, 120, 20, 50});
    }
}

Vector4 App::sectionPlane() const {
    if (m_slice && m_mode == Mode::Sketch)  // cut at the sketch: what is on our side of it goes
        if (const Feature* sk = m_doc.find(m_sketchId)) {
            Vector3 n = sk->plane.n;
            if (Vector3DotProduct(Vector3Subtract(m_orbit.camera().position, sk->plane.origin), n) < 0) n = Vector3Negate(n);
            return {n.x, n.y, n.z, Vector3DotProduct(n, sk->plane.origin) + 0.01f};
        }
    Vector3 n = m_sectionAxis == 0 ? Vector3{1, 0, 0} : m_sectionAxis == 1 ? Vector3{0, 1, 0} : Vector3{0, 0, 1};
    if (m_sectionFlip) n = Vector3Negate(n);
    return {n.x, n.y, n.z, m_sectionFlip ? -m_sectionOffset : m_sectionOffset};
}

// How far to move a body from where the model puts it, while motion plays. Uses the last joint
// that places the body; the body is turned about (or slid along) the face it sits on.
// Exploded view: each body moves away from the middle of the whole design, along the line from the
// middle to its own centre (bodies sitting right in the middle spread out upwards instead).
Vector3 App::explodeOffset(int body) const {
    if (!m_explodeOn || m_explode <= 0 || m_build.bodyIds.size() < 2 || m_mode != Mode::Model) return {0, 0, 0};
    Vector3 mid = Vector3Scale(Vector3Add(m_build.boundsMin, m_build.boundsMax), 0.5f);
    float size = Vector3Distance(m_build.boundsMin, m_build.boundsMax);
    const std::vector<int> unit = m_doc.together(body);  // a component stays in one piece
    for (size_t i = 0; i < m_build.bodyIds.size(); i++) {
        if (std::find(unit.begin(), unit.end(), m_build.bodyIds[i]) == unit.end() || i >= m_bodyCentres.size()) continue;
        Vector3 centre{0, 0, 0};
        int n = 0;
        for (size_t k = i; k < m_build.bodyIds.size() && k < m_bodyCentres.size(); k++)
            if (std::find(unit.begin(), unit.end(), m_build.bodyIds[k]) != unit.end()) { centre = Vector3Add(centre, m_bodyCentres[k]); n++; }
        Vector3 d = Vector3Subtract(Vector3Scale(centre, 1.0f / n), mid);
        if (Vector3Length(d) < size * 0.02f) d = {0, ((float)i - (m_build.bodyIds.size() - 1) / 2.0f) * size * 0.3f, 0};
        return Vector3Scale(d, m_explode * 1.5f);
    }
    return {0, 0, 0};
}

Matrix App::motionMatrix(int body) const {
    Vector3 ex = explodeOffset(body);
    Matrix out = MatrixTranslate(ex.x, ex.y, ex.z);
    if (m_partDrag.live && !m_studyOpen) return MatrixMultiply(dragMatrix(body), out);
    if (!m_motionPlaying && !m_studyOpen) return out;
    return MatrixMultiply(bodyMotion(m_doc, m_build, body, m_jointValues), out);
}

void App::drawPart() const {
    const bool before = toolOpen() == ToolKind::Hole;  // without the hole that is being placed: that is shown in red
    const std::vector<PartMesh>& parts = before ? beforeParts() : m_parts;
    const BuildResult& shown = before ? m_edgeBuild : m_build;
    if (parts.empty()) return;
    std::vector<int> moving;
    if (toolOpen() == ToolKind::Move && !m_moveCleared) moving = moveResult(*m_doc.find(m_featureId));
    int on = sectionOn() ? 1 : 0;
    Vector4 pl = sectionPlane();
    SetShaderValue(m_shader, m_clipOnLoc, &on, SHADER_UNIFORM_INT);
    SetShaderValue(m_shader, m_clipPlaneLoc, &pl, SHADER_UNIFORM_VEC4);
    if (on) { rlDrawRenderBatchActive(); rlDisableBackfaceCulling(); }
    if (m_xray) { rlDrawRenderBatchActive(); rlDisableDepthMask(); rlDisableBackfaceCulling(); }
    for (size_t i = 0; i < parts.size() && i < shown.bodyIds.size(); i++) {
        int id = shown.bodyIds[i];
        if (!parts[i].loaded || m_hiddenBodies.count(id) || stressHidesBody(id)) continue;
        Color bc = m_doc.bodyColor(id);
        Color c = bc.a ? bc : kPartColor;
        if (m_mode == Mode::Sketch) c = bc.a ? Fade(bc, 0.85f) : col::partSketch;
        bool selected = m_mode == Mode::Model && m_selBodies.count(id) && m_picks.empty();  // (a picked face lights up by itself)
        if (selected) c = ColorLerp(c, kSelectBlue, 0.6f);                       // picked: clearly blue
        else if (m_mode == Mode::Model && id == m_hoverBody && !m_partDrag.live && m_overFace < 0 && m_overEdge < 0 && m_overSketch < 0) c = ColorLerp(c, kSelectBlue, 0.22f);  // under the mouse
        if (std::find(moving.begin(), moving.end(), id) != moving.end()) c = ColorLerp(c, Color{120, 185, 235, 255}, 0.62f);
        else if (m_mode == Mode::EditFeature && id == m_hoverBody && toolOpen() == ToolKind::Move) c = ColorLerp(c, kSelectBlue, 0.22f);
        if (m_partDrag.live && std::find(m_partDrag.hits.begin(), m_partDrag.hits.end(), id) != m_partDrag.hits.end()) c = ColorLerp(c, Color{230, 60, 45, 255}, 0.6f);  // what is dragged runs into it
        if (inBrowser(id)) c = ColorLerp(c, WHITE, 0.5f);  // under the mouse in the browser
        if (m_xray) c = Fade(c, 0.22f);
        Vector3 cut{0, 0, 0};
        if (on) {  // bodies side by side get their own shade on the cut, so that you see where one ends
            const float shade[3] = {1.0f, 0.78f, 1.14f};
            cut = Vector3Scale({0.86f, 0.52f, 0.25f}, shade[i % 3]);
            SetShaderValue(m_shader, m_cutColorLoc, &cut, SHADER_UNIFORM_VEC3);
        }
        Model m = parts[i].model;
        m.transform = motionMatrix(id);
        DrawModel(m, {0, 0, 0}, 1.0f, c);
        if (on && !before) {  // the cut face itself, over what is behind it in the part
            const Matrix back = MatrixInvert(m.transform);
            const Vector3 zero = Vector3Transform({0, 0, 0}, back), n = Vector3Subtract(Vector3Transform({pl.x, pl.y, pl.z}, back), zero);
            const float at = pl.w + Vector3DotProduct(zero, n);
            CutShown& s = m_cutShown[id];
            if (s.build != m_buildCount || s.plane.x != n.x || s.plane.y != n.y || s.plane.z != n.z || s.plane.w != at) s = {m_buildCount, {n.x, n.y, n.z, at}, cutFace(m_build, id, n, at)};
            rlDrawRenderBatchActive();
            const Color face = ColorFromNormalized({std::min(1.0f, cut.x), std::min(1.0f, cut.y), std::min(1.0f, cut.z), 1});
            for (size_t k = 0; k + 2 < s.face.tris.size(); k += 3)
                DrawTriangle3D(Vector3Transform(s.face.tris[k], m.transform), Vector3Transform(s.face.tris[k + 1], m.transform), Vector3Transform(s.face.tris[k + 2], m.transform), face);
            rlDrawRenderBatchActive();
        }
    }
    if (m_xray) { rlDrawRenderBatchActive(); rlEnableDepthMask(); rlEnableBackfaceCulling(); }
    if (on) { rlDrawRenderBatchActive(); rlEnableBackfaceCulling(); }
    if (m_overhang && !m_build.empty) {
        // Overhangs: faces that point down more steeply than the angle allows, except on the bed.
        Color oc = {236, 140, 40, 255};
        for (size_t b = 0; b < m_build.bodyIds.size(); b++) {
            if (m_hiddenBodies.count(m_build.bodyIds[b])) continue;
            Matrix mm = motionMatrix(m_build.bodyIds[b]);
            for (size_t k = m_build.bodyTris[b].first; k < m_build.bodyTris[b].second; k++) {
                const Triangle3& t = m_build.tris[k];
                if (!isOverhang(t, m_overhangAngle, m_build.boundsMin.y)) continue;
                Vector3 a = Vector3Transform(t.a, mm), bb = Vector3Transform(t.b, mm), c = Vector3Transform(t.c, mm);
                auto lift = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(t.normal, 0.02f)); };
                DrawTriangle3D(lift(a), lift(bb), lift(c), oc);
            }
        }
    }
    if (m_thin && !m_build.empty) {
        // Thin walls: red where the wall is thinner than the limit, fading to yellow up to twice the limit.
        if (m_thinFor != m_buildCount || m_thinValues.size() != m_build.tris.size()) {
            m_thinValues = wallThickness(m_build, 10.0f);
            m_thinFor = m_buildCount;
        }
        float lim = std::max(0.05f, m_thinLimit);
        for (size_t b = 0; b < m_build.bodyIds.size(); b++) {
            if (m_hiddenBodies.count(m_build.bodyIds[b])) continue;
            Matrix mm = motionMatrix(m_build.bodyIds[b]);
            for (size_t k = m_build.bodyTris[b].first; k < m_build.bodyTris[b].second && k < m_thinValues.size(); k++) {
                float th = m_thinValues[k];
                if (th >= 2 * lim) continue;
                Color tc = th < lim ? Color{220, 50, 40, 255} : Color{235, 200, 60, 255};
                const Triangle3& t = m_build.tris[k];
                Vector3 a = Vector3Transform(t.a, mm), bb = Vector3Transform(t.b, mm), c = Vector3Transform(t.c, mm);
                auto lift = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(t.normal, 0.02f)); };
                DrawTriangle3D(lift(a), lift(bb), lift(c), tc);
            }
        }
    }
    drawStressOverlay();
    if (m_interference && !m_overlaps.empty()) {
        // the shared lumps, drawn see-through on top so they show inside the bodies
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        rlDisableBackfaceCulling();
        for (const Overlap& o : m_overlaps)
            for (const Triangle3& t : o.tris) DrawTriangle3D(t.a, t.b, t.c, Color{230, 50, 40, 110});
        rlDrawRenderBatchActive();
        rlEnableBackfaceCulling();
        rlEnableDepthTest();
    }
    const float thin = std::max(1.1f, ui::scale());
    rlDrawRenderBatchActive();
    if (m_xray) rlDisableDepthTest();  // see every edge, front and back
    if (m_showEdges || m_xray) {
        m_edgeLines.look(m_orbit, thin, 0.002f, on ? &pl : nullptr);
        for (size_t i = 0; i < parts.size() && i < shown.bodyIds.size(); i++)
            if (!m_hiddenBodies.count(shown.bodyIds[i])) m_edgeLines.draw(parts[i].edges, motionMatrix(shown.bodyIds[i]), m_xray ? Fade(kEdgeColor, 0.9f) : kEdgeColor);
    }
    if (on && !before && m_showEdges) {  // the outline of the cut faces
        const LinePen pen(m_orbit.camera(), thin);
        for (const auto& [id, s] : m_cutShown) {
            if (s.build != m_buildCount || m_hiddenBodies.count(id) || stressHidesBody(id)) continue;
            const Matrix mm = motionMatrix(id);
            for (const auto& [a, b] : s.face.lines) pen.line(m_orbit.nearer(Vector3Transform(a, mm), 0.002f), m_orbit.nearer(Vector3Transform(b, mm), 0.002f), kEdgeColor);
        }
        rlDrawRenderBatchActive();
    }
    if (m_xray) rlEnableDepthTest();
    // Selected bodies: their edges in bright blue, thick, and seen through the part a little
    if (m_mode == Mode::Model && !m_selBodies.empty() && m_picks.empty()) {
        for (int pass = 0; pass < 2; pass++) {
            if (pass == 1) rlDisableDepthTest();
            m_edgeLines.look(m_orbit, pass == 0 ? 3.0f * std::max(1.0f, ui::scale()) : thin, 0.002f, on ? &pl : nullptr);
            for (size_t i = 0; i < m_parts.size() && i < m_build.bodyIds.size(); i++) {
                const int body = m_build.bodyIds[i];
                if (m_selBodies.count(body) && !m_hiddenBodies.count(body)) m_edgeLines.draw(m_parts[i].edges, motionMatrix(body), pass == 0 ? kSelectEdge : Fade(kSelectEdge, 0.18f));
            }
        }
        rlEnableDepthTest();
    }
}

void App::drawColorPicker() {
    if (!m_colorPicker) return;
    static const Color swatches[10] = {{0, 0, 0, 0},        {200, 200, 205, 255}, {70, 72, 78, 255},  {214, 64, 52, 255},
                                       {236, 140, 40, 255}, {236, 200, 60, 255},  {80, 170, 90, 255}, {60, 130, 210, 255},
                                       {140, 90, 200, 255}, {240, 240, 236, 255}};
    static const char* names[10] = {"Theme grey", "Silver", "Charcoal", "Red", "Orange", "Yellow", "Green", "Blue", "Purple", "White"};
    const float sw = 26, pad = 8;
    Rectangle r = {m_colorAnchor.x, m_colorAnchor.y + 4, pad * 2 + 5 * (sw + 4) - 4, pad * 2 + 2 * (sw + 4) - 4};
    DrawRectangleRec({r.x + 2, r.y + 3, r.width, r.height}, col::shadow);
    DrawRectangleRec(r, col::overlay);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    Vector2 mouse = GetMousePosition();
    bool inside = CheckCollisionPointRec(mouse, r);
    if (inside) m_mouseUsed = true;
    for (int i = 0; i < 10; i++) {
        Rectangle b = {r.x + pad + (i % 5) * (sw + 4), r.y + pad + (i / 5) * (sw + 4), sw, sw};
        Color c = swatches[i].a ? swatches[i] : kPartColor;
        DrawRectangleRec(b, c);
        Color now = m_doc.bodyColor(m_selectedBody);
        bool cur = (now.a == 0 && i == 0) || (swatches[i].a && now.r == c.r && now.g == c.g && now.b == c.b);
        bool hov = CheckCollisionPointRec(mouse, b);
        DrawRectangleLinesEx(b, cur || hov ? 2.0f : 1.0f, cur ? kAccent : hov ? kText : col::border);
        if (hov) setTip(900 + i, b, names[i], nullptr);
        if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            beginChange();
            if (m_selectedBody <= 1) m_doc.color = swatches[i];
            else if (swatches[i].a) m_doc.bodyColors[m_selectedBody] = swatches[i];
            else m_doc.bodyColors.erase(m_selectedBody);
            if (m_build.bodyIds.size() > 1) message("Coloured " + m_doc.bodyName(m_selectedBody) + " (click a body in the browser to pick another)");
            m_dirty = true;
            updateTitle();
            m_colorPicker = false;
        }
    }
    // a click anywhere else closes it
    if (!inside && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && mouse.y > m_colorAnchor.y) m_colorPicker = false;
}

// Properties: size, volume and an estimate of the printed weight of each body.
// F1: every keyboard shortcut on one card, in three columns: the part, the sketch, and everywhere.
void App::drawKeysPanel() {
    if (!m_keysPanel) return;
    static const char* model[][2] = {
        {"K", "New sketch"}, {"E", "Extrude"}, {"F", "Fillet"}, {"H", "Hole"}, {"Q", "Press pull face"}, {"M", "Move/Copy"}, {"J", "Joint"},
        {"I", "Measure"}, {"A", "Colour"}, {"V", "Hide / show, or show all"}, {"L / R / C", "Sketch line, rectangle, circle"}, {"S", "Search commands at the mouse"}, {"F6", "Fit to screen"}, {"0 - 3", "Home, front, top, right view"},
        {"Shift+V", "Revolve"}, {"Shift+A", "Pattern"}, {"Shift+I", "Mirror"},
        {"Click", "Pick a face, edge or area"}, {"Double-click", "All of the part"}, {"Del", "Delete the selected"}, {"F2", "Rename the selected"}, {"Ctrl+C / Ctrl+V", "Copy / paste bodies"}, {"Drag a part", "Move it (Shift: up, Alt: no snap)"}, {"Ctrl+D", "Duplicate the selected"}, {"Enter", "Edit selected feature / OK"}, {"Esc", "Cancel"}};
    static const char* general[][2] = {
        {"Ctrl+Z / Ctrl+Y", "Undo / redo"}, {"Ctrl+S", "Save (Shift: save a copy)"}, {"Ctrl+O / Ctrl+N", "Open / new, in a tab"}, {"Ctrl+Tab", "Next tab (Shift: back)"}, {"Ctrl+W", "Close the tab"}, {"Ctrl+P", "Data panel (saved models)"},
        {"Ctrl+I", "Import a file"}, {"Ctrl+E", "Export STL"}, {"Right drag", "Orbit"}, {"Middle drag", "Pan"}, {"Wheel", "Zoom (double-click: fit)"}, {"F1", "This list"},
        {"Ctrl+K", "Search commands"}, {"Ctrl+,", "Settings"}, {"Ctrl+H", "Version history"}, {"Ctrl+B", "Build everything again"}, {"Ctrl+Alt+B", "Browser on / off"}, {"F11", "Fullscreen on / off"}, {"Ctrl + / Ctrl -", "Bigger / smaller UI"}, {"Ctrl+0", "Automatic UI size"}};
    static const char* sketch[][2] = {
        {"L", "Line"}, {"A", "Arc"}, {"W", "Spline"}, {"R", "Rectangle"}, {"C", "Circle"}, {"D", "Dimension (drives the sketch)"},
        {"F", "Fillet a corner"}, {"T", "Trim"}, {"U", "Extend"}, {"O", "Offset"}, {"P", "Project a face"}, {"X", "Construction on/off"}, {"M", "Move/Copy"}, {"I", "Measure, Esc: back"}, {"S", "Search commands at the mouse"},
        {"Shift+O", "Slot"}, {"Shift+P", "Polygon"}, {"Shift+T", "Text"}, {"Shift+I", "Mirror"}, {"Esc", "Select / move"},
        {"Del", "Delete selected shape"}, {"Ctrl+C / Ctrl+V", "Copy / paste shapes"}, {"Ctrl+D", "Duplicate shapes"}, {"Tab", "Next number while drawing"}, {"Alt", "Hold: no snapping"}, {"Enter", "Tool away / finish sketch"}};
    int nm = sizeof(model) / sizeof(model[0]), ng = sizeof(general) / sizeof(general[0]), ns = sizeof(sketch) / sizeof(sketch[0]);
    const int most = std::max({nm, ng, ns});
    const float y = (float)kToolbarH + 8, colW = std::min(300.0f, (ui::screenW() - 36) / 3), w = colW * 3 + 28;
    const float lh = std::clamp(std::floor((ui::screenH() - kStatusBarH - 8 - y - 72) / most), 14.0f, 20.0f), h = 72 + lh * most;
    const float x = std::round((ui::screenW() - w) / 2);
    Rectangle r = {x, y, w, h};
    DrawRectangleRec(r, col::panel);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    if (CheckCollisionPointRec(GetMousePosition(), r)) m_mouseUsed = true;
    titleBar({x + 1, y + 1, w - 2, 30}, "Keyboard shortcuts");
    if (closeButton({x + w - 26, y + 5, 20, 22})) m_keysPanel = false;
    auto column = [&](float cx, const char* title, const char* (*rows)[2], int n) {
        text(title, cx, y + 42, 12, col::subtle, Weight::Bold);
        for (int i = 0; i < n; i++) {
            float ty = y + 62 + i * lh;
            uiDrawText(rows[i][0], (int)cx, (int)ty, 15, kHighlight);
            uiDrawText(rows[i][1], (int)(cx + 130), (int)ty, 15, kText);
        }
    };
    column(x + 14, "PART", model, nm);
    column(x + 14 + colW, "SKETCH", sketch, ns);
    column(x + 14 + colW * 2, "EVERYWHERE", general, ng);
}

// Settings (gear in the app bar, Ctrl+,): every program-wide choice in one window.
// Changes take effect at once and are saved straight away (settings.txt, theme.txt, uisize.txt).
void App::drawSettingsPanel() {
    if (!m_settingsOpen) { m_settingsRect = {}; return; }
    static const char* tabs[] = {"Appearance", "View & mouse", "Files", "3D printing", "Updates"};
    const float rowH = 32, w = 620, labelW = 170;
    float h = 32 + 34 + 10 * rowH + 20 + 44;  // title, tabs, the tallest page (Updates), footer
    float x = kViewLeft + (ui::screenW() - kViewLeft - w) / 2;
    h = std::min(h, ui::screenH() - kToolbarH - kStatusH - 16);  // small windows
    h = std::max(h, 32 + 34 + 6 * rowH + 20 + 44);
    float y = std::max((float)kToolbarH + 8, (ui::screenH() - kStatusH - h + kToolbarH) / 2);
    Rectangle r = {x, y, w, h};
    m_settingsRect = r;
    DrawRectangleRec(r, col::panel);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    titleBar({x + 1, y + 1, w - 2, 30}, "Settings");
    if (CheckCollisionPointRec(GetMousePosition(), r)) m_mouseUsed = true;
    if (closeButton({x + w - 26, y + 5, 20, 22})) { m_settingsOpen = false; return; }

    // classic tabs along the top of the page
    float tx = x + 10, ty = y + 40;
    float pageTop = ty + 26;
    DrawLine((int)x + 1, (int)pageTop, (int)(x + w - 1), (int)pageTop, col::border);
    for (int t = 0; t < 5; t++) {
        float tw = textWidth(tabs[t], 13, Weight::Bold) + 28;
        Rectangle tr = {tx, ty + (m_settingsTab == t ? 0 : 3), tw, 26.0f - (m_settingsTab == t ? 0 : 3) + (m_settingsTab == t ? 1 : 0)};
        bool hover = CheckCollisionPointRec(GetMousePosition(), tr);
        DrawRectangleRec(tr, m_settingsTab == t ? col::panel : (hover ? col::hover : col::tabBar));
        DrawRectangleLinesEx({tr.x, tr.y, tr.width, tr.height + (m_settingsTab == t ? 0 : 0)}, 1.0f, col::border);
        if (m_settingsTab == t) DrawRectangle((int)tr.x + 1, (int)pageTop, (int)tr.width - 2, 1, col::panel);
        textCentered(tabs[t], tr, 13, m_settingsTab == t ? kText : kSubtle, m_settingsTab == t ? Weight::Bold : Weight::Regular);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_settingsTab = t;
        tx += tw + 2;
    }

    float cy = pageTop + 14;
    float cx = x + 14 + labelW, cw = w - 28 - labelW;  // where the buttons go
    auto label = [&](const char* t) { uiDrawText(t, (int)x + 20, (int)cy + 4, 15, kText); };
    // a row of push buttons, the chosen one pressed in; returns the clicked index or -1
    auto choice = [&](const char* text, const std::vector<std::string>& opts, int current, float total = 0) {
        label(text);
        if (total <= 0) total = std::min(cw, 110.0f * opts.size());
        float gap = 4, bw = (total - gap * (opts.size() - 1)) / opts.size(), bx = cx;
        int picked = -1;
        for (size_t i = 0; i < opts.size(); i++) {
            if (button({bx, cy, bw, 24}, opts[i].c_str(), current == (int)i) && current != (int)i) picked = (int)i;
            bx += bw + gap;
        }
        cy += rowH;
        return picked;
    };

    if (m_settingsTab == 0) {
        std::vector<std::string> names;
        for (int t = 0; t < ui::themeCount(); t++) names.push_back(ui::themeName(t));
        int p = choice("Theme", names, ui::currentTheme());
        if (p >= 0) pickTheme(p);
        static const int sizes[] = {0, 100, 125, 150, 175, 200, 250};
        int cur = -1;
        for (int i = 0; i < 7; i++) if (ui::scaleSetting() == sizes[i]) cur = i;
        p = choice("UI size", {"Auto", "100%", "125%", "150%", "175%", "200%", "250%"}, cur, cw);
        if (p >= 0) setUiScale(sizes[p]);
        p = choice("Fullscreen  (F11)", {"Off", "On"}, IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE) ? 1 : 0);
        if (p >= 0) ToggleBorderlessWindowed();
        uiDrawText("UI size also: Ctrl + / Ctrl - / Ctrl 0 (automatic).", (int)cx, (int)cy + 4, 13, kSubtle);
    } else if (m_settingsTab == 1) {
        int p = choice("Grid", {"Show", "Hide"}, m_showGrid ? 0 : 1);
        if (p >= 0) { m_showGrid = p == 0; saveSettings(); }
        p = choice("Edges", {"Show", "Hide"}, m_showEdges ? 0 : 1);
        if (p >= 0) { m_showEdges = p == 0; saveSettings(); }
        p = choice("Camera", {"Perspective", "Orthographic"}, m_orbit.orthoChosen() ? 1 : 0, 230);
        if (p >= 0) { m_orbit.setOrtho(p == 1); saveSettings(); }
        static const float speeds[] = {0.5f, 1.0f, 1.8f};
        int cur = m_orbit.orbitSpeed < 0.75f ? 0 : (m_orbit.orbitSpeed > 1.4f ? 2 : 1);
        p = choice("Orbit speed", {"Slow", "Normal", "Fast"}, cur);
        if (p >= 0) { m_orbit.orbitSpeed = speeds[p]; saveSettings(); }
        p = choice("Mouse wheel", {"Up = closer", "Up = further"}, m_orbit.invertZoom ? 1 : 0, 230);
        if (p >= 0) { m_orbit.invertZoom = p == 1; saveSettings(); }
        uiDrawText("Right drag or Shift + middle drag: orbit.  Middle drag: pan.", (int)cx, (int)cy + 4, 13, kSubtle);
    } else if (m_settingsTab == 2) {
        static const int mins[] = {0, 1, 2, 5, 10};
        int cur = -1;
        for (int i = 0; i < 5; i++) if (m_autosaveMinutes == mins[i]) cur = i;
        int p = choice("Autosave", {"Off", "1 min", "2 min", "5 min", "10 min"}, cur, cw);
        if (p >= 0) {
            m_autosaveMinutes = mins[p];
            m_autosaveOn = m_autosaveAllowed && m_autosaveMinutes > 0;
            m_lastAutosave = GetTime();
            saveSettings();
            message(p == 0 ? "Autosave off: remember Ctrl+S" : "Autosave every " + std::to_string(mins[p]) + " min");
        }
        p = choice("Versions", {"Every save", "Only by hand"}, m_versionOnSave ? 0 : 1, 230);
        if (p >= 0) { m_versionOnSave = p == 0; saveSettings(); }
        p = choice("Start with", {"Home screen", "New design"}, m_showStart ? 0 : 1, 230);
        if (p >= 0) { m_showStart = p == 0; saveSettings(); }
        label("Recent files");
        std::string lbl = "Clear the list (" + std::to_string(m_recent.size()) + ")";
        if (button({cx, cy, 224, 24}, lbl.c_str(), false, !m_recent.empty())) clearRecent();
        cy += rowH;
        uiDrawText("Autosave keeps a copy of unsaved work and offers it back after a crash.", (int)cx, (int)cy + 4, 13, kSubtle);
        uiDrawText("Versions: see them all with the clock button (Ctrl+H).", (int)cx, (int)cy + 22, 13, kSubtle);
        cy += 46;
        label("Program files");
        if (button({cx, cy, 224, 24}, "Open the folder")) openInSystem(files::folder());
        uiDrawText("Settings and autosave copies", (int)cx + 234, (int)cy + 5, 13, kSubtle);
    } else if (m_settingsTab == 4) {
        drawUpdatesPage(x, cx, cy, cw, rowH, y + h - 54);
    } else {
        int p = choice("Material", {"PLA", "PETG", "ABS", "TPU"}, m_material, 300);
        if (p >= 0) { m_material = p; saveSettings(); }
        label("Infill");
        if (numberField(854, {cx, cy, 60, 24}, m_infill)) { m_infill = std::clamp(m_infill, 0.0f, 100.0f); saveSettings(); }
        m_infill = std::clamp(m_infill, 0.0f, 100.0f);
        uiDrawText("%", (int)(cx + 66), (int)cy + 4, 15, kSubtle);
        cy += rowH;
        uiDrawText("Used for the weight and filament guess in Properties.", (int)cx, (int)cy + 4, 13, kSubtle);
    }

    // footer
    float fy = y + h - 40;
    DrawLine((int)x + 1, (int)fy - 6, (int)(x + w - 1), (int)fy - 6, col::border);
    if (button({x + 12, fy, 150, 28}, "Reset to defaults")) resetSettings();
    uiDrawText("Changes work straight away and are remembered.", (int)x + 174, (int)fy + 7, 13, kSubtle);
    if (button({x + w - 102, fy, 90, 28}, "Close")) m_settingsOpen = false;
}

// Settings > Updates: which version this is, look for a newer one on GitHub, download it
// and restart into it. A token is only needed while the repository is private.
void App::drawUpdatesPage(float x, float cx, float cy, float cw, float rowH, float bottom) {
    using upd::State;
    auto label = [&](const char* t) { uiDrawText(t, (int)x + 20, (int)cy + 4, 15, kText); };
    State st = m_updater.state();
    upd::Release rel = m_updater.release();
    bool busy = st == State::Checking || st == State::Downloading;

    label("This version");
    std::string mine = upd::currentVersion();
    uiDrawText(mine == "dev" ? "dev (built by hand, not a release)" : mine.c_str(), (int)cx, (int)cy + 4, 15, kText);
    cy += rowH;

    label("Look at start");
    for (int i = 0; i < 2; i++) {
        bool on = (i == 0) == m_updateCheckOnStart;
        if (button({cx + i * 114, cy, 110, 24}, i == 0 ? "On" : "Off", on) && !on) { m_updateCheckOnStart = i == 0; saveSettings(); }
    }
    cy += rowH;

    label("GitHub");
    std::string status;
    Color sc = kSubtle;
    switch (st) {
        case State::Idle:        status = "Not checked yet"; break;
        case State::Checking:    status = "Looking on GitHub..."; break;
        case State::UpToDate:    status = "Up to date: " + rel.tag + " is the newest"; break;
        case State::Available:   status = rel.tag + " is out!"; sc = kAccent; break;
        case State::Downloading: status = "Downloading " + rel.tag + "..."; break;
        case State::Ready:       status = rel.tag + " is downloaded and ready"; sc = kAccent; break;
        case State::Failed:      status = m_updater.error(); sc = kError; break;
    }
    float bw = 190;
    if (st == State::Available) {
        std::string t = "Download " + rel.tag;
        if (button({cx, cy, bw, 24}, t.c_str(), true)) m_updater.download();
    } else if (st == State::Ready) {
        if (button({cx, cy, bw, 24}, "Restart now", true)) restartForUpdate();
    } else if (st == State::Downloading) {
        Rectangle bar = {cx, cy + 4, bw, 16};
        DrawRectangleRec(bar, col::field);
        DrawRectangleRec({bar.x, bar.y, bar.width * m_updater.progress(), bar.height}, kAccent);
        DrawRectangleLinesEx(bar, 1.0f, kBorder);
    } else {
        if (button({cx, cy, bw, 24}, "Check now", false, !busy)) m_updater.check();
    }
    // the status line, wrapped to two lines if it is long (error messages)
    {
        float tx = cx + bw + 12, maxW = cw - bw - 12;
        std::string line1 = status, line2;
        while (textWidth(line1, 13) > maxW) {
            size_t cut = line1.rfind(' ');
            if (cut == std::string::npos) break;
            line2 = line1.substr(cut + 1) + (line2.empty() ? "" : " " + line2);
            line1 = line1.substr(0, cut);
        }
        uiDrawText(line1.c_str(), (int)tx, (int)cy + (line2.empty() ? 5 : -3), 13, sc);
        if (!line2.empty()) uiDrawText(line2.c_str(), (int)tx, (int)cy + 13, 13, sc);
    }
    cy += rowH;

    // A token is only for a private repository: nothing to see here unless one is saved, or GitHub hides the releases
    if (!m_updater.token().empty()) {
        label("GitHub token");
        if (button({cx, cy, bw, 24}, "Remove token")) { m_updater.setToken(""); message("Token removed"); }
        std::string t = m_updater.token();
        std::string shown = "Token saved (" + t.substr(0, std::min<size_t>(8, t.size())) + "...)";
        uiDrawText(shown.c_str(), (int)(cx + bw + 12), (int)cy + 5, 13, kSubtle);
        cy += rowH;
    } else if (st == State::Failed && m_updater.error().find("private") != std::string::npos) {
        label("GitHub token");
        if (button({cx, cy, bw, 24}, "Paste token")) {
            const char* clip = GetClipboardText();
            std::string t = clip ? clip : "";
            if (t.size() < 20) message("Copy the token on GitHub first, then click Paste token");
            else { m_updater.setToken(t); message("Token saved"); m_updater.check(); }
        }
        uiDrawText("Only while the repository is private: a read-only", (int)(cx + bw + 12), (int)cy - 3, 13, kSubtle);
        uiDrawText("GitHub token (Contents: Read). See README.", (int)(cx + bw + 12), (int)cy + 13, 13, kSubtle);
        cy += rowH;
    }
    cy += 4;

    if (!rel.notes.empty() && st != State::Idle && st != State::Failed) {
        text("New in " + rel.tag + ":", x + 20, cy, 13, kText, Weight::Bold);
        cy += 20;
        // all of it, in whole lines; the wheel scrolls
        Rectangle area = {x + 20, cy, m_settingsRect.width - 40, bottom - cy};
        const float lineH = 18, wide = area.width - 26;
        if (m_notesFor != rel.tag || m_notesLines.empty()) {
            m_notesFor = rel.tag;
            m_notesLines.clear();
            m_notesScroll = 0;
            std::istringstream in(upd::plainNotes(rel.notes));
            for (std::string para; std::getline(in, para);) {
                const bool point = para.rfind("- ", 0) == 0;
                std::istringstream words(para);
                std::string line, word;
                while (words >> word) {
                    if (!line.empty() && textWidth(line + " " + word, 13) > wide) { m_notesLines.push_back(line); line = point ? "   " : ""; }
                    line += (line.empty() || line == "   " ? "" : " ") + word;
                }
                m_notesLines.push_back(line);
            }
        }
        float all = m_notesLines.size() * lineH, most = std::max(0.0f, all - area.height);
        if (CheckCollisionPointRec(GetMousePosition(), area)) m_notesScroll -= GetMouseWheelMove() * 3 * lineH;
        m_notesScroll = std::clamp(m_notesScroll, 0.0f, most);
        for (size_t i = (size_t)(m_notesScroll / lineH); i < m_notesLines.size(); i++) {
            float ly = area.y + (i - std::floor(m_notesScroll / lineH)) * lineH;
            if (ly + lineH > area.y + area.height + 1) break;
            uiDrawText(m_notesLines[i].c_str(), (int)area.x + 8, (int)ly, 13, kSubtle);
        }
        if (most > 0) {  // where in the text this is
            float bar = std::max(20.0f, area.height * area.height / all);
            DrawRectangleRec({area.x + area.width - 5, area.y, 5, area.height}, col::field);
            DrawRectangleRec({area.x + area.width - 5, area.y + (area.height - bar) * m_notesScroll / most, 5, bar}, col::faint);
        }
    } else {
        uiDrawText("New versions come from the Releases page on GitHub. Your designs and settings", (int)x + 20, (int)cy, 13, kSubtle);
        uiDrawText("stay as they are; the old program is swapped for the new one and restarted.", (int)x + 20, (int)cy + 18, 13, kSubtle);
    }
}

void App::drawMassPanel() {
    if (!m_massPanel) return;
    static const char* names[4] = {"PLA", "PETG", "ABS", "TPU"};
    static const float density[4] = {1.24f, 1.27f, 1.04f, 1.21f};  // g/cm^3
    const std::vector<BodyStats>& st = stats();
    float lh = 21, w = 420;
    float h = 104 + lh * 4 * std::max<size_t>(1, st.size());
    float x = kPanelLeft + 12, y = (float)kToolbarH + 12;
    if (m_interference) y += 60 + 22 * (m_overlaps.size() + m_motionHits.size() + 1) + 8;  // below the interference panel
    Rectangle r = {x, y, w, h};
    DrawRectangleRec(r, col::overlay);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    if (CheckCollisionPointRec(GetMousePosition(), r)) m_mouseUsed = true;
    titleBar({x + 1, y + 1, w - 2, 24}, "PROPERTIES");
    if (closeButton({x + w - 24, y + 3, 20, 20})) m_massPanel = false;
    float bx = x + 10, by = y + 36;
    for (int i = 0; i < 4; i++)
        if (button({bx + i * 54, by, 50, 24}, names[i], m_material == i, true)) { m_material = i; saveSettings(); }
    uiDrawText("Infill", (int)(bx + 226), (int)by + 4, 15, kSubtle);
    if (numberField(852, {bx + 270, by, 50, 24}, m_infill)) { m_infill = std::clamp(m_infill, 0.0f, 100.0f); saveSettings(); }
    m_infill = std::clamp(m_infill, 0.0f, 100.0f);
    uiDrawText("%", (int)(bx + 324), (int)by + 4, 15, kSubtle);
    float ty = by + 34;
    if (st.empty()) uiDrawText("No solid yet.", (int)bx, (int)ty, 15, kSubtle);
    for (const BodyStats& s : st) {
        // A printed part is its walls (about 1.2 mm all round: 3 lines of 0.4 mm) plus infill inside.
        double shell = std::min(s.volume, s.area * 1.2);
        double printed = shell + (s.volume - shell) * m_infill / 100.0;
        double grams = printed / 1000.0 * density[m_material];
        double metres = printed / (PI * 0.875 * 0.875) / 1000.0;  // 1.75 mm filament
        Vector3 d = Vector3Subtract(s.hi, s.lo);
        std::string l1 = m_doc.bodyName(s.body) + ":  " + fmt(d.x) + " x " + fmt(-0.0f + d.z) + " x " + fmt(d.y) + " mm (X, Y, Z up)";
        std::string l2 = "  Volume " + fmt((float)(s.volume / 1000.0)) + " cm\xC2\xB3, surface " + fmt((float)(s.area / 100.0)) + " cm\xC2\xB2";
        std::string l3 = "  About " + fmt((float)std::round(grams * 10) / 10) + " g of " + names[m_material] + ", " + fmt((float)std::round(metres * 100) / 100) + " m of filament";
        uiDrawText(l1.c_str(), (int)bx, (int)ty, 15, kText);
        uiDrawText(l2.c_str(), (int)bx, (int)(ty + lh), 15, kSubtle);
        uiDrawText(l3.c_str(), (int)bx, (int)(ty + 2 * lh), 15, kSubtle);
        const Vector3 centre = toUser(s.centre);
        std::string l4 = "  Centre of mass (cross): " + fmt(centre.x) + ", " + fmt(centre.y) + ", " + fmt(centre.z) + " mm";
        uiDrawText(l4.c_str(), (int)bx, (int)(ty + 3 * lh), 15, kSubtle);
        ty += 4 * lh;
    }
    uiDrawText("Weight is a guess: 1.2 mm walls plus infill. Your slicer knows better.", (int)bx, (int)(ty + 4), 13, kSubtle);
}

// The left edge of something `w` wide at height y: in the middle of the view, but clear of an open dialog
float App::viewMiddle(float y, float w) const {
    float right = ui::screenW(), x = kViewLeft + (right - kViewLeft - w) / 2;
    if (panelVisible() && m_dialogRect.y + m_dialogRect.height > y) right = m_dialogRect.x;
    if (m_stressOpen && m_stressRect.y + m_stressRect.height > y) right = std::min(right, m_stressRect.x);
    return std::round(std::max(kViewLeft + 4.0f, std::min(x, right - 6 - w)));
}

// A bar with the settings of something that is on in the view (section, overhang...), over the view toolbar. More of them stack.
Rectangle App::viewBar(float w, const char* title) {
    const float h = 38;
    m_viewBarTop -= h + 6;
    const Rectangle r = {viewMiddle(m_viewBarTop, w), m_viewBarTop, w, h};
    DrawRectangleRec(r, col::overlay);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    if (CheckCollisionPointRec(GetMousePosition(), r)) m_mouseUsed = true;
    text(title, r.x + 12, r.y + 12, 13, col::text, Weight::Bold);
    return r;
}

void App::drawOverhangPanel() {
    if (!m_overhang) return;
    // area that needs support, for the read-out
    double area = overhangArea(m_build, m_overhangAngle);
    const auto [x, y, w, h] = viewBar(560, "Overhang");
    float bx = x + 86;
    if (button({bx, y + 7, 22, 24}, "-", false, true)) m_overhangAngle = std::max(0.0f, m_overhangAngle - 5);
    numberField(851, {bx + 24, y + 7, 50, 24}, m_overhangAngle);
    if (button({bx + 76, y + 7, 22, 24}, "+", false, true)) m_overhangAngle = std::min(89.0f, m_overhangAngle + 5);
    m_overhangAngle = std::clamp(m_overhangAngle, 0.0f, 89.0f);
    uiDrawText("\xC2\xB0", (int)(bx + 100), (int)y + 11, 15, kSubtle);
    std::string t = area < 0.5 ? std::string("no support needed") : fmt((float)std::round(area)) + " mm\xC2\xB2 needs support";
    uiDrawText(t.c_str(), (int)(bx + 116), (int)y + 11, 15, area < 0.5 ? kText : col::tooltipWarn);
    if (button({x + w - 132, y + 7, 98, 24}, "Best way up", false, !m_build.empty)) bestWayUp();
    if (closeButton({x + w - 27, y + 9, 20, 20})) m_overhang = false;
}

void App::drawThinPanel() {
    if (!m_thin) return;
    double thinArea = 0;
    for (size_t k = 0; k < m_thinValues.size() && k < m_build.tris.size(); k++)
        if (m_thinValues[k] < m_thinLimit) {
            const Triangle3& t = m_build.tris[k];
            thinArea += Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) / 2;
        }
    const auto [x, y, w, h] = viewBar(540, "Thinner than");
    float bx = x + 106;
    if (button({bx, y + 7, 22, 24}, "-", false, true)) m_thinLimit = std::max(0.1f, m_thinLimit - 0.2f);
    numberField(853, {bx + 24, y + 7, 50, 24}, m_thinLimit);
    if (button({bx + 76, y + 7, 22, 24}, "+", false, true)) m_thinLimit = std::min(10.0f, m_thinLimit + 0.2f);
    m_thinLimit = std::clamp(m_thinLimit, 0.1f, 5.0f);
    uiDrawText("mm", (int)(bx + 102), (int)y + 11, 15, kSubtle);
    std::string t = thinArea < 0.5 ? std::string("no thin walls (yellow: under twice that)")
                                   : fmt((float)std::round(thinArea)) + " mm\xC2\xB2 too thin (red)";
    uiDrawText(t.c_str(), (int)(bx + 134), (int)y + 11, 15, thinArea < 0.5 ? kText : kError);
    if (closeButton({x + w - 27, y + 9, 20, 20})) m_thin = false;
}

// Motion study: one slider per moving joint, Play (back and forth), Gravity (let go) and Contact.
void App::drawMotionStudyPanel() {
    if (!m_studyOpen) return;
    std::vector<const Feature*> joints = movingJoints(m_doc, m_build);
    float w = 430, rowH = 30;
    float h = 112 + rowH * std::max<size_t>(1, joints.size());
    if (joints.empty()) {
        // Nothing moves yet: say how to get there, with buttons for each step
        h = 236;
        Rectangle cube = cubeRect();
        float x = floatRight() - w, y = cube.y + cube.height + 10;
        Rectangle r = {x, y, w, h};
        DrawRectangleRec(r, col::overlay);
        DrawRectangleLinesEx(r, 1.0f, col::border);
        if (CheckCollisionPointRec(GetMousePosition(), r)) m_mouseUsed = true;
        titleBar({x + 1, y + 1, w - 2, 24}, "MOTION STUDY");
        if (closeButton({x + w - 24, y + 3, 20, 20})) { openMotionStudy(false); return; }
        bool two = m_build.bodyIds.size() > 1;
        const char* lines[] = {
            "Nothing moves yet. A simulation needs a moving joint:",
            two ? "1. You have two or more bodies: good." : "1. Make two bodies (Extrude, Operation: New body).",
            "2. Add a Hinge, Turn or Slider joint between them",
            "    (buttons below, or the JOINTS group on the toolbar).",
            "3. Come back here: drag the sliders, Play or Gravity.",
        };
        float ty = y + 38;
        for (int k = 0; k < 5; k++) { uiDrawText(lines[k], (int)x + 10, (int)ty, 15, k == 1 && two ? kSubtle : kText); ty += 21; }
        ty += 8;
        if (button({x + 10, ty, 96, 26}, "Hinge", false, two)) { openMotionStudy(false); startJoint(3); return; }
        if (button({x + 112, ty, 96, 26}, "Turn", false, two)) { openMotionStudy(false); startJoint(1); return; }
        if (button({x + 214, ty, 96, 26}, "Slider", false, two)) { openMotionStudy(false); startJoint(2); return; }
        ty += 34;
        uiDrawText("Or open a ready-made mechanism:", (int)x + 10, (int)ty + 5, 15, kSubtle);
        if (button({x + 236, ty, 184, 26}, "Robot arm example")) { openExample(33); openMotionStudy(true); return; }
        return;
    }
    Rectangle cube = cubeRect();
    float x = floatRight() - w, y = cube.y + cube.height + 10;
    Rectangle r = {x, y, w, h};
    DrawRectangleRec(r, col::overlay);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    Vector2 mp = GetMousePosition();
    if (CheckCollisionPointRec(mp, r)) m_mouseUsed = true;
    titleBar({x + 1, y + 1, w - 2, 24}, "MOTION STUDY");
    if (closeButton({x + w - 24, y + 3, 20, 20})) { openMotionStudy(false); return; }
    // buttons
    float bx = x + 8, by = y + 36;
    if (button({bx, by, 70, 24}, m_motionPlaying ? "Pause" : "Play", m_motionPlaying, !joints.empty())) {
        m_motionPlaying = !m_motionPlaying;
        m_motionOnly = -1;
        m_gravityOn = false;
        if (m_motionPlaying) {
            // carry on from where the first joint stands now, so Play doesn't jump
            m_studyTime = 0;
            if (!joints.empty()) {
                const Feature* j = joints.front();
                float span = j->motionMax - j->motionMin;
                float s = std::fabs(span) > 1e-6f ? std::clamp((jointValue(m_doc, *j, m_jointValues) - j->motionMin) / span, 0.0f, 1.0f) : 0;
                m_studyTime = std::acos(1 - 2 * s) * 4.0 / (2 * PI);
            }
        }
    }
    if (button({bx + 76, by, 76, 24}, "Gravity", m_gravityOn, !joints.empty())) {
        m_gravityOn = !m_gravityOn;
        m_motionPlaying = false;
        m_jointSpeeds.clear();
        m_gravityModel.clear();
        m_studyNote = m_gravityOn ? "Let go: parts fall, swing and settle (drag a slider to lift one again)" : "";
    }
    if (button({bx + 158, by, 60, 24}, "Reset", false, !joints.empty())) {
        m_motionPlaying = m_gravityOn = false;
        m_jointValues.clear();
        m_jointSpeeds.clear();
        m_studyNote.clear();
    }
    if (button({bx + 224, by, 76, 24}, "Contact", m_studyContact, true)) {
        m_studyContact = !m_studyContact;
        m_gravityModel.clear();
    }
    if (CheckCollisionPointRec(mp, {bx + 224, by, 76, 24}))
        setTip(9103, {bx + 224, by, 76, 24}, "Contact", "On: moving parts stop where they\ntouch another body (worked out\nonce, from the bodies' shapes).");
    static const float speeds[] = {0.25f, 0.5f, 1, 2};
    int sp = 2;
    for (int k = 0; k < 4; k++)
        if (std::fabs(m_studySpeed - speeds[k]) < 1e-3f) sp = k;
    if (button({bx + 306, by, 22, 24}, "-", false, sp > 0)) m_studySpeed = speeds[std::max(0, sp - 1)];
    std::string spText = sp == 0 ? "1/4x" : sp == 1 ? "1/2x" : sp == 2 ? "1x" : "2x";
    textCentered(spText, {bx + 328, by, 40, 24}, 14, kText);
    if (button({bx + 368, by, 22, 24}, "+", false, sp < 3)) m_studySpeed = speeds[std::min(3, sp + 1)];
    // one row per joint
    float ry = by + 34;
    if (joints.empty()) uiDrawText("No moving joints: set Motion on a joint (Turn, Slide, Hinge).", (int)x + 10, (int)ry + 6, 15, kSubtle);
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_studyDrag = -1;
    for (const Feature* j : joints) {
        std::string unit = j->motion == 2 ? " mm" : "\xC2\xB0";
        std::string name = j->name + " (" + m_doc.bodyName(std::max(1, j->body)) + ")";
        while (name.size() > 4 && uiMeasure(name.c_str(), 15) > 130) name = name.substr(0, name.size() - 4) + "..";
        uiDrawText(name.c_str(), (int)x + 10, (int)ry + 6, 15, kText);
        float v = jointValue(m_doc, *j, m_jointValues);
        float lo = std::min(j->motionMin, j->motionMax), hi = std::max(j->motionMin, j->motionMax);
        Rectangle bar = {x + 148, ry + 12, 190, 4};
        float t = hi - lo > 1e-6f ? std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f) : 0;
        bool linked = j->linkJoint >= 0;
        ui::slider(bar, t, m_studyDrag == j->id, !linked);
        if (m_studyContact && j->linkJoint < 0)
            if (auto it = m_studyLimits.find(j->id); m_limitsValid && it != m_studyLimits.end() && hi - lo > 1e-6f) {
                // the part of the range it can't reach (it would hit something) in red
                float a = (it->second.first - lo) / (hi - lo), b = (it->second.second - lo) / (hi - lo);
                const Color red = kError;
                if (a > 0.002f) DrawRectangle((int)bar.x, (int)bar.y, (int)(bar.width * a), (int)bar.height, red);
                if (b < 0.998f) DrawRectangle((int)(bar.x + bar.width * b), (int)bar.y, (int)(bar.width * (1 - b)) + 1, (int)bar.height, red);
            }
        if (!linked && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mp, {bar.x - 6, ry + 2, bar.width + 12, 24})) {
            m_studyDrag = j->id;
            m_motionPlaying = false;
        }
        if (m_studyDrag == j->id) {
            float want = lo + (hi - lo) * std::clamp((mp.x - bar.x) / bar.width, 0.0f, 1.0f);
            float got = clampJoint(*j, want);
            m_jointValues[j->id] = got;
            m_jointSpeeds[j->id] = 0;
            m_studyNote = std::fabs(got - want) > 1e-3f ? j->name + " stops: it touches another body" : "";
        }
        std::string val = linked ? "linked" : fmt(std::round(v * 10) / 10) + unit;
        uiDrawText(val.c_str(), (int)(bar.x + bar.width + 12), (int)ry + 6, 15, linked ? kSubtle : kText);
        ry += rowH;
    }
    std::string note = m_studyNote.empty() ? std::string("Drag a slider to move a joint. Gravity lets hinged parts fall.") : m_studyNote;
    uiDrawText(note.c_str(), (int)x + 10, (int)(y + h - 26), 14, m_studyNote.find("touches") != std::string::npos ? col::tooltipWarn : kSubtle);
}

void App::drawExplodePanel() {
    if (!m_explodeOn) return;
    const auto [x, y, w, h] = viewBar(m_build.bodyIds.size() < 2 ? 480 : 380, "Exploded view");
    Rectangle bar = {x + 118, y + 17, 220, 4};
    ui::slider(bar, m_explode, m_explodeDrag);
    Vector2 mp = GetMousePosition();
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mp, {bar.x - 6, y + 7, bar.width + 12, 24})) m_explodeDrag = true;
    if (m_explodeDrag) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_explode = std::clamp((mp.x - bar.x) / bar.width, 0.0f, 1.0f);
        else m_explodeDrag = false;
    }
    if (m_build.bodyIds.size() < 2) uiDrawText("needs 2+ bodies", (int)(bar.x + bar.width + 10), (int)y + 12, 13, kSubtle);
    if (closeButton({x + w - 27, y + 9, 20, 20})) m_explodeOn = false;
}

void App::drawInterferencePanel() {
    if (!m_interference) return;
    std::vector<std::pair<std::string, Color>> lines;
    if (m_build.bodyIds.size() < 2) lines.push_back({"Only one body: nothing to collide with.", kSubtle});
    else if (m_overlaps.empty() && m_motionHits.empty()) lines.push_back({"No bodies overlap.", kText});
    for (const Overlap& o : m_overlaps)
        lines.push_back({m_doc.bodyName(o.bodyA) + " and " + m_doc.bodyName(o.bodyB) + " overlap: " + fmt((float)o.volume) + " mm\xC2\xB3 (red)", kError});
    bool anyMotion = false;
    for (const Feature& f : m_doc.features)
        if (f.type == FeatureType::Joint && f.motion) anyMotion = true;
    for (const MotionHit& h : m_motionHits) {
        const Feature* j = m_doc.find(h.jointId);
        if (!j) continue;
        bool already = false;  // overlapping where it stands: the line above says so already
        for (const Overlap& o : m_overlaps)
            if ((o.bodyA == j->body && o.bodyB == h.otherBody) || (o.bodyB == j->body && o.bodyA == h.otherBody)) already = true;
        if (already) continue;
        lines.push_back({j->name + " hits " + m_doc.bodyName(h.otherBody) + " at " + fmt(h.value) + (j->motion == 1 ? "\xC2\xB0" : " mm"), kError});
    }
    if (anyMotion && m_motionHits.empty() && m_build.bodyIds.size() > 1) lines.push_back({"Moving joints run free, all the way.", kText});
    for (const Gap& g : m_gaps)
        lines.push_back({m_doc.bodyName(g.bodyA) + " and " + m_doc.bodyName(g.bodyB) + ": " + fmt((float)g.gap) + " mm apart at the closest" +
                             (g.gap < 0.2 ? " (very tight to print)" : ""),
                         g.gap < 0.2 ? col::tooltipWarn : kSubtle});
    float w = 380, lh = 22, h = 42 + lh * lines.size();
    for (const auto& line : lines) w = std::max(w, uiMeasure(line.first.c_str(), 15) + 20.0f);
    w = std::min(w, ui::screenW() - kPanelLeft - 24);
    float x = kPanelLeft + 12, y = (float)kToolbarH + 12;
    Rectangle r = {x, y, w, h};
    DrawRectangleRec(r, col::overlay);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    if (CheckCollisionPointRec(GetMousePosition(), r)) m_mouseUsed = true;
    titleBar({x + 1, y + 1, w - 2, 24}, "INTERFERENCE");
    if (closeButton({x + w - 24, y + 3, 20, 20})) { m_interference = false; m_overlaps.clear(); m_motionHits.clear(); }
    for (size_t i = 0; i < lines.size(); i++) uiDrawText(lines[i].first.c_str(), (int)x + 10, (int)(y + 36 + lh * i), 15, lines[i].second);
}

// Cut open across user axis 0..2, this far along it. The side towards the home view goes, so the cut is seen.
void App::sectionAcross(int axis, float at) {
    m_sectionAxis = swapUpAxis(axis);
    m_sectionOffset = axis == 1 ? flipped(at) : at;
}

void App::drawSectionPanel() {
    if (!m_section) return;
    const auto [x, y, w, h] = viewBar(416, "Section");
    float bx = x + 72;
    const char* names[3] = {"X", "Y", "Z"};
    for (int i = 0; i < 3; i++) {
        if (button({bx, y + 7, 24, 24}, names[i], swapUpAxis(m_sectionAxis) == i, true)) sectionAcross(i, 0);
        bx += 26;
    }
    if (button({bx + 4, y + 7, 40, 24}, "Flip", m_sectionFlip, true)) m_sectionFlip = !m_sectionFlip;
    bx += 50;
    const bool back = m_sectionAxis == 2;  // user Y runs against world Z
    float at = back ? flipped(m_sectionOffset) : m_sectionOffset;
    if (button({bx, y + 7, 22, 24}, "-", false, true)) at -= 1;
    numberField(850, {bx + 24, y + 7, 64, 24}, at);
    if (button({bx + 90, y + 7, 22, 24}, "+", false, true)) at += 1;
    m_sectionOffset = back ? flipped(at) : at;
    if (button({bx + 118, y + 7, 44, 24}, "DXF", false, !m_build.empty)) exportSectionDxf("");
    if (CheckCollisionPointRec(GetMousePosition(), {bx + 118, y + 7, 44, 24})) setTip(851, {bx + 118, y + 7, 44, 24}, "Save the cut outline as a DXF", "For a laser cutter, or to sketch on.");
    if (closeButton({x + w - 27, y + 9, 20, 20})) m_section = false;
}

void App::drawOriginPlanes() const {
    SketchPlane planes[3] = {topPlane(), frontPlane(), rightPlane()};
    Color colors[3] = {{90, 140, 220, 255}, {90, 190, 120, 255}, {220, 110, 110, 255}};
    rlDrawRenderBatchActive();
    rlDisableBackfaceCulling();
    for (int i = 0; i < 3; i++) {
        Color fill = Fade(colors[i], m_hoverPlane == i ? 0.45f : 0.15f);
        Vector3 a = planes[i].to3D({-50, -50}), b = planes[i].to3D({50, -50});
        Vector3 c = planes[i].to3D({50, 50}), d = planes[i].to3D({-50, 50});
        DrawTriangle3D(a, b, c, fill);
        DrawTriangle3D(a, c, d, fill);
        DrawLine3D(a, b, colors[i]); DrawLine3D(b, c, colors[i]);
        DrawLine3D(c, d, colors[i]); DrawLine3D(d, a, colors[i]);
    }
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
}

void App::drawLabel(Vector3 at, const std::string& text) const {
    Vector2 s = ui::toScreen(at, m_orbit.camera());
    int w = uiMeasure(text.c_str(), 18);
    DrawRectangle((int)s.x - w / 2 - 5, (int)s.y - 12, w + 10, 22, col::label);
    DrawRectangleLines((int)s.x - w / 2 - 5, (int)s.y - 12, w + 10, 22, col::labelBorder);
    uiDrawText(text.c_str(), (int)s.x - w / 2, (int)s.y - 9, 18, col::text);
}

void App::drawInProgress() {
    const Feature* sk = currentSketch();
    if (!sk || !m_mouseOnPlane) return;
    const SketchPlane& p = sk->plane;
    Vector2 cur = sketchPoint();
    bool hasA, hasB;
    float a = typed(0, hasA), b = typed(1, hasB);
    if ((m_tool == SketchTool::Line || m_tool == SketchTool::Arc || m_tool == SketchTool::Spline) && !m_linePts.empty()) {
        Polygon2 chain = chainPreview(cur);
        for (size_t i = 0; i + 1 < chain.size(); i++) DrawLine3D(p.to3D(chain[i], 0.05f), p.to3D(chain[i + 1], 0.05f), kHighlight);
        if (m_arcPending) DrawSphere(p.to3D(m_arcEnd, 0.05f), pixelSize() * 3, kHighlight);
    }
    if (m_tool == SketchTool::Rect && m_started) {
        Vector2 d = Vector2Subtract(m_mouse2D, m_start);
        float w = hasA ? std::copysign(std::fabs(a), d.x == 0 ? 1.0f : d.x) : d.x;
        float h = hasB ? std::copysign(std::fabs(b), d.y == 0 ? 1.0f : d.y) : d.y;
        Vector2 q[4] = {m_start, {m_start.x + w, m_start.y}, {m_start.x + w, m_start.y + h}, {m_start.x, m_start.y + h}};
        for (int i = 0; i < 4; i++) DrawLine3D(p.to3D(q[i], 0.05f), p.to3D(q[(i + 1) % 4], 0.05f), kHighlight);
    }
    drawNewShape(*currentSketch());
    if (m_tool == SketchTool::Move) drawSketchMove(*currentSketch());
    if (m_tool == SketchTool::Gear) {
        for (const Shape& s : gearShapes(m_mouse2D, (int)std::lround(m_gearTeeth), m_gearModule, m_gearBore, m_gearPlay)) {
            Polygon2 o = shapeOutline(s);
            for (size_t i = 0; i < o.size(); i++) DrawLine3D(p.to3D(o[i], 0.05f), p.to3D(o[(i + 1) % o.size()], 0.05f), Fade(kHighlight, 0.7f));
        }
    }
    if (m_tool == SketchTool::Paste && m_hasClip) {
        for (Shape s : m_clip) {
        translateShape(s, Vector2Subtract(m_mouse2D, m_clipAnchor));
        std::vector<Polygon2> loops = isMultiLoop(s) ? shapeLoops(s, {}) : std::vector<Polygon2>{shapeOutline(s)};
        bool closed = shapeClosed(s);
        for (const Polygon2& o : loops)
            for (size_t i = 0; i + (closed ? 0 : 1) < o.size(); i++)
                DrawLine3D(p.to3D(o[i], 0.05f), p.to3D(o[(i + 1) % o.size()], 0.05f), kHighlight);
        }
    }
    if (m_tool == SketchTool::Circle3 && !m_c3Pts.empty()) {
        for (Vector2 q : m_c3Pts) DrawSphere(p.to3D(q, 0.05f), pixelSize() * 3, kHighlight);
        Vector2 c;
        float r;
        if (m_c3Pts.size() == 1) DrawLine3D(p.to3D(m_c3Pts[0], 0.05f), p.to3D(m_mouse2D, 0.05f), Fade(kHighlight, 0.6f));
        else if (circleThrough3(m_c3Pts[0], m_c3Pts[1], m_mouse2D, c, r))
            for (int i = 0; i < 96; i++) {
                float a0 = i * 2 * PI / 96, a1 = (i + 1) * 2 * PI / 96;
                DrawLine3D(p.to3D({c.x + r * std::cos(a0), c.y + r * std::sin(a0)}, 0.05f),
                           p.to3D({c.x + r * std::cos(a1), c.y + r * std::sin(a1)}, 0.05f), kHighlight);
            }
    }
    if (m_tool == SketchTool::Circle2 && m_started) {
        Vector2 d = Vector2Subtract(m_mouse2D, m_start);
        if (hasA && Vector2Length(d) > 1e-4f) d = Vector2Scale(Vector2Normalize(d), std::fabs(a));
        Vector2 c = Vector2Add(m_start, Vector2Scale(d, 0.5f));
        float r = Vector2Length(d) / 2;
        for (int i = 0; i < 96; i++) {
            float a0 = i * 2 * PI / 96, a1 = (i + 1) * 2 * PI / 96;
            DrawLine3D(p.to3D({c.x + r * std::cos(a0), c.y + r * std::sin(a0)}, 0.05f), p.to3D({c.x + r * std::cos(a1), c.y + r * std::sin(a1)}, 0.05f), kHighlight);
        }
        DrawLine3D(p.to3D(m_start, 0.05f), p.to3D(Vector2Add(m_start, d), 0.05f), Fade(kHighlight, 0.5f));
    }
    if (m_tool == SketchTool::Rect3 && !m_c3Pts.empty()) {
        Vector2 q[4];
        if (m_c3Pts.size() == 1 || !turnedRect(q)) DrawLine3D(p.to3D(m_c3Pts[0], 0.05f), p.to3D(m_c3Pts.size() == 1 ? m_mouse2D : m_c3Pts[1], 0.05f), kHighlight);
        else for (int i = 0; i < 4; i++) DrawLine3D(p.to3D(q[i], 0.05f), p.to3D(q[(i + 1) % 4], 0.05f), kHighlight);
    }
    if (m_tool == SketchTool::ArcCentre && !m_c3Pts.empty()) {
        Vector2 end;
        float bulge;
        DrawSphere(p.to3D(m_c3Pts[0], 0.05f), pixelSize() * 2.5f, kHighlight);
        DrawLine3D(p.to3D(m_c3Pts[0], 0.05f), p.to3D(m_c3Pts.size() == 1 ? m_mouse2D : m_c3Pts[1], 0.05f), Fade(kHighlight, 0.5f));
        if (centreArc(end, bulge)) {
            Vector2 last = m_c3Pts[1];
            for (Vector2 q : arcPoints(m_c3Pts[1], end, bulge)) { DrawLine3D(p.to3D(last, 0.05f), p.to3D(q, 0.05f), kHighlight); last = q; }
            DrawLine3D(p.to3D(m_c3Pts[0], 0.05f), p.to3D(end, 0.05f), Fade(kHighlight, 0.5f));
        }
    }
    if (m_tool == SketchTool::Ellipse && m_started) {
        Vector2 axis = m_c3Pts.empty() ? (Vector2Distance(m_start, m_mouse2D) > 1e-4f ? Vector2Normalize(Vector2Subtract(m_mouse2D, m_start)) : Vector2{1, 0})
                                       : Vector2Normalize(Vector2Subtract(m_c3Pts[0], m_start));
        Vector2 n = {-axis.y, axis.x};
        Shape s;
        s.type = ShapeType::Ellipse;
        s.pos = m_start;
        s.rotation = std::atan2(axis.y, axis.x) * RAD2DEG;
        s.w = hasA ? std::fabs(a) : 2 * Vector2Distance(m_start, m_c3Pts.empty() ? m_mouse2D : m_c3Pts[0]);
        s.h = hasB ? std::fabs(b) : (m_c3Pts.empty() ? s.w / 2 : 2 * std::fabs(Vector2DotProduct(Vector2Subtract(m_mouse2D, m_start), n)));
        if (s.w > 1e-4f && s.h > 1e-4f) {
            Polygon2 o = shapeOutline(s);
            for (size_t i = 0; i < o.size(); i++) DrawLine3D(p.to3D(o[i], 0.05f), p.to3D(o[(i + 1) % o.size()], 0.05f), kHighlight);
        }
        DrawSphere(p.to3D(m_start, 0.05f), pixelSize() * 2.5f, kHighlight);
    }
    if (m_tool == SketchTool::RectCenter && m_started) {
        Vector2 d = Vector2Subtract(m_mouse2D, m_start);
        float w = hasA ? std::fabs(a) : 2 * std::fabs(d.x);
        float h = hasB ? std::fabs(b) : (hasA ? w : 2 * std::fabs(d.y));
        Vector2 q[4] = {{m_start.x - w / 2, m_start.y - h / 2}, {m_start.x + w / 2, m_start.y - h / 2},
                        {m_start.x + w / 2, m_start.y + h / 2}, {m_start.x - w / 2, m_start.y + h / 2}};
        for (int i = 0; i < 4; i++) DrawLine3D(p.to3D(q[i], 0.05f), p.to3D(q[(i + 1) % 4], 0.05f), kHighlight);
        DrawSphere(p.to3D(m_start, 0.05f), pixelSize() * 2.5f, kHighlight);
    }
    if (m_tool == SketchTool::Circle && m_started) {
        float r = hasA ? std::fabs(a) / 2 : Vector2Distance(m_start, m_mouse2D);
        for (int i = 0; i < 96; i++) {
            float a0 = i * 2 * PI / 96, a1 = (i + 1) * 2 * PI / 96;
            DrawLine3D(p.to3D({m_start.x + r * std::cos(a0), m_start.y + r * std::sin(a0)}, 0.05f),
                       p.to3D({m_start.x + r * std::cos(a1), m_start.y + r * std::sin(a1)}, 0.05f), kHighlight);
        }
    }
}

void App::drawMeasure() {
    float rad = pixelSize() * 4;
    for (Vector3 p : m_measurePts) DrawSphere(p, rad, kHighlight);
    if (m_measureHoverValid) DrawSphereWires(m_measureHover, rad * 1.4f, 6, 6, kHighlight);
    if (m_measurePts.size() == 1 && m_measureHoverValid) DrawLine3D(m_measurePts[0], m_measureHover, Fade(kHighlight, 0.6f));
    for (size_t i = 1; i < m_measurePts.size(); i++) DrawLine3D(m_measurePts[i - 1], m_measurePts[i], kHighlight);
    if (m_measurePts.size() == 2 && m_measureHoverValid) DrawLine3D(m_measurePts[1], m_measureHover, Fade(kHighlight, 0.6f));
    // outline of the flat face under the cursor
    if (m_measureFace >= 0 && m_measureFace < (int)m_build.tris.size()) {
        Vector3 lift = Vector3Scale(m_build.tris[m_measureFace].normal, pixelSize() * 1.5f);
        for (const auto& L : m_measureFaceLoops)
            for (size_t i = 0; i < L.size(); i++)
                DrawLine3D(Vector3Add(L[i], lift), Vector3Add(L[(i + 1) % L.size()], lift), Fade(kHighlight, 0.8f));
    }
}

// ---------------------------------------------------------------------------
// 2D UI
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Top: dark app bar, tabs, ribbon with grouped tools
// ---------------------------------------------------------------------------
void App::setTip(int id, Rectangle r, const char* title, const char* body, const std::string& why) {
    if (m_cmdIndexing) return;
    m_tipId    = id;
    m_tipRect  = r;
    m_tipTitle = title;
    m_tipBody  = body ? body : "";
    m_tipWhy   = why;
}

Avail App::needPart() const {
    if (!m_build.empty) return {};
    if (m_rollback >= 0 && m_rollback < (int)m_doc.features.size())
        return {false, "There is no part yet where the timeline marker stands. Drag the marker to the end."};
    for (const Feature& f : m_doc.features)
        if (f.type != FeatureType::Sketch && f.type != FeatureType::Construct) return {false, "Nothing solid is left of the part: its features are switched off or have an error. Look in the timeline."};
    return {false, "Needs a part. Draw a sketch and extrude it first."};
}

Avail App::needTwoBodies() const {
    return {m_build.bodyIds.size() > 1, m_build.empty ? "Needs two bodies, and there is no part here yet." : "Needs two bodies. Extrude with Operation set to New body to make another."};
}

bool App::iconButton(int id, Rectangle r, int iconId, const char* label, const char* tip, bool active, const Avail& on) {
    if (m_cmdIndexing) return false;  // the command search is only reading the button list
    Vector2 m = GetMousePosition();
    bool over = CheckCollisionPointRec(m, r), hover = on.ok && over;
    // Only the icon: the name is in the tooltip
    if (active) { DrawRectangleRec(r, Fade(col::accent, 0.28f)); DrawRectangleLinesEx(r, 1.0f, col::accent); }
    else if (hover) DrawRectangleRec(r, col::hover);
    if (over) hoverOutline(r, on.ok);
    float s = std::min(r.width, r.height) - (r.height >= 40 ? 9 : 6);
    icon((Icon)iconId, {r.x + (r.width - s) / 2, r.y + (r.height - s) / 2, s, s}, on.ok ? col::text : col::faint);
    if (over) setTip(id, r, tip ? tip : label, nullptr, on.why);
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        m_mouseUsed = true;
        return true;
    }
    return false;
}

void App::drawToolbar() {
    int W = ui::screenWi();
    Vector2 mouse = GetMousePosition();
    bool sketching = m_mode == Mode::Sketch;

    // ---- Application bar: file buttons, document tab, help ----
    DrawRectangle(0, 0, W, kAppBarH, col::appBar);
    DrawLine(0, kAppBarH - 1, W, kAppBarH - 1, col::ribbonLine);
    float x = 8;
    if (m_logo.id) {
        // the logo first, like the program icon in a classic title bar
        DrawTexturePro(m_logo, {0, 0, (float)m_logo.width, (float)m_logo.height}, {x, 5, 26, 26}, {0, 0}, 0, WHITE);
        x += 34;
    }
    auto quick = [&](int id, Icon ic, const char* tip, const Avail& on = {}) {
        Rectangle r = {x, 5, 28, 26};
        bool over = CheckCollisionPointRec(mouse, r), hover = on.ok && over;
        if (hover) DrawRectangleRec(r, col::appBarHover);
        if (over) hoverOutline(r, on.ok);
        icon(ic, {r.x + 5, r.y + 4, 18, 18}, on.ok ? col::appBarText : col::appBarFaint);
        if (over) setTip(id, r, tip, nullptr, on.why);
        x += 30;
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { m_mouseUsed = true; return true; }
        return false;
    };
    {
        // Data panel: the models of a project beside the 3D view
        Rectangle r = {x, 0, 36, (float)kAppBarH - 1};
        bool hover = CheckCollisionPointRec(mouse, r), on = m_dataOpen && !m_home;
        if (on || hover) DrawRectangleRec(r, on ? col::accentSoft : col::appBarHover);
        if (hover) hoverOutline(r);
        icon(Icon::Data, {r.x + 8, r.y + 8, 20, 20}, col::appBarText);
        if (hover) setTip(17, r, "Data panel  (Ctrl+P)", "Your saved models and documentation,\nbeside the design you are working on.");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) { m_mouseUsed = true; later([this] { toggleDataPanel(); }); }
        x += 42;
    }
    if (quick(1, Icon::New, "New design  (Ctrl+N)")) newDocument();
    if (quick(2, Icon::Open, "Open  (Ctrl+O)")) openDocument();
    {
        // a small arrow next to Open: the recent files
        Rectangle r = {x - 2, 5, 12, 26};
        bool hover = CheckCollisionPointRec(mouse, r);
        if (hover) DrawRectangleRec(r, col::appBarHover);
        if (hover) hoverOutline(r);
        float cx = r.x + 2, cy = r.y + 12;
        DrawTriangle({cx, cy}, {cx + 4, cy + 5}, {cx + 8, cy}, m_recent.empty() ? col::appBarFaint : col::appBarText);
        if (hover) setTip(4, r, "Recent files", nullptr);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (m_menuOpen == 90) m_menuOpen = -1;
            else {
                m_menuOpen = 90;
                m_menuRect.x = r.x - 28;  // under the Open button
                m_menuItems.clear();
                for (size_t k = 0; k < m_recent.size(); k++) {
                    const std::string& p = m_recent[k];
                    size_t slash = p.find_last_of("/\\");
                    std::string name = slash == std::string::npos ? p : p.substr(slash + 1);
                    std::string folder;
                    if (slash != std::string::npos) {
                        std::string dir = p.substr(0, slash);
                        size_t s2 = dir.find_last_of("/\\");
                        folder = s2 == std::string::npos ? dir : dir.substr(s2 + 1);
                    }
                    if (name.size() > 26) name = name.substr(0, 24) + "..";
                    if (folder.size() > 12) folder = folder.substr(0, 10) + "..";
                    m_menuItems.push_back({1000 + (int)k, Icon::Open, name, folder, true, p == m_path});
                }
                if (m_recent.empty()) m_menuItems.push_back({-4, Icon::Open, "No recent files yet", "", false, false});
            }
        }
        x += 12;
    }
    {
        // Examples: the built-in parts, to look at how they're made
        Rectangle r = {x, 5, 28, 26};
        bool hover = CheckCollisionPointRec(mouse, r);
        if (hover) DrawRectangleRec(r, col::appBarHover);
        if (hover) hoverOutline(r);
        icon(Icon::Folder, {r.x + 5, r.y + 4, 18, 18}, col::appBarText);
        if (hover) setTip(7, r, "Examples", "Open one of the built-in example parts\nto see how it's made (double-click features\nin the timeline).");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (m_menuOpen == 91) m_menuOpen = -1;
            else {
                m_menuOpen = 91;
                m_menuRect.x = x;
                m_menuItems.clear();
                for (int k : listedDemos()) m_menuItems.push_back({2000 + k, k >= 33 ? Icon::Motion : Icon::Body, demoName(k), "", true, false});
            }
        }
        x += 30;
    }
    if (m_menuPick == -2 || m_menuPick == -4 || m_menuPick == -5) {  // workspace menu
        int pick = m_menuPick;
        m_menuPick = -1;
        enterRender(pick == -5);
        enterDrawing(pick == -4);
    }
    if (m_menuPick > 2000 && m_menuPick <= 2000 + kDemoCount) {
        int n = m_menuPick - 2000;
        m_menuPick = -1;
        openExample(n);
    }
    if (m_menuPick >= 1000 && m_menuPick < 1000 + (int)m_recent.size()) {
        std::string p = m_recent[m_menuPick - 1000];
        m_menuPick = -1;
        requestOpen(p);
    }
    if (quick(3, Icon::Save, "Save  (Ctrl+S)")) later([this] { saveDocument(false); });
    DrawLine((int)x + 3, 10, (int)x + 3, kAppBarH - 10, col::ribbonLine);
    x += 8;
    if (quick(5, Icon::Undo, "Undo  (Ctrl+Z)", Avail(!m_undo.empty() && !m_home, m_home ? "Works in an open design, not on the home screen." : "Nothing to undo yet."))) undo();
    {
        // a small arrow next to Undo: the last steps by name, to jump back several at once
        Rectangle r = {x - 2, 5, 12, 26};
        bool hover = CheckCollisionPointRec(mouse, r);
        if (hover) DrawRectangleRec(r, col::appBarHover);
        if (hover) hoverOutline(r);
        float cx = r.x + 2, cy = r.y + 12;
        DrawTriangle({cx, cy}, {cx + 4, cy + 5}, {cx + 8, cy}, m_undo.empty() ? col::appBarFaint : col::appBarText);
        if (hover) setTip(13, r, "Undo list", "The last changes by name: pick one to undo it\nand everything after it.");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            openUndoList(r.x - 30);
        }
        x += 12;
    }
    if (quick(6, Icon::Redo, "Redo  (Ctrl+Y)", Avail(!m_redo.empty() && !m_home, m_home ? "Works in an open design, not on the home screen." : "Nothing to redo: you have not undone anything."))) redo();
    if (quick(14, Icon::Search, "Search commands  (Ctrl+K)\nType part of a tool's name and run it,\nwhatever tab its button is on.")) { m_home = false; openCommandSearch(!m_cmdOpen); }
    if (m_menuPick > 6000 && m_menuPick <= 6300) {  // undo list
        int steps = m_menuPick - 6000;
        m_menuPick = -1;
        undoSteps(steps);
    }

    // (the version, far right, decides how much room the tabs have)
    std::string ver = upd::currentVersion();
    if (!ver.empty() && ver[0] >= '0' && ver[0] <= '9') ver = "v" + ver;
    float verW = textWidth(ver, 12, Weight::Bold);
    float brandW = verW + 10;
    // Tabs: the home screen and the open designs, up to the buttons on the right (AppTabs.cpp)
    {
        upd::State us = m_updater.state();
        const char* lbl = us == upd::State::Ready ? "Restart to update" : us == upd::State::Downloading ? "Downloading..." : us == upd::State::Available ? "Update" : nullptr;
        drawTabs(x + 16, W - brandW - 160 - (lbl ? textWidth(lbl, 12, Weight::Bold) + 30 : 0));
    }

    // Right side: theme switch and the version it is (v1.18.0, or "dev" for a home-made build)
    {
        Rectangle vr = {(float)W - 14 - verW - 10, 9, verW + 10, 18};
        bool hover = CheckCollisionPointRec(mouse, vr);
        DrawRectangleRec(vr, col::appBarHover);
        if (hover) hoverOutline(vr);
        text(ver, vr.x + 5, 11, 12, col::appBarText, Weight::Bold);
        if (hover) setTip(12, vr, "The version you are running", "Click for Settings > Updates: what's new,\nand newer versions.");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            m_menuOpen = -1;
            m_historyOpen = false;
            m_settingsOpen = true;
            m_settingsTab = 4;
        }
    }
    {
        // Settings: theme, UI size, view, autosave... in one window (Ctrl+,)
        Rectangle r = {(float)W - brandW - 118, 5, 28, 26};
        bool hover = CheckCollisionPointRec(mouse, r);
        if (hover || m_settingsOpen) DrawRectangleRec(r, col::appBarHover);
        if (hover) hoverOutline(r);
        icon(Icon::Settings, {r.x + 5, r.y + 4, 18, 18}, col::appBarText);
        if (hover) setTip(9, r, "Settings  (Ctrl+,)", "Theme, UI size, view, mouse, autosave\nand 3D printing defaults.");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            m_settingsOpen = !m_settingsOpen;
            m_historyOpen = false;
            m_menuOpen = -1;
        }
    }
    {
        // A new version is out: a coloured button next to the clock (opens Settings > Updates)
        upd::State us = m_updater.state();
        if (us == upd::State::Available || us == upd::State::Downloading || us == upd::State::Ready) {
            const char* lbl = us == upd::State::Ready ? "Restart to update" : us == upd::State::Downloading ? "Downloading..." : "Update";
            float bw = textWidth(lbl, 12, Weight::Bold) + 20;
            Rectangle r = {(float)W - brandW - 160 - bw, 7, bw, 22};
            bool hover = CheckCollisionPointRec(mouse, r);
            DrawRectangleRec(r, col::accentSoft);
            if (hover) hoverOutline(r);
            textCentered(lbl, r, 12, col::onAccent, Weight::Bold);
            static std::string s_upTip;
            s_upTip = "ParametricCAD " + m_updater.release().tag + " is out (you have " + upd::currentVersion() + ")";
            if (hover) setTip(11, r, s_upTip.c_str(), "Open Settings > Updates to download it\nand restart into the new version.");
            if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
                m_mouseUsed = true;
                m_menuOpen = -1;
                m_historyOpen = false;
                m_settingsOpen = true;
                m_settingsTab = 4;
                if (us == upd::State::Available) m_updater.download();
            }
        }
    }
    {
        // Version history: saved versions and branches of this design (Ctrl+H)
        Rectangle r = {(float)W - brandW - 152, 5, 28, 26};
        bool hover = CheckCollisionPointRec(mouse, r);
        if (hover || m_historyOpen) DrawRectangleRec(r, col::appBarHover);
        if (hover) hoverOutline(r);
        icon(Icon::History, {r.x + 5, r.y + 4, 18, 18}, col::appBarText);
        if (hover) setTip(10, r, "Version history  (Ctrl+H)", "Every save is kept as a version.\nGo back to an old one, or try an idea\non a branch without losing the main line.");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            m_menuOpen = -1;
            toggleHistory();
        }
    }
    {
        // UI size: automatic or a fixed percentage (also Ctrl + / Ctrl - / Ctrl 0)
        Rectangle r = {(float)W - brandW - 84, 5, 30, 26};
        bool hover = CheckCollisionPointRec(mouse, r);
        if (hover || m_menuOpen == 92) DrawRectangleRec(r, col::appBarHover);
        if (hover) hoverOutline(r);
        text("A", r.x + 5, r.y + 9, 12, col::appBarText, Weight::Bold);
        text("A", r.x + 13, r.y + 4, 18, col::appBarText, Weight::Bold);
        static std::string s_tip;
        s_tip = "UI size: " + std::string(ui::scaleSetting() == 0 ? "automatic, " : "") + std::to_string((int)std::lround(ui::scale() * 100)) + "%";
        if (hover && m_menuOpen != 92) setTip(8, r, s_tip.c_str(), "Bigger or smaller toolbar, panels and text.\nAutomatic follows the screen and window size.\nCtrl + / Ctrl - / Ctrl 0 (automatic).\nF11: fullscreen.");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (m_menuOpen == 92) m_menuOpen = -1;
            else {
                m_menuOpen = 92;
                m_menuRect.x = r.x;
                m_menuItems.clear();
                int autoNow = (int)std::lround(ui::autoScale() * 100);
                m_menuItems.push_back({3000, Icon::Fit, "Automatic (" + std::to_string(autoNow) + "%)", "Ctrl 0", true, ui::scaleSetting() == 0});
                for (int p : {100, 125, 150, 175, 200, 250})
                    m_menuItems.push_back({3000 + p, Icon::ZoomIn, std::to_string(p) + "%", p == 100 ? "small" : (p == 250 ? "huge" : ""), true, ui::scaleSetting() == p});
                m_menuItems.push_back({2999, Icon::Fit, IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE) ? "Leave fullscreen" : "Fullscreen", "F11", true, false});
            }
        }
    }
    if (m_menuPick >= 5000 && m_menuPick < 5200) {  // right-click menu
        int id = m_menuPick;
        m_menuPick = -1;
        runContextPick(id);
    }
    if (m_menuPick >= 3000 && m_menuPick <= 3300) {
        int p = m_menuPick - 3000;
        m_menuPick = -1;
        setUiScale(p);
    }
    if (m_menuPick == 2999) {
        m_menuPick = -1;
        ToggleBorderlessWindowed();
    }
    {
        Rectangle r = {(float)W - brandW - 50, 5, 28, 26};
        bool hover = CheckCollisionPointRec(mouse, r);
        if (hover) DrawRectangleRec(r, col::appBarHover);
        if (hover) hoverOutline(r);
        icon(Icon::Theme, {r.x + 5, r.y + 4, 18, 18}, col::appBarText);
        static std::string s_tip;
        s_tip = std::string("Theme: ") + themeName(currentTheme());
        if (hover) setTip(7, r, s_tip.c_str(), "Click to switch between light and dark");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { m_mouseUsed = true; cycleTheme(); }
    }

    if (m_home) return;  // the home screen has no tools

    // What the tools below need. A tool whose need isn't met is grey, and tells why when you point at it.
    const Avail part = needPart(), two = needTwoBodies();
    // a tool that is on can always be switched off again
    auto orOn = [](bool isOn, const Avail& need) { return isOn ? Avail{} : need; };

    // ---- Toolbar: workspace menu on the left, tabs, then icon groups ----
    float ty = kAppBarH;
    DrawRectangle(0, (int)ty, W, kTabH, col::tabBar);
    DrawRectangle(0, (int)ty + kTabH, W, kRibbonH, col::ribbon);
    DrawLine(0, kToolbarH, W, kToolbarH, col::ribbonLine);

    // Workspace switcher
    const float wsW = 72;
    {
        Rectangle r = {0, ty, wsW, (float)kTabH + kRibbonH};
        bool hover = CheckCollisionPointRec(mouse, r);
        bool open = m_menuOpen == 0;
        DrawRectangleRec(r, hover || open ? col::hover : col::ribbon);
        icon(m_drawingWs ? Icon::Drawing : m_renderWs ? Icon::Render : Icon::Body, {r.x + 12, r.y + (r.height - 38) / 2, 38, 38}, col::text);
        float cx = r.x + 54, cy = r.y + r.height / 2;
        DrawTriangle({cx, cy - 2}, {cx + 4, cy + 3}, {cx + 8, cy - 2}, col::subtle);
        DrawRectangle((int)wsW, (int)r.y + 8, 1, (int)r.height - 16, col::ribbonLine);
        if (hover) setTip(8, r, "Workspace", "Design: sketches and solids.\nRender: materials, light and shadows, nice pictures.\nDrawing: technical drawing of the part (PDF, DXF).\nThe slicer workspace comes later.");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (open) m_menuOpen = -1;
            else {
                m_menuOpen = 0;
                m_menuRect.x = 4;
                m_menuItems.clear();
                m_menuItems.push_back({-2, Icon::Body, "Design", "", true, !m_drawingWs && !m_renderWs});
                m_menuItems.push_back({-5, Icon::Render, "Render", "", true, m_renderWs});
                m_menuItems.push_back({-4, Icon::Drawing, "Drawing", "", true, m_drawingWs});
                m_menuItems.push_back({-3, Icon::Export, "Slicer (coming later)", "", false, false, "Not made yet. Export STL or 3MF and use your own slicer until then."});
            }
        }
    }

    // Tabs
    auto tab = [&](float tx, const char* label, bool activeTab, int pick = -1) {
        // Flat tab: the active one has blue text with a line under it
        float w = textWidth(label, 12, Weight::Bold) + 26;
        Rectangle r = {tx, ty, w, (float)kTabH};
        bool tabHover = pick >= 0 && !activeTab && CheckCollisionPointRec(mouse, r);
        textCentered(label, {r.x, r.y + 1, r.width, r.height}, 12, activeTab ? col::accent : tabHover ? col::text : col::subtle, Weight::Bold);
        if (activeTab) DrawRectangle((int)r.x + 10, (int)(r.y + r.height) - 3, (int)r.width - 20, 3, col::accent);
        if (tabHover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            m_menuOpen = -1;
            if (m_mode == Mode::Sketch) finishSketch();
            m_designTab = pick;
        }
        return tx + w;
    };
    if (m_drawingWs) tab(wsW + 8, "DRAWING", true);
    else if (m_renderWs) tab(wsW + 8, "RENDER", true);
    else if (sketching) tab(tab(wsW + 8, "SOLID", false, 0), "SKETCH", true);
    else {
        // DESIGN tabs: each shows its own set of tool groups
        static const char* names[] = {"SOLID", "ASSEMBLE", "SIMULATE", "INSPECT", "MAKE", "SHEET METAL"};
        float tx = wsW + 8;
        for (int t = 0; t < 6; t++) tx = tab(tx, names[t], m_designTab == t, t);
    }


    // Icon groups. Each group's title opens a menu with its tools by name.
    float ry = ty + kTabH;
    x = wsW + 10;
    const float bh = 41;
    int groupIndex = 0;
    // Too narrow for every button: the biggest groups leave their last ones to their lists. (Counted from the frame before.)
    const std::string ribbon = std::to_string(m_drawingWs) + std::to_string(m_renderWs) + std::to_string(sketching) + std::to_string(m_designTab);
    const float bw = W < 1270 ? 33 : W < 1430 ? 36 : 41;  // a bit tighter in small windows, so every group fits
    std::vector<int> show;
    if (ribbon == m_ribbonOf) {
        auto wide = [&] {
            float all = x;
            for (size_t g = 0; g < show.size(); g++) all += std::max(show[g] * (bw + 1), m_ribbonGroups[g].second) + 13;
            return all;
        };
        for (const auto& [buttons, title] : m_ribbonGroups) show.push_back(buttons);
        while (!show.empty() && wide() > W + 6) {
            int& most = *std::max_element(show.begin(), show.end());
            if (most <= 1) break;
            most--;
        }
    }
    m_ribbonOf = ribbon;
    m_ribbonGroups.clear();
    int groupButtons = 0;
    std::vector<MenuItem> items;
    auto groupStart = [&]() {
        items.clear();
        groupIndex++;
        groupButtons = 0;
        return x;
    };
    // `categories`: the tools' ids in the order the group's list shows them, with a line between the categories.
    // (The buttons on the ribbon keep the order they are made in.) A tool that is left out comes last, under its own line.
    using Categories = std::vector<std::vector<int>>;
    auto sorted = [&](const Categories& categories) {
        if (categories.empty()) return items;
        std::vector<MenuItem> out, rest = items;
        auto take = [&](size_t i, bool first) {
            out.push_back(rest[i]);
            out.back().line = first && out.size() > 1;
            rest.erase(rest.begin() + (long)i);
        };
        for (const std::vector<int>& ids : categories) {
            bool first = true;
            for (int id : ids)
                for (size_t i = 0; i < rest.size(); i++)
                    if (rest[i].id == id) { take(i, first); first = false; break; }
        }
        for (bool first = true; !rest.empty(); first = false) take(0, first);
        return out;
    };
    auto groupEnd = [&](float start, const char* title, const Categories& categories = {}) {
        float need = textWidth(title, 11) + 22;
        m_ribbonGroups.push_back({groupButtons, need});
        if (x - start < need) x = start + need;
        Rectangle lr = {start - 4, ry + bh + 3, x - start + 4, 16};
        bool open = m_menuOpen == groupIndex;
        bool hover = CheckCollisionPointRec(mouse, lr);
        if (hover || open) DrawRectangleRec(lr, open ? col::accentSoft : col::hover);
        float tw = textWidth(title, 11);
        float lx = lr.x + (lr.width - tw - 12) / 2;
        text(title, lx, lr.y + 2, 11, open ? col::onAccent : hover ? col::text : col::subtle);
        float cx = lx + tw + 5, cy = lr.y + 8;
        DrawTriangle({cx, cy - 2}, {cx + 3.5f, cy + 2.5f}, {cx + 7, cy - 2}, col::subtle);
        if (open) {
            m_menuItems = sorted(categories);  // keep enabled/active states live
            m_menuRect.x = lr.x;
        }
        if (hover) setTip(100 + groupIndex, lr, title, "Click for the full list with names and shortcuts");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (open) m_menuOpen = -1;
            else {
                m_menuOpen = groupIndex;
                m_menuItems = sorted(categories);
                m_menuRect.x = lr.x;
            }
        }
        DrawRectangle((int)x + 5, (int)ry + 6, 1, kRibbonH - 12, col::ribbonLine);
        x += 13;
    };
    auto tool = [&](int id, Icon ic, const char* label, const char* tip, bool active, const Avail& on = {}) {
        // Shortcut: the "(K)" part of the tooltip's first line
        std::string t = tip ? tip : "", sc;
        std::string first = t.substr(0, t.find('\n'));
        size_t o = first.rfind('('), c = first.rfind(')');
        if (o != std::string::npos && c != std::string::npos && c > o) sc = first.substr(o + 1, c - o - 1);
        items.push_back({id, ic, label, sc, on.ok, active, on.why});
        recordCommand(id, ic, label, tip, sc, on, sketching);
        const size_t group = m_ribbonGroups.size();
        const bool fits = ++groupButtons <= (group < show.size() ? show[group] : 99);
        bool r = fits && iconButton(id, {x, ry + 2, bw, bh}, (int)ic, label, tip, active, on);
        if (fits) x += bw + 1;
        if (m_menuPick == id) {
            m_menuPick = -1;
            if (on.ok) toolUsed(id);
            if (!on.ok) message(std::string(label) + ": " + on.why);  // picked in the command search
            return on.ok;
        }
        if (r) toolUsed(id);
        return r;
    };
    // A tool that is only in its group's drop-down list (no button on the ribbon).
    auto listTool = [&](int id, Icon ic, const char* label, bool active, const Avail& on = {}, const char* tip = "") {
        // "Project a face  (P)": two spaces and brackets at the end are its shortcut
        std::string name = label, sc;
        size_t o = name.rfind("  (");
        if (o != std::string::npos && name.back() == ')') {
            sc = name.substr(o + 3, name.size() - o - 4);
            name.resize(o);
        }
        items.push_back({id, ic, name, sc, on.ok, active, on.why, false, tip});
        recordCommand(id, ic, label, tip, sc, on, sketching);
        if (m_menuPick == id) {
            m_menuPick = -1;
            if (on.ok) toolUsed(id);
            if (!on.ok) message(std::string(label) + ": " + on.why);  // picked in the command search
            return on.ok;
        }
        return false;
    };

    // Joints: the same buttons on the SOLID, ASSEMBLE and SIMULATE tabs. `compact` leaves the
    // turn and slide joints in the group's list only.
    auto jointTools = [&](bool compact) {
        const Feature* ej = editingJoint() ? m_doc.find(m_featureId) : nullptr;
        int em = ej ? ej->motion : -1;
        static const char* tips[4];
        tips[0] = "Joint (rigid)\nSnap one body onto a face of another:\nclick a face of each. Set a gap and a turn.";
        tips[1] = "Hinge\nA body that swings about an edge, like a lid or a door:\nclick a face of the moving body, the face it sits on,\nthen the edge it swings about.";
        tips[2] = "Turn joint\nA body that turns on a face, like a knob, a wheel\nor a robot arm: click a face of each body.";
        tips[3] = "Slider\nA body that slides along the face it sits on,\nlike a drawer or a piston: click a face of each body.";
        if (tool(60, Icon::Joint, "Joint", tips[0], em == 0, two)) startJoint(0);
        if (tool(120, Icon::Hinge, "Hinge", tips[1], em == 3, two)) startJoint(3);
        if (compact) {
            if (listTool(121, Icon::TurnJoint, "Turn joint (knob, wheel, arm)", em == 1, two)) startJoint(1);
            if (listTool(122, Icon::SliderJoint, "Slider (drawer, piston)", em == 2, two)) startJoint(2);
            if (tool(103, Icon::Motion, "Motion", "Motion study  (more on the SIMULATE tab)\nMove the jointed parts: drag a slider per joint,\nplay them back and forth, or switch on gravity\nand let hinged lids and doors fall shut.\nParts stop where they touch another body.", m_studyOpen))
                openMotionStudy(!m_studyOpen);
        } else {
            if (tool(121, Icon::TurnJoint, "Turn", tips[2], em == 1, two)) startJoint(1);
            if (tool(122, Icon::SliderJoint, "Slider", tips[3], em == 2, two)) startJoint(2);
        }
    };

    // INSERT: everything that comes in from a file. The same first button when a sketch is open.
    auto insertGroup = [&]() {
        float g = groupStart();
        if (tool(340, Icon::Import, "Import", "Import  (Ctrl+I)\nBring a file into this design. STL, OBJ and STEP become\nbodies, SVG and DXF become a sketch, and another design\n(.pcad) becomes a linked component. Dropping works too.", false)) later([this] { importFile(); });
        if (sketching) {
            if (listTool(78, Icon::Picture, "Canvas (picture to trace)", false)) setCanvas("");
            if (listTool(102, Icon::Trace, "Trace a picture into outlines", false)) tracePicture("");
            groupEnd(g, "INSERT", {{340}, {78, 102}});
        } else {
            if (listTool(151, Icon::Insert, "Insert one of my designs", false)) insertMenu();
            if (listTool(89, Icon::Picture, "Lithophane from a picture", false)) startLithophane("");
            groupEnd(g, "INSERT", {{340}, {151, 89}});
        }
    };

    if (m_renderWs) {
        RenderScene& rs = m_doc.render;
        float g = groupStart();
        // the buttons have no text, so what is chosen now stands first in the tooltip
        std::string lightTip = std::string("Light: ") + rnd::kEnvNames[rs.env] + "\nStudio, outdoor, dark studio or white. It lights the part\nand shows in its reflections. Click for the next one.";
        std::string reflTip = std::string("Floor reflection: ") + (rs.reflect == 2 ? "mirror" : rs.reflect == 1 ? "soft" : "off") + "\nOff, soft or mirror. Click for the next one.";
        if (tool(200, Icon::Bulb, "Light", lightTip.c_str(), false)) { beginChange(); rs.env = (rs.env + 1) % rnd::kEnvCount; m_dirty = true; }
        if (tool(201, Icon::Plane, "Floor", "Floor\nA floor under the part that catches its shadow. On / off.", rs.floor)) { beginChange(); rs.floor = !rs.floor; m_dirty = true; }
        if (tool(202, Icon::FloorReflection, "Reflection", reflTip.c_str(), rs.reflect > 0, Avail(rs.floor, "Needs the floor. Switch on Floor, the button beside this one."))) { beginChange(); rs.reflect = (rs.reflect + 1) % 3; m_dirty = true; }
        groupEnd(g, "SCENE");
        g = groupStart();
        if (tool(203, Icon::MatPlastic, "Plastic", "Material: glossy plastic\nOn the selected bodies (or all). More in the library\non the right.", false, part)) applyMaterial(0);
        if (tool(204, Icon::MatMetal, "Aluminium", "Material: brushed aluminium", false, part)) applyMaterial(rnd::findMaterial("Aluminium, brushed"));
        if (listTool(205, Icon::MatChrome, "Chrome", false, part)) applyMaterial(rnd::findMaterial("Chrome"));
        if (listTool(206, Icon::MatWood, "Wood", false, part)) applyMaterial(rnd::findMaterial("Wood, oak"));
        if (listTool(207, Icon::MatGlass, "Glass", false, part)) applyMaterial(rnd::findMaterial("Glass"));
        groupEnd(g, "MATERIALS");
        g = groupStart();
        if (tool(208, Icon::Refine, "Refine", "In-canvas render\nWhile nothing moves the view keeps getting smoother\n(soft shadows, clean edges). Off = fastest view.", m_renderRefine)) m_renderRefine = !m_renderRefine;
        if (tool(209, Icon::Render, "Render PNG", "Render PNG  (R)\nA big picture, size and quality from the panel.", false, part)) exportRender();
        groupEnd(g, "RENDER");
        g = groupStart();
        if (tool(210, Icon::Finish, "Back to design", "Back to the DESIGN workspace\nMaterials and the scene are kept in the design.", false)) enterRender(false);
        groupEnd(g, "FINISH");
    } else if (m_drawingWs) {
        // The groups and their order are Fusion's
        DrawingSheet& sh = m_doc.drawing;
        const bool picked = m_dwgSel.kind != dwg::Pick::None && m_dwgSel.kind != dwg::Pick::Title;
        auto pick = [&](int id, Icon ic, const char* label, const char* tip, int t) { if (tool(id, ic, label, tip, m_dwgTool == t, part)) setDwgTool(t); };
        auto pickList = [&](int id, Icon ic, const char* label, int t) { if (listTool(id, ic, label, m_dwgTool == t, part)) setDwgTool(t); };
        float g = groupStart();
        pick(700, Icon::BaseView, "Base view", "Base view  (V)\nA new view of the part: click where it goes, then choose\nwhat it looks at, how it is drawn and its scale.", kDwgBase);
        pick(701, Icon::ProjectedView, "Projected view", "Projected view  (J)\nClick a view, then beside it: the part as seen from\nthat side. A corner gives a view at an angle.", kDwgProjected);
        pick(250, Icon::Section, "Section view", "Section view  (C)\nCut the part open along a line: click two points in a\nview, then where the section goes. The side you put\nit on decides which way it looks.", kDwgSection);
        pick(251, Icon::DetailView, "Detail view", "Detail view  (M)\nA small area drawn bigger: click its middle, then\nhow big the circle is, then where the view goes.", kDwgDetail);
        pick(728, Icon::BreakView, "Break view", "Break view  (K)\nMakes a long view shorter by leaving out a stretch of it:\nclick where that begins and where it ends. The sizes\nstay the real ones.", kDwgBreak);
        const bool sheetPart = std::any_of(m_doc.features.begin(), m_doc.features.end(), [](const Feature& f) { return f.type == FeatureType::SheetMetal && !f.suppressed; });
        const bool placesFlat = m_dwgTool == kDwgBase && !sh.views.empty() && sh.views.back().sheet > 0;
        if (sheetPart && tool(9503, Icon::FlatPattern, "Flat pattern", "Flat pattern\nThe sheet as it is cut before bending, with the bend lines\nand which way each one goes. Click where it goes.", placesFlat, part)) dwgAddFlat();
        if (listTool(114, Icon::Body, "Isometric view", sh.iso)) { beginChange(); sh.iso = !sh.iso; m_dirty = true; }
        if (listTool(256, Icon::Explode, "Pull the bodies apart in it", sh.exploded, two)) { beginChange(); sh.exploded = !sh.exploded; if (sh.exploded) sh.iso = true; }
        groupEnd(g, "CREATE", {{700, 701, 250, 251, 728, 9503}, {114, 256}});
        g = groupStart();
        if (tool(110, Icon::Select, "Select", "Select / move  (S)\nClick anything to change it, drag to move it,\nDel deletes it. Projected views stay lined up\nwith the view they come from.", m_dwgTool == kDwgSelect)) setDwgTool(kDwgSelect);
        if (tool(702, Icon::TurnView, "Rotate", "Rotate  (R)\nA quarter turn of the picked view,\nwith the dimensions on it.", false, dwgNeedsTurnable())) dwgTurn();
        if (tool(703, Icon::Delete, "Delete", "Delete  (Del)\nTakes what is picked off the sheet.", false, Avail(picked, "Pick something on the sheet first."))) dwgDelete();
        groupEnd(g, "MODIFY");
        g = groupStart();
        pick(704, Icon::CentreLine, "Centre line", "Centre line\nClick two edges for the line midway between them,\nor two points for a line through them.", kDwgCentreLine);
        pick(705, Icon::CentreMark, "Centre mark", "Centre mark\nA cross on the circle you click.", kDwgCentreMark);
        pickList(706, Icon::MarkPattern, "Centre mark pattern", kDwgPattern);
        pickList(707, Icon::EdgeExtend, "Edge extension", kDwgExtend);
        if (listTool(727, Icon::MarkAll, "Centre marks on every circle", sh.centreLines)) { beginChange(); sh.centreLines = !sh.centreLines; m_dirty = true; }
        groupEnd(g, "GEOMETRY", {{704, 705, 706}, {707}, {727}});
        g = groupStart();
        if (tool(730, Icon::Line, "Line", "Line  (L)\nDraw on the sheet, point after point. Started on a view\nit belongs to that view and follows the part.", m_dwgTool == kDwgLine)) setDwgTool(kDwgLine);
        if (listTool(731, Icon::Rect, "Rectangle", m_dwgTool == kDwgRect)) setDwgTool(kDwgRect);
        if (listTool(732, Icon::Circle, "Circle", m_dwgTool == kDwgCircle)) setDwgTool(kDwgCircle);
        if (listTool(733, Icon::Arc, "Arc", m_dwgTool == kDwgArc)) setDwgTool(kDwgArc);
        groupEnd(g, "SKETCH");
        g = groupStart();
        pick(111, Icon::Dimension, "Dimension", "Dimension  (D)\nClick an edge, two points, a circle or a round corner,\nthen where the number goes. Two edges that are not\nparallel give the angle between them.", kDwgDim);
        pick(708, Icon::DimOrdinate, "Ordinate", "Ordinate dimension  (O)\nClick the zero point first. Then every point you click\ngets its distance from it, sideways or upwards.", kDwgOrdinate);
        pickList(709, Icon::DimLinear, "Linear", kDwgLinear);
        pickList(710, Icon::DimAligned, "Aligned", kDwgAligned);
        pickList(711, Icon::DimAngle, "Angular", kDwgAngle);
        pickList(712, Icon::DimRadius, "Radius", kDwgRadius);
        pickList(713, Icon::DimDiameter, "Diameter", kDwgDiameter);
        pickList(714, Icon::DimBaseline, "Baseline", kDwgBaseline);
        pickList(715, Icon::DimChain, "Chain", kDwgChain);
        if (tool(716, Icon::DimArrange, "Arrange", "Arrange dimensions\nLines the sizes up in rows outside the view, the longest\nfurthest out. For the picked view, or all of them.", false, part)) {
            beginChange();
            dwg::arrangeDims(sh, dwg::makeScene(m_doc, m_dwgModel, ""), m_dwgSel.kind == dwg::Pick::View ? m_dwgSel.index : -1);
            m_dirty = true;
        }
        if (listTool(729, Icon::DimGap, "Dimension break", m_dwgTool == kDwgGap, part)) setDwgTool(kDwgGap);
        if (listTool(112, Icon::AutoDims, "Automatic dimensions", sh.autoDims)) { beginChange(); sh.autoDims = !sh.autoDims; m_dirty = true; }
        groupEnd(g, "DIMENSIONS", {{111}, {708, 709, 710, 711, 712, 713}, {714, 715}, {716, 729, 112}});
        g = groupStart();
        pick(717, Icon::Text, "Text", "Text\nClick where it goes, then type.", kDwgText);
        pick(255, Icon::Leader, "Leader", "Leader  (T)\nText with an arrow: click what it is about, then\nwhere the text goes.", kDwgNote);
        groupEnd(g, "TEXT");
        g = groupStart();
        pick(718, Icon::SurfaceTexture, "Surface texture", "Surface texture\nHow smooth a face must be. Click its edge, then where the\nsign goes; close to the edge it stands right on it.", kDwgSurface);
        pick(719, Icon::FeatureFrame, "Feature control frame", "Feature control frame\nHow flat, upright, round or well placed something must be.\nClick it, then where the frame goes.", kDwgFrame);
        pick(720, Icon::DatumSign, "Datum", "Datum identifier\nNames an edge or a face A, B, C, for the feature\ncontrol frames to measure from.", kDwgDatum);
        groupEnd(g, "SYMBOLS");
        g = groupStart();
        if (tool(734, Icon::Picture, "Picture", "Picture\nA logo or a photo on the sheet (PNG, JPG or BMP).\nYou can also drop the file on it.", m_dwgTool == kDwgPicture)) dwgAddPicture();
        groupEnd(g, "INSERT");
        g = groupStart();
        if (tool(252, Icon::PartsList, "Parts list", "Parts list  (P)\nA table of the bodies over the title block, with a\nnumbered balloon on each. Equal bodies share a line\nand are counted. On / off.", sh.partsList, part)) { beginChange(); sh.partsList = !sh.partsList; if (sh.partsList) sh.autoBalloons = true; }
        if (tool(721, Icon::HoleTable, "Hole table", "Hole table  (H)\nEvery hole in a view with its place and size. Uses the\npicked view, or the one with the most holes. On / off.", sh.holeView >= 0, part)) dwgHoleTable();
        pick(254, Icon::Balloon, "Balloon", "Balloon  (B)\nPut an item number where you want it: click a part\nin any view, then where the number goes.", kDwgBalloon);
        if (listTool(722, Icon::Revisions, "Revision history", !sh.revisions.empty())) dwgAddRevision();
        if (listTool(253, Icon::AutoBalloons, "Balloons on every part", sh.autoBalloons, part)) { beginChange(); sh.autoBalloons = !sh.autoBalloons; }
        if (listTool(723, Icon::AlignBalloons, "Align balloons", false, part)) dwgAlignBalloons(dwg::makeScene(m_doc, m_dwgModel, ""));
        groupEnd(g, "TABLES", {{252, 721, 722}, {254, 253, 723}});
        g = groupStart();
        if (tool(725, Icon::SheetSetup, "Sheet settings", "Sheet settings\nPaper, scale, projection and the title block.\nClicking the title block opens them too.", m_dwgCard && m_dwgSel.kind == dwg::Pick::None)) {
            const bool open = m_dwgCard && m_dwgSel.kind == dwg::Pick::None;
            setDwgTool(kDwgSelect);
            m_dwgSel = {};
            m_dwgCard = m_dwgSheetCard = !open;
        }
        if (listTool(726, Icon::New, "New sheet", false)) dwgOpenSheet(m_doc.sheetCount());
        if (listTool(113, sh.hidden ? Icon::Eye : Icon::EyeOff, "Hidden lines", sh.hidden)) { beginChange(); sh.hidden = !sh.hidden; m_dirty = true; }
        if (listTool(115, sh.projection == 0 ? Icon::FirstAngle : Icon::ThirdAngle, sh.projection == 0 ? "Projection: 1st angle (ISO)" : "Projection: 3rd angle (US)", false)) { beginChange(); sh.projection = 1 - sh.projection; m_dirty = true; }
        if (tool(116, Icon::Fit, "Fit", "Fit the sheet  (F)", false)) m_dwgZoom = 0;
        groupEnd(g, "SHEET", {{725, 726}, {113, 115}, {116}});
        g = groupStart();
        if (tool(117, Icon::FilePdf, "PDF", "Export PDF\nEvery sheet as a page of one PDF, ready to print\n(paper size, sharp lines).", false, part)) exportDrawing(kDwgPdf);
        if (tool(118, Icon::FileDxf, "DXF", "Export DXF\nThis sheet as a 2D DXF in mm, with layers for visible,\nhidden and centre lines, dimensions and text.", false, part)) exportDrawing(kDwgDxf);
        if (listTool(724, Icon::FileCsv, "Tables as CSV (Excel)", false, part)) exportDrawing(kDwgCsv);
        groupEnd(g, "EXPORT");
        g = groupStart();
        if (tool(119, Icon::Finish, "Back to design", "Back to the DESIGN workspace\nThe drawing is kept in the design and follows\nevery change to the part.", false)) enterDrawing(false);
        groupEnd(g, "FINISH");
    } else if (sketching) {
        float g = groupStart();
        if (tool(20, Icon::Line, "Line", "Line  (L)\nClick point after point, or type length, Tab, angle, Enter.\nPress on the last point and pull for an arc,\nclick it again to stop.", m_tool == SketchTool::Line)) setSketchTool(SketchTool::Line);
        if (tool(39, Icon::Spline, "Spline", "Spline  (W)\nA smooth curve through the points you click.\nClick the first point again to close it, Enter to stop.", m_tool == SketchTool::Spline))
            setSketchTool(SketchTool::Spline);
        if (tool(33, Icon::Arc, "Arc", "Arc  (A)\nContinues a line with a smooth curve.\nOn its own: start, end, then a point on the arc.", m_tool == SketchTool::Arc)) setSketchTool(SketchTool::Arc);
        if (tool(21, Icon::Rect, "Rectangle", "Rectangle  (R)\nTwo corners, or type width Tab height.", m_tool == SketchTool::Rect)) setSketchTool(SketchTool::Rect);
        if (tool(22, Icon::Circle, "Circle", "Circle  (C)\nCentre, then size. Type a diameter.", m_tool == SketchTool::Circle)) setSketchTool(SketchTool::Circle);
        if (listTool(80, Icon::Circle3, "3-point circle", m_tool == SketchTool::Circle3)) setSketchTool(SketchTool::Circle3);
        if (listTool(81, Icon::CenterRect, "Centre rectangle", m_tool == SketchTool::RectCenter)) setSketchTool(SketchTool::RectCenter);
        if (listTool(280, Icon::Rect3, "3-point rectangle (at an angle)", m_tool == SketchTool::Rect3)) setSketchTool(SketchTool::Rect3);
        if (listTool(281, Icon::Circle2, "2-point circle (across)", m_tool == SketchTool::Circle2)) setSketchTool(SketchTool::Circle2);
        if (listTool(282, Icon::ArcCentre, "Arc round a centre", m_tool == SketchTool::ArcCentre)) setSketchTool(SketchTool::ArcCentre);
        if (listTool(82, Icon::Ellipse, "Ellipse", m_tool == SketchTool::Ellipse)) setSketchTool(SketchTool::Ellipse);
        if (listTool(90, Icon::Gear, "Gear", m_tool == SketchTool::Gear)) setSketchTool(SketchTool::Gear);
        if (tool(23, Icon::Slot, "Slot", "Slot  (Shift+O)\nThe middle of both ends, then how wide.", m_tool == SketchTool::Slot)) setSketchTool(SketchTool::Slot);
        if (listTool(9200, Icon::SlotOverall, "Slot from tip to tip", m_tool == SketchTool::SlotOverall)) setSketchTool(SketchTool::SlotOverall);
        if (listTool(9201, Icon::SlotCentre, "Slot from the middle", m_tool == SketchTool::SlotCentre)) setSketchTool(SketchTool::SlotCentre);
        if (listTool(9202, Icon::SlotArc, "Curved slot", m_tool == SketchTool::SlotArc)) setSketchTool(SketchTool::SlotArc);
        if (listTool(9203, Icon::MidLine, "Line from the middle", m_tool == SketchTool::MidLine)) setSketchTool(SketchTool::MidLine);
        if (listTool(9204, Icon::TanCircle, "Circle that touches lines", m_tool == SketchTool::TanCircle)) setSketchTool(SketchTool::TanCircle);
        if (listTool(9205, Icon::SketchPoint, "Point", m_tool == SketchTool::Point)) setSketchTool(SketchTool::Point);
        if (tool(24, Icon::Polygon, "Polygon", "Polygon  (Shift+P)\nCentre, then size. Tab: number of sides.", m_tool == SketchTool::Polygon)) setSketchTool(SketchTool::Polygon);
        if (tool(31, Icon::Text, "Text", "Text  (Shift+T)\nClick where the text starts, then type.", m_tool == SketchTool::Text)) setSketchTool(SketchTool::Text);
        if (listTool(74, Icon::FileDxf, "Export sketch as DXF", false)) exportDxf("");
        if (listTool(34, Icon::Project, "Project a face  (P)", m_tool == SketchTool::Project, part)) setSketchTool(SketchTool::Project);
        if (listTool(284, Icon::Intersect, "Intersect the part", m_tool == SketchTool::Intersect, part, "Intersect\nBrings in the outline where the sketch plane cuts through\nthe part. It follows when the part changes.\nClick inside the outline, or one of its edges.")) setSketchTool(SketchTool::Intersect);
        if (tool(35, Icon::SketchFillet, "Fillet", "Sketch fillet / chamfer  (F)\nClick a corner to round it (or cut it straight). Or click two lines that don't meet.\nSet the size in the panel.", m_tool == SketchTool::Fillet))
            setSketchTool(SketchTool::Fillet);
        groupEnd(g, "CREATE", {{20, 9203, 39, 33, 282, 9205},                      // lines
                               {21, 81, 280, 22, 80, 281, 9204, 82, 23, 9200, 9201, 9202, 24, 90, 31},   // shapes
                               {35, 34, 284},                                         // corners and edges
                               {74}});
        g = groupStart();
        const Avail shape(m_selectedShape >= 0, "Select a shape first: click one with Select (Esc).");
        if (tool(25, Icon::Select, "Select", "Select / move  (Esc)\nClick a shape to edit its numbers. Drag a point, a line\nor the edge of a circle to change it, the inside to move it.\nDouble-click a line for everything joined to it.", m_tool == SketchTool::Select)) setSketchTool(SketchTool::Select);
        if (tool(32, Icon::Offset, "Offset", "Offset  (O)\nClick a shape: an outline at a distance around it,\nor a wall of that thickness round an open line.", m_sketchWait == SketchWait::Offset)) offsetSelectedShape();
        if (tool(36, Icon::Mirror, "Mirror", "Mirror  (Shift+I)\nClick a shape or drag a box over several, then click\na straight line (or an axis) to mirror a copy across it.", m_tool == SketchTool::Mirror || m_sketchWait == SketchWait::Mirror))
            startSketchMirror();
        if (tool(37, Icon::Pattern, "Pattern", "Sketch pattern\nClick a shape or drag a box over several, then copy\nthem in a row or in a circle around any point.", m_tool == SketchTool::Pattern || m_sketchWait == SketchWait::Pattern))
            startSketchPattern();
        bool closedSel = false;
        if (const Feature* csk = m_doc.find(m_sketchId))
            for (const Shape& s : csk->shapes)
                if (s.id == m_selectedShape && isProfile(s)) closedSel = true;
        if (listTool(83, Icon::Offset, "Copy shape  (Ctrl+C)", false, shape)) copyShape();
        if (listTool(84, Icon::Offset, "Paste shape  (Ctrl+V)", m_tool == SketchTool::Paste, Avail(m_hasClip, "Nothing copied yet. Select a shape and press Ctrl+C."))) startPaste();
        if (listTool(76, Icon::Honeycomb, "Honeycomb fill", m_tool == SketchTool::Honeycomb, orOn(m_tool == SketchTool::Honeycomb, Avail(closedSel, "Select a closed shape first, like a circle or a rectangle.")))) {
            m_hcSource = m_selectedShape;
            setSketchTool(SketchTool::Honeycomb);
        }
        if (tool(26, Icon::Delete, "Delete", "Delete what is selected  (Del)", false, Avail(m_selectedShape >= 0 || !m_selShapes.empty() || m_selRule >= 0, "Nothing is selected. Click a shape with Select (Esc) first."))) {
            if (m_selRule >= 0) deleteRule(m_selRule);
            else deleteSelectedShape();
        }
        if (tool(72, Icon::Trim, "Trim", "Trim  (T)\nClick a piece of a line, arc or circle to cut it\nback to where it crosses other shapes. Hold the\nbutton down to cut everything you run over.\nAreas closed by separate lines can be extruded.", m_tool == SketchTool::Trim))
            setSketchTool(SketchTool::Trim);
        if (tool(75, Icon::Extend, "Extend", "Extend  (U)\nClick near the end of a line to lengthen it\nuntil it meets the next shape.", m_tool == SketchTool::Extend))
            setSketchTool(SketchTool::Extend);
        if (listTool(9206, Icon::Break, "Break in two", m_tool == SketchTool::Break)) setSketchTool(SketchTool::Break);
        if (listTool(9207, Icon::Move, "Move / Copy  (M)", m_tool == SketchTool::Move || m_sketchWait == SketchWait::Move, {}, "Move / Copy  (M)\nMove, turn or scale what is selected, with numbers or\nfrom one point to another. Tick Copy to keep the original."))
            startSketchMove();
        groupEnd(g, "MODIFY", {{25, 26, 9207}, {32, 72, 75, 9206}, {36, 37, 83, 84, 76}});
        g = groupStart();
        {
            bool rt = m_tool == SketchTool::Rule;
            auto on = [&](int k) { return rt && m_ruleKind == k; };
            if (tool(140, Icon::Dimension, "Dimension", "Sketch dimension  (D)\nClick a line, a circle, or two points or lines.\nMove to where the number should be, click, and type:\nthe sketch changes to match. Drag a number to move it.\nFormulas and parameters work too.", on(RkDimension))) startRuleTool(RkDimension);
            for (int k : {RkCoincident, RkHorizVert, RkTangent, RkEqual, RkParallel, RkPerpendicular, RkConcentric, RkMidpoint, RkCollinear, RkSymmetric, RkFix}) {
                const ConstraintInfo& c = constraintInfo(k);
                if (c.inList ? listTool(c.id, c.icon, c.label, on(k), {}, c.tip) : tool(c.id, c.icon, c.name, c.tip, on(k))) startRuleTool(k);
            }
            if (listTool(38, Icon::Measure, "Position (X / Y from another shape)", m_tool == SketchTool::Dimension)) setSketchTool(SketchTool::Dimension);
        }
        groupEnd(g, "CONSTRAINTS", {{140, 38},             // sizes
                                  {141, 148, 147, 142},  // touching
                                  {145, 143, 144, 283},  // direction
                                  {146, 149, 150}});
        g = groupStart();
        if (tool(27, Icon::Extrude, "Extrude", "Extrude  (E)", false)) startFeature(FeatureType::Extrude);
        if (tool(28, Icon::Revolve, "Revolve", "Revolve  (Shift+V)", false)) startFeature(FeatureType::Revolve);
        groupEnd(g, "SOLID");
        insertGroup();
        g = groupStart();
        if (tool(29, Icon::LookAt, "Look At", "Look straight at the sketch", false))
            if (Feature* sk = currentSketch()) lookAt(sk->plane);
        groupEnd(g, "VIEW");
        g = groupStart();
        if (tool(30, Icon::Finish, "Finish Sketch", "Finish Sketch  (Enter)", false)) finishSketch();
        groupEnd(g, "FINISH");
    } else if (m_designTab == 0) {
        float g = groupStart();
        if (tool(40, Icon::Sketch, "Sketch", "Create Sketch  (K)\nPick a plane or a flat face.", m_mode == Mode::PickPlane)) startSketch();
        groupEnd(g, "SKETCH");
        g = groupStart();
        bool extr = m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Extrude;
        bool rev  = m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Revolve;
        if (tool(41, Icon::Extrude, "Extrude", "Extrude  (E)\nPull a closed shape into a solid, or cut with it.", extr)) startFeature(FeatureType::Extrude);
        if (tool(42, Icon::Revolve, "Revolve", "Revolve  (Shift+V)\nSpin a shape around a sketch axis.", rev)) startFeature(FeatureType::Revolve);
        bool loft = m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Loft;
        if (tool(52, Icon::Loft, "Loft", "Loft\nA smooth skin between two shapes on different planes,\nlike a square base turning into a round top.", loft)) startFeature(FeatureType::Loft);
        bool sweepOn = m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Sweep && !m_newPipe;
        if (tool(55, Icon::Sweep, "Sweep", "Sweep\nSlide a shape along a path: pipes, handles, rails.\nClick the shape, then the path (a line or arcs).", sweepOn)) startFeature(FeatureType::Sweep);
        bool holeOn = toolOpen() == ToolKind::Hole;
        bool threadOn = m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Thread;
        if (tool(58, Icon::Thread, "Thread", "Thread\nA metric screw thread at a sketch circle:\noutside (bolt) on a rod, or inside (nut).", threadOn))
            startFeature(FeatureType::Thread);
        bool ribOn = (m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Rib);
        if (listTool(77, Icon::Rib, "Rib", ribOn, part)) startFeature(FeatureType::Rib);
        auto editing = [&](FeatureType t) { const Feature* e = m_doc.find(m_featureId); return m_mode == Mode::EditFeature && e && e->type == t; };
        if (listTool(9301, Icon::Web, "Web (thin walls)", editing(FeatureType::Web), part)) startSolidTool(FeatureType::Web);
        if (listTool(9300, Icon::Emboss, "Emboss (text on a face)", editing(FeatureType::Emboss), part)) startFaceTool(FeatureType::Emboss);
        if (listTool(9304, Icon::Bounding, "Bounding solid", editing(FeatureType::Bounding), part)) startSolidTool(FeatureType::Bounding);
        bool coilOn = (m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Coil);
        if (listTool(73, Icon::Coil, "Coil / spring", coilOn)) startFeature(FeatureType::Coil);
        bool pipeOn = m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Sweep && m_newPipe;
        if (listTool(99, Icon::Pipe, "Pipe along a path", pipeOn)) { startFeature(FeatureType::Sweep); m_newPipe = m_mode == Mode::PickProfile; }
        if (listTool(85, Icon::Box, "Box", false)) addPrimitive(0);
        if (listTool(86, Icon::Cylinder, "Cylinder", false)) addPrimitive(1);
        if (listTool(98, Icon::Tube, "Tube", false)) addPrimitive(8);
        if (listTool(87, Icon::Sphere, "Sphere", false)) addPrimitive(2);
        if (listTool(88, Icon::Torus, "Torus", false)) addPrimitive(3);
        if (listTool(91, Icon::Thread, "Bolt (M5)", false)) addPrimitive(4);
        if (listTool(92, Icon::Nut, "Nut (M5)", false)) addPrimitive(5);
        if (listTool(93, Icon::LidBox, "Box with lid", false)) addPrimitive(6);
        if (listTool(96, Icon::PrintedHinge, "Hinge (print in place)", false)) addPrimitive(7);
        if (listTool(100, Icon::Hook, "Snap-fit hook", false)) addPrimitive(9);
        if (tool(54, Icon::Hole, "Hole", "Hole  (H)\nClick a face to drill in, and two edges to measure from.\nSimple, threaded, or with room for the head of a screw.\nOne or several in one go. Circles in a sketch work too.", holeOn, part)) startFeature(FeatureType::Hole);
        if (tool(43, Icon::Pattern, "Pattern", "Pattern  (Shift+A)\nCopies the whole part, or one step of it:\na hole, a rib, a cut.", false, part)) startCopy(FeatureType::Pattern);
        if (tool(44, Icon::Mirror, "Mirror", "Mirror  (Shift+I)\nMirrors the whole part, or one step of it:\na hole, a rib, a cut.", false, part)) startCopy(FeatureType::Mirror);
        groupEnd(g, "CREATE", {{41, 42, 52, 55, 99, 77, 9301, 9300},   // from a sketch
                               {54, 58, 73},               // holes and threads
                               {85, 86, 98, 87, 88, 9304}, // basic shapes
                               {91, 92, 93, 96, 100},      // ready-made parts
                               {43, 44}});                 // copies
        g = groupStart();
        bool filletOn = editingEdges() && m_doc.find(m_featureId) && !m_doc.find(m_featureId)->edgeChamfer;
        bool chamferOn = editingEdges() && m_doc.find(m_featureId) && m_doc.find(m_featureId)->edgeChamfer;
        if (tool(49, Icon::Fillet, "Fillet", "Fillet  (F)\nRound edges: click edges of the part,\nstraight or curved.", filletOn, part))
            startEdgeFillet(false);
        if (tool(50, Icon::Chamfer, "Chamfer", "Chamfer\nBevel edges: click edges of the part,\nstraight or curved.", chamferOn, part))
            startEdgeFillet(true);
        if (tool(51, Icon::Shell, "Shell", "Shell\nHollow out the part: pick faces to leave open.\n(To hollow just one extrude: Shell in its own window.)", editingFaces(), part))
            startBodyShell();
        if (tool(56, Icon::Move, "Move/Copy", "Move/Copy  (M)\nShift and turn bodies with arrows and rings,\nfrom one point to another, or make a copy.\nIt can also drop them onto the ground for printing.", m_mode == Mode::EditFeature && m_doc.find(m_featureId) && m_doc.find(m_featureId)->type == FeatureType::Move, part))
            startMove();
        if (tool(59, Icon::Combine, "Combine", "Combine\nJoin, cut or intersect one body with another.\n(Make a second body with Operation: New body.)", m_mode == Mode::EditFeature && m_doc.find(m_featureId) && m_doc.find(m_featureId)->type == FeatureType::Combine, two))
            startCombine();
        if (listTool(64, Icon::Split, "Split body", editing(FeatureType::Split), part)) startSplitScale(FeatureType::Split);
        if (listTool(65, Icon::Scale, "Scale body", editing(FeatureType::Scale), part)) startSplitScale(FeatureType::Scale);
        if (listTool(71, Icon::PressPull, "Press pull faces  (Q)", editing(FeatureType::PressPull), part)) startPressPull();
        if (listTool(350, Icon::DeleteFace, "Delete face", editing(FeatureType::DeleteFace), part)) startFaceTool(FeatureType::DeleteFace);
        if (listTool(351, Icon::Draft, "Draft (lean faces)", editing(FeatureType::Draft), part)) startFaceTool(FeatureType::Draft);
        if (listTool(352, Icon::Thicken, "Thicken faces", editing(FeatureType::Thicken), part)) startFaceTool(FeatureType::Thicken);
        if (listTool(9303, Icon::ReplaceFace, "Replace face", editing(FeatureType::ReplaceFace), part)) startFaceTool(FeatureType::ReplaceFace);
        if (listTool(9302, Icon::SplitFace, "Split face", editing(FeatureType::SplitFace), part)) startFaceTool(FeatureType::SplitFace);
        if (listTool(70, Icon::LayFlat, "Lay flat on face", editing(FeatureType::LayFlat), part)) startLayFlat();
        if (tool(53, Icon::Params, "Parameters", "Parameters\nNamed numbers (like width = 40) you can use\nin any box: type width / 2 instead of 20.", m_mode == Mode::Parameters)) {
            if (m_mode == Mode::EditFeature) finishFeature(true);
            enterModel();
            m_mode = Mode::Parameters;
        }
        groupEnd(g, "MODIFY", {{49, 50, 51}, {71, 350, 9303, 351, 352}, {56, 59, 64, 9302, 65, 70}, {53}});
        g = groupStart();
        const Feature* ec = editingConstruct() ? m_doc.find(m_featureId) : nullptr;
        if (tool(310, Icon::ConOffset, "Offset plane", "Offset plane\nA plane at a distance from a flat face or another plane.\nSketch on it, mirror across it or split along it.\nMore planes, axes and points are in the list below.", ec && ec->conKind == ConKind::OffsetPlane))
            startConstruct(ConKind::OffsetPlane);
        for (int k = 1; k < kConKinds; k++)
            if (listTool(310 + k, conIcon((ConKind)k), con::toolName((ConKind)k), ec && (int)ec->conKind == k, conAvail((ConKind)k))) startConstruct((ConKind)k);
        groupEnd(g, "CONSTRUCT", {{310, 311, 312, 313, 314}, {315, 316, 317}, {318, 319}});
        g = groupStart();
        jointTools(true);
        groupEnd(g, "JOINTS", {{60, 120, 121, 122}, {103}});
        g = groupStart();
        if (tool(45, Icon::Measure, "Measure", "Measure  (I)\nDistance between two points.", m_mode == Mode::Measure)) startMeasure();
        float colorX = x;
        if (tool(47, Icon::Paint, "Colour", "Colour  (A)\nPick a colour for the part, or for the body\nselected in the browser (saved in the file).", m_colorPicker))
            m_colorPicker = !m_colorPicker;
        m_colorAnchor = {colorX, (float)kToolbarH, 0, 0};
        if (listTool(69, Icon::Mass, "Properties (size, weight)", m_massPanel, part))
            m_massPanel = !m_massPanel;
        if (tool(68, Icon::Overhang, "Overhang", "Overhang\nShow in orange the faces that point down too steeply\nto print without support (45\xC2\xB0 by default).", m_overhang, part))
            m_overhang = !m_overhang;
        if (listTool(97, Icon::ThinWall, "Thin walls (print check)", m_thin, part)) m_thin = !m_thin;
        if (tool(63, Icon::Interference, "Interference", "Interference\nFind bodies that take up the same space (shown red),\nand where moving joints bump into something.", m_interference, orOn(m_interference, two))) {
            if (m_interference) { m_interference = false; m_overlaps.clear(); m_motionHits.clear(); }
            else runInterference();
        }
        if (tool(46, Icon::Section, "Section", "Section view\nCut the part open on screen to look inside.\n(Only the view: saving and STL are untouched.)", m_section)) m_section = !m_section;
        groupEnd(g, "INSPECT", {{45, 69}, {68, 97, 63}, {46, 47}});
        insertGroup();
        g = groupStart();
        if (tool(66, Icon::Fit, "Fit", "Fit the part in view  (F6)", false)) fitView();
        if (tool(67, Icon::Home, "Home", "Home view  (0)", false)) setStandardView(0, true);
        groupEnd(g, "VIEW");
        g = groupStart();
        if (tool(48, Icon::Export, "STL", "Export STL  (Ctrl+E)\nFor your slicer. Pick which bodies go in first.", m_exportOpen && m_exportFormat == 0, part)) openExportDialog(0);
        if (listTool(79, Icon::Export, "STL, one file per body", false, two)) exportStlPerBody();
        if (listTool(101, Icon::PrintBed, "STL, laid out for printing", false, part)) exportPrintLayout();
        if (listTool(94, Icon::Picture, "Picture (PNG)", false, part)) exportPicture();
        if (listTool(95, Icon::Film, "Spinning picture (GIF)", false, part)) exportTurntable();
        if (tool(57, Icon::Export3mf, "3MF", "Export 3MF\nLike STL, but keeps the units (mm) and the colour.\nPrusaSlicer, Bambu Studio, Cura and Orca open it.\nPick which bodies go in first.", m_exportOpen && m_exportFormat == 1, part)) openExportDialog(1);
        if (listTool(271, Icon::ExportStep, "STEP, for Fusion and other CAD", m_exportOpen && m_exportFormat == 2, part)) openExportDialog(2);
        groupEnd(g, "MAKE", {{48, 79, 101, 57}, {271}, {94, 95}});
    } else if (m_designTab == 1) {
        // ASSEMBLE: joints between bodies, print-in-place parts, how the bodies fit
        float g = groupStart();
        if (tool(151, Icon::Insert, "Insert", "Insert a design as a component\nPick one of your models, or a file. It stays linked:\nchange and save that model and it updates here too.\nYou can also drag it in from the data panel.", false)) insertMenu();
        if (tool(290, Icon::MakeComponent, "Make component", "Make a component\nThe selected bodies belong together from now on:\nthey are dragged, joined and hidden as one.", false, Avail(!m_selBodies.empty(), "Select the bodies that belong together first. Shift+click adds one."))) makeComponent();
        const Component* chosen = m_selBodies.empty() ? nullptr : m_doc.componentOf(*m_selBodies.begin());
        if (tool(291, Icon::Lock, "Lock", "Lock in place\nA locked component can't be dragged by accident, and in\na joint the other part comes to it. Click again to unlock.", chosen && chosen->fixed, needComponent())) lockComponent(chosen->id);
        groupEnd(g, "COMPONENTS");
        g = groupStart();
        jointTools(false);
        groupEnd(g, "JOINTS");
        g = groupStart();
        if (tool(96, Icon::PrintedHinge, "Hinge part", "Print-in-place hinge\nTwo leaves on a pin that print as one piece\nand turn straight off the printer.", false)) addPrimitive(7);
        if (tool(100, Icon::Hook, "Snap hook", "Snap-fit hook\nA springy hook that clicks into a slot.", false)) addPrimitive(9);
        if (tool(93, Icon::LidBox, "Box + lid", "Box with lid\nA box and a push-on lid, sized by parameters.", false)) addPrimitive(6);
        if (listTool(91, Icon::Thread, "Bolt (M5)", false)) addPrimitive(4);
        if (listTool(92, Icon::Nut, "Nut (M5)", false)) addPrimitive(5);
        groupEnd(g, "PARTS", {{96, 100, 93}, {91, 92}});
        g = groupStart();
        if (tool(56, Icon::Move, "Move/Copy", "Move/Copy  (M)\nShift and turn a part, or make a copy of it.", false, part)) startMove();
        if (tool(59, Icon::Combine, "Combine", "Combine\nJoin, cut or intersect one body with another.", false, two)) startCombine();
        if (tool(127, Icon::Explode, "Exploded", "Exploded view\nPushes the bodies apart to see how they fit together.\nView only: nothing in the design moves.", m_explodeOn)) m_explodeOn = !m_explodeOn;
        if (tool(63, Icon::Interference, "Interference", "Interference\nFind bodies that take up the same space (shown red),\nand where moving joints bump into something.", m_interference, orOn(m_interference, two))) {
            if (m_interference) { m_interference = false; m_overlaps.clear(); m_motionHits.clear(); }
            else runInterference();
        }
        if (tool(292, Icon::Collide, "Warn", "Collision warning  (on / off)\nTells you when two parts run into each other,\nalso while you drag one.", m_warnCollisions)) {
            m_warnCollisions = !m_warnCollisions;
            m_clashBuild = -1;
            m_clashes.clear();
            saveSettings();
            message(m_warnCollisions ? "Collision warning on" : "Collision warning off");
        }
        groupEnd(g, "BODIES", {{56, 59}, {63, 292}, {127}});
        g = groupStart();
        if (tool(103, Icon::Motion, "Motion study", "Motion study  (SIMULATE tab)\nMove the jointed parts: sliders, play, gravity.", m_studyOpen)) openMotionStudy(!m_studyOpen);
        groupEnd(g, "SIMULATE");
    } else if (m_designTab == 2) {
        // SIMULATE: run the moving joints
        const Avail moving(!movingJoints(m_doc, m_build).empty(), "Nothing can move yet. Add a Hinge, Turn or Slider joint first.");
        float g = groupStart();
        if (tool(103, Icon::Motion, "Motion study", "Motion study\nOne slider per moving joint: drag it to move the part.\nPlay swings every joint back and forth, Gravity lets\nthem fall. Parts stop where they touch another body.", m_studyOpen)) openMotionStudy(!m_studyOpen);
        if (tool(124, Icon::Play, m_motionPlaying ? "Pause" : "Play", "Play  (Space in the motion study)\nEvery moving joint swings from its From to its To\nvalue and back.", m_motionPlaying && m_studyOpen, moving)) {
            if (!m_studyOpen) openMotionStudy(true);
            m_motionPlaying = !m_motionPlaying;
            m_gravityOn = false;
            m_motionOnly = -1;
        }
        if (tool(125, Icon::Gravity, "Gravity", "Gravity\nLet go of the parts: hinged lids fall shut,\npendulums swing and settle, arms drop.", m_gravityOn && m_studyOpen, moving)) {
            if (!m_studyOpen) openMotionStudy(true);
            m_gravityOn = !m_gravityOn;
            m_motionPlaying = false;
            m_jointSpeeds.clear();
            m_gravityModel.clear();
        }
        if (tool(126, Icon::Undo, "Reset", "Reset\nEvery joint back where the model puts it.", false, Avail(m_studyOpen, "Nothing to reset: the motion study is closed."))) {
            m_motionPlaying = m_gravityOn = false;
            m_jointValues.clear();
            m_jointSpeeds.clear();
            m_studyNote.clear();
        }
        groupEnd(g, "MOTION", {{103}, {124, 125, 126}});
        g = groupStart();
        if (tool(133, Icon::Contact, "Contact", "Contact\nOn: moving parts stop where they touch another body.", m_studyContact)) {
            m_studyContact = !m_studyContact;
            m_gravityModel.clear();
        }
        if (tool(63, Icon::Interference, "Collisions", "Interference\nWhere moving joints bump into another body\n(and bodies that already overlap).", m_interference, orOn(m_interference, two))) {
            if (m_interference) { m_interference = false; m_overlaps.clear(); m_motionHits.clear(); }
            else runInterference();
        }
        groupEnd(g, "CHECK");
        g = groupStart();
        if (tool(160, Icon::Stress, "Stress", "Stress study\nHold some faces still, push, press or twist on others:\nthe part is coloured by how hard the material works,\nwith the safety factor and the weakest spot.\nThe setup is saved in the design.", m_stressOpen, orOn(m_stressOpen, part)))
            openStress(!m_stressOpen);
        if (tool(161, Icon::FilePdf, "Stress report", "Report\nA PDF of the open study: the answer first, then pictures,\nwhat holds and pushes, and how other materials would do.", false, Avail(m_stressOpen && stressSolved() && m_doc.stress.kind != 4, m_stressOpen && m_doc.stress.kind == 4 ? "Press Use this shape first: the report is about the finished part." : m_stressOpen ? "No answer to report yet. Pick a held face and a load, and wait for the result." : "Open the stress study first.")))
            exportStressReport();
        groupEnd(g, "STRESS");
        g = groupStart();
        jointTools(false);
        groupEnd(g, "JOINTS");
        g = groupStart();
        if (tool(128, Icon::Folder, "Examples", "Motion examples\nOpen a ready-made mechanism with several joints\nand play with it.", m_menuOpen == 94)) {
            m_menuOpen = 94;
            m_menuRect.x = x - 60;
            m_menuItems.clear();
            for (int k : {33, 34, 35, 36}) m_menuItems.push_back({2000 + k, Icon::Motion, demoName(k), "", true, false});
        }
        groupEnd(g, "LEARN");
    } else if (m_designTab == 3) {
        // INSPECT: measure and check the part
        float g = groupStart();
        if (tool(45, Icon::Measure, "Measure", "Measure  (I)\nDistance, angle and area.", m_mode == Mode::Measure)) startMeasure();
        if (tool(69, Icon::Mass, "Properties", "Properties\nSize, volume, weight and centre of mass.", m_massPanel, part)) m_massPanel = !m_massPanel;
        groupEnd(g, "MEASURE");
        g = groupStart();
        if (tool(46, Icon::Section, "Section", "Section view\nCut the part open on screen to look inside.", m_section)) m_section = !m_section;
        if (tool(129, Icon::XRay, "X-ray", "See-through view\nShows hidden edges and what is inside.", m_xray)) m_xray = !m_xray;
        if (tool(127, Icon::Explode, "Exploded", "Exploded view\nPushes the bodies apart (view only).", m_explodeOn)) m_explodeOn = !m_explodeOn;
        groupEnd(g, "VIEW");
        g = groupStart();
        if (tool(63, Icon::Interference, "Interference", "Interference\nFind bodies that take up the same space (shown red),\nand where moving joints bump into something.", m_interference, orOn(m_interference, two))) {
            if (m_interference) { m_interference = false; m_overlaps.clear(); m_motionHits.clear(); }
            else runInterference();
        }
        if (tool(68, Icon::Overhang, "Overhang", "Overhang\nFaces that need support when printed (orange).", m_overhang, part)) m_overhang = !m_overhang;
        if (tool(97, Icon::ThinWall, "Thin walls", "Thin walls\nWalls thinner than the limit in red.", m_thin, part)) m_thin = !m_thin;
        groupEnd(g, "PRINT CHECK");
    } else if (m_designTab == 5) {
        // SHEET METAL (AppSheet.cpp): plates, flanges, bends, flat pattern
        float g = groupStart();
        if (tool(40, Icon::Sketch, "Sketch", "Create Sketch  (K)\nDraw the plate's outline, the profile of a bent\nsheet, or lines to bend along.", m_mode == Mode::PickPlane)) startSketch();
        groupEnd(g, "SKETCH");
        g = groupStart();
        const int sheetId = currentSheet();
        const Feature* cs = m_doc.find(sheetId);
        const bool shownFlat = cs && (cs->flatView || cs->sheetFlat), unfolded = sheetIsFlat(sheetId);
        const Avail hasSheet(cs != nullptr, "Needs a sheet metal plate. Make one with Sheet first.");
        const Avail folded(cs && !unfolded, cs ? "The sheet is unfolded here. Use Refold first." : "Needs a sheet metal plate. Make one with Sheet first.");
        bool sheetOn = m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::SheetMetal;
        bool bendOn = m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Bend;
        const Feature* open = editingFlange() ? m_doc.find(m_featureId) : nullptr;
        if (tool(180, Icon::Sheet, "Sheet", "Sheet\nA plate from a closed sketch shape, or a bent profile\nfrom an open line, with a bend at every corner.", sheetOn)) startSheet();
        if (tool(181, Icon::Flange, "Flange", "Flange\nBend a wall up from one or more edges of the sheet.\nWalls that meet are fitted to each other.", open && !open->hem, folded)) startFlange();
        if (tool(9500, Icon::Hem, "Hem", "Hem\nFold an edge back over itself: closed, open,\nteardrop or rolled. No sharp edge, and stiffer.", open && open->hem, folded)) startHem();
        if (tool(182, Icon::Bend, "Bend", "Bend\nFold the sheet along a sketch line\ndrawn across a flat face.", bendOn, folded)) startBend();
        groupEnd(g, "CREATE", {{180, 181, 9500}, {182}});
        g = groupStart();
        if (tool(9501, Icon::Unfold, "Unfold", "Unfold\nLays the sheet flat in the timeline, so you can cut\nacross its bends. Refold bends it again.", false, folded)) addUnfold(true);
        if (tool(9502, Icon::Refold, "Refold", "Refold\nBends the sheet again after Unfold,\nwith the cuts you made while it was flat.", false, Avail(unfolded, cs ? "The sheet is folded already. Use Unfold first." : "Needs a sheet metal plate. Make one with Sheet first."))) addUnfold(false);
        // cutting is half of the work with a plate, so these two are here too
        if (tool(41, Icon::Extrude, "Extrude", "Extrude  (E)\nPull a closed shape into a solid, or cut the sheet with it.", m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Extrude)) startFeature(FeatureType::Extrude);
        if (tool(54, Icon::Hole, "Hole", "Hole  (H)\nClick a face to drill in, and two edges to measure from.", toolOpen() == ToolKind::Hole, part)) startFeature(FeatureType::Hole);
        groupEnd(g, "MODIFY", {{9501, 9502}, {41, 54}});
        g = groupStart();
        if (tool(183, Icon::FlatPattern, "Flat pattern", "Flat pattern\nLook at the sheet as it is cut before bending, with all\nholes and the bend lines. Click again to fold it.", shownFlat, hasSheet)) toggleUnfold();
        if (tool(184, Icon::FileDxf, "Flat DXF", "Flat pattern as DXF\nThe outline to cut (layer CUT) and the bend lines\nwith UP/DOWN, angle and radius (layer BEND).", false, hasSheet)) exportFlatDxf("");
        groupEnd(g, "FLAT PATTERN");
        g = groupStart();
        if (tool(185, Icon::Folder, "Examples", "Sheet metal examples\nOpen a ready-made bracket and change it.", m_menuOpen == 95)) {
            m_menuOpen = 95;
            m_menuRect.x = x - 60;
            m_menuItems.clear();
            for (int k : {37, 38}) m_menuItems.push_back({2000 + k, Icon::Sheet, demoName(k), "", true, false});
        }
        groupEnd(g, "LEARN");
    } else {
        // MAKE: everything that leaves the program
        float g = groupStart();
        if (tool(48, Icon::Export, "STL", "Export STL  (Ctrl+E)\nPick bodies, then one file or one per body.", m_exportOpen && m_exportFormat == 0, part)) openExportDialog(0);
        if (tool(57, Icon::Export3mf, "3MF", "Export 3MF\nKeeps units and colours. Pick bodies first.", m_exportOpen && m_exportFormat == 1, part)) openExportDialog(1);
        if (tool(101, Icon::PrintBed, "Print layout", "STL laid out for printing\nEvery body on the ground, side by side, in one file.", false, part)) exportPrintLayout();
        groupEnd(g, "3D PRINT");
        g = groupStart();
        if (tool(271, Icon::ExportStep, "Export STEP", "Export STEP\nFor Fusion and other CAD programs: flat faces and holes\nare real surfaces there, not triangles.", m_exportOpen && m_exportFormat == 2, part)) openExportDialog(2);
        groupEnd(g, "OTHER CAD");
        g = groupStart();
        if (tool(94, Icon::Picture, "Picture", "Picture (PNG)\nThe part as it is in view.", false, part)) exportPicture();
        if (tool(95, Icon::Film, "Spin GIF", "Spinning picture (GIF)\nAn animated turntable of the part.", false, part)) exportTurntable();
        if (tool(211, Icon::Render, "Render", "RENDER workspace\nMaterials, light, soft shadows, reflections\nand big PNG pictures.", false, part)) enterRender(true);
        groupEnd(g, "PICTURES");
        g = groupStart();
        if (tool(130, Icon::Drawing, "Drawing", "Technical drawing\nViews, dimensions and a title block (PDF, DXF).", false, part)) enterDrawing(true);
        if (tool(131, Icon::FileDxf, "Section DXF", "Section as DXF\nThe outline where the section plane cuts the part.", false, part)) exportSectionDxf("");
        groupEnd(g, "DRAWINGS");
    }
}

// ---------------------------------------------------------------------------
// Left: browser
// ---------------------------------------------------------------------------
void App::drawTimeline() {
    int H = ui::screenHi();
    m_browserBody = m_browserCon = -1;
    m_browserGroup.clear();
    const bool floating = theme.floatingBrowser;
    // L/BW: left edge and width of the browser; it is either a docked column or a card over the 3D view.
    const float L = kDataW + (floating ? 10.0f : 0.0f);
    const float BW = floating ? kTimelineW - 14.0f : (float)kTimelineW;
    float top = (float)kToolbarH + (floating ? 10 : 1), bottom = (float)H - kStatusH;
    const float headH = 28;
    if (floating) {
        float h = m_browserOpen ? std::min(m_browserH, bottom - top - 12) : headH;
        m_browserRect = {L, top, BW, h};
    } else {
        m_browserRect = {L, top, BW, bottom - top};
        DrawRectangle((int)L, (int)top, (int)BW, (int)(bottom - top), col::panel);
        DrawLine((int)(L + BW), (int)top, (int)(L + BW), (int)bottom, col::border);
    }
    {
        // Title bar; click it to fold the tree away
        DrawRectangleRec({L, top, BW, headH}, col::panel);
        DrawRectangleLinesEx({L, top, BW, headH}, 1.0f, col::border);
        text("BROWSER", L + 11, top + 8, 13, col::text, Weight::Bold);
        float hx = L + BW - 20, hy = top + 11;
        if (m_browserOpen) DrawTriangle({hx, hy}, {hx + 4, hy + 6}, {hx + 8, hy}, col::subtle);
        else DrawTriangle({hx + 1, hy - 2}, {hx + 1, hy + 7}, {hx + 7, hy + 2.5f}, col::subtle);
        Rectangle hr = {L, top, BW, headH};
        m_browserRows = {hr};
        if (CheckCollisionPointRec(GetMousePosition(), hr) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_browserOpen = !m_browserOpen;
            m_mouseUsed = true;
        }
        if (!m_browserOpen) {
            if (!floating) m_browserRect.height = headH;
            return;
        }
    }

    Vector2 m = GetMousePosition();
    // The tree scrolls (mouse wheel) when it is taller than the browser.
    const float boxBottom = floating ? m_browserRect.y + m_browserRect.height : bottom;
    const float clipTop = top + headH, clipBottom = boxBottom;
    if (browserHit(m)) m_browserScroll -= GetMouseWheelMove() * 44;
    m_browserScroll = std::clamp(m_browserScroll, 0.0f, std::max(0.0f, m_browserContentH - (clipBottom - clipTop - 6)));
    if (m.y < clipTop || m.y >= clipBottom) m = {-10000, -10000};  // rows scrolled out of sight can't be clicked
    BeginScissorMode((int)(L * ui::scale()), (int)(clipTop * ui::scale()), (int)(BW * ui::scale()), (int)((clipBottom - clipTop) * ui::scale()));
    struct ScissorGuard { bool on = true; ~ScissorGuard() { if (on) EndScissorMode(); } } scissor;  // also on the early returns below
    const float yStart = top + headH + 6;
    float y = yStart - m_browserScroll;
    // Rows float over the 3D view, each on its own label: an eye (shown / hidden), icon, name
    const float rowH = 23;
    // Every level starts one step further right than its parent. Rows without a fold triangle keep its space empty,
    // so what lies under a folder starts to the right of the folder itself.
    const float indent = 18, arrowW = 11;
    auto rowX = [&](int depth) { return L + 12 + depth * indent; };
    Rectangle eyeRect{};
    auto eyeBox = [&](float x, int on) {
        icon(on ? Icon::Eye : Icon::EyeOff, {x - 2, y + 2, 17, 17}, on ? col::text : col::faint);
        return Rectangle{x - 3, y + 2, 17, 17};
    };
    auto row = [&](int depth, Icon ic, const std::string& label, bool selected, Color tc, int shown = -1, int fold = -1) {
        float x = rowX(depth) + arrowW;
        if (fold >= 0) {  // something lies under it: a triangle, like on a folder
            Rectangle eb = {rowX(depth), y + (rowH - 9) / 2, 9, 9};
            if (fold) DrawTriangle({eb.x + 2, eb.y}, {eb.x + 2, eb.y + 9}, {eb.x + 7, eb.y + 4.5f}, col::text);
            else DrawTriangle({eb.x, eb.y + 2}, {eb.x + 4.5f, eb.y + 7}, {eb.x + 9, eb.y + 2}, col::text);
            m_browserRows.push_back({eb.x - 4, y, arrowW + 4, rowH - 2});
        }
        Rectangle r = {x, y, 30 + (shown >= 0 ? 18 : 0) + textWidth(label, 13), rowH - 2};
        m_browserRows.push_back(r);
        bool hover = CheckCollisionPointRec(m, r);
        DrawRectangleRec(r, selected ? col::accentSoft : hover ? col::hover : col::panel);
        float ix = x + 3;
        if (shown >= 0) { eyeRect = eyeBox(ix, shown); ix += 18; }
        icon(ic, {ix, y + 2, 17, 17}, col::subtle);
        text(label, ix + 21, y + 4, 13, selected ? col::onAccent : tc);
        y += rowH;
        return hover;
    };
    // A folder row; click it (or its box) to fold it away. Returns whether it is open.
    auto header = [&](int depth, const std::string& label, Icon ic = Icon::Folder, bool foldedFirst = false) {
        float x = rowX(depth);
        std::string key = label.substr(0, label.find(" ("));  // "Sketches (12)" folds as "Sketches"
        auto it = m_browserFolded.find(key);
        bool folded = depth > 0 && (it != m_browserFolded.end() ? it->second : foldedFirst);
        Rectangle eb = {x, y + (rowH - 9) / 2, 9, 9};
        Weight weight = depth == 0 ? Weight::Bold : Weight::Regular;
        Rectangle chip = {x + arrowW, y, 30 + textWidth(label, 13, weight), rowH - 2};
        Rectangle hit = {x - 4, y, chip.width + 15, rowH - 2};  // the triangle counts too
        m_browserRows.push_back(hit);
        bool hover = depth > 0 && CheckCollisionPointRec(m, hit);
        DrawRectangleRec(chip, depth == 0 || hover ? col::hover : col::panel);
        if (folded) DrawTriangle({eb.x + 2, eb.y}, {eb.x + 2, eb.y + 9}, {eb.x + 7, eb.y + 4.5f}, col::text);
        else DrawTriangle({eb.x, eb.y + 2}, {eb.x + 4.5f, eb.y + 7}, {eb.x + 9, eb.y + 2}, col::text);
        icon(ic, {x + 14, y + 2, 17, 17}, col::subtle);
        text(label, x + 35, y + 4, 13, col::text, weight);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            m_browserFolded[key] = !folded;
        }
        y += rowH;
        return !folded;
    };

    std::string docName = designName();
    header(0, docName, Icon::Body);
    bool originOpen = header(1, "Origin", Icon::Folder, true);
    const char* planeNames[3] = {"Top plane", "Front plane", "Right plane"};
    SketchPlane planes[3] = {topPlane(), frontPlane(), rightPlane()};
    const char* planeShort[3] = {"Top", "Front", "Right"};
    for (int i = 0; i < 3 && originOpen; i++) {
        bool hover = row(2, Icon::Plane, planeNames[i], false, col::text);
        const Feature* ec = editingConstruct() ? m_doc.find(m_featureId) : nullptr;
        const bool pick = ec && (con::slotFits(ec->conKind, m_conSlot) & con::FitPlane);
        if (hover) setTip(200 + i, {L + 4, y - rowH, BW - 8, rowH}, pick ? "Click to pick this plane" : "Click to start a sketch on this plane", nullptr);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (pick) {
                ConRef ref;
                ref.kind = ConRef::Origin; ref.id = i;
                conPick(ref, {});
                return;
            }
            if (m_mode == Mode::Sketch) finishSketch();
            if (m_mode == Mode::EditFeature) finishFeature(true);
            createSketch(planes[i], planeShort[i]);
            return;
        }
    }
    int sketchCount = 0;
    for (const Feature& f : m_doc.features) sketchCount += f.type == FeatureType::Sketch;
    bool sketchesOpen = header(1, "Sketches (" + std::to_string(sketchCount) + ")", Icon::Folder, sketchCount > 6);
    for (Feature& f : m_doc.features) {
        if (f.type != FeatureType::Sketch || !sketchesOpen) continue;
        bool sel = f.id == m_selectedFeature || f.id == m_sketchId;
        bool hover = row(2, Icon::Sketch, f.name + "  (" + sketchOn(f) + ")", sel, f.hidden ? col::subtle : col::text, f.hidden ? 0 : 1);
        Rectangle eye = eyeRect;
        bool eh = CheckCollisionPointRec(m, eye);
        if (eh) setTip(300 + f.id, eye, f.hidden ? "Show sketch" : "Hide sketch", nullptr);
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            if (eh) {
                f.hidden = !f.hidden;
                m_dirty = true;
                updateTitle();
                m_mouseUsed = true;
            } else if (hover) {
                m_mouseUsed = true;
                double now = GetTime();
                bool dbl = (now - m_lastClickTime < 0.4 && m_lastClickFeature == f.id);
                m_lastClickTime = now;
                m_lastClickFeature = f.id;
                if (dbl) { openSketch(f.id); return; }
                if (m_mode == Mode::EditFeature) finishFeature(true);
                if (m_mode == Mode::Sketch) finishSketch();
                if (m_mode != Mode::Model) enterModel();
                m_selectedFeature = f.id;
                return;
            }
        }
    }
    // Construction planes, axes and points: only there when the design has some
    int conCount = 0;
    for (const Feature& f : m_doc.features) conCount += f.type == FeatureType::Construct;
    bool conOpen = conCount > 0 && header(1, "Construction (" + std::to_string(conCount) + ")", Icon::Folder, conCount > 8);
    for (Feature& f : m_doc.features) {
        if (f.type != FeatureType::Construct || !conOpen) continue;
        const bool sel = f.id == m_selectedFeature || f.id == m_featureId, there = conGeom(f.id) != nullptr;
        bool hover = row(2, conIcon(f.conKind), f.name, sel, f.hidden || !there ? col::subtle : col::text, f.hidden ? 0 : 1);
        Rectangle eye = eyeRect;
        bool eh = CheckCollisionPointRec(m, eye);
        if (hover) m_browserCon = f.id;
        if (eh) setTip(2230, eye, f.hidden ? "Show it" : "Hide it", nullptr);
        else if (hover) setTip(2231, {L + 4, y - rowH, BW - 8, rowH}, con::toolName(f.conKind), "Double-click to edit, right-click for a menu.\nWith a plane selected, K sketches on it.");
        const bool right = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
        if (m_mouseUsed || !(hover || eh) || !(right || IsMouseButtonPressed(MOUSE_BUTTON_LEFT))) continue;
        m_mouseUsed = true;
        if (eh && !right) {
            f.hidden = !f.hidden;
            m_dirty = true;
            updateTitle();
            continue;
        }
        if (!right && there && m_mode == Mode::EditFeature && f.id != m_featureId && m_doc.indexOf(f.id) < m_doc.indexOf(m_featureId)) {  // the open dialog can take it
            const ConGeom::Type type = con::typeOf(f.conKind);
            if (const Feature* ec = m_doc.find(m_featureId); ec->type == FeatureType::Construct &&
                (con::slotFits(ec->conKind, m_conSlot) & (type == ConGeom::Plane ? con::FitPlane : type == ConGeom::Axis ? con::FitLine : con::FitPoint))) {
                ConRef ref;
                ref.kind = ConRef::Feature; ref.id = f.id;
                conPick(ref, {});
                return;
            }
            if (conWanted() == type) { conUse(f.id); return; }
        }
        const int id = f.id;
        if (!right && m_mode == Mode::PickPlane && there && con::typeOf(f.conKind) == ConGeom::Plane) { placeSketchOn(id); return; }
        double now = GetTime();
        bool dbl = !right && now - m_lastClickTime < 0.4 && m_lastClickFeature == id;
        m_lastClickTime = now;
        m_lastClickFeature = id;
        if (dbl) { editFeature(id); return; }
        if (m_mode == Mode::EditFeature) finishFeature(true);
        if (m_mode == Mode::Sketch) finishSketch();
        if (m_mode != Mode::Model) enterModel();
        m_selectedFeature = id;
        m_selBodies.clear();
        if (right) openContextMenu();
        return;
    }
    // One body, under Bodies or in its component. Called something else there: `label`.
    const bool many = m_build.bodyIds.size() > 1;
    auto bodyRow = [&](int depth, int id, const std::string& label) {
        bool off = m_hiddenBodies.count(id) > 0;
        bool hover = row(depth, Icon::Body, label, m_selBodies.count(id) > 0 || (many && m_bodyPanel && id == m_selectedBody), off ? col::subtle : col::text, off ? 0 : 1);
        if (hover) m_browserBody = id;
        Rectangle eye = eyeRect;
        bool eh = CheckCollisionPointRec(m, eye);
        if (eh) setTip(4000 + id, eye, off ? "Show body" : "Hide body", nullptr);
        else if (hover) setTip(5000 + id, {L + 4, y - rowH, BW - 8, rowH}, "Click to select (Shift/Ctrl: add)", "Right-click for a menu: hide, show only this,\nexport, joint, colour...");
        if (hover && !eh && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (m_mode != Mode::Model) enterModel();
            if (!m_selBodies.count(id)) { m_selBodies = {id}; m_selectedFeature = -1; }
            dropPicks();
            m_selectedBody = id;
            openContextMenu();
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            if (eh) {
                if (off) m_hiddenBodies.erase(id); else m_hiddenBodies.insert(id);
                m_mouseUsed = true;
            } else if (hover) {
                bool add = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
                dropPicks();
                if (add) { if (!m_selBodies.erase(id)) m_selBodies.insert(id); }
                else m_selBodies = {id};
                m_selectedBody = id;
                m_selectedFeature = -1;
                if (m_mode != Mode::Model) enterModel();
                m_bodyPanel = !add;
                m_mouseUsed = true;
            }
        }
    };
    std::vector<int> loose;  // bodies that are in no component
    for (int id : m_build.bodyIds) if (!m_doc.componentOf(id)) loose.push_back(id);
    if ((!loose.empty() || m_doc.components.empty()) && header(1, "Bodies")) {
        for (int id : loose) bodyRow(2, id, m_doc.bodyName(id));
        if (loose.empty()) {
            text("(nothing yet)", rowX(2) + arrowW + 3, y + 4, 13, col::faint);
            y += rowH;
        }
    }

    // Components: each its own level with its bodies, and the components inside it, under it
    struct Inside { int body; std::vector<std::string> path; std::string name; };
    // `id`: the component's number, 0 = one that lies inside an inserted design. Returns whether it is folded out.
    auto groupRow = [&](int depth, const std::string& key, int id, const std::string& label, const std::vector<int>& bodies) {
        auto it = m_browserFolded.find(key);
        const bool folded = it != m_browserFolded.end() ? it->second : bodies.size() < 2 || id == 0 || m_doc.components.size() > 8;
        bool shown = false, selected = !bodies.empty();
        for (int b : bodies) { shown = shown || !m_hiddenBodies.count(b); selected = selected && m_selBodies.count(b); }
        const Component* c = m_doc.component(id);
        const float x0 = rowX(depth), y0 = y;
        bool hover = row(depth, c && c->fixed ? Icon::Lock : Icon::Component, label, selected || (c && m_mode == Mode::EditFeature && m_featureId == id), shown ? col::text : col::subtle, shown ? 1 : 0, folded ? 1 : 0);
        const Rectangle eye = eyeRect, tri = {x0 - 4, y0, arrowW + 3, rowH - 2};
        const bool eh = CheckCollisionPointRec(m, eye), th = CheckCollisionPointRec(m, tri);
        if (hover) m_browserGroup.insert(bodies.begin(), bodies.end());
        if (eh) setTip(7000 + 40 * depth + id, eye, shown ? "Hide component" : "Show component", nullptr);
        else if (hover && c) setTip(7500 + id, {L + 4, y0, BW - 8, rowH}, c->fixed ? "Locked in place" : "Click to select (Shift/Ctrl: add)", c->inserted ? "An inserted design. Double-click for its exact place,\nright-click for more: lock, insert another, open it..." : "Bodies that move as one.\nRight-click for more: lock, rename, joint...");
        auto selectAll = [&](bool add) {
            bool was = selected;
            dropPicks();
            if (!add) m_selBodies.clear();
            for (int b : bodies) if (add && was) m_selBodies.erase(b); else m_selBodies.insert(b);
            if (!bodies.empty()) m_selectedBody = bodies[0];
            m_selectedFeature = -1;
            m_bodyPanel = false;
        };
        if (hover && !eh && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (m_mode != Mode::Model) enterModel();
            if (!selected) selectAll(false);
            openContextMenu();
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed && (hover || th)) {
            m_mouseUsed = true;
            if (th) m_browserFolded[key] = !folded;
            else if (eh) for (int b : bodies) { if (shown) m_hiddenBodies.insert(b); else m_hiddenBodies.erase(b); }
            else {
                double now = GetTime();
                bool twice = c && now - m_lastClickTime < 0.4 && m_lastClickFeature == id;
                m_lastClickTime = now;
                m_lastClickFeature = c ? id : -1;
                if (twice && c->inserted) { later([this, id] { editFeature(id); }); return !folded; }
                bool add = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
                if (m_mode != Mode::Model) enterModel();
                selectAll(add);
            }
        }
        return !folded;
    };
    std::function<void(int, const std::string&, size_t, const std::vector<Inside>&)> level = [&](int depth, const std::string& key, size_t deep, const std::vector<Inside>& list) {
        for (const Inside& k : list) if (k.path.size() <= deep) bodyRow(depth, k.body, k.name);
        std::vector<std::string> subs;
        for (const Inside& k : list)
            if (k.path.size() > deep && std::find(subs.begin(), subs.end(), k.path[deep]) == subs.end()) subs.push_back(k.path[deep]);
        for (const std::string& name : subs) {
            std::vector<Inside> under;
            std::vector<int> bodies;
            for (const Inside& k : list) if (k.path.size() > deep && k.path[deep] == name) { under.push_back(k); bodies.push_back(k.body); }
            if (groupRow(depth, key + "/" + name, 0, name, bodies)) level(depth + 1, key + "/" + name, deep + 1, under);
        }
    };
    const std::vector<Component> shownComponents = m_doc.components;  // (a click may change the list)
    for (const Component& c : shownComponents) {
        std::vector<Inside> list;
        std::vector<int> bodies;
        const Feature* f = c.inserted ? m_doc.find(c.id) : nullptr;
        for (int b : c.bodies) {
            if (std::find(m_build.bodyIds.begin(), m_build.bodyIds.end(), b) == m_build.bodyIds.end()) continue;
            Inside k{b, {}, m_doc.bodyName(b)};
            if (f) for (const LinkPart& p : f->parts) if (p.body == b) k.path = p.path;
            list.push_back(k);
            bodies.push_back(b);
        }
        if (bodies.empty()) continue;  // (switched off, or later than the marker in the timeline)
        const std::string key = "#" + std::to_string(c.id);
        if (groupRow(1, key, c.id, c.name, bodies)) level(2, key, 0, list);
    }

    // Joints (hinges, turns, sliders) and the motion study
    std::vector<Feature*> joints;
    for (Feature& f : m_doc.features)
        if (f.type == FeatureType::Joint) joints.push_back(&f);
    auto featureClick = [&](Feature& f, bool hover, bool eh) {
        if (!IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || m_mouseUsed) return false;
        if (eh) {  // the check box: switch the joint off (suppress) or on
            m_mouseUsed = true;
            if (m_mode == Mode::EditFeature) finishFeature(true);
            beginChange();
            if (Feature* t = m_doc.find(f.id)) t->suppressed = !t->suppressed;
            rebuild();
            return true;
        }
        if (!hover) return false;
        m_mouseUsed = true;
        double now = GetTime();
        bool dbl = (now - m_lastClickTime < 0.4 && m_lastClickFeature == f.id);
        m_lastClickTime = now;
        m_lastClickFeature = f.id;
        if (dbl) { editFeature(f.id); return true; }
        if (m_mode == Mode::EditFeature) finishFeature(true);
        if (m_mode == Mode::Sketch) finishSketch();
        if (m_mode != Mode::Model) enterModel();
        m_selectedFeature = f.id;
        selectPart(std::max(1, f.body), false);
        m_selectedFeature = f.id;
        return true;
    };
    bool jointsOpen = header(1, "Joints", Icon::Joint);
    if (!jointsOpen) joints.clear();
    else if (joints.empty()) {
        text("(none: ASSEMBLE tab)", rowX(2) + arrowW + 3, y + 4, 13, col::faint);
        y += rowH;
    }
    static const char* kindName[4] = {"rigid", "turn", "slider", "hinge"};
    static const Icon kindIcon[4] = {Icon::Joint, Icon::Revolve, Icon::Move, Icon::Hinge};
    for (Feature* jf : joints) {
        Feature& f = *jf;
        int k = std::clamp(f.motion, 0, 3);
        std::string label = f.name + "  (" + kindName[k] + ")";
        bool hover = row(2, kindIcon[k], label, f.id == m_selectedFeature || f.id == m_featureId, f.suppressed ? col::subtle : col::text, f.suppressed ? 0 : 1);
        Rectangle eye = eyeRect;
        bool eh = CheckCollisionPointRec(m, eye);
        static std::string s_tip;
        if (eh) setTip(6000 + f.id, eye, f.suppressed ? "Switch the joint on" : "Switch the joint off (suppress)", nullptr);
        else if (hover) {
            s_tip = partName(std::max(1, f.body)) + " on " + partName(f.sourceId);
            if (const Feature* d = f.linkJoint >= 0 ? m_doc.find(f.linkJoint) : nullptr) s_tip += "\nDriven by " + d->name + " (ratio " + fmt(f.linkRatio) + ")";
            s_tip += "\nDouble-click to edit, right-click for more";
            setTip(6500 + f.id, {L + 4, y - rowH, BW - 8, rowH}, f.name.c_str(), s_tip.c_str());
        }
        if (hover && !eh && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (m_mode != Mode::Model) enterModel();
            m_selectedFeature = f.id;
            openContextMenu();
        }
        if (featureClick(f, hover, eh)) return;
    }
    if (header(1, "Motion", Icon::Motion)) {
        std::vector<const Feature*> moving = movingJoints(m_doc, m_build);
        std::string label = m_studyOpen ? "Motion study (open)" : "Motion study";
        bool hover = row(2, Icon::Motion, label, m_studyOpen, moving.empty() ? col::subtle : col::text);
        if (hover) setTip(6400, {L + 4, y - rowH, BW - 8, rowH}, "Motion study", moving.empty() ? "Nothing moves yet: add a Hinge, Turn or Slider\njoint (ASSEMBLE tab). Click for help." : "Click to open: sliders, Play and Gravity.");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            openMotionStudy(!m_studyOpen);
        }
        for (const Feature* j : moving) {
            std::string unit = j->motion == 2 ? " mm" : "\xC2\xB0";
            float v = jointValue(m_doc, *j, m_jointValues);
            std::string l2 = j->name + "  " + fmt(std::round(v)) + unit + (j->linkJoint >= 0 ? "  (linked)" : "");
            bool h2 = row(3, kindIcon[std::clamp(j->motion, 0, 3)], l2, false, col::subtle);
            if (h2) setTip(6700 + j->id, {L + 4, y - rowH, BW - 8, rowH}, j->name.c_str(), "Where it stands now. Drag its slider in the motion study.");
            if (h2 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
                m_mouseUsed = true;
                if (!m_studyOpen) openMotionStudy(true);
            }
        }
    }

    scissor.on = false;
    EndScissorMode();
    m_browserContentH = y + m_browserScroll - yStart;
    if (m_browserScroll > 0 || m_browserContentH > clipBottom - clipTop - 6) {
        // a thin scroll bar on the right
        float viewH = clipBottom - clipTop, frac = std::min(1.0f, viewH / std::max(1.0f, m_browserContentH + 6));
        float barH = std::max(20.0f, viewH * frac);
        float maxScroll = std::max(1.0f, m_browserContentH - (viewH - 6));
        float barY = clipTop + (viewH - barH) * std::clamp(m_browserScroll / maxScroll, 0.0f, 1.0f);
        DrawRectangle((int)(L + BW - 6), (int)barY, 3, (int)barH, col::faint);
    }
    m_browserH = headH + 12 + m_browserContentH;  // what it needs to show everything
}

// ---------------------------------------------------------------------------
// Bottom: timeline strip
// ---------------------------------------------------------------------------
void App::drawTimelineStrip() {
    m_stripHover = -1;
    int W = ui::screenWi(), H = ui::screenHi();
    float y = (float)H - kStatusH;
    DrawRectangle(0, (int)y, W, kStripH, col::strip);
    DrawLine(0, (int)y, W, (int)y, col::border);
    Vector2 m = GetMousePosition();

    // Step buttons: jump to the first / previous / next / last feature
    float x = 10;
    int selIndex = -1;
    for (size_t i = 0; i < m_doc.features.size(); i++)
        if (m_doc.features[i].id == m_selectedFeature) selIndex = (int)i;
    int n = (int)m_doc.features.size();
    for (int b = 0; b < 4; b++) {
        Rectangle r = {x, y + 8, 24, 24};
        int target = b == 0 ? 0 : b == 1 ? (selIndex < 0 ? n - 1 : selIndex - 1) : b == 2 ? (selIndex < 0 ? 0 : selIndex + 1) : n - 1;
        bool enabled = n > 0 && target >= 0 && target < n;
        bool over = CheckCollisionPointRec(m, r), hover = enabled && over;
        if (hover) box(r, 3, col::hover);
        if (over) hoverOutline(r, enabled);
        Color c = enabled ? (hover ? col::accent : col::subtle) : col::faint;
        float cx = r.x + 12, cy = r.y + 12;
        bool left = b < 2;
        float d = left ? -1.0f : 1.0f;
        if (b == 0 || b == 3) DrawRectangleV({cx + d * 5 - (left ? 1.5f : 0), cy - 5}, {1.6f, 10}, c);
        Vector2 t1 = {cx - d * 4, cy - 5}, t2 = {cx - d * 4, cy + 5}, t3 = {cx + d * 4, cy};
        DrawTriangle(t1, t2, t3, c);
        DrawTriangle(t1, t3, t2, c);
        static const char* tips[4] = {"First feature", "Previous feature", "Next feature", "Last feature"};
        if (over) setTip(900 + b, r, tips[b], nullptr, enabled ? "" : n == 0 ? "There are no features yet." : b == 1 ? "The first one is selected already." : "The last one is selected already.");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (m_mode == Mode::EditFeature) finishFeature(true);
            if (m_mode == Mode::Sketch) finishSketch();
            if (m_mode != Mode::Model) enterModel();
            m_selectedFeature = m_doc.features[target].id;
            return;
        }
        x += 26;
    }
    x += 16;
    DrawLine((int)x - 10, (int)y + 8, (int)x - 10, (int)y + kStripH - 8, col::border);
    float x0 = x;
    int marker = m_rollback >= 0 && m_rollback < n ? m_rollback : n;  // features from here on are rolled back
    int built = m_mode == Mode::EditFeature && m_builtUpTo >= 0 ? m_builtUpTo : n;  // and these are left out while one is edited
    // Dragging the end-of-history marker rolls the timeline back (or forward again)
    if (m_dragMarker) {
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_dragMarker = false;
        else {
            int want = std::clamp((int)std::lround((m.x - x0) / 31.0f), 0, n);
            int now = want >= n ? -1 : want;
            if (now != m_rollback) {
                if (m_mode == Mode::EditFeature) finishFeature(true);
                if (m_mode == Mode::Sketch) finishSketch();
                if (m_mode != Mode::Model) enterModel();
                m_rollback = now;
                rebuild();
                message(now < 0 ? "Timeline back at the end: everything is built" : "Rolled back: new features go in at the marker. Drag it to the end to see everything again.");
            }
            marker = m_rollback >= 0 ? m_rollback : n;
        }
    }
    const Feature* owner = pickOwner();
    for (size_t i = 0; i < m_doc.features.size(); i++) {
        const Feature& f = m_doc.features[i];
        if ((int)i == marker) x += 10;  // room for the marker
        // the icons stand on a track with a tick each
        DrawRectangle((int)x, (int)y + 37, 31, 1, col::subtle);
        DrawRectangle((int)x + 15, (int)y + 34, 1, 3, col::subtle);
        Rectangle r = {x, y + 3, 30, 29};
        bool hover = CheckCollisionPointRec(m, r) && !m_dragStepOn;
        bool sel = f.id == m_selectedFeature || f.id == m_featureId || f.id == m_sketchId || &f == owner;  // (a picked face shows the step that made it)
        bool err = i < m_build.errors.size() && !m_build.errors[i].empty();
        if (sel) { DrawRectangleRec(r, Fade(col::accent, 0.28f)); DrawRectangleLinesEx(r, 1.0f, col::accent); }
        else if (hover) DrawRectangleRec(r, col::hover);
        if (hover) { hoverOutline(r); m_stripHover = f.id; }
        const Color bad = problemColor((int)i);
        if (err) DrawRectangle((int)r.x + 3, (int)(r.y + r.height - 3), (int)r.width - 6, 3, bad);
        Icon ic = f.type == FeatureType::Sketch ? Icon::Sketch : f.type == FeatureType::Construct ? conIcon(f.conKind) : f.type == FeatureType::Extrude ? (f.cut ? Icon::Cut : Icon::Extrude)
                : f.type == FeatureType::Revolve ? Icon::Revolve : f.type == FeatureType::Pattern ? Icon::Pattern
                : f.type == FeatureType::Loft ? Icon::Loft : f.type == FeatureType::Hole ? Icon::Hole : f.type == FeatureType::Sweep ? Icon::Sweep
                : f.type == FeatureType::EdgeFillet ? (f.edgeChamfer ? Icon::Chamfer : Icon::Fillet)
                : f.type == FeatureType::BodyShell ? Icon::Shell : f.type == FeatureType::Move ? Icon::Move : f.type == FeatureType::Thread ? Icon::Thread : f.type == FeatureType::Combine ? Icon::Combine : f.type == FeatureType::Joint ? Icon::Joint : f.type == FeatureType::Import ? (!f.linkPath.empty() || !f.parts.empty() ? Icon::Component : f.meshSurfaces.empty() ? Icon::Mesh : Icon::InsertStep) : f.type == FeatureType::Split ? Icon::Split : f.type == FeatureType::Scale ? Icon::Scale : f.type == FeatureType::LayFlat ? Icon::LayFlat : f.type == FeatureType::PressPull ? Icon::PressPull : f.type == FeatureType::DeleteFace ? Icon::DeleteFace : f.type == FeatureType::Draft ? Icon::Draft : f.type == FeatureType::Thicken ? Icon::Thicken : f.type == FeatureType::Emboss ? Icon::Emboss : f.type == FeatureType::SplitFace ? Icon::SplitFace : f.type == FeatureType::ReplaceFace ? Icon::ReplaceFace : f.type == FeatureType::Web ? Icon::Web : f.type == FeatureType::Bounding ? Icon::Bounding : f.type == FeatureType::Coil ? Icon::Coil : f.type == FeatureType::Rib ? Icon::Rib : f.type == FeatureType::SheetMetal ? Icon::Sheet : f.type == FeatureType::Flange ? (f.hem ? Icon::Hem : Icon::Flange) : f.type == FeatureType::Unfold ? Icon::Unfold : f.type == FeatureType::Refold ? Icon::Refold : f.type == FeatureType::Bend ? Icon::Bend : f.type == FeatureType::Remove ? Icon::Bin : Icon::Mirror;
        icon(ic, {r.x + 4, r.y + 4, 22, 22}, err && !m_build.warning(i, f.id) ? col::error : (f.suppressed || (int)i >= std::min(marker, built)) ? col::faint : col::text);
        if (err && (m_build.warning(i, f.id) || m_build.lostEdges.count(f.id))) {  // it lost a face or edge it was made on: a warning sign on the icon
            float wx = r.x + r.width - 7, wy = r.y + 1;
            DrawTriangle({wx, wy}, {wx - 7, wy + 12}, {wx + 7, wy + 12}, bad);
            DrawRectangle((int)wx, (int)wy + 4, 1, 4, WHITE);
            DrawRectangle((int)wx, (int)wy + 9, 1, 1, WHITE);
        }
        if (f.suppressed) DrawLineEx({r.x + 4, r.y + r.height - 5}, {r.x + r.width - 4, r.y + 5}, 2.0f, col::error);  // crossed out
        if (hover) {
            std::string tipBody;
            if (f.type == FeatureType::Extrude) {
                tipBody = operationName(f) + ", " + fmt(f.distance) + " mm";
                tipBody[0] = (char)std::toupper((unsigned char)tipBody[0]);
            }
            if (f.type == FeatureType::Revolve) tipBody = fmt(f.angle) + " deg";
            if (f.type == FeatureType::Pattern) tipBody = std::to_string(f.count) + " copies";
            if (f.type == FeatureType::Construct) tipBody = con::toolName(f.conKind);
            if (f.type == FeatureType::Remove) tipBody = "Takes " + bodyNames(f.moveBodies) + " away. Delete this step to get it back";
            if (err) tipBody += (tipBody.empty() ? "" : "\n") + std::string(m_build.warning(i, f.id) ? "Warning: " : "Problem: ") + m_build.errors[i];
            if (f.suppressed) tipBody += (tipBody.empty() ? "" : "\n") + std::string("Suppressed: switched off, the part is built without it");
            tipBody += (tipBody.empty() ? "" : "\n") + std::string(f.type == FeatureType::Remove ? "Right-click for a menu (switch off, delete...)" : "Double-click to edit, right-click for a menu (edit, switch off, delete...)");
            setTip(1000 + f.id, r, f.name.c_str(), tipBody.c_str(), (int)i >= marker ? "Not built now: it comes after the timeline marker. Drag the marker past it."
                                                                    : (int)i >= built ? "Not shown while you edit an earlier step. It comes back when you press OK." : "");
        }
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (m_mode == Mode::EditFeature) finishFeature(true);
            if (m_mode == Mode::Sketch) finishSketch();
            if (m_mode != Mode::Model) enterModel();
            m_selectedFeature = f.id;
            m_selBodies.clear();
            openContextMenu();
            return;
        }
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            double now = GetTime();
            bool dbl = (now - m_lastClickTime < 0.4 && m_lastClickFeature == f.id);
            m_lastClickTime = now;
            m_lastClickFeature = f.id;
            if (dbl) { editFeature(f.id); return; }
            if (m_mode == Mode::EditFeature) finishFeature(true);
            if (m_mode == Mode::Sketch) finishSketch();
            if (m_mode != Mode::Model) enterModel();
            m_selectedFeature = f.id;
            m_dragStep = f.id;
            m_dragStepX = m.x;
            m_dragStepOn = false;
            m_dragStepTo = -1;
            return;
        }
        x += 31;
    }
    if (m_dragStep >= 0) dragStep(x0, y, m);
    if (m_doc.features.empty()) text("Your features will line up here.", x, y + 13, 13, col::faint);
    else {
        // End-of-history marker: drag it left to roll the timeline back
        float mx = marker >= n ? x + 3 : x0 + marker * 31 + 3;
        Rectangle grab = {mx - 6, y + 2, 15, (float)kStripH - 4};
        bool hover = CheckCollisionPointRec(m, grab);
        Color mc = m_dragMarker || hover ? col::accent : (marker < n ? col::accent : col::subtle);
        DrawRectangle((int)mx, (int)y + 6, 3, kStripH - 12, mc);
        DrawTriangle({mx - 4, y + 4}, {mx + 1.5f, y + 10}, {mx + 7, y + 4}, mc);
        if (hover) setTip(950, grab, "Timeline marker", "Drag left to roll back: the part is shown as it was at that point,\nand new features go in there. Drag to the end to see everything.");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) { m_mouseUsed = true; m_dragMarker = true; }
    }
}

// A step in the timeline is dragged to another place: a line shows where it goes in.
void App::dragStep(float x0, float y, Vector2 m) {
    const int at = m_doc.indexOf(m_dragStep), n = (int)m_doc.features.size();
    if (at < 0 || IsKeyPressed(KEY_ESCAPE)) { m_dragStep = -1; return; }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        if (std::fabs(m.x - m_dragStepX) > 8) m_dragStepOn = true;
        if (!m_dragStepOn) return;
        const int gap = std::clamp((int)std::lround((m.x - x0) / 31.0f), 0, n);  // between which two
        const int to = gap > at ? gap - 1 : gap;
        if (to != m_dragStepTo) {
            m_dragStepTo = to;
            Document probe = m_doc;
            m_dragStepWhy = m_rollback >= 0 ? "Drag the timeline marker back to the end first" : moveStep(probe, m_dragStep, to);
        }
        if (to == at) return;
        const Color c = m_dragStepWhy.empty() ? col::accent : col::error;
        const float x = x0 + gap * 31 - 1;
        DrawRectangle((int)x, (int)y + 2, 3, 32, c);
        const std::string t = m_dragStepWhy.empty() ? "Move " + m_doc.features[at].name + " here" : m_dragStepWhy;
        const float w = textWidth(t, 13) + 16, bx = std::clamp(m.x - w / 2, 4.0f, std::max(4.0f, ui::screenW() - w - 4));
        DrawRectangleRec({bx, y - 30, w, 24}, col::tooltip);
        text(t, bx + 8, y - 25, 13, m_dragStepWhy.empty() ? col::tooltipText : col::tooltipWarn);
        return;
    }
    const int id = m_dragStep, to = m_dragStepTo;
    const bool on = m_dragStepOn;
    m_dragStep = -1;
    m_dragStepOn = false;
    if (on && to >= 0 && to != at) moveFeatureTo(id, to);
}

// ---------------------------------------------------------------------------
// Drop-down menu under a toolbar group title
// ---------------------------------------------------------------------------
static const int kMenuTip = 90000;  // tooltip ids of menu lines: the only ones shown while a menu is open

constexpr float kMenuLineH = 9;  // the line between two categories in a menu, with its space

float App::menuRowH() const {
    int lines = 0;
    for (const MenuItem& it : m_menuItems) lines += it.line;
    const float room = ui::screenH() - (toolMenuOpen() ? kToolbarH : kAppBarH) - 12 - lines * kMenuLineH;
    return std::clamp(std::floor(room / std::max<size_t>(1, m_menuItems.size())), 15.0f, toolMenuOpen() ? 24.0f : 30.0f);
}

std::vector<float> App::menuRows() const {
    std::vector<float> top;
    float y = 4;
    for (const MenuItem& it : m_menuItems) {
        if (it.line) y += kMenuLineH;
        top.push_back(y);
        y += menuRowH();
    }
    top.push_back(y + 4);
    return top;
}

void App::drawMenu() {
    if (m_menuOpen < 0) return;
    if (IsKeyPressed(KEY_ESCAPE)) { m_menuOpen = -1; return; }
    const bool drop = m_menuOpen == 98;  // the list of a row in a dialog
    const bool tools = toolMenuOpen();
    const std::vector<float> rows = menuRows();
    const float rowH = menuRowH(), w = drop ? m_menuRect.width : 250, h = rows.back();
    // Icon size, where it and the text start, and the text's height in the row
    const float is = std::min(rowH - 2, drop ? 16.0f : tools ? 15.0f : 20.0f), ix = drop ? 5.0f : 10.0f, tx = drop ? 26.0f : tools ? 34.0f : 40.0f, ty = std::floor((rowH - 14) / 2);
    Rectangle r = {m_menuRect.x, m_menuOpen == 90 || m_menuOpen == 91 || m_menuOpen == 92 || m_menuOpen == 95 ? (float)kAppBarH : (float)kToolbarH - 1, w, h};
    if (m_menuOpen == 93 || m_menuOpen == 96) {  // right-click menu: at the mouse, kept on screen
        r.y = m_menuOpen == 96 ? m_menuY : m_ctxPos.y;
        if (r.y + h > ui::screenH() - 4) r.y = std::max((float)(m_menuOpen == 96 ? kAppBarH : kToolbarH), ui::screenH() - 4 - h);
    }
    if (drop) r.y = m_menuY + h > ui::screenH() - 4 ? std::max(4.0f, m_menuY - 24 - h) : m_menuY;
    if (!drop) r.x = std::max(4.0f, std::min(r.x, ui::screenWi() - 4 - w));
    m_menuRect = r;
    DrawRectangle((int)r.x + 2, (int)r.y + 3, (int)w, (int)h, col::shadow);
    DrawRectangleRec(r, col::dialog);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    Vector2 m = GetMousePosition();
    bool clicked = IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_menuClickTaken;
    for (const MenuItem& it : m_menuItems) {
        const float y = r.y + rows[&it - m_menuItems.data()];
        if (it.line) DrawRectangle((int)r.x + 1, (int)(y - kMenuLineH / 2), (int)w - 2, 1, col::border);
        Rectangle row = {r.x + 1, y, w - 2, rowH};
        bool over = CheckCollisionPointRec(m, row), hover = it.enabled && over;
        if (drop) {  // one marked line, moved by the mouse and by the arrow keys
            const int at = (int)(&it - m_menuItems.data());
            if (hover && (GetMouseDelta().x != 0 || GetMouseDelta().y != 0 || clicked)) m_dropRow = at;
            hover = at == m_dropRow;
        }
        if (hover) DrawRectangleRec(row, col::accentSoft);
        else if (it.active) DrawRectangleRec(row, col::hover);
        if (const size_t nl = it.tip.find('\n'); over && ((!it.enabled && !it.why.empty()) || !it.tip.empty()))
            setTip(kMenuTip + (int)(&it - m_menuItems.data()), row, it.tip.empty() ? it.label.c_str() : it.tip.substr(0, nl).c_str(), nl == std::string::npos ? nullptr : it.tip.c_str() + nl + 1, it.enabled ? "" : it.why);
        bool pic = true;
        if (drop) choiceIcon(it.label, pic);
        if (pic) icon(it.icon, {row.x + ix, y + (rowH - is) / 2, is, is}, it.enabled ? col::text : col::faint);
        text(it.label, row.x + (pic ? tx : 7), y + ty, 13, hover ? col::onAccent : it.enabled ? col::text : col::faint);
        if (!it.shortcut.empty()) {
            float sw = textWidth(it.shortcut, 12);
            text(it.shortcut, row.x + row.width - sw - 12, y + ty + 1, 12, hover ? col::onAccent : col::subtle);
        }
        if (hover && over && clicked) {  // (normally handled at the start of draw())
            m_menuPick = it.id;
            m_menuOpen = -1;
            m_mouseUsed = true;
            return;
        }
    }
    // A click anywhere else closes it (the toolbar handles clicks on its own titles).
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed && !CheckCollisionPointRec(m, r)) m_menuOpen = -1;
    if ((m_menuOpen == 93 || m_menuOpen == 96) && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !CheckCollisionPointRec(m, r)) m_menuOpen = -1;
}

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Bottom of the 3D view: a small floating toolbar for the view
// ---------------------------------------------------------------------------
void App::drawNavBar() {
    m_viewBarTop = ui::screenH() - kStatusH - (theme.navBar ? 46 : 0) - 2;
    if (!theme.navBar) { m_navRect = {}; return; }
    const int H = ui::screenHi();
    bool sketching = m_mode == Mode::Sketch;
    int count = sketching ? 12 : 11;
    float bs = 30, gap = 2, sep = 12;
    float w = count * (bs + gap) + 2 * sep + 12;
    const float y = (float)H - kStatusH - 46;
    float x = viewMiddle(y, w);
    m_navRect = {x, y, w, bs + 8};
    box({x + 1, y + 3, w, bs + 8}, 3, col::shadow);
    box(m_navRect, 3, col::overlay);
    x += 6;
    auto btn = [&](int id, Icon ic, const char* tip, bool active) {
        bool r = iconButton(id, {x, y + 4, bs, bs}, (int)ic, nullptr, tip, active);
        x += bs + gap;
        return r;
    };
    auto separator = [&]() {
        DrawLine((int)(x + sep / 2 - 1), (int)y + 8, (int)(x + sep / 2 - 1), (int)(y + bs), col::border);
        x += sep;
    };
    if (btn(800, Icon::Orbit, "Orbit\nRight-drag in the view to orbit (or Shift and middle-drag),\nmiddle-drag to pan. The wheel zooms to the mouse.", false))
        message("Right-drag to orbit, middle-drag to pan, wheel to zoom");
    if (btn(801, Icon::ZoomIn, "Zoom in  (wheel)", false)) m_orbit.zoom(0.8f);
    if (btn(802, Icon::ZoomOut, "Zoom out  (wheel)", false)) m_orbit.zoom(1.25f);
    if (btn(803, Icon::Fit, "Fit  (F6)", false)) fitView();
    separator();
    if (btn(804, Icon::Home, "Home view  (0)", false)) setStandardView(0, true);
    if (sketching && btn(805, Icon::LookAt, "Look at the sketch", false))
        if (Feature* sk = currentSketch()) lookAt(sk->plane);
    separator();
    if (btn(806, Icon::Grid, m_showGrid ? "Hide the grid" : "Show the grid", m_showGrid)) { m_showGrid = !m_showGrid; saveSettings(); }
    if (btn(807, Icon::Edges, m_showEdges ? "Shaded without edges" : "Shaded with edges", m_showEdges)) { m_showEdges = !m_showEdges; saveSettings(); }
    if (btn(809, Icon::XRay, m_xray ? "Solid view" : "See-through view  (X-ray)\nShows hidden edges and what is inside.", m_xray)) m_xray = !m_xray;
    if (btn(810, Icon::Ortho, m_orbit.orthoChosen() ? "Perspective view" : "Orthographic view\nNo perspective: parallel lines stay parallel,\nlike a technical drawing.", m_orbit.orthoChosen())) { m_orbit.setOrtho(!m_orbit.orthoChosen()); saveSettings(); }
    if (btn(811, Icon::Explode, m_explodeOn ? "Close the exploded view" : "Exploded view\nPushes the bodies apart to see how they fit together.\nView only: nothing in the design moves.", m_explodeOn)) m_explodeOn = !m_explodeOn;
    if (btn(808, Icon::Section, m_section ? "Close the section view" : "Section view\nCut the part open on screen to see inside.", m_section)) m_section = !m_section;
}

// ---------------------------------------------------------------------------
// View cube (top right): click a side, an edge or a corner to look from there, drag it to turn the view
// ---------------------------------------------------------------------------
namespace {
struct CubeFace { Vector3 n; const char* label; };
const CubeFace kCubeFaces[6] = {{{0, 1, 0}, "TOP"}, {{0, -1, 0}, "BOTTOM"}, {{0, 0, 1}, "FRONT"},
                                {{0, 0, -1}, "BACK"}, {{1, 0, 0}, "RIGHT"}, {{-1, 0, 0}, "LEFT"}};
const Color kCubeAxes[3] = {{225, 75, 65, 255}, {110, 200, 90, 255}, {80, 140, 240, 255}};
constexpr float kCubeRim = 0.68f;  // from here to 1 belongs to the edge
}  // namespace

void App::updateViewCube(const Camera3D& cam, Rectangle area) {
    const Vector2 mouse = GetMousePosition();
    const float degrees = 0.8f * m_orbit.orbitSpeed;  // per pixel: about as if the cube itself was under the finger

    if (m_cubeTurn.start >= 0) {
        CubeTurn& t = m_cubeTurn;
        const bool moved = std::fabs(m_orbit.yaw() - t.yaw) > 0.01f || std::fabs(m_orbit.pitch() - t.pitch) > 0.1f;  // something else turned the view
        if (moved || m_cubeHeld) t.start = -1;
        else {
            float k = std::min(1.0f, (float)(GetTime() - t.start) / 0.25f);
            if (k >= 1) t.start = -1;
            k = k * k * (3 - 2 * k);
            t.yaw = t.yaw0 + (t.yaw1 - t.yaw0) * k;
            t.pitch = t.pitch0 + (t.pitch1 - t.pitch0) * k;
            m_orbit.setView(m_orbit.target(), t.yaw, t.pitch, m_orbit.distance());
        }
    }

    m_cubeHover = {};
    const bool covered = m_modal != Modal::None || m_menuOpen >= 0 || m_cmdOpen || m_exportOpen ||
                         (m_settingsOpen && CheckCollisionPointRec(mouse, m_settingsRect)) || (m_historyOpen && CheckCollisionPointRec(mouse, m_historyRect));
    if (covered) { m_cubeHeld = false; return; }
    if (CheckCollisionPointRec(mouse, area) && !m_cubeDragged) {
        const Ray ray = GetScreenToWorldRayEx({(mouse.x - area.x) * 2, (mouse.y - area.y) * 2}, cam, kCubeSize * 2, kCubeSize * 2);
        for (const CubeFace& f : kCubeFaces) {
            const float along = Vector3DotProduct(ray.direction, f.n);
            if (along >= 0) continue;  // seen from behind
            const Vector3 p = Vector3Add(ray.position, Vector3Scale(ray.direction, (1.0f - Vector3DotProduct(ray.position, f.n)) / along));
            if (std::fabs(p.x) > 1.001f || std::fabs(p.y) > 1.001f || std::fabs(p.z) > 1.001f) continue;
            auto side = [](float v) { return v > kCubeRim ? 1.0f : v < -kCubeRim ? -1.0f : 0.0f; };
            m_cubeHover = {side(p.x), side(p.y), side(p.z)};
        }
    }
    const Vector3 at = m_cubeHover;
    const bool any = at.x != 0 || at.y != 0 || at.z != 0;
    if (any && !m_cubeHeld) {
        std::string name;
        for (const CubeFace& f : kCubeFaces)
            if (Vector3DotProduct(f.n, at) > 0) name += (name.empty() ? "" : " / ") + std::string(f.label);
        setTip(500 + (int)(at.x + 1) * 9 + (int)(at.y + 1) * 3 + (int)(at.z + 1), area, name.c_str(), "Click to look from here, drag to turn the view");
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_cubeHeld = true;
            m_cubeDragged = false;
            m_cubeFrom = mouse;
        }
    }
    if (!m_cubeHeld) return;
    m_mouseUsed = true;
    if (!m_cubeDragged && Vector2Distance(mouse, m_cubeFrom) > 4) m_cubeDragged = true;
    if (m_cubeDragged) {
        m_orbit.setView(m_orbit.target(), m_orbit.yaw() - (mouse.x - m_cubeFrom.x) * degrees, m_orbit.pitch() + (mouse.y - m_cubeFrom.y) * degrees, m_orbit.distance());
        m_cubeFrom = mouse;
    }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return;
    if (!m_cubeDragged && any) {
        // from the top and the bottom the part lies square on the screen, turned as little as possible
        float yaw = at.x == 0 && at.z == 0 ? std::round(m_orbit.yaw() / 90) * 90 : std::atan2(at.x, at.z) * RAD2DEG;
        yaw = m_orbit.yaw() + std::remainder(yaw - m_orbit.yaw(), 360.0f);  // the short way round
        const float pitch = std::atan2(at.y, std::hypot(at.x, at.z)) * RAD2DEG;
        m_cubeTurn = {GetTime(), m_orbit.yaw(), m_orbit.pitch(), yaw, pitch, m_orbit.yaw(), m_orbit.pitch()};
    }
    m_cubeHeld = m_cubeDragged = false;
}

void App::drawViewCube() {
    auto cubeCamera = [&] {
        const Camera3D& main = m_orbit.camera();
        Camera3D cam{};
        cam.position = Vector3Scale(Vector3Normalize(Vector3Subtract(main.position, main.target)), 7.8f);
        cam.up = {0, 1, 0};
        cam.fovy = 30;
        cam.projection = CAMERA_PERSPECTIVE;
        return cam;
    };
    updateViewCube(cubeCamera(), cubeRect());
    const Camera3D cam = cubeCamera();
    const Vector3 dir = Vector3Normalize(cam.position);

    BeginTextureMode(m_cube);
    ClearBackground(BLANK);
    BeginMode3D(cam);
    // X red, Y green, Z blue along the edges of the cube
    const Vector3 corner = {-1.1f, -1.1f, 1.1f};
    for (int k = 0; k < 3; k++) {
        const Vector3 way = userAxis(k), out = Vector3Subtract(corner, Vector3Scale(way, Vector3DotProduct(corner, way)));
        const Vector3 letter = Vector3Add(corner, Vector3Add(Vector3Scale(way, 2.45f), Vector3Scale(out, 0.08f)));
        DrawCylinderEx(corner, Vector3Add(corner, Vector3Scale(way, 2.2f)), 0.035f, 0.035f, 6, kCubeAxes[k]);
        const Ray toEye = {letter, Vector3Normalize(Vector3Subtract(cam.position, letter))};
        const bool behind = GetRayCollisionBox(toEye, {{-1, -1, -1}, {1, 1, 1}}).hit;
        m_cubeLetters[k] = behind ? Vector2{-999, 0} : GetWorldToScreenEx(letter, cam, kCubeSize, kCubeSize);
    }
    for (int i = 0; i < 6; i++) {
        Vector3 n = kCubeFaces[i].n;
        Vector3 u = std::fabs(n.y) > 0.5f ? Vector3{1, 0, 0} : Vector3{0, 1, 0};
        Vector3 v = Vector3CrossProduct(n, u);
        Vector3 c = n;
        Vector3 a = Vector3Add(c, Vector3Add(Vector3Scale(u, -1), Vector3Scale(v, -1)));
        Vector3 b = Vector3Add(c, Vector3Add(Vector3Scale(u, 1), Vector3Scale(v, -1)));
        Vector3 cc = Vector3Add(c, Vector3Add(Vector3Scale(u, 1), Vector3Scale(v, 1)));
        Vector3 d = Vector3Add(c, Vector3Add(Vector3Scale(u, -1), Vector3Scale(v, 1)));
        float shade = 0.80f + 0.20f * std::max(0.0f, Vector3DotProduct(n, dir));
        Color fc = {(unsigned char)(col::cubeFace.r * shade), (unsigned char)(col::cubeFace.g * shade), (unsigned char)(col::cubeFace.b * shade), 255};
        rlDisableBackfaceCulling();
        DrawTriangle3D(a, b, cc, fc);
        DrawTriangle3D(a, cc, d, fc);
        if (Vector3DotProduct(n, m_cubeHover) > 0) {  // the part of this side that a click is about
            auto from = [&](Vector3 axis) { const float on = Vector3DotProduct(axis, m_cubeHover); return on > 0 ? kCubeRim : on < 0 ? -1.0f : -kCubeRim; };
            auto to = [&](Vector3 axis) { const float on = Vector3DotProduct(axis, m_cubeHover); return on > 0 ? 1.0f : on < 0 ? -kCubeRim : kCubeRim; };
            auto at = [&](float x, float y) { return Vector3Add(Vector3Scale(n, 1.002f), Vector3Add(Vector3Scale(u, x), Vector3Scale(v, y))); };
            const Vector3 p = at(from(u), from(v)), q = at(to(u), from(v)), r = at(to(u), to(v)), w = at(from(u), to(v));
            DrawTriangle3D(p, q, r, col::cubeHover);
            DrawTriangle3D(p, r, w, col::cubeHover);
        }
        rlDrawRenderBatchActive();
        rlEnableBackfaceCulling();
        Color ec = col::cubeEdge;
        DrawLine3D(a, b, ec); DrawLine3D(b, cc, ec); DrawLine3D(cc, d, ec); DrawLine3D(d, a, ec);
    }
    // The names are painted on the sides, so they turn and lean with the cube
    const int size = 22;
    const float scale = 1.6f / textWidth("BOTTOM", size, Weight::Bold);  // the longest one nearly fills its side
    rlDisableBackfaceCulling();
    for (const CubeFace& f : kCubeFaces) {
        const float facing = Vector3DotProduct(f.n, Vector3Subtract(cam.position, f.n));
        if (facing <= 0) continue;  // on the far side
        const Vector3 up = f.n.y > 0.5f ? Vector3{0, 0, -1} : f.n.y < -0.5f ? Vector3{0, 0, 1} : Vector3{0, 1, 0};
        const Vector3 right = Vector3CrossProduct(up, f.n), at = Vector3Scale(f.n, 1.004f);  // just off the side, so the side doesn't cover it
        const Matrix onSide = {right.x, -up.x, f.n.x, at.x,
                               right.y, -up.y, f.n.y, at.y,
                               right.z, -up.z, f.n.z, at.z,
                               0,       0,     0,     1};
        rlPushMatrix();
        rlMultMatrixf(MatrixToFloat(onSide));
        rlScalef(scale, scale, 0);  // 0: raylib gives flat drawing a depth of its own
        const Vector2 half = {textWidth(f.label, size, Weight::Bold) / 2, size / 2.0f};
        DrawTextEx(ui::font(size, Weight::Bold), f.label, {-half.x, -half.y}, (float)size, 0, col::cubeText);
        rlPopMatrix();
    }
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    EndMode3D();
    EndTextureMode();
}

void App::drawTooltip() {
    if (m_tipId != m_tipIdLast) {
        m_tipStart  = GetTime();
        m_tipIdLast = m_tipId;
    }
    const bool ofMenu = m_tipId >= kMenuTip;
    if ((m_menuOpen >= 0 && !ofMenu) || m_cmdOpen) return;  // it would cover the open menu, or the search box
    // the ribbon's come later and under the whole ribbon: they must not hide the buttons beside the mouse
    const bool ofRibbon = !m_home && !ofMenu && m_tipRect.y >= kAppBarH && m_tipRect.y + m_tipRect.height <= kToolbarH + 1;
    if (m_tipId < 0 || GetTime() - m_tipStart < (ofRibbon ? 1.0 : 0.45)) return;
    // Split "Title\nmore lines"
    // (the reason a tool is grey comes right under its name)
    std::vector<std::string> lines;
    std::string all = m_tipTitle + (m_tipBody.empty() ? "" : "\n" + m_tipBody), cur;
    for (char c : all) {
        if (c == '\n') { lines.push_back(cur); cur.clear(); }
        else cur += c;
    }
    lines.push_back(cur);
    size_t whyEnd = 1;  // lines 1 .. whyEnd - 1 are the reason
    if (!m_tipWhy.empty()) {
        std::vector<std::string> why;
        std::istringstream words(m_tipWhy);
        std::string line, word;
        while (words >> word) {
            if (!line.empty() && textWidth(line + " " + word, 13) > 320) { why.push_back(line); line.clear(); }
            line += (line.empty() ? "" : " ") + word;
        }
        why.push_back(line);
        lines.insert(lines.begin() + 1, why.begin(), why.end());
        whyEnd += why.size();
    }
    float w = 0;
    for (size_t i = 0; i < lines.size(); i++) w = std::max(w, textWidth(lines[i], 13, i == 0 ? Weight::Bold : Weight::Regular));
    float h = lines.size() * 18.0f + 12;
    float x = m_tipRect.x, y = m_tipRect.y + m_tipRect.height + 6;
    if (x + w + 20 > ui::screenWi()) x = ui::screenWi() - w - 24;
    if (ofRibbon) y = kToolbarH + 4.0f;
    if (y + h > ui::screenHi()) y = m_tipRect.y - h - 6;
    if (ofMenu) {  // beside the menu, so its other lines stay readable
        x = m_tipRect.x + m_tipRect.width + 6;
        if (x + w + 20 > ui::screenWi()) x = m_tipRect.x - w - 26;
        y = std::min(m_tipRect.y, ui::screenH() - h - 4);
    }
    DrawRectangleRec({x, y, w + 20, h}, col::tooltip);
    DrawRectangleLinesEx({x, y, w + 20, h}, 1.0f, col::subtle);
    for (size_t i = 0; i < lines.size(); i++)
        text(lines[i], x + 10, y + 6 + i * 18.0f, 13, i > 0 && i < whyEnd ? col::tooltipWarn : col::tooltipText, i == 0 ? Weight::Bold : Weight::Regular);
}

void App::drawProperties() {
    if (!panelVisible()) return;
    int W = ui::screenWi();
    // at the right edge, under the view cube; one too tall for that goes up, and the cube moves aside
    float x = (float)(W - kPanelW), under = (float)kToolbarH + 8 + kCubeSize + 6, top = (float)kToolbarH + 8;
    const float bottom = (float)ui::screenH() - kStatusH - 8;
    float y = std::max(top, std::min(under, bottom - m_dialogH));
    m_dialogBesideCube = y < under;
    if (m_dialogBesideCube) y = top;
    m_dialogRect = {x, y, (float)kPanelW, std::min(m_dialogH, std::max(160.0f, bottom - y))};
    m_dialogOver = std::max(0.0f, m_dialogH - m_dialogRect.height);
    if (m_dialogOver > 0 && CheckCollisionPointRec(GetMousePosition(), m_dialogRect)) m_dialogScroll -= GetMouseWheelMove() * 44;
    m_dialogScroll = std::clamp(m_dialogScroll, 0.0f, m_dialogOver);
    m_dialogNeeds = 0;
    box(m_dialogRect, 3, col::dialog);
    boxLines(m_dialogRect, 3, 1.0f, col::border);
    m_panelY = y + 40;
    m_numbersShown.clear();
    const int typing = m_focusField;
    drawPropertiesBody(x);
    if (m_panelClipped) { m_dialogNeeds = m_panelY + m_dialogScroll - y; endPanelScroll(); }
    if (m_mode == Mode::EditFeature && typing >= 0 && IsKeyPressed(KEY_TAB))  // the next number of the dialog (Shift: the one before)
        for (size_t k = 0, n = m_numbersShown.size(); k < n; k++)
            if (m_numbersShown[k].first == typing) {
                const auto& [id, value] = m_numbersShown[(k + (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) ? n - 1 : 1)) % n];
                focusNumber(id, *value);
                if (toolOpen() == ToolKind::Move) m_toolActive = id;
                break;
            }
    if (m_menuPick >= 8000 && m_menuPick < 8100) m_menuPick = -1;  // its row is gone
    const float h = m_dialogOver > 0 ? m_dialogNeeds + 46 : m_panelY - y + 6;
    if (h > 60) m_dialogH = h;
}

// In a fillet's or shell's window: what to do about picks that are gone from the part (the reason is in the error below).
void App::panelLostPicks(Feature& f) {
    auto gone = m_build.lostEdges.find(f.id);
    if (gone == m_build.lostEdges.end()) return;
    bool faces = f.type != FeatureType::EdgeFillet;
    int n = faces ? (int)gone->second.size() : edgeCount(gone->second);
    std::string t = std::to_string(n) + (faces ? (n == 1 ? " face is" : " faces are") : (n == 1 ? " edge is" : " edges are")) +
                    " gone from the part (red). Click the new " + (faces ? "face" : "edge") + " to use that instead.";
    panelText(t.c_str(), kError);
    if (panelButton(n == 1 ? "Forget the lost one" : "Forget the lost ones")) { dropLostPicks(f); m_dirty = true; rebuild(); }
}

// Where an inserted design stands
void App::componentPlace(Feature& f) {
    panelNumber(1, "X (mm)", f.move.x);
    panelNumber(2, "Y (mm)", f.move.z);
    panelNumber(3, "Z (mm, up)", f.move.y);
    int axis = swapUpAxis(f.moveAxis);
    if (panelChoice("Turn around", {"X", "Y", "Z (up)"}, axis)) { setUserAxis(f, axis); m_dirty = true; rebuild(); }
    panelNumber(4, "Angle", f.angle);
    if (const Component* c = m_doc.component(f.id))
        if (int fixed = c->fixed ? 1 : 0; panelToggle("In place", "Free", "Locked", fixed)) lockComponent(f.id);
}

// What else an extrude can do: taper, twist, rounded ends, hollow
void App::panelExtrudeMore(Feature* f) {
    if (f->thin > 0) {
        panelNumber(29, "Wall thickness", f->thin);
        if (f->thin < 0.05f) f->thin = 0.05f;
    }
    panelNumber(3, "Taper (deg)", f->taper);
    if (!f->primitive && !panelMore(*f, "More (twist, edges, shell)")) return;
    panelNumber(105, "Twist (deg)", f->twist);
    if (panelNumber(106, "End size (%)", f->endScale) && f->endScale < 0) f->endScale = 0;
    if (panelNumber(107, "Wrap round radius", f->wrapRadius) && f->wrapRadius < 0) f->wrapRadius = 0;
    if (panelNumber(109, "Grip pattern depth", f->knurl) && f->knurl < 0) f->knurl = 0;
    if (f->knurl > 0) {
        int ks = f->knurlStraight ? 1 : 0;
        if (panelToggle("Grip style", "Diamonds", "Ribs", ks)) { f->knurlStraight = ks == 1; m_dirty = true; rebuild(); }
    }
    if (f->wrapRadius > 0) {
        int wa = f->wrapAxis;
        if (panelChoice("  Cylinder along", {"Sketch Y", "Sketch X"}, wa)) { f->wrapAxis = wa; rebuild(); }
    }
    int ee = f->endEdge;
    if (panelChoice("End edges", {"None", "Round", "Bevel"}, ee)) { f->endEdge = ee; rebuild(); }
    if (f->endEdge) panelNumber(4, f->endEdge == 1 ? "  Radius" : "  Size", f->endSize);
    int se = f->startEdge;
    if (panelChoice("Start edges", {"None", "Round", "Bevel"}, se)) { f->startEdge = se; rebuild(); }
    if (f->startEdge) panelNumber(5, f->startEdge == 1 ? "  Radius" : "  Size", f->startSize);
    int sh = f->shell ? 1 : 0;
    if (f->thin <= 0 && panelToggle("Shell", "Solid", "Hollow", sh)) { f->shell = sh == 1; rebuild(); }
    if (f->shell) {
        panelNumber(6, "  Wall", f->wall);
        int open = f->shellOpenEnd ? 0 : 1;
        if (panelToggle("  End", "Open", "Closed", open)) { f->shellOpenEnd = open == 0; rebuild(); }
        int openS = f->shellOpenStart ? 0 : 1;
        if (panelToggle("  Start", "Open", "Closed", openS)) { f->shellOpenStart = openS == 0; rebuild(); }
    }
}

void App::drawPropertiesBody(float x) {
    int W = ui::screenWi();
    (void)W;

    switch (m_mode) {
    case Mode::PickPlane: {
        const Feature* moving = m_doc.find(m_replaceSketch);
        beginPanel(x, kToolbarH, kPanelW, moving ? "Place sketch" : m_sketchImport.empty() ? "New sketch" : "Import drawing");
        std::string what = moving ? "Click the face or plane that " + moving->name + " should sit on. The part is shown as it was before that sketch."
                         : !m_sketchImport.empty() ? "Where should " + lib::fileName(m_sketchImport) + " lie? Click a coloured plane, a construction plane, or a flat face of your part."
                                  : "Click one of the coloured planes, a construction plane, or a flat face of your part, to sketch on it.";
        panelText(what.c_str(), kSubtle);
        if (panelButton("Top (ground)")) { placeSketch(topPlane(), "Top"); return; }
        if (panelButton("Front")) { placeSketch(frontPlane(), "Front"); return; }
        if (panelButton("Right")) { placeSketch(rightPlane(), "Right"); return; }
        m_panelY += 10;
        if (panelButton("Cancel")) enterModel();
        break;
    }
    case Mode::PickProfile: {
        if (isSheetFeature(m_newFeatureType)) { drawSheetPickPanel(x); break; }
        beginPanel(x, kToolbarH, kPanelW, m_newFeatureType == FeatureType::Extrude ? "Extrude"
                                          : m_newFeatureType == FeatureType::Loft ? "Loft"
                                          : m_newFeatureType == FeatureType::Thread ? "Thread"
                                          : m_newFeatureType == FeatureType::Coil ? "Coil"
                                          : m_newFeatureType == FeatureType::Rib ? "Rib"
                                          : m_newFeatureType == FeatureType::Sweep ? (m_newPipe ? "Pipe" : "Sweep") : "Revolve");
        if (m_newFeatureType == FeatureType::Sweep && m_newPipe) {
            panelText("Click a path: a line, arcs, a spline or an outline. A round pipe follows it.", kText);
            panelText("Set its width and wall afterwards (wall 0 = solid rod).", kSubtle);
            if (panelButton("Cancel")) enterModel();
            break;
        }
        if (m_newFeatureType == FeatureType::Sweep) {
            panelText(m_loftFirstSketch < 0 ? "Click the shape to sweep (a closed shape)." : "Now click the path: a line, arcs or an outline in another sketch.", kText);
            panelText("Tip: draw the shape on a plane across the start of the path, e.g. the path on Top and a circle on Front at the path's first point.", kSubtle);
            if (panelButton("Cancel")) enterModel();
            break;
        }
        if (m_newFeatureType == FeatureType::Rib) {
            panelText("Click an open line in a sketch. The rib fills the space between the line and the part.", kText);
            panelText("Tip: for an L bracket, sketch on the plane through the middle of it and draw one line across the inside corner.", kSubtle);
            if (panelButton("Cancel")) enterModel();
            break;
        }
        if (m_newFeatureType == FeatureType::Coil) {
            panelText("Click a circle in a sketch. The coil winds around it, starting on the sketch.", kText);
            panelText("Tip: for a spring, draw the circle on the Top plane. Set turns, pitch (rise per turn) and wire thickness after.", kSubtle);
            if (panelButton("Cancel")) enterModel();
            break;
        }
        if (m_newFeatureType == FeatureType::Thread) {
            panelText("Click a circle in a sketch. Its diameter is the thread size (8 = M8).", kText);
            panelText("Bolt: extrude the circle into a rod first, then thread it. Nut: draw the circle on solid material (no hole needed): the thread cuts its own hole.", kSubtle);
            if (panelButton("Cancel")) enterModel();
            break;
        }
        if (m_newFeatureType == FeatureType::Loft) {
            panelText(m_loftFirstSketch < 0 ? "Click the first shape." : "Now click the second shape, in another sketch.", kText);
            panelText("Tip: make a sketch, set its Plane offset (in the sketch dialog) to put it above the first one.", kSubtle);
            if (panelButton("Cancel")) enterModel();
            break;
        }
        panelText("Click inside a closed shape of a sketch. Shapes drawn inside it become holes.", kSubtle);
        if (m_newFeatureType == FeatureType::Extrude && !m_build.empty) panelText("Or click a flat face of the part to pull it out.", kSubtle);
        if (m_newFeatureType == FeatureType::Revolve)
            panelText("Revolve spins the shape around the sketch's X or Y axis (the red/green lines through its origin).", kSubtle);
        if (panelButton("Cancel")) enterModel();
        break;
    }
    case Mode::EditFeature: {
        Feature* f = m_doc.find(m_featureId);
        if (!f) break;
        {
            static const char* shapes[] = {"", "Box", "Cylinder", "Sphere", "Torus", "Tube"};
            beginPanel(x, kToolbarH, kPanelW, toolKind(*f) == ToolKind::Shape ? shapes[f->primitive] : stepTypeName(*f), f->name);
        }
        if (drawToolDialog(f)) return;
        if (isSheetFeature(f->type)) {
            if (drawSheetDialog(f)) return;
            break;
        }
        if (f->type == FeatureType::Construct) {
            if (drawConstructDialog(f)) return;
            break;
        }
        if (f->type == FeatureType::Pattern || f->type == FeatureType::Mirror) {
            // the whole part, or one of the steps before this one
            std::vector<std::string> names = {"The whole part"};
            std::vector<int> ids = {0};
            for (int i = 0; i < m_doc.indexOf(f->id); i++)
                if (const Feature& o = m_doc.features[i]; copiesAlone(o.type) || o.id == f->sourceId) { names.push_back(o.name); ids.push_back(o.id); }
            const int now = (int)(std::find(ids.begin(), ids.end(), f->sourceId) - ids.begin());
            if (const int pick = panelDrop(f->type == FeatureType::Mirror ? "Mirrors" : "Copies", names, now); pick != now && pick >= 0 && pick < (int)ids.size()) {
                f->sourceId = ids[pick];
                m_dirty = true;
                rebuild();
            }
            if (f->type == FeatureType::Pattern) {
                float cnt = (float)f->count;
                if (panelNumber(1, "Count", cnt)) { f->count = std::max(1, (int)std::lround(cnt)); rebuild(); }
                int kind = f->alongPath ? 2 : f->circular ? 1 : 0;
                if (panelChoice("Type", {"Line", "Circle", "Path"}, kind)) {
                    f->circular = kind == 1;
                    f->alongPath = kind == 2;
                    bool keeps = false;  // the edge goes on meaning something: a round one to go around
                    if (f->mirrorAt == 2 && f->circular && !f->edges.empty())
                        for (int k = 0; k < (int)m_edgeBuild.edges.size() && !keeps; k++)
                            keeps = Vector3Distance(m_edgeBuild.edges[k].first, f->edges[0].a) < 1e-3f && Vector3Distance(m_edgeBuild.edges[k].second, f->edges[0].b) < 1e-3f && isRoundEdge(k);
                    if (f->mirrorAt == 2 && !keeps) { f->mirrorAt = 0; f->edges.clear(); }
                    if (f->circular && f->conId < 0 && !keeps) {  // around the way the hole or the cut goes, to start with
                        const Feature* src = m_doc.find(f->sourceId);
                        const Feature* sk = src ? m_doc.find(src->sketchId) : nullptr;
                        const Vector3 n = sk ? sk->plane.n : Vector3{0, 1, 0};
                        f->direction = std::fabs(n.y) > 0.7f ? 2 : std::fabs(n.z) > 0.7f ? 1 : 0;
                    }
                    if (f->alongPath && f->sketchId2 < 0) {  // start with the last curve drawn
                        for (const Feature& s : m_doc.features)
                            if (s.type == FeatureType::Sketch && !s.shapes.empty()) { f->sketchId2 = s.id; f->shapeId2 = s.shapes.back().id; }
                    }
                    rebuild();
                }
                if (f->alongPath) {
                    // every sketch shape can be the path: step through them with < >
                    std::vector<std::pair<int, int>> paths;
                    for (const Feature& s : m_doc.features)
                        if (s.type == FeatureType::Sketch)
                            for (const Shape& sh : s.shapes) paths.push_back({s.id, sh.id});
                    int cur = -1;
                    for (size_t k = 0; k < paths.size(); k++)
                        if (paths[k].first == f->sketchId2 && paths[k].second == f->shapeId2) cur = (int)k;
                    std::string label = "(none)";
                    if (const Feature* s = m_doc.find(f->sketchId2))
                        for (size_t k = 0; k < s->shapes.size(); k++)
                            if (s->shapes[k].id == f->shapeId2) label = s->name + ": " + shapeTypeName(s->shapes[k].type) + " " + std::to_string(k + 1);
                    uiDrawText("Path", (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
                    float bx = m_panelX + m_panelW - 190;
                    if (button({bx, m_panelY, 24, 24}, "<", false, !paths.empty()) && !paths.empty()) {
                        int k = cur <= 0 ? (int)paths.size() - 1 : cur - 1;
                        f->sketchId2 = paths[k].first; f->shapeId2 = paths[k].second; rebuild();
                    }
                    textCentered(label.c_str(), {bx + 26, m_panelY + 4, 138, 16}, 14, kText);
                    if (button({bx + 166, m_panelY, 24, 24}, ">", false, !paths.empty()) && !paths.empty()) {
                        int k = cur < 0 || cur + 1 >= (int)paths.size() ? 0 : cur + 1;
                        f->sketchId2 = paths[k].first; f->shapeId2 = paths[k].second; rebuild();
                    }
                    m_panelY += kRowH;
                    int turn = f->pathTurn ? 0 : 1;
                    if (panelToggle("Copies", "Turn along", "Keep angle", turn)) { f->pathTurn = turn == 0; rebuild(); }
                    panelText("Copies are spread evenly from the start of the curve to its end (all the way round a closed one). Hidden sketches count too.", kSubtle);
                } else {
                    auto turnRound = [&](float& mm, const char* name) {
                        mm = -mm;
                        if (auto e = f->exprs.find(name); e != f->exprs.end()) e->second = "-(" + e->second + ")";
                    };
                    if (!f->circular) panelNumber(2, "Spacing (mm)", f->spacing);
                    else panelNumber(2, "Total angle", f->angle);
                    int way = f->mirrorAt == 2 ? 3 : std::clamp(f->direction, 0, 2);
                    if (panelCon(*f, f->circular ? "Around" : "Direction", {"X", "Y", "Z", f->circular ? "Round edge" : "Edge"}, way, f->conId, ConGeom::Axis)) {
                        f->mirrorAt = f->conId < 0 && way == 3 ? 2 : 0;
                        if (f->mirrorAt) f->edges.clear(); else if (f->conId < 0) f->direction = way;
                        rebuild();
                    }
                    if (f->mirrorAt != 2 && f->conId < 0) panelText(f->circular ? "Goes around 0,0,0. Click something round to go around the middle of that." : "Or click an edge to go along.", kSubtle);
                    if (!f->circular && panelButton("Flip direction")) { turnRound(f->spacing, "spacing"); m_dirty = true; rebuild(); }
                    if (!f->circular) {
                        // a second direction makes a grid
                        float rows = (float)f->count2;
                        if (panelNumber(103, "Rows", rows)) {
                            const bool first = f->count2 < 2;
                            f->count2 = std::max(1, std::min(200, (int)std::lround(rows)));
                            if (first && f->count2 > 1 && f->conId2 < 0) {  // the rows lie in the face it is drawn on too, not straight into it
                                const Feature* src = m_doc.find(f->sourceId);
                                const Feature* sk = src ? m_doc.find(src->sketchId) : nullptr;
                                const Vector3 n = sk ? sk->plane.n : Vector3{0, 1, 0};
                                const int into = std::fabs(n.y) > 0.7f ? 2 : std::fabs(n.z) > 0.7f ? 1 : 0;
                                for (int k = 0; k < 3; k++) if (k != into && (k != f->direction || f->conId >= 0 || f->mirrorAt)) { f->direction2 = k; break; }
                            }
                            rebuild();
                        }
                        if (f->count2 > 1) {
                            panelNumber(104, "Row spacing (mm)", f->spacing2);
                            if (panelCon(*f, "Row direction", {"X", "Y", "Z"}, f->direction2, f->conId2, ConGeom::Axis)) rebuild();
                            if (panelButton("Flip rows")) { turnRound(f->spacing2, "spacing2"); m_dirty = true; rebuild(); }
                            if (f->conId == f->conId2 && (f->conId >= 0 || f->direction2 == f->direction)) panelText("Rows go the same way as the copies: pick another direction.", kError);
                        }
                    }
                }
            } else {
                int across = f->mirrorAt == 2 ? 6 : f->mirrorAt * 3 + std::clamp(f->direction, 0, 2);
                if (panelCon(*f, "Across", {"Top", "Front", "Right", "Middle, top to bottom", "Middle, front to back", "Middle, left to right", "A face"}, across, f->conId, ConGeom::Plane)) {
                    f->mirrorAt = f->conId >= 0 ? 0 : across / 3;
                    if (f->mirrorAt < 2 && f->conId < 0) f->direction = across % 3;
                    if (f->mirrorAt < 2) f->edges.clear();
                    rebuild();
                }
                panelText(f->conId >= 0 ? "Mirrors across a construction plane. Click another one, or a flat face, to use that."
                          : f->mirrorAt == 2 ? "Mirrors across the face. Click another flat face or a construction plane to use that."
                          : f->mirrorAt == 1 ? "Mirrors across the middle of the body, and follows when the size changes. Or click a flat face."
                                             : "Mirrors across an origin plane (through 0,0,0). Or click a flat face or a construction plane.", kSubtle);
            }
            if (maxBody(f->id) > 1) panelBody(*f, "Body", f->body, false, false);
            int idx = m_doc.indexOf(f->id);
            if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty())
                panelText(m_build.errors[idx].c_str(), problemColor(idx));
            m_panelY += 8;
            if (panelButton("OK", cantFinish())) { finishFeature(true); return; }
            if (panelButton("Cancel")) { finishFeature(false); return; }
            break;
        }
        if (isFaceFeature(f->type)) {
            if (drawFaceDialog(f)) return;
            break;
        }
        if (f->type == FeatureType::Web || f->type == FeatureType::Bounding) {
            if (drawSolidDialog(f)) return;
            break;
        }
        if (f->type == FeatureType::LayFlat) {
            panelText(f->edges.empty() ? "Click the face of the part that should lie on the print bed." : "Click another face to lay it on that one instead.",
                      f->edges.empty() ? kText : kSubtle);
            if (!f->edges.empty()) {
                std::string t = m_doc.bodyName(std::max(1, f->body)) + " lies on the picked face.";
                panelText(t.c_str(), kSubtle);
                panelNumber(1, "Turn on bed (deg)", f->angle);
                if (panelButton("Turn 90\xC2\xB0")) { f->angle = std::fmod(f->angle + 90, 360.0f); f->exprs.erase("angle"); m_dirty = true; rebuild(); }
            }
            panelText("Pick a big flat face: the part sticks better and needs less support. Check with Overhang.", kSubtle);
            int idx = m_doc.indexOf(f->id);
            if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty() && !f->edges.empty())
                panelText(m_build.errors[idx].c_str(), problemColor(idx));
            m_panelY += 8;
            if (panelButton("OK", cantFinish())) { finishFeature(true); return; }
            if (panelButton("Cancel")) { finishFeature(false); return; }
            break;
        }
        if (f->type == FeatureType::Joint) {
            bool hingeSet = Vector3Distance(f->hingeA, f->hingeB) > 1e-4f;
            std::string step = f->edges.empty() ? "1. Click a flat face of the part to move, or its hole or shaft. Near a dot it holds on to that spot."
                             : f->edges.size() == 1 ? "2. Point at the face it should sit on: the part shows where it goes. Click to put it there."
                             : f->motion == 3 && !hingeSet ? "3. Click an edge of " + partName(f->sourceId) + " for the hinge line (it swings about it)."
                             : f->motion == 3 ? partName(f->body) + " swings on an edge of " + partName(f->sourceId) + ". Click another edge to move the hinge."
                                              : partName(f->body) + " sits on " + partName(f->sourceId) + ".";
            panelText(step.c_str(), f->edges.size() < 2 || (f->motion == 3 && !hingeSet) ? kText : kSubtle);
            if (f->edges.size() >= 2 && panelButton("Pick the faces again")) { repickJoint(*f); return; }
            int built = f->asBuilt ? 1 : 0;
            if (panelToggle("Placing", "Snap faces", "As built", built)) {
                f->asBuilt = built == 1;
                if (f->asBuilt) { f->distance = 0; f->angle = 0; f->exprs.erase("distance"); f->exprs.erase("angle"); }
                m_dirty = true;
                rebuild();
            }
            if (!f->asBuilt) {
                panelNumber(1, "Gap (mm)", f->distance);
                panelNumber(2, "Turn (deg)", f->angle);
                if (panelButton("Turn 90\xC2\xB0")) { f->angle = std::fmod(f->angle + 90, 360.0f); f->exprs.erase("angle"); m_dirty = true; rebuild(); }
                if (f->edges.size() >= 2) {
                    int flip = f->jointFlip ? 1 : 0;
                    if (panelToggle("Faces", "Touching", "Flipped", flip)) { f->jointFlip = flip == 1; m_dirty = true; rebuild(); }
                    panelNumber(2100, "Offset X (mm)", f->offX);
                    panelNumber(2101, "Offset Y (mm)", f->offY);
                }
            }
            int motion = f->motion;
            if (panelChoice("Motion", {"Fixed", "Turn", "Slide", "Hinge"}, motion)) {
                f->motion = motion;
                if (motion == 1) { f->motionMin = f->angle; f->motionMax = f->angle + 90; }
                if (motion == 2) { f->motionMin = f->distance; f->motionMax = f->distance + 20; }
                if (motion == 3) { f->motionMin = f->hingeAngle; f->motionMax = f->hingeAngle + 110; }
                if (!motion) f->linkJoint = -1;
                m_dirty = true;
                rebuild();
            }
            if (f->motion) {
                const char* unit = f->motion == 2 ? " (mm)" : " (deg)";
                if (f->motion == 3) panelNumber(5, "Open (deg)", f->hingeAngle);
                panelNumber(3, (std::string("From") + unit).c_str(), f->motionMin);
                panelNumber(4, (std::string("To") + unit).c_str(), f->motionMax);
                // Motion link: this joint follows another one (gears, linked doors)
                std::vector<const Feature*> others;
                for (const Feature& o : m_doc.features)
                    if (o.type == FeatureType::Joint && o.motion && o.id != f->id && o.linkJoint != f->id) others.push_back(&o);
                if (!others.empty()) {
                    std::vector<std::string> names = {"Nothing"};
                    for (const Feature* o : others) names.push_back(o->name);
                    if (names.size() > 4) names.resize(4);  // room for three joints on one row
                    std::vector<const char*> opts;
                    for (const std::string& n : names) opts.push_back(n.c_str());
                    int pick = 0;
                    for (size_t k = 0; k + 1 < names.size(); k++)
                        if (others[k]->id == f->linkJoint) pick = (int)k + 1;
                    if (panelChoice("Driven by", opts, pick)) {
                        f->linkJoint = pick ? others[pick - 1]->id : -1;
                        m_dirty = true;
                    }
                    if (f->linkJoint >= 0) {
                        panelNumber(6, "Ratio", f->linkRatio);
                        panelText("Moves Ratio times as far as the joint driving it (-1 = the other way, 0.5 = half as far).", kSubtle);
                    }
                }
                bool playing = m_motionPlaying && m_motionOnly == f->id;
                if (panelButton(playing ? "Stop" : "Play")) {
                    m_motionPlaying = !playing;
                    m_motionOnly = f->id;
                    m_studyTime = 0;
                    m_jointValues.clear();
                }
                panelText(f->motion == 1 ? "Turns the body about the face it sits on, like a knob or a lid on a turntable."
                          : f->motion == 2 ? "Slides the body along the face normal, like a drawer or a piston."
                                           : "Swings the body about an edge, like a box lid or a door. Open = how far it stands open in the model.", kSubtle);
            }
            static const char* holds[4] = {"the middle of the face", "a round edge", "a corner", "the middle of an edge"};
            std::string where;
            if (f->edges.size() >= 2) where = std::string("It holds on to ") + holds[std::clamp(f->snaps[0].kind, 0, 3)] + ", and sits on " + holds[std::clamp(f->snaps[1].kind, 0, 3)] + ". Gap lifts it off, offset shifts it along the face.";
            panelText(f->asBuilt ? "As built: the body stays where you modelled it. The joint only says how it moves."
                                 : where.c_str(), kSubtle);
            int idx = m_doc.indexOf(f->id);
            if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty() && f->edges.size() >= 2)
                panelText(m_build.errors[idx].c_str(), problemColor(idx));
            m_panelY += 8;
            if (panelButton("OK", cantFinish())) { finishFeature(true); return; }
            if (panelButton("Cancel")) { finishFeature(false); return; }
            break;
        }
        if (f->type == FeatureType::Import && !f->linkPath.empty()) {  // linked component
            std::string t = "Linked to " + f->meshFile;
            panelText(t.c_str(), kText);
            std::string where = componentFile(*f, m_path);
            panelText(where.c_str(), kSubtle);
            if (!fileStamp(where)) panelText("That file is gone or moved: showing the last copy.", kError);
            if (f->parts.empty()) {  // (older files: all its bodies in one)
                panelBody(*f, "Body", f->body, f->cut, !f->cut);
                int op = f->cut ? 1 : 0;
                if (panelToggle("Operation", "Join", "Cut", op)) {
                    f->cut = op == 1;
                    if (!f->cut && f->body == 0) f->body = 1;
                    rebuild();
                }
            } else {
                componentPlace(*f);
            }
            if (panelButton("Update now")) checkComponents(true);
            if (panelButton("Open that design")) {
                std::string w = where;
                finishFeature(true);
                later([this, w] { requestOpen(w); });
                return;
            }
            if (panelButton("Unlink (keep a copy)")) {
                f->linkPath.clear(); f->linkRel.clear(); f->linkStamp = 0;
                m_dirty = true;
                message("Unlinked: it stays as it is now and won't follow that file any more");
            }
            panelText("Saving the other design updates this one by itself. Drag it in the view, or put it in place with a joint.", kSubtle);
            int idx = m_doc.indexOf(f->id);
            if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty())
                panelText(m_build.errors[idx].c_str(), problemColor(idx));
            m_panelY += 8;
            if (panelButton("OK", cantFinish())) { finishFeature(true); return; }
            if (panelButton("Cancel")) { finishFeature(false); return; }
            break;
        }
        if (f->type == FeatureType::Import) {
            std::string t = f->meshFile + (f->canvasData.empty() ? ", " + std::to_string(f->meshTris.size() / 3) + " triangles" : std::string(" (picture)"));
            panelText(t.c_str(), kSubtle);
            if (f->parts.empty()) {
                panelBody(*f, "Body", f->body, f->cut, !f->cut);
                int op = f->cut ? 1 : 0;
                if (panelToggle("Operation", "Join", "Cut", op)) {
                    f->cut = op == 1;
                    if (!f->cut && f->body == 0) f->body = 1;
                    rebuild();
                }
            }
            if (!f->parts.empty()) {  // a component that was unlinked from its file
                componentPlace(*f);
            } else if (!f->canvasData.empty()) {  // lithophane
                panelNumber(24, "Width (mm)", f->canvasWidth);
                panelNumber(2, "Thinnest (mm)", f->thin);
                panelNumber(1, "Thickest (mm)", f->distance);
                int inv = f->holeFlip ? 1 : 0;
                if (panelToggle("Thick where", "Dark", "Light", inv)) { f->holeFlip = inv == 1; m_dirty = true; rebuild(); }
                panelText("Print it standing up, 100% infill, in white. Lit from behind, dark parts of the picture show dark. Usual sizes: 0.8 to 3 mm.", kSubtle);
            } else {
            panelNumber(1, "Scale", f->scale);
            float before = f->scale;
            int unit = f->scale == 1 ? 0 : f->scale == 10 ? 1 : std::fabs(f->scale - 25.4f) < 1e-4f ? 2 : -1;
            if (panelChoice("File units", {"mm", "cm", "inch"}, unit)) f->scale = unit == 0 ? 1.0f : unit == 1 ? 10.0f : 25.4f;
            if (f->scale != before) { f->exprs.erase("scale"); m_dirty = true; rebuild(); }
            int place = f->meshPlace ? 1 : 0;
            if (panelToggle("Position", "As in file", "On ground", place)) { f->meshPlace = place == 1; m_dirty = true; rebuild(); }
            if (f->meshSurfaces.empty()) panelText("The mesh becomes a solid body you can cut, join, fillet edges of, joint and export. It has to be closed (watertight).", kSubtle);
            else panelText("From a STEP file. Round faces are shown as fine flat triangles, but this program knows what they are: saved as STEP again they are round. How the part was built is not in the file, so there are no sketches to change.", kSubtle);
            }
            int idx = m_doc.indexOf(f->id);
            if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty())
                panelText(m_build.errors[idx].c_str(), problemColor(idx));
            m_panelY += 8;
            if (panelButton("OK", cantFinish())) { finishFeature(true); return; }
            if (panelButton("Cancel")) { finishFeature(false); return; }
            break;
        }
        if (f->type == FeatureType::Combine) {
            panelBody(*f, "Target", f->body, false, false);
            panelBody(*f, "Tool", f->sourceId, false, false);
            int op = f->combineOp;
            if (panelChoice("Operation", {"Join", "Cut", "Intersect", "Hull"}, op)) f->combineOp = op;
            int keep = f->keepTool ? 1 : 0;
            if (panelToggle("Tool body", "Use up", "Keep", keep)) { f->keepTool = keep == 1; rebuild(); }
            panelText(f->combineOp == 3 ? "Wraps one tight skin round both bodies, like shrink-wrap: two round bosses become a smooth link, a small and a big ball a cone."
                      : f->combineOp == 1 ? "Cuts the tool body's shape out of the target (handy for moulds and sockets)."
                      : f->combineOp == 2 ? "Keeps only the material that both bodies share."
                                          : "Melts the tool body into the target.", kSubtle);
            int idx = m_doc.indexOf(f->id);
            if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty())
                panelText(m_build.errors[idx].c_str(), problemColor(idx));
            m_panelY += 8;
            if (panelButton("OK", cantFinish())) { finishFeature(true); return; }
            if (panelButton("Cancel")) { finishFeature(false); return; }
            break;
        }
        if (f->type == FeatureType::Loft || f->type == FeatureType::Sweep) {
            const Feature* a = m_doc.find(f->sketchId);
            const Feature* b = m_doc.find(f->sketchId2);
            std::string t = (f->type == FeatureType::Sweep ? "Shape from " : "From ") + (a ? a->name : std::string("?")) +
                            (f->type == FeatureType::Sweep ? ", path from " : " to ") + (b ? b->name : std::string("?"));
            if (f->pipeD > 0) t = "Round pipe along a path in " + (b ? b->name : std::string("?"));
            panelText(t.c_str(), kSubtle);
            if (f->pipeD > 0) {
                if (panelNumber(110, "Pipe width (mm)", f->pipeD) && f->pipeD < 0.2f) f->pipeD = 0.2f;
                if (panelNumber(111, "Wall (0 = solid)", f->pipeWall) && f->pipeWall < 0) f->pipeWall = 0;
            } else {
                panelText("Holes in the shapes are ignored.", kSubtle);
            }
            if (f->type == FeatureType::Loft) {
                for (size_t k = 0; k < f->loftMore.size(); k++) {
                    const Feature* sk = m_doc.find(f->loftMore[k].first);
                    std::string t = "then " + (sk ? sk->name : std::string("?"));
                    panelText(t.c_str(), kSubtle);
                }
                if (panelButton(m_loftAdding ? "Click a shape... (Esc: stop)" : "Add a shape to go through")) { m_loftAdding = !m_loftAdding; m_drawPick = false; }
                if (!f->loftMore.empty() && panelButton("Remove the last shape")) { f->loftMore.pop_back(); m_dirty = true; rebuild(); }
                panelRails(f);
            }
            if (f->type == FeatureType::Sweep) {
                const bool pipe = f->pipeD > 0;  // (a round one looks the same however it is turned)
                if (!pipe) panelNumber(105, "Twist (deg)", f->twist);
                panelNumber(106, "End size (%)", f->endScale);
                panelText(pipe ? "End size shrinks or grows it towards the end." : "Twist turns the shape along the path; end size shrinks or grows it towards the end.", kSubtle);
            }
        } else if (f->type == FeatureType::Rib) {
            panelNumber(1, "Thickness (mm)", f->distance);
            if (panelButton("Flip side")) { f->holeFlip = !f->holeFlip; m_dirty = true; rebuild(); }
            panelText("The rib is centred on the sketch plane and grows from the line until it meets the part.", kSubtle);
        } else if (f->type == FeatureType::Coil) {
            panelNumber(1, "Turns", f->coilTurns);
            panelNumber(2, "Pitch (mm per turn)", f->pitch);
            panelNumber(3, "Wire (mm)", f->coilWire);
            int sq = f->coilSquare ? 1 : 0;
            if (panelToggle("Wire shape", "Round", "Square", sq)) { f->coilSquare = sq == 1; m_dirty = true; rebuild(); }
            if (panelButton("Flip direction")) { f->holeFlip = !f->holeFlip; m_dirty = true; rebuild(); }
            std::string t = "Height " + fmt(f->pitch * f->coilTurns + f->coilWire) + " mm";
            panelText(t.c_str(), kSubtle);
            panelText("Cut makes a spiral groove instead. Printed springs work best with square wire and a pitch of 2-3 times the wire.", kSubtle);
        } else if (f->type == FeatureType::Thread) {
            const Feature* sk = m_doc.find(f->sketchId);
            float dia = 0;
            if (sk)
                for (const Shape& s : sk->shapes)
                    if (s.id == f->shapeId) dia = s.diameter;
            std::string t = "M" + fmt(dia) + " x " + fmt(f->pitch) + (f->threadInside ? "  (nut)" : "  (bolt)");
            panelText(t.c_str(), kText);
            int in = f->threadInside ? 1 : 0;
            if (panelToggle("Kind", "Outside", "Inside", in)) { f->threadInside = in == 1; m_dirty = true; rebuild(); }
            panelNumber(1, "Length (mm)", f->distance);
            panelNumber(2, "Pitch (mm)", f->pitch);
            if (f->threadInside) panelNumber(3, "Clearance (mm)", f->clearance);
            if (panelButton("Flip direction")) { f->holeFlip = !f->holeFlip; m_dirty = true; rebuild(); }
            if (!f->threadRight && !f->holeFlip) {
                panelText("This thread is from an older version and winds left. Normal screws don't fit it.", kSubtle);
                if (panelButton("Make it wind right")) { f->threadRight = true; m_dirty = true; rebuild(); }
            }
            panelText(f->threadInside ? "The nut thread is cut a little larger (clearance) so a printed bolt fits. 0.2 mm suits most printers."
                                      : "Replaces the rod's surface with the thread, starting at the sketch.", kSubtle);
        } else if (f->type == FeatureType::Split) {
            panelBody(*f, "Body", f->body, false, false);
            panelSplitWith(f);
            int keep = f->combineOp;
            if (panelToggle("Other half", "New body", "Throw away", keep)) { f->combineOp = keep; m_dirty = true; rebuild(); }
            if (panelButton("Swap halves")) { f->holeFlip = !f->holeFlip; m_dirty = true; rebuild(); }
            panelText(f->combineOp == 0 ? "Cuts the body in two: print big parts in pieces, or flat side down. The other half becomes its own body."
                                        : "Cuts the body and keeps one side only.", kSubtle);
        } else if (f->type == FeatureType::Scale) {
            panelBody(*f, "Body", f->body, false, false);
            panelNumber(1, "Scale", f->scale);
            float pct = f->scale * 100;
            if (panelNumber(2, "Scale (%)", pct) && pct > 0) { f->scale = pct / 100; f->exprs.erase("scale"); m_dirty = true; rebuild(); }
            panelText("Grows or shrinks the body from the middle of its bottom, so it stays on the ground. Holes and threads scale too.", kSubtle);
        } else if (f->type == FeatureType::BodyShell) {
            panelNumber(1, "Wall (mm)", f->wall);
            std::string t = std::to_string(f->edges.size()) + (f->edges.size() == 1 ? " open face" : " open faces") +
                            ". Click flat faces of the part to leave them open (click again to close). No faces: a closed hollow part.";
            panelText(t.c_str(), kSubtle);
            panelLostPicks(*f);
            if (!f->edges.empty() && panelButton("Close all faces")) { f->edges.clear(); rebuild(); }
        } else if (f->type == FeatureType::EdgeFillet) {
            int ch = f->edgeChamfer ? 1 : 0;
            if (panelToggle("Style", "Round", "Bevel", ch)) { f->edgeChamfer = ch == 1; rebuild(); }
            panelTwoSizes(f);
            panelCheck("Tangent chain", m_edgeChain);
            int ne = edgeCount(f->edges);
            if (auto gone = m_build.lostEdges.find(f->id); gone != m_build.lostEdges.end()) ne = std::max(0, ne - edgeCount(gone->second));
            std::string t = ne ? std::to_string(ne) + (ne == 1 ? " edge" : " edges") + " picked. Click one again to take it out." : "Click the edges, or a flat face for every edge around it.";
            panelText(t.c_str(), f->edges.empty() ? kText : kSubtle);
            if (const float room = edgeRoom(*f); room > 0 && std::max(f->edgeSize, f->edgeTwo ? f->edgeSize2 : 0.0f) > room * 1.001f)
                panelText(("There is only room for about " + fmt(std::floor(room * 100) / 100) + " mm here. Bigger than that eats into the part.").c_str(), kError);
            panelLostPicks(*f);
            if (panelButton("All edges of the body")) {
                // every edge of the body: the quick way to soften a whole part
                int body = std::max(1, f->body);
                f->edges.clear();
                for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
                    if (k < m_edgeBuild.edgeBody.size() && m_edgeBuild.edgeBody[k] != body) continue;
                    f->edges.push_back({m_edgeBuild.edges[k].first, m_edgeBuild.edges[k].second, m_edgeBuild.edgeNormals[k].first, m_edgeBuild.edgeNormals[k].second,
                                        !m_edgeBuild.edgeConvex[k]});
                }
                m_dirty = true;
                rebuild();
            }
            if (!f->edges.empty() && panelButton("Clear edges")) { f->edges.clear(); rebuild(); }
        } else if (f->type == FeatureType::Extrude) {
            panelExtent(f);
        } else {
            panelNumber(1, "Angle (deg)", f->angle);
            int axis = std::min(f->axis, 2);
            if (panelCon(*f, "Axis", {"X axis", "Y axis", "Line"}, axis, f->conId, ConGeom::Axis)) {
                f->axis = f->conId >= 0 ? 3 : axis;
                if (f->axis == 2) {  // start with the last line drawn in the sketch
                    f->shapeId2 = -1;
                    if (const Feature* sk = m_doc.find(f->sketchId))
                        for (const Shape& s : sk->shapes)
                            if (s.type == ShapeType::Polyline && s.id != f->shapeId && !s.closed) f->shapeId2 = s.id;
                }
                rebuild();
            }
            if (f->axis == 2) {
                // any open line of the sketch can be the axis (its first segment): step through them
                std::vector<int> lines;
                const Feature* sk = m_doc.find(f->sketchId);
                if (sk)
                    for (const Shape& s : sk->shapes)
                        if (s.type == ShapeType::Polyline && s.id != f->shapeId && !s.closed) lines.push_back(s.id);
                int cur = -1;
                for (size_t k = 0; k < lines.size(); k++)
                    if (lines[k] == f->shapeId2) cur = (int)k;
                std::string label = "(none)";
                if (sk)
                    for (size_t k = 0; k < sk->shapes.size(); k++)
                        if (sk->shapes[k].id == f->shapeId2) label = std::string(sk->shapes[k].construction ? "Helper line " : "Line ") + std::to_string(k + 1);
                uiDrawText("  Axis line", (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
                float bx = m_panelX + m_panelW - kFieldW;
                if (button({bx, m_panelY, 24, 24}, "<", false, !lines.empty()) && !lines.empty()) {
                    f->shapeId2 = lines[cur <= 0 ? lines.size() - 1 : cur - 1]; rebuild();
                }
                textCentered(label.c_str(), {bx + 24, m_panelY + 4, kFieldW - 48, 16}, 14, kText);
                if (button({bx + kFieldW - 24, m_panelY, 24, 24}, ">", false, !lines.empty()) && !lines.empty()) {
                    f->shapeId2 = lines[cur < 0 || cur + 1 >= (int)lines.size() ? 0 : cur + 1]; rebuild();
                }
                m_panelY += kRowH;
                if (lines.empty()) panelText("Draw a line in the sketch first (a helper line, X, is best).", kSubtle);
            }
        }
        if (f->type == FeatureType::Extrude || f->type == FeatureType::Revolve || f->type == FeatureType::Loft || f->type == FeatureType::Sweep) {
            panelOperation(f);
        } else {
            int op = f->cut ? 1 : 0;
            if (f->type != FeatureType::EdgeFillet && f->type != FeatureType::BodyShell && f->type != FeatureType::Thread && f->type != FeatureType::Split && f->type != FeatureType::Scale && f->type != FeatureType::Rib && panelToggle("Operation", "Join", "Cut", op)) {
                f->cut = op == 1;
                if (!f->cut && f->body == 0) f->body = 1;
            }
            const bool cuts = f->cut || (f->type == FeatureType::Thread && f->threadInside);
            if ((cuts || maxBody(f->id) > 1) && f->type != FeatureType::Split && f->type != FeatureType::Scale) panelBody(*f, "Body", f->body, cuts, false);
        }
        if (f->type == FeatureType::Extrude) {
            panelExtrudeMore(f);
        }
        int idx = m_doc.indexOf(f->id);
        if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty() &&
            !(m_build.lostEdges.count(f->id) && (f->type == FeatureType::EdgeFillet || f->type == FeatureType::BodyShell)) &&
            !(f->type == FeatureType::Split && cantFinish()[0]) &&
            !(f->type == FeatureType::EdgeFillet && f->edges.empty()) &&               // the text over the button says it
            !(f->type == FeatureType::Extrude && f->extent == 2 && f->edges.empty()))  // panelLostPicks said it
            panelText(m_build.errors[idx].c_str(), problemColor(idx));
        m_panelY += 8;
        if (panelButton("OK", cantFinish())) { finishFeature(true); return; }
        if (panelButton("Cancel")) { finishFeature(false); return; }
        break;
    }
    case Mode::Sketch: {
        Feature* sk = currentSketch();
        if (!sk) break;
        if (m_tool == SketchTool::Pattern) {
            beginPanel(x, kToolbarH, kPanelW, "Pattern", "copies of what is selected");
            if (panelToggle("Type", "Row", "Circle", m_spCircular)) {}
            panelNumber(17, "Count (with original)", m_spCount);
            m_spCount = std::clamp(std::round(m_spCount), 2.0f, 100.0f);
            if (!m_spCircular) {
                panelNumber(18, "Step X (mm)", m_spDx);
                panelNumber(19, "Step Y (mm)", m_spDy);
            } else {
                panelNumber(20, "Total angle", m_spAngle);
                panelText("Click the centre they go around (it starts at the origin). 360 spreads them evenly.", kSubtle);
            }
            if (panelButton("Apply")) { applySketchPattern(); return; }
            if (panelButton("Cancel")) { m_tool = SketchTool::Select; m_spWhat.clear(); return; }
            break;
        }
        if (m_tool == SketchTool::Move) {  // a small dialog of its own
            beginPanel(x, kToolbarH, kPanelW, "Move / Copy", std::to_string(m_mvShapes.size()) + (m_mvShapes.size() == 1 ? " shape" : " shapes"));
            panelNumber(9210, "X distance (mm)", m_mvX);
            panelNumber(9211, "Y distance (mm)", m_mvY);
            panelNumber(9212, "Angle (deg)", m_mvTurn);
            panelNumber(9213, "Scale (%)", m_mvSize);
            m_mvSize = std::clamp(m_mvSize, 0.1f, 100000.0f);
            panelToggle("Result", "Move", "Copy", m_mvCopy);
            panelText("It turns and grows about its middle.", kSubtle);
            if (panelButton("OK")) { applySketchMove(); return; }
            if (panelButton("Cancel")) { setSketchTool(SketchTool::Select); return; }
            break;
        }
        beginPanel(x, kToolbarH, kPanelW, "Sketch", sk->name + " (" + sketchOn(*sk) + ")");
        Shape* s = nullptr;
        for (Shape& sh : sk->shapes)
            if (sh.id == m_selectedShape) s = &sh;
        if (s) {
            std::string head = std::string(shapeTypeName(s->type)) + (s->type == ShapeType::Polyline && s->closed ? " (closed)" : "");
            panelText(head.c_str(), kText);
            int kind = s->construction ? 1 : 0;
            const bool lines = !pickedLines(s->id).empty();  // only some of its lines are picked
            if (panelToggle("Use  (X)", "Normal", "Construction", kind)) {
                if (lines) { toggleConstruction(); return; }
                beginChange();
                s->construction = kind == 1;
                m_dirty = true;
                rebuild();
            }
            if (!s->link.empty()) {  // the part decides where it is: nothing here to type
                panelText("Lies on the part and follows it when the part changes.", kSubtle);
                if (panelButton("Break link")) {
                    beginChange();
                    s->link.clear();
                    s->borrowed = false;
                    rebuild();
                    message("Free from the part now: drag it or type sizes");
                    return;
                }
                if (panelButton("Delete shape")) { deleteSelectedShape(); return; }
                if (panelButton("Look at sketch")) lookAt(sk->plane);
                if (panelButton("Finish sketch")) { finishSketch(); return; }
                break;
            }
            // a size with a dimension on it: the panel changes the dimension
            auto size = [&](int id, const char* label, float& own, RuleType t, SketchRef ref) {
                float* dim = sizeRule(*s, t, ref);
                panelNumber(id, label, dim ? *dim : own);
            };
            switch (s->type) {
            case ShapeType::Rect:
                panelNumber(10, "X", s->pos.x);
                panelNumber(11, "Y", s->pos.y);
                size(12, "Width", s->w, RuleType::Distance, {0, RefKind::Line, 0});
                size(13, "Height", s->h, RuleType::Distance, {0, RefKind::Line, 1});
                panelNumber(14, "Corner radius", s->radius);
                break;
            case ShapeType::Circle:
                panelNumber(10, "Centre X", s->pos.x);
                panelNumber(11, "Centre Y", s->pos.y);
                size(12, "Diameter", s->diameter, RuleType::Diameter, {0, RefKind::Circle, 0});
                break;
            case ShapeType::Slot: {
                panelNumber(10, "End 1 X", s->pos.x);
                panelNumber(11, "End 1 Y", s->pos.y);
                panelNumber(12, "End 2 X", s->pos2.x);
                panelNumber(13, "End 2 Y", s->pos2.y);
                size(14, "Width", s->diameter, RuleType::Diameter, {0, RefKind::Circle, 0});
                break;
            }
            case ShapeType::Gear: {
                panelNumber(10, "Centre X", s->pos.x);
                panelNumber(11, "Centre Y", s->pos.y);
                float teeth = (float)s->sides;
                if (panelNumber(13, "Teeth", teeth)) { s->sides = std::clamp((int)std::lround(teeth), 6, 200); rebuild(); }
                if (panelNumber(12, "Module (tooth size)", s->w) && s->w < 0.1f) s->w = 0.1f;
                panelNumber(14, "Play (mm)", s->h);
                panelNumber(15, "Rotation (deg)", s->rotation);
                std::string d = "Pitch circle " + fmt(s->w * s->sides) + " mm, outside " + fmt(s->w * (s->sides + 2)) + " mm";
                panelText(d.c_str(), kSubtle);
                panelText("Two gears mesh when they have the same module and their centres are (teeth1 + teeth2) x module / 2 apart.", kSubtle);
                break;
            }
            case ShapeType::Ellipse:
                panelNumber(10, "Centre X", s->pos.x);
                panelNumber(11, "Centre Y", s->pos.y);
                panelNumber(12, "Width", s->w);
                panelNumber(13, "Height", s->h);
                panelNumber(15, "Rotation (deg)", s->rotation);
                break;
            case ShapeType::Polygon: {
                panelNumber(10, "Centre X", s->pos.x);
                panelNumber(11, "Centre Y", s->pos.y);
                panelNumber(12, "Diameter", s->diameter);
                float sides = (float)s->sides;
                if (panelNumber(13, "Sides", sides)) { s->sides = std::max(3, std::min(64, (int)std::lround(sides))); rebuild(); }
                {
                    int star = s->starInner > 0 ? 1 : 0;
                    if (panelToggle("Shape", "Polygon", "Star", star)) {
                        beginChange();
                        int id = s->id;
                        for (Shape& o : currentSketch()->shapes)
                            if (o.id == id) o.starInner = star ? 50.0f : 0.0f;
                        rebuild();
                        return;
                    }
                    if (s->starInner > 0 && panelNumber(108, "  Inner points (%)", s->starInner))
                        s->starInner = std::clamp(s->starInner, 1.0f, 99.0f);
                }
                panelNumber(15, "Rotation (deg)", s->rotation);
                panelNumber(14, "Corner radius", s->radius);
                break;
            }
            case ShapeType::Text:
                panelTextField(90, "Text", s->text);
                panelNumber(12, "Height", s->h);
                panelNumber(10, "X", s->pos.x);
                panelNumber(11, "Y", s->pos.y);
                {
                    // Follow a curve: step through the other shapes of the sketch with < >
                    Feature* sk = currentSketch();
                    std::vector<int> paths{-1};
                    for (const Shape& o : sk->shapes)
                        if (o.id != s->id && o.type != ShapeType::Text && o.type != ShapeType::Offset) paths.push_back(o.id);
                    int cur = 0;
                    std::string label = "(none)";
                    for (size_t k = 1; k < paths.size(); k++)
                        if (paths[k] == s->sourceShape) cur = (int)k;
                    for (size_t k = 0; k < sk->shapes.size(); k++)
                        if (cur > 0 && sk->shapes[k].id == s->sourceShape) label = std::string(shapeTypeName(sk->shapes[k].type)) + " " + std::to_string(k + 1);
                    uiDrawText("Follow curve", (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
                    float bx = m_panelX + m_panelW - kFieldW;
                    int next = cur;
                    if (button({bx, m_panelY, 24, 24}, "<")) next = (cur + (int)paths.size() - 1) % (int)paths.size();
                    textCentered(label.c_str(), {bx + 24, m_panelY + 4, kFieldW - 48, 16}, 14, kText);
                    if (button({bx + kFieldW - 24, m_panelY, 24, 24}, ">")) next = (cur + 1) % (int)paths.size();
                    m_panelY += kRowH;
                    if (next != cur) {
                        beginChange();
                        int id = s->id;
                        for (Shape& o : sk->shapes)
                            if (o.id == id) { o.sourceShape = paths[next]; if (paths[next] >= 0 && cur == 0) o.w = 0; }
                        m_dirty = true;
                        rebuild();
                        return;
                    }
                    if (s->sourceShape >= 0) {
                        panelNumber(102, "Start at (mm)", s->w);
                        int side = s->closed ? 1 : 0;
                        if (panelToggle("Letters", "This side", "Other side", side)) {
                            beginChange();
                            int id = s->id;
                            for (Shape& o : sk->shapes)
                                if (o.id == id) o.closed = side == 1;
                            m_dirty = true;
                            rebuild();
                            return;
                        }
                    } else {
                        panelNumber(15, "Rotation (deg)", s->rotation);
                    }
                }
                {
                    std::string t = "Font: " + (s->font.empty() ? std::string("built-in (Inter)") : s->font);
                    panelText(t.c_str(), kText);
                    if (panelButton("Choose font file...")) { chooseFont(s->id); return; }
                    if (!s->font.empty() && panelButton("Built-in font")) { beginChange(); for (Shape& o : currentSketch()->shapes) if (o.id == s->id) o.font.clear(); rebuild(); return; }
                }
                panelText("Extrude the text to emboss it. Draw it inside another shape to engrave it (or extrude it as Cut).", kSubtle);
                break;
            case ShapeType::Offset: {
                bool openSrc = false;
                for (const Shape& o : currentSketch()->shapes)
                    if (o.id == s->sourceShape) openSrc = !shapeClosed(o);
                if (openSrc) {
                    panelNumber(91, "Wall thickness", s->w);
                    panelText("A wall this thick, centred on the line. Follows the line when it changes. Extrude it for ribs, walls and clips.", kSubtle);
                } else {
                    panelNumber(91, "Distance", s->w);
                    panelText("Positive = outward, negative = inward. Follows the original shape when it changes.", kSubtle);
                }
                break;
            }
            case ShapeType::Polyline: {
                if (s->spline) {
                    panelText("Spline: a smooth curve through the points. Edit the points below.", kSubtle);
                } else {
                    if (s->closed && !hasArcs(*s)) panelNumber(14, "Corner radius", s->radius);
                    polylineConstraints(*s);
                }
                size_t shown = std::min<size_t>(s->pts.size(), 8);
                for (size_t i = 0; i < shown; i++) {
                    std::string lx = "Point " + std::to_string(i + 1) + " X";
                    std::string ly = "Point " + std::to_string(i + 1) + " Y";
                    panelNumber(100 + (int)i * 2, lx.c_str(), s->pts[i].x);
                    panelNumber(101 + (int)i * 2, ly.c_str(), s->pts[i].y);
                }
                if (s->pts.size() > shown) panelText("(more points not shown)", kSubtle);
                break;
            }
            }
            if (!m_paramError.empty()) panelText(m_paramError.c_str(), kError);
            if (s->type != ShapeType::Offset) {
                // turn or scale about the middle of the shape
                float bw = 62;
                uiDrawText("Turn by (deg)", (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
                numberField(96, {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW - bw - 4, 24}, m_xfAngle);
                if (button({m_panelX + m_panelW - bw, m_panelY, bw, 24}, "Turn")) { transformSelected(false); return; }
                m_panelY += kRowH;
                uiDrawText("Scale by", (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
                numberField(97, {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW - bw - 4, 24}, m_xfScale);
                if (button({m_panelX + m_panelW - bw, m_panelY, bw, 24}, "Scale")) { transformSelected(true); return; }
                m_panelY += kRowH;
            }
            if (panelButton(lines ? "Delete line" : "Delete shape")) { deleteSelectedShape(); return; }
        } else {
            rulePanel(sk);
            sk = currentSketch();
            if (!sk) return;
            if (m_tool == SketchTool::Dimension || !sk->dims.empty()) {
                panelText(sk->dims.empty() ? "Dimensions: click two points to place one shape from another."
                                           : "Dimensions (the second shape follows the first):", m_tool == SketchTool::Dimension ? kText : kSubtle);
                for (size_t i = 0; i < sk->dims.size() && i < 10; i++) {
                    SketchDim& d = sk->dims[i];
                    std::string label = std::to_string(i + 1);
                    uiDrawText(label.c_str(), (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
                    float w = (m_panelW - 18 - 22 - 8) / 2;
                    bool ch = false;
                    uiDrawText("X", (int)m_panelX + 16, (int)m_panelY + 4, 16, kSubtle);
                    ch |= numberField(800 + (int)i * 2, {m_panelX + 28, m_panelY, w - 14, 24}, d.dx);
                    uiDrawText("Y", (int)(m_panelX + 30 + w), (int)m_panelY + 4, 16, kSubtle);
                    ch |= numberField(801 + (int)i * 2, {m_panelX + 42 + w, m_panelY, w - 14, 24}, d.dy);
                    if (ch) {
                        if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                        m_dirty = true;
                        rebuild();
                    }
                    Rectangle xr = {m_panelX + m_panelW - 20, m_panelY, 20, 24};
                    if (closeButton(xr)) {
                        beginChange();
                        sk = currentSketch();
                        sk->dims.erase(sk->dims.begin() + i);
                        rebuild();
                        return;
                    }
                    m_panelY += kRowH;
                }
                m_panelY += 6;
            }
            if (m_tool == SketchTool::Gear) {
                panelText("Spur gear: set the sizes, then click where its centre goes", kText);
                panelNumber(31, "Teeth", m_gearTeeth);
                m_gearTeeth = std::clamp(std::round(m_gearTeeth), 6.0f, 200.0f);
                panelNumber(32, "Module (mm)", m_gearModule);
                m_gearModule = std::max(0.2f, m_gearModule);
                panelNumber(33, "Bore (mm)", m_gearBore);
                panelNumber(34, "Play (mm)", m_gearPlay);
                m_gearPlay = std::clamp(m_gearPlay, 0.0f, m_gearModule);
                std::string t = "Pitch diameter " + fmt(m_gearTeeth * m_gearModule) + " mm, outside " + fmt((m_gearTeeth + 2) * m_gearModule) + " mm.";
                panelText(t.c_str(), kSubtle);
                panelText("Gears that mesh need the same module. For printing, 1 mm or more works well.", kSubtle);
                m_panelY += 8;
            }
            if (m_tool == SketchTool::Honeycomb) {
                panelText(m_hcStyle ? "Fill the selected shape with Voronoi cells" : "Fill the selected shape with hexagons", kText);
                panelToggle("Pattern", "Hexagons", "Voronoi", m_hcStyle);
                if (m_hcStyle) {
                    uiDrawText("Layout", (int)m_panelX, (int)m_panelY + 4, 16, kSubtle);
                    if (button({m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24}, ("Shuffle (" + std::to_string(m_hcSeed) + ")").c_str())) m_hcSeed++;
                    m_panelY += kRowH;
                }
                panelNumber(21, "Cell size (mm)", m_hcCell);
                panelNumber(22, "Wall (mm)", m_hcWall);
                panelNumber(23, "Margin (mm)", m_hcMargin);
                std::string err;
                size_t n = 0;
                if (const Feature* csk = currentSketch()) n = honeycomb(*csk, m_hcSource, m_hcCell, m_hcWall, m_hcMargin, err, m_hcStyle, m_hcSeed).size();
                panelText(err.empty() ? (std::to_string(n) + (m_hcStyle ? " cells fit." : " hexagons fit.") + " Extrude the shape and they become holes.").c_str() : err.c_str(), err.empty() ? kSubtle : kError);
                panelText("Light, stiff panels: the wall is what is left between cells, the margin a solid rim around the edge and any holes.", kSubtle);
                if (panelButton("Apply")) { applyHoneycomb(); return; }
                if (panelButton("Cancel")) { m_tool = SketchTool::Select; m_hcSource = -1; return; }
                break;
            }
            if (m_tool == SketchTool::Polygon) {
                panelNumber(9214, "Sides", m_polySides);
                m_polySides = std::clamp(std::round(m_polySides), 3.0f, 64.0f);
                panelToggle("Size is", "Corners", "Flats", m_polyFlats);
                m_panelY += 8;
            }
            if (m_tool == SketchTool::Fillet) {
                panelToggle("Corner", "Round", "Chamfer", m_cornerChamfer);
                panelNumber(16, m_cornerChamfer ? "Chamfer size (mm)" : "Corner radius (mm)", m_cornerRadius);
                panelText("Click a corner of a line shape, a rectangle or a polygon, or two lines that don't meet. The next corners follow the size of the first one.", kSubtle);
                m_panelY += 8;
            }
            auto check = [&](const char* name, bool& on) {
                Rectangle row = {m_panelX, m_panelY, m_panelW, 22}, b = {m_panelX + m_panelW - 16, m_panelY + 3, 16, 16};
                bool hover = CheckCollisionPointRec(GetMousePosition(), row);
                uiDrawText(name, (int)m_panelX, (int)m_panelY + 3, 16, hover ? kText : kSubtle);
                tickBox(b, on, hover);
                if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { on = !on; m_mouseUsed = true; saveSettings(); }
                m_panelY += 23;
            };
            if (m_tool == SketchTool::Select || sketchDraws()) check("Draw construction lines  (X)", m_newConstruction);
            check("Grid", m_showGrid);
            check("Snap to the grid", m_snapGrid);
            check("Closed areas in blue", m_showProfiles);
            check("Points", m_showPoints);
            check("Dimensions", m_showDims);
            check("Constraints", m_showRules);
            check("Construction lines", m_showConstruction);
            check("Slice (cut the part here)", m_slice);
            m_panelY += 6;
            if (!sk->canvasData.empty()) {
                panelText("Picture (canvas)", kText);
                panelNumber(24, "  Width (mm)", sk->canvasWidth);
                sk->canvasWidth = std::max(0.1f, sk->canvasWidth);
                panelNumber(25, "  Centre X", sk->canvasPos.x);
                panelNumber(26, "  Centre Y", sk->canvasPos.y);
                panelNumber(27, "  Opacity (%)", sk->canvasOpacity);
                if (panelButton("Remove picture")) { beginChange(); currentSketch()->canvasData.clear(); return; }
                m_panelY += 6;
            }
            float off = sk->planeOffset;
            if (panelNumber(15, "Plane offset (mm)", off)) {
                // Slide the whole sketch along its normal (for lofts, or sketching above something).
                sk->plane.origin = Vector3Add(sk->plane.origin, Vector3Scale(sk->plane.n, off - sk->planeOffset));
                sk->planeOffset = off;
                rebuild();
            }
            float tilt = sk->planeTilt;
            if (panelNumber(28, "Plane tilt (deg)", tilt)) {
                // Tip the sketch about its red (X) axis: for holes and features at an angle.
                tiltPlane(sk->plane, tilt - sk->planeTilt);
                sk->planeTilt = tilt;
                rebuild();
            }
        }
        m_panelY += 8;
        if (panelButton("Look at sketch")) lookAt(sk->plane);
        if (panelButton("Finish sketch")) { finishSketch(); return; }
        break;
    }
    case Mode::Parameters: {
        beginPanel(x, kToolbarH, kPanelW, "Parameters");
        panelText("Type a name in any number box, like width / 2. When you change a parameter, everything using it follows.", kSubtle);
        int remove = -1;
        for (size_t i = 0; i < m_doc.params.size(); i++) {
            Param& p = m_doc.params[i];
            float nameW = 92, exprW = m_panelW - nameW - 46;
            std::string name = p.name, expr = p.expr;
            bool ch = textField(200 + (int)i, {m_panelX, m_panelY, nameW, 24}, name);
            uiDrawText("=", (int)(m_panelX + nameW + 6), (int)m_panelY + 3, 18, kSubtle);
            ch |= textField(300 + (int)i, {m_panelX + nameW + 20, m_panelY, exprW, 24}, expr);
            Rectangle del = {m_panelX + m_panelW - 20, m_panelY + 2, 20, 20};
            bool hv = CheckCollisionPointRec(GetMousePosition(), del);
            icon(Icon::Delete, del, hv ? col::error : col::subtle);
            if (hv) setTip(400 + (int)i, del, "Delete parameter", nullptr);
            if (hv && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { remove = (int)i; m_mouseUsed = true; }
            m_panelY += 28;
            if (ch) {
                if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                // Renaming: formulas that used the old name keep working with the new one.
                if (name != m_doc.params[i].name && isValidName(m_doc.params[i].name) && isValidName(name))
                    renameParameter(m_doc.params[i].name, name);
                m_doc.params[i].name = name;
                m_doc.params[i].expr = expr;
                m_dirty = true;
                rebuild();
            }
            const Param& q = m_doc.params[i];
            // A plain number gets a slider: drag it and watch the part change.
            char* endp = nullptr;
            double num = q.expr.empty() ? 0 : std::strtod(q.expr.c_str(), &endp);
            bool plain = !q.expr.empty() && endp && *endp == 0 && q.error.empty();
            if (!plain) {
                std::string info = q.error.empty() ? "  = " + fmt((float)q.value) : "  " + q.error;
                panelText(info.c_str(), q.error.empty() ? kSubtle : kError);
                if (m_sliderParam == (int)i) m_sliderParam = -1;
                continue;
            }
            bool dragging = m_sliderParam == (int)i;
            float lo = dragging ? m_sliderLo : (num >= 0 ? 0.0f : (float)(2 * num));
            float hi = dragging ? m_sliderHi : (num > 0 ? (float)(2 * num) : num < 0 ? 0.0f : 10.0f);
            Rectangle bar = {m_panelX + 8, m_panelY + 6, m_panelW - 70, 4};
            DrawRectangleRec(bar, col::border);
            float t = hi > lo ? std::clamp((float)((num - lo) / (hi - lo)), 0.0f, 1.0f) : 0.5f;
            DrawRectangle((int)bar.x, (int)bar.y, (int)(bar.width * t), (int)bar.height, kAccent);
            Rectangle knob = {bar.x + bar.width * t - 5, m_panelY, 10, 16};
            DrawRectangleRec(knob, dragging ? kAccent : col::text);
            DrawRectangleLinesEx(knob, 1.0f, col::border);
            std::string range = fmt(lo) + " - " + fmt(hi);
            uiDrawText(range.c_str(), (int)(bar.x + bar.width + 10), (int)m_panelY, 13, kSubtle);
            Rectangle hit = {bar.x - 6, m_panelY - 2, bar.width + 12, 20};
            Vector2 mp = GetMousePosition();
            if (!dragging && CheckCollisionPointRec(mp, hit) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
                m_sliderParam = (int)i;
                m_sliderLo = lo;
                m_sliderHi = hi;
                beginChange();
                dragging = true;
            }
            if (dragging) {
                m_mouseUsed = true;
                if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                    float u = std::clamp((mp.x - bar.x) / bar.width, 0.0f, 1.0f);
                    double v = lo + u * (hi - lo);
                    // round to a tidy step: 1, 2 or 5 times a power of ten, about 1/100 of the range
                    double raw = std::max(1e-6, (double)(hi - lo) / 100.0), p10 = std::pow(10.0, std::floor(std::log10(raw)));
                    double step = raw / p10 < 2 ? p10 : raw / p10 < 5 ? 2 * p10 : 5 * p10;
                    v = std::round(v / step) * step;
                    if (std::fabs(v - num) > step * 0.01) {
                        m_doc.params[i].expr = fmt((float)v);
                        m_dirty = true;
                        rebuild();
                    }
                } else {
                    m_sliderParam = -1;
                }
            }
            m_panelY += 22;
        }
        if (remove >= 0) {
            beginChange();
            m_doc.params.erase(m_doc.params.begin() + remove);
            m_focusField = -1;
            rebuild();
        }
        if (panelButton("Add parameter")) {
            beginChange();
            Param p;
            int n = (int)m_doc.params.size() + 1;
            auto taken = [&](const std::string& nm) {
                for (const Param& o : m_doc.params) if (o.name == nm) return true;
                return false;
            };
            while (taken("p" + std::to_string(n))) n++;
            p.name = "p" + std::to_string(n);
            p.expr = "10";
            m_doc.params.push_back(p);
            rebuild();
            m_focusField = 200 + (int)m_doc.params.size() - 1;
            m_fieldBuf = p.name;
            m_fieldFresh = true;
            m_focusFrame = m_frame;
            m_fieldUndoTaken = true;
        }
        if (!m_paramError.empty()) panelText(("Problem: " + m_paramError).c_str(), kError);
        // Variants: the design table. Each row is a named set of these values (S / M / L...).
        m_panelY += 6;
        DrawLine((int)m_panelX, (int)m_panelY, (int)(m_panelX + m_panelW), (int)m_panelY, col::border);
        m_panelY += 6;
        panelText("VARIANTS (design table)", kText);
        int cur = currentVariant(m_doc);
        int dropVar = -1;
        for (size_t i = 0; i < m_doc.variants.size(); i++) {
            Variant& v = m_doc.variants[i];
            bool on = cur == (int)i;
            Rectangle mark = {m_panelX, m_panelY + 2, 4, 20};
            if (on) DrawRectangleRec(mark, kAccent);
            std::string name = v.name;
            float useW = 46, nameW = m_panelW - useW - 40;
            if (textField(1200 + (int)i, {m_panelX + 8, m_panelY, nameW, 24}, name) && name != v.name) {
                if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                v.name = name;
                m_dirty = true;
            }
            std::string sum;  // what it sets, for the tip
            for (const Param& p : m_doc.params) {
                auto it = v.values.find(p.name);
                if (it != v.values.end()) sum += (sum.empty() ? "" : "\n") + p.name + " = " + it->second;
            }
            Rectangle useR = {m_panelX + 12 + nameW, m_panelY, useW, 24};
            if (button(useR, on ? "On" : "Use", on)) switchVariant((int)i);
            if (CheckCollisionPointRec(GetMousePosition(), useR)) setTip(1400 + (int)i, useR, ("Variant " + v.name).c_str(), sum.c_str());
            Rectangle del = {m_panelX + m_panelW - 20, m_panelY + 2, 20, 20};
            bool hv = CheckCollisionPointRec(GetMousePosition(), del);
            icon(Icon::Delete, del, hv ? col::error : col::subtle);
            if (hv) setTip(1300 + (int)i, del, "Delete variant", nullptr);
            if (hv && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { dropVar = (int)i; m_mouseUsed = true; }
            m_panelY += 28;
        }
        if (dropVar >= 0) {
            beginChange();
            m_doc.variants.erase(m_doc.variants.begin() + dropVar);
            if (m_lastVariant >= dropVar) m_lastVariant--;
            m_focusField = -1;
            m_dirty = true;
        }
        if (m_doc.variants.empty())
            panelText("Save the values above as a variant, change them, save again: then switch between sizes with one click and export them all.", kSubtle);
        if (!m_doc.params.empty() && panelButton("Save values as new variant")) {
            beginChange();
            static const char* sizes[] = {"S", "M", "L", "XL"};
            size_t n = m_doc.variants.size();
            std::string nm = n < 4 ? sizes[n] : "Variant " + std::to_string(n + 1);
            m_doc.variants.push_back(captureVariant(m_doc, nm));
            m_lastVariant = (int)n;
            m_dirty = true;
            message("Saved the parameters as variant " + nm + " (click its name to rename it)");
        }
        if (cur < 0 && m_lastVariant >= 0 && m_lastVariant < (int)m_doc.variants.size()) {
            std::string up = "Update " + m_doc.variants[m_lastVariant].name + " with these values";
            if (panelButton(up.c_str())) {
                beginChange();
                std::string nm = m_doc.variants[m_lastVariant].name;
                m_doc.variants[m_lastVariant] = captureVariant(m_doc, nm);
                m_dirty = true;
            }
        }
        if (m_doc.variants.size() > 1 && panelButton("Export STL of every variant")) exportVariants();
        if (panelButton("Done")) enterModel();
        break;
    }
    case Mode::Measure: {
        beginPanel(x, kToolbarH, kPanelW, "Measure");
        panelText("Click two points for a distance, a third for the angle at the middle one. Corners and sketch points snap. Esc when done.", kSubtle);
        if (m_measurePts.size() >= 2) {
            Vector3 d = Vector3Subtract(m_measurePts[1], m_measurePts[0]);
            std::string dist = "Distance: " + fmt(Vector3Length(d)) + " mm";
            panelText(dist.c_str(), kText);
            std::string dx = "X: " + fmt(std::fabs(d.x)) + "   Y: " + fmt(std::fabs(d.z)) + "   Z: " + fmt(std::fabs(d.y));
            panelText(dx.c_str(), kSubtle);
            if (m_measurePts.size() == 3) {
                Vector3 a = Vector3Subtract(m_measurePts[0], m_measurePts[1]);
                Vector3 b = Vector3Subtract(m_measurePts[2], m_measurePts[1]);
                float la = Vector3Length(a), lb = Vector3Length(b);
                float ang = (la > 1e-6f && lb > 1e-6f) ? std::acos(std::clamp(Vector3DotProduct(a, b) / (la * lb), -1.0f, 1.0f)) * RAD2DEG : 0;
                std::string t = "Angle at point 2: " + fmt(ang) + " deg";
                panelText(t.c_str(), kText);
                std::string d2 = "Second leg: " + fmt(lb) + " mm";
                panelText(d2.c_str(), kSubtle);
            } else {
                panelText("Click a third point to get an angle.", kSubtle);
            }
        } else if (m_measurePts.size() == 1) {
            panelText("Now click the second point.", kText);
        }
        if (m_measureFace >= 0) {
            std::string a = "Face under cursor: " + fmt(m_measureFaceArea) + " mm2";
            panelText(a.c_str(), kText);
            std::string pr = "Edge length around it: " + fmt(m_measureFacePerim) + " mm";
            panelText(pr.c_str(), kSubtle);
        }
        if (panelButton("Done")) enterModel();
        break;
    }
    case Mode::Model: {
        Feature* f = m_doc.find(m_selectedFeature);
        if (!f && m_bodyPanel) {
            int id = m_selectedBody;
            beginPanel(x, kToolbarH, kPanelW, "Body", m_doc.bodyName(id));
            std::string name = m_doc.bodyNames.count(id) ? m_doc.bodyNames[id] : "";
            if (panelTextField(98, "Name", name)) m_doc.bodyNames[id] = name;
            bool off = m_hiddenBodies.count(id) > 0;
            if (panelButton(off ? "Show" : "Hide")) { if (off) m_hiddenBodies.erase(id); else m_hiddenBodies.insert(id); }
            if (m_build.bodyIds.size() > 1) {
                if (panelButton("Show only this body")) {
                    m_hiddenBodies.clear();
                    for (int o : m_build.bodyIds)
                        if (o != id) m_hiddenBodies.insert(o);
                }
                if (!m_hiddenBodies.empty() && panelButton("Show all bodies")) m_hiddenBodies.clear();
            }
            panelText("Colour: click Colour in INSPECT while this body is picked. Right-click a body in the browser to show only it.", kSubtle);
            if (panelButton("Close")) m_bodyPanel = false;
            break;
        }
        if (!f) break;
        m_bodyPanel = false;
        beginPanel(x, kToolbarH, kPanelW, stepTypeName(*f), f->name);
        int idx = m_doc.indexOf(f->id);
        if (f->type == FeatureType::Sketch) {
            std::string t = "Sketch on " + sketchOn(*f) + ", " + std::to_string(f->shapes.size()) + " shape(s)";
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::Construct) {
            panelText(conSummary(*f).c_str(), kSubtle);
        } else if (f->type == FeatureType::Thread) {
            std::string t = std::string(f->threadInside ? "Nut thread, pitch " : "Bolt thread, pitch ") + fmt(f->pitch) + " mm, " + fmt(f->distance) + " mm long";
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::Move) {
            const bool one = f->angle != 0;
            const Vector3 by = toUser(f->move), turn = toUser(f->turn);
            std::string t = "Move " + fmt(by.x) + ", " + fmt(by.y) + ", " + fmt(by.z) + " mm, turn " +
                            (one ? fmt(shownNumber(f->angle)) + "\xC2\xB0 about " + "XYZ"[swapUpAxis(std::clamp(f->moveAxis, 0, 2))] : fmt(turn.x) + ", " + fmt(turn.y) + ", " + fmt(turn.z) + "\xC2\xB0");
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::BodyShell) {
            std::string t = "Shell, " + fmt(f->wall) + " mm wall, " + std::to_string(f->edges.size()) + " open face(s)";
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::EdgeFillet) {
            std::string t = std::string(f->edgeChamfer ? "Chamfer " : "Fillet ") + std::to_string(edgeCount(f->edges)) + " edge(s), " +
                            fmt(f->edgeSize) + (f->edgeTwo ? (f->edgeChamfer ? " x " : " to ") + fmt(f->edgeSize2) : "") + " mm";
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::Split) {
            const char* axes[3] = {"X", "Y", "Z"};
            std::string t = "Split " + m_doc.bodyName(std::max(1, f->body)) + (f->conId < 0 && f->splitBy ? std::string(f->splitBy == 2 ? " along " + (m_doc.find(f->sketchId) ? m_doc.find(f->sketchId)->name : "a deleted sketch") : " along a flat face") : f->conId >= 0 ? " along " + (m_doc.find(f->conId) ? m_doc.find(f->conId)->name : "a deleted plane") + (f->distance ? ", " + fmt(f->distance) + " mm from it" : std::string())
                                               : std::string(" across ") + axes[swapUpAxis(std::clamp(f->moveAxis, 0, 2))] + " at " + fmt(shownNumber(f->distance)) + " mm") +
                            (f->combineOp == 0 ? ", other half to " + m_doc.bodyName(f->sourceId) : std::string(", other half removed"));
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::Rib) {
            std::string t = "Rib, " + fmt(f->distance) + " mm thick";
            panelText(t.c_str(), kSubtle);
        } else if (isSheetFeature(f->type)) {
            panelText(sheetSummary(*f).c_str(), kSubtle);
        } else if (f->type == FeatureType::Coil) {
            std::string t = "Coil, " + fmt(f->coilTurns) + " turns, pitch " + fmt(f->pitch) + " mm, " + (f->coilSquare ? "square " : "round ") + fmt(f->coilWire) + " mm wire";
            panelText(t.c_str(), kSubtle);
        } else if (isFaceFeature(f->type)) {
            panelText(faceSummary(*f).c_str(), kSubtle);
        } else if (f->type == FeatureType::Web || f->type == FeatureType::Bounding) {
            panelText(solidSummary(*f).c_str(), kSubtle);
        } else if (f->type == FeatureType::LayFlat) {
            std::string t = m_doc.bodyName(std::max(1, f->body)) + " laid flat on a face" + (f->angle != 0 && f->angle != 360 ? ", turned " + fmt(f->angle) + "\xC2\xB0" : std::string());
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::Scale) {
            std::string t = "Scale " + m_doc.bodyName(std::max(1, f->body)) + " by " + fmt(f->scale);
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::Import) {
            std::string t = !f->parts.empty() ? (f->linkPath.empty() ? "Component, no longer linked to " : "Component from ") + f->meshFile
                          : (f->meshSurfaces.empty() ? "Mesh " : "STEP body from ") + f->meshFile + (f->cut ? " cut from " : " in ") + (f->body == 0 ? std::string("all bodies") : m_doc.bodyName(f->body)) +
                            (f->scale != 1 ? ", scale " + fmt(f->scale) : std::string());
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::Joint) {
            std::string t = partName(f->body) + " onto " + partName(f->sourceId) + ", gap " + fmt(f->distance) + " mm, turn " + fmt(f->angle) + "\xC2\xB0" +
                            (f->motion == 1 ? ", turns " + fmt(f->motionMin) + " to " + fmt(f->motionMax) + "\xC2\xB0"
                             : f->motion == 2 ? ", slides " + fmt(f->motionMin) + " to " + fmt(f->motionMax) + " mm" : std::string());
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::Remove) {
            panelText(("Takes " + bodyNames(f->moveBodies) + " away. Delete this step to get it back.").c_str(), kSubtle);
        } else if (f->type == FeatureType::Combine) {
            const char* ops[4] = {"Join", "Cut", "Intersect", "Hull round"};
            std::string t = std::string(ops[std::clamp(f->combineOp, 0, 3)]) + " " + m_doc.bodyName(f->sourceId) + (f->combineOp == 3 ? " and " : " into ") + m_doc.bodyName(f->body);
            panelText(t.c_str(), kSubtle);
        } else if (f->type == FeatureType::Pattern || f->type == FeatureType::Mirror) {
            const Feature* src = m_doc.find(f->sourceId);
            std::string t = std::string(f->type == FeatureType::Pattern ? "Pattern of " : "Mirror of ") + (f->sourceId == 0 ? std::string("the whole part") : src ? src->name : std::string("?"));
            panelText(t.c_str(), kSubtle);
        } else {
            const Feature* sk = m_doc.find(f->sketchId);
            std::string t = std::string(f->type == FeatureType::Extrude ? "Extrude " : f->type == FeatureType::Loft ? "Loft " : f->type == FeatureType::Hole ? "Hole " : f->type == FeatureType::Sweep ? "Sweep " : "Revolve ") +
                            "(" + operationName(*f) + ") from " + (sk ? sk->name : "?");
            panelText(t.c_str(), kSubtle);
        }
        if (f->type != FeatureType::Sketch && f->type != FeatureType::Construct && f->type != FeatureType::Combine && f->type != FeatureType::Joint && f->parts.empty() && f->moveBodies.empty() && maxBody(-1) > 1) {
            std::string t = f->body == 0 ? std::string("In: all bodies") : "In: " + m_doc.bodyName(f->body);
            panelText(t.c_str(), kSubtle);
        }
        if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty())
            panelText(m_build.errors[idx].c_str(), problemColor(idx));
        if (m_build.timedOut.count(f->id) && panelButton("Let it run to the end...")) { runToEnd(f->id); return; }
        if (f->type != FeatureType::Remove && panelButton(f->type == FeatureType::Sketch ? "Edit sketch" : "Edit")) { editFeature(f->id); return; }
        {
            std::string name = f->name;
            if (panelTextField(95, "Name", name) && !name.empty()) f->name = name;
        }
        {
            float bw = (m_panelW - 8) / 2;
            Rectangle l = {m_panelX, m_panelY, bw, 26}, r = {m_panelX + bw + 8, m_panelY, bw, 26};
            bool first = idx <= 0, last = idx >= (int)m_doc.features.size() - 1;
            if (button(l, "< Earlier", false, !first)) { moveFeature(f->id, -1); return; }
            if (button(r, "Later >", false, !last)) { moveFeature(f->id, +1); return; }
            m_panelY += 34;
        }
        if (con::typeOf(f->conKind) == ConGeom::Plane && f->type == FeatureType::Construct && conGeom(f->id) && panelButton("Sketch on it  (K)")) { startSketch(); return; }
        if (f->type == FeatureType::Sketch || f->type == FeatureType::Construct) {
            if (panelButton(f->hidden ? "Show" : "Hide")) { f->hidden = !f->hidden; m_dirty = true; updateTitle(); }
        }
        if (f->type != FeatureType::Remove && panelButton("Duplicate  (Ctrl+D)")) { duplicateFeature(f->id); return; }
        if (panelButton("Delete")) { deleteFeature(f->id); return; }
        panelText("Tip: double-click a timeline item to edit it.", kSubtle);
        break;
    }
    }
}

void App::drawStatus() {
    int h = ui::screenHi(), w = ui::screenWi();
    DrawRectangle(0, h - kStatusBarH, w, kStatusBarH, col::strip);
    DrawLine(0, h - kStatusBarH, w, h - kStatusBarH, col::ribbonLine);

    std::string hint;
    switch (m_mode) {
    case Mode::Model:
        break;  // the keys, below
    case Mode::PickPlane:   hint = m_replaceSketch >= 0 ? "Click the plane or flat face the sketch should sit on. Esc: cancel." : !m_sketchImport.empty() ? "Click the plane or flat face the drawing should lie on. Esc: cancel." : "Click a plane or a flat face to sketch on. Esc: cancel."; break;
    case Mode::PickProfile: hint = m_newFeatureType == FeatureType::Rib ? "Click an open line. Esc: cancel." : m_newPipe ? "Click the line, curve or outline that the pipe follows. Esc: cancel." : m_newFeatureType == FeatureType::Extrude && !m_build.empty ? "Click inside a closed shape, or a flat face of the part. Esc: cancel." : "Click inside a closed shape. Esc: cancel."; break;
    case Mode::EditFeature:
        hint = toolOpen() != ToolKind::None ? toolHint()
             : editingConstruct() ? conHint() + " Enter: OK, Esc: cancel."
             : solidPicks() ? solidHint()
             : editingMirror() ? "Click a flat face or a construction plane to mirror across. Enter: OK, Esc: cancel."
             : conWanted() == ConGeom::Plane ? "Click a construction plane to use it. Enter: OK, Esc: cancel."
             : editingPattern() ? (m_doc.find(m_featureId)->circular ? "Type a number. Click something round to go around it, or a construction axis. Enter: OK, Esc: cancel."
                                                                     : "Type a number. Click an edge or a construction axis to go along it. Enter: OK, Esc: cancel.")
             : conWanted() == ConGeom::Axis ? "Type a number, or click a construction axis to use it. Enter: OK, Esc: cancel."
             : faceTool() ? faceHint()
             : pickingEnd() ? "Click the face where the extrude should end. Enter: OK, Esc: cancel."
             : editingLayFlat() ? "Click the face that should lie on the print bed. Enter: OK, Esc: cancel."
             : pickingHinge() ? "Click an edge of the body it sits on: the hinge line. Enter: OK, Esc: cancel."
             : editingJoint() ? "Click a flat face of the part to move, then the face it should sit on. The dots are holes, corners and edges it can hold on to."
             : editingFaces() ? "Click faces to leave them open (click again to close). Type the wall. Enter: OK, Esc: cancel."
             : editingEdges() ? "Click edges to round them, or a flat face for all of its edges (click again to remove). Type the size. Enter: OK, Esc: cancel."
             : editingFlange() ? "Click edges of the sheet (click again to take one out). Type a number. Enter: OK, Esc: cancel."
             : pickingAreas()  ? "Type a number. Click another closed area of the sketch to add it, or one that is in to take it out. Enter: OK, Esc: cancel."
                              : "Type a number. Enter: OK, Esc: cancel.";
        break;
    case Mode::Measure:     hint = "Click points: 2 for distance, 3 for angle. Hover a face for its area. Esc: done."; break;
    case Mode::Parameters:  hint = "Name = value or formula. Use the names in any number box. Esc: done."; break;
    case Mode::Sketch:
        switch (m_tool) {
        case SketchTool::Select:
            if (m_sketchWait != SketchWait::None) { hint = m_sketchWait == SketchWait::Offset ? "Offset: click the line or shape to go around. Esc: stop." : "Click the shape to copy, or drag a box over several. Esc: stop."; break; }
            if (const Feature* f = currentSketch(); f && f->shapes.empty()) { hint = "L: line, R: rectangle, C: circle, A: arc. S: search all tools. Enter: finish sketch."; break; }
            hint = "Drag a point, line or circle edge to change it, the inside to move it. Double-click a line: all that is joined. D: dimension. L/R/C: draw. Enter: finish sketch."; break;
        case SketchTool::Arc:
            hint = m_linePts.empty() ? "Click where the arc starts (or keep going from a line)."
                 : m_arcPending ? "Click a point the arc should pass through."
                 : m_linePts.size() == 1 ? "Click where the arc ends."
                 : "Click where the arc ends; it follows on smoothly. L: back to lines. Click the start point to close. Esc: stop.";
            break;
        case SketchTool::Line:
            hint = m_linePts.empty() ? "Click to start a line." : "Click the next point, or type length, Tab, angle, Enter. Press the last point and pull: arc. Ctrl: no snapping. Ctrl+Z: one point back. Esc: stop.";
            break;
        case SketchTool::Rect:
            hint = m_started ? "Click the opposite corner, or type width, Tab, height, Enter." : "Click the first corner.";
            break;
        case SketchTool::Circle3:
            hint = m_c3Pts.empty() ? "Click the first point on the circle." : (m_c3Pts.size() == 1 ? "Click the second point." : "Click the third point: the circle goes through all three.");
            break;
        case SketchTool::Circle2:
            hint = m_started ? "Click the point straight across, or type a diameter + Enter." : "Click a point on the circle.";
            break;
        case SketchTool::Rect3:
            hint = m_c3Pts.empty() ? "Click the first corner." : m_c3Pts.size() == 1 ? "Click the other end of that side: it can point any way." : "Click how wide it gets.";
            break;
        case SketchTool::ArcCentre:
            hint = m_c3Pts.empty() ? "Click the centre of the arc." : m_c3Pts.size() == 1 ? "Click where the arc starts." : "Go round the way you want and click where it ends.";
            break;
        case SketchTool::Gear:
            hint = "Click where the centre of the gear goes. Sizes are in the panel. Esc: done.";
            break;
        case SketchTool::Paste:
            hint = "Click where the copy goes (its middle follows the cursor). Esc: cancel.";
            break;
        case SketchTool::Ellipse:
            hint = !m_started ? "Click the centre of the ellipse." : (m_c3Pts.empty() ? "Click the end of the long side (sets width and angle), or type width, Tab, height, Enter." : "Click to set the height, or type it + Enter.");
            break;
        case SketchTool::RectCenter:
            hint = m_started ? "Click a corner, or type width, Tab, height, Enter." : "Click the centre of the rectangle.";
            break;
        case SketchTool::Circle:
            hint = m_started ? "Click to set the size, or type a diameter + Enter." : "Click the centre.";
            break;
        case SketchTool::Slot:
            hint = !m_started ? "Click the middle of the first end." : m_c3Pts.empty() ? "Click the middle of the other end, or type a length and Enter." : "Click how wide it gets, or type the width and Enter.";
            break;
        case SketchTool::Text:
            hint = "Click where the text should start (bottom left).";
            break;
        case SketchTool::Project:
            hint = "Click a flat face of the part, or an edge: it becomes lines in this sketch that follow the part.";
            break;
        case SketchTool::Intersect:
            hint = "Click inside the outline where the sketch cuts the part, or one of its edges: it becomes lines that follow the part.";
            break;
        case SketchTool::Extend:
            hint = "Click near the straight end of a line: it grows (shown in green) until it meets the next shape.";
            break;
        case SketchTool::Trim:
            hint = "Click the piece to cut away (shown in red), or hold the button down and run over everything that should go.";
            break;
        case SketchTool::Fillet:
            hint = m_filletFirst >= 0 ? "Click the line it should meet: both are cut or made longer to the corner." : "Click a corner to round it, then type the radius. Or click two lines that don't meet.";
            break;
        case SketchTool::Spline:
            hint = m_linePts.empty() ? "Click where the curve starts." : "Click more points. Click the first point to close the curve, Enter to stop.";
            break;
        case SketchTool::Rule:
            hint = ruleHint();
            break;
        case SketchTool::Dimension:
            hint = m_dimFirstShape < 0 ? "Click the first point (a corner, end, centre, or the origin)."
                                       : "Now click a point on the shape to place. Then type the X and Y distances in the panel.";
            break;
        case SketchTool::Honeycomb:
            hint = "Set the cell size, wall and margin, then Apply (or Enter).";
            break;
        case SketchTool::Pattern:
            hint = m_spCircular ? "Click the centre to go around, set the count in the panel, then Apply (or Enter). Esc: cancel." : "Set the count and spacing in the panel, then Apply (or Enter). Esc: cancel.";
            break;
        case SketchTool::Mirror:
            hint = "Click a straight line, or the red or green axis, to mirror the shape across it. Esc: cancel.";
            break;
        case SketchTool::Polygon:
            hint = m_started ? "Click to set size and rotation, or type the size, Tab, number of sides, Enter." : "Click the centre.";
            break;
        case SketchTool::SlotOverall:
            hint = !m_started ? "Click one end of the slot, right at the tip." : m_c3Pts.empty() ? "Click the other tip, or type the whole length and Enter." : "Click how wide it gets, or type the width and Enter.";
            break;
        case SketchTool::SlotCentre:
            hint = !m_started ? "Click the middle of the slot." : m_c3Pts.empty() ? "Click the middle of one end, or type a length and Enter." : "Click how wide it gets, or type the width and Enter.";
            break;
        case SketchTool::SlotArc:
            hint = !m_started ? "Click the middle of the first end." : m_c3Pts.empty() ? "Click the middle of the other end." : m_c3Pts.size() == 1 ? "Click a point the slot bends through." : "Click how wide it gets, or type the width and Enter.";
            break;
        case SketchTool::MidLine:
            hint = m_started ? "Click one end: the other goes as far the other way. Or type the whole length and Enter." : "Click the middle of the line.";
            break;
        case SketchTool::Point:
            hint = "Click where the point goes: constraints and dimensions can hold on to it. Esc: done.";
            break;
        case SketchTool::TanCircle:
            hint = m_tanLines.empty() ? "Click a straight line that the circle should touch." : m_tanLines.size() == 1 ? "Click the next line it should touch." : "Click a third line, or click (or type) how big it gets.";
            break;
        case SketchTool::Break:
            hint = "Click a line or an arc where it should be broken in two. Near a crossing it breaks right there.";
            break;
        case SketchTool::Move:
            hint = m_mvFrom ? "Click where that point should go. Esc: not that point." : "Click a point on it, then where that should go. Or type numbers in the panel. Enter: OK, Esc: cancel.";
            break;
        }
        break;
    }

    if (m_drawingWs) {
        hint = drawingHint();
    }
    if (m_renderWs) {
        hint = renderHint();
    }
    // Right side: read-outs in fixed cells, like an engineering status bar
    const float ty = (float)h - kStatusBarH + 5;
    std::vector<std::pair<std::string, float>> cells;  // text, least width
    if (m_mode == Mode::Sketch && m_mouseOnPlane && !m_drawingWs && !m_renderWs) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "X  %.2f", m_mouse2D.x); cells.push_back({buf, 74});
        std::snprintf(buf, sizeof(buf), "Y  %.2f", m_mouse2D.y); cells.push_back({buf, 74});
    }
    if (!m_build.empty) {
        Vector3 size = Vector3Subtract(m_build.boundsMax, m_build.boundsMin);
        cells.push_back({fmt(size.x) + " x " + fmt(size.z) + " x " + fmt(size.y), 0});
    }
    cells.push_back({m_build.empty ? "No body" : std::to_string(m_build.tris.size()) + " tri", 62});
    cells.push_back({"mm", 0});
    float cx = (float)w - 4;
    for (int i = (int)cells.size() - 1; i >= 0; i--) {
        const float cw = std::max(cells[i].second, std::round(textWidth(cells[i].first, 12)) + 18);
        cx -= cw;
        Rectangle cr = {cx, (float)h - kStatusBarH + 3, cw - 3, (float)kStatusBarH - 6};
        DrawRectangleRec(cr, col::panel);
        DrawRectangleLinesEx(cr, 1.0f, col::border);
        text(cells[i].first, std::round(cr.x + (cr.width - textWidth(cells[i].first, 12)) / 2), cr.y + 3, 12, col::text);
    }

    // Left side: what to do now, or the most used keys
    const float room = cx - 12;
    if (hint.empty()) {
        static const char* keys[][2] = {{"K", "sketch"}, {"E", "extrude"}, {"F", "fillet"}, {"Q", "press pull"}, {"M", "move"}, {"I", "measure"}, {"V", "hide/show"},
            {"S", "search"}, {"F6", "fit"}, {"0-3", "views"}, {"F1", "all keys"}, {"Right drag", "orbit"}, {"Middle drag", "pan"}, {"Wheel", "zoom"}};
        float x = 12;
        for (const auto& [key, what] : keys) {
            const float kw = textWidth(key, 12, Weight::Bold), ww = textWidth(what, 12);
            if (x + kw + 5 + ww > room) break;
            text(key, x, ty, 12, col::text, Weight::Bold);
            text(what, x + kw + 5, ty, 12, col::subtle);
            x += kw + 5 + ww + 16;
        }
    } else text(fit(hint, room - 12, 12), 12, ty, 12, col::subtle);

    drawMessage();
}

// The part as it is in view, twice the window's size, without panels, toolbars or the view cube:
// for showing a design to someone. Rendered off screen at 4x and shrunk to 2x for smooth edges.
Image App::renderView(int W, int H) {
    RenderTexture2D rt = LoadRenderTexture(W * 2, H * 2);
    if (rt.id == 0) return Image{};
    // the camera keeps its field of view; a different shape of picture shows more or less at the sides
    BeginTextureMode(rt);
    ClearBackground(col::bgTop);
    DrawRectangleGradientV(0, 0, W * 2, H * 2, col::bgTop, col::bgBottom);
    Vector3 cam = m_orbit.camera().position;
    SetShaderValue(m_shader, m_viewPosLoc, &cam, SHADER_UNIFORM_VEC3);
    BeginMode3D(m_orbit.camera());
    if (m_showGrid) drawGrid(topPlane(), 200, false);
    drawPart();
    EndMode3D();
    EndTextureMode();
    Image img = LoadImageFromTexture(rt.texture);
    UnloadRenderTexture(rt);
    ImageFlipVertical(&img);
    ImageResize(&img, W, H);
    return img;
}

bool App::renderPicture(const std::string& path) {
    Image img = renderView(GetScreenWidth() * 2, GetScreenHeight() * 2);
    if (!img.data) return false;
    bool ok = ExportImage(img, path.c_str());
    UnloadImage(img);
    return ok;
}

// 36 pictures, 10 degrees apart, once round the part, as a looping GIF (about 3 seconds).
bool App::renderTurntable(const std::string& path) {
    const int frames = 36;
    int W = 640, H = std::max(240, (int)(640.0f * GetScreenHeight() / std::max(1, GetScreenWidth())));
    H = std::min(H, 480);
    float yaw = m_orbit.yaw(), pitch = m_orbit.pitch(), dist = m_orbit.distance();
    Vector3 target = m_orbit.target();
    // spin round the middle of the part, far enough back that it stays in the picture all the way round
    Vector3 mid = Vector3Scale(Vector3Add(m_build.boundsMin, m_build.boundsMax), 0.5f);
    float radius = std::max(1.0f, Vector3Distance(m_build.boundsMin, m_build.boundsMax) / 2);
    float spinDist = radius / std::sin(22.5f * DEG2RAD) * 0.95f;
    std::vector<std::vector<uint8_t>> pics;
    for (int k = 0; k < frames; k++) {
        m_orbit.setView(mid, yaw + 360.0f * k / frames, pitch, spinDist);
        Image img = renderView(W, H);
        if (!img.data) break;
        ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        const uint8_t* d = (const uint8_t*)img.data;
        pics.emplace_back(d, d + (size_t)W * H * 4);
        UnloadImage(img);
    }
    m_orbit.setView(target, yaw, pitch, dist);
    return (int)pics.size() == frames && writeGif(path, W, H, pics, 8);
}

void App::exportTurntable() {
    if (missingSteps([this] { exportTurntable(); })) return;
    if (m_build.tris.empty()) { message("Nothing to film yet"); return; }
    std::string path = askExportFile("Animated GIF", "gif", "part-spin.gif");
    if (!path.empty()) m_turntablePending = path;
}

void App::draw() {
    m_tipId = -1;
    runPreviewJob();
    // While a question is open, everything under it is only a picture: the mouse is somewhere else.
    if (m_modal != Modal::None) ui::hideMouse(true);
    // An open menu sits on top of everything, so it gets the click before the widgets under it.
    m_menuClickTaken = false;
    m_dropShut.clear();
    const bool underDrop = m_menuOpen == 98 && CheckCollisionPointRec(GetMousePosition(), m_menuRect);
    if (m_menuOpen == 98 && !underDrop && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) || GetMouseWheelMove() != 0)) {
        m_menuOpen = -1;
        m_dropShut = m_dropKey;
    }
    if (m_menuOpen >= 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(GetMousePosition(), m_menuRect)) {
        const std::vector<float> rows = menuRows();
        const float my = GetMousePosition().y - m_menuRect.y;
        int row = (int)m_menuItems.size() - 1;
        while (row >= 0 && (my < rows[row] || my >= rows[row] + menuRowH())) row--;  // -1: on a line between categories
        if (row >= 0 && m_menuItems[row].enabled) {
            m_menuPick = m_menuItems[row].id;
            m_menuOpen = -1;
        }
        m_mouseUsed = true;
        m_menuClickTaken = true;
    }
    if (!m_turntablePending.empty() && m_frame >= 3) {
        std::string path = m_turntablePending;
        m_turntablePending.clear();
        if (renderTurntable(path)) message("Saved spinning picture " + path);
        else message("Could not write " + path);
    }
    if (!m_stressReportPending.empty()) exportStressReport();
    if (!m_picturePending.empty() && m_frame >= 3) {
        std::string path = m_picturePending;
        m_picturePending.clear();
        if (renderPicture(path)) message("Saved picture " + path);
        else message("Could not write " + path);
    }
    if (m_home) {
        drawHome();
        return;
    }
    if (m_renderWs) {
        drawRenderWorkspace();
        return;
    }
    if (m_drawingWs) {
        BeginDrawing();
        ui::beginUiSpace();
        ClearBackground(col::bgTop);
        drawDrawingSheet();
        if (underDrop) ui::hideMouse(true);
        drawDrawingPanel();  // the tree, the sheets and the card
        if (underDrop) ui::hideMouse(false);
        drawToolbar();
        drawStatus();
        drawKeysPanel();
        drawSettingsPanel();
        drawHistoryPanel();
        drawCommandSearch();
        drawMenu();
        drawTooltip();
        drawModal();
        desk::endFrame();
        return;
    }
    drawViewCube();  // renders into its own texture, before the main frame
    BeginDrawing();
    ui::beginUiSpace();  // 2D in UI pixels (the 3D view below still fills the whole window)
    ClearBackground(col::bgTop);
    DrawRectangleGradientV(0, kToolbarH, ui::screenWi(), ui::screenHi() - kToolbarH - kStatusH, col::bgTop, col::bgBottom);

    Vector3 cam = m_orbit.camera().position;
    SetShaderValue(m_shader, m_viewPosLoc, &cam, SHADER_UNIFORM_VEC3);

    const Feature* active = m_doc.find(m_sketchId);
    BeginMode3D(m_orbit.camera());
    ui::beginShiftedView();
    if (m_mode == Mode::Sketch && active) drawGrid(active->plane, 200, true);
    else if (m_showGrid) drawGrid(topPlane(), 200, false);

    drawPart();
    drawTool3D();
    drawFeatureFaces();
    drawPicks();
    drawBodyGhost();
    drawClashes();
    drawDropGhost();
    if (m_mode == Mode::Sketch && (m_tool == SketchTool::Trim || m_tool == SketchTool::Extend) && m_trimPreview.size() >= 2)
        if (const Feature* sk = currentSketch()) {
            rlDrawRenderBatchActive();
            rlDisableDepthTest();
            for (size_t i = 0; i + 1 < m_trimPreview.size(); i++)
                DrawCylinderEx(sk->plane.to3D(m_trimPreview[i]), sk->plane.to3D(m_trimPreview[i + 1]), pixelSize() * 2.0f, pixelSize() * 2.0f, 4, m_tool == SketchTool::Extend ? Color{40, 200, 80, 255} : Color{230, 40, 40, 255});
            rlDrawRenderBatchActive();
            rlEnableDepthTest();
        }
    if (m_mode == Mode::Sketch && m_tool == SketchTool::Fillet && m_cornerShape >= 0)
        if (const Feature* sk = currentSketch())
            for (const Shape& s : sk->shapes)
                if (s.id == m_cornerShape) {
                    rlDrawRenderBatchActive();
                    rlDisableDepthTest();
                    DrawSphere(sk->plane.to3D(m_cornerAt), pixelSize() * 5, kHighlight);
                    rlDrawRenderBatchActive();
                    rlEnableDepthTest();
                }
    if (m_mode == Mode::Sketch && m_tool == SketchTool::Honeycomb)
        if (const Feature* sk = currentSketch()) {
            std::string err;
            rlDrawRenderBatchActive();
            rlDisableDepthTest();
            for (const Shape& m : honeycomb(*sk, m_hcSource, m_hcCell, m_hcWall, m_hcMargin, err, m_hcStyle, m_hcSeed)) {
                Polygon2 o = shapeOutline(m);
                for (size_t i = 0; i < o.size(); i++)
                    DrawLine3D(sk->plane.to3D(o[i], 0.05f), sk->plane.to3D(o[(i + 1) % o.size()], 0.05f), Fade(kHighlight, 0.8f));
            }
            rlDrawRenderBatchActive();
            rlEnableDepthTest();
        }
    if (m_mode == Mode::Sketch && m_tool == SketchTool::Pattern)
        if (const Feature* sk = currentSketch()) {
            std::string err;
            rlDrawRenderBatchActive();
            rlDisableDepthTest();
            for (const Shape& m : sketchPatternCopies(err))
                for (const Polygon2& o : shapeLoops(m, sk->shapes))
                    for (size_t i = 0; i < o.size(); i++)
                        if (i + 1 < o.size() || shapeClosed(m))
                            DrawLine3D(sk->plane.to3D(o[i], 0.05f), sk->plane.to3D(o[(i + 1) % o.size()], 0.05f), Fade(kHighlight, 0.7f));
            rlDrawRenderBatchActive();
            rlEnableDepthTest();
        }
    if (m_mode == Mode::Sketch && m_tool == SketchTool::Mirror && m_mirrorHover)
        if (const Feature* sk = currentSketch()) {
            rlDrawRenderBatchActive();
            rlDisableDepthTest();
            Vector2 a = m_mirrorA, b = m_mirrorB;
            
            DrawCylinderEx(sk->plane.to3D(a), sk->plane.to3D(b), pixelSize() * 1.5f, pixelSize() * 1.5f, 4, kHighlight);
            // a preview of the copy
            for (const Shape& s : copiesOf(*sk, m_mirrorWhat)) {
                    std::string err;
                    Shape m = mirrorShape(s, m_mirrorA, Vector2Subtract(m_mirrorB, m_mirrorA), err);
                    if (err.empty())
                        for (const Polygon2& o : shapeLoops(m, sk->shapes))
                            for (size_t i = 0; i < o.size(); i++)
                                if (i + 1 < o.size() || shapeClosed(m))
                                    DrawLine3D(sk->plane.to3D(o[i], 0.05f), sk->plane.to3D(o[(i + 1) % o.size()], 0.05f), Fade(kHighlight, 0.6f));
                }
            rlDrawRenderBatchActive();
            rlEnableDepthTest();
        }
    if (m_mode == Mode::Sketch && (m_tool == SketchTool::Project || m_tool == SketchTool::Intersect) && !m_projLoops.empty()) {
        // the face outline that Project would copy, in orange
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        for (const auto& loop : m_projLoops)
            for (size_t i = 0; i < loop.size(); i++)
                DrawCylinderEx(loop[i], loop[(i + 1) % loop.size()], pixelSize() * 1.5f, pixelSize() * 1.5f, 4, kHighlight);
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    }
    const bool pulling = m_mode == Mode::PickProfile && m_hoverFace >= 0;  // extrude: a face instead of a sketch
    if (const Feature* f = pickingEnd() ? m_doc.find(m_featureId) : nullptr; f && f->edges.empty())  // nothing is built yet: show what will be
        if (const Feature* s = m_doc.find(f->sketchId)) {
            rlDrawRenderBatchActive();
            rlDisableDepthTest();
            drawRegionFill(*s, f->shapeId, {40, 120, 235, 150});
            for (int id : f->moreShapes) drawRegionFill(*s, id, {40, 120, 235, 150});
            rlDrawRenderBatchActive();
            rlEnableDepthTest();
        }
    const Feature* cutting = m_mode == Mode::EditFeature ? m_doc.find(m_featureId) : nullptr;
    if (faceTool() || pickingEnd() || (cutting && cutting->type == FeatureType::Split)) drawPickedFaces();
    else if (pickingFace() || pulling || editingMirror()) {
        // open faces in blue, the face under the mouse in orange (drawn on the part as it was before the shell)
        rlDrawRenderBatchActive();
        const Feature* f = m_doc.find(m_featureId);
        const Triangle3* hov = m_hoverFace >= 0 && m_hoverFace < (int)m_edgeBuild.tris.size() ? &m_edgeBuild.tris[m_hoverFace] : nullptr;
        EdgeRef hf = hov ? EdgeRef{hov->a, hov->a, hov->normal, {}} : EdgeRef{};
        const bool joint = editingJoint();
        const int whole = pulling ? wholeFace(m_hoverFace) : -1;
        const std::set<int> under(m_facePointTris.begin(), m_facePointTris.end());
        for (int k = 0; k < (int)m_edgeBuild.tris.size(); k++) {
            const Triangle3& t = m_edgeBuild.tris[k];
            bool picked = false;
            if (f && !(joint && f->edges.size() >= 2)) for (size_t e = 0; e < f->edges.size(); e++)
                if (sameFace(f->edges[e], t.a, t.normal) && (!joint || bodyOfTri(m_edgeBuild, k) == (e == 0 ? f->body : f->sourceId))) picked = true;
            // (a joint takes one face of one part, not all that lie as high)
            bool hovered = hov && (joint ? under.count(k) > 0 : whole >= 0 ? wholeFace(k) == whole : sameFace(hf, t.a, t.normal));
            if (!picked && !hovered) continue;
            Color c = hovered ? Color{kHighlight.r, kHighlight.g, kHighlight.b, 110} : Color{40, 140, 255, 90};
            Vector3 lift = Vector3Scale(t.normal, pixelSize() * 0.5f);
            Vector3 a = Vector3Add(t.a, lift), b = Vector3Add(t.b, lift), cc = Vector3Add(t.c, lift);
            DrawTriangle3D(a, b, cc, c);
            DrawTriangle3D(a, cc, b, c);
        }
        rlDrawRenderBatchActive();
    }
    if (auto gone = m_build.lostEdges.find(m_mode == Mode::EditFeature ? m_featureId : m_replaceSketch >= 0 ? m_replaceSketch : m_selectedFeature);
        gone != m_build.lostEdges.end() && (m_mode == Mode::EditFeature || m_mode == Mode::Model || m_mode == Mode::PickPlane)) {
        // picks that are gone from the part, in red where they last were (a face: a pin standing on it)
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        for (const EdgeRef& e : gone->second) {
            bool edge = Vector3Distance(e.a, e.b) > 1e-3f && Vector3Length(e.n2) > 0.5f;
            if (edge) { DrawCylinderEx(e.a, e.b, pixelSize() * 2, pixelSize() * 2, 6, col::error); continue; }
            DrawCylinderEx(e.a, Vector3Add(e.a, Vector3Scale(e.n1, pixelSize() * 26)), pixelSize() * 1.5f, pixelSize() * 1.5f, 6, col::error);
            DrawSphere(e.a, pixelSize() * 4, col::error);
        }
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    }
    if (editingEdges() || editingPattern()) {
        // picked edges in blue, the one under the mouse in orange
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        if (const Feature* f = m_doc.find(m_featureId))
            for (const EdgeRef& e : f->edges) {
                bool lost = false;  // drawn in red above
                if (auto gone = m_build.lostEdges.find(f->id); gone != m_build.lostEdges.end())
                    for (const EdgeRef& g : gone->second) lost = lost || (Vector3Distance(g.a, e.a) < 1e-4f && Vector3Distance(g.b, e.b) < 1e-4f);
                if (!lost) DrawCylinderEx(e.a, e.b, pixelSize() * 2, pixelSize() * 2, 6, {40, 140, 255, 255});
            }
        if (m_hoverEdge >= 0)
            for (const EdgeRef& e : edgePick(m_hoverEdge))
                DrawCylinderEx(e.a, e.b, pixelSize() * 2.5f, pixelSize() * 2.5f, 6, kHighlight);
        else if (m_hoverFace >= 0)
            for (const EdgeRef& e : faceEdges(m_hoverFace))
                DrawCylinderEx(e.a, e.b, pixelSize() * 1.8f, pixelSize() * 1.8f, 6, Fade(kHighlight, 0.8f));
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    }

    drawSheetEdges3D();
    if (editingJoint()) {
        drawJointHelp();
        // the hinge line in yellow-green, the edge under the mouse in orange
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        const Feature* f = m_doc.find(m_featureId);
        if (auto h = m_build.jointHinges.find(f->id); f->motion == 3 && h != m_build.jointHinges.end()) {
            Vector3 a = h->second.a, b = h->second.b;
            if (auto pose = m_build.bodyPose.find(f->sourceId); pose != m_build.bodyPose.end()) { a = Vector3Transform(a, pose->second); b = Vector3Transform(b, pose->second); }
            Vector3 d = Vector3Scale(Vector3Normalize(Vector3Subtract(b, a)), pixelSize() * 14);
            DrawCylinderEx(Vector3Subtract(a, d), Vector3Add(b, d), pixelSize() * 2.5f, pixelSize() * 2.5f, 8, {150, 210, 60, 255});
        }
        if (pickingHinge() && m_hoverEdge >= 0 && m_hoverEdge < (int)m_edgeBuild.edges.size())
            DrawCylinderEx(m_edgeBuild.edges[m_hoverEdge].first, m_edgeBuild.edges[m_hoverEdge].second, pixelSize() * 2.5f, pixelSize() * 2.5f, 6, kHighlight);
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    }

    for (size_t i = 0; i < m_doc.features.size(); i++) {
        const Feature& f = m_doc.features[i];
        if (f.type != FeatureType::Sketch) continue;
        if (m_mode == Mode::EditFeature && m_builtUpTo >= 0 && (int)i >= m_builtUpTo) continue;  // comes later than what is edited
        bool isActive = (m_mode == Mode::Sketch && f.id == m_sketchId);
        bool show = !f.hidden || isActive || (m_mode == Mode::PickProfile && offersHidden()) || (m_holeCircle && toolOpen() == ToolKind::Hole) || f.id == m_selectedFeature ||
                    (pickingAreas() && !pickingEnd() && m_doc.find(m_featureId)->sketchId == f.id) || (pickingDrawing() && offersDrawing(f));
        if (!show || isActive) continue;
        drawCanvas(f, false);
        // while areas are picked it shows through the part: what can be clicked can be seen
        const bool through = m_mode == Mode::PickProfile ? !f.hidden : pickingDrawing() ? offersDrawing(f) : pickingAreas() && !pickingEnd() && m_doc.find(m_featureId)->sketchId == f.id;
        if (through) { rlDrawRenderBatchActive(); rlDisableDepthTest(); }
        drawSketch(f, false);
        if (through) { rlDrawRenderBatchActive(); rlEnableDepthTest(); }
    }
    drawPickedDrawing();
    // The sketch being edited is drawn on top of everything, so it never hides inside the part.
    if (m_mode == Mode::Sketch && active) {
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        drawCanvas(*active, true);
        if (m_showProfiles)  // what can be extruded, in light blue
            for (const Shape& s : active->shapes)
                if (!s.construction && isProfile(s) && !isMultiLoop(s)) drawRegionFill(*active, s.id, {90, 160, 240, 60});
        drawSection(*active);
        drawSketch(*active, true);
        drawInProgress();
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    }
    if (m_mode == Mode::PickProfile && (m_newFeatureType == FeatureType::Loft || m_newFeatureType == FeatureType::Sweep) && m_loftFirstSketch >= 0)
        if (const Feature* f = m_doc.find(m_loftFirstSketch)) drawRegionFill(*f, m_loftFirstShape, {40, 120, 220, 110});
    if (const Feature* f = m_doc.find(m_selectedFeature); f && !pickedAreas().empty()) {
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        for (int id : pickedAreas()) drawRegionFill(*f, id, {40, 120, 235, 150});
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    }
    if ((m_mode == Mode::Model || m_mode == Mode::PickProfile || (m_mode == Mode::EditFeature && (m_loftAdding || pickingDrawing() || pickingAreas() || toolOpen() == ToolKind::Hole))) && m_hoverSketch >= 0)
        if (const Feature* f = m_doc.find(m_hoverSketch)) {
            if (pickingAreas() || pickingDrawing() || m_mode == Mode::PickProfile || m_mode == Mode::Model) {  // the part made so far lies on top of the sketch
                rlDrawRenderBatchActive();
                rlDisableDepthTest();
                drawSketch(*f, false);
            }
            bool multi = false;
            for (const Shape& s : f->shapes)
                if (s.id == m_hoverProfile && isMultiLoop(s)) multi = true;
            if (multi) {
                for (const Shape& s : f->shapes)
                    if (s.id == m_hoverProfile)
                        for (const Polygon2& l : shapeLoops(s, f->shapes))
                            for (size_t i = 0; i < l.size(); i++)
                                DrawLine3D(f->plane.to3D(l[i], 0.1f), f->plane.to3D(l[(i + 1) % l.size()], 0.1f), kHighlight);
            } else if (const Feature* e = m_doc.find(m_featureId);  // an area that is in already shows as the part itself
                       !pickingAreas() || (e->shapeId != m_hoverProfile && std::find(e->moreShapes.begin(), e->moreShapes.end(), m_hoverProfile) == e->moreShapes.end())) {
                drawRegionFill(*f, m_hoverProfile, {235, 120, 20, 90});
                const LinePen pen(m_orbit.camera(), std::max(1.6f, 1.5f * ui::scale()));  // the outline too: a thin ring is hardly seen otherwise
                for (const RegionFill& r : m_regionFills)
                    if (r.shape == m_hoverProfile && r.print == shapesPrint(*f))
                        for (const Polygon2& l : r.loops)
                            for (size_t i = 0; i < l.size(); i++) pen.line(f->plane.to3D(l[i], 0.08f), f->plane.to3D(l[(i + 1) % l.size()], 0.08f), kHighlight);
            }
            rlDrawRenderBatchActive();
            rlEnableDepthTest();
        }
    if (m_mode == Mode::PickPlane) {
        drawOriginPlanes();
    }
    drawConstruct3D();
    if (m_mode == Mode::Measure) drawMeasure();
    if (m_massPanel && !m_build.empty) {  // centre of mass of each body: a cross that shows through the part
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        float s = pixelSize() * 14;
        for (const BodyStats& b : stats()) {
            if (m_hiddenBodies.count(b.body)) continue;
            Vector3 c = b.centre;
            Color cc = {236, 140, 40, 255};
            DrawLine3D({c.x - s, c.y, c.z}, {c.x + s, c.y, c.z}, cc);
            DrawLine3D({c.x, c.y - s, c.z}, {c.x, c.y + s, c.z}, cc);
            DrawLine3D({c.x, c.y, c.z - s}, {c.x, c.y, c.z + s}, cc);
            DrawSphere(c, pixelSize() * 3, cc);
        }
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    }
    if (m_mode == Mode::EditFeature)  // pattern along a path: show the path
        if (const Feature* f = m_doc.find(m_featureId); f && f->type == FeatureType::Pattern && f->alongPath)
            if (const Feature* sk = m_doc.find(f->sketchId2))
                for (const Shape& sh : sk->shapes)
                    if (sh.id == f->shapeId2) {
                        Polygon2 o = shapeOutline(sh);
                        bool closed = shapeClosed(sh);
                        for (size_t i = 0; i + (closed ? 0 : 1) < o.size(); i++)
                            DrawLine3D(sk->plane.to3D(o[i], 0.1f), sk->plane.to3D(o[(i + 1) % o.size()], 0.1f), kHighlight);
                    }
    EndMode3D();
    ui::endShiftedView();

    // Overlays in screen space
    if (m_mode == Mode::Sketch && active && m_mouseOnPlane && mouseInViewport() && m_tool != SketchTool::Select) {
        Vector2 cur = sketchPoint();
        Vector2 s = ui::toScreen(active->plane.to3D(cur, 0.05f), m_orbit.camera());
        (void)s;
        if (sketchDraws()) drawAim(*active, cur);
        const SketchPlane& p = active->plane;
        if (m_tool == SketchTool::Arc && !m_linePts.empty()) {
            Vector2 a = m_linePts.back(), b = m_arcPending ? m_arcEnd : cur;
            float bulge = pendingBulge(cur);
            if (std::fabs(bulge) > 1e-5f) {
                float sweep = 4.0f * std::atan(bulge);
                float r = Vector2Distance(a, b) / (2.0f * std::fabs(std::sin(sweep / 2)));
                drawLabel(p.to3D(Vector2Scale(Vector2Add(a, b), 0.5f)), "R " + fmt(r) + " mm");
            }
        }
        drawSketchSizes();
    }
    if (m_mode == Mode::Sketch && active) drawSketchMarks(*active);
    if (m_mode == Mode::Sketch && active) { drawPickedParts(*active); drawLineTools(*active); }
    if (m_mode == Mode::Sketch && active) drawSketchDrag(*active);
    if (m_mode == Mode::Sketch && active) drawRuleOverlay(*active);
    if (m_mode == Mode::Sketch && active) {
        // dimensions: a dotted line between the two points, with the X and Y distances
        for (size_t i = 0; m_showDims && i < active->dims.size(); i++) {
            const SketchDim& d = active->dims[i];
            Vector2 a, b;
            if (!dimPoint(*active, d.shapeA, d.ptA, a) || !dimPoint(*active, d.shapeB, d.ptB, b)) continue;
            Vector2 sa = ui::toScreen(active->plane.to3D(a), m_orbit.camera());
            Vector2 sb = ui::toScreen(active->plane.to3D(b), m_orbit.camera());
            float len = Vector2Distance(sa, sb);
            for (float t = 0; t < len; t += 8)
                DrawLineEx(Vector2Lerp(sa, sb, t / len), Vector2Lerp(sa, sb, std::min(len, t + 4) / len), 1.5f, kAccent);
            drawLabel(active->plane.to3D(Vector2Scale(Vector2Add(a, b), 0.5f)), fmt(d.dx) + ", " + fmt(d.dy));
        }
        if (m_tool == SketchTool::Dimension) {
            auto mark = [&](int shape, int pt, Color c) {
                Vector2 p;
                if (shape >= 0 && dimPoint(*active, shape, pt, p)) DrawCircleV(ui::toScreen(active->plane.to3D(p), m_orbit.camera()), 5, c);
            };
            mark(m_dimFirstShape, m_dimFirstPt, kAccent);
            mark(m_dimHoverShape, m_dimHoverPt, kHighlight);
        }
    }
    if (m_mode == Mode::Sketch && active && m_selectedShape >= 0) {
        for (const Shape& s : active->shapes) {
            if (s.id != m_selectedShape || onlyPoints(s.id)) continue;
            const std::set<int> lines = pickedLines(s.id);
            const SketchPlane& p = active->plane;
            auto has = [&](RuleType t, RefKind k, int i) {  // a dimension shows this size already
                for (const SketchRule& r : active->rules)
                    if (m_showDims && r.type == t && r.refs.size() == 1 && r.refs[0].shape == s.id && r.refs[0].kind == k &&
                        (r.refs[0].index == i || (s.type == ShapeType::Rect && r.refs[0].index == i + 2))) return true;
                return false;
            };
            switch (s.type) {
            case ShapeType::Rect: {
                float x0 = std::min(s.pos.x, s.pos.x + s.w), x1 = std::max(s.pos.x, s.pos.x + s.w), y0 = std::min(s.pos.y, s.pos.y + s.h), y1 = std::max(s.pos.y, s.pos.y + s.h);
                if (!has(RuleType::Distance, RefKind::Line, 0) && (lines.empty() || lines.count(0) || lines.count(2))) drawSizeLine(p, {x0, y0}, {x1, y0}, {0, -1}, fmt(x1 - x0));
                if (!has(RuleType::Distance, RefKind::Line, 1) && (lines.empty() || lines.count(1) || lines.count(3))) drawSizeLine(p, {x1, y0}, {x1, y1}, {1, 0}, fmt(y1 - y0));
                break;
            }
            case ShapeType::Circle:
            case ShapeType::Polygon:
                if (!has(RuleType::Diameter, RefKind::Circle, 0) && !has(RuleType::Radius, RefKind::Circle, 0)) drawSizeLine(p, {s.pos.x - s.diameter / 2, s.pos.y}, {s.pos.x + s.diameter / 2, s.pos.y}, {0, 0}, "\xC3\x98" + fmt(s.diameter));
                break;
            case ShapeType::Ellipse:
                drawLabel(p.to3D(s.pos), fmt(std::fabs(s.w)) + " x " + fmt(std::fabs(s.h)));
                break;
            case ShapeType::Gear:
                drawLabel(p.to3D(s.pos), std::to_string(s.sides) + " teeth, m " + fmt(s.w));
                break;
            case ShapeType::Slot:
                drawLabel(p.to3D(Vector2Scale(Vector2Add(s.pos, s.pos2), 0.5f)),
                          fmt(Vector2Distance(s.pos, s.pos2)) + " x " + fmt(s.diameter));
                break;
            case ShapeType::Text:
            case ShapeType::Offset:
                break;
            case ShapeType::Polyline:
                for (size_t i = 0; i + 1 < s.pts.size() + (s.closed ? 1 : 0); i++) {
                    if (!lines.empty() && !lines.count((int)i)) continue;
                    Vector2 a = s.pts[i], b = s.pts[(i + 1) % s.pts.size()];
                    float bulge = i < s.bulges.size() ? s.bulges[i] : 0.0f;
                    if (std::fabs(bulge) > 1e-5f) {
                        // Label an arc with its radius, at the middle of the curve.
                        Polygon2 arc = arcPoints(a, b, bulge);
                        float sweep = 4.0f * std::atan(bulge);
                        float r = Vector2Distance(a, b) / (2.0f * std::fabs(std::sin(sweep / 2)));
                        drawLabel(p.to3D(arc[arc.size() / 2]), "R " + fmt(r));
                    } else {
                        // the number of the line in the panel and its length (its rules have their own marks)
                        bool locked = false;
                        for (const SketchConstraint& c : s.cons) locked = locked || (c.seg == (int)i && c.type == ConstraintType::Length);
                        for (const SketchRule& r : active->rules) locked = locked || (r.type == RuleType::Distance && r.refs.size() == 1 && r.refs[0] == SketchRef{s.id, RefKind::Line, (int)i});
                        std::string t = std::to_string(i + 1) + (locked && m_showDims ? "" : ": " + fmt(Vector2Distance(a, b)));
                        drawLabel(p.to3D(Vector2Scale(Vector2Add(a, b), 0.5f)), t);
                    }
                }
                break;
            }
        }
    }
    if (m_mode == Mode::PickPlane && m_hoverPlane >= 0 && mouseInViewport()) {
        const Feature* on = m_hoverPlane == 4 ? m_doc.find(m_hoverCon) : nullptr;
        const char* names[5] = {"Top", "Front", "Right", "This face", on ? on->name.c_str() : ""};
        Vector2 mp = GetMousePosition();
        uiDrawText(names[m_hoverPlane], (int)mp.x + 16, (int)mp.y + 12, 18, kText);
    }
    if (m_mode == Mode::EditFeature && mouseInViewport()) {
        const Feature* on = m_doc.find(m_hoverCon);
        const std::string name = editingConstruct() ? m_conHover.name : on ? on->name : "";
        if (!name.empty()) uiDrawText(name.c_str(), (int)GetMousePosition().x + 16, (int)GetMousePosition().y + 12, 18, kText);
    }
    if (m_mode == Mode::Measure && m_measurePts.size() >= 2) {
        Vector3 mid = Vector3Scale(Vector3Add(m_measurePts[0], m_measurePts[1]), 0.5f);
        drawLabel(mid, fmt(Vector3Distance(m_measurePts[0], m_measurePts[1])) + " mm");
        if (m_measurePts.size() == 3) {
            Vector3 a = Vector3Subtract(m_measurePts[0], m_measurePts[1]);
            Vector3 b = Vector3Subtract(m_measurePts[2], m_measurePts[1]);
            float la = Vector3Length(a), lb = Vector3Length(b);
            if (la > 1e-6f && lb > 1e-6f) {
                float ang = std::acos(std::clamp(Vector3DotProduct(a, b) / (la * lb), -1.0f, 1.0f)) * RAD2DEG;
                Vector3 mid2 = Vector3Scale(Vector3Add(m_measurePts[1], m_measurePts[2]), 0.5f);
                drawLabel(mid2, fmt(lb) + " mm");
                drawLabel(m_measurePts[1], fmt(ang) + " deg");
            }
        }
    }
    if (m_mode == Mode::EditFeature) {
        if (const Feature* f = m_doc.find(m_featureId))
            if (const Feature* sk = m_doc.find(f->sketchId)) {
                Polygon2 outer;
                std::vector<Polygon2> holes;
                if (featureRegion(*sk, *f, outer, holes)) {
                    Vector2 c{};
                    for (Vector2 q : outer) c = Vector2Add(c, q);
                    c = Vector2Scale(c, 1.0f / outer.size());
                    if (f->type == FeatureType::Revolve && toolOpen() == ToolKind::None)
                        drawLabel(sk->plane.to3D(c), fmt(f->angle) + " deg");
                }
            }
        drawToolOverlay();
        drawArrow();  // extrude, press pull, fillet: the arrow to drag, with its number
    }
    drawBendLines();
    drawSelectionInfo();
    drawClashBar();
    drawPartDrag();

    // View cube
    {
        Rectangle src = {0, 0, (float)m_cube.texture.width, -(float)m_cube.texture.height};
        Rectangle dst = cubeRect();
        DrawTexturePro(m_cube.texture, src, dst, {0, 0}, 0, WHITE);
        for (int k = 0; k < 3; k++)
            if (m_cubeLetters[k].x > -99) textCentered(std::string(1, "XYZ"[k]).c_str(), {dst.x + m_cubeLetters[k].x - 8, dst.y + m_cubeLetters[k].y - 8, 16, 16}, 13, kCubeAxes[k], Weight::Bold);
        Rectangle home = {dst.x - 6, dst.y + 2, 22, 22};
        bool hh = CheckCollisionPointRec(GetMousePosition(), home);
        icon(Icon::Home, home, hh ? col::accent : col::subtle);
        if (hh) setTip(600, home, "Home view  (0)", nullptr);
        if (hh && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { setStandardView(0, true); m_mouseUsed = true; }
    }

    drawNavBar();
    drawSectionPanel();
    drawInterferencePanel();
    drawOverhangPanel();
    drawFlatBar();
    drawThinPanel();
    drawExplodePanel();
    drawMotionStudyPanel();
    drawStressPanel();
    drawMassPanel();
    drawColorPicker();
    drawToolbar();
    drawDataPanel();
    drawTimeline();
    drawTimelineStrip();
    if (underDrop) ui::hideMouse(true);  // what lies under the open list doesn't see the mouse
    drawProperties();
    if (underDrop) ui::hideMouse(false);
    drawStatus();
    drawBoxSelect();
    drawExportDialog();
    drawKeysPanel();
    drawSettingsPanel();
    drawHistoryPanel();
    drawCommandSearch();
    drawMenu();
    ruleTip();
    drawTooltip();
    drawModal();
    desk::endFrame();
}
