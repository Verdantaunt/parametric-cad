// Stress study (SIMULATE tab > Stress): pick faces that are held and faces that forces, pressure or
// twists work on, choose a material, and the part is coloured by how hard the material works (von
// Mises stress), with the safety factor: how many times stronger the part is than it needs to be.
// The setup lives in the design (Document::stress). The maths is in Stress.cpp, faces, words and the
// report in StressStudy.cpp; this file is the panel, the face picking and the drawing.

#include "App.h"
#include "FileDialog.h"
#include "Library.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <thread>

using namespace ui;

namespace {
const Color kFixedTint = {60, 120, 235, 150};
const Color kSlideTint = {40, 185, 200, 150};
const Color kLoadTint  = {236, 140, 40, 160};
const Color kForce     = {236, 120, 30, 255};
constexpr int kMostHolds = 6, kMostLoads = 8;  // one number field per load: ids 971-978

void txt(const std::string& s, float x, float y, int size, Color c, Weight w = Weight::Regular) {
    ui::text(s, x, y + 1, size >= 16 ? size - 3 : size - 1, c, w);
}
std::string num(float v, int digits) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.*f", digits, v);
    return b;
}
Color verdictColor(float safety) {
    return safety >= 2 ? Color{60, 180, 90, 255} : safety >= 1 ? Color{236, 140, 40, 255} : Color{225, 60, 50, 255};
}
bool has(const std::vector<int>& list, int v) { return std::find(list.begin(), list.end(), v) != list.end(); }

void tintTris(const std::vector<Triangle3>& tris, const std::vector<int>& list, Color c, float up) {
    for (int k : list) {
        if (k < 0 || k >= (int)tris.size()) continue;
        const Triangle3& t = tris[k];
        auto lift = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(t.normal, up)); };
        DrawTriangle3D(lift(t.a), lift(t.b), lift(t.c), c);
    }
}
void arrow(Vector3 tail, Vector3 tip, float thick) {
    Vector3 neck = Vector3Lerp(tail, tip, 0.72f);
    DrawCylinderEx(tail, neck, thick, thick, 8, kForce);
    DrawCylinderEx(neck, tip, thick * 3.1f, 0.0f, 12, kForce);
}
}  // namespace

struct App::StressJob {
    std::atomic<float> progress{0};
    std::atomic<bool>  cancel{false}, done{false};
    fea::Result        result;
    std::vector<Triangle3> tris;
    std::string        key;
    std::vector<float> amounts;
};

// ---------------------------------------------------------------------------
// Faces
// ---------------------------------------------------------------------------
static bool bodyRange(const BuildResult& b, int body, size_t& first, size_t& end) {
    for (size_t i = 0; i < b.bodyIds.size() && i < b.bodyTris.size(); i++)
        if (b.bodyIds[i] == body) { first = b.bodyTris[i].first; end = b.bodyTris[i].second; return true; }
    return false;
}
bool App::stressBody(size_t& first, size_t& end) const { return bodyRange(m_build, m_doc.stress.body, first, end); }

// Looks the picked faces up on the part as it is now (only when the part or the faces changed). The
// saved points move along with their faces, so the next change starts from where they are.
void App::stressFindFaces() {
    auto keyNow = [&] {
        std::string key = std::to_string(m_buildCount) + "/" + std::to_string(m_doc.stress.body);
        auto add = [&](const std::vector<StressFace>& faces) {
            char b[96];
            for (const StressFace& f : faces) {
                std::snprintf(b, sizeof b, ";%.4f,%.4f,%.4f,%.3f,%.3f,%.3f", f.p.x, f.p.y, f.p.z, f.n.x, f.n.y, f.n.z);
                key += b;
            }
            key += "|";
        };
        for (const StressHold& h : m_doc.stress.holds) add(h.faces);
        key += "#";
        for (const StressLoad& l : m_doc.stress.loads) add(l.faces);
        return key;
    };
    if (keyNow() == m_stressFoundKey) return;
    size_t first = 0, end = 0;
    if (!stressBody(first, end)) first = end = 0;
    m_stressFound = study::findFaces(m_build.tris, first, end, m_doc.stress);
    m_stressFoundKey = keyNow();
}

void App::openStress(bool open) {
    if (open) needWholePart();
    m_stressOpen = open;
    m_stressPick = 0;
    m_stressHover = -1;
    m_stressScroll = 0;
    if (m_stressJob) { m_stressJob->cancel = true; m_stressJob.reset(); }
    if (!open) return;
    m_stressKey.clear();
    if (m_studyOpen) openMotionStudy(false);  // both panels sit in the same place
    m_designTab = 2;
    if (m_doc.stress.holds.empty()) stressPick(1, 0);  // ready to click the first face
}

void App::stressPick(int which, int item, int kind) {
    m_stressPick = which;
    m_stressItem = item;
    m_stressNewKind = kind;
    m_stressHover = -1;
}

