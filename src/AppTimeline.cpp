// The timeline at the bottom: every step of the design in order, the marker that rolls it back, groups that fold up,
// and moving, switching off and deleting several steps at once.

#include "App.h"
#include "Ui.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace ui;

namespace {
constexpr float kStep = 31, kMarkerRoom = 10, kHeadW = 18;
constexpr double kPlayPause = 0.7;  // seconds for each step while it plays

Rectangle cellBox(const StripCell& c, float x0, float y) { return {x0 + c.x, y + 3, c.w - 1, 29}; }

// Where the marker can stand and steps can go in: before which step, and how far from the start of the strip.
// Not inside a folded group.
std::vector<std::pair<int, float>> gapsOf(const std::vector<StripCell>& cells) {
    std::vector<std::pair<int, float>> out;
    for (const StripCell& c : cells)
        if (out.empty() || out.back().first != c.from) out.push_back({c.from, c.x});
    if (!cells.empty()) out.push_back({cells.back().to, cells.back().x + cells.back().w});
    return out;
}

int gapAt(const std::vector<StripCell>& cells, float x) {
    int best = 0;
    float away = 1e30f;
    for (const auto& [at, gx] : gapsOf(cells)) if (std::fabs(gx - x) < away) { away = std::fabs(gx - x); best = at; }
    return best;
}

float gapX(const std::vector<StripCell>& cells, int at) {
    for (const auto& [k, x] : gapsOf(cells)) if (k >= at) return x;
    return 0;
}

void triangle(Vector2 a, Vector2 b, Vector2 c, Color col) {
    DrawTriangle(a, b, c, col);
    DrawTriangle(a, c, b, col);
}

void warningSign(float x, float y, Color c) {
    triangle({x, y}, {x - 7, y + 12}, {x + 7, y + 12}, c);
    DrawRectangle((int)x, (int)y + 4, 1, 4, WHITE);
    DrawRectangle((int)x, (int)y + 9, 1, 1, WHITE);
}
}  // namespace

std::vector<StripCell> App::stripCells(int marker) const {
    std::vector<StripCell> out;
    const int n = (int)m_doc.features.size();
    float x = 0;
    for (int i = 0; i < n;) {
        const int g = groupOf(m_doc, m_doc.features[i].id);
        const bool first = g >= 0 && (i == 0 || groupOf(m_doc, m_doc.features[i - 1].id) != g);
        const int  size = g >= 0 ? (int)m_doc.groups[g].steps.size() : 0;
        // the marker in the middle of a group opens it
        const bool folded = first && m_doc.groups[g].folded && !(marker > i && marker < i + size);
        if (i == marker) x += kMarkerRoom;
        if (first) {
            StripCell head;
            head.group = g;
            head.from  = i;
            head.to    = folded ? i + size : i;
            head.x     = x;
            head.w     = folded ? 44 + textWidth(fit(m_doc.groups[g].name, 90, 13), 13) : kHeadW;
            out.push_back(head);
            x += head.w;
            if (folded) { i += size; continue; }
        }
        StripCell c;
        c.step  = i;
        c.group = g;
        c.from  = i;
        c.to    = i + 1;
        c.x     = x;
        c.w     = kStep;
        out.push_back(c);
        x += kStep;
        i++;
    }
    return out;
}

std::vector<int> App::pickedSteps() const {
    if (m_selectedFeature < 0 || !m_doc.find(m_selectedFeature)) return {};
    if (!m_selSteps.count(m_selectedFeature)) return {m_selectedFeature};
    std::vector<int> out;
    for (const Feature& f : m_doc.features) if (m_selSteps.count(f.id)) out.push_back(f.id);
    return out;
}

void App::leaveTool() {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_mode == Mode::Sketch) finishSketch();
    if (m_mode != Mode::Model) enterModel();
}

void App::setMarker(int to) {
    const int n = (int)m_doc.features.size(), want = to >= n ? -1 : std::max(0, to);
    if (want == m_rollback) return;
    leaveTool();
    m_rollback = want;
    rebuild();
    if (want < 0) message("Timeline back at the end: everything is built");
    else message((want ? "Rolled back to right after " + m_doc.features[want - 1].name : "Rolled back to the start") + ". New features go in at the marker. Drag it to the end to see everything again.");
}

