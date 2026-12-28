// Making a part ready for a 3D printer: the print check window with its marks on the part, room between parts that fit
// together, pegs across a cut, and the settings for holes that are printed (see Printing.h).

#include "App.h"
#include "Printing.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {

enum Field { BedX = 10310, BedY, BedZ, Thinnest, Lean, Room, PegWide = 10320, PegDeep, PegRoom, FitRoom };
enum Tip { RoofTips = 10340, SkinTip = 10345, PegTip = 10350, CheckTips = 10360 };

std::vector<std::string> wrapped(const std::string& s, float w, int size) {
    std::vector<std::string> out;
    std::string line;
    size_t at = 0;
    while (at < s.size()) {
        size_t end = s.find(' ', at);
        if (end == std::string::npos) end = s.size();
        const std::string word = s.substr(at, end - at);
        if (!line.empty() && textWidth(line + " " + word, size) > w) { out.push_back(line); line.clear(); }
        line += (line.empty() ? "" : " ") + word;
        at = end + 1;
    }
    if (!line.empty()) out.push_back(line);
    return out;
}

Color troubleColor(print::Trouble k) {
    return k == print::Trouble::ThinWall || k == print::Trouble::TightFit ? Color{226, 62, 50, 255} : k == print::Trouble::Overhang ? Color{236, 140, 40, 255} : Color{200, 120, 220, 255};
}

