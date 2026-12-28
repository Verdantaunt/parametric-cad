// Several designs open at once: the document tabs in the app bar.
//
// The design you are looking at lives in the ordinary members of App (m_doc, m_undo, m_build, m_path...). The others
// wait in m_tabs, each with its own undo steps, view, workspace and meshes, so going back to one is instant.
// parkTab() puts the shown design away and loadTab() takes one out; everything else goes through switchTab(),
// freshTab() and closeTab(). Tabs are named by id, because their place in the row changes.

#include "App.h"
#include "FileDialog.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {

constexpr float kTabMin = 84, kTabGap = 2, kTabTop = 6;

bool holdsWork(const std::string& path, const Document& doc) { return !path.empty() || !doc.features.empty(); }

// Text cut to fit, never in the middle of a letter
std::string cut(std::string s, float w, int size, Weight weight) {
    if (textWidth(s, size, weight) <= w) return s;
    while (!s.empty() && textWidth(s + "...", size, weight) > w) {
        while (s.size() > 1 && (s.back() & 0xC0) == 0x80) s.pop_back();
        s.pop_back();
    }
    return s.empty() ? s : s + "...";
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Which tab is which

int App::tabIndex(int id) const {
    for (size_t i = 0; i < m_tabs.size(); i++) if (m_tabs[i].id == id) return (int)i;
    return -1;
}

int App::tabWith(const std::string& path) const {  // the tab a file is open in (its id), -1 = none
    if (path.empty()) return -1;
    for (size_t i = 0; i < m_tabs.size(); i++)
        if (lib::samePath(path, (int)i == m_tab ? m_path : m_tabs[i].path)) return m_tabs[i].id;
    return -1;
}

std::string App::tabName(int i) const {
    const std::string& path = i == m_tab ? m_path : m_tabs[i].path;
    return path.empty() ? "Untitled" : lib::stem(path);
}

bool App::tabUnsaved(int i) const {
    if (i == m_tab) return m_dirty && holdsWork(m_path, m_doc);
    return m_tabs[i].dirty && holdsWork(m_tabs[i].path, m_tabs[i].doc);
}

// ---------------------------------------------------------------------------------------------
// Switching

void App::parkTab() {
    landBuild();
    dwgCancel();  // a view or note halfway onto the sheet does not go along
    // Finish what is going on: an open dialog counts as OK, and a sketch opens again when you come back
    int sketch = m_mode == Mode::Sketch ? m_sketchId : -1;
    if (m_mode == Mode::EditFeature) finishFeature(true);
    enterModel();

    DocTab& t = m_tabs[m_tab];
    t.doc = std::move(m_doc);
    t.undo = std::move(m_undo);
    t.redo = std::move(m_redo);
    t.build = std::move(m_build);
    t.parts = std::move(m_parts);
    t.bodyCentres = std::move(m_bodyCentres);
    t.built = true;
    t.paramError = m_paramError;
    t.path = m_path;
    t.dirty = m_dirty;
    t.autosaveDue = m_dirty;
    t.suggestName = m_suggestName;
    t.versionMsg = m_versionMsg;
    t.dataProject = m_dataProject;
    t.rollback = m_rollback;
    t.sketchId = sketch;
    t.selectedFeature = m_selectedFeature;
    t.selectedBody = m_selectedBody;
    t.lastVariant = m_lastVariant;
    if (!m_picks.empty()) m_selBodies.clear();
    dropPicks();
    m_overFace = m_overEdge = m_overSketch = m_overArea = -1;
    m_pickMesh = nullptr;
    t.selBodies = m_selBodies;
    t.hiddenBodies = m_hiddenBodies;
    t.viewTarget = m_orbit.target();
    t.viewYaw = m_orbit.yaw();
    t.viewPitch = m_orbit.pitch();
    t.viewDistance = m_orbit.distance();
    t.section = m_section;
    t.sectionFlip = m_sectionFlip;
    t.sectionAxis = m_sectionAxis;
    t.sectionOffset = m_sectionOffset;
    t.explodeOn = m_explodeOn;
    t.explode = m_explode;
    t.designTab = m_designTab;
    t.drawingWs = m_drawingWs;
    t.renderWs = m_renderWs;
    m_doc = Document{};
    m_undo.clear();
    m_bodyClip.clear();
    m_redo.clear();
    m_build = BuildResult{};
    m_parts.clear();
}

// Takes tab i out of m_tabs. What was shown must have been parked (or be thrown away on purpose).
void App::loadTab(int i) {
    enterModel();  // (while m_doc is still the old one: it may finish a line)
    openMotionStudy(false);
    openStress(false);
    enterDrawing(false);
    enterRender(false);
    for (PartMesh& p : m_parts)
        dropPart(p);

    m_tab = i;
    DocTab& t = m_tabs[i];
    t.shownAt = ++m_shownCount;
    m_doc = std::move(t.doc);
    m_undo = std::move(t.undo);
    m_bodyClip.clear();  // (body numbers belong to one design)
    m_redo = std::move(t.redo);
    m_build = std::move(t.build);
    m_parts = std::move(t.parts);
    m_bodyCentres = std::move(t.bodyCentres);
    t.doc = Document{};
    t.undo.clear();
    t.redo.clear();
    t.build = BuildResult{};
    t.parts.clear();
    t.bodyCentres.clear();
    m_paramError = t.paramError;
    m_path = t.path;
    m_dirty = t.dirty;
    m_suggestName = t.suggestName;
    m_versionMsg = t.versionMsg;
    if (m_path.empty() && t.built) m_dataProject = t.dataProject;  // where a new model is going to be saved
    m_rollback = t.rollback;
    m_builtUpTo = buildLimit();
    m_lostSeen.clear();
    m_lostSeen = failedSteps();
    m_stripHover = m_browserBody = -1;
    m_browserGroup.clear();
    m_partDrag = PartDrag{};
    m_clashes.clear();
    m_clashBuild = -1;
    m_facePointBuild = -1;
    m_selectedFeature = t.selectedFeature;
    m_selectedBody = t.selectedBody;
    m_lastVariant = t.lastVariant;
    m_selBodies = t.selBodies;
    m_hiddenBodies = t.hiddenBodies;
    if (t.built) m_orbit.setView(t.viewTarget, t.viewYaw, t.viewPitch, t.viewDistance);
    m_section = t.section;
    m_sectionFlip = t.sectionFlip;
    m_sectionAxis = t.sectionAxis;
    m_sectionOffset = t.sectionOffset;
    m_explodeOn = t.explodeOn;
    m_explode = t.explode;
    m_designTab = t.designTab;

    // Whatever was worked out from, or picked in, the design that was here
    m_buildCount++;
    m_buildSeconds = m_rebuildAt = 0;
    m_firmField = m_firmPress = -1;
    m_limitsValid = false;
    m_gravityModel.clear();
    m_interference = false;
    m_printOpen = false;
    m_printIssues.clear();
    m_printFor = m_printPick = -1;
    m_overlaps.clear();
    m_gaps.clear();
    m_motionHits.clear();
    m_projTri = m_projEdge = m_hoverEdge = m_hoverFace = m_hoverBody = -1;
    m_projLoops.clear();
    m_projLine = {};
    forgetMeasure();
    m_hoverShape = m_hoverSketch = m_hoverProfile = m_hoverPlane = -1;
    m_loftFirstSketch = m_loftFirstShape = m_relShape = m_dimFirstShape = -1;
    m_pickSketch = -1;
    m_loftAdding = m_newPipe = m_drawPick = false;
    m_drawHid = -1;
    m_rulePicks.clear();
    m_selRule = m_hoverRule = m_labelDrag = m_editRule = -1;
    m_dragging = m_newConstruction = false;
    m_hoverPart = {};
    clearAids();
    m_freedomKey = 0;
    m_freedomSketch = -1;
    m_dwgSel = m_dwgHover = m_dwgDrag = {};
    m_dwgStep = 0;
    m_dwgTool = kDwgSelect;
    m_dwgZoom = 0;
    m_dwgHave = false;
    m_dwgCard = false;
    m_dwgMore = 0;
    dwgForgetThumbs();
    m_dragSteps.clear();
    m_selSteps.clear();
    m_stripScroll = 0;
    m_stripSeen = m_stripCount = -1;
    m_playMarker = 0;
    m_dragging = m_dragMarker = m_arrowDrag = m_boxPending = m_boxSel = false;
    m_lastClickFeature = -1;
    m_bodyPanel = m_exportOpen = m_colorPicker = m_branchNaming = m_cmdOpen = false;
    m_historySel.clear();
    m_historyScroll = m_browserScroll = 0;
    m_menuOpen = -1;
    m_focusField = -1;
    m_lastLinkCheck = -100;  // a component may have been saved in another tab: look at once
}

void App::switchTab(int id) {
    int i = tabIndex(id);
    if (i < 0) return;
    if (m_home) leaveHome();
    if (i == m_tab) return;
    parkTab();
    loadTab(i);
    showLoadedTab();
}

// After loadTab() of a tab that was waiting
void App::showLoadedTab() {
    const DocTab& t = m_tabs[m_tab];
    int sketch = t.sketchId;
    bool drawing = t.drawingWs, render = t.renderWs;
    if (!t.built) {  // brought back after a crash: not built yet
        rebuild();
        fitView();
    }
    if (drawing) enterDrawing(true);
    else if (render) enterRender(true);
    else if (sketch >= 0) editSketch(sketch);
    updateTitle();
}

void App::stepTab(int dir) {
    if (m_home) { leaveHome(); return; }
    int n = (int)m_tabs.size();
    if (n > 1) switchTab(m_tabs[(m_tab + dir + n) % n].id);
}

// An empty tab, shown. The caller fills in m_doc and rebuilds. A tab with nothing in it is used again.
void App::freshTab() {
    bool blank = !holdsWork(m_path, m_doc) && m_undo.empty() && m_redo.empty();
    DocTab fresh;
    fresh.designTab = m_designTab;
    if (blank) {
        dropAutosave(m_tabs[m_tab]);
        fresh.id = m_tabs[m_tab].id;
        m_tabs[m_tab] = std::move(fresh);
        loadTab(m_tab);
        return;
    }
    parkTab();
    fresh.id = m_nextTabId++;
    m_tabs.insert(m_tabs.begin() + m_tab + 1, std::move(fresh));
    loadTab(m_tab + 1);
}

// ---------------------------------------------------------------------------------------------
// Closing

void App::closeTab(int id, std::function<void()> then) {
    int i = tabIndex(id);
    if (i < 0) { if (then) then(); return; }
    int back = m_tabs[m_tab].id;
    bool home = m_home;
    auto drop = [this, id, back, home, then] {
        dropTab(id);
        if (back != id) switchTab(back);  // it was only shown to ask about it
        if (home && !m_home) goHome(m_page, m_project, m_projectDocs);
        if (then) then();
    };
    if (!tabUnsaved(i)) { drop(); return; }
    if (i != m_tab) switchTab(id);  // see what the question is about
    guardUnsaved(drop);
}

void App::closeOtherTabs(int id) {
    for (const DocTab& t : m_tabs)
        if (t.id != id) { closeTab(t.id, [this, id] { closeOtherTabs(id); }); return; }
    switchTab(id);
}

void App::dropTab(int id) {
    int i = tabIndex(id);
    if (i < 0) return;
    dropAutosave(m_tabs[i]);
    if (i != m_tab) {
        for (PartMesh& p : m_tabs[i].parts)
            dropPart(p);
        m_tabs.erase(m_tabs.begin() + i);
        if (i < m_tab) m_tab--;
        return;
    }
    m_mode = Mode::Model;  // nothing here needs finishing any more
    if (m_tabs.size() == 1) {  // the last one: an empty design behind the home screen
        DocTab fresh;
        fresh.id = m_nextTabId++;
        m_tabs[0] = std::move(fresh);
        loadTab(0);
        rebuild();
        updateTitle();
        if (!m_home) goHome(m_page, m_project, m_projectDocs);
        return;
    }
    int next = i ? 0 : 1;  // back to the one that was shown last
    for (int k = 0; k < (int)m_tabs.size(); k++)
        if (k != i && m_tabs[k].shownAt > m_tabs[next].shownAt) next = k;
    loadTab(next);  // (frees the meshes that were shown)
    m_tabs.erase(m_tabs.begin() + i);
    if (i < next) m_tab--;
    showLoadedTab();
}

// Closing the program: ask about every tab with unsaved work, one at a time. Nothing is thrown away before the last
// answer, so Cancel leaves them all as they were. `answered` are the tabs already asked about.
void App::guardAllTabs(std::function<void()> then, std::set<int> answered) {
    std::vector<int> order = {m_tab};
    for (int i = 0; i < (int)m_tabs.size(); i++) if (i != m_tab) order.push_back(i);
    for (int i : order) {
        int id = m_tabs[i].id;
        if (!tabUnsaved(i) || answered.count(id)) continue;
        if (i != m_tab) switchTab(id);
        guardUnsaved([this, then, answered, id]() mutable {
            answered.insert(id);
            guardAllTabs(then, answered);
        });
        return;
    }
    then();
}

std::vector<std::string> App::openFiles() const {  // the saved designs that are open, the shown one first
    std::vector<std::string> out;
    if (!m_path.empty()) out.push_back(m_path);
    for (int i = 0; i < (int)m_tabs.size(); i++)
        if (i != m_tab && !m_tabs[i].path.empty()) out.push_back(m_tabs[i].path);
    return out;
}

// ---------------------------------------------------------------------------------------------
// The row of tabs in the app bar, from x to `right`

bool App::tabKeys(bool ctrl, bool shift) {
    if (!ctrl) return false;
    if (IsKeyPressed(KEY_TAB)) { stepTab(shift ? -1 : 1); return true; }
    if (IsKeyPressed(KEY_W) && !m_home) { closeTab(m_tabs[m_tab].id); return true; }
    return false;
}

void App::tabMenu(int id, float x) {
    int i = tabIndex(id);
    if (i < 0) return;
    clearActions();
    std::string path = i == m_tab ? m_path : m_tabs[i].path;
    addAction(Icon::Save, "Save", [this, id] { switchTab(id); saveDocument(false); }, true, i == m_tab ? "Ctrl+S" : "");
    addAction(Icon::OpenOutside, "Show in Explorer", [path] {
        size_t slash = path.find_last_of("/\\");
        if (slash != std::string::npos) openInSystem(path.substr(0, slash));
    }, !path.empty());
    addAction(Icon::Delete, "Close", [this, id] { closeTab(id); }, true, i == m_tab ? "Ctrl+W" : "");
    addAction(Icon::Delete, "Close the others", [this, id] { closeOtherTabs(id); }, m_tabs.size() > 1, "", false, "No other design is open.");
    openActions(x, (float)kAppBarH);
}

void App::drawTabs(float x, float right) {
    Vector2 mouse = GetMousePosition();
    bool pressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed;
    auto back = [&](Rectangle tab, bool on) {
        bool hover = CheckCollisionPointRec(mouse, tab);
        if (on || hover) DrawRectangleRec(tab, on ? col::ribbon : col::appBarHover);
        if (on) {
            DrawRectangle((int)tab.x, kAppBarH - 1, (int)tab.width, 1, col::ribbon);
            DrawRectangle((int)tab.x, (int)tab.y, (int)tab.width, 2, col::accent);
        }
        return hover;
    };

    // Home
    Rectangle home = {x, kTabTop, 46, kAppBarH - kTabTop};
    if (back(home, m_home)) {
        setTip(18, home, "Home", "Saved models, projects and documentation.");
        if (pressed && !m_home) { m_mouseUsed = true; later([this] { goHome(m_page, m_project, m_projectDocs); }); }  // back to where you were
    }
    icon(Icon::Home, {home.x + 13, home.y + 5, 20, 20}, col::text);
    x += home.width + kTabGap;

    // As wide as their names while there is room, then the widest ones shrink first
    int n = (int)m_tabs.size();
    float room = right - x - 30;  // 30: the + button
    std::vector<float> want(n);
    for (int i = 0; i < n; i++) want[i] = std::clamp(textWidth(tabName(i), 14, Weight::Bold) + 68, 110.0f, 260.0f);
    auto total = [&](float most) {
        float s = 0;
        for (float w : want) s += std::min(w, most) + kTabGap;
        return s;
    };
    float most = 260;
    while (most > kTabMin && total(most) > room) most -= 1;
    int first = 0, last = n;
    bool list = total(most) > room;  // too many even so: show the ones around the open one, and a list of all
    if (list) {
        room -= 26;
        int fit = std::max(1, (int)(room / (kTabMin + kTabGap)));
        first = std::clamp(m_tab - fit / 2, 0, std::max(0, n - fit));
        last = std::min(n, first + fit);
        most = std::max(kTabMin, room / fit - kTabGap);
    }

    static std::string s_title, s_body;  // (setTip keeps the text only as long as it needs to draw it)
    std::vector<Rectangle> rects(n);
    for (int i = first; i < last; i++) {
        const int id = m_tabs[i].id;
        bool on = i == m_tab && !m_home, unsaved = tabUnsaved(i);
        Rectangle tab = {std::round(x), kTabTop, std::round(std::min(want[i], most)), kAppBarH - kTabTop};
        rects[i] = tab;
        x += tab.width + kTabGap;
        bool hover = back(tab, on);
        bool blank = n == 1 && !holdsWork(m_path, m_doc);  // the empty design at the start: nothing to close
        Rectangle cross = {tab.x + tab.width - 23, tab.y + 6, 18, 18};
        bool onCross = hover && !blank && CheckCollisionPointRec(mouse, cross), showCross = !blank && (onCross || (!unsaved && (on || hover)));
        bool withIcon = tab.width > 100;
        float tx = tab.x + (withIcon ? 37 : 10);
        if (withIcon) icon(Icon::Body, {tab.x + 11, tab.y + 6, 19, 19}, col::subtle);
        text(cut(tabName(i), cross.x - 4 - tx, 14, Weight::Bold), tx, tab.y + 8, 14, on ? col::text : col::subtle, Weight::Bold);
        if (showCross) {
            if (onCross) DrawRectangleRec(cross, on ? col::hover : col::ribbon);
            Vector2 c = {cross.x + 9, cross.y + 9};
            Color ink = onCross ? col::text : col::subtle;
            DrawLineEx({c.x - 4, c.y - 4}, {c.x + 4, c.y + 4}, 1.6f, ink);
            DrawLineEx({c.x - 4, c.y + 4}, {c.x + 4, c.y - 4}, 1.6f, ink);
        } else if (unsaved) {
            DrawRectangleRec({cross.x + 5, cross.y + 5, 8, 8}, col::highlight);
        }
        if (!on && !hover && i + 1 < last && i + 1 != m_tab) DrawRectangle((int)(tab.x + tab.width), (int)tab.y + 7, 1, (int)tab.height - 14, col::ribbonLine);
        if (!hover || m_menuOpen >= 0) continue;
        const std::string& path = i == m_tab ? m_path : m_tabs[i].path;
        if (onCross) { s_title = i == m_tab ? "Close  (Ctrl+W)" : "Close"; s_body = tabName(i); }
        else { s_title = tabName(i) + (unsaved ? "  (not saved)" : ""); s_body = path.empty() ? "Ctrl+S saves it in your library." : path; }
        if (m_tabDrag < 0) setTip(onCross ? 1651 : 1660 + i % 30, tab, s_title.c_str(), s_body.c_str());
        if (m_mouseUsed) continue;
        if ((pressed && onCross) || IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) {
            m_mouseUsed = true;
            if (!blank) later([this, id] { closeTab(id); });
        } else if (pressed) {
            m_mouseUsed = true;
            m_menuOpen = -1;
            m_tabDrag = id;
            if (!on) later([this, id] { switchTab(id); });
        } else if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
            m_mouseUsed = true;
            later([this, id, at = mouse.x] { tabMenu(id, at); });  // (this click would close it again)
        }
    }

    // Dragging a tab along the row moves it
    if (m_tabDrag >= 0) {
        int from = tabIndex(m_tabDrag), to = -1;
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) || from < 0) m_tabDrag = -1;
        else
            for (int i = first; i < last; i++) {
                float half = rects[from].width / 2;  // (past the middle, so tabs of different widths don't flicker)
                if (i < from && mouse.x < rects[i].x + std::min(half, rects[i].width)) { to = i; break; }
                if (i > from && mouse.x > rects[i].x + rects[i].width - std::min(half, rects[i].width)) to = i;
            }
        if (to >= 0) later([this, id = m_tabDrag, to] { moveTab(id, to); });
    }

    if (list) {
        Rectangle r = {x, 7, 24, 24};
        bool hover = CheckCollisionPointRec(mouse, r);
        if (hover) DrawRectangleRec(r, col::appBarHover);
        DrawTriangle({r.x + 7, r.y + 10}, {r.x + 12, r.y + 16}, {r.x + 17, r.y + 10}, col::appBarText);
        if (hover) setTip(1650, r, "All open designs", nullptr);
        if (hover && pressed) {
            bool open = m_menuOpen == 96;
            m_mouseUsed = true;
            if (open) m_menuOpen = -1;
            else {
                clearActions();
                size_t rows = (size_t)std::max(4.0f, (screenH() - kAppBarH - 40) / 30);
                for (int i = 0; i < n && m_menuItems.size() < rows; i++)
                    addAction(Icon::Body, cut(tabName(i), 140, 13, Weight::Regular), [this, id = m_tabs[i].id] { switchTab(id); }, true,
                              tabUnsaved(i) ? "not saved" : "", i == m_tab);
                openActions(r.x, (float)kAppBarH);
            }
        }
        x += 26;
    }
    Rectangle plus = {x + 2, 7, 24, 24};
    bool onPlus = CheckCollisionPointRec(mouse, plus);
    if (onPlus) DrawRectangleRec(plus, col::appBarHover);
    DrawRectangleRec({plus.x + 6, plus.y + 11, 12, 2}, col::appBarText);
    DrawRectangleRec({plus.x + 11, plus.y + 6, 2, 12}, col::appBarText);
    if (onPlus) {
        setTip(1652, plus, "New design in its own tab  (Ctrl+N)", nullptr);
        if (pressed && !m_mouseUsed) { m_mouseUsed = true; later([this] { newDocument(); }); }
    }
}

void App::moveTab(int id, int to) {
    int from = tabIndex(id);
    if (from < 0 || to < 0 || to >= (int)m_tabs.size() || from == to) return;
    int shown = m_tabs[m_tab].id;
    DocTab t = std::move(m_tabs[from]);
    m_tabs.erase(m_tabs.begin() + from);
    m_tabs.insert(m_tabs.begin() + to, std::move(t));
    m_tab = tabIndex(shown);
}