void App::nextProblem() {
    const std::set<int> bad = failedSteps();
    if (bad.empty()) return;
    const int n = (int)m_doc.features.size(), from = m_doc.indexOf(m_selectedFeature);
    for (int k = 1; k <= n; k++) {
        const Feature& f = m_doc.features[(from + k) % n];
        if (!bad.count(f.id)) continue;
        leaveTool();
        const int id = f.id;
        if (const int g = groupOf(m_doc, id); g >= 0) m_doc.groups[g].folded = false;
        m_selSteps.clear();
        m_selBodies.clear();
        dropPicks();
        m_selectedFeature = id;
        m_stripSeen = -1;
        const int at = m_doc.indexOf(id);
        if (at >= 0 && at < (int)m_build.errors.size()) message(m_doc.features[at].name + ": " + m_build.errors[at]);
        return;
    }
}

void App::switchSteps(const std::vector<int>& ids, bool off) {
    if (ids.empty()) return;
    beginChange();
    for (int id : ids) if (Feature* f = m_doc.find(id)) f->suppressed = off;
    message((ids.size() == 1 ? m_doc.find(ids[0])->name : std::to_string(ids.size()) + " steps") + (off ? " switched off (suppressed)" : " switched back on"));
    m_dirty = true;
    rebuild();
}

void App::groupSteps() {
    const std::vector<int> ids = pickedSteps();
    if (m_mode != Mode::Model || ids.empty()) { message("Select steps in the timeline first: click one, then Shift+click another"); return; }
    beginChange();
    const int g = makeGroup(m_doc, ids);
    m_dirty = true;
    updateTitle();
    if (g < 0) return;
    const int id = m_doc.groups[g].id;
    m_selSteps = std::set<int>(m_doc.groups[g].steps.begin(), m_doc.groups[g].steps.end());
    askName("Group " + std::to_string(m_doc.groups[g].steps.size()) + " steps", m_doc.groups[g].name, [this, id](const std::string& name) -> std::string {
        if (name.empty()) return "Type a name";
        for (StepGroup& k : m_doc.groups) if (k.id == id) { k.name = name; k.folded = true; }
        return "";
    });
}

void App::stepMenu() {
    m_menuItems.clear();
    auto item = [&](int id, Icon ic, const std::string& label, const std::string& key = "", bool enabled = true) { m_menuItems.push_back({id, ic, label, key, enabled, false, ""}); };
    const std::vector<int> ids = pickedSteps();
    const StepGroup* group = nullptr;
    for (const StepGroup& g : m_doc.groups) if (g.id == m_ctxGroup) group = &g;
    item(-5, group ? Icon::Folder : Icon::Params, group ? group->name : std::to_string(ids.size()) + " steps", "", false);
    if (group) {
        item(9854, Icon::Folder, group->folded ? "Unfold" : "Fold up", "Double-click");
        item(9855, Icon::Rename, "Rename...");
        item(9856, Icon::Delete, "Ungroup, keep the steps");
    } else item(9852, Icon::Folder, "Group...", "Ctrl+G");
    const bool off = std::any_of(ids.begin(), ids.end(), [&](int id) { return !m_doc.find(id)->suppressed; });
    item(9860, off ? Icon::EyeOff : Icon::Eye, off ? "Switch off (suppress)" : "Switch on (unsuppress)");
    item(9861, Icon::Delete, "Delete " + std::to_string(ids.size()) + (ids.size() == 1 ? " step" : " steps"), "Del");
}

