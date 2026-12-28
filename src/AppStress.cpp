// Stress study (SIMULATE tab > Stress): pick faces that are held and faces that forces, pressure or
// twists work on, choose a material, and the part is coloured by how hard the material works (von
// Mises stress), with the safety factor: how many times stronger the part is than it needs to be.
// The setup lives in the design (Document::stress). The maths is in Stress.cpp, faces, words and the
// report in StressReport.cpp; this file is the panel, the face picking and the drawing.

#include "App.h"
#include "FileDialog.h"
#include "Library.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <set>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <tuple>
#include <thread>

using namespace ui;

namespace {
const Color kFixedTint = {60, 120, 235, 150};
const Color kSlideTint = {40, 185, 200, 150};
const Color kLoadTint  = {236, 140, 40, 160};
const Color kWarmTint  = {225, 70, 60, 160};
const Color kForce     = {236, 120, 30, 255};
constexpr int kMostHolds = 6, kMostLoads = 8;  // one number field per load: ids 971-978
constexpr int kMostPoints = 8;
constexpr int kMostParts = 20;
bool onePoint(const std::vector<StressFace>& faces) { return faces.size() == 1 && faces[0].spot > 0; }

void txt(const std::string& s, float x, float y, int size, Color c, Weight w = Weight::Regular) {
    ui::text(s, x, y + 1, size >= 16 ? size - 3 : size - 1, c, w);
}
std::string shorten(std::string s, float wide, int size) {  // "A very long na.."
    if (ui::textWidth(s, size) <= wide) return s;
    while (!s.empty() && ui::textWidth(s + "..", size) > wide) {
        while (!s.empty() && (s.back() & 0xC0) == 0x80) s.pop_back();  // a letter of several bytes goes as a whole
        if (!s.empty()) s.pop_back();
    }
    return s + "..";
}
std::string num(float v, int digits) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.*f", digits, v);
    return b;
}
Color verdictColor(float safety) {
    return safety >= 2 ? col::ok : safety >= 1 ? col::tooltipWarn : col::error;
}
bool has(const std::vector<int>& list, int v) { return std::find(list.begin(), list.end(), v) != list.end(); }

// `cut`: the section plane, when the part is cut open; what lies on its + side is left out.
void tintTris(const std::vector<Triangle3>& tris, const std::vector<int>& list, Color c, float up, const Vector4* cut) {
    for (int k : list) {
        if (k < 0 || k >= (int)tris.size()) continue;
        const Triangle3& t = tris[k];
        auto lift = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(t.normal, up)); };
        const Vector3 in[3] = {lift(t.a), lift(t.b), lift(t.c)};
        if (!cut) { DrawTriangle3D(in[0], in[1], in[2], c); continue; }
        Vector3 out[6];
        int n = 0;
        for (int i = 0; i < 3; i++) {
            const Vector3 p = in[i], q = in[(i + 1) % 3];
            const float dp = p.x * cut->x + p.y * cut->y + p.z * cut->z - cut->w, dq = q.x * cut->x + q.y * cut->y + q.z * cut->z - cut->w;
            if (dp <= 0) out[n++] = p;
            if ((dp <= 0) != (dq <= 0)) out[n++] = Vector3Lerp(p, q, dp / (dp - dq));
        }
        for (int i = 2; i < n; i++) DrawTriangle3D(out[0], out[i - 1], out[i], c);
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
    std::vector<int>   ids;                  // the body that each part is
    std::string        key;
    std::vector<float> amounts;
    // the answers beside stress
    int                kind = 0;
    std::atomic<bool>  second{false};        // past the stress, busy with the study itself
    fea::Modes         modes;
    fea::Buckles       buckles;
    fea::Heat          heat;
    fea::Lighter       lighter;
    fea::Drop          drop;
    std::vector<Triangle3> shape;
};
struct App::StressTrustJob {
    std::atomic<float> progress{0};
    std::atomic<bool>  cancel{false}, done{false};
    std::string        key;
    fea::Trust         trust;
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

// The bodies that are tested and are still there, the first one first (empty when that one is gone).
study::Bodies App::stressBodies() const {
    study::Bodies out;
    auto add = [&](int id, int material) {
        size_t first, end;
        if (bodyRange(m_build, id, first, end)) out.push_back({id, m_doc.bodyName(id), material, first, end});
    };
    add(m_doc.stress.body, m_doc.stress.material);
    if (out.empty()) return out;
    for (const StressPart& p : m_doc.stress.more) add(p.body, p.material);
    return out;
}

bool App::stressTests(int body) const {
    if (body == m_doc.stress.body) return true;
    for (const StressPart& p : m_doc.stress.more) if (p.body == body) return true;
    return false;
}

// The part of the shown answer that a body is, or null.
const fea::PartAnswer* App::stressPartOf(int body) const {
    for (size_t p = 0; p < m_stressIds.size() && p < m_stressResult.parts.size(); p++)
        if (m_stressIds[p] == body) return &m_stressResult.parts[p];
    return nullptr;
}

bool App::stressHidesBody(int id) const {
    if (!stressShown() || !(m_stressDeform || m_section || m_stressView == 6)) return false;
    const fea::PartAnswer* p = stressPartOf(id);
    return p && p->elements > 0;
}

// Puts a body into the study or takes it out again, with what is held and pushed on it.
void App::stressToggleBody(StressStudy& st, int body) const {
    auto drop = [&](auto& items) {
        for (int i = (int)items.size() - 1; i >= 0; i--) {
            auto& f = items[i].faces;
            f.erase(std::remove_if(f.begin(), f.end(), [&](const StressFace& q) { return (q.body < 0 ? st.body : q.body) == body; }), f.end());
            if (f.empty()) items.erase(items.begin() + i);
        }
    };
    auto dropAll = [&] {
        drop(st.holds);
        drop(st.loads);
        drop(st.warm);
        st.probes.erase(std::remove_if(st.probes.begin(), st.probes.end(), [&](const StressFace& q) { return (q.body < 0 ? st.body : q.body) == body; }), st.probes.end());
    };
    for (size_t i = 0; i < st.more.size(); i++)
        if (st.more[i].body == body) { dropAll(); st.more.erase(st.more.begin() + i); return; }
    if (body != st.body) {
        if (st.body < 0) st.body = body;
        else if (st.more.size() < kMostParts - 1) st.more.push_back({body, st.material});
        return;
    }
    if (st.more.empty()) return;
    dropAll();  // the next one takes the first place
    auto own = [&](auto& items) { for (auto& i : items) for (StressFace& f : i.faces) if (f.body == st.more[0].body) f.body = -1; };
    own(st.holds);
    own(st.loads);
    own(st.warm);
    for (StressFace& f : st.probes) if (f.body == st.more[0].body) f.body = -1;
    st.body = st.more[0].body;
    st.material = st.more[0].material;
    st.more.erase(st.more.begin());
}

// Looks the picked faces up on the part as it is now (only when the part or the faces changed). The
// saved points move along with their faces, so the next change starts from where they are.
void App::stressFindFaces() {
    auto keyNow = [&] {
        std::string key = std::to_string(m_buildCount) + "/" + std::to_string(m_doc.stress.body);
        for (const StressPart& p : m_doc.stress.more) key += "+" + std::to_string(p.body);
        auto add = [&](const std::vector<StressFace>& faces) {
            char b[112];
            for (const StressFace& f : faces) {
                std::snprintf(b, sizeof b, ";%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.3f,%d", f.p.x, f.p.y, f.p.z, f.n.x, f.n.y, f.n.z, f.spot, f.body);
                key += b;
            }
            key += "|";
        };
        for (const StressHold& h : m_doc.stress.holds) add(h.faces);
        key += "#";
        for (const StressLoad& l : m_doc.stress.loads) add(l.faces);
        key += "#";
        for (const StressHeat& w : m_doc.stress.warm) add(w.faces);
        return key;
    };
    if (keyNow() == m_stressFoundKey) return;
    m_stressFound = study::findFaces(m_build.tris, stressBodies(), m_doc.stress);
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

// Done with what is held: carry on with what pushes, if there is nothing yet
void App::stressPicked() {
    const StressStudy& s = m_doc.stress;
    const bool on = m_stressPick == 1 && !s.holds.empty() && (s.kind == 3 ? s.warm.empty() : s.kind != 1 && s.loads.empty() && !study::anyWeight(s));
    m_stressPick = 0;
    if (on) stressPick(s.kind == 3 ? 4 : 2, 0, 0);
}

void App::stressClick() {
    if (m_stressHover < 0 || m_stressHover >= (int)m_build.tris.size()) return;
    const int tri = m_stressHover, body = bodyOfTri(m_build, tri);
    if (m_stressPick == 3) {  // a point to read the answer at; a click on one that is there takes it away
        auto& points = m_doc.stress.probes;
        if (!stressTests(body)) { message("That body is not in the study: add it under PARTS"); return; }
        beginChange();
        for (size_t i = 0; i < points.size(); i++)
            if (Vector2Distance(ui::toScreen(points[i].p, m_orbit.camera()), GetMousePosition()) < 9) { points.erase(points.begin() + i); return; }
        if ((int)points.size() >= kMostPoints) { message("8 points is the most: click one to take it away"); return; }
        points.push_back({m_stressHoverAt, m_build.tris[tri].normal, 0, body == m_doc.stress.body ? -1 : body});
        return;
    }
    if (m_stressPick == 5) {  // which bodies are tested
        StressStudy next = m_doc.stress;
        if (body == next.body && next.more.empty()) { message("This is the only part: click another one to test it as well"); return; }
        if (!stressTests(body) && next.more.size() >= kMostParts - 1) { message("20 parts is the most"); return; }
        stressToggleBody(next, body);
        beginChange();
        m_doc.stress = next;
        return;
    }
    if (m_stressPick == 6) {  // where it lands
        if (!stressTests(body)) { message("That body is not in the study: add it under PARTS"); return; }
        beginChange();
        m_doc.stress.dropOn = 6;
        m_doc.stress.dropSpot = {m_stressHoverAt, m_build.tris[tri].normal, 1, body == m_doc.stress.body ? -1 : body};
        m_stressPick = 0;
        return;
    }
    stressFindFaces();
    StressStudy next = m_doc.stress;
    study::Found found = m_stressFound;
    if (next.body < 0 || (next.holds.empty() && next.loads.empty() && next.warm.empty() && next.more.empty())) next.body = body;  // nothing set up yet
    else if (body != next.body && !stressTests(body)) {
        if (next.kind == 4) { message("The lighter shape works on one part at a time"); return; }
        if (next.more.size() >= kMostParts - 1) { message("20 parts is the most"); return; }
        stressToggleBody(next, body);
        message(m_doc.bodyName(body) + " is tested together with the rest now. Take it out again under PARTS");
    }
    const bool hold = m_stressPick == 1, point = m_stressSpot;
    int item = m_stressItem;
    const Triangle3& t = m_build.tris[tri];
    StressFace face = {Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), 1.0f / 3), t.normal, 0, body == next.body ? -1 : body};
    if (point) { face.p = m_stressHoverAt; face.spot = m_stressSpotWide; }