void App::stressClick() {
    if (m_stressHover < 0 || m_stressHover >= (int)m_build.tris.size()) return;
    const int tri = m_stressHover, body = bodyOfTri(m_build, tri);
    stressFindFaces();
    StressStudy next = m_doc.stress;
    study::Found found = m_stressFound;
    if (body != next.body) {
        if (!next.holds.empty() || !next.loads.empty()) message("A stress study looks at one body: started over on this one (Ctrl+Z brings the old one back)");
        next.holds.clear();
        next.loads.clear();
        found = {};
        m_stressItem = 0;
        next.body = body;
    }
    const bool hold = m_stressPick == 1;
    int item = m_stressItem;
    const Triangle3& t = m_build.tris[tri];
    const StressFace face = {Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), 1.0f / 3), t.normal};

    // takes the clicked face out of one item; true if it was there
    auto takeOut = [&](std::vector<StressFace>& faces, std::vector<std::vector<int>>& tris) {
        for (size_t i = 0; i < faces.size(); i++)
            if (has(tris[i], tri)) { faces.erase(faces.begin() + i); tris.erase(tris.begin() + i); return true; }
        return false;
    };
    // ... out of every item of a list but `keep`; items with nothing left go
    auto takeOutAll = [&](auto& items, auto& tris, int& keep) {
        for (int i = (int)items.size() - 1; i >= 0; i--) {
            if (i == keep) continue;
            if (takeOut(items[i].faces, tris[i]) && items[i].faces.empty()) {
                items.erase(items.begin() + i);
                tris.erase(tris.begin() + i);
                if (keep > i) keep--;
            }
        }
    };
    auto add = [&](auto& items, auto& tris, auto fresh) {
        bool isNew = item >= (int)items.size();
        if (isNew) { items.push_back(fresh); tris.push_back({}); item = (int)items.size() - 1; }
        else if (takeOut(items[item].faces, tris[item])) {  // clicked again: not this face after all
            if (items[item].faces.empty()) { items.erase(items.begin() + item); m_stressPick = 0; }
            return false;
        }
        for (int i = (int)items[item].faces.size() - 1; i >= 0; i--)  // the new face replaces lost ones
            if (tris[item][i].empty()) items[item].faces.erase(items[item].faces.begin() + i);
        items[item].faces.push_back(face);
        return isNew;
    };
    int none = -1;
    bool isNew;
    if (hold) {
        takeOutAll(next.loads, found.loads, none);  // a face that is held can't be pushed
        takeOutAll(next.holds, found.holds, item);
        isNew = add(next.holds, found.holds, StressHold{});
    } else {
        takeOutAll(next.holds, found.holds, none);
        StressLoad fresh;
        fresh.kind = m_stressNewKind;
        fresh.amount = study::startAmount(m_stressNewKind);
        isNew = add(next.loads, found.loads, fresh);
    }
    beginChange();
    m_doc.stress = next;
    m_stressItem = item;
    if (!isNew) return;  // more faces for the same item: keep picking until Done
    if (next.holds.empty()) stressPick(1, 0);
    else if (next.loads.empty()) stressPick(2, 0, 0);  // after the first held face, carry on with a force
    else m_stressPick = 0;
}

// ---------------------------------------------------------------------------
// Solving (in the background, so the window keeps drawing)
// ---------------------------------------------------------------------------
void App::runStress(bool wait) {
    if (m_stressJob) { m_stressJob->cancel = true; m_stressJob.reset(); }
    m_stressNote.clear();
    size_t first, end;
    if (!stressBody(first, end)) return;
    fea::Setup s = study::makeSetup(m_doc.stress, m_stressFound, m_build.tris, first, end);
    auto job = std::make_shared<StressJob>();
    job->tris = s.tris;
    job->key = m_stressKey;
    job->amounts = study::amounts(m_doc.stress);
    m_stressJob = job;
    std::thread th([job, s = std::move(s)] {
        job->result = fea::solve(s, &job->progress, &job->cancel);
        job->done = true;
    });
    if (wait) th.join();
    else th.detach();  // the job is shared: it may finish after the panel (or the app) let go of it
}

void App::stressAuto() {
    // the two ends of the first body along its longest side: held at one end, pushed down at the other
    m_stressAutoPending = false;
    m_stressOpen = true;
    m_stressPick = 0;
    m_designTab = 2;
    if (m_build.empty || m_build.bodyIds.empty() || m_doc.stress.used()) return;  // a saved study is used as it is
    StressStudy& st = m_doc.stress;
    st.body = m_build.bodyIds[0];
    size_t first, end;
    stressBody(first, end);
    Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = Vector3Negate(lo);
    for (size_t k = first; k < end; k++)
        for (Vector3 p : {m_build.tris[k].a, m_build.tris[k].b, m_build.tris[k].c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
    Vector3 size = Vector3Subtract(hi, lo);
    int axis = size.x >= size.z ? 0 : 2;
    auto comp = [&](Vector3 v) { return axis == 0 ? v.x : v.z; };
    int minT = -1, maxT = -1;
    float minV = 1e30f, maxV = -1e30f;
    for (size_t k = first; k < end; k++) {
        const Triangle3& t = m_build.tris[k];
        float c = comp(Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), 1.0f / 3));
        if (comp(t.normal) < -0.99f && c < minV) { minV = c; minT = (int)k; }
        if (comp(t.normal) > 0.99f && c > maxV) { maxV = c; maxT = (int)k; }
    }
    if (minT < 0 || maxT < 0) { m_stressNote = "--stress: no flat end faces found"; return; }
    auto face = [&](int k) { const Triangle3& t = m_build.tris[k]; return StressFace{Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), 1.0f / 3), t.normal}; };
    st.holds = {StressHold{0, {face(minT)}}};
    st.loads = {StressLoad{0, {face(maxT)}, 100, 2}};
}