void App::runTimelinePick(int id) {
    const auto group = std::find_if(m_doc.groups.begin(), m_doc.groups.end(), [&](const StepGroup& g) { return g.id == m_ctxGroup; });
    const std::vector<int> ids = pickedSteps();
    switch (id) {
    case 9850: renameSelected(); break;
    case 9851: openParameters(m_selectedFeature); break;
    case 9852: groupSteps(); break;
    case 9853: {  // to the nearest end of the group, if it stands in the middle
        const int g = groupOf(m_doc, m_selectedFeature);
        if (g < 0) break;
        const StepGroup was = m_doc.groups[g];
        const int at = (int)(std::find(was.steps.begin(), was.steps.end(), m_selectedFeature) - was.steps.begin()), n = (int)was.steps.size();
        if (at == 0 || at == n - 1) {
            beginChange();
            auto& steps = m_doc.groups[g].steps;
            steps.erase(steps.begin() + at);
            tidyGroups(m_doc);
            m_dirty = true;
            updateTitle();
        } else message("It stands in the middle of " + was.name + ". Drag it out of the group instead.");
        break;
    }
    case 9854: if (group != m_doc.groups.end()) group->folded = !group->folded; break;
    case 9855:
        if (group != m_doc.groups.end())
            askName("Rename group", group->name, [this, gid = group->id](const std::string& name) -> std::string {
                if (name.empty()) return "Type a name";
                beginChange();
                for (StepGroup& k : m_doc.groups) if (k.id == gid) k.name = name;
                m_dirty = true;
                updateTitle();
                return "";
            });
        break;
    case 9856:
        if (group == m_doc.groups.end()) break;
        beginChange();
        m_doc.groups.erase(std::find_if(m_doc.groups.begin(), m_doc.groups.end(), [&](const StepGroup& g) { return g.id == m_ctxGroup; }));
        m_dirty = true;
        updateTitle();
        break;
    case 9862: renameSelected(); break;
    case 9863: saveView(); break;
    case 9866: case 9867: case 9868:
        if (m_ctxView < 0 || m_ctxView >= (int)m_doc.views.size()) break;
        if (id == 9866) { startRename("view " + std::to_string(m_ctxView), m_doc.views[m_ctxView].name); break; }
        beginChange();
        if (id == 9868) m_doc.views.erase(m_doc.views.begin() + m_ctxView);
        else m_doc.views[m_ctxView] = {m_doc.views[m_ctxView].name, m_orbit.target(), m_orbit.yaw(), m_orbit.pitch(), m_orbit.distance()};
        m_dirty = true;
        updateTitle();
        break;
    case 9860: switchSteps(ids, std::any_of(ids.begin(), ids.end(), [&](int k) { return !m_doc.find(k)->suppressed; })); break;
    case 9861: deleteSteps(ids); break;
    }
}