const char* fixName(print::Fix f) {
    using print::Fix;
    switch (f) {
    case Fix::CutInTwo: return "Cut in two";
    case Fix::Teardrop: return "Teardrop";
    case Fix::Skin:     return "Add layer";
    case Fix::Bevel:    return "Bevel it";
    case Fix::Chamfer:  return "Bevel under";
    case Fix::TurnIt:   return "Turn it";
    case Fix::Edit:     return "Edit step";
    case Fix::MakeRoom: return "Make room";
    default:            return "";
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// The print check
// ---------------------------------------------------------------------------
void App::openPrintCheck(bool open) {
    if (open) {
        needWholePart();
        m_interference = m_massPanel = false;  // they lie in the same corner
    }
    m_printOpen = open;
    m_printFor = m_printPick = -1;
    m_printScroll = 0;
    if (open) m_overhang = m_thin = false;  // the same colours, for the whole part
}

void App::runPrintCheck() {
    if (!m_printOpen || m_printFor == m_buildCount) return;
    if (m_mode == Mode::EditFeature && m_builtUpTo >= 0 && m_printFor >= 0) return;  // the part as it was at an earlier step
    if (m_mode != Mode::Model && m_printFor >= 0 && m_printSeconds > 0.1) return;  // a detailed part: when the dialog is closed
    const double from = GetTime();
    const std::vector<print::Issue> was = std::move(m_printIssues);
    print::Rules rules;
    rules.bedX = m_bed.x; rules.bedY = m_bed.y; rules.bedZ = m_bed.z;
    rules.angle = m_overhangAngle; rules.wall = m_printWall; rules.room = m_fitRoom;
    m_printIssues = m_build.empty ? std::vector<print::Issue>{} : print::check(m_doc, m_build, rules, m_hiddenBodies);
    m_printFor = m_buildCount;
    m_printHidden = m_hiddenBodies;
    m_printSeconds = GetTime() - from;
    // the one that was picked stays picked, if it is still there
    int now = -1;
    if (m_printPick >= 0 && m_printPick < (int)was.size())
        for (size_t k = 0; k < m_printIssues.size() && now < 0; k++)
            if (const print::Issue &a = was[m_printPick], &b = m_printIssues[k]; a.kind == b.kind && a.body == b.body && a.feature == b.feature && Vector3Distance(a.at, b.at) < 1) now = (int)k;
    m_printPick = now;
}

// Bring a spot into view, from the side it can be seen from
void App::showPrintIssue(int k) {
    if (k < 0 || k >= (int)m_printIssues.size()) return;
    m_printPick = k;
    const print::Issue& i = m_printIssues[k];
    const Vector3 middle = Vector3Scale(Vector3Add(m_build.boundsMin, m_build.boundsMax), 0.5f), away = Vector3Subtract(i.at, middle);
    const float whole = Vector3Distance(m_build.boundsMin, m_build.boundsMax);
    float yaw = m_orbit.yaw(), pitch = 25;
    if (std::fabs(i.out.y) < 0.9f) yaw = std::atan2(i.out.x, i.out.z) * RAD2DEG + 25;
    else {
        if (std::hypot(away.x, away.z) > whole * 0.05f) yaw = std::atan2(away.x, away.z) * RAD2DEG + 20;
        if (i.out.y < 0) pitch = -28;
    }
    m_orbit.setView(i.at, yaw, pitch, std::clamp(i.reach * 5, std::min(40.0f, whole), std::max(40.0f, whole * 1.6f)));
    centreFree();
}

void App::fixPrintIssue(int k) {
    if (k < 0 || k >= (int)m_printIssues.size() || m_printFor != m_buildCount) return;
    const print::Issue i = m_printIssues[k];
    m_printPick = k;
    if (m_mode == Mode::EditFeature) finishFeature(true);
    using print::Fix;
    switch (i.fix) {
    case Fix::CutInTwo: startPegCut(i.body); return;
    case Fix::MakeRoom: startFitGap(i.body, i.other); return;
    case Fix::Edit:     editFeature(i.feature); return;
    case Fix::TurnIt:   bestWayUp(i.body); return;
    case Fix::Chamfer:  bevelUnder(i); return;
    default: break;
    }
    Feature* f = m_doc.find(i.feature);
    if (!f) return;
    enterModel();
    beginChange();
    f = m_doc.find(i.feature);
    if (i.fix == Fix::Teardrop) f->holeRoof = 1;
    if (i.fix == Fix::Skin) { f->holeSkin = 0.2f; f->exprs.erase("holeSkin"); }
    if (i.fix == Fix::Bevel) {
        if (f->type == FeatureType::EdgeFillet) f->edgeChamfer = true;
        else {
            const Feature* sk = m_doc.find(f->sketchId);
            const auto at = m_build.sketchPlanes.find(f->sketchId);
            const Vector3 n = at != m_build.sketchPlanes.end() ? at->second.n : sk ? sk->plane.n : Vector3{0, 1, 0};
            (n.y * f->distance > 0 ? f->startEdge : f->endEdge) = 2;
        }
    }
    const std::string name = f->name;
    m_dirty = true;
    rebuild();
    message(name + (i.fix == Fix::Teardrop ? " has a teardrop roof now" : i.fix == Fix::Skin ? " has a 0.2 mm layer across it now. Push the screw through it after printing" : " is bevelled now") + ". Ctrl+Z takes it back.");
}

// A chamfer in the corner under something that sticks out, big enough to carry all of it
void App::bevelUnder(const print::Issue& i) {
    enterModel();
    float deep = 1;
    for (size_t t : i.tris)
        if (t < m_build.tris.size())
            for (Vector3 p : {m_build.tris[t].a, m_build.tris[t].b, m_build.tris[t].c}) {
                float d = 1e30f;
                for (const auto& [a, b] : i.hold) {
                    const Vector3 e = Vector3Subtract(b, a);
                    const float at = std::clamp(Vector3DotProduct(Vector3Subtract(p, a), e) / std::max(1e-9f, Vector3DotProduct(e, e)), 0.0f, 1.0f);
                    d = std::min(d, Vector3Distance(p, Vector3Add(a, Vector3Scale(e, at))));
                }
                if (d < 1e29f) deep = std::max(deep, d);
            }
    if (!facesReady()) { startEdgeFillet(true); return; }
    std::vector<PartPick> picks;
    for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
        if (m_edgeBuild.edgeBody[k] != i.body || m_edgeBuild.edgeConvex[k]) continue;
        const Vector3 middle = Vector3Scale(Vector3Add(m_edgeBuild.edges[k].first, m_edgeBuild.edges[k].second), 0.5f);
        const bool on = std::any_of(i.hold.begin(), i.hold.end(), [&](const std::pair<Vector3, Vector3>& h) {
            return std::fabs(Vector3Distance(h.first, middle) + Vector3Distance(h.second, middle) - Vector3Distance(h.first, h.second)) < 0.01f;
        });
        if (!on) continue;
        PartPick p;
        p.edges = edgePick((int)k);
        p.body = i.body;
        p.key = (int)k;
        picks.push_back(p);
    }
    m_picks = picks;
    m_picksBuilt = m_buildCount;
    m_picksBodies = m_selBodies;
    startEdgeFillet(true);
    if (Feature* f = m_doc.find(m_featureId); f && f->type == FeatureType::EdgeFillet) {
        f->edgeSize = std::ceil(deep * 10) / 10;
        rebuild();
        focusMainField(*f);
    }
}

// The spots on the part: coloured, and the picked one shines through
void App::drawPrintSpots() const {
    if (!m_printOpen || m_printFor != m_buildCount) return;
    auto paint = [&](const print::Issue& i, Color c) {
        const Matrix mm = motionMatrix(i.body);
        for (size_t t : i.tris) {
            if (t >= m_build.tris.size()) continue;
            const Triangle3& q = m_build.tris[t];
            auto lift = [&](Vector3 p) { return Vector3Transform(Vector3Add(p, Vector3Scale(q.normal, 0.02f)), mm); };
            DrawTriangle3D(lift(q.a), lift(q.b), lift(q.c), c);
        }
    };
    for (const print::Issue& i : m_printIssues) paint(i, troubleColor(i.kind));
    if (m_printPick < 0 || m_printPick >= (int)m_printIssues.size()) return;
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    rlDisableBackfaceCulling();
    paint(m_printIssues[m_printPick], Fade(troubleColor(m_printIssues[m_printPick].kind), 0.45f));
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    rlEnableDepthTest();
}

void App::drawPrintPanel() {
    if (!m_printOpen) return;
    if (m_interference || m_massPanel) { openPrintCheck(false); return; }  // opened over it
    if (m_printHidden != m_hiddenBodies) m_printFor = -1;
    runPrintCheck();
    const Vector2 mouse = GetMousePosition();
    const bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed, fresh = m_printFor == m_buildCount;
    const float w = 440, pad = 10, buttonW = 88;
    const Vector2 corner = sidePanel(w, false);
    const float x = corner.x, y = corner.y;
    // How high each line is
    struct Row { std::vector<std::string> what, advice; float h; };
    std::vector<Row> rows;
    float all = 0;
    for (const print::Issue& i : m_printIssues) {
        const float wide = w - 2 * pad - 30 - (i.fix == print::Fix::None ? 0 : buttonW + 8);
        Row r{wrapped(i.what, wide, 14), wrapped(i.advice, wide, 12), 0};
        r.h = 14 + 17.0f * r.what.size() + 15.0f * r.advice.size();
        all += r.h;
        rows.push_back(std::move(r));
    }
    const float head = 26 + 62, most = ui::screenH() - kStatusH - y - head - 70, listH = m_printIssues.empty() ? 46 : std::clamp(all, 40.0f, std::max(60.0f, most));
    const Rectangle r = {x, y, w, head + listH + 6};

    // The numbers on the part, under the panel
    if (fresh)
        for (size_t k = 0; k < m_printIssues.size(); k++) {
            const print::Issue& i = m_printIssues[k];
            const Vector2 at = ui::toScreen(Vector3Transform(i.at, motionMatrix(i.body)), m_orbit.camera());
            if (at.x < kPanelLeft + 12 || at.x > ui::screenW() - 12 || at.y < kToolbarH + 12 || at.y > ui::screenH() - kStatusH - 12 || CheckCollisionPointRec(at, {r.x - 12, r.y - 12, r.width + 24, r.height + 24}) ||
                (panelVisible() && CheckCollisionPointRec(at, m_dialogRect))) continue;
            const bool on = (int)k == m_printPick, over = Vector2Distance(mouse, at) < 11 && m_mode == Mode::Model;
            DrawCircleV(at, on || over ? 12.0f : 10.0f, on ? col::accent : troubleColor(i.kind));
            DrawCircleLinesV(at, on || over ? 12.0f : 10.0f, WHITE);
            textCentered(std::to_string(k + 1), {at.x - 12, at.y - 8, 24, 16}, 12, WHITE, Weight::Bold);
            if (!over) continue;
            setTip(CheckTips, {at.x - 12, at.y - 12, 24, 24}, i.what.c_str(), i.advice.c_str());
            m_mouseUsed = true;
            if (click) m_printPick = (int)k;
        }

    DrawRectangleRec(r, col::overlay);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    if (CheckCollisionPointRec(mouse, r)) m_mouseUsed = true;
    titleBar({x + 1, y + 1, w - 2, 24}, "PRINT CHECK");
    if (closeButton({x + w - 24, y + 3, 20, 20})) { openPrintCheck(false); return; }

    // What the printer can do. Kept in the settings.
    bool changed = false;
    auto field = [&](int id, float fx, float fy, float fw, float& v, float lo, float hi) {
        float now = v;
        if (numberField(id, {fx, fy, fw, 24}, now)) { v = std::clamp(now, lo, hi); changed = true; }
    };
    const float y1 = y + 31, y2 = y1 + 28;  // (the two rows of settings)
    text("Printer (X, Y, Z)", x + pad, y1 + 5, 13, col::subtle);
    field(BedX, x + 132, y1, 58, m_bed.x, 10, 5000);
    field(BedY, x + 194, y1, 58, m_bed.y, 10, 5000);
    field(BedZ, x + 256, y1, 58, m_bed.z, 10, 5000);
    text("mm", x + 319, y1 + 5, 13, col::subtle);
    text("Thinnest wall", x + pad, y2 + 5, 13, col::subtle);
    field(Thinnest, x + 132, y2, 58, m_printWall, 0.05f, 10);
    text("mm", x + 195, y2 + 5, 13, col::subtle);
    text("Leans at most", x + 236, y2 + 5, 13, col::subtle);
    field(Lean, x + 330, y2, 50, m_overhangAngle, 0, 89);
    text("\xC2\xB0", x + 385, y2 + 5, 13, col::subtle);
    if (CheckCollisionPointRec(mouse, {x + 236, y2, 160, 24})) setTip(CheckTips + 1, {x + 330, y2, 50, 24}, "How far a face may lean out", "Measured from upright. Most printers manage 45\xC2\xB0 without support.");
    if (changed) { saveSettings(); m_printFor = -1; }

    const Rectangle list = {x + 1, y + head, w - 2, listH};
    DrawLine((int)x + 1, (int)list.y - 1, (int)(x + w) - 1, (int)list.y - 1, col::ribbonLine);
    if (m_printIssues.empty()) {
        icon(Icon::Check, {x + pad, list.y + 12, 20, 20}, col::ok);
        text(m_build.empty ? "There is no part yet." : "Nothing in the way: this should print without support.", x + pad + 28, list.y + 15, 14, col::text);
        return;
    }
    const float over = std::max(0.0f, all - listH);
    if (CheckCollisionPointRec(mouse, list)) m_printScroll -= GetMouseWheelMove() * 40;
    m_printScroll = std::clamp(m_printScroll, 0.0f, over);
    int fix = -1, show = -1;
    clipPanel(list);
    const Vector2 in = GetMousePosition();  // (outside the list it is nowhere)
    float ry = list.y - m_printScroll;
    for (size_t k = 0; k < rows.size(); k++) {
        const print::Issue& i = m_printIssues[k];
        const Rectangle row = {list.x, ry, list.width, rows[k].h};
        ry += rows[k].h;
        if (row.y > list.y + list.height || row.y + row.height < list.y) continue;
        const bool on = (int)k == m_printPick, hover = CheckCollisionPointRec(in, row);
        if (on || hover) DrawRectangleRec(row, on ? col::accentSoft : col::hover);
        DrawCircleV({x + pad + 9, row.y + 17}, 9, fresh ? troubleColor(i.kind) : col::faint);
        textCentered(std::to_string(k + 1), {x + pad - 3, row.y + 9, 24, 16}, 12, WHITE, Weight::Bold);
        const Color ink = !fresh ? col::faint : on ? col::onAccent : col::text, soft = !fresh ? col::faint : on ? col::onAccent : col::subtle;
        float ty = row.y + 7;
        for (const std::string& l : rows[k].what) { text(l, x + pad + 26, ty, 14, ink); ty += 17; }
        for (const std::string& l : rows[k].advice) { text(l, x + pad + 26, ty + 1, 12, soft); ty += 15; }
        if (k + 1 < rows.size()) DrawLine((int)row.x + 8, (int)(row.y + row.height) - 1, (int)(row.x + row.width) - 8, (int)(row.y + row.height) - 1, Fade(col::border, 0.5f));
        const Rectangle b = {x + w - pad - buttonW, row.y + (row.height - 26) / 2, buttonW, 26};
        const bool onButton = i.fix != print::Fix::None && CheckCollisionPointRec(in, b);
        if (i.fix != print::Fix::None && button(b, fixName(i.fix), false, fresh)) fix = (int)k;
        if (hover && !onButton && click && fresh) show = (int)k;
    }
    unclipPanel();
    if (over > 0) {
        const float bar = std::max(20.0f, listH * listH / all);
        DrawRectangleRec({x + w - 5, list.y + (listH - bar) * m_printScroll / over, 3, bar}, col::faint);
    }
    if (show >= 0) showPrintIssue(show);
    if (fix >= 0) later([this, fix] { fixPrintIssue(fix); });
}

// ---------------------------------------------------------------------------
// Room between two parts
// ---------------------------------------------------------------------------
void App::startFitGap(int in, int part) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    needWholePart();
    if (m_build.bodyIds.size() < 2) { message("Needs two bodies: one that goes into the other"); return; }
    if (!in || !part) {
        std::vector<int> two(m_selBodies.begin(), m_selBodies.end());
        if (two.size() != 2) two = {m_build.bodyIds.front(), m_build.bodyIds.back()};
        std::map<int, double> size;
        for (const BodyStats& s : stats()) size[s.body] = s.volume;
        if (size[two[0]] < size[two[1]]) std::swap(two[0], two[1]);  // the small one goes into the big one
        in = two[0];
        part = two[1];
    }
    enterModel();
    beginChange();
    Feature f;
    f.id        = m_doc.nextId++;
    f.type      = FeatureType::FitGap;
    f.name      = m_doc.newName(f.type);
    f.body      = in;
    f.sourceId  = part;
    f.clearance = m_fitRoom;
    addFeature(f);
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
}

