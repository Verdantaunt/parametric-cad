// Stress study (SIMULATE tab > Stress): pick faces that are held still and faces a force pushes on,
// choose a material, and the part is coloured by how hard the material works (von Mises stress),
// with the safety factor: how many times stronger the part is than it needs to be.
// The maths is in Stress.cpp; this file is the panel, the face picking and the drawing.

#include "App.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <thread>

using namespace ui;

namespace {
const Color kFixedTint = {60, 120, 235, 150};
const Color kLoadTint  = {236, 140, 40, 160};
const Color kForce     = {236, 120, 30, 255};

void txt(const std::string& s, float x, float y, int size, Color c, Weight w = Weight::Regular) {
    ui::text(s, x, y + 1, size >= 16 ? size - 3 : size - 1, c, w);
}
std::string num(float v, int digits) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.*f", digits, v);
    return b;
}
// 3 significant digits, so 0.0123 mm and 245 MPa both read well
std::string sig3(float v) {
    float a = std::fabs(v);
    return num(v, a >= 100 ? 0 : a >= 10 ? 1 : a >= 1 ? 2 : a >= 0.1f ? 3 : 4);
}
const char* kDirNames[] = {"Push in", "Pull out", "Down", "Up", "Along X", "Along Z"};
const int   kDetail[]   = {5000, 15000, 40000};
const char* kDetailNames[] = {"Coarse", "Normal", "Fine"};
}  // namespace

struct App::StressJob {
    std::atomic<float> progress{0};
    std::atomic<bool>  cancel{false}, done{false};
    fea::Result        result;
    std::vector<Triangle3> tris;
    int                buildCount = -1;
    float              force = 0;
};

// ---------------------------------------------------------------------------
// Faces
// ---------------------------------------------------------------------------
static bool bodyRange(const BuildResult& b, int body, size_t& first, size_t& end) {
    for (size_t i = 0; i < b.bodyIds.size() && i < b.bodyTris.size(); i++)
        if (b.bodyIds[i] == body) { first = b.bodyTris[i].first; end = b.bodyTris[i].second; return true; }
    return false;
}

std::vector<int> App::stressFaceTris(const StressFace& f) const {
    size_t first, end;
    if (!bodyRange(m_build, m_stressBody, first, end)) return {};
    // the triangle under the stored point (straight down onto the face), else the closest one facing the same way
    Ray ray = {Vector3Add(f.p, Vector3Scale(f.n, 0.01f)), Vector3Negate(f.n)};
    int seed = -1;
    float best = 1e30f;
    for (size_t k = first; k < end; k++) {
        const Triangle3& t = m_build.tris[k];
        if (Vector3DotProduct(t.normal, f.n) < 0.9f) continue;
        RayCollision c = GetRayCollisionTriangle(ray, t.a, t.b, t.c);
        if (!c.hit) c = GetRayCollisionTriangle(ray, t.a, t.c, t.b);
        float d = c.hit ? c.distance : 1e6f + Vector3Distance(f.p, Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), 1.0f / 3));
        if (d < best) { best = d; seed = (int)k; }
    }
    if (seed < 0 || best > 1e6f + 1.0f) return {};
    return fea::smoothFace(m_build.tris, first, end, seed);
}

Vector3 App::stressForceDir() const {
    switch (m_stressDir) {
    case 2: return {0, -1, 0};
    case 3: return {0, 1, 0};
    case 4: return {1, 0, 0};
    case 5: return {0, 0, 1};
    default: break;
    }
    // push in / pull out: along the force faces' average outward normal
    Vector3 n = {0, 0, 0};
    for (const StressFace& f : m_stressLoad)
        for (int k : stressFaceTris(f)) {
            const Triangle3& t = m_build.tris[k];
            float a = Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
            n = Vector3Add(n, Vector3Scale(t.normal, a));
        }
    if (Vector3Length(n) < 1e-9f) n = {0, 1, 0};
    n = Vector3Normalize(n);
    return m_stressDir == 1 ? n : Vector3Negate(n);
}