// The marker's buttons, as on a tape recorder
void App::drawTimelineStrip() {
    m_stripHover = -1;
    const int W = ui::screenWi(), H = ui::screenHi(), n = (int)m_doc.features.size();
    const float y = (float)H - kStatusH;
    DrawRectangle(0, (int)y, W, kStripH, col::strip);
    DrawLine(0, (int)y, W, (int)y, col::border);
    const Vector2 m = GetMousePosition();
    const bool press = IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed;

    if (m_playMarker > 0) {
        if (m_mode != Mode::Model || m_rollback < 0 || n == 0) m_playMarker = 0;
        else if (GetTime() >= m_playMarker) { setMarker(m_rollback + 1); m_playMarker = m_rollback < 0 ? 0 : GetTime() + kPlayPause; }
    }
    int marker = m_rollback >= 0 && m_rollback < n ? m_rollback : n;  // features from here on are rolled back
    std::vector<StripCell> cells = stripCells(marker);

    float x = 10;
    for (int b = 0; b < 5; b++) {
        const Rectangle r = {x, y + 8, 24, 24};
        const auto gaps = gapsOf(cells);
        int target = -1;
        if (b == 0 && marker > 0) target = 0;
        if (b == 1) for (const auto& g : gaps) if (g.first < marker) target = g.first;
        if (b == 3) for (auto g = gaps.rbegin(); g != gaps.rend(); ++g) if (g->first > marker) target = g->first;
        if (b == 4 && marker < n) target = n;
        const bool enabled = b == 2 ? n > 0 : target >= 0, over = CheckCollisionPointRec(m, r), hover = enabled && over;
        if (hover) box(r, 3, col::hover);
        if (over) hoverOutline(r, enabled);
        const Color c = enabled ? (hover || (b == 2 && m_playMarker > 0) ? col::accent : col::subtle) : col::faint;
        const float cx = r.x + 12, cy = r.y + 12, d = b < 2 ? -1.0f : 1.0f;
        if (b == 2 && m_playMarker > 0) { DrawRectangleRec({cx - 5, cy - 5, 3.5f, 10}, c); DrawRectangleRec({cx + 1.5f, cy - 5, 3.5f, 10}, c); }
        else {
            const float s = b == 2 ? 6.0f : 4.0f;
            if (b != 2) DrawRectangleV({b == 0 || b == 4 ? cx + d * 5 - (d < 0 ? 1.5f : 0) : cx - d * 6 - (d < 0 ? 0 : 1.5f), cy - 5}, {1.6f, 10}, c);
            triangle({cx - d * s, cy - s - 1}, {cx - d * s, cy + s + 1}, {cx + d * s, cy}, c);
        }
        static const char* tips[5] = {"To the start", "One step back", "Play", "One step forward", "To the end"};
        static const char* more[5] = {"Rolls the timeline back to before the first step.", "Rolls the timeline back over one step, or over a folded group.",
                                      "Shows how the part was made, one step at a time.", "Rolls the timeline forward over one step.", "Everything is built again."};
        if (over) setTip(900 + b, r, b == 2 && m_playMarker > 0 ? "Stop here" : tips[b], more[b], enabled ? "" : n == 0 ? "There are no features yet." : b < 2 ? "The marker is at the start already." : "The marker is at the end already.");
        if (hover && press) {
            m_mouseUsed = true;
            if (b == 2) {
                if (m_playMarker > 0) { m_playMarker = 0; return; }
                if (marker >= n) setMarker(0);
                leaveTool();
                m_playMarker = GetTime() + kPlayPause;
                return;
            }
            m_playMarker = 0;
            setMarker(target);
            return;
        }
        x += 26;
    }
    x += 16;
    DrawLine((int)x - 10, (int)y + 8, (int)x - 10, (int)y + kStripH - 8, col::border);

    // What is wrong, at the right end
    float right = (float)W - 8;
    std::set<int> bad = failedSteps();
    if (m_mode == Mode::EditFeature && beingMade(m_featureId)) bad.erase(m_featureId);
    if (!bad.empty()) {
        std::string tip;
        bool broken = false;
        int listed = 0;
        for (size_t i = 0; i < m_doc.features.size() && i < m_build.errors.size(); i++) {
            if (!bad.count(m_doc.features[i].id)) continue;
            broken |= !m_build.warning(i, m_doc.features[i].id);
            if (listed++ < 6) tip += m_doc.features[i].name + ": " + fit(m_build.errors[i], 420, 13) + "\n";
        }
        if (listed > 6) tip += "and " + std::to_string(listed - 6) + " more\n";
        const std::string label = std::to_string(bad.size()) + (bad.size() == 1 ? " problem" : " problems");
        const Color c = broken ? col::error : col::warning;
        const Rectangle r = {right - textWidth(label, 13) - 34, y + 8, textWidth(label, 13) + 34, 24};
        const bool hover = CheckCollisionPointRec(m, r);
        box(r, 3, hover ? col::hover : Fade(c, 0.14f));
        boxLines(r, 3, 1.0f, c);
        warningSign(r.x + 14, r.y + 5, c);
        text(label, r.x + 26, r.y + 5, 13, col::text);
        if (hover) setTip(951, r, "Go to the next problem", (tip + "Click to select that step, right-click it to repair it.").c_str());
        if (hover && press) { m_mouseUsed = true; nextProblem(); return; }
        right = r.x - 10;
    }

    if (cells.empty()) { text("Your features will line up here.", x, y + 13, 13, col::faint); return; }

    // The steps, scrolled when there are more than there is room for
    const float room = std::max(60.0f, right - x), length = cells.back().x + cells.back().w + 16, most = std::max(0.0f, length - room);
    const Rectangle area = {x, y + 1, room, kStripH - 1};
    const bool inside = CheckCollisionPointRec(m, area);
    auto show = [&](float from, float to) {
        if (from < m_stripScroll + 24) m_stripScroll = from - 24;
        else if (to > m_stripScroll + room - 24) m_stripScroll = to - room + 24;
    };
    if (m_stripCount != n) { if (m_stripCount >= 0 || most > 0) show(gapX(cells, marker), gapX(cells, marker) + 14); m_stripCount = n; }
    const int seen = m_featureId >= 0 && m_mode == Mode::EditFeature ? m_featureId : m_selectedFeature;
    if (m_stripSeen != seen) {
        m_stripSeen = seen;
        if (const int at = m_doc.indexOf(seen); at >= 0) for (const StripCell& c : cells) if (at >= c.from && at < c.to) show(c.x, c.x + c.w);
    }
    if (inside && m_menuOpen < 0) m_stripScroll -= GetMouseWheelMove() * 62;
    if ((m_dragMarker || m_dragStepOn) && most > 0) {  // dragged to an end: on to what is hidden there
        if (m.x < x + 24) m_stripScroll -= 400 * GetFrameTime();
        if (m.x > x + room - 24) m_stripScroll += 400 * GetFrameTime();
    }
    m_stripScroll = std::clamp(m_stripScroll, 0.0f, most);
    const float x0 = x - m_stripScroll;

    if (m_dragMarker) {  // rolls the timeline back, or forward again
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_dragMarker = false;
        else if (const int want = gapAt(cells, m.x - x0); want != marker) {
            setMarker(want);
            marker = m_rollback >= 0 ? m_rollback : n;
            cells  = stripCells(marker);
        }
    }

    const float shade = ui::scale();
    BeginScissorMode((int)(area.x * shade), (int)(area.y * shade), (int)(area.width * shade), (int)(area.height * shade));
    // Drag the marker left to roll back. (It is on top of the steps, so it gets the mouse first.)
    const float mx = x0 + gapX(cells, marker) + (marker < n ? -kMarkerRoom + 3 : 3);
    const Rectangle grab = {mx - 6, y + 2, 15, (float)kStripH - 4};
    const bool onMarker = inside && m_dragSteps.empty() && CheckCollisionPointRec(m, grab);
    StripCell hit;  // (with its place on the screen)
    bool pressed = false;
    for (const StripCell& c : cells) {
        const Rectangle r = cellBox(c, x0, y);
        if (r.x + r.width < area.x || r.x > area.x + area.width) continue;
        const bool under = inside && !onMarker && !m_dragMarker && !m_dragStepOn && CheckCollisionPointRec(m, r);
        drawStripCell(c, x0, y, under, marker);
        if (under && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) && !m_mouseUsed) { hit = c; hit.x += x0; pressed = true; }
    }
    const Color mc = m_dragMarker || onMarker || marker < n ? col::accent : col::subtle;
    DrawRectangle((int)mx, (int)y + 6, 3, kStripH - 12, mc);
    triangle({mx - 4, y + 4}, {mx + 1.5f, y + 10}, {mx + 7, y + 4}, mc);
    EndScissorMode();
    if (most > 0)  // there is more on this side
        for (int side = 0; side < 2; side++) {
            if (side == 0 ? m_stripScroll < 1 : m_stripScroll > most - 1) continue;
            const Rectangle r = {side ? area.x + area.width - 14 : area.x, y + 2, 14, (float)kStripH - 3};
            const bool hover = CheckCollisionPointRec(m, r) && !m_dragMarker && !m_dragStepOn;
            const float cx = r.x + 7, cy = y + kStripH / 2.0f, d = side ? 1.0f : -1.0f;
            DrawRectangleRec(r, hover ? col::hover : col::strip);
            triangle({cx - d * 3, cy - 5}, {cx - d * 3, cy + 5}, {cx + d * 3, cy}, hover ? col::accent : col::subtle);
            if (hover) setTip(952 + side, r, side ? "Later steps" : "Earlier steps", "Click, or turn the mouse wheel over the timeline.");
            if (hover && press) { m_mouseUsed = true; m_stripScroll += d * room * 0.7f; pressed = false; }
        }
    if (onMarker) {
        setTip(950, grab, "Timeline marker", "Drag left to roll back: the part is shown as it was at that point,\nand new features go in there. Drag to the end to see everything.");
        if (press && !m_mouseUsed) { m_mouseUsed = m_dragMarker = true; m_playMarker = 0; }
    }
    if (pressed && pressStripCell(hit, m)) return;
    if (!m_dragSteps.empty()) dragSteps(cells, x0, y, m);
}