// ---------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------
void App::drawStressPanel() {
    if (!m_stressOpen) return;
    if (m_studyOpen) { openStress(false); return; }  // the motion study took the spot
    bool wait = false;  // --stress: solve right away (screenshots)
    if (m_stressAutoPending && !m_build.empty) { stressAuto(); wait = true; }

    StressStudy& st = m_doc.stress;
    stressFindFaces();
    if (m_stressPick && m_stressItem > (int)(m_stressPick == 1 ? st.holds.size() : st.loads.size())) m_stressPick = 0;  // undone meanwhile
    size_t first, end;
    const bool there = stressBody(first, end);
    const bool picked = !st.holds.empty() && (!st.loads.empty() || st.weight);
    const bool ready = picked && there && !m_stressFound.lost;

    // anything that changes the answer (apart from the sizes of the loads) starts a new solve
    std::string key;
    if (ready) {
        key = m_stressFoundKey + "/" + std::to_string(st.material) + "/" + std::to_string(st.detail) + (st.weight ? "w" : "");
        for (const StressHold& h : st.holds) key += "h" + std::to_string(h.kind);
        for (const StressLoad& l : st.loads) key += "l" + std::to_string(l.kind) + (l.kind == 0 ? "d" + std::to_string(l.dir) : "");
    }
    if (key != m_stressKey) {
        m_stressKey = key;
        if (ready) runStress(wait);
        else {
            if (m_stressJob) { m_stressJob->cancel = true; m_stressJob.reset(); }
            m_stressNote.clear();
        }
    }
    // a finished solve comes in
    if (m_stressJob && m_stressJob->done) {
        if (m_stressJob->result.ok) {
            m_stressResult = std::move(m_stressJob->result);
            m_stressTris = std::move(m_stressJob->tris);
            m_stressResultKey = m_stressJob->key;
            m_stressAmounts = m_stressJob->amounts;
        } else {
            m_stressNote = m_stressJob->result.error;
        }
        m_stressJob.reset();
    }
    const bool solved = stressSolved();
    if (solved) {  // other load sizes: the answer is the same loads added up again
        std::vector<float> now = study::amounts(st);
        if (now != m_stressAmounts) { fea::combine(m_stressResult, now); m_stressAmounts = now; }
    }
    const fea::Result& R = m_stressResult;

    // face under the mouse while picking
    int hover = -1;
    if (m_stressPick && m_mode == Mode::Model && mouseInViewport()) {
        Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
        float best = 1e30f;
        for (size_t b = 0; b < m_build.bodyIds.size() && b < m_build.bodyTris.size(); b++) {
            if (m_hiddenBodies.count(m_build.bodyIds[b])) continue;
            for (size_t k = m_build.bodyTris[b].first; k < m_build.bodyTris[b].second; k++) {
                const Triangle3& t = m_build.tris[k];
                RayCollision c = GetRayCollisionTriangle(ray, t.a, t.b, t.c);
                if (!c.hit) c = GetRayCollisionTriangle(ray, t.a, t.c, t.b);
                if (c.hit && c.distance < best) { best = c.distance; hover = (int)k; }
            }
        }
    }
    if (hover != m_stressHover) {
        m_stressHover = hover;
        size_t f, e;
        if (hover < 0) m_stressHoverFace.clear();
        else if (!has(m_stressHoverFace, hover) && bodyRange(m_build, bodyOfTri(m_build, hover), f, e))
            m_stressHoverFace = fea::smoothFace(m_build.tris, f, e, hover);
    }

    // ---- layout ----
    const float w = 400, rowH = 28;
    const Rectangle cube = cubeRect();
    const float x = floatRight() - w, y = cube.y + cube.height + 10;
    const float rest = 38 + 30 + 30 + 34 + 30 + (solved ? 154 : 0);  // all but the rows of the lists
    const int rows = (int)std::max<size_t>(1, st.holds.size()) + (int)std::max<size_t>(1, st.loads.size());
    const float room = ui::screenH() - kStatusH - 8 - y;
    const int fit = std::clamp((int)((room - rest - (rows * rowH > room - rest ? 18 : 0)) / rowH), 2, rows);
    const Rectangle r = {x, y, w, rest + fit * rowH + (fit < rows ? 18 : 0)};
    m_stressRect = r;
    DrawRectangleRec(r, col::overlay);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    const Vector2 mp = GetMousePosition();
    if (CheckCollisionPointRec(mp, r)) {
        m_mouseUsed = true;
        float wheel = GetMouseWheelMove();
        if (wheel != 0) m_stressScroll -= wheel > 0 ? 1 : -1;
    }
    m_stressScroll = std::clamp(m_stressScroll, 0, rows - fit);
    const bool edit = m_mode == Mode::Model && !m_build.empty;  // not while a feature's own dialog is open
    auto tip = [&](int id, Rectangle a, const char* title, const char* body) {
        if (CheckCollisionPointRec(mp, a)) setTip(id, a, title, body);
    };

    txt("Stress study", x + 8, y + 9, 16, col::text, Weight::Bold);
    if (button({x + w - 28, y + 6, 20, 24}, "x", false, true)) { openStress(false); return; }
    Rectangle rep = {x + w - 110, y + 6, 76, 24};
    if (button(rep, "Report...", false, solved)) exportStressReport();
    tip(1900, rep, "Stress report", "One page as PDF: what is held and what pushes,\nthe safety factor, the weakest spots and pictures.");

    const float lx = x + 10;
    float ly = y + 38;
    // Changes wait until the rows are drawn: they may take a row away
    StressStudy next = st;
    bool changed = false;
    int at = 0;  // row number, for scrolling
    auto visible = [&] { int n = at++; return n >= m_stressScroll && n < m_stressScroll + fit; };

    // one row: colour, name, faces button, what is special, x
    auto itemRow = [&](int which, int i, const std::string& name, size_t faces, bool lost, Color tint) {
        const bool picking = m_stressPick == which && m_stressItem == i;
        if (picking) DrawRectangleRec({x + 1, ly - 2, w - 2, rowH}, Fade(col::accent, 0.18f));
        DrawRectangle((int)lx, (int)ly + 7, 10, 10, Color{tint.r, tint.g, tint.b, 255});
        txt(name, lx + 16, ly + 3, 15, lost ? col::error : col::text);
        std::string label = picking ? (faces ? "Done" : "Click...") : lost ? "Lost" : std::to_string(faces) + (faces == 1 ? " face" : " faces");
        Rectangle b = {lx + 92, ly, 62, 24};
        if (button(b, label.c_str(), picking, edit)) { if (picking) m_stressPick = 0; else stressPick(which, i); }
        tip(1901, b, lost ? "This face is gone" : "Faces", lost ? "The part changed and the face could not be found again.\nClick here, then click the face to use instead."
                                                               : "Click here, then click faces in the view to add them\nor take them away.");
    };
    auto removeButton = [&] { return button({x + w - 28, ly, 20, 24}, "x", false, edit); };
    auto header = [&](const char* name) { txt(name, lx, ly + 4, 14, col::subtle, Weight::Bold); };
    auto empty = [&](int which, const char* text) {
        if (!visible()) return;
        const bool picking = m_stressPick == which;
        if (picking) DrawRectangleRec({x + 1, ly - 2, w - 2, rowH}, Fade(col::accent, 0.18f));
        txt(text, lx + 16, ly + 3, 14, picking ? col::text : col::subtle);
        ly += rowH;
    };

    header("HELD");
    Rectangle plus = {x + w - 70, ly, 62, 24};
    if (button(plus, "+ Held", m_stressPick == 1 && m_stressItem == (int)st.holds.size(), edit && (int)st.holds.size() < kMostHolds)) stressPick(1, (int)st.holds.size());
    tip(1902, plus, "Held face", "Click a face that is bolted, glued or clamped.");
    ly += 30;
    if (st.holds.empty()) empty(1, m_stressPick == 1 ? "Click a face that is bolted or glued down" : "Nothing is held yet");
    for (int i = 0; i < (int)st.holds.size(); i++) {
        if (!visible()) continue;
        const StressHold& hd = st.holds[i];
        bool lost = false;
        for (const auto& f : m_stressFound.holds[i]) lost |= f.empty();
        itemRow(1, i, study::holdName(st, i), hd.faces.size(), lost, hd.kind ? kSlideTint : kFixedTint);
        for (int k = 0; k < 2; k++) {
            Rectangle b = {lx + 160 + k * 60.0f, ly, 58, 24};
            if (button(b, k ? "Slides" : "Fixed", hd.kind == k, edit) && hd.kind != k) { next.holds[i].kind = k; changed = true; }
            tip(1903 + k, b, k ? "Slides" : "Fixed", k ? "Held square to the face, free to slide along it.\nOn a round hole: a pin or bearing, free to turn."
                                                      : "Can't move at all: bolted, glued or clamped.");
        }
        if (removeButton()) { next.holds.erase(next.holds.begin() + i); changed = true; }
        ly += rowH;
    }

    header("LOADS");
    float bx = x + w - 8;
    const bool loadRoom = edit && (int)st.loads.size() < kMostLoads;
    Rectangle wb = {bx -= 62, ly, 62, 24};
    if (button(wb, "Weight", st.weight, edit)) { next.weight = !st.weight; changed = true; }
    tip(1905, wb, "Own weight", "The part's own weight pulls it down too. On / off.");
    static const char* plusName[] = {"+ Force", "+ Pressure", "+ Twist"};
    static const char* plusTip[] = {"Newtons spread over a face, in any direction.\n10 N is about the weight of 1 kg.",
                                    "The same push on every bit of the face, square to it.\n1 MPa = 10 bar = 1 N on every square mm.",
                                    "Turns a round or flat face about its middle,\nlike a key on a nut."};
    for (int k = 2; k >= 0; k--) {
        float bw = k == 1 ? 78.0f : 60.0f;
        Rectangle b = {bx -= bw + 4, ly, bw, 24};
        if (button(b, plusName[k], m_stressPick == 2 && m_stressItem == (int)st.loads.size() && m_stressNewKind == k, loadRoom)) stressPick(2, (int)st.loads.size(), k);
        tip(1906 + k, b, plusName[k] + 2, plusTip[k]);
    }
    ly += 30;
    if (st.loads.empty()) empty(2, m_stressPick == 2 ? "Click the face it works on" : st.weight ? "Only its own weight" : "Nothing pushes yet");
    for (int i = 0; i < (int)st.loads.size(); i++) {
        if (!visible()) continue;
        const StressLoad& ld = st.loads[i];
        bool lost = false;
        for (const auto& f : m_stressFound.loads[i]) lost |= f.empty();
        itemRow(2, i, study::loadName(st, i), ld.faces.size(), lost, kLoadTint);
        Rectangle nf = {lx + 160, ly, 66, 24};
        if (edit) {
            float v = ld.amount;
            if (numberField(971 + i, nf, v)) {
                if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                m_dirty = true;
                st.loads[i].amount = next.loads[i].amount = std::clamp(v, 0.0f, 1e7f);
            }
            m_hasPendingExpr = false;  // a formula is worked out once and kept as a number
            if (ld.kind == 0) tip(1909, nf, "Newtons", "10 N is about the weight of 1 kg.");
        } else {
            txt(study::num3(ld.amount), nf.x + 7, ly + 4, 15, col::text);
        }
        txt(study::unitName(ld.kind), lx + 230, ly + 4, 14, col::subtle);
        Rectangle db = {x + w - 114, ly, 82, 24};
        if (button(db, study::dirName(ld.kind, ld.dir), false, edit)) { next.loads[i].dir = (ld.dir + 1) % study::dirCount(ld.kind); changed = true; }
        tip(1910, db, "Direction", ld.kind == 0 ? "Click for the next one: into the face, out of it,\ndown, up, or along X or Z."
                                 : ld.kind == 1 ? "Click to switch: pressing in or sucking out." : "Click to switch. Seen from outside the face.");
        if (removeButton()) { next.loads.erase(next.loads.begin() + i); changed = true; }
        ly += rowH;
    }
    if (fit < rows) {
        txt("Scroll for more (" + std::to_string(rows) + " rows)", lx, ly - 2, 13, col::subtle);
        ly += 18;
    }

    // material and detail
    ly += 2;
    txt("Material", lx, ly + 3, 15, col::text);
    for (int m = 0; m < (int)fea::materials().size(); m++)
        if (button({lx + 66 + m * 52, ly, 50, 24}, fea::materials()[m].name, st.material == m, edit) && st.material != m) { next.material = m; changed = true; }
    static const char* detail[] = {"Coarse", "Normal", "Fine"};
    Rectangle dr = {x + w - 90, ly, 82, 24};
    if (button(dr, detail[st.detail], false, edit)) { next.detail = (st.detail + 1) % 3; changed = true; }
    tip(1911, dr, "Detail", "Smaller cubes are more exact but slower.\nClick for the next one: coarse, normal, fine.");
    ly += 32;

    if (changed) {
        if (next.holds.size() < st.holds.size() || next.loads.size() < st.loads.size()) { m_stressPick = 0; m_focusField = -1; }
        beginChange();
        m_doc.stress = next;
        return;  // the rest of the panel follows at the next frame
    }

    // status line: what to do now, how far it is, or which view
    if (m_stressPick) {
        txt(m_stressPick == 1 ? "Click the faces that are held.  Esc: done" : "Click the faces it works on.  Esc: done", lx, ly + 4, 14, col::text);
    } else if (m_stressJob) {
        float pr = std::clamp(m_stressJob->progress.load(), 0.0f, 1.0f);
        DrawRectangleRec({lx, ly + 2, w - 90, 8}, col::border);
        DrawRectangleRec({lx, ly + 2, (w - 90) * pr, 8}, col::accent);
        txt("Working it out... " + std::to_string((int)(pr * 100)) + "%", lx, ly + 11, 13, col::subtle);
        if (button({x + w - 68, ly, 60, 24}, "Stop")) { m_stressJob->cancel = true; m_stressJob.reset(); m_stressNote = "Stopped. Change something to start again."; }
    } else if (picked && !there) {
        txt("The body it was set up on isn't there now. Click a face to start over.", lx, ly + 4, 13, col::error);
    } else if (m_stressFound.lost) {
        txt(m_stressFound.firstLost + " lost its face when the part changed: pick it again.", lx, ly + 4, 13, col::error);
    } else if (!picked) {
        txt(st.holds.empty() ? "Add a face that is held." : "Add a load: force, pressure, twist or weight.", lx, ly + 4, 14, col::subtle);
    } else if (!m_stressNote.empty()) {
        txt(m_stressNote, lx, ly + 4, 13, col::error);
    } else if (solved) {
        static const char* views[] = {"Setup", "Stress", "Safety"};
        static const char* viewTip[] = {"What is held (blue) and what pushes (orange).", "Blue: relaxed. Red: the highest stress in the part.",
                                        "Red: breaks. Yellow: 2 times stronger than needed.\nGreen and blue: plenty."};
        for (int k = 0; k < 3; k++) {
            Rectangle b = {lx + k * 66, ly, 64, 24};
            if (button(b, views[k], m_stressView == k)) m_stressView = k;
            tip(1912 + k, b, views[k], viewTip[k]);
        }
        Rectangle b = {lx + 206, ly, 96, 24};
        if (button(b, "Bent shape", m_stressDeform, m_stressView > 0)) m_stressDeform = !m_stressDeform;
        tip(1915, b, "Bent shape", "How the part bends, exaggerated so you can see it.");
        if (m_stressDeform && m_stressView > 0) txt(study::num3(stressBend()) + "x", lx + 308, ly + 4, 14, col::subtle);
    }
    ly += 32;

    if (solved) {
        const fea::Material& mat = fea::materials()[std::clamp(st.material, 0, (int)fea::materials().size() - 1)];
        const float cx = x + 116;
        DrawLine((int)x + 1, (int)ly - 2, (int)(x + w - 1), (int)ly - 2, col::ribbonLine);
        ly += 4;
        Color sfc = verdictColor(R.safety);
        txt("Safety factor", lx, ly + 3, 15, col::text);
        ui::text(study::factorText(R.safety), cx, ly - 1, 22, sfc, Weight::Bold);
        txt(study::verdict(R.safety), cx + 62, ly + 3, 15, sfc, Weight::Bold);
        ly += 28;
        txt("Weakest spot", lx, ly + 3, 15, col::text);
        if (!R.spots.empty()) {
            std::string where = study::num3(R.maxStress) + " MPa";
            if (R.units.size() > 1) where += ", from " + study::solvedName(st, R.spots[0].load);
            txt(where, cx, ly + 3, 15, col::text);
            for (int k = 0; k < (int)R.spots.size(); k++) {
                Rectangle b = {x + w - 8 - 26.0f * ((int)R.spots.size() - k), ly, 24, 22};
                if (button(b, std::to_string(k + 1).c_str())) stressShowSpot(k);
                tip(1916 + k, b, k ? "Next weakest spot" : "The weakest spot", "Turn the view to it.");
            }
        }
        ly += 26;
        txt("Movement", lx, ly + 1, 15, col::text);
        txt(study::num3(R.maxDisp) + " mm at most", cx, ly + 1, 15, col::text);
        ly += 24;
        // colour scale
        Rectangle bar = {lx, ly, w - 20, 12};
        const bool factor = m_stressView == 2;
        const float topSf = 8;
        for (int i = 0; i < (int)bar.width; i++) {
            float f = (float)i / (bar.width - 1);
            DrawRectangle((int)bar.x + i, (int)bar.y, 1, (int)bar.height, factor ? fea::safetyColor(f * topSf) : fea::stressColor(f, 1));
        }
        DrawRectangleLinesEx(bar, 1.0f, col::border);
        auto tick = [&](float f, const std::string& s, int align) {
            float tw = ui::textWidth(s, 12);
            txt(s, bar.x + bar.width * f - (align == 0 ? 0 : align == 1 ? tw / 2 : tw), ly + 14, 13, col::subtle);
        };
        if (factor) {
            for (int v : {1, 2, 3, 5}) tick(v / topSf, std::to_string(v), 1);
            tick(1, "8 and up", 2);
        } else {
            if (mat.yield < R.maxStress) DrawRectangle((int)(bar.x + bar.width * mat.yield / R.maxStress) - 1, (int)bar.y - 3, 2, (int)bar.height + 6, col::text);
            tick(0, "0", 0);
            std::string mid = std::string(mat.name) + " gives way at " + num(mat.yield, 0);
            tick(0.5f, mid, 1);
            tick(1, study::num3(R.maxStress) + " MPa", 2);
        }
        ly += 34;
        txt("Estimate from " + std::to_string(R.elements) + " cubes of " + study::num3(R.h) + " mm. Prints are weaker across layers.", lx, ly, 13, col::subtle);
    }
    drawStressLabels();
}

