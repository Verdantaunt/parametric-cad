// Command search (Ctrl+K, or S at the mouse, or the magnifier in the app bar): type part of a tool's name
// and run it from the list, wherever its button lives. And the undo list: the arrow next to Undo shows the
// last steps by name, so you can jump back several at once.

#include "App.h"
#include "FileDialog.h"
#include <filesystem>
#include "raymath.h"

#include <algorithm>
#include <cctype>
#include <nlohmann/json.hpp>

using namespace ui;
using json = nlohmann::json;

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

const char* ctxName(int ctx) {
    static const char* tabs[] = {"SOLID", "ASSEMBLE", "SIMULATE", "INSPECT", "MAKE", "SHEET METAL"};
    if (ctx >= 0 && ctx < 6) return tabs[ctx];
    if (ctx == kCtxSketch) return "SKETCH";
    if (ctx == kCtxDrawing) return "DRAWING";
    return "";
}

}  // namespace

void App::recordCommand(int id, Icon ic, const char* label, const char* tip, const std::string& shortcut, const Avail& on, bool sketching) {
    int ctx = sketching ? kCtxSketch : m_drawingWs ? kCtxDrawing : m_designTab;
    auto it = m_cmdIndex.find(id);
    if (sketching && m_cmdIndexing && it != m_cmdIndex.end() && it->second.ctx != kCtxSketch) return;  // it has its own button outside a sketch
    if (it != m_cmdIndex.end() && it->second.ctx != ctx && it->second.ctx == m_designTab) return;  // keep the first tab it was seen on
    CmdEntry& e = m_cmdIndex[id];
    e.id = id;
    e.icon = ic;
    e.label = label ? label : "";
    e.tip = tip ? tip : "";
    e.shortcut = shortcut.size() <= 12 ? shortcut : "";  // "(K)" yes, "(more on the SIMULATE tab)" no
    if (it == m_cmdIndex.end() || it->second.ctx == ctx) e.ctx = ctx;
    e.enabled = on.ok;
    e.why = on.why;
}

void App::openCommandSearch(bool open, bool atMouse) {
    m_cmdOpen = open;
    m_cmdPos = atMouse ? GetMousePosition() : Vector2{-1, -1};
    m_cmdQuery.clear();
    m_cmdSel = 0;
    m_menuOpen = -1;
    if (open) { m_focusField = -1; m_cmdIndexedAll = false; }  // look again: other tools may be usable now
}