void App::drawStripCell(const StripCell& c, float x0, float y, bool under, int marker) {
    const Rectangle r = cellBox(c, x0, y);
    const Color band = Fade(col::accent, 0.55f);
    if (c.step < 0) {  // the head of a group
        const StepGroup& g = m_doc.groups[c.group];
        const bool folded = c.to > c.from;
        const bool sel = std::any_of(g.steps.begin(), g.steps.end(), [&](int s) { return s == m_selectedFeature || s == m_featureId || s == m_sketchId; });
        if (folded) {
            DrawRectangleRec(r, Fade(col::accent, sel ? 0.28f : 0.10f));
            DrawRectangleLinesEx(r, 1.0f, sel ? col::accent : band);
        }
        if (under) { DrawRectangleRec(r, Fade(col::hover, 0.7f)); hoverOutline(r); }
        DrawRectangle((int)r.x, (int)y + 36, (int)c.w, 2, band);
        const float cx = r.x + 8, cy = r.y + 14;
        const Color ink = under ? col::accent : col::text;
        if (!folded) triangle({cx - 5, cy - 3}, {cx + 5, cy - 3}, {cx, cy + 3}, ink);
        else {
            triangle({cx - 3, cy - 5}, {cx - 3, cy + 5}, {cx + 3, cy}, ink);
            bool off = true;
            int bad = -1;
            for (int s : g.steps) {
                const int at = m_doc.indexOf(s);
                off &= at >= marker || (at >= 0 && m_doc.features[at].suppressed);
                if (at >= 0 && at < (int)m_build.errors.size() && !m_build.errors[at].empty() && (bad < 0 || m_build.warning(bad, m_doc.features[bad].id))) bad = at;
            }
            icon(Icon::Folder, {r.x + 15, r.y + 5, 19, 19}, off ? col::faint : col::text);
            text(fit(g.name, 90, 13), r.x + 38, r.y + 7, 13, off ? col::faint : col::text);
            if (bad >= 0) warningSign(r.x + 32, r.y + 1, problemColor(bad));
        }
        if (under) {
            std::string names;
            for (size_t k = 0; k < g.steps.size() && k < 8; k++) if (const Feature* f = m_doc.find(g.steps[k])) names += (k ? ", " : "") + std::string(k == 4 ? "\n" : "") + f->name;
            if (g.steps.size() > 8) names += " and " + std::to_string(g.steps.size() - 8) + " more";
            setTip(960 + c.group % 30, r, g.name.c_str(), (names + (folded ? "\nClick the arrow or double-click to unfold it, right-click for a menu" : "\nClick to fold it up, right-click for a menu")).c_str());
        }
        return;
    }
    const size_t i = (size_t)c.step;
    const Feature& f = m_doc.features[i];
    const int built = m_mode == Mode::EditFeature && m_builtUpTo >= 0 ? m_builtUpTo : (int)m_doc.features.size();  // the rest is left out while one is edited
    // the icons stand on a track with a tick each; the track of a group is thicker
    if (c.group >= 0) DrawRectangle((int)r.x, (int)y + 36, (int)c.w, 2, band);
    else DrawRectangle((int)r.x, (int)y + 37, (int)c.w, 1, col::subtle);
    DrawRectangle((int)r.x + 15, (int)y + 34, 1, 3, col::subtle);
    const Feature* owner = pickOwner();
    const bool sel = f.id == m_selectedFeature || f.id == m_featureId || f.id == m_sketchId || &f == owner ||  // (a picked face shows the step that made it)
                     (m_selSteps.count(f.id) && m_selSteps.count(m_selectedFeature));
    const bool err = i < m_build.errors.size() && !m_build.errors[i].empty() && !beingMade(f.id), warn = m_build.warning(i, f.id);
    if (sel) { DrawRectangleRec(r, Fade(col::accent, 0.28f)); DrawRectangleLinesEx(r, 1.0f, col::accent); }
    else if (err) DrawRectangleRec(r, Fade(problemColor((int)i), 0.16f));
    else if (under) DrawRectangleRec(r, col::hover);
    if (under) { hoverOutline(r); m_stripHover = f.id; }
    const Color bad = problemColor((int)i);
    if (err) DrawRectangle((int)r.x + 3, (int)(r.y + r.height - 3), (int)r.width - 6, 3, bad);
    icon(stepIcon(f), {r.x + 4, r.y + 4, 22, 22}, err && !warn ? col::error : (f.suppressed || (int)i >= std::min(marker, built)) ? col::faint : col::text);
    if (err) warningSign(r.x + r.width - 7, r.y + 1, bad);
    if (f.suppressed) DrawLineEx({r.x + 4, r.y + r.height - 5}, {r.x + r.width - 4, r.y + 5}, 2.0f, col::error);  // crossed out
    if (!under) return;
    std::string body;
    if (f.type == FeatureType::Extrude) {
        body = operationName(f) + ", " + fmt(f.distance) + " mm";
        body[0] = (char)std::toupper((unsigned char)body[0]);
    }
    if (f.type == FeatureType::Revolve) body = fmt(f.angle) + " deg";
    if (f.type == FeatureType::Pattern) body = std::to_string(f.count) + " copies";
    if (f.type == FeatureType::Construct) body = con::toolName(f.conKind);
    if (f.type == FeatureType::Remove) body = "Takes " + bodyNames(f.moveBodies) + " away. Delete this step to get it back";
    if (err) body += (body.empty() ? "" : "\n") + std::string(warn ? "Warning: " : "Problem: ") + m_build.errors[i];
    if (f.suppressed) body += (body.empty() ? "" : "\n") + std::string("Suppressed: switched off, the part is built without it");
    body += (body.empty() ? "" : "\n") + std::string(f.type == FeatureType::Remove ? "Right-click for a menu (switch off, delete...)" : "Double-click to edit, right-click for a menu, Shift+click for several");
    setTip(1000 + f.id, r, f.name.c_str(), body.c_str(), (int)i >= marker ? "Not built now: it comes after the timeline marker. Drag the marker past it."
                                                         : (int)i >= built ? "Not shown while you edit an earlier step. It comes back when you press OK." : "");
}