void App::openStress(bool open) {
    m_stressOpen = open;
    m_stressPick = 0;
    m_stressHover = -1;
    if (m_stressJob) m_stressJob->cancel = true;
    if (!open) return;
    if (m_studyOpen) openMotionStudy(false);  // both panels sit in the same place
    m_designTab = 2;
    if (m_stressFixed.empty()) m_stressPick = 1;  // ready to click the first face
}

void App::stressClick() {
    if (m_stressHover < 0 || m_stressHover >= (int)m_build.tris.size()) return;
    int body = bodyOfTri(m_build, m_stressHover);
    if (body != m_stressBody) {
        if (!m_stressFixed.empty() || !m_stressLoad.empty()) message("A stress study looks at one body: started over on this one");
        m_stressFixed.clear();
        m_stressLoad.clear();
        m_stressBody = body;
    }
    std::vector<StressFace>& list = m_stressPick == 1 ? m_stressFixed : m_stressLoad;
    std::vector<StressFace>& other = m_stressPick == 1 ? m_stressLoad : m_stressFixed;
    // clicking a face that is already picked takes it away again (from either list)
    for (auto* l : {&list, &other})
        for (size_t i = 0; i < l->size(); i++) {
            std::vector<int> tris = stressFaceTris((*l)[i]);
            if (std::find(tris.begin(), tris.end(), m_stressHover) != tris.end()) {
                l->erase(l->begin() + i);
                return;
            }
        }
    const Triangle3& t = m_build.tris[m_stressHover];
    list.push_back({Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), 1.0f / 3), t.normal});
    // after the first held face, carry on with the force face
    if (m_stressPick == 1 && m_stressLoad.empty()) m_stressPick = 2;
    else if (m_stressPick == 2 && !m_stressFixed.empty()) m_stressPick = 0;
}

// ---------------------------------------------------------------------------
// Solving (in the background, so the window keeps drawing)
// ---------------------------------------------------------------------------
void App::runStress(bool wait) {
    if (m_stressJob) { m_stressJob->cancel = true; m_stressJob.reset(); }
    size_t first, end;
    if (!bodyRange(m_build, m_stressBody, first, end)) return;
    fea::Setup s;
    s.tris.assign(m_build.tris.begin() + first, m_build.tris.begin() + end);
    for (const StressFace& f : m_stressFixed) for (int k : stressFaceTris(f)) s.fixedTris.push_back(k - (int)first);
    for (const StressFace& f : m_stressLoad) for (int k : stressFaceTris(f)) s.loadTris.push_back(k - (int)first);
    s.force = Vector3Scale(stressForceDir(), std::max(0.001f, m_stressForce));
    s.material = fea::materials()[std::clamp(m_stressMat, 0, (int)fea::materials().size() - 1)];
    s.targetElements = kDetail[std::clamp(m_stressDetail, 0, 2)];
    auto job = std::make_shared<StressJob>();
    job->tris = s.tris;
    job->buildCount = m_buildCount;
    job->force = std::max(0.001f, m_stressForce);
    m_stressJob = job;
    m_stressNote.clear();
    std::thread th([job, s] {
        job->result = fea::solve(s, &job->progress, &job->cancel);
        job->done = true;
    });
    if (wait) th.join();
    else th.detach();  // the job is shared: it may finish after the panel (or the app) let go of it
}

void App::stressAuto() {
    // the two ends of the first body along its longest side: held at one end, pushed down at the other
    m_stressAutoPending = false;
    if (m_build.empty || m_build.bodyIds.empty()) return;
    m_stressBody = m_build.bodyIds[0];
    size_t first, end;
    bodyRange(m_build, m_stressBody, first, end);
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
    m_stressFixed = {face(minT)};
    m_stressLoad = {face(maxT)};
    m_stressDir = 2;
    m_stressPick = 0;
    m_stressOpen = true;
    m_designTab = 2;
}