// Usual rooms, and the one that suits this printer
void App::panelRoom(int id, const char* label, Feature& f) {
    static const float rooms[] = {0.1f, 0.2f, 0.3f, 0.5f};
    int now = 4;
    for (int k = 0; k < 4; k++) if (std::fabs(f.clearance - rooms[k]) < 1e-4f && !f.exprs.count("clearance")) now = k;
    const int pick = panelDrop("Fit", {"Press fit", "Snug", "Slides", "Loose", "Own number"}, now);
    if (pick != now && pick < 4) { f.clearance = rooms[pick]; f.exprs.erase("clearance"); m_dirty = true; rebuild(); }
    panelNumber(id, label, f.clearance);
}

bool App::drawFitGapDialog(Feature* f) {
    panelBody(*f, "Cut room in", f->body, false, false);
    panelBody(*f, "For this part", f->sourceId, false, false);
    if (panelButton("Swap them")) { std::swap(f->body, f->sourceId); m_dirty = true; rebuild(); }
    panelRoom(FitRoom, "Room all round (mm)", *f);
    panelText("Printed parts come out a little fat, so two that are drawn the same size don't go together. Print the fit test (MAKE tab) once to see which room your printer needs.", col::subtle);
    const int idx = m_doc.indexOf(f->id);
    if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty()) panelText(m_build.errors[idx].c_str(), problemColor(idx));
    m_panelY += 8;
    if (panelButton("OK", cantFinish())) { m_fitRoom = std::clamp(f->clearance, 0.01f, 5.0f); saveSettings(); finishFeature(true); return true; }
    if (panelButton("Cancel")) { finishFeature(false); return true; }
    return false;
}