// Names in the 3D view: the weakest spots on the colour map, or each load in the setup view.
void App::drawStressLabels() {
    const StressStudy& st = m_doc.stress;
    if (m_hiddenBodies.count(st.body) || m_mode != Mode::Model) return;
    auto label = [&](Vector2 sp, const std::string& a, Color edge, Vector2 off) {
        if (sp.x < kViewLeft || sp.y < kToolbarH || sp.x > ui::screenW() || sp.y > ui::screenH() - kStatusH) return;
        float tw = ui::textWidth(a, 12, Weight::Bold) + 12;
        Rectangle lr = {sp.x + off.x, sp.y + off.y, tw, 20};
        if (CheckCollisionRecs(lr, m_stressRect)) lr.x = m_stressRect.x - tw - 6;
        DrawLineEx(sp, {std::clamp(sp.x, lr.x, lr.x + tw), sp.y < lr.y ? lr.y : lr.y + lr.height}, 1.5f, edge);
        DrawRectangleRec(lr, col::overlay);
        DrawRectangleLinesEx(lr, 1.0f, edge);
        txt(a, lr.x + 6, lr.y + 2, 13, col::text, Weight::Bold);
    };
    if (stressShown()) {
        if (m_stressDeform) return;  // the spots move with the bent shape
        for (int k = (int)m_stressResult.spots.size() - 1; k >= 0; k--) {
            const fea::HotSpot& s = m_stressResult.spots[k];
            if (s.stress <= 0) continue;
            float sf = s.safety;
            Vector2 sp = ui::toScreen(s.at, m_orbit.camera());
            // round the back of the part from here: say so, or the ring seems to mark what is in front of it
            const bool seen = stressSees(s.at, Vector3Normalize(Vector3Subtract(m_orbit.camera().position, s.at)));
            DrawCircleLinesV(sp, k ? 5.0f : 8.0f, seen ? WHITE : Fade(WHITE, 0.4f));
            if (seen) DrawCircleLinesV(sp, k ? 6.0f : 9.0f, BLACK);
            std::string t = k ? std::to_string(k + 1) + ":  " + study::num3(s.stress) + " MPa"
                              : "Weakest spot:  " + study::num3(s.stress) + " MPa, safety " + study::factorText(sf);
            if (!seen) t += k ? "  (behind)" : "  (behind, press 1 in the panel)";
            label(sp, t, k ? col::border : verdictColor(sf), {14, k ? 12.0f : -36.0f});
        }
    } else if (m_stressFound.loads.size() == st.loads.size()) {
        for (int i = 0; i < (int)st.loads.size(); i++) {
            const auto& faces = m_stressFound.loads[i];
            if (faces.empty() || faces[0].empty()) continue;
            char amount[48];
            std::snprintf(amount, sizeof amount, ":  %.6g %s", st.loads[i].amount, study::unitName(st.loads[i].kind));
            label(ui::toScreen(st.loads[i].faces[0].p, m_orbit.camera()), study::loadName(st, i) + amount, kForce, {16, 14});
        }
    }
}