    // takes the clicked face out of one item; true if it was there
    auto takeOut = [&](std::vector<StressFace>& faces, std::vector<std::vector<int>>& tris) {
        for (size_t i = 0; i < faces.size(); i++)
            if (point ? faces[i].spot > 0 && Vector2Distance(ui::toScreen(faces[i].p, m_orbit.camera()), GetMousePosition()) < 9 : has(tris[i], tri)) { faces.erase(faces.begin() + i); tris.erase(tris.begin() + i); return true; }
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
    if (m_stressPick == 4) {  // a warm face may be held or pushed as well
        takeOutAll(next.warm, found.warm, item);
        StressHeat fresh;
        fresh.fixed = m_stressNewKind == 0;
        fresh.amount = fresh.fixed ? 60.0f : 5.0f;
        isNew = add(next.warm, found.warm, fresh);
    } else if (hold) {
        if (!point) {
            takeOutAll(next.loads, found.loads, none);  // a face that is held can't be pushed
            takeOutAll(next.holds, found.holds, item);
        }
        isNew = add(next.holds, found.holds, StressHold{});
    } else {
        if (!point) takeOutAll(next.holds, found.holds, none);
        StressLoad fresh;
        fresh.kind = m_stressNewKind;
        fresh.amount = study::startAmount(m_stressNewKind);
        isNew = add(next.loads, found.loads, fresh);
    }
    beginChange();
    m_doc.stress = next;
    m_stressItem = item;
    if (!isNew) return;  // more faces for the same item: keep picking until Done
    if (hold) return;  // a part is often held in several places: more of them until Done, then comes the force
    if (next.holds.empty()) stressPick(1, 0);
    else if (next.kind == 3 ? next.warm.empty() : next.kind != 1 && next.loads.empty()) stressPick(next.kind == 3 ? 4 : 2, 0, 0);  // after the first held face, carry on with a force
    else m_stressPick = 0;
}

// ---------------------------------------------------------------------------
// Solving (in the background, so the window keeps drawing)
// ---------------------------------------------------------------------------
void App::runStress(bool wait) {
    if (m_stressJob) { m_stressJob->cancel = true; m_stressJob.reset(); }
    m_stressNote.clear();
    const study::Bodies bodies = stressBodies();
    if (bodies.empty()) return;
    fea::Setup s = study::makeSetup(m_doc.stress, m_stressFound, m_build.tris, bodies);
    auto job = std::make_shared<StressJob>();
    for (const study::Body& b : bodies) job->ids.push_back(b.id);
    job->tris = s.tris;
    job->key = m_stressKey;
    job->amounts = study::amounts(m_doc.stress);
    job->kind = m_doc.stress.kind;
    const fea::HeatSetup warm = study::makeHeat(m_doc.stress, m_stressFound, m_build.tris, bodies);
    m_stressJob = job;
    std::thread th([job, warm, study = m_doc.stress, keep = m_doc.stress.keep / 100, s = std::move(s)] {
        fea::Result& r = job->result;
        r = fea::solve(s, &job->progress, &job->cancel);
        if (r.ok && job->kind) {
            job->progress = 0;
            job->second = true;
            std::string wrong;
            if (job->kind == 1) { job->modes = fea::vibration(r, 6, &job->progress, &job->cancel); wrong = job->modes.error; }
            if (job->kind == 2) { job->buckles = fea::buckling(r, 3, &job->progress, &job->cancel); wrong = job->buckles.error; }
            if (job->kind == 3) {
                std::vector<Triangle3> places = s.tris;
                places.insert(places.end(), s.spots.begin(), s.spots.end());
                job->heat = fea::heat(r, places, warm, &job->cancel);
                wrong = job->heat.error;
                if (job->heat.ok) {
                    r.nodeTemp = job->heat.temp;
                    if (fea::addHeatStress(r, job->heat, warm, &job->progress, &job->cancel)) fea::combine(r, job->amounts);
                    else wrong = "Could not work out the stress from the heat";
                }
            }
            if (job->kind == 5) {
                job->drop = fea::drop(r, study::dropWay(study, fea::weightMiddle(r)), study.dropHigh, &job->progress, &job->cancel);
                wrong = job->drop.error;
            }
            if (job->kind == 4) {
                job->lighter = fea::lighter(r, job->amounts, keep, &job->progress, &job->cancel);
                wrong = job->lighter.error;
                if (job->lighter.ok) job->shape = fea::lighterShape(r, job->lighter, s.tris);
            }
            if (!wrong.empty()) { r.ok = false; r.error = wrong; }
        }
        job->done = true;
    });
    if (wait) th.join();
    else th.detach();  // the job is shared: it may finish after the panel (or the app) let go of it
}

// The way of shaking or buckling with number k in the view, swinging.
void App::stressShowShape(int k) {
    const int n = m_doc.stress.kind == 1 ? (int)m_modes.modes.size() : m_doc.stress.kind == 2 ? (int)m_buckles.modes.size() : 0;
    if (k < 0 || k >= n) return;
    m_stressShape = k;
    fea::showShape(m_stressResult, m_doc.stress.kind == 1 ? m_modes.modes[k].shape : m_buckles.modes[k].shape);
    m_stressCutKey.clear();
}

void App::stressCheckTrust(bool wait) {
    const study::Bodies bodies = stressBodies();
    if (!stressSolved() || bodies.empty()) return;
    auto job = std::make_shared<StressTrustJob>();
    job->key = m_stressKey;
    for (float v : m_stressAmounts) job->key += "/" + std::to_string(v);
    fea::Setup s = study::makeSetup(m_doc.stress, m_stressFound, m_build.tris, bodies);
    fea::Result now;  // only what the comparison looks at
    now.ok = true;
    now.elements = m_stressResult.elements;
    now.h = m_stressResult.h;
    now.maxDisp = m_stressResult.maxDisp;
    now.maxStress = m_stressResult.maxStress;
    m_trustJob = job;
    std::thread th([job, now, s = std::move(s)] {
        job->trust = fea::trust(s, now, &job->progress, &job->cancel);
        job->done = true;
    });
    if (wait) th.join();
    else th.detach();
}

// The lighter shape becomes a body of its own, beside the one it was made from.
void App::lighterToBody() {
    if (m_lighterTris.empty()) return;
    beginChange();
    Feature f;
    f.id = m_doc.nextId++;
    f.type = FeatureType::Import;
    f.name = m_doc.newName(f.type);
    std::vector<float> verts;
    std::vector<uint32_t> tris;
    std::map<std::tuple<float, float, float>, uint32_t> seen;
    for (const Triangle3& t : m_lighterTris)
        for (Vector3 p : {t.a, t.b, t.c}) {
            auto [it, fresh] = seen.try_emplace({p.x, p.y, p.z}, (uint32_t)(verts.size() / 3));
            if (fresh) verts.insert(verts.end(), {p.x, -p.z, p.y});  // meshes are kept Z up
            tris.push_back(it->second);
        }
    f.meshVerts = std::move(verts);
    f.meshTris = std::move(tris);
    f.meshFile = "Lighter shape";
    f.meshPlace = false;
    f.body = maxBody(-1) + 1;
    const int from = m_doc.stress.body;
    addFeature(f);
    // the part keeps only what is inside it: taking this step off the timeline gives the whole part back
    Feature cut;
    cut.id = m_doc.nextId++;
    cut.type = FeatureType::Combine;
    cut.name = m_doc.newName(cut.type);
    cut.combineOp = 2;
    cut.body = from;
    cut.sourceId = f.body;
    addFeature(cut);
    m_doc.stress.kind = 0;  // straight on to the ordinary study, which now tests the real new part
    rebuild();
    message("The part has its lighter shape. Suppress the last step in the timeline to get the whole part back");
}

void App::stressAuto() {
    // the two ends of the first body along its longest side: held at one end, pushed down at the other
    m_stressAutoPending = false;
    m_stressOpen = true;
    m_stressPick = 0;
    m_designTab = 2;
    auto startView = [&](int kind) {
        static const int views[] = {1, 3, 3, 5, 6, 1};
        if (kind) m_stressView = views[kind];
        m_stressDeform |= kind == 1 || kind == 2;
    };
    if (m_build.empty || m_build.bodyIds.empty() || m_doc.stress.used()) { startView(m_doc.stress.kind); return; }  // a saved study is used as it is
    StressStudy& st = m_doc.stress;
    st.body = m_build.bodyIds[0];
    st.kind = m_scriptKind;
    startView(st.kind);
    size_t first = 0, end = 0;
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
    if (st.kind == 2) st.loads[0].dir = 0;
    if (st.kind == 3) { st.loads.clear(); st.warm = {StressHeat{true, {face(maxT)}, 60}}; }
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
    if (m_stressPick && m_stressPick != 3 && m_stressPick < 5 && m_stressItem > (int)(m_stressPick == 1 ? st.holds.size() : m_stressPick == 4 ? st.warm.size() : st.loads.size())) m_stressPick = 0;  // undone meanwhile
    size_t first, end;
    const bool there = stressBody(first, end);
    const int kind = st.kind;
    const bool pushed = !st.loads.empty() || study::anyWeight(st);
    if (kind == 5 && st.body < 0 && !m_build.bodyIds.empty()) st.body = m_build.bodyIds[0];  // nothing to click first
    const bool picked = kind == 5 ? st.body >= 0 : !st.holds.empty() && (kind == 1 || (kind == 3 ? !st.warm.empty() : pushed));
    const bool many = !st.more.empty(), partList = many || m_build.bodyIds.size() > 1;
    const bool ready = picked && there && (kind == 5 || !m_stressFound.lost) && !(many && kind == 4);

    if (m_stressKind != kind) {  // another study, chosen in the list or by undo: start with its own picture
        static const int startView[] = {1, 3, 3, 5, 6, 1};
        if (m_stressKind >= 0) {
            m_stressView = startView[kind];
            m_stressDeform = m_stressPlay = kind == 1 || kind == 2;
        }
        m_stressKind = kind;
        m_stressShape = 0;
    }

    // anything that changes the answer (apart from the sizes of the loads) starts a new solve
    std::string key;
    if (ready) {
        key = "k" + std::to_string(kind) + "/" + m_stressFoundKey + "/" + std::to_string(st.material) + "/" + std::to_string(st.detail) + (study::anyWeight(st) ? "w" : "");
        char print[64];  // how it is printed
        std::snprintf(print, sizeof print, "p%d/%.3f/%.3f", st.layers, st.infill, st.walls);
        bool printed = fea::materials()[st.material].layer > 0;
        for (const StressPart& p : st.more) {
            key += "m" + std::to_string(p.material);
            printed |= fea::materials()[p.material].layer > 0;
        }
        if (printed) key += print;
        if (many) key += "j" + std::to_string(st.join);
        for (const StressHold& h : st.holds) key += "h" + std::to_string(h.kind);
        if (study::touching(st)) {  // what presses where depends on every size
            char more[64];
            std::snprintf(more, sizeof more, "t%d/%.4f", st.touch, st.grip);
            key += more;
            for (const StressTouch& t : st.touches) key += "," + std::to_string(t.a) + "-" + std::to_string(t.b) + "=" + std::to_string(t.how);
            for (const StressHold& h : st.holds) key += "s" + std::to_string(h.tight) + (h.turned ? "r" : "");
            for (int c = 0; c < std::max(1, (int)st.cases.size()); c++)
                for (float v : study::amounts(study::openCase(st, c))) key += "/" + std::to_string(v);
        }
        for (const StressLoad& l : st.loads) key += "l" + std::to_string(l.kind) + (l.kind == 0 ? "d" + std::to_string(l.dir) : "");
        for (const StressLoad& l : st.loads)
            if (l.kind == 0 && l.dir == 8) { std::snprintf(print, sizeof print, "v%.4g,%.4g,%.4g", l.way.x, l.way.y, l.way.z); key += print; }
    }
    if (ready && (kind == 2 || kind == 4))  // here the sizes of the loads matter for more than adding up
        for (float v : study::amounts(st)) key += "/" + std::to_string(v);
    if (ready && kind == 5) {
        char fall[96];
        std::snprintf(fall, sizeof fall, "drop%.4g/%d/%.3f,%.3f,%.3f", st.dropHigh, st.dropOn, st.dropSpot.p.x, st.dropSpot.p.y, st.dropSpot.p.z);
        key += fall;
    }
    if (ready && kind == 4) key += "keep" + std::to_string(st.keep);
    if (ready && kind == 3) {
        key += "air" + std::to_string(st.air) + "/" + std::to_string(st.cooling);
        for (const StressHeat& q : st.warm) key += (q.fixed ? "t" : "w") + std::to_string(q.amount);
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
            m_stressIds = m_stressJob->ids;
            m_stressResultKey = m_stressJob->key;
            m_stressAmounts = m_stressJob->amounts;
            m_modes = std::move(m_stressJob->modes);
            m_buckles = std::move(m_stressJob->buckles);
            m_heat = std::move(m_stressJob->heat);
            m_lighter = std::move(m_stressJob->lighter);
            m_drop = std::move(m_stressJob->drop);
            m_lighterTris = std::move(m_stressJob->shape);
            m_stressCutKey.clear();
            if (kind == 1 || kind == 2) stressShowShape(std::max(0, std::min(m_stressShape, (int)(kind == 1 ? m_modes.modes.size() : m_buckles.modes.size()) - 1)));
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
    if (solved && !st.cases.empty() && (kind == 0 || kind == 3)) {
        std::string ck = m_stressKey;
        for (int c = 0; c < (int)st.cases.size(); c++)
            for (float v : study::amounts(study::openCase(st, c))) { ck += "/"; ck += std::to_string(v); }
        if (ck != m_stressCasesKey) { m_stressCasesKey = ck; m_stressCases = study::tryCases(st, R); }
    } else {
        m_stressCases.clear();
        m_stressCasesKey.clear();
    }

    if (m_trustJob && m_trustJob->done) { m_trust = m_trustJob->trust; m_trustKey = m_trustJob->key; m_trustJob.reset(); }

    // face under the mouse while picking
    int hover = -1;
    if (m_stressPick && m_mode == Mode::Model && mouseInViewport()) {
        Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
        const Vector4 plane = sectionPlane();
        float best = 1e30f;
        for (size_t b = 0; b < m_build.bodyIds.size() && b < m_build.bodyTris.size(); b++) {
            if (m_hiddenBodies.count(m_build.bodyIds[b])) continue;
            for (size_t k = m_build.bodyTris[b].first; k < m_build.bodyTris[b].second; k++) {
                const Triangle3& t = m_build.tris[k];
                RayCollision c = GetRayCollisionTriangle(ray, t.a, t.b, t.c);
                if (!c.hit) c = GetRayCollisionTriangle(ray, t.a, t.c, t.b);
                if (c.hit && m_section && c.point.x * plane.x + c.point.y * plane.y + c.point.z * plane.z > plane.w) continue;  // cut away
                if (c.hit && c.distance < best) { best = c.distance; hover = (int)k; m_stressHoverAt = c.point; }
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
    m_stressSnap = "";
    if (hover >= 0 && (m_stressPick == 3 || m_stressPick == 6 || (m_stressSpot && m_stressPick != 5))) {  // points jump to corners and the middle of the face
        const Vector2 mouse = GetMousePosition();
        float close = 8;
        auto to = [&](Vector3 p, const char* name) {
            const float d = Vector2Distance(ui::toScreen(p, m_orbit.camera()), mouse);
            if (d < close) { close = d; m_stressHoverAt = p; m_stressSnap = name; }
        };
        for (size_t v = 0; v < m_build.vertices.size(); v++) {
            const Vector3 p = m_build.vertices[v];
            if (Vector2Distance(ui::toScreen(p, m_orbit.camera()), mouse) >= close) continue;
            for (int k : m_stressHoverFace)
                if (fea::pointTriangle(p, m_build.tris[k]) < 1e-3f) { to(p, "corner"); break; }
        }
        const Vector3 middle = study::faceMiddle(m_build.tris, m_stressHoverFace);
        for (int k : m_stressHoverFace)
            if (fea::pointTriangle(middle, m_build.tris[k]) < 1e-3f) { to(middle, "middle"); break; }
    }

    // ---- layout ----
    const float w = 400, rowH = 28;
    const Rectangle cube = cubeRect();
    bool plastic = fea::materials()[std::clamp(st.material, 0, (int)fea::materials().size() - 1)].layer > 0;
    for (const StressPart& p : st.more) plastic |= fea::materials()[p.material].layer > 0;
    // How the parts meet: the joints of the answer, the hardest first, or without one those that were set by hand
    struct Meeting { int a, b; const fea::Joint* joint; };
    std::vector<Meeting> meetings;
    if (solved && kind == 0) {
        for (const fea::Joint& j : R.joints)
            if (j.a < (int)m_stressIds.size() && j.b < (int)m_stressIds.size()) meetings.push_back({m_stressIds[j.a], m_stressIds[j.b], &j});
        std::stable_sort(meetings.begin(), meetings.end(), [](const Meeting& a, const Meeting& b) { return a.joint->worst > b.joint->worst; });
    } else if (kind == 0 && many)
        for (const StressTouch& t : st.touches) if (stressTests(t.a) && stressTests(t.b)) meetings.push_back({t.a, t.b, nullptr});
    int jointRows = std::min(3, (int)meetings.size());
    const int screwRows = solved && kind == 0 ? std::min(3, (int)R.screws.size()) : 0;
    const bool meetRow = kind == 0 && (many || study::touching(st));
    float rest = 40 + 30 + 30 + 32 + (partList ? 30 : 0) + (jointRows ? 26 * jointRows + 6 : 0) + (screwRows ? 22 * screwRows + 6 : 0) + (meetRow ? 32 : 0) + (plastic ? 32 : 0) + 34 + (kind == 4 ? 32 : kind == 3 ? 62 : 0) + (kind == 1 ? -30 : kind == 5 ? st.dropOn == 6 ? 30 : 0 : 0) +
                       (!solved ? 0 : kind == 0 ? 250 : kind == 1 ? 92 + 24 * (int)m_modes.modes.size() : kind == 2 ? 142 : kind == 3 ? 214 : kind == 5 ? 262 : 150);  // all but the rows of the lists
    int rows = kind == 5 ? 0 : (int)std::max<size_t>(1, st.holds.size()) + (kind == 1 ? 0 : (int)std::max<size_t>(1, st.loads.size()));
    if (many) rows += 1 + (int)st.more.size();
    const bool cases = kind != 1 && kind != 5 && !st.cases.empty();
    if (cases) rows += 2;
    if (kind == 3) for (const StressHeat& q : st.warm) rows += onePoint(q.faces);
    if (kind == 3) rows += (int)std::max<size_t>(1, st.warm.size());
    if (kind != 1 && kind != 5) for (const StressLoad& l : st.loads) rows += (l.kind == 0 && l.dir == 8) + onePoint(l.faces);  // its direction and place have rows of their own
    if (kind != 5) for (const StressHold& h : st.holds) rows += onePoint(h.faces);
    const Vector2 corner = sidePanel(w, true);
    float x = corner.x, y = corner.y;
    if (ui::screenH() - kStatusH - 8 - y < rest + std::min(rows, 4) * rowH + 18) {  // a low window: beside the view cube
        x = cube.x - w - 10;
        y = kToolbarH + 10;
        m_sideLeft = std::min(m_sideLeft, x);
    }
    const float room = ui::screenH() - kStatusH - 8 - y;
    while (jointRows && rest + std::min(rows, 3) * rowH + 18 > room) { jointRows--; rest -= jointRows ? 26 : 32; }  // (they are in the report too)
    int fit = std::clamp((int)((room - rest - (rows * rowH > room - rest ? 18 : 0)) / rowH), std::min(2, rows), rows);
    // even two rows don't fit: then all of the panel scrolls, under its top line
    const bool low = rest + fit * rowH + (fit < rows ? 18 : 0) > room;
    if (low) fit = rows;
    const float all = rest + fit * rowH + (fit < rows ? 18 : 0), over = low ? all - room : 0;
    const Rectangle r = {x, y, w, all - over};
    m_stressRect = r;
    DrawRectangleRec(r, col::overlay);
    DrawRectangleRec({x, y, w, 34}, col::title);
    DrawRectangleRec({x, y + 34, w, 1}, col::border);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    const Vector2 mp = GetMousePosition();
    if (CheckCollisionPointRec(mp, r)) {
        m_mouseUsed = true;
        float wheel = GetMouseWheelMove();
        if (low) m_stressShift -= wheel * 44;
        else if (wheel != 0) m_stressScroll -= wheel > 0 ? 1 : -1;
    }
    m_stressScroll = std::clamp(m_stressScroll, 0, rows - fit);
    m_stressShift = std::clamp(m_stressShift, 0.0f, over);
    const bool edit = m_mode == Mode::Model && !m_build.empty;  // not while a feature's own dialog is open
    auto tip = [&](int id, Rectangle a, const char* title, const char* body) {
        if (CheckCollisionPointRec(GetMousePosition(), a)) setTip(id, a, title, body);
    };

    {
        static const std::vector<std::string> kinds = {"Stress", "Vibration", "Buckling", "Heat", "Lighter shape", "Drop"};
        Rectangle kb = {x + 8, y + 6, 150, 24};
        int k = edit ? dropAt("stress kind", kb, kinds, kind) : kind;
        if (!edit) txt(kinds[kind] + " study", x + 8, y + 9, 16, col::text, Weight::Bold);
        tip(1933, kb, "What to work out", "Stress: does it hold, and for how many times?\nVibration: which speeds make it shake?\nBuckling: do thin parts give way sideways?\nHeat: how warm does it get, and does that strain it?\nLighter shape: which material does no work?\nDrop: does it survive a fall on a hard floor?");
        if (k != kind) {
            beginChange();
            st.kind = k;
            m_stressPick = 0;
            m_section = false;
            return;
        }
    }
    if (closeButton({x + w - 28, y + 6, 20, 24})) { openStress(false); return; }
    Rectangle rep = {x + w - 110, y + 6, 76, 24};
    if (button(rep, "Report...", false, solved && kind != 4)) exportStressReport();
    static const char* const about[] = {
        "A PDF with pictures from all sides and cut open, the\nweakest spots close up, what every load does, and how\nother materials and print directions would do.",
        "A PDF with pictures of every way it shakes, the speeds\nto stay away from, and other materials.",
        "A PDF with pictures of how it gives way, how big the\nloads may get, and other materials.",
        "A PDF with how warm it gets from all sides and inside,\nthe stress from it, and which materials stay hard.",
        "Press Use this shape first: the report is about\nthe finished part.",
        "A PDF with pictures from all sides and cut open,\nthe weakest spots, and how other materials and\nprint directions would do."};
    tip(1900, rep, "Report", about[kind]);

    const float lx = x + 10;
    float ly = y + 40 - m_stressShift;
    struct Clip {  // over also when the panel is left early
        App& app;
        ~Clip() { app.unclipPanel(); }
    } clip{*this};
    if (low) {
        const float space = r.height - 36, h = space * space / (space + over);
        DrawRectangleRec({x + w - 4, y + 35 + (space - h) * m_stressShift / over, 3, h}, col::faint);
        clipPanel({x + 1, y + 35, w - 5, space});
    }
    // Changes wait until the rows are drawn: they may take a row away
    StressStudy next = st;
    bool changed = false;
    int at = 0;  // row number, for scrolling
    auto visible = [&] { int n = at++; return n >= m_stressScroll && n < m_stressScroll + fit; };

    // one row: colour, name, faces button, what is special, x
    auto itemRow = [&](int which, int i, const std::string& name, const std::vector<StressFace>& places, bool lost, Color tint) {
        const size_t faces = places.size();
        const bool picking = m_stressPick == which && m_stressItem == i;
        if (picking) DrawRectangleRec({x + 1, ly - 2, w - 2, rowH}, Fade(col::accent, 0.18f));
        DrawRectangle((int)lx, (int)ly + 7, 10, 10, Color{tint.r, tint.g, tint.b, 255});
        txt(name, lx + 16, ly + 3, 15, lost ? col::error : col::text);
        std::string label = picking ? (faces ? "Done" : "Click...") : lost ? "Lost" : study::facesText(places).size() > 9 ? std::to_string(faces) + " places" : study::facesText(places);
        Rectangle b = {lx + 92, ly, 62, 24};
        if (button(b, label.c_str(), picking, edit)) { if (picking) stressPicked(); else stressPick(which, i); }
        tip(1901, b, lost ? "This face is gone" : "Faces", lost ? "The part changed and the face could not be found again.\nClick here, then click the face to use instead."
                                                               : "Click here, then click faces in the view to add them\nor take them away.");
    };
    // where a single point is, and how wide
    auto pointRow = [&](std::vector<StressFace>& mine, std::vector<StressFace>& copy, int id) {
        if (!onePoint(mine) || !visible()) return;
        static const char* axis[] = {"X", "Y", "Z"};
        txt("at", lx + 16, ly + 4, 14, col::subtle);
        for (int k = 0; k < 4; k++) {
            Rectangle f = {k < 3 ? lx + 50 + k * 78.0f : lx + 312, ly, k < 3 ? 56.0f : 40.0f, 24};
            txt(k < 3 ? axis[k] : "Wide", f.x - (k < 3 ? 13 : 32), ly + 4, 14, col::subtle);
            const Vector3 p = toUser(mine[0].p);
            float v = k == 0 ? p.x : k == 1 ? p.y : k == 2 ? p.z : mine[0].spot;
            if (edit && !changed) {
                if (numberField(id + k, f, v)) {
                    if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                    m_dirty = true;
                    if (k == 3) mine[0].spot = std::clamp(v, 0.1f, 1e4f);
                    else {
                        Vector3 to = p;
                        (k == 0 ? to.x : k == 1 ? to.y : to.z) = v;
                        size_t f0 = first, f1 = end;
                        if (mine[0].body >= 0) bodyRange(m_build, mine[0].body, f0, f1);
                        study::putOnFace(m_build.tris, f0, f1, mine[0], fromUser(to));
                    }
                    copy = mine;
                }
                m_hasPendingExpr = false;
            } else txt(study::num3(v), f.x + 7, ly + 4, 15, col::text);
            tip(1930, f, k < 3 ? "Where the point is" : "How wide", k < 3 ? "In mm, Z is up. It stays on the face you clicked:\noutside it, the closest place on the face is used."
                                                                    : "The point is a small round place, like a fingertip or a\nscrew head. A smaller one gives higher stress right there.");
        }
        txt("mm", lx + 356, ly + 4, 14, col::subtle);
        ly += rowH;
    };
    auto removeButton = [&] { return closeButton({x + w - 28, ly, 20, 24}, edit); };
    auto header = [&](const char* name) { txt(name, lx, ly + 4, 14, col::subtle, Weight::Bold); };
    auto empty = [&](int which, const char* text) {
        if (!visible()) return;
        const bool picking = m_stressPick == which;
        if (picking) DrawRectangleRec({x + 1, ly - 2, w - 2, rowH}, Fade(col::accent, 0.18f));
        txt(text, lx + 16, ly + 3, 14, picking ? col::text : col::subtle);
        ly += rowH;
    };

    std::vector<int> materialOrder;  // printed plastics first, then metals
    std::vector<std::string> materialNames;
    for (int metal = 0; metal < 2; metal++)
        for (int m = 0; m < (int)fea::materials().size(); m++)
            if ((fea::materials()[m].layer <= 0) == (metal == 1)) { materialOrder.push_back(m); materialNames.push_back(fea::materials()[m].name); }
    auto materialList = [&](const char* id, Rectangle at, int now) {
        if (!edit) { txt(fea::materials()[now].name, at.x + 8, at.y + 3, 15, col::text); return now; }
        const int row = (int)(std::find(materialOrder.begin(), materialOrder.end(), now) - materialOrder.begin());
        return materialOrder[dropAt(id, at, materialNames, row)];
    };
    auto materialTip = [&](Rectangle at, int m) {
        const fea::Material& mt = fea::materials()[m];
        char about[160];
        std::snprintf(about, sizeof about, "Gives way at %.0f MPa, stiffness %.0f MPa.", mt.yield, mt.E);
        std::string more = about;
        if (mt.layer > 0) { std::snprintf(about, sizeof about, "\nThe bond between layers takes about %.0f%% of that.", mt.layer * 100); more += about; }
        tip(1920, at, mt.name, more.c_str());
    };

    if (partList) {
        header("PARTS");
        if (!many) txt(st.body >= 0 && there ? "only " + shorten(m_doc.bodyName(st.body), 150, 14) : "the first body you click", lx + 58, ly + 4, 14, col::subtle);
        Rectangle all = {x + w - 44, ly, 36, 24}, one = {x + w - 116, ly, 68, 24};
        if (button(one, m_stressPick == 5 ? "Done" : "+ Part", m_stressPick == 5, edit && kind != 4)) { if (m_stressPick == 5) m_stressPick = 0; else stressPick(5, 0); }
        tip(2360, one, "More parts", kind == 4 ? "The lighter shape works on one part at a time." : "Click the parts to test together with this one, or click\none again to take it out. Parts that touch are glued.");
        if (button(all, "All", false, edit && kind != 4)) {
            for (int b : m_build.bodyIds)
                if (!m_hiddenBodies.count(b) && b != next.body && std::none_of(next.more.begin(), next.more.end(), [&](const StressPart& p) { return p.body == b; })) stressToggleBody(next, b);
            changed = next.more.size() != st.more.size() || next.body != st.body;
        }
        tip(2361, all, "All parts", "Tests every body that is shown.");
        ly += 30;
        for (int i = -1; many && i < (int)st.more.size(); i++) {
            if (!visible()) continue;
            const int body = i < 0 ? st.body : st.more[i].body, now = i < 0 ? st.material : st.more[i].material;
            size_t f, e;
            const bool exists = bodyRange(m_build, body, f, e);
            txt(shorten(m_doc.bodyName(body), 112, 14), lx, ly + 3, 15, exists ? col::text : col::error);
            Rectangle mr = {lx + 118, ly, 104, 24};
            const int m = materialList(("stress material " + std::to_string(i)).c_str(), mr, now);
            materialTip(mr, now);
            if (m != now) { (i < 0 ? next.material : next.more[i].material) = m; changed = true; }
            const fea::PartAnswer* p = solved ? stressPartOf(body) : nullptr;
            Rectangle say = {lx + 230, ly, 130, 24};
            if (!exists) txt("gone from the design", say.x, ly + 4, 14, col::error);
            else if (p && !p->elements) {
                txt(p->gap >= 0 ? "loose, " + study::shortNum(p->gap) + " mm off" : "loose: left out", say.x, ly + 4, 14, verdictColor(1));
                tip(2362, say, "Not joined", "It touches nothing that is held, so it is left out.\nMove it closer, or raise Joined within.");
            } else if (p && kind != 1) txt("safety " + study::factorText(p->safety), say.x, ly + 4, 14, verdictColor(p->safety));
            if (removeButton()) { next = st; stressToggleBody(next, body); changed = true; }
            ly += rowH;
        }
    }

    if (kind == 5) {
        header("DROP");
        ly += 26;
        txt("From", lx, ly + 3, 15, col::text);
        Rectangle f = {lx + 40, ly, 56, 24}, b = {lx + 228, ly, 152, 24};
        float high = st.dropHigh / 1000;
        if (edit && !changed) {
            if (numberField(10030, f, high)) {
                if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                m_dirty = true;
                st.dropHigh = next.dropHigh = std::clamp(high * 1000, 1.0f, 1e6f);
            }
            m_hasPendingExpr = false;
        } else txt(study::num3(high), f.x + 7, ly + 4, 15, col::text);
        txt("m", lx + 100, ly + 4, 14, col::subtle);
        tip(10030, f, "From", "How high it falls from. A table is about 0.75 m,\nout of a hand 1 to 1.5 m.");
        txt("Lands on", lx + 164, ly + 3, 15, col::text);
        if (edit) {
            const int on = dropAt("stress drop", b, study::dropSides, st.dropOn);
            if (on != st.dropOn) {
                if (on == 6) stressPick(6, 0);
                else { next.dropOn = on; m_stressPick = 0; changed = true; }
            }
        } else txt(study::dropSides[st.dropOn], b.x + 8, ly + 4, 15, col::text);
        tip(10031, b, "Lands on", "Flat on one side, or on a corner, an edge or any other\nplace that you click. Corners are often the worst.\nThe floor is as hard as concrete.");
        ly += 30;
        if (st.dropOn == 6) {
            Vector3 p = toUser(st.dropSpot.p);
            for (float* v : {&p.x, &p.y, &p.z}) if (std::fabs(*v) < 5e-4f) *v = 0;
            char at[96];
            std::snprintf(at, sizeof at, "at  X %.4g   Y %.4g   Z %.4g mm", p.x, p.y, p.z);
            txt(at, lx + 16, ly + 3, 14, col::subtle);
            Rectangle pb = {b.x, ly, 152, 24};
            if (button(pb, m_stressPick == 6 ? "Click..." : "Pick another", m_stressPick == 6, edit)) { if (m_stressPick == 6) m_stressPick = 0; else stressPick(6, 0); }
            ly += 30;
        }
    } else {
    header("HELD");
    Rectangle plus = {x + w - 70, ly, 62, 24};
    if (button(plus, "+ Held", m_stressPick == 1 && m_stressItem == (int)st.holds.size(), edit && (int)st.holds.size() < kMostHolds)) stressPick(1, (int)st.holds.size());
    tip(1902, plus, "Held face", "Click a face or a point that is bolted, glued or clamped.");
    ly += 30;
    if (st.holds.empty()) empty(1, m_stressPick == 1 ? "Click where it is bolted or glued down" : "Nothing is held yet");
    for (int i = 0; i < (int)st.holds.size(); i++) {
        if (!visible()) continue;
        const StressHold& hd = st.holds[i];
        bool lost = false;
        for (const auto& f : m_stressFound.holds[i]) lost |= f.empty();
        itemRow(1, i, study::holdName(st, i), hd.faces, lost, hd.kind ? kSlideTint : kFixedTint);
        {
            static const std::vector<std::string> hows = {"Fixed", "Slides", "Leans", "Screw"};
            static const char* what[] = {"Can't move at all: bolted, glued or clamped.", "Held square to the face, free to slide along it.\nOn a round hole: a pin or bearing, free to turn.",
                                         "Only rests on something hard, like a floor or a wall.\nIt can lift off, and slide when the push beats the friction.",
                                         "A screw through each hole you click. It pulls the part\nagainst what is behind: the next part, or a wall.\nThe rest can lift off."};
            Rectangle b = {lx + 160, ly, 86, 24};
            if (edit) {
                const int how = dropAt(("stress hold " + std::to_string(i)).c_str(), b, hows, hd.kind);
                if (how != hd.kind) {
                    next.holds[i].kind = how;
                    Vector3 at, dir;
                    float radius = 0;
                    if (how == 3 && hd.tight == 0 && !m_stressFound.holds[i].empty() && !m_stressFound.holds[i][0].empty() &&
                        fea::faceAxis(m_stressFound.from(m_build.tris), m_stressFound.holds[i][0], at, dir, radius) && radius > 0) next.holds[i].tight = study::startTight(radius);
                    changed = true;
                }
            } else txt(hows[hd.kind], b.x + 8, ly + 4, 15, col::text);
            tip(10010 + hd.kind, b, hows[hd.kind].c_str(), what[hd.kind]);
            if (hd.kind == 3) {
                Rectangle f = {lx + 252, ly, 48, 24}, turn = {lx + 318, ly, 42, 24};
                if (edit && !changed) {
                    float v = hd.tight;
                    if (numberField(10010 + i, f, v)) {
                        if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                        m_dirty = true;
                        st.holds[i].tight = next.holds[i].tight = std::clamp(v, 0.0f, 1e6f);
                    }
                    m_hasPendingExpr = false;
                } else txt(study::num3(hd.tight), f.x + 7, ly + 4, 15, col::text);
                txt("N", lx + 304, ly + 4, 14, col::subtle);
                tip(10014, f, "Tightened with", "How hard the screw presses the parts together before\nanything pushes. By hand: an M3 about 180 N,\nan M5 about 500 N. 0 = only just touching.");
                if (button(turn, "Turn", hd.turned, edit)) { next.holds[i].turned = !hd.turned; changed = true; }
                tip(10015, turn, "Turn", "Puts the head of the screw at the other end.");
            }
        }
        if (removeButton()) { next.holds.erase(next.holds.begin() + i); changed = true; }
        ly += rowH;
        if (!changed) pointRow(st.holds[i].faces, next.holds[i].faces, 2360 + i * 4);
    }
    }

    if (kind != 1 && kind != 5) {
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
        Rectangle cb = {lx + 50, ly, 56, 24};
        if (button(cb, "+ Case", false, edit && (int)st.cases.size() < study::kMostCases)) { study::addCase(next); changed = true; }
        tip(10000, cb, "Load case", "One more situation the part has to stand, like hanging full\nand being pushed from the side. The loads are the same,\nwith other sizes. It starts as a copy of this one.");
        ly += 30;
        if (cases && visible()) {  // one tab per case, with its safety factor
            const float wide = (w - 20) / st.cases.size();
            for (int c = 0; c < (int)st.cases.size(); c++) {
                Rectangle b = {lx + c * wide, ly, wide - 4, 24};
                const bool open = c == st.caseAt, known = c < (int)m_stressCases.size();
                const std::string sf = known ? study::factorText(m_stressCases[c].safety) : "";
                const float room = b.width - 14 - (known ? ui::textWidth(sf, 14, Weight::Bold) + 6 : 0);
                if (button(b, "", open, edit) && !open) { next = study::openCase(st, c); changed = true; }
                txt(shorten(st.cases[c].name, room, 14), b.x + 7, ly + 4, 14, open ? col::onAccent : col::text);
                if (known) {
                    const float tw = ui::textWidth(sf, 14, Weight::Bold);
                    if (open) DrawRectangleRec({b.x + b.width - tw - 11, ly + 3, tw + 8, 18}, col::overlay);
                    txt(sf, b.x + b.width - tw - 7, ly + 4, 14, verdictColor(m_stressCases[c].safety), Weight::Bold);
                }
                tip(10001 + c, b, st.cases[c].name.c_str(), known ? "Click to look at this case. The number is its safety factor." : "Click to look at this case.");
            }
            ly += rowH;
        }
        if (cases && visible()) {
            txt("Name", lx + 16, ly + 4, 14, col::subtle);
            Rectangle nf = {lx + 50, ly, 190, 24};
            if (edit && !changed) {
                std::string name = st.cases[st.caseAt].name;
                if (textField(10000, nf, name)) {
                    if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                    m_dirty = true;
                    st.cases[st.caseAt].name = next.cases[next.caseAt].name = name.substr(0, 40);
                }
            } else txt(shorten(st.cases[st.caseAt].name, nf.width - 14, 15), nf.x + 7, ly + 4, 15, col::text);
            txt("0 = not in this case", lx + 250, ly + 4, 14, col::subtle);
            if (removeButton()) { study::removeCase(next, next.caseAt); changed = true; m_focusField = -1; }
            ly += rowH;
        }
        if (st.loads.empty()) empty(2, m_stressPick == 2 ? "Click where it works" : st.weight ? "Only its own weight" : "Nothing pushes yet");
        for (int i = 0; i < (int)st.loads.size(); i++) {
            if (!visible()) continue;
            const StressLoad& ld = st.loads[i];
            bool lost = false;
            for (const auto& f : m_stressFound.loads[i]) lost |= f.empty();
            itemRow(2, i, study::loadName(st, i), ld.faces, lost, kLoadTint);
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
            Rectangle db = {x + w - 126, ly, 94, 24};
            std::vector<std::string> ways;
            auto listed = [&](int k) { return ld.kind == 0 && (k == 6 || k == 7) ? 13 - k : k; };  // +Y before -Y, saved the other way round
            for (int k = 0; k < study::dirCount(ld.kind); k++) ways.push_back(study::dirName(ld.kind, listed(k)));
            if (edit) {
                int dir = listed(dropAt(("stress way " + std::to_string(i)).c_str(), db, ways, listed(ld.dir)));
                if (dir != ld.dir) { next.loads[i].dir = dir; changed = true; }
            } else txt(ways[listed(ld.dir)], db.x + 8, ly + 4, 14, col::text);
            tip(1910, db, "Direction", ld.kind == 0 ? "Into the face, out of it, along X, Y or Z, or your own way."
                                     : ld.kind == 1 ? "Pressing in or sucking out." : "Seen from outside the face.");
            if (removeButton()) { next.loads.erase(next.loads.begin() + i); changed = true; }
            ly += rowH;
            if (!changed) pointRow(st.loads[i].faces, next.loads[i].faces, 2384 + i * 4);
            if (ld.kind != 0 || ld.dir != 8 || !visible()) continue;
            txt("points along", lx + 16, ly + 4, 14, col::subtle);
            Vector3 way = toUser(st.loads[i].way);
            float* part[3] = {&way.x, &way.y, &way.z};
            for (int k = 0; k < 3 && !changed; k++) {
                static const char* axis[] = {"X", "Y", "Z"};
                Rectangle f = {lx + 122 + k * 88.0f, ly, 62, 24};
                txt(axis[k], f.x - 14, ly + 4, 14, col::subtle);
                if (edit) {
                    float v = *part[k];
                    if (numberField(2330 + i * 3 + k, f, v)) {
                        if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                        m_dirty = true;
                        *part[k] = std::clamp(v, -1e6f, 1e6f);
                        st.loads[i].way = next.loads[i].way = fromUser(way);
                    }
                    m_hasPendingExpr = false;
                } else txt(study::num3(*part[k]), f.x + 7, ly + 4, 15, col::text);
                tip(1919, f, "Own way", "Only how the three compare counts: 1, 0, -1 is\nhalfway between along +X and straight down.");
            }
            ly += rowH;
        }
    }
    if (kind == 3) {
        header("HEAT");
        const bool room4 = edit && (int)st.warm.size() < 6;
        for (int k = 0; k < 2; k++) {
            Rectangle b = {x + w - (k ? 84.0f : 204.0f), ly, k ? 76.0f : 116.0f, 24};
            if (button(b, k ? "+ Heater" : "+ Temperature", m_stressPick == 4 && m_stressItem == (int)st.warm.size() && m_stressNewKind == k, room4)) stressPick(4, (int)st.warm.size(), k);
            tip(1934 + k, b, k ? "Heater" : "Temperature", k ? "Heat that flows into a face, in watts.\nA small motor gives off 2 to 10 W." : "A face that is kept warm or cold,\nlike the plate under a hot end.");
        }
        ly += 30;
        if (st.warm.empty()) empty(4, m_stressPick == 4 ? "Click the face that is warm" : "Nothing is warm yet");
        for (int i = 0; i < (int)st.warm.size(); i++) {
            if (!visible()) continue;
            const StressHeat& q = st.warm[i];
            bool lost = false;
            for (const auto& f : m_stressFound.warm[i]) lost |= f.empty();
            itemRow(4, i, study::heatName(st, i), q.faces, lost, kWarmTint);
            Rectangle nf = {lx + 160, ly, 66, 24};
            if (edit) {
                float v = q.amount;
                if (numberField(2420 + i, nf, v)) {
                    if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                    m_dirty = true;
                    st.warm[i].amount = next.warm[i].amount = std::clamp(v, -273.0f, 1e5f);
                }
                m_hasPendingExpr = false;
            } else txt(study::num3(q.amount), nf.x + 7, ly + 4, 15, col::text);
            txt(q.fixed ? "degrees C" : "W", lx + 230, ly + 4, 14, col::subtle);
            if (removeButton()) { next.warm.erase(next.warm.begin() + i); changed = true; }
            ly += rowH;
            if (!changed) pointRow(st.warm[i].faces, next.warm[i].faces, 2436 + i * 4);
        }
    }
    if (fit < rows) {
        txt("Scroll for more (" + std::to_string(rows) + " rows)", lx, ly - 2, 13, col::subtle);
        ly += 18;
    }

    auto plainField = [&](int id, Rectangle f, float& mine, float& copy, float lo, float hi) {
        if (edit && !changed) {
            float v = mine;
            if (numberField(id, f, v)) {
                if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                m_dirty = true;
                mine = copy = std::clamp(v, lo, hi);
            }
            m_hasPendingExpr = false;
        } else txt(study::num3(mine), f.x + 7, f.y + 4, 15, col::text);
    };
    if (kind == 3) {
        ly += 2;
        txt("Air", lx, ly + 3, 15, col::text);
        plainField(2430, {lx + 66, ly, 56, 24}, st.air, next.air, -273, 5000);
        txt("degrees C", lx + 126, ly + 4, 14, col::subtle);
        tip(1936, {lx + 66, ly, 56, 24}, "Air", "The temperature round the part. Also the\ntemperature it has when it is not strained.");
        txt("Cooling", lx + 204, ly + 4, 14, col::subtle);
        plainField(2431, {lx + 252, ly, 50, 24}, st.cooling, next.cooling, 0, 1e5f);
        txt("W/m2K", lx + 306, ly + 4, 14, col::subtle);
        tip(1937, {lx + 252, ly, 50, 24}, "Cooling", "How well the air takes the heat away.\nAbout 10 in still air, 50 with a fan.");
        ly += 30;
    }
    if (kind == 4) {
        ly += 2;
        txt("Keep", lx, ly + 3, 15, col::text);
        plainField(2432, {lx + 66, ly, 56, 24}, st.keep, next.keep, 10, 95);
        txt("% of the material", lx + 126, ly + 4, 14, col::subtle);
        tip(1938, {lx + 66, ly, 56, 24}, "Keep", "How much of the part may stay. What is held and\nwhat is pushed on always stays.");
        ly += 30;
    }
    // material and detail
    ly += 2;
    {
        if (many) {
            txt("Joined within", lx, ly + 3, 15, col::text);
            plainField(2435, {lx + 96, ly, 50, 24}, st.join, next.join, 0.001f, 10);
            txt("mm", lx + 150, ly + 4, 14, col::subtle);
            tip(2363, {lx, ly, 146, 24}, "Joined within", "Parts closer than this are glued to each other.\nThe others are not joined. Choose below what\nparts that touch do to each other.");
        } else {
            txt("Material", lx, ly + 3, 15, col::text);
            Rectangle mr = {lx + 66, ly, 130, 24};
            const int m = materialList("stress material", mr, st.material);
            if (m != st.material) { next.material = m; changed = true; }
            materialTip(mr, st.material);
        }
        Rectangle dr = {x + w - 138, ly, 130, 24};
        if (edit) {
            int d = dropAt("stress detail", dr, {"Coarse cubes", "Normal cubes", "Fine cubes"}, st.detail);
            if (d != st.detail) { next.detail = d; changed = true; }
        }
        tip(1911, dr, "Detail", "Smaller cubes are more exact but slower.");
    }
    ly += 32;
    if (meetRow) {
        if (many) {
            txt("Parts that touch", lx, ly + 3, 15, col::text);
            Rectangle b = {lx + 112, ly, 126, 24};
            static const std::vector<std::string> hows = {"Are glued", "Lean, with friction", "Slide freely"};
            if (edit) {
                const int how = dropAt("stress touch", b, hows, st.touch);
                if (how != st.touch) { next.touch = how; next.touches.clear(); changed = true; }
            } else txt(hows[st.touch], b.x + 8, ly + 4, 15, col::text);
            tip(10016, b, "Parts that touch", "Glued: they never let go.\nLean: they press on each other and rub, but come apart\nwhen something pulls.\nSlide: the same without friction.\nEach joint can have its own, below the answer.");
        }
        Rectangle f = {many ? x + w - 58 : lx + 66, ly, many ? 50.0f : 56.0f, 24};
        if (many) txt("Friction", f.x - 52, ly + 4, 14, col::subtle);
        else txt("Friction", lx, ly + 3, 15, col::text);
        plainField(10020, f, st.grip, next.grip, 0, 2);
        tip(10017, f, "Friction", "How well leaning faces grip each other.\nPlastic on plastic about 0.3, on wood 0.4,\nrubber 0.8, greased 0.1.");
        ly += 32;
    }
    if (plastic) {  // how it is printed
        txt("Print", lx, ly + 3, 15, col::text);
        Rectangle lr = {lx + 66, ly, 130, 24};
        if (edit) {
            int l = dropAt("stress layers", lr, {"Layers: ignore", "Layers along Z", "Layers along X", "Layers along Y"}, st.layers);
            if (l != st.layers) { next.layers = l; changed = true; }
        }
        tip(1921, lr, "Layers", "Which way the layers are stacked on the printer.\nParts come apart between the layers first.\nZ is up in the design.");
        auto field = [&](int id, float fx, float fw, float& mine, float& copy, float lo, float hi) {
            Rectangle f = {fx, ly, fw, 24};
            if (edit && !changed) {
                float v = mine;
                if (numberField(id, f, v)) {
                    if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                    m_dirty = true;
                    mine = copy = std::clamp(v, lo, hi);
                }
                m_hasPendingExpr = false;
            } else txt(study::num3(mine), fx + 7, ly + 4, 15, col::text);
            return f;
        };
        float fx = lx + 204;
        txt("Infill", fx, ly + 4, 14, col::subtle);
        Rectangle f1 = field(979, fx + 32, 40, st.infill, next.infill, 0, 100);
        txt("%", fx + 75, ly + 4, 14, col::subtle);
        tip(1922, f1, "Infill", "How much plastic there is inside, in %.\n100 is solid. The same number as in your slicer.");
        txt("Wall", fx + 94, ly + 4, 14, col::subtle);
        Rectangle f2 = field(980, fx + 120, 40, st.walls, next.walls, 0, 1000);
        txt("mm", fx + 163, ly + 4, 14, col::subtle);
        tip(1923, f2, "Wall thickness", "Walls, floors and roofs. 3 walls with a 0.4 mm\nnozzle are about 1.2 mm. Only counts under 100% infill.");
        ly += 32;
    }

    if (changed) {
        if (next.holds.size() < st.holds.size() || next.loads.size() < st.loads.size()) { m_stressPick = 0; m_focusField = -1; }
        beginChange();
        m_doc.stress = next;
        return;  // the rest of the panel follows at the next frame
    }

    // status line: what to do now, how far it is, or which view
    if (m_stressPick) {
        if (m_stressPick == 3) txt("Click points on the part, or a point to remove it.  Esc: done", lx, ly + 4, 14, col::text);
        else if (m_stressPick == 6) txt("Click the corner, edge or face it lands on.  Esc: never mind", lx, ly + 4, 14, col::text);
        else if (m_stressPick == 5) txt("Click parts to test them too, or to take them out.  Esc: done", lx, ly + 4, 14, col::text);
        else {  // the whole face, or a point on it
            for (int k = 0; k < 2; k++) {
                Rectangle b = {lx + (k ? 89.0f : 0.0f), ly, k ? 60.0f : 86.0f, 24};
                if (button(b, k ? "Point" : "Whole face", m_stressSpot == (k == 1))) m_stressSpot = k == 1;
                tip(1931 + k, b, k ? "Point" : "Whole face", k ? "Only a small round place where you click. It jumps to\ncorners and to the middle of a face."
                                                             : "Everything up to the edges of the face.");
            }
            if (m_stressSpot) {
                Rectangle f = {lx + 192, ly, 40, 24};
                txt("Wide", lx + 160, ly + 4, 14, col::subtle);
                if (numberField(2416, f, m_stressSpotWide)) m_stressSpotWide = std::clamp(m_stressSpotWide, 0.1f, 1e4f);
                m_hasPendingExpr = false;
                txt("mm", lx + 236, ly + 4, 14, col::subtle);
            }
            txt(m_stressPick == 1 ? m_stressSpot ? "Click what is held" : "Click what is held, then Done" : m_stressPick == 4 ? "Click what is warm" : "Click where it works", lx + 262 - (m_stressSpot ? 0 : 100), ly + 4, 14, col::text);
        }
    } else if (m_stressJob) {
        float pr = std::clamp(m_stressJob->progress.load(), 0.0f, 1.0f);
        DrawRectangleRec({lx, ly + 2, w - 90, 8}, col::border);
        DrawRectangleRec({lx, ly + 2, (w - 90) * pr, 8}, col::accent);
        txt((m_stressJob->second ? kind == 1 ? "Shaking it... " : kind == 2 ? "Squeezing it... " : kind == 3 ? "Warming it up... " : kind == 5 ? "Falling... " : "Carving... " : "Working it out... ") + std::to_string((int)(pr * 100)) + "%", lx, ly + 11, 13, col::subtle);
        if (button({x + w - 68, ly, 60, 24}, "Stop")) { m_stressJob->cancel = true; m_stressJob.reset(); m_stressNote = "Stopped. Change something to start again."; }
    } else if (many && kind == 4) {
        txt("The lighter shape works on one part: take the others out.", lx, ly + 4, 13, col::error);
    } else if (picked && !there) {
        txt("The body it was set up on isn't there now. Click a face to start over.", lx, ly + 4, 13, col::error);
    } else if (m_stressFound.lost) {
        txt(m_stressFound.firstLost + " lost its face when the part changed: pick it again.", lx, ly + 4, 13, col::error);
    } else if (!picked) {
        txt(st.holds.empty() ? "Add a face that is held." : kind == 3 ? "Add a warm face: a temperature or a heater." : "Add a load: force, pressure, twist or weight.", lx, ly + 4, 14, col::subtle);
    } else if (!m_stressNote.empty()) {
        txt(m_stressNote, lx, ly + 4, 13, col::error);
    } else if (solved && kind) {
        struct ViewButton { int view; const char* name; float wide; const char* tip; };
        static const std::vector<ViewButton> of[] = {{},
            {{0, "Setup", 68, "What is held (blue)."}, {3, "Shaking", 80, "How the part moves at this speed. Red moves most."}},
            {{0, "Setup", 68, "What is held (blue) and what pushes (orange)."}, {3, "Buckling", 80, "How the part gives way. Red moves most."}},
            {{0, "Setup", 60, "What is held, pushed and warm."}, {5, "Temperature", 100, "Blue is coldest, red is warmest."}, {1, "Stress", 60, "From the heat and the loads together."},
             {2, "Safety", 60, "Red breaks, green and blue have plenty left."}, {3, "Movement", 80, "How far each place moves as it warms up."}},
            {{0, "Setup", 68, "What is held (blue) and what pushes (orange)."}, {6, "What is left", 100, "The part without the material that does no work."}},
            {{0, "Setup", 60, "How it hits the floor."}, {1, "Stress", 60, "The highest stress each place is under at any time."}, {2, "Safety", 60, "Red breaks, green and blue have plenty left."},
             {3, "Movement", 80, "How it bends when it is bent the most."}, {4, "Layers", 60, "How hard the layers are pulled apart."}}};
        float vx = lx;
        bool known = false;
        for (const ViewButton& v : of[kind]) {
            if (v.view == 4 && R.layerYield <= 0) continue;
            Rectangle b = {vx, ly, v.wide, 24};
            if (button(b, v.name, m_stressView == v.view)) m_stressView = v.view;
            tip(1940 + v.view, b, v.name, v.tip);
            known |= m_stressView == v.view;
            vx += v.wide + 3;
        }
        if (!known) m_stressView = of[kind][1].view;
    } else if (solved) {
        if (m_stressView > 4) m_stressView = 1;
        static const char* views[] = {"Setup", "Stress", "Safety", "Movement", "Layers"};
        static const char* viewTip[] = {"What is held (blue) and what pushes (orange).", "Blue: relaxed. Red: the highest stress in the part.",
                                        "Red: breaks. Yellow: 2 times stronger than needed.\nGreen and blue: plenty. Counts the layers too.",
                                        "How far each place moves.", "The pull that works to separate the layers."};
        static const float wide[] = {68, 68, 68, 90, 74};
        float vx = lx;
        for (int k = 0; k < 5; k++) {
            Rectangle b = {vx, ly, wide[k], 24};
            if (button(b, views[k], m_stressView == k, k < 4 || R.layerYield > 0)) m_stressView = k;
            tip(k < 3 ? 1912 + k : 1921 + k, b, views[k], k == 4 && R.layerYield <= 0 ? "The layers are not counted now: choose which way\nthey are stacked, beside Print." : viewTip[k]);
            vx += wide[k] + 3;
        }
        if (m_stressView == 4 && R.layerYield <= 0) m_stressView = 1;
    }
    ly += 32;

    auto meetingRows = [&](float ly) {
        for (int k = 0; k < jointRows; k++) {
            const Meeting& m = meetings[k];
            const std::string name = m_doc.bodyName(m.a) + " - " + m_doc.bodyName(m.b);
            txt(shorten(name, 130, 14), lx, ly + 3, 15, col::text);
            if (m.joint) txt(shorten(study::jointText(*m.joint), 156, 14), lx + 138, ly + 3, 15, col::text);
            Rectangle b = {x + w - 86, ly, 78, 24};
            static const std::vector<std::string> hows = {"Glued", "Leans", "Slides"};
            const int now = m.joint ? (int)m.joint->how : study::meets(st, m.a, m.b);
            if (edit) {
                const int how = dropAt(("stress meet " + std::to_string(k)).c_str(), b, hows, now);
                if (how != now) { beginChange(); study::setMeet(st, m.a, m.b, how); }
            } else txt(hows[now], b.x + 8, ly + 4, 15, col::text);
            tip(10018, b, "How they meet", "Only for these two. Glued: they never let go. Leans: they press\nand rub, but come apart. Slides: the same without friction.");
            if (m.joint) {
                const fea::Joint& j = *m.joint;
                std::string about = now ? "They touch over " + study::num3(j.area) + " mm2. The highest pressure is " + study::num3(j.worst) + " MPa\n(at an edge it is higher the smaller the cubes are)."
                                        : "What the glue between them has to hold.\nThe joint is " + study::num3(j.area) + " mm2. Up to " + study::num3(j.worst) + " MPa at the worst place\n(at an edge it is higher the smaller the cubes are).";
                if (k == jointRows - 1 && (int)meetings.size() > jointRows) about += "\nThe rest of the joints are in the report.";
                tip(2364 + k, {lx, ly, w - 110, 24}, "Joint", about.c_str());
            }
            ly += 26;
        }
        return jointRows ? ly + 6 : ly;
    };
    if (!solved && jointRows) {
        DrawLine((int)x + 1, (int)ly - 2, (int)(x + w - 1), (int)ly - 2, col::ribbonLine);
        meetingRows(ly + 4);
    }
    if (solved && kind) drawStudyAnswer(x, ly, w);
    else if (solved) {
        const fea::Material& mat = fea::materials()[R.parts[R.spots.empty() ? 0 : R.spots[0].part].material];  // of the part that is weakest
        const float cx = x + 116;
        DrawLine((int)x + 1, (int)ly - 2, (int)(x + w - 1), (int)ly - 2, col::ribbonLine);
        // how to look at it
        ly += 6;
        Rectangle tb = {lx, ly, 92, 24};
        if (button(tb, "Bent shape", m_stressDeform, m_stressView > 0)) m_stressDeform = !m_stressDeform;
        char bigger[96];
        std::snprintf(bigger, sizeof bigger, "How the part bends, drawn %s times bigger than it is.", study::num3(stressBend()).c_str());
        tip(1915, tb, "Bent shape", bigger);
        tb = {lx + 95, ly, 64, 24};
        if (button(tb, m_stressPlay ? "Stop" : "Play", m_stressPlay, m_stressView > 0)) {
            m_stressPlay = !m_stressPlay;
            if (m_stressPlay) m_stressDeform = true;
        }
        tip(1926, tb, "Play", "Bends the part back and forth, so you see what the loads do.");
        tb = {lx + 162, ly, 84, 24};
        if (button(tb, "Cut open", m_section, m_stressView > 0)) {
            m_section = !m_section;
            if (m_section && !R.spots.empty()) {  // through the weakest spot
                const Vector3 at = R.spots[0].at;
                m_sectionOffset = m_sectionAxis == 0 ? at.x : m_sectionAxis == 1 ? at.y : at.z;
            }
        }
        tip(1927, tb, "Cut open", "Look inside, through the weakest spot.\nMove the cut with the bar at the bottom.");
        tb = {lx + 249, ly, 128, 24};
        if (button(tb, m_stressPick == 3 ? "Done" : "Read a point", m_stressPick == 3, edit)) {
            if (m_stressPick == 3) m_stressPick = 0;
            else { stressPick(3, 0); if (m_stressView == 0) m_stressView = 1; }
        }
        tip(1928, tb, "Read a point", "Click places on the part to read the answer there.\nThe points are saved and come in the report.");
        ly += 30;
        Color sfc = verdictColor(R.safety);
        txt("Safety factor", lx, ly + 3, 15, col::text);
        ui::text(study::factorText(R.safety), cx, ly - 1, 22, sfc, Weight::Bold);
        txt(study::verdict(R.safety), cx + 62, ly + 3, 15, sfc, Weight::Bold);
        if (const int worst = study::worstCase(m_stressCases); worst >= 0 && worst != st.caseAt && m_stressCases[worst].safety < R.safety * 0.99f) {
            Rectangle b = {x + w - 112, ly, 104, 24};
            if (button(b, "Worst case", false, edit)) { beginChange(); st = study::openCase(st, worst); }
            tip(10007, b, "Worst case", (st.cases[worst].name + " is the hardest on the part:\nits safety factor is " + study::factorText(m_stressCases[worst].safety) + ". Click to open it.").c_str());
        }

        ly += 28;
        txt("Weakest spot", lx, ly + 3, 15, col::text);
        if (!R.spots.empty()) {
            const fea::HotSpot& worst = R.spots[0];
            std::string where = worst.byLayers ? study::num3(worst.layer) + " MPa on the layers" : study::num3(worst.stress) + " MPa";
            if (many) where += ", in " + R.parts[worst.part].name;
            else if (R.units.size() > 1) where += ", from " + study::solvedName(st, R.spots[0].load);
            txt(shorten(where, w - 126 - 26.0f * R.spots.size() - 10, 14), cx, ly + 3, 15, col::text);
            for (int k = 0; k < (int)R.spots.size(); k++) {
                Rectangle b = {x + w - 8 - 26.0f * ((int)R.spots.size() - k), ly, 24, 22};
                if (button(b, std::to_string(k + 1).c_str())) stressShowSpot(k);
                tip(1916 + k, b, k ? "Next weakest spot" : "The weakest spot", "Turn the view to it.");
            }
        }
        ly += 26;
        txt("Movement", lx, ly + 1, 15, col::text);
        txt(study::num3(R.maxDisp) + " mm at most", cx, ly + 1, 15, col::text);
        std::string grams = study::num3(R.mass) + " g";
        txt(grams, x + w - 8 - ui::textWidth(grams, 14), ly + 1, 15, col::subtle);
        ly += 24;
        if (R.whole) {
            txt("Can take", lx, ly + 1, 15, col::text);
            const std::string say = R.safety < 100 ? "about " + study::factorText(R.safety) + " times all of these loads" : "more than 100 times these loads";
            txt(say, cx, ly + 1, 15, col::text);
            tip(10019, {lx, ly, w - 20, 22}, "Can take", "A close guess: what presses where can change when the\nloads grow, most of all with tightened screws and gaps.\nType a bigger load and see.");
        } else if (!st.loads.empty()) {  // worked out once per answer, not every frame
            m_stressMostOf = std::clamp(m_stressMostOf, 0, (int)st.loads.size() - 1);
            std::string k = m_stressResultKey + "/" + std::to_string(m_stressMostOf);
            for (float v : m_stressAmounts) { k += "/"; k += std::to_string(v); }
            if (k != m_stressMostKey) {
                m_stressMostKey = k;
                m_stressMost = study::mostText(st, R, m_stressMostOf, 2) + ", gives way at " + study::mostText(st, R, m_stressMostOf, 1);
            }
            txt("Can take", lx, ly + 1, 15, col::text);
            Rectangle lb = {cx - 4, ly - 1, 84, 22};
            if (st.loads.size() == 1) txt(study::loadName(st, 0), cx, ly + 1, 15, col::text);
            else if (button(lb, study::loadName(st, m_stressMostOf).c_str(), false, true)) m_stressMostOf = (m_stressMostOf + 1) % (int)st.loads.size();
            txt(m_stressMost, cx + 86, ly + 1, 15, col::text);
            tip(1929, {lx, ly, w - 20, 22}, "Can take", "How big this load may get while the others stay:\nfirst with a safety factor of 2, then the most.\nClick the name for the next load.");
        }
        ly += 24;
        {   // loaded again and again
            txt("Lasts", lx, ly + 1, 15, col::text);
            double times = 1e30;  // the part that gives up first
            for (const fea::PartAnswer& p : R.parts)
                if (p.elements) times = std::min(times, fea::timesItHolds(fea::wearOf(p.material), 1 / std::max(1e-3f, R.parts.size() > 1 ? p.safety : R.safety), st.bothWays));
            txt(fea::timesText(times), cx, ly + 1, 15, times < 1e4 ? verdictColor(times > 0 ? 1.5f : 0) : col::text);
            Rectangle b = {x + w - 92, ly - 1, 84, 22};
            if (button(b, st.bothWays ? "Both ways" : "On and off", false, edit)) { beginChange(); st.bothWays = !st.bothWays; }
            tip(1939, b, "How it is loaded", "On and off: the load comes and goes.\nBoth ways: it pushes as hard the other way each time,\nwhich wears much more. A rough guess for prints:\ntests differ by ten times.");
        }
        ly += 24;
        {   // the same with smaller cubes
            std::string tk = m_stressKey;
            for (float v : m_stressAmounts) tk += "/" + std::to_string(v);
            txt("Trust it?", lx, ly + 1, 15, col::text);
            if (m_trustJob && m_trustJob->key == tk) txt("Checking... " + std::to_string((int)(m_trustJob->progress * 100)) + "%", cx, ly + 1, 15, col::subtle);
            else if (m_trustKey == tk) {
                int good = 0;
                const std::string say = study::trustText(m_trust, good);
                txt(say, cx, ly + 1, 15, verdictColor(good == 2 ? 3 : good == 1 ? 1.5f : 0));
            } else {
                Rectangle b = {cx - 4, ly - 1, 84, 22};
                if (button(b, "Check")) stressCheckTrust();
                tip(1949, b, "Trust it?", "Works it out once more with smaller cubes and tells\nhow much the answer moves. If the peak keeps rising\nit sits in a sharp inner corner.");
            }
        }
        ly += 28;
        for (int k = 0; k < screwRows; k++) {
            const fea::ScrewAnswer& q = R.screws[k];
            txt(shorten(k < (int)R.screwNames.size() ? R.screwNames[k] : "Screw", 104, 14), lx, ly + 1, 15, col::text);
            txt(shorten(study::screwText(R, k), w - 136, 14), cx, ly + 1, 15, q.takes > 0 ? verdictColor(q.takes / std::max(1.0f, q.pull)) : col::text);
            std::string about = "What the screw has to hold, with the tightening counted in.";
            if (q.takes > 0) about += "\nThe thread in the plastic is torn out at about " + study::shortNum(q.takes) + " N.";
            if (k == screwRows - 1 && (int)R.screws.size() > screwRows) about += "\nThe rest of the screws are in the report.";
            tip(10020 + k, {lx, ly - 1, w - 20, 21}, "Screw", about.c_str());
            ly += 22;
        }
        if (screwRows) ly += 6;
        ly = meetingRows(ly);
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
            if (m_stressView == 1 && mat.yield < R.maxStress) DrawRectangle((int)(bar.x + bar.width * mat.yield / R.maxStress) - 1, (int)bar.y - 3, 2, (int)bar.height + 6, col::text);
            tick(0, "0", 0);
            if (m_stressView == 3) tick(1, study::num3(R.maxDisp) + " mm", 2);
            else {
                tick(0.5f, m_stressView == 4 ? "The layers let go at " + num(mat.yield * mat.layer, 0) : std::string(mat.name) + " gives way at " + num(mat.yield, 0), 1);
                tick(1, study::num3(m_stressView == 4 ? R.maxLayer : R.maxStress) + " MPa", 2);
            }
        }
        ly += 34;
        txt("Estimate from " + std::to_string(R.elements) + " cubes of " + study::num3(R.h) + " mm. Aim for a safety factor of 2 or more.", lx, ly, 13, col::subtle);
    }
    unclipPanel();
    drawStressLabels();
}

// The answers beside stress, below the row of views.
void App::drawStudyAnswer(float x, float ly, float w) {
    StressStudy& st = m_doc.stress;
    const fea::Result& R = m_stressResult;
    const float lx = x + 10, cx = x + 116;
    const Vector2 mp = GetMousePosition();
    DrawLine((int)x + 1, (int)ly - 2, (int)(x + w - 1), (int)ly - 2, col::ribbonLine);
    ly += 6;
    const std::string cubes = "Estimate from " + std::to_string(R.elements) + " cubes of " + study::num3(R.h) + " mm.";
    auto big = [&](const char* name, const std::string& value, const std::string& say, Color c) {
        txt(name, lx, ly + 3, 15, col::text);
        ui::text(value, cx, ly - 1, 22, c, Weight::Bold);
        txt(say, cx + ui::textWidth(value, 22, Weight::Bold) + 12, ly + 3, 15, c, Weight::Bold);
        ly += 30;
    };
    auto row = [&](const char* name, const std::string& value) {
        txt(name, lx, ly + 1, 15, col::text);
        txt(value, cx, ly + 1, 15, col::text);
        ly += 24;
    };
    auto play = [&](float px) {
        Rectangle tb = {px, ly, 64, 24};
        if (button(tb, m_stressPlay ? "Stop" : "Play", m_stressPlay, m_stressView == 3)) { m_stressPlay = !m_stressPlay; m_stressDeform = true; }
    };
    if (st.kind == 1) {
        play(lx);
        txt("Click a speed to see how it shakes.", lx + 74, ly + 4, 14, col::subtle);
        ly += 30;
        for (int k = 0; k < (int)m_modes.modes.size(); k++) {
            const fea::Mode& m = m_modes.modes[k];
            Rectangle r = {x + 1, ly - 1, w - 2, 23};
            const bool over = CheckCollisionPointRec(mp, r);
            if (k == m_stressShape) DrawRectangleRec(r, Fade(col::accent, 0.35f));
            else if (over) DrawRectangleRec(r, Fade(col::accent, 0.15f));
            txt(std::to_string(k + 1), lx, ly + 1, 15, col::subtle);
            txt(study::num3(m.hz) + " Hz", lx + 24, ly + 1, 15, col::text, Weight::Bold);
            char rpm[32];
            std::snprintf(rpm, sizeof rpm, "%.0f rpm", m.hz * 60);
            txt(rpm, lx + 124, ly + 1, 15, col::text);
            txt(study::swayText(m), lx + 232, ly + 1, 15, col::text);
            if (over && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { stressShowShape(k); m_stressView = 3; m_stressDeform = m_stressPlay = true; }
            ly += 24;
        }
        ly += 6;
        txt("Keep motors and fans 20% away from these speeds. Only what", lx, ly, 13, col::subtle);
        txt("is held counts, not things screwed on. " + cubes, lx, ly + 16, 13, col::subtle);
    } else if (st.kind == 2) {
        const float f = m_buckles.modes.empty() ? 0 : m_buckles.modes[0].factor;
        if (f <= 0 || f >= 999) big("Buckles at", "never", "nothing here is slender enough", verdictColor(9));
        else {
            char b[32];
            std::snprintf(b, sizeof b, f < 10 ? "%.2f x" : "%.0f x", f);
            big("Buckles at", b, f < 1 ? "it buckles now" : f < 3 ? "close: aim for 3 or more" : "the loads: holds", f < 1 ? verdictColor(0) : f < 3 ? verdictColor(1.5f) : verdictColor(9));
        }
        row("Plain stress", "gives way at " + study::factorText(R.safety) + " x the loads");
        play(lx);
        for (int k = 0; k < (int)m_buckles.modes.size(); k++) {
            Rectangle b = {lx + 74 + k * 84.0f, ly, 80, 24};
            char name[32];
            std::snprintf(name, sizeof name, "%d: %s x", k + 1, study::num3(m_buckles.modes[k].factor).c_str());
            if (button(b, name, k == m_stressShape)) { stressShowShape(k); m_stressView = 3; m_stressDeform = m_stressPlay = true; }
        }
        ly += 34;
        txt("Real parts are never quite straight, so they buckle a bit sooner.", lx, ly, 13, col::subtle);
        txt(cubes, lx, ly + 16, 13, col::subtle);
    } else if (st.kind == 3) {
        const study::Softest warm = study::softest(R, m_heat);
        const float soft = warm.soft;
        char b[48];
        std::snprintf(b, sizeof b, "%.0f C", warm.highest);
        const bool melts = warm.highest >= soft, near = warm.highest >= soft - 10;
        char say[64];
        std::snprintf(say, sizeof say, melts ? "too warm: soft from %.0f" : near ? "close: soft from %.0f" : "fine: soft from %.0f", soft);
        big(R.parts.size() > 1 ? "Softest part" : "Warmest", b, R.parts.size() > 1 ? shorten(R.parts[warm.part].name, 100, 14) + ", " + say : say, verdictColor(melts ? 0 : near ? 1.5f : 9));
        big("Safety factor", study::factorText(R.safety), study::verdict(R.safety), verdictColor(R.safety));
        row("Highest stress", study::num3(R.maxStress) + " MPa, with the heat counted in");
        row("Movement", study::num3(R.maxDisp) + " mm at most");
        std::snprintf(b, sizeof b, "%.3g W go out into the air", m_heat.toAir);
        row("Heat", b);
        Rectangle bar = {lx, ly + 4, w - 20, 12};
        for (int i = 0; i < (int)bar.width; i++) DrawRectangle((int)bar.x + i, (int)bar.y, 1, (int)bar.height, m_stressView == 2 ? fea::safetyColor(i / bar.width * 8) : fea::stressColor(i / bar.width, 1));
        DrawRectangleLinesEx(bar, 1.0f, col::border);
        const std::string hi = m_stressView == 5 ? study::num3(m_heat.highest) + " C" : m_stressView == 3 ? study::num3(R.maxDisp) + " mm" : m_stressView == 2 ? "8 and up" : study::num3(R.maxStress) + " MPa";
        txt(m_stressView == 5 ? study::num3(m_heat.lowest) + " C" : "0", lx, ly + 18, 13, col::subtle);
        txt(hi, x + w - 10 - ui::textWidth(hi, 12), ly + 18, 13, col::subtle);
        txt(cubes, lx, ly + 36, 13, col::subtle);
    } else if (st.kind == 5) {
        big("Safety factor", study::factorText(R.safety), R.safety >= 2 ? "survives" : R.safety >= 1 ? "just survives" : "breaks", verdictColor(R.safety));
        const float most = st.dropHigh * R.safety * R.safety;  // the stress follows the speed, and that the root of the height
        row("Breaks from", most > 20000 ? "more than 20 m" : "about " + study::metres(most));
        txt("Weakest spot", lx, ly + 1, 15, col::text);
        if (!R.spots.empty()) {
            const fea::HotSpot& worst = R.spots[0];
            std::string where = study::num3(worst.byLayers ? worst.layer : worst.stress) + (worst.byLayers ? " MPa on the layers" : " MPa");
            if (R.parts.size() > 1) where += ", in " + R.parts[worst.part].name;
            txt(shorten(where, w - 136 - 26.0f * R.spots.size(), 14), cx, ly + 1, 15, col::text);
            for (int k = 0; k < (int)R.spots.size(); k++) {
                Rectangle b = {x + w - 8 - 26.0f * ((int)R.spots.size() - k), ly - 1, 24, 22};
                if (button(b, std::to_string(k + 1).c_str())) stressShowSpot(k);
                if (CheckCollisionPointRec(mp, b)) setTip(1916 + k, b, k ? "Next weakest spot" : "The weakest spot", "Turn the view to it.");
            }
        }
        ly += 24;
        char b[96];
        std::snprintf(b, sizeof b, "%.1f m/s (%.0f km/h), on the floor for %s ms", m_drop.speed, m_drop.speed * 3.6f, study::num3(m_drop.time).c_str());
        row("Lands at", b);
        row("Pushed with", study::num3(m_drop.force) + " N, brakes with " + study::num3(m_drop.g) + " g");
        row("Bends", study::num3(R.maxDisp) + " mm at most");
        Rectangle tb = {lx, ly, 92, 24};
        if (button(tb, "Bent shape", m_stressDeform, m_stressView > 0)) m_stressDeform = !m_stressDeform;
        Rectangle cb = {lx + 95, ly, 84, 24};
        if (button(cb, "Cut open", m_section, m_stressView > 0)) {
            m_section = !m_section;
            if (m_section && !R.spots.empty()) { const Vector3 at = R.spots[0].at; m_sectionOffset = m_sectionAxis == 0 ? at.x : m_sectionAxis == 1 ? at.y : at.z; }
        }
        ly += 32;
        Rectangle bar = {lx, ly, w - 20, 12};
        for (int i = 0; i < (int)bar.width; i++) DrawRectangle((int)bar.x + i, (int)bar.y, 1, (int)bar.height, m_stressView == 2 ? fea::safetyColor(i / bar.width * 8) : fea::stressColor(i / bar.width, 1));
        DrawRectangleLinesEx(bar, 1.0f, col::border);
        const std::string hi = m_stressView == 3 ? study::num3(R.maxDisp) + " mm" : m_stressView == 2 ? "8 and up" : study::num3(m_stressView == 4 ? R.maxLayer : R.maxStress) + " MPa";
        txt("0", lx, ly + 14, 13, col::subtle);
        txt(hi, x + w - 10 - ui::textWidth(hi, 12), ly + 14, 13, col::subtle);
        ly += 32;
        txt(m_drop.dent > 0.1f ? "About " + study::num3(m_drop.dent) + " mm is squeezed flat where it lands. Not counted above." : st.dropOn < 6 ? "It hardly ever lands quite flat: try a corner as well." : "What touches the floor is not counted above.", lx, ly, 13, col::subtle);
        txt(cubes, lx, ly + 16, 13, col::subtle);
    } else {
        const float grams = R.mass * m_lighter.share;
        big("Weight", study::num3(grams) + " g", "was " + study::num3(R.mass) + " g", verdictColor(9));
        big("Safety factor", study::factorText(m_lighter.safety), std::string(study::verdict(m_lighter.safety)) + ", was " + study::factorText(R.safety), verdictColor(m_lighter.safety));
        char b[64];
        std::snprintf(b, sizeof b, "%.1f times as much as the whole part", m_lighter.softer);
        row("Gives way", b);
        Rectangle nb = {lx, ly, 130, 24};
        if (button(nb, "Use this shape", false, !m_lighterTris.empty())) { lighterToBody(); return; }
        if (CheckCollisionPointRec(mp, nb)) setTip(1948, nb, "Use this shape", "The part gets this shape, and is tested again.\nIt becomes a step in the timeline, so you can go back.");
        txt("A first guess. Use this shape tests the finished one.", lx, ly + 32, 13, col::subtle);
    }
}

// Names in the 3D view: the weakest spots on the colour map, or each load in the setup view.
void App::drawStressLabels() {
    const StressStudy& st = m_doc.stress;
    if (m_stressHover >= 0 && (m_stressPick == 3 || m_stressPick == 6 || (m_stressPick && m_stressPick != 5 && m_stressSpot))) {  // the point under the mouse
        const Vector2 sp = ui::toScreen(m_stressHoverAt, m_orbit.camera());
        DrawCircleLinesV(sp, m_stressSnap[0] ? 7.0f : 4.0f, m_stressSnap[0] ? col::accent : col::text);
        if (m_stressSnap[0]) txt(m_stressSnap, sp.x + 11, sp.y - 20, 13, col::text, Weight::Bold);
    }
    if ((st.more.empty() && m_hiddenBodies.count(st.body)) || m_mode != Mode::Model) return;
    const Vector4 plane = sectionPlane();
    std::vector<Rectangle> taken;  // the labels don't lie on each other
    auto label = [&](Vector2 sp, const std::string& a, Color edge, Vector2 off) {
        if (sp.x < kViewLeft || sp.y < kToolbarH || sp.x > ui::screenW() || sp.y > ui::screenH() - kStatusH || CheckCollisionPointRec(sp, m_stressRect)) return;
        float tw = ui::textWidth(a, 12, Weight::Bold) + 12;
        Rectangle lr = {sp.x + off.x, sp.y + off.y, tw, 20};
        if (CheckCollisionRecs(lr, m_stressRect)) lr.x = m_stressRect.x - tw - 6;
        for (int tries = 0; tries < 6; tries++)
            for (const Rectangle& o : taken)
                if (CheckCollisionRecs(lr, o)) lr.y = off.y < 0 ? o.y - lr.height - 3 : o.y + o.height + 3;
        taken.push_back(lr);
        DrawLineEx(sp, {std::clamp(sp.x, lr.x, lr.x + tw), sp.y < lr.y ? lr.y : lr.y + lr.height}, 1.5f, edge);
        DrawRectangleRec(lr, col::overlay);
        DrawRectangleLinesEx(lr, 1.0f, edge);
        txt(a, lr.x + 6, lr.y + 2, 13, col::text, Weight::Bold);
    };
    if (stressSolved() && m_stressView > 0 && !m_stressDeform)
        for (size_t i = 0; i < st.probes.size(); i++) {
            const StressFace& f = st.probes[i];
            const fea::Sample q = fea::sampleAt(m_stressResult, f.p, f.n, stressPartNumber(f.body));
            const Vector2 sp = ui::toScreen(f.p, m_orbit.camera());
            if (CheckCollisionPointRec(sp, m_stressRect) || (m_section && f.p.x * plane.x + f.p.y * plane.y + f.p.z * plane.z > plane.w + 0.01f)) continue;
            if (!q.ok || !stressSees(f.p, Vector3Normalize(Vector3Subtract(m_orbit.camera().position, f.p)))) continue;
            DrawCircleV(sp, 4, col::text);
            const std::string what = m_stressView == 2 ? "safety " + study::factorText(q.safety) : m_stressView == 3 ? study::num3(Vector3Length(q.disp)) + " mm"
                                   : study::num3(m_stressView == 4 ? q.layer : q.stress) + " MPa";
            label(sp, std::string(1, (char)('A' + i)) + ":  " + what, col::border, {12, -28});
        }
    if (stressShown()) {
        if (m_stressDeform || (st.kind && st.kind != 3 && st.kind != 5)) return;  // the spots move with the bent shape
        for (int k = (int)m_stressResult.spots.size() - 1; k >= 0; k--) {
            const fea::HotSpot& s = m_stressResult.spots[k];
            if (s.stress <= 0) continue;
            float sf = s.safety;
            Vector2 sp = ui::toScreen(s.at, m_orbit.camera());
            if (CheckCollisionPointRec(sp, m_stressRect)) continue;
            // round the back of the part from here: say so, or the ring seems to mark what is in front of it
            const bool seen = stressSees(s.at, Vector3Normalize(Vector3Subtract(m_orbit.camera().position, s.at)));
            DrawCircleLinesV(sp, k ? 5.0f : 8.0f, seen ? WHITE : Fade(WHITE, 0.4f));
            if (seen) DrawCircleLinesV(sp, k ? 6.0f : 9.0f, BLACK);
            std::string t = k ? std::to_string(k + 1) + ":  " + study::num3(s.stress) + " MPa"
                              : "Weakest spot:  " + study::num3(s.byLayers ? s.layer : s.stress) + (s.byLayers ? " MPa on the layers, safety " : " MPa, safety ") + study::factorText(sf);
            if (!seen) t += k ? "  (behind)" : "  (behind, press 1 in the panel)";
            label(sp, t, k ? col::border : verdictColor(sf), {14, k ? 12.0f : -36.0f});
        }
    } else if (st.kind != 5 && m_stressFound.loads.size() == st.loads.size()) {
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
    for (int b : m_build.bodyIds) {
        const fea::PartAnswer* p = stressPartOf(b);
        if (!p || !p->elements) others.insert(b);
    }
    // keeps the side below the plane: "dir" points at what stays
    const Vector3 dir = {-pl.x, -pl.y, -pl.z}, u = Vector3Normalize(Vector3Perpendicular(dir));
    SectionCut cut = sectionCut(m_build, others, Vector3Scale(dir, -pl.w), u, Vector3CrossProduct(u, dir), dir);
    std::vector<int> part;
    for (int b : cut.triBody) part.push_back(std::max(0, stressPartNumber(b)));
    m_stressCut = fea::paint(m_stressResult, cut.tris, part);
    return m_stressCut;
}

void App::drawStressOverlay() const {
    const Vector4 plane = sectionPlane();
    const Vector4* cut = m_section ? &plane : nullptr;
    if (!m_stressOpen || m_build.empty || (m_doc.stress.more.empty() && m_hiddenBodies.count(m_doc.stress.body))) return;
    const StressStudy& st = m_doc.stress;
    if (stressShown()) {
        const fea::Result& R = m_stressResult;
        const Vector3 cam = m_orbit.camera().position;
        if (m_stressView == 6) {  // what is left of the part, in its own light
            rlDrawRenderBatchActive();
            rlBegin(RL_TRIANGLES);
            for (const Triangle3& t : m_lighterTris) {
                const Vector3 mid = Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), 1.0f / 3);
                if (cut && mid.x * cut->x + mid.y * cut->y + mid.z * cut->z > cut->w) continue;
                const float light = 0.35f + 0.65f * std::fabs(Vector3DotProduct(t.normal, Vector3Normalize(Vector3Subtract(cam, mid))));
                rlColor4ub((unsigned char)(120 * light), (unsigned char)(185 * light), (unsigned char)(230 * light), 255);
                for (Vector3 p : {t.a, t.b, t.c}) rlVertex3f(p.x, p.y, p.z);
            }
            rlEnd();
            if (!m_section) drawStressLoads();
            return;
        }
        const bool swings = st.kind == 1 || st.kind == 2;
        const float bend = swings && m_stressDeform ? stressBend() * (m_stressPlay && !m_stressPaper ? (float)std::sin(GetTime() * 4) : 1.0f) : !m_stressDeform ? 0 : stressBend() * (m_stressPlay && !m_stressPaper ? 0.5f - 0.5f * (float)std::cos(GetTime() * 2.4) : 1.0f);
        rlDrawRenderBatchActive();
        rlBegin(RL_TRIANGLES);
        const fea::Skin& skin = m_section ? stressCutSkin() : R.skin;
        std::vector<char> hidden;  // parts that are switched off in the browser
        for (int id : m_stressIds) hidden.push_back(!m_stressPaper && m_hiddenBodies.count(id));
        for (size_t t = 0; t < skin.tris.size() && t * 3 + 2 < skin.stress.size(); t++) {
            if (t < skin.part.size() && skin.part[t] < hidden.size() && hidden[skin.part[t]]) continue;
            const Triangle3& tr = skin.tris[t];
            Vector3 p[3] = {tr.a, tr.b, tr.c};
            Vector3 n = tr.normal;
            if (bend != 0) {
                for (int c = 0; c < 3; c++) p[c] = Vector3Add(p[c], Vector3Scale(skin.disp[t * 3 + c], bend));
                Vector3 nn = Vector3CrossProduct(Vector3Subtract(p[1], p[0]), Vector3Subtract(p[2], p[0]));
                if (Vector3Length(nn) > 1e-12f) n = Vector3Normalize(nn);
            }
            Vector3 mid = Vector3Scale(Vector3Add(p[0], Vector3Add(p[1], p[2])), 1.0f / 3);
            float light = 0.55f + 0.45f * std::fabs(Vector3DotProduct(n, Vector3Normalize(Vector3Subtract(cam, mid))));
            for (int c = 0; c < 3; c++) {
                const size_t k = t * 3 + c;
                Color col = m_stressView == 5 && k < skin.warmth.size() ? fea::stressColor(skin.warmth[k] - m_heat.lowest, std::max(0.1f, m_heat.highest - m_heat.lowest))
                          : m_stressView == 2 ? fea::safetyColor(skin.use[k] > 0 ? 1 / skin.use[k] : 999)
                          : m_stressView == 3 ? fea::stressColor(Vector3Length(skin.disp[k]), R.maxDisp)
                          : m_stressView == 4 ? fea::stressColor(skin.layer[k], R.maxLayer) : fea::stressColor(skin.stress[k], R.maxStress);
                Vector3 q = bend != 0 ? p[c] : Vector3Add(p[c], Vector3Scale(tr.normal, 0.02f));
                rlColor4ub((unsigned char)(col.r * light), (unsigned char)(col.g * light), (unsigned char)(col.b * light), 255);
                rlVertex3f(q.x, q.y, q.z);
            }
        }
        rlEnd();
        if (!m_stressDeform && !m_section) drawStressLoads();  // (cut open they could hang in the air)
    } else if (st.kind == 5) drawStressFloor();
    else if (m_stressFound.holds.size() == st.holds.size() && m_stressFound.loads.size() == st.loads.size()) {
        rlDrawRenderBatchActive();
        for (size_t i = 0; i < st.holds.size(); i++)
            for (const auto& f : m_stressFound.holds[i]) tintTris(m_stressFound.from(m_build.tris), f, st.holds[i].kind ? kSlideTint : kFixedTint, 0.03f, cut);
        for (const auto& l : m_stressFound.loads)
            for (const auto& f : l) if (st.kind != 1) tintTris(m_stressFound.from(m_build.tris), f, kLoadTint, 0.03f, cut);
        if (st.kind == 3)
            for (const auto& l : m_stressFound.warm)
                for (const auto& f : l) tintTris(m_stressFound.from(m_build.tris), f, kWarmTint, 0.04f, cut);
        if (!m_section) drawStressLoads();
    }
    if (m_stressHover >= 0 && m_stressPick && m_stressPick != 3 && m_stressPick < 5 && !m_stressPaper && m_stressSpot) {  // the place a click would pick
        std::vector<Triangle3> place = study::spotOn(m_build.tris, m_stressHoverFace, m_stressHoverAt, m_build.tris[m_stressHover].normal, m_stressSpotWide);
        std::vector<int> every(place.size());
        for (size_t i = 0; i < every.size(); i++) every[i] = (int)i;
        tintTris(place, every, m_stressPick == 1 ? Color{60, 120, 235, 220} : Color{236, 140, 40, 220}, 0.05f, cut);
    } else if (m_stressHover >= 0 && m_stressPick == 5 && !m_stressPaper) {  // the whole body
        size_t f, e;
        if (bodyRange(m_build, bodyOfTri(m_build, m_stressHover), f, e)) {
            std::vector<int> every;
            for (size_t k = f; k < e; k++) every.push_back((int)k);
            tintTris(m_build.tris, every, Color{60, 120, 235, 90}, 0.04f, cut);
        }
    } else if (m_stressHover >= 0 && m_stressPick && m_stressPick != 3 && m_stressPick != 6 && !m_stressPaper)  // the whole face that a click would pick
        tintTris(m_build.tris, m_stressHoverFace, m_stressPick == 1 ? Color{60, 120, 235, 90} : Color{236, 140, 40, 90}, 0.04f, cut);
}

// The floor it falls on: a square under where it lands, and the way it falls.
void App::drawStressFloor() const {
    size_t first, end;
    if (!stressBody(first, end) || m_section) return;
    // its middle, near enough while there is no answer yet
    const bool solved = stressSolved() && m_stressResult.grid;
    Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = Vector3Negate(lo);
    std::vector<int> all;
    for (const StressPart& p : m_doc.stress.more) {
        size_t f, e;
        if (bodyRange(m_build, p.body, f, e)) for (size_t k = f; k < e; k++) all.push_back((int)k);
    }
    for (size_t k = first; k < end; k++) all.push_back((int)k);
    for (int k : all) for (Vector3 p : {m_build.tris[k].a, m_build.tris[k].b, m_build.tris[k].c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
    const Vector3 middle = solved ? fea::weightMiddle(m_stressResult) : Vector3Lerp(lo, hi, 0.5f), way = study::dropWay(m_doc.stress, middle);
    float low = -1e30f;
    for (int k : all) for (Vector3 p : {m_build.tris[k].a, m_build.tris[k].b, m_build.tris[k].c}) low = std::max(low, Vector3DotProduct(Vector3Subtract(p, middle), way));
    const float size = Vector3Distance(lo, hi), half = size * 0.6f, len = size * 0.35f;
    const Vector3 on = Vector3Add(middle, Vector3Scale(way, low + size * 0.002f)), u = Vector3Normalize(Vector3Perpendicular(way)), v = Vector3CrossProduct(way, u);
    auto at = [&](float a, float b) { return Vector3Add(on, Vector3Add(Vector3Scale(u, a * half), Vector3Scale(v, b * half))); };
    for (int k = -5; k <= 5; k++) {
        DrawLine3D(at(k / 5.0f, -1), at(k / 5.0f, 1), kForce);
        DrawLine3D(at(-1, k / 5.0f), at(1, k / 5.0f), kForce);
    }
    const Vector3 tip = Vector3Subtract(on, Vector3Scale(way, low + size * 0.55f));
    arrow(Vector3Subtract(tip, Vector3Scale(way, len)), tip, len * 0.035f);
}

// Arrows: one per face for a force, many small ones for a pressure, one round the axis for a twist.
void App::drawStressLoads() const {
    const StressStudy& st = m_doc.stress;
    if (st.kind == 5) { drawStressFloor(); return; }
    const std::vector<Triangle3>& tris = m_stressFound.from(m_build.tris);
    if (m_stressFound.loads.size() != st.loads.size() || st.kind == 1) return;
    const float size = Vector3Distance(m_build.boundsMin, m_build.boundsMax);
    const float len = std::max(2.0f, size * 0.18f);
    for (size_t i = 0; i < st.loads.size(); i++) {
        const StressLoad& l = st.loads[i];
        if (l.amount == 0 && !st.cases.empty() && m_stressView > 0) continue;  // not in this load case
        const std::vector<int> all = study::allTris(m_stressFound.loads[i]);
        if (all.empty() || all.back() >= (int)tris.size()) continue;
        if (l.kind == 2) {
            Vector3 c, axis;
            float rad;
            if (l.faces.size() == 1 && l.faces[0].spot > 0) { c = l.faces[0].p; axis = l.faces[0].n; }
            else if (!fea::faceAxis(tris, all, c, axis, rad)) continue;
            float lo = 1e30f, hi = -1e30f, reach = 0;
            for (int k : all)
                for (Vector3 p : {tris[k].a, tris[k].b, tris[k].c}) {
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
                Vector3 dir = study::forceDir(tris, all, l);
                if (Vector3Length(dir) < 0.5f) continue;
                // from the middle of a flat face; the middle of a hole is empty, so from its wall there
                Vector3 c = study::faceMiddle(tris, face), n = l.faces[f].n;
                float off = 1e30f;
                for (int k : face) off = std::min(off, fea::pointTriangle(c, tris[k]));
                if (off > size * 0.01f || l.faces[f].spot > 0) c = l.faces[f].p;
                // the arrow ends at the face when it pushes in, starts there otherwise
                Vector3 tip = Vector3DotProduct(dir, n) < 0 ? c : Vector3Add(c, Vector3Scale(dir, len));
                arrow(Vector3Subtract(tip, Vector3Scale(dir, len)), tip, len * 0.035f);
                continue;
            }
            // pressure: arrows spread evenly over the face
            float area = 0;
            std::vector<float> upTo;
            for (int k : face) {
                const Triangle3& t = tris[k];
                area += Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
                upTo.push_back(area);
            }
            const int count = l.faces[f].spot > 0 ? 4 : 14;
            for (int q = 0; q < count; q++) {
                size_t k = std::lower_bound(upTo.begin(), upTo.end(), area * (q + 0.5f) / count) - upTo.begin();
                const Triangle3& t = tris[face[std::min(k, face.size() - 1)]];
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
    centreFree();
}

// ---------------------------------------------------------------------------
// The report
// ---------------------------------------------------------------------------
// The studied body on white and alone, as asked for (StressShot).
study::Picture App::stressPicture(int w, int h, const StressShot& shot) {
    study::Picture pic;
    const std::vector<Triangle3>& own = m_stressTris;
    if (own.empty()) return pic;
    Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = Vector3Negate(lo);
    for (const Triangle3& t : own)
        for (Vector3 p : {t.a, t.b, t.c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
    RenderTexture2D rt = LoadRenderTexture(w * 2, h * 2);
    if (rt.id == 0) return pic;
    // everything else that can be switched on in the view stays out of the picture
    const OrbitCamera orbit = m_orbit;
    const std::set<int> hidden = m_hiddenBodies, picked = m_selBodies;
    const int oldView = m_stressView, oldHover = m_hoverBody;
    const int cutAxis = m_sectionAxis;
    const bool cutFlip = m_sectionFlip;
    const float cutAt = m_sectionOffset;
    bool* off[] = {&m_stressDeform, &m_section, &m_xray, &m_overhang, &m_thin, &m_interference, &m_explodeOn, &m_printOpen};
    std::vector<bool> was;
    for (bool* b : off) { was.push_back(*b); *b = false; }
    m_stressView = shot.view;
    m_stressDeform = shot.bent;
    if (shot.cut >= 0) {
        m_section = true;
        m_sectionAxis = shot.cut;
        m_sectionFlip = shot.cutFlip;
        m_sectionOffset = shot.cutAt;
    }
    m_stressPaper = true;
    m_selBodies.clear();
    m_hoverBody = -1;
    m_hiddenBodies.clear();
    for (int b : m_build.bodyIds) {
        const fea::PartAnswer* p = stressPartOf(b);  // (one that is left out isn't cut open with the rest)
        if (!p || (shot.cut >= 0 && !p->elements)) m_hiddenBodies.insert(b);
    }
    // the ball round the part fits the picture; closer when it is the part itself that fits
    m_orbit.setView(Vector3Scale(Vector3Add(lo, hi), 0.5f), shot.yaw, shot.pitch, Vector3Distance(lo, hi) * 0.52f / std::sin(22.5f * DEG2RAD));
    if (shot.close > 0) m_orbit.setView(shot.at, shot.yaw, shot.pitch, m_orbit.distance() * shot.close);
    else {
        float reach = 0;
        const Camera3D far = m_orbit.camera();
        for (const Triangle3& t : own)
            for (Vector3 p : {t.a, t.b, t.c}) {
                Vector2 q = GetWorldToScreenEx(p, far, w, h);
                reach = std::max(reach, std::max(std::fabs(q.x / w - 0.5f), std::fabs(q.y / h - 0.5f)) * 2);
            }
        if (shot.bent) {  // the bent shape has to be in it too
            const fea::Skin& skin = m_stressResult.skin;
            const float bend = stressBend();
            for (size_t t = 0; t < skin.tris.size() && t * 3 + 2 < skin.disp.size(); t++) {
                const Vector3 corner[3] = {skin.tris[t].a, skin.tris[t].b, skin.tris[t].c};
                for (int c = 0; c < 3; c++) {
                    const Vector2 q = GetWorldToScreenEx(Vector3Add(corner[c], Vector3Scale(skin.disp[t * 3 + c], bend)), far, w, h);
                    reach = std::max(reach, std::max(std::fabs(q.x / w - 0.5f), std::fabs(q.y / h - 0.5f)) * 2);
                }
            }
        }
        // room for the arrows of the loads round it
        if (reach > 0) m_orbit.setView(Vector3Scale(Vector3Add(lo, hi), 0.5f), shot.yaw, shot.pitch, m_orbit.distance() * std::min(shot.bent ? 1.5f : 1.0f, reach / (shot.bent ? 0.78f : 0.74f)));
    }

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
    if (shot.marks)
        for (const fea::HotSpot& s : m_stressResult.spots) {
            Vector2 p = GetWorldToScreenEx(s.at, cam, w, h);
            bool seen = stressSees(s.at, Vector3Normalize(Vector3Subtract(cam.position, s.at)));
            pic.marks.push_back(seen ? Vector2{p.x / w, p.y / h} : Vector2{-1, -1});
        }

    for (size_t i = 0; i < was.size(); i++) *off[i] = was[i];
    m_sectionAxis = cutAxis;
    m_sectionFlip = cutFlip;
    m_sectionOffset = cutAt;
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
    const fea::Result& R = m_stressResult;
    study::Report r;
    r.part = designName();
    if (R.parts.size() > 1) r.body = std::to_string(R.parts.size()) + " parts together";
    else if (m_build.bodyIds.size() > 1) r.body = m_doc.bodyName(m_doc.stress.body);
    std::time_t now = std::time(nullptr);
    char date[32] = "";
    if (std::tm* t = std::localtime(&now)) std::strftime(date, sizeof date, "%Y-%m-%d", t);
    r.date = date;
    // turn to where each of the weakest spots shows
    const OrbitCamera orbit = m_orbit;
    const int view = m_stressView;
    const bool bent = m_stressDeform;
    std::vector<std::pair<float, float>> spotFrom;
    for (int k = 0; k < (int)R.spots.size(); k++) {
        m_orbit = orbit;
        stressShowSpot(k);
        spotFrom.push_back({m_orbit.yaw(), m_orbit.pitch()});
    }
    m_orbit = orbit;
    m_stressView = view;
    m_stressDeform = bent;
    const int w = 960, h = 760, kind = m_doc.stress.kind;
    if (kind == 1 || kind == 2) {  // every way of shaking or buckling, seen from the side it moves across
        const int shown = m_stressShape;
        const size_t n = kind == 1 ? m_modes.modes.size() : m_buckles.modes.size();
        for (size_t k = 0; k < n; k++) {
            stressShowShape((int)k);
            Vector3 way = {0, 0, 0};
            for (size_t q = 0; q + 2 < R.nodeDisp.size(); q += 3) way = Vector3Add(way, {std::fabs(R.nodeDisp[q]), std::fabs(R.nodeDisp[q + 1]), std::fabs(R.nodeDisp[q + 2])});
            StressShot swing;
            swing.view = 3;
            swing.bent = true;
            swing.yaw = way.x > way.z ? 25.0f : 65.0f;
            swing.pitch = 18;
            r.shapes.push_back(k ? stressPicture(960, 560, swing) : stressPicture(1600, 933, swing));  // the first also fills the front page
        }
        stressShowShape(shown);
    }
    r.modes = &m_modes;
    r.buckles = &m_buckles;
    r.heat = &m_heat;
    r.drop = &m_drop;
    StressShot main;
    main.view = 1;
    main.yaw = spotFrom.empty() ? orbit.yaw() : spotFrom[0].first;
    main.pitch = spotFrom.empty() ? orbit.pitch() : spotFrom[0].second;
    StressShot shot = main;
    if (kind != 1) {
        shot.marks = true;
        r.stress = stressPicture(1600, 960, shot);
    }
    shot = main;
    shot.view = 0;
    r.setup = stressPicture(w, h, shot);
    shot.yaw += 180;
    r.setupBack = stressPicture(w, h, shot);
    using Named = std::vector<std::pair<std::string, study::Picture>>;
    auto allRound = [&](int look, Named& out) {
        const struct { const char* name; float yaw, pitch; } sides[] = {
            {"From the front, right", 40, 25}, {"From the back, right", 140, 25}, {"From the back, left", 220, 25}, {"From below, front left", 320, -30}};
        for (const auto& q : sides) {
            shot = main;
            shot.view = look;
            shot.yaw = q.yaw;
            shot.pitch = q.pitch;
            out.push_back({q.name, stressPicture(w, h, shot)});
        }
    };
    auto cutOpen = [&](int look, Vector3 at, Named& out) {
        const float along[3] = {at.x, at.y, at.z};
        const char* names[3] = {"Cut across X at %.1f mm", "Cut level, at a height of %.1f mm", "Cut across Y at %.1f mm"};
        const Vector3 lo = m_build.boundsMin, hi = m_build.boundsMax;
        const float from[3] = {lo.x, lo.y, lo.z}, to[3] = {hi.x, hi.y, hi.z};
        for (int k = 0; k < 3; k++) {
            shot = main;
            shot.view = look;
            shot.cut = k;
            // just inside the surface when the spot is on it, or there would be nothing to see
            const float edge = std::min(R.h * 0.5f, (to[k] - from[k]) * 0.2f);
            shot.cutAt = std::clamp(along[k], from[k] + edge, to[k] - edge);
            shot.yaw = k == 0 ? 60.0f : 30.0f;  // looks at the cut
            shot.pitch = k == 1 ? 50.0f : 20.0f;
            char name[64];
            std::snprintf(name, sizeof name, names[k], k == 2 ? flipped(shot.cutAt) : shot.cutAt);
            out.push_back({name, stressPicture(w, 600, shot)});
        }
    };
    shot = main;
    shot.view = 2;
    if (kind != 1) r.safety = stressPicture(w, h, shot);
    if (kind == 0 || kind == 3 || kind == 5) {
        if (R.layerYield > 0) { shot.view = 4; r.layers = stressPicture(w, h, shot); }
        shot.view = 3;
        r.move = stressPicture(w, h, shot);
        shot.view = 1;
        shot.bent = true;
        r.bent = stressPicture(w, h, shot);
        r.bend = stressBend();
        for (size_t k = 0; k < R.spots.size(); k++) {
            shot = main;
            shot.yaw = spotFrom[k].first;
            shot.pitch = spotFrom[k].second;
            shot.at = R.spots[k].at;
            shot.close = 0.38f;
            r.spots.push_back(stressPicture(w, h, shot));
        }
    }
    if (kind == 0 || kind == 5) {
        allRound(1, r.sides);
        if (!R.spots.empty()) cutOpen(1, R.spots[0].at, r.cuts);
    }
    if (kind == 3) {
        const size_t hot = std::max_element(m_heat.temp.begin(), m_heat.temp.end()) - m_heat.temp.begin();
        shot = main;
        shot.view = 5;
        shot.yaw = 40;
        shot.pitch = 25;
        r.warm = stressPicture(1600, 960, shot);
        allRound(5, r.warmSides);
        r.warmSides.erase(r.warmSides.begin() + 1);  // three from outside and three cuts fill one page
        if (!R.joints.empty()) cutOpen(5, R.joints[0].at, r.warmSides);  // where the heat goes from part to part
        else if (hot < R.nodeAt.size()) cutOpen(5, R.nodeAt[hot], r.warmSides);
        size_t first, end;
        if (R.parts.size() == 1 && stressBody(first, end)) {  // the same heat in the other materials
            const fea::Setup s = study::makeSetup(m_doc.stress, m_stressFound, m_build.tris, first, end);
            fea::HeatSetup warm = study::makeHeat(m_doc.stress, m_stressFound, m_build.tris, first, end);
            std::vector<Triangle3> places = s.tris;
            places.insert(places.end(), s.spots.begin(), s.spots.end());
            for (size_t m = 0; m < fea::materials().size(); m++) {
                warm.material = fea::thermalOf((int)m);
                const fea::Heat q = fea::heat(R, places, warm);
                if (!q.ok) { r.warmest.clear(); break; }
                r.warmest.push_back(q.highest);
            }
        }
    }
    std::string pdf, err = study::reportPdf(r, m_doc.stress, m_stressResult, pdf);
    if (!err.empty()) return err;
    return lib::writeFile(path, pdf) ? "" : "Could not write " + path;
}

// First call asks for the file; the pictures are made before the next frame is drawn.
void App::exportStressReport() {
    if (m_stressReportPending.empty()) {
        if (missingSteps([this] { exportStressReport(); })) return;
        m_stressReportPending = askExportFile("PDF report", "pdf", designName() + " " + study::reportName(m_doc.stress.kind) + ".pdf");
        return;
    }
    std::string path = m_stressReportPending;
    m_stressReportPending.clear();
    std::string err = writeStressReport(path);
    message(err.empty() ? "Saved the report as " + path : err);
}