// Every tab's buttons, recorded without drawing anything, so the search knows tools on tabs not opened yet.
void App::indexCommands() {
    if (m_cmdIndexedAll || m_mode == Mode::Sketch || m_drawingWs || IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return;
    int tab = m_designTab, pick = m_menuPick, menu = m_menuOpen, tipId = m_tipId;
    bool used = m_mouseUsed;
    std::string tipTitle = m_tipTitle, tipBody = m_tipBody;
    Rectangle tipRect = m_tipRect;
    std::vector<MenuItem> items = m_menuItems;
    m_cmdIndexing = true;
    m_mouseUsed = true;  // nothing reacts to the mouse in this pass
    m_menuPick = -1;
    m_menuOpen = -1;
    BeginScissorMode(0, 0, 1, 1);
    for (int t = 0; t < 6; t++) {  // every DESIGN tab, SHEET METAL included
        m_designTab = t;
        drawToolbar();
    }
    // and the tools you get inside a sketch, as if one was open
    const Mode mode = m_mode;
    const int sketch = m_sketchId;
    m_mode = Mode::Sketch;
    m_sketchId = -1;
    drawToolbar();
    m_mode = mode;
    m_sketchId = sketch;
    EndScissorMode();
    m_cmdIndexing = false;
    m_designTab = tab; m_menuPick = pick; m_menuOpen = menu; m_mouseUsed = used;
    m_tipId = tipId; m_tipTitle = tipTitle; m_tipBody = tipBody; m_tipRect = tipRect;
    m_menuItems = items;
    m_cmdIndexedAll = true;
}

// The tools that draw something: chosen outside a sketch, they start one.
static SketchTool drawingTool(int id) {
    static const std::map<int, SketchTool> tools = {
        {20, SketchTool::Line}, {39, SketchTool::Spline}, {33, SketchTool::Arc}, {282, SketchTool::ArcCentre},
        {21, SketchTool::Rect}, {81, SketchTool::RectCenter}, {280, SketchTool::Rect3},
        {22, SketchTool::Circle}, {80, SketchTool::Circle3}, {281, SketchTool::Circle2}, {82, SketchTool::Ellipse},
        {23, SketchTool::Slot}, {24, SketchTool::Polygon}, {90, SketchTool::Gear}, {31, SketchTool::Text},
        {9200, SketchTool::SlotOverall}, {9201, SketchTool::SlotCentre}, {9202, SketchTool::SlotArc}, {9203, SketchTool::MidLine}, {9204, SketchTool::TanCircle}, {9205, SketchTool::Point},
        {34, SketchTool::Project}, {284, SketchTool::Intersect}};
    const auto it = tools.find(id);
    return it == tools.end() ? SketchTool::Select : it->second;
}

std::vector<CmdEntry> App::commandMatches() const {
    std::string q = lower(m_cmdQuery);
    // words of the query must all appear (in the name or the tooltip); the name counts most
    std::vector<std::string> words;
    {
        std::string w;
        for (char c : q) {
            if (c == ' ') { if (!w.empty()) words.push_back(w); w.clear(); }
            else w += c;
        }
        if (!w.empty()) words.push_back(w);
    }
    bool sketching = m_mode == Mode::Sketch;
    std::vector<std::pair<int, CmdEntry>> scored;
    for (const auto& [id, known] : m_cmdIndex) {
        CmdEntry e = known;
        if (e.ctx == kCtxDrawing && !m_drawingWs) continue;
        if (m_drawingWs && e.ctx != kCtxDrawing) continue;
        const bool startsSketch = e.ctx == kCtxSketch && !sketching;
        if (startsSketch) {
            if (id >= 25 && id <= 30) continue;  // Select, Delete, Extrude, Finish...: nothing to look for out here
            const bool draws = drawingTool(id) != SketchTool::Select;
            e.enabled = draws && (e.enabled || (id != 34 && id != 284));
            if (!draws) e.why = "Open or start a sketch first (K).";
        }
        std::string name = lower(e.label), tip = lower(e.tip);
        int score = 0;
        bool all = true;
        for (std::string w : words) {
            if (w == "rule" || w == "rules") w = "constraint";  // what they were called before
            size_t at = name.find(w);
            if (at == 0) score += 30;
            else if (at != std::string::npos) score += (name[at - 1] == ' ' ? 22 : 12);
            else if (tip.find(w) != std::string::npos) score += 4;
            else { all = false; break; }
        }
        if (!all) continue;
        if (startsSketch) score -= 4;  // "Fillet" means the one for solids first
        if (e.ctx == (sketching ? kCtxSketch : m_designTab)) score += 3;  // tools you can see right now first
        if (words.empty())  // nothing typed yet: what was used last comes first
            if (auto it = std::find(m_lastTools.begin(), m_lastTools.end(), id); it != m_lastTools.end()) score += 100 - (int)(it - m_lastTools.begin());
        if (!e.enabled) score -= 5;
        scored.push_back({score, e});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first > b.first;
        return a.second.label < b.second.label;
    });
    std::vector<CmdEntry> out;
    for (auto& [s, e] : scored) out.push_back(e);
    return out;
}

void App::runCommand(const CmdEntry& e) {
    openCommandSearch(false);
    if (e.ctx == kCtxSketch && m_mode != Mode::Sketch) {
        if (!e.enabled) { message(e.label + ": " + e.why); return; }
        startSketch(drawingTool(e.id));
        toolUsed(e.id);
        return;
    }
    if (e.ctx >= 0 && e.ctx < 6) {
        if (m_mode == Mode::Sketch) finishSketch();
        m_designTab = e.ctx;
    }
    m_menuPick = e.id;  // the button picks it up next frame, as if chosen from its group's list (and says why if it can't be used)
}

bool App::commandKeys() {
    if (!m_cmdOpen) return false;
    for (int ch : m_chars)
        if (ch >= 32 && ch < 127 && m_cmdQuery.size() < 40) { m_cmdQuery += (char)ch; m_cmdSel = 0; }
    if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !m_cmdQuery.empty()) { m_cmdQuery.pop_back(); m_cmdSel = 0; }
    std::vector<CmdEntry> list = commandMatches();
    int n = std::min((int)list.size(), 12);
    if (IsKeyPressed(KEY_DOWN) || IsKeyPressedRepeat(KEY_DOWN)) m_cmdSel = n ? (m_cmdSel + 1) % n : 0;
    if (IsKeyPressed(KEY_UP) || IsKeyPressedRepeat(KEY_UP)) m_cmdSel = n ? (m_cmdSel + n - 1) % n : 0;
    if (IsKeyPressed(KEY_ESCAPE)) openCommandSearch(false);
    else if ((IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) && n > 0) runCommand(list[std::clamp(m_cmdSel, 0, n - 1)]);
    return true;
}