bool App::pressStripCell(const StripCell& c, Vector2 m) {
    m_mouseUsed = true;
    m_playMarker = 0;
    const bool right = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    const double now = GetTime();
    const int key = c.step < 0 ? -10 - m_doc.groups[c.group].id : m_doc.features[c.step].id;
    const bool dbl = !right && now - m_lastClickTime < 0.4 && m_lastClickFeature == key;
    if (!right) { m_lastClickTime = now; m_lastClickFeature = key; }
    if (c.step < 0) {
        const std::vector<int> steps = m_doc.groups[c.group].steps;
        const int gid = m_doc.groups[c.group].id;
        const bool folded = m_doc.groups[c.group].folded, arrow = m.x < c.x + 16;
        leaveTool();
        auto group = std::find_if(m_doc.groups.begin(), m_doc.groups.end(), [&](const StepGroup& g) { return g.id == gid; });
        if (group == m_doc.groups.end()) return true;
        m_selBodies.clear();
        dropPicks();
        m_selSteps = std::set<int>(steps.begin(), steps.end());
        m_selectedFeature = m_stripSeen = steps.back();
        if (right) { openContextMenu(gid); return true; }
        if (dbl || !folded || arrow) { group->folded = !folded; m_stripCount = (int)m_doc.features.size(); return true; }
        m_dragSteps = steps;
        m_dragStepX = m.x;
        m_dragStepOn = false;
        m_dragStepTo = -1;
        return true;
    }
    const int id = m_doc.features[c.step].id;
    if (dbl && !IsKeyDown(KEY_LEFT_SHIFT) && !IsKeyDown(KEY_LEFT_CONTROL)) { m_selSteps.clear(); editFeature(id); return true; }
    leaveTool();
    const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT), ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    const int from = m_doc.indexOf(m_selectedFeature), at = m_doc.indexOf(id);
    if (at < 0) return true;
    m_selBodies.clear();
    dropPicks();
    if (right) {
        if (!m_selSteps.count(id) || !m_selSteps.count(m_selectedFeature)) m_selSteps.clear();
        m_selectedFeature = m_stripSeen = id;
        openContextMenu();
        return true;
    }
    if (shift && from >= 0) {  // everything between the two
        for (int i = std::min(from, at); i <= std::max(from, at); i++) m_selSteps.insert(m_doc.features[i].id);
        return true;
    }
    if (ctrl && from >= 0) {
        if (!m_selSteps.count(m_selectedFeature)) m_selSteps = {m_selectedFeature};
        if (!m_selSteps.erase(id)) m_selSteps.insert(id);
        m_selectedFeature = m_selSteps.empty() ? -1 : m_selSteps.count(id) ? id : *m_selSteps.rbegin();
        m_stripSeen = m_selectedFeature;
        return true;
    }
    if (!m_selSteps.count(id) || !m_selSteps.count(m_selectedFeature)) m_selSteps.clear();  // (one of several: all of them can be dragged)
    m_selectedFeature = m_stripSeen = id;
    m_dragSteps  = pickedSteps();
    m_dragStepX  = m.x;
    m_dragStepOn = false;
    m_dragStepTo = -1;
    return true;
}