// ---------------------------------------------------------------------------
// Cut in two, with pegs
// ---------------------------------------------------------------------------
void App::startPegCut(int body) {
    if (m_build.empty) { message("Make a solid first, then cut it in two"); return; }
    if (body) { dropPicks(); m_selBodies = {body}; m_selectedFeature = -1; }
    else body = workBody();
    startSplitScale(FeatureType::Split);
    Feature* f = m_doc.find(m_featureId);
    if (!f || f->type != FeatureType::Split) return;
    f->pegKind   = 1;
    f->pegBody   = std::max(m_doc.maxBody(f->id), f->sourceId) + 1;
    f->clearance = std::min(m_fitRoom, 0.3f);
    if (f->conId < 0)
        for (const BodyStats& s : stats()) {
            if (s.body != f->body) continue;
            // across its longest side, or the one that is too long for the printer
            const Vector3 size = Vector3Subtract(s.hi, s.lo), bed = {m_bed.x, m_bed.z, m_bed.y};
            const float over[3] = {size.x / bed.x, size.y / bed.y, size.z / bed.z}, is[3] = {size.x, size.y, size.z};
            int axis = 0;
            for (int k = 1; k < 3; k++) if (std::max(over[0], std::max(over[1], over[2])) > 1 ? over[k] > over[axis] + 1e-4f : is[k] > is[axis] + 1e-3f) axis = k;
            setUserAxis(*f, swapUpAxis(axis));
            const float lo[3] = {s.lo.x, s.lo.y, s.lo.z}, hi[3] = {s.hi.x, s.hi.y, s.hi.z};
            f->distance = std::round((lo[axis] + hi[axis]) * 50) / 100;
            break;
        }
    // the widest pegs there is room for
    for (float d : {8.0f, 6.0f, 5.0f, 4.0f, 3.0f, 2.0f}) {
        f = m_doc.find(m_featureId);
        f->pegD = d;
        f->pegDeep = d >= 5 ? 1.5f * d : 2 * d;
        rebuild();
        const int at = m_doc.indexOf(m_featureId);
        if (at < 0 || at >= (int)m_build.errors.size() || m_build.errors[at].empty()) break;
    }
    if (const int at = m_doc.indexOf(m_featureId); at >= 0 && at < (int)m_build.errors.size() && !m_build.errors[at].empty() && !m_build.warning(at, m_featureId)) {
        f = m_doc.find(m_featureId);  // none at all: start from an ordinary size, the dialog says what is wrong
        f->pegD = 5;
        f->pegDeep = 8;
        rebuild();
    }
    focusMainField(*m_doc.find(m_featureId));
}