void App::drawCommandSearch() {
    if (!m_cmdOpen) return;
    indexCommands();
    float W = ui::screenW();
    float bw = std::min(600.0f, W - 40);
    Rectangle box = {(W - bw) / 2, (float)kToolbarH + 14, bw, 40};
    std::vector<CmdEntry> list = commandMatches();
    int n = std::min((int)list.size(), 12);
    const float rowH = 34;
    if (m_cmdPos.x >= 0) {  // opened with S: at the mouse, with room below for a full list
        bw = box.width = std::min(420.0f, W - 40);
        box.x = std::clamp(m_cmdPos.x - 24, 10.0f, W - bw - 10);
        box.y = std::clamp(m_cmdPos.y - 20, (float)kToolbarH + 6, std::max((float)kToolbarH + 6, ui::screenH() - 12 * rowH - 70));
    }
    Rectangle whole = {box.x, box.y, box.width, box.height + 6 + std::max(1, n) * rowH + 8};
    DrawRectangleRec({whole.x + 4, whole.y + 5, whole.width, whole.height}, col::shadow);
    DrawRectangleRec(whole, col::dialog);
    DrawRectangleLinesEx(whole, 1, col::border);
    // the typing line
    DrawRectangleRec({box.x + 8, box.y + 8, box.width - 16, 28}, col::field);
    DrawRectangleLinesEx({box.x + 8, box.y + 8, box.width - 16, 28}, 1, col::accent);
    icon(Icon::Search, {box.x + 14, box.y + 13, 18, 18}, col::subtle);
    if (m_cmdQuery.empty()) text(m_cmdPos.x >= 0 ? "Search commands" : "Search commands: type a name, like fillet, hinge or section", box.x + 40, box.y + 14, 13, col::faint);
    else text(m_cmdQuery, box.x + 40, box.y + 14, 13, col::text);
    if (((int)(GetTime() * 2)) % 2 == 0) {
        float cx = box.x + 40 + (m_cmdQuery.empty() ? 0 : textWidth(m_cmdQuery, 13));
        DrawRectangle((int)cx + 1, (int)box.y + 13, 1, 18, col::text);
    }
    text("Enter: run   Esc: close", box.x + box.width - 150, box.y + 14, 11, col::faint);
    Vector2 mouse = GetMousePosition();
    float y = box.y + box.height + 6;
    if (n == 0) text(m_cmdIndex.empty() ? "Looking up the tools..." : "Nothing matches. Try another word.", box.x + 16, y + 9, 13, col::subtle);
    for (int i = 0; i < n; i++) {
        const CmdEntry& e = list[i];
        Rectangle r = {box.x + 6, y, box.width - 12, rowH - 2};
        bool hover = CheckCollisionPointRec(mouse, r);
        if (hover && (GetMouseDelta().x != 0 || GetMouseDelta().y != 0)) m_cmdSel = i;
        if (i == m_cmdSel) DrawRectangleRec(r, col::accentSoft);
        bool chosen = i == m_cmdSel;
        icon(e.icon, {r.x + 6, r.y + 6, 20, 20}, e.enabled ? col::text : col::faint);
        std::string name = e.label;
        text(name, r.x + 34, r.y + 3, 13, chosen ? col::onAccent : e.enabled ? col::text : col::faint, Weight::Bold);
        // the tooltip's second line says what it does
        std::string what;
        size_t nl = e.tip.find('\n');
        if (nl != std::string::npos) what = e.tip.substr(nl + 1, e.tip.find('\n', nl + 1) - nl - 1);
        if (!e.enabled && !e.why.empty()) what = e.why;
        size_t room = m_cmdPos.x >= 0 ? 46 : 70;
        if (what.size() > room) what = what.substr(0, room - 2) + "...";
        text(what, r.x + 34, r.y + 18, 11, chosen ? col::onAccent : col::subtle);
        std::string right = std::string(ctxName(e.ctx)) + (e.shortcut.empty() ? "" : "   " + e.shortcut);
        float rw = textWidth(right, 11);
        text(right, r.x + r.width - rw - 8, r.y + 10, 11, chosen ? col::onAccent : col::subtle);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            m_mouseUsed = true;
            runCommand(e);
            return;
        }
        y += rowH;
    }
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed && !CheckCollisionPointRec(mouse, whole)) {
        m_mouseUsed = true;
        openCommandSearch(false);
    }
}