// ---------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------
void App::drawStressPanel() {
    if (!m_stressOpen) return;
    if (m_studyOpen) { openStress(false); return; }  // the motion study took the spot
    bool wait = false;  // --stress: solve right away (screenshots)
    if (m_stressAutoPending && !m_build.empty) { stressAuto(); wait = true; }

    // the faces may be gone after an edit
    if (m_stressBody >= 0 && !m_build.empty) {
        size_t f, e;
        if (!bodyRange(m_build, m_stressBody, f, e)) { m_stressFixed.clear(); m_stressLoad.clear(); m_stressBody = -1; }
    }
    // anything that changes the answer (apart from the size of the force) starts a new solve
    bool ready = !m_stressFixed.empty() && !m_stressLoad.empty() && m_stressBody >= 0;
    std::string key;
    if (ready) {
        char b[96];
        std::snprintf(b, sizeof(b), "%d/%d/%d/%d/%d|", m_buildCount, m_stressBody, m_stressDir, m_stressMat, m_stressDetail);
        key = b;
        for (const auto* l : {&m_stressFixed, &m_stressLoad}) {
            for (const StressFace& f : *l) { std::snprintf(b, sizeof(b), "%.3f,%.3f,%.3f;", f.p.x, f.p.y, f.p.z); key += b; }
            key += "|";
        }
        if (key != m_stressKey) { m_stressKey = key; runStress(wait); }
    } else {
        if (m_stressJob) { m_stressJob->cancel = true; m_stressJob.reset(); }
        m_stressKey.clear();
        m_stressFor = -1;
    }

    // a finished solve comes in
    if (m_stressJob && m_stressJob->done) {
        if (m_stressJob->result.ok) {
            m_stressResult = std::move(m_stressJob->result);
            m_stressTris = std::move(m_stressJob->tris);
            m_stressFor = m_stressJob->buildCount;
            m_stressSolvedF = m_stressJob->force;
        } else if (m_stressJob->result.error != "Stopped") {
            m_stressNote = m_stressJob->result.error;
            m_stressFor = -1;
        }
        m_stressJob.reset();
    }
    // face under the mouse while picking
    m_stressHover = -1;
    if (m_stressPick && m_mode == Mode::Model && mouseInViewport()) {
        Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
        float best = 1e30f;
        for (size_t b = 0; b < m_build.bodyIds.size() && b < m_build.bodyTris.size(); b++) {
            if (m_hiddenBodies.count(m_build.bodyIds[b])) continue;
            for (size_t k = m_build.bodyTris[b].first; k < m_build.bodyTris[b].second; k++) {
                const Triangle3& t = m_build.tris[k];
                RayCollision c = GetRayCollisionTriangle(ray, t.a, t.b, t.c);
                if (!c.hit) c = GetRayCollisionTriangle(ray, t.a, t.c, t.b);
                if (c.hit && c.distance < best) { best = c.distance; m_stressHover = (int)k; }
            }
        }
    }

    const fea::Material& mat = fea::materials()[std::clamp(m_stressMat, 0, (int)fea::materials().size() - 1)];
    bool shown = stressShown();
    float kF = m_stressSolvedF > 0 ? m_stressForce / m_stressSolvedF : 1;
    float maxS = m_stressResult.maxStress * kF, maxD = m_stressResult.maxDisp * kF;
    float safety = maxS > 0 ? mat.yield / maxS : 999;

    float w = 380, rowH = 32;
    float h = 40 + rowH * 5 + 34 + (shown ? 152 : 24);
    Rectangle cube = cubeRect();
    float x = cube.x + cube.width - w, y = cube.y + cube.height + 10;
    Rectangle r = {x, y, w, h};
    DrawRectangleRec(r, col::overlay);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    Vector2 mp = GetMousePosition();
    if (CheckCollisionPointRec(mp, r)) m_mouseUsed = true;
    txt("Stress study", x + 8, y + 9, 16, col::text, Weight::Bold);
    if (button({x + w - 28, y + 6, 20, 24}, "x", false, true)) { openStress(false); return; }

    float ly = y + 38, lx = x + 10, cx = x + 112;
    auto faceRow = [&](int which, const char* label, const std::vector<StressFace>& list, Color tint) {
        DrawRectangle((int)lx, (int)ly + 7, 10, 10, tint);
        txt(label, lx + 16, ly + 3, 15, col::text);
        bool picking = m_stressPick == which;
        if (button({cx, ly, 110, 24}, picking ? "Click faces..." : "Pick faces", picking, !m_build.empty)) {
            m_stressPick = picking ? 0 : which;
            m_studyOpen = false;
        }
        std::string n = list.empty() ? std::string("none yet") : std::to_string(list.size()) + (list.size() == 1 ? " face" : " faces");
        txt(n, cx + 118, ly + 4, 15, list.empty() ? col::subtle : col::text);
        if (!list.empty() && button({x + w - 62, ly, 52, 24}, "Clear")) {
            if (which == 1) m_stressFixed.clear(); else m_stressLoad.clear();
        }
        ly += rowH;
    };
    faceRow(1, "Held still", m_stressFixed, kFixedTint);
    faceRow(2, "Force on", m_stressLoad, kLoadTint);

    // force size and direction
    txt("Force", lx + 16, ly + 3, 15, col::text);
    numberField(970, {cx, ly, 70, 24}, m_stressForce);
    m_stressForce = std::clamp(m_stressForce, 0.001f, 1e7f);
    txt("N", cx + 76, ly + 4, 15, col::subtle);
    txt("(" + num(m_stressForce / 9.81f, m_stressForce < 98 ? 1 : 0) + " kg)", cx + 92, ly + 4, 13, col::subtle);
    if (button({x + w - 110, ly, 100, 24}, kDirNames[m_stressDir])) m_stressDir = (m_stressDir + 1) % 6;
    if (CheckCollisionPointRec(mp, {x + w - 110, ly, 100, 24}))
        setTip(9970, {x + w - 110, ly, 100, 24}, "Direction of the force", "Click to step through: push into the face,\npull it out, down, up, along X, along Z.");
    ly += rowH;
    // material
    txt("Material", lx + 16, ly + 3, 15, col::text);
    for (int m = 0; m < (int)fea::materials().size(); m++)
        if (button({cx + m * 66, ly, 62, 24}, fea::materials()[m].name, m_stressMat == m)) m_stressMat = m;
    ly += rowH;
    txt("Detail", lx + 16, ly + 3, 15, col::text);
    for (int d = 0; d < 3; d++)
        if (button({cx + d * 88, ly, 84, 24}, kDetailNames[d], m_stressDetail == d)) m_stressDetail = d;
    ly += rowH + 4;

    // status line
    if (m_stressJob) {
        float pr = std::clamp(m_stressJob->progress.load(), 0.0f, 1.0f);
        Rectangle bar = {lx, ly + 6, w - 90, 10};
        DrawRectangleRec(bar, col::border);
        DrawRectangle((int)bar.x, (int)bar.y, (int)(bar.width * pr), (int)bar.height, col::accent);
        txt("Working it out... " + std::to_string((int)(pr * 100)) + "%", lx, ly + 18, 13, col::subtle);
        if (button({x + w - 70, ly, 60, 24}, "Stop")) { m_stressJob->cancel = true; m_stressJob.reset(); m_stressNote = "Stopped"; }
        ly += 34;
    } else if (!ready) {
        std::string hint = m_stressPick == 1 ? "Click the faces that are bolted or glued down."
                         : m_stressPick == 2 ? "Click the faces the force pushes on."
                         : m_stressFixed.empty() ? "Pick the faces that are held still."
                                                 : "Pick the faces the force pushes on.";
        txt(hint, lx, ly + 4, 14, col::subtle);
        ly += 34;
    } else if (!m_stressNote.empty()) {
        txt(m_stressNote, lx, ly + 4, 14, col::error);
        ly += 34;
    } else {
        ly += 4;
    }

    if (shown) {
        // results
        Color sfc = safety >= 2 ? Color{60, 180, 90, 255} : safety >= 1 ? Color{236, 140, 40, 255} : Color{225, 60, 50, 255};
        const char* verdict = safety >= 2 ? "holds" : safety >= 1 ? "close to the limit" : "breaks";
        txt("Safety factor", lx, ly + 2, 15, col::text);
        txt(safety >= 100 ? std::string("100+") : num(safety, 1), cx, ly, 18, sfc, Weight::Bold);
        txt(verdict, cx + 56, ly + 3, 15, sfc);
        ly += 26;
        txt("Highest stress", lx, ly + 2, 15, col::text);
        txt(sig3(maxS) + " MPa   (" + std::string(mat.name) + " gives way at " + num(mat.yield, 0) + ")", cx, ly + 2, 15, col::text);
        ly += 22;
        txt("Most movement", lx, ly + 2, 15, col::text);
        txt(sig3(maxD) + " mm", cx, ly + 2, 15, col::text);
        ly += 26;
        // colour scale
        Rectangle bar = {lx, ly, w - 20, 12};
        for (int i = 0; i < (int)bar.width; i++)
            DrawRectangle((int)bar.x + i, (int)bar.y, 1, (int)bar.height, fea::stressColor((float)i, bar.width - 1));
        DrawRectangleLinesEx(bar, 1.0f, col::border);
        if (mat.yield < maxS) {
            float yx = bar.x + bar.width * mat.yield / maxS;
            DrawRectangle((int)yx - 1, (int)bar.y - 3, 2, (int)bar.height + 6, col::text);
        }
        txt("0", bar.x, ly + 14, 13, col::subtle);
        std::string mid = sig3(maxS / 2), top = sig3(maxS) + " MPa";
        txt(mid, bar.x + bar.width / 2 - ui::textWidth(mid, 12) / 2, ly + 14, 13, col::subtle);
        txt(top, bar.x + bar.width - ui::textWidth(top, 12), ly + 14, 13, col::subtle);
        ly += 34;
        if (button({lx, ly, 130, 24}, "Show bent shape", m_stressDeform)) m_stressDeform = !m_stressDeform;
        if (m_stressDeform) {
            Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = Vector3Negate(lo);
            for (const Triangle3& t : m_stressTris) for (Vector3 p : {t.a, t.b, t.c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
            float scale = maxD > 0 ? 0.08f * Vector3Distance(lo, hi) / maxD : 1;
            txt("movement shown " + (scale >= 1 ? num(scale, 0) : num(scale, 2)) + " times bigger", lx + 140, ly + 4, 13, col::subtle);
        }
        ly += 30;
        char note[160];
        std::snprintf(note, sizeof(note), "Estimate from %d little cubes of %s mm. Printed parts are weaker across layers.",
                      m_stressResult.elements, sig3(m_stressResult.h).c_str());
        txt(note, lx, ly, 12, col::subtle);
        // the highest stress, labelled in the view
        Vector2 sp = ui::toScreen(m_stressResult.maxAt, m_orbit.camera());
        if (!m_stressDeform && sp.x > kViewLeft && sp.y > kToolbarH) {
            std::string l = "max " + sig3(maxS) + " MPa";
            float tw = ui::textWidth(l, 12) + 10;
            Rectangle lr = {sp.x + 10, sp.y - 22, tw, 18};
            if (!CheckCollisionRecs(lr, r)) {
                DrawLineEx(sp, {lr.x, lr.y + lr.height}, 1.0f, col::text);
                DrawRectangleRec(lr, col::overlay);
                DrawRectangleLinesEx(lr, 1.0f, col::border);
                txt(l, lr.x + 5, lr.y + 2, 13, col::text);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// In the 3D view: the colour map (or the picked faces and the force arrow)
// ---------------------------------------------------------------------------
void App::drawStressOverlay() const {
    if (!m_stressOpen || m_build.empty) return;
    bool hiddenBody = m_hiddenBodies.count(m_stressBody) > 0;
    Vector3 cam = m_orbit.camera().position;
    if (stressShown() && !hiddenBody) {
        const fea::Result& R = m_stressResult;
        float kF = m_stressSolvedF > 0 ? m_stressForce / m_stressSolvedF : 1;
        float top = R.maxStress * kF;
        float scale = 0;
        if (m_stressDeform && R.maxDisp > 0) {
            Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = Vector3Negate(lo);
            for (const Triangle3& t : m_stressTris) for (Vector3 p : {t.a, t.b, t.c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
            scale = 0.08f * Vector3Distance(lo, hi) / R.maxDisp;  // shown size does not depend on the force
        }
        rlDrawRenderBatchActive();
        rlBegin(RL_TRIANGLES);
        for (size_t t = 0; t < m_stressTris.size() && t * 3 + 2 < R.vertStress.size(); t++) {
            const Triangle3& tr = m_stressTris[t];
            Vector3 p[3] = {tr.a, tr.b, tr.c};
            Vector3 n = tr.normal;
            if (scale > 0) {
                for (int c = 0; c < 3; c++) p[c] = Vector3Add(p[c], Vector3Scale(R.vertDisp[t * 3 + c], scale));
                Vector3 nn = Vector3CrossProduct(Vector3Subtract(p[1], p[0]), Vector3Subtract(p[2], p[0]));
                if (Vector3Length(nn) > 1e-12f) n = Vector3Normalize(nn);
            }
            Vector3 mid = Vector3Scale(Vector3Add(p[0], Vector3Add(p[1], p[2])), 1.0f / 3);
            float light = 0.55f + 0.45f * std::fabs(Vector3DotProduct(n, Vector3Normalize(Vector3Subtract(cam, mid))));
            for (int c = 0; c < 3; c++) {
                Color col = fea::stressColor(R.vertStress[t * 3 + c] * kF, top);
                Vector3 q = scale > 0 ? p[c] : Vector3Add(p[c], Vector3Scale(tr.normal, 0.02f));
                rlColor4ub((unsigned char)(col.r * light), (unsigned char)(col.g * light), (unsigned char)(col.b * light), 255);
                rlVertex3f(q.x, q.y, q.z);
            }
        }
        rlEnd();
        if (!m_stressDeform) DrawSphere(R.maxAt, std::max(0.3f, R.h * 0.6f), Color{20, 20, 20, 255});
    } else if (!hiddenBody) {
        // the picked faces, tinted; the face under the mouse lighter
        auto tint = [&](const std::vector<int>& tris, Color c) {
            for (int k : tris) {
                const Triangle3& t = m_build.tris[k];
                auto lift = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(t.normal, 0.03f)); };
                DrawTriangle3D(lift(t.a), lift(t.b), lift(t.c), c);
            }
        };
        rlDrawRenderBatchActive();
        for (const StressFace& f : m_stressFixed) tint(stressFaceTris(f), kFixedTint);
        for (const StressFace& f : m_stressLoad) tint(stressFaceTris(f), kLoadTint);
    }
    if (m_stressHover >= 0 && m_stressPick) {
        // the whole face that a click would pick
        int body = bodyOfTri(m_build, m_stressHover);
        size_t first, end;
        if (bodyRange(m_build, body, first, end)) {
            Color hc = m_stressPick == 1 ? Color{60, 120, 235, 90} : Color{236, 140, 40, 90};
            for (int k : fea::smoothFace(m_build.tris, first, end, m_stressHover)) {
                const Triangle3& t = m_build.tris[k];
                auto lift = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(t.normal, 0.04f)); };
                DrawTriangle3D(lift(t.a), lift(t.b), lift(t.c), hc);
            }
        }
    }
    // force arrow(s): from outside the face towards it (push) or away from it (pull)
    if (!m_stressLoad.empty() && !hiddenBody && !(stressShown() && m_stressDeform)) {
        float size = Vector3Distance(m_build.boundsMin, m_build.boundsMax);
        float len = std::max(2.0f, size * 0.18f);
        Vector3 dir = stressForceDir();
        for (const StressFace& f : m_stressLoad) {
            std::vector<int> tris = stressFaceTris(f);
            if (tris.empty()) continue;
            Vector3 c = {0, 0, 0};
            float area = 0;
            for (int k : tris) {
                const Triangle3& t = m_build.tris[k];
                float a = Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
                c = Vector3Add(c, Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), a / 3));
                area += a;
            }
            if (area <= 0) continue;
            c = Vector3Scale(c, 1.0f / area);
            // the arrow ends at the face when it pushes in, starts there otherwise
            bool into = Vector3DotProduct(dir, f.n) < 0;
            Vector3 tip = into ? c : Vector3Add(c, Vector3Scale(dir, len));
            Vector3 tail = Vector3Subtract(tip, Vector3Scale(dir, len));
            Vector3 headBase = Vector3Subtract(tip, Vector3Scale(dir, len * 0.28f));
            DrawCylinderEx(tail, headBase, len * 0.035f, len * 0.035f, 8, kForce);
            DrawCylinderEx(headBase, tip, len * 0.11f, 0.0f, 12, kForce);
        }
    }
}