void App::panelPegs(Feature* f) {
    if (f->combineOp != 0 || f->splitBy == 2) return;  // (pegs need a flat cut)
    const Rectangle row = {m_panelX, m_panelY, m_panelW, 24};
    const int kind = panelDrop("Pegs", {"None", "Loose", "Fixed to one half", "Holes only"}, f->pegKind);
    if (CheckCollisionPointRec(GetMousePosition(), row))
        setTip(PegTip, row, "Pegs that line the halves up", "Loose: they become a body of their own, with a flat side to print on.\nFixed: they sit on the other half.\nHoles only: for a dowel, or a piece of filament.");
    if (kind != f->pegKind) {
        if (!f->pegKind) f->clearance = std::min(m_fitRoom, 0.3f);
        if (kind == 1 && (f->pegBody < 1 || f->pegBody == f->sourceId || f->pegBody == f->body)) f->pegBody = std::max({m_doc.maxBody(f->id), f->sourceId, f->body}) + 1;
        f->pegKind = kind;
        if (kind == 3 && f->pegD == 5) f->pegD = 1.75f;
        else if (kind != 3 && f->pegD < 2) f->pegD = 5;
        m_dirty = true;
        rebuild();
    }
    if (!f->pegKind) return;
    static const int counts[] = {1, 2, 3, 4, 6, 8};
    int now = 0;
    for (int k = 0; k < 6; k++) if (counts[k] <= f->pegCount) now = k;
    if (const int pick = panelDrop("How many", {"1", "2", "3", "4", "6", "8"}, now); pick != now) { f->pegCount = counts[pick]; m_dirty = true; rebuild(); }
    panelNumber(PegWide, f->pegKind == 3 ? "Dowel width (mm)" : "Peg width (mm)", f->pegD);
    panelNumber(PegDeep, "Into each half (mm)", f->pegDeep);
    panelNumber(PegRoom, "Room round them (mm)", f->clearance);
}