// ---------------------------------------------------------------------------
// In the 3D view: the colour map, or the picked faces with arrows for the loads
// ---------------------------------------------------------------------------
float App::stressBend() const {
    Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = Vector3Negate(lo);
    for (const Triangle3& t : m_stressTris)
        for (Vector3 p : {t.a, t.b, t.c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
    return m_stressResult.maxDisp > 0 ? 0.08f * Vector3Distance(lo, hi) / m_stressResult.maxDisp : 1;
}

// The body cut open at the section plane, with the answer painted on the cut as well.
const fea::Skin& App::stressCutSkin() const {
    const Vector4 pl = sectionPlane();
    char key[96];
    std::snprintf(key, sizeof key, "%d/%.4f/%.3f,%.3f,%.3f", m_buildCount, pl.w, pl.x, pl.y, pl.z);
    std::string now = key + m_stressResultKey;
    for (float v : m_stressAmounts) { std::snprintf(key, sizeof key, "/%.6g", v); now += key; }
    if (now == m_stressCutKey) return m_stressCut;
    m_stressCutKey = now;
    std::set<int> others;
    for (int b : m_build.bodyIds) if (b != m_doc.stress.body) others.insert(b);
    // keeps the side below the plane: "dir" points at what stays
    const Vector3 dir = {-pl.x, -pl.y, -pl.z}, u = Vector3Normalize(Vector3Perpendicular(dir));
    SectionCut cut = sectionCut(m_build, others, Vector3Scale(dir, -pl.w), u, Vector3CrossProduct(u, dir), dir);
    m_stressCut = fea::paint(m_stressResult, cut.tris);
    return m_stressCut;
}

void App::drawStressOverlay() const {
    if (!m_stressOpen || m_build.empty || m_hiddenBodies.count(m_doc.stress.body)) return;
    const StressStudy& st = m_doc.stress;
    if (stressShown()) {
        const fea::Result& R = m_stressResult;
        const Vector3 cam = m_orbit.camera().position;
        const float bend = m_stressDeform ? stressBend() : 0;
        rlDrawRenderBatchActive();
        rlBegin(RL_TRIANGLES);
        const fea::Skin& skin = m_section ? stressCutSkin() : R.skin;
        for (size_t t = 0; t < skin.tris.size() && t * 3 + 2 < skin.stress.size(); t++) {
            const Triangle3& tr = skin.tris[t];
            Vector3 p[3] = {tr.a, tr.b, tr.c};
            Vector3 n = tr.normal;
            if (bend > 0) {
                for (int c = 0; c < 3; c++) p[c] = Vector3Add(p[c], Vector3Scale(skin.disp[t * 3 + c], bend));
                Vector3 nn = Vector3CrossProduct(Vector3Subtract(p[1], p[0]), Vector3Subtract(p[2], p[0]));
                if (Vector3Length(nn) > 1e-12f) n = Vector3Normalize(nn);
            }
            Vector3 mid = Vector3Scale(Vector3Add(p[0], Vector3Add(p[1], p[2])), 1.0f / 3);
            float light = 0.55f + 0.45f * std::fabs(Vector3DotProduct(n, Vector3Normalize(Vector3Subtract(cam, mid))));
            for (int c = 0; c < 3; c++) {
                const size_t k = t * 3 + c;
                Color col = m_stressView == 2 ? fea::safetyColor(skin.use[k] > 0 ? 1 / skin.use[k] : 999)
                          : m_stressView == 3 ? fea::stressColor(Vector3Length(skin.disp[k]), R.maxDisp)
                          : m_stressView == 4 ? fea::stressColor(skin.layer[k], R.maxLayer) : fea::stressColor(skin.stress[k], R.maxStress);
                Vector3 q = bend > 0 ? p[c] : Vector3Add(p[c], Vector3Scale(tr.normal, 0.02f));
                rlColor4ub((unsigned char)(col.r * light), (unsigned char)(col.g * light), (unsigned char)(col.b * light), 255);
                rlVertex3f(q.x, q.y, q.z);
            }
        }
        rlEnd();
        if (!m_stressDeform) drawStressLoads();
    } else if (m_stressFound.holds.size() == st.holds.size() && m_stressFound.loads.size() == st.loads.size()) {
        rlDrawRenderBatchActive();
        for (size_t i = 0; i < st.holds.size(); i++)
            for (const auto& f : m_stressFound.holds[i]) tintTris(m_build.tris, f, st.holds[i].kind ? kSlideTint : kFixedTint, 0.03f);
        for (const auto& l : m_stressFound.loads)
            for (const auto& f : l) tintTris(m_build.tris, f, kLoadTint, 0.03f);
        drawStressLoads();
    }
    if (m_stressHover >= 0 && m_stressPick && !m_stressPaper)  // the whole face that a click would pick
        tintTris(m_build.tris, m_stressHoverFace, m_stressPick == 1 ? Color{60, 120, 235, 90} : Color{236, 140, 40, 90}, 0.04f);
}

// Arrows: one per face for a force, many small ones for a pressure, one round the axis for a twist.
void App::drawStressLoads() const {
    const StressStudy& st = m_doc.stress;
    if (m_stressFound.loads.size() != st.loads.size()) return;
    const float size = Vector3Distance(m_build.boundsMin, m_build.boundsMax);
    const float len = std::max(2.0f, size * 0.18f);
    for (size_t i = 0; i < st.loads.size(); i++) {
        const StressLoad& l = st.loads[i];
        const std::vector<int> all = study::allTris(m_stressFound.loads[i]);
        if (all.empty() || all.back() >= (int)m_build.tris.size()) continue;
        if (l.kind == 2) {
            Vector3 c, axis;
            float rad;
            if (!fea::faceAxis(m_build.tris, all, c, axis, rad)) continue;
            float lo = 1e30f, hi = -1e30f, reach = 0;
            for (int k : all)
                for (Vector3 p : {m_build.tris[k].a, m_build.tris[k].b, m_build.tris[k].c}) {
                    Vector3 q = Vector3Subtract(p, c);
                    float s = Vector3DotProduct(q, axis);
                    lo = std::min(lo, s); hi = std::max(hi, s);
                    reach = std::max(reach, Vector3Length(Vector3Subtract(q, Vector3Scale(axis, s))));
                }
            c = Vector3Add(c, Vector3Scale(axis, hi + len * 0.12f));  // just outside the face
            reach = std::max(reach * 0.8f, len * 0.3f);
            Vector3 u = Vector3Normalize(Vector3Perpendicular(axis)), v = Vector3CrossProduct(axis, u);
            const float turn = l.dir ? 1.0f : -1.0f;
            auto at = [&](float deg) {
                float a = turn * deg * DEG2RAD;
                return Vector3Add(c, Vector3Add(Vector3Scale(u, reach * std::cos(a)), Vector3Scale(v, reach * std::sin(a))));
            };
            for (int k = 0; k < 24; k++) DrawCylinderEx(at(k * 10.0f), at(k * 10.0f + 10), len * 0.03f, len * 0.03f, 8, kForce);
            Vector3 tip = Vector3Subtract(at(241), at(239));
            DrawCylinderEx(at(240), Vector3Add(at(240), Vector3Scale(Vector3Normalize(tip), len * 0.25f)), len * 0.1f, 0.0f, 12, kForce);
            continue;
        }
        for (size_t f = 0; f < m_stressFound.loads[i].size(); f++) {
            const std::vector<int>& face = m_stressFound.loads[i][f];
            if (face.empty()) continue;
            if (l.kind == 0) {
                Vector3 dir = study::forceDir(m_build.tris, all, l);
                if (Vector3Length(dir) < 0.5f) continue;
                // from the middle of a flat face; the middle of a hole is empty, so from its wall there
                Vector3 c = study::faceMiddle(m_build.tris, face), n = l.faces[f].n;
                float off = 1e30f;
                for (int k : face) off = std::min(off, fea::pointTriangle(c, m_build.tris[k]));
                if (off > size * 0.01f) c = l.faces[f].p;
                // the arrow ends at the face when it pushes in, starts there otherwise
                Vector3 tip = Vector3DotProduct(dir, n) < 0 ? c : Vector3Add(c, Vector3Scale(dir, len));
                arrow(Vector3Subtract(tip, Vector3Scale(dir, len)), tip, len * 0.035f);
                continue;
            }
            // pressure: arrows spread evenly over the face
            float area = 0;
            std::vector<float> upTo;
            for (int k : face) {
                const Triangle3& t = m_build.tris[k];
                area += Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
                upTo.push_back(area);
            }
            const int count = 14;
            for (int q = 0; q < count; q++) {
                size_t k = std::lower_bound(upTo.begin(), upTo.end(), area * (q + 0.5f) / count) - upTo.begin();
                const Triangle3& t = m_build.tris[face[std::min(k, face.size() - 1)]];
                float a = std::fmod(0.5f + q * 0.7549f, 1.0f), b = std::fmod(0.5f + q * 0.5698f, 1.0f);
                if (a + b > 1) { a = 1 - a; b = 1 - b; }
                Vector3 p = Vector3Add(t.a, Vector3Add(Vector3Scale(Vector3Subtract(t.b, t.a), a), Vector3Scale(Vector3Subtract(t.c, t.a), b)));
                Vector3 out = Vector3Add(p, Vector3Scale(t.normal, len * 0.45f));
                if (l.dir) arrow(p, out, len * 0.016f);
                else arrow(out, p, len * 0.016f);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// The weakest spot, seen from where it shows
// ---------------------------------------------------------------------------
bool App::stressSees(Vector3 spot, Vector3 toCamera) const {
    // the spot is a corner of the grid, up to a cube away from the real surface: start a little outside
    Ray ray = {Vector3Add(spot, Vector3Scale(toCamera, m_stressResult.h * 1.5f)), toCamera};
    for (const Triangle3& t : m_stressTris)
        if (GetRayCollisionTriangle(ray, t.a, t.b, t.c).hit || GetRayCollisionTriangle(ray, t.a, t.c, t.b).hit) return false;
    return true;
}

static Vector3 viewDir(float yaw, float pitch) {
    yaw *= DEG2RAD; pitch *= DEG2RAD;
    return {std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
}

void App::stressShowSpot(int spot) {
    if (spot < 0 || spot >= (int)m_stressResult.spots.size()) return;
    const Vector3 at = m_stressResult.spots[spot].at;
    if (m_stressView == 0) m_stressView = 1;
    m_stressDeform = false;
    float yaw = m_orbit.yaw(), pitch = m_orbit.pitch();
    if (!stressSees(at, viewDir(yaw, pitch))) {  // it is round the back: the smallest turn that shows it
        float best = 1e30f, by = yaw, bp = pitch;
        for (int p = -75; p <= 75; p += 25)
            for (int a = 0; a < 360; a += 30) {
                Vector3 d = viewDir((float)a, (float)p);
                float turn = 1 - Vector3DotProduct(d, viewDir(yaw, pitch)) + (p < 0 ? 0.3f : 0.0f);
                if (turn < best && stressSees(at, d)) { best = turn; by = (float)a; bp = (float)p; }
            }
        yaw = by;
        pitch = bp;
    }
    float size = Vector3Distance(m_build.boundsMin, m_build.boundsMax);
    m_orbit.setView(at, yaw, pitch, std::max(20.0f, std::min(m_orbit.distance(), size * 0.9f)));
}

// ---------------------------------------------------------------------------
// The report
// ---------------------------------------------------------------------------
// The studied body on white, whole and alone: 0 with its faces and loads, 1 the colour map.
study::Picture App::stressPicture(int w, int h, int view) {
    study::Picture pic;
    size_t first, end;
    if (!stressBody(first, end)) return pic;
    Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = Vector3Negate(lo);
    for (size_t k = first; k < end; k++)
        for (Vector3 p : {m_build.tris[k].a, m_build.tris[k].b, m_build.tris[k].c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
    RenderTexture2D rt = LoadRenderTexture(w * 2, h * 2);
    if (rt.id == 0) return pic;
    // everything else that can be switched on in the view stays out of the picture
    const OrbitCamera orbit = m_orbit;
    const std::set<int> hidden = m_hiddenBodies, picked = m_selBodies;
    const int oldView = m_stressView, oldHover = m_hoverBody;
    bool* off[] = {&m_stressDeform, &m_section, &m_xray, &m_overhang, &m_thin, &m_interference, &m_explodeOn};
    std::vector<bool> was;
    for (bool* b : off) { was.push_back(*b); *b = false; }
    m_stressView = view;
    m_stressPaper = true;
    m_selBodies.clear();
    m_hoverBody = -1;
    m_hiddenBodies.clear();
    for (int b : m_build.bodyIds) if (b != m_doc.stress.body) m_hiddenBodies.insert(b);
    m_orbit.setView(Vector3Scale(Vector3Add(lo, hi), 0.5f), orbit.yaw(), orbit.pitch(), Vector3Distance(lo, hi) * 0.52f / std::sin(22.5f * DEG2RAD));

    const Camera3D cam = m_orbit.camera();
    BeginTextureMode(rt);
    ClearBackground(WHITE);
    SetShaderValue(m_shader, m_viewPosLoc, &cam.position, SHADER_UNIFORM_VEC3);
    BeginMode3D(cam);
    drawPart();
    EndMode3D();
    EndTextureMode();
    Image img = LoadImageFromTexture(rt.texture);
    UnloadRenderTexture(rt);
    if (img.data) {
        ImageFlipVertical(&img);
        ImageResize(&img, w, h);
        ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
        const unsigned char* d = (const unsigned char*)img.data;
        pic.w = w;
        pic.h = h;
        pic.rgb.assign(d, d + (size_t)w * h * 3);
        UnloadImage(img);
    }
    if (view == 1)
        for (const fea::HotSpot& s : m_stressResult.spots) {
            Vector2 p = GetWorldToScreenEx(s.at, cam, w, h);
            bool seen = stressSees(s.at, Vector3Normalize(Vector3Subtract(cam.position, s.at)));
            pic.marks.push_back(seen ? Vector2{p.x / w, p.y / h} : Vector2{-1, -1});
        }

    for (size_t i = 0; i < was.size(); i++) *off[i] = was[i];
    m_orbit = orbit;
    m_hiddenBodies = hidden;
    m_selBodies = picked;
    m_hoverBody = oldHover;
    m_stressView = oldView;
    m_stressPaper = false;
    return pic;
}

std::string App::writeStressReport(const std::string& path) {
    if (!m_stressOpen || !stressSolved()) return m_stressNote.empty() ? "The stress study has no answer yet" : m_stressNote;
    study::Report r;
    r.part = designName();
    if (m_build.bodyIds.size() > 1) r.body = m_doc.bodyName(m_doc.stress.body);
    std::time_t now = std::time(nullptr);
    char date[32] = "";
    if (std::tm* t = std::localtime(&now)) std::strftime(date, sizeof date, "%Y-%m-%d", t);
    r.date = date;
    // turn to where the weakest spot shows, for both pictures
    const OrbitCamera orbit = m_orbit;
    const int view = m_stressView;
    const bool bent = m_stressDeform;
    stressShowSpot(0);
    r.setup = stressPicture(1200, 900, 0);
    r.stress = stressPicture(1200, 900, 1);
    m_orbit = orbit;
    m_stressView = view;
    m_stressDeform = bent;
    std::string pdf, err = study::reportPdf(r, m_doc.stress, m_stressResult, pdf);
    if (!err.empty()) return err;
    return lib::writeFile(path, pdf) ? "" : "Could not write " + path;
}

// First call asks for the file; the pictures are made before the next frame is drawn.
void App::exportStressReport() {
    if (m_stressReportPending.empty()) {
        if (missingSteps([this] { exportStressReport(); })) return;
        m_stressReportPending = saveFileDialog("PDF report", "pdf", designName() + " stress.pdf");
        return;
    }
    std::string path = m_stressReportPending;
    m_stressReportPending.clear();
    std::string err = writeStressReport(path);
    message(err.empty() ? "Saved the report as " + path : err);
}