// ---------------------------------------------------------------------------
// Undo list
// ---------------------------------------------------------------------------
// What changed between two versions of the design, in a few words ("Edit Sketch1", "Add Fillet2").
std::string App::describeChange(const Document& before, const Document& after) const {
    std::map<int, const Feature*> a, b;
    for (const Feature& f : before.features) a[f.id] = &f;
    for (const Feature& f : after.features) b[f.id] = &f;
    for (const auto& [id, f] : b)
        if (!a.count(id)) return "Add " + f->name;
    for (const auto& [id, f] : a)
        if (!b.count(id)) return "Delete " + f->name;
    json ja = json::parse(::saveDocument(before), nullptr, false), jb = json::parse(::saveDocument(after), nullptr, false);
    if (ja.is_discarded() || jb.is_discarded()) return "Change";
    const json& fa = ja["features"];
    const json& fb = jb["features"];
    if (fa.size() == fb.size()) {
        bool sameOrder = true;
        for (size_t i = 0; i < fa.size(); i++) sameOrder &= fa[i].value("id", -1) == fb[i].value("id", -2);
        if (!sameOrder) return "Reorder the timeline";
        for (size_t i = 0; i < fa.size(); i++)
            if (fa[i] != fb[i]) {
                const Feature* f = b[fb[i].value("id", -1)];
                if (f && f->suppressed != a[f->id]->suppressed) return (f->suppressed ? "Switch off " : "Switch on ") + f->name;
                if (f && f->name != a[f->id]->name) return "Rename " + a[f->id]->name;
                return "Edit " + (f ? f->name : std::string("a feature"));
            }
    }
    for (auto it = jb.begin(); it != jb.end(); ++it)
        if (it.key() != "features" && it.key() != "hiddenBodies" && (!ja.contains(it.key()) || ja[it.key()] != it.value())) {
            const std::string& k = it.key();
            if (k == "params") return "Parameters";
            if (k == "groups") return "Groups in the timeline";
            if (k == "views") return "Saved views";
            if (k == "drawing") return "Drawing";
            if (k == "stress") return "Stress study";
            if (k.find("olor") != std::string::npos) return "Colours";
            if (k.find("ame") != std::string::npos) return "Body names";
            return "Change " + k;
        }
    return "Change";
}

void App::openUndoList(float x) {
    if (m_menuOpen == 95) { m_menuOpen = -1; return; }
    m_menuOpen = 95;
    m_menuRect.x = x;
    m_menuItems.clear();
    // newest first; each line undoes everything above it too
    const Document* newer = &m_doc;
    int shown = 0;
    for (int k = (int)m_undo.size() - 1; k >= 0 && shown < 20; k--, shown++) {
        std::string what = describeChange(m_undo[k], *newer);
        int steps = (int)m_undo.size() - k;
        m_menuItems.push_back({6000 + steps, Icon::Undo, what, steps == 1 ? "Ctrl+Z" : std::to_string(steps) + " steps", true, false});
        newer = &m_undo[k];
    }
    if (m_menuItems.empty()) m_menuItems.push_back({-4, Icon::Undo, "Nothing to undo yet", "", false, false});
}

void App::undoSteps(int steps) {
    if (m_mode == Mode::Sketch && (m_started || !m_linePts.empty())) sketchCancel();
    int done = 0;
    for (; done < steps && !m_undo.empty(); done++) {  // swap the versions first, then build once
        m_redo.push_back(m_doc);
        showVersion(m_undo.back());
        m_undo.pop_back();
    }
    if (!done) return;
    if (m_mode == Mode::EditFeature || (m_mode == Mode::Sketch && !currentSketch())) enterModel();
    m_selectedShape = -1;
    m_dirty = true;
    rebuild();
    updateTitle();
    message(steps == 1 ? "Undid 1 step" : "Undid " + std::to_string(steps) + " steps (Ctrl+Y brings them back)");
}

void App::checkComponents(bool force) {
    bool any = false;
    for (const Feature& f : m_doc.features) any |= f.type == FeatureType::Import && !f.linkPath.empty();
    if (!any) return;
    if (!force && GetTime() - m_lastLinkCheck < 1.5) return;
    m_lastLinkCheck = GetTime();
    std::string notes;
    int n = refreshComponents(m_doc, m_path, force, notes);
    if (n > 0) {
        m_dirty = true;
        rebuild();
        message(n == 1 ? "A component's file changed: updated it" : "Updated " + std::to_string(n) + " components from their files");
    } else if (force && !notes.empty()) {
        message(notes);
    }
}