// ---------------------------------------------------------------------------
// Holes that are printed
// ---------------------------------------------------------------------------
int App::holePrintRows(const Feature& f) const {
    const Feature* sk = m_doc.find(f.sketchId);
    if (!sk) return 0;
    const bool side = std::fabs(sk->plane.n.y) < 0.866f, under = (f.holeFlip ? -sk->plane.n.y : sk->plane.n.y) < -0.866f;
    return (side && !holeThreaded(f) && f.holeType != 2 ? 1 : 0) + (under && (f.holeType == 1 || f.holeType == 3) ? 2 : 0);
}

void App::panelHolePrint(Feature* f) {
    const int rows = holePrintRows(*f);
    if (rows & 1) {
        const int roof = panelIcons("Roof", RoofTips, {Icon::RoofRound, Icon::RoofTear, Icon::RoofFlat},
                                    {{"Round", "An ordinary round hole."}, {"Teardrop", "This hole lies on its side, and the top of a round one sags when\nit is printed. A point at 45\xC2\xB0 prints without support."}, {"Flat top", "Like the teardrop, with its point cut off level with the hole."}}, f->holeRoof);
        if (roof != f->holeRoof) { f->holeRoof = roof; m_dirty = true; rebuild(); }
    }
    if (rows & 2) {
        bool on = f->holeSkin > 0;
        const Rectangle row = {m_panelX, m_panelY, m_panelW, 24};
        if (panelCheck("Layer to print on", on)) { f->holeSkin = on ? 0.2f : 0; f->exprs.erase("holeSkin"); m_dirty = true; rebuild(); }
        if (CheckCollisionPointRec(GetMousePosition(), row))
            setTip(SkinTip, row, "A 0.2 mm layer across the hole", "This side lies on the print bed, so the narrow hole would start in the air.\nPush the screw through the layer after printing.");
    }
}