// Steps in the timeline are dragged to another place: a line shows where they go in.
void App::dragSteps(const std::vector<StripCell>& cells, float x0, float y, Vector2 m) {
    std::vector<int> ids = m_dragSteps;
    if (m_doc.indexOf(ids[0]) < 0 || IsKeyPressed(KEY_ESCAPE)) { m_dragSteps.clear(); m_dragStepOn = false; return; }
    const std::string name = ids.size() == 1 ? m_doc.find(ids[0])->name : std::to_string(ids.size()) + " steps";
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        if (std::fabs(m.x - m_dragStepX) > 8) m_dragStepOn = true;
        if (!m_dragStepOn) return;
        const int gap = gapAt(cells, m.x - x0);
        if (gap != m_dragStepTo) {
            m_dragStepTo = gap;
            Document probe = m_doc;
            m_dragStepWhy = m_rollback >= 0 ? "Drag the timeline marker back to the end first" : moveSteps(probe, ids, gap);
        }
        if (ids.size() == 1 && (gap == m_doc.indexOf(ids[0]) || gap == m_doc.indexOf(ids[0]) + 1)) return;  // where it is
        const Color c = m_dragStepWhy.empty() ? col::accent : col::error;
        DrawRectangle((int)(x0 + gapX(cells, gap)) - 1, (int)y + 2, 3, 32, c);
        const std::string t = m_dragStepWhy.empty() ? "Move " + name + " here" : m_dragStepWhy;
        const float w = textWidth(t, 13) + 16, bx = std::clamp(m.x - w / 2, 4.0f, std::max(4.0f, ui::screenW() - w - 4));
        DrawRectangleRec({bx, y - 30, w, 24}, col::tooltip);
        text(t, bx + 8, y - 25, 13, m_dragStepWhy.empty() ? col::tooltipText : col::tooltipWarn);
        return;
    }
    const int  to = m_dragStepTo;
    const bool on = m_dragStepOn;
    m_dragSteps.clear();
    m_dragStepOn = false;
    if (on && to >= 0) moveStepsTo(ids, to);
    else if (!on && m_lastClickFeature >= 0) m_selSteps.clear();  // just a click on one of several: only that one
}
