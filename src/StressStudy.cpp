// From a saved stress study to numbers, words and a report (see StressStudy.h).
#include "StressStudy.h"

#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace study {

const char* kindName(int kind) { return kind == 1 ? "Pressure" : kind == 2 ? "Twist" : "Force"; }
const char* unitName(int kind) { return kind == 1 ? "MPa" : kind == 2 ? "Nm" : "N"; }
float startAmount(int kind) { return kind == 1 ? 0.1f : kind == 2 ? 1.0f : 100.0f; }
int dirCount(int kind) { return kind == 0 ? 9 : 2; }
const char* dirName(int kind, int dir) {
    static const char* force[] = {"Push in", "Pull out", "Down", "Up", "Along +X", "Along -X", "Along -Y", "Along +Y", "Own way"};
    if (kind == 1) return dir ? "Suck out" : "Push in";
    if (kind == 2) return dir ? "Counter" : "Clockwise";
    return force[std::clamp(dir, 0, 8)];
}
std::string holdName(const StressStudy&, int index) { return "Held " + std::to_string(index + 1); }
std::string loadName(const StressStudy& s, int index) {
    int n = 1, kind = index < (int)s.loads.size() ? s.loads[index].kind : 0;
    for (int i = 0; i < index && i < (int)s.loads.size(); i++) n += s.loads[i].kind == kind;
    return kindName(kind) + (" " + std::to_string(n));
}
std::string solvedName(const StressStudy& s, int index) {
    if (index < 0) return "";
    return index < (int)s.loads.size() ? loadName(s, index) : anyWeight(s) && index == (int)s.loads.size() ? "its own weight" : "the heat";
}
std::string heatName(const StressStudy& s, int index) {
    int n = 1;
    for (int i = 0; i < index; i++) n += s.warm[i].fixed == s.warm[index].fixed;
    return (s.warm[index].fixed ? "Temp " : "Heater ") + std::to_string(n);
}
std::string shortNum(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3g", std::fabs(v) < 5e-4f ? 0.0 : (double)v);
    return b;
}

std::string num3(float v) {
    float a = std::fabs(v);
    char b[32];
    std::snprintf(b, sizeof b, "%.*f", a >= 100 ? 0 : a >= 10 ? 1 : a >= 1 ? 2 : a >= 0.1f ? 3 : 4, v);
    return b;
}
static std::string plain(float v) {  // a number as typed: 100, 0.25
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

// ---------------------------------------------------------------------------
// Load cases
// ---------------------------------------------------------------------------
StressStudy openCase(StressStudy s, int at) {
    if (at < 0 || at >= (int)s.cases.size()) return s;
    s.cases[s.caseAt].weight = s.weight;
    s.weight = s.cases[at].weight;
    for (StressLoad& l : s.loads) {
        l.sizes.resize(s.cases.size(), 0.0f);
        l.sizes[s.caseAt] = l.amount;
        l.amount = l.sizes[at];
    }
    s.caseAt = at;
    return s;
}

void addCase(StressStudy& s) {
    if ((int)s.cases.size() >= kMostCases) return;
    if (s.cases.empty()) { s.cases.push_back({"Case 1", s.weight}); s.caseAt = 0; }
    int n = (int)s.cases.size() + 1;  // a name that is free
    auto taken = [&] { for (const StressCase& c : s.cases) if (c.name == "Case " + std::to_string(n)) return true; return false; };
    while (taken()) n++;
    s = openCase(s, s.caseAt);  // (what is open goes into its own case first)
    s.cases.push_back({"Case " + std::to_string(n), s.weight});
    for (StressLoad& l : s.loads) l.sizes.push_back(l.amount);
    s = openCase(s, (int)s.cases.size() - 1);
}

void removeCase(StressStudy& s, int at) {
    if (at < 0 || at >= (int)s.cases.size()) return;
    if (s.cases.size() < 2) { s.cases.clear(); s.caseAt = 0; for (StressLoad& l : s.loads) l.sizes.clear(); return; }
    if (at == s.caseAt) s = openCase(s, at ? at - 1 : 1);
    else s = openCase(s, s.caseAt);
    s.cases.erase(s.cases.begin() + at);
    for (StressLoad& l : s.loads) l.sizes.erase(l.sizes.begin() + at);
    if (s.caseAt > at) s.caseAt--;
    if (s.cases.size() == 1) removeCase(s, 0);  // one is the same as none
}

bool anyWeight(const StressStudy& s) {
    if (s.weight) return true;
    for (int c = 0; c < (int)s.cases.size(); c++) if (c != s.caseAt && s.cases[c].weight) return true;
    return false;
}

std::vector<fea::Tried> tryCases(const StressStudy& s, const fea::Result& r) {
    std::vector<fea::Tried> out;
    for (int c = 0; c < (int)s.cases.size(); c++) out.push_back(fea::tryAmounts(r, amounts(openCase(s, c))));
    return out;
}

int worstCase(const std::vector<fea::Tried>& tried) {
    int worst = -1;
    for (int c = 0; c < (int)tried.size(); c++) if (worst < 0 || tried[c].safety < tried[worst].safety) worst = c;
    return worst;
}

// ---------------------------------------------------------------------------
// Faces
// ---------------------------------------------------------------------------
int findFace(const std::vector<Triangle3>& tris, size_t first, size_t end, StressFace& f) {
    if (Vector3Length(f.n) < 0.5f) return -1;
    // the triangle on the line through the point, square to the face: the closest one, in or out
    int best = -1;
    float bestD = 1e30f;
    Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = Vector3Negate(lo);
    for (size_t k = first; k < end; k++) {
        const Triangle3& t = tris[k];
        for (Vector3 p : {t.a, t.b, t.c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
        float facing = Vector3DotProduct(t.normal, f.n);
        if (facing < 0.9f) continue;
        float d = Vector3DotProduct(Vector3Subtract(t.a, f.p), t.normal) / facing;
        if (std::fabs(d) >= std::fabs(bestD)) continue;
        Vector3 q = Vector3Add(f.p, Vector3Scale(f.n, d));
        auto side = [&](Vector3 a, Vector3 b) {
            Vector3 e = Vector3Subtract(b, a);
            return Vector3DotProduct(Vector3CrossProduct(e, Vector3Subtract(q, a)), t.normal) / std::max(1e-6f, Vector3Length(e));
        };
        float s0 = side(t.a, t.b), s1 = side(t.b, t.c), s2 = side(t.c, t.a);
        const float slack = 1e-3f;  // mm
        if ((s0 >= -slack && s1 >= -slack && s2 >= -slack) || (s0 <= slack && s1 <= slack && s2 <= slack)) { best = (int)k; bestD = d; }
    }
    if (best >= 0) {
        if (std::fabs(bestD) > 1e-3f) f.p = Vector3Add(f.p, Vector3Scale(f.n, bestD));
        if (Vector3DotProduct(tris[best].normal, f.n) < 0.99999f) f.n = tris[best].normal;
        return best;
    }
    // it slid sideways: the nearest triangle facing the same way, if it is close
    const float reach = std::max(1.0f, 0.05f * Vector3Distance(lo, hi));
    bestD = reach;
    for (size_t k = first; k < end; k++) {
        if (Vector3DotProduct(tris[k].normal, f.n) < 0.95f) continue;
        float d = fea::pointTriangle(f.p, tris[k]);
        if (d < bestD) { bestD = d; best = (int)k; }
    }
    if (best >= 0) {
        const Triangle3& t = tris[best];
        f.p = Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), 1.0f / 3);
        f.n = t.normal;
    }
    return best;
}

static Bodies oneBody(const StressStudy& s, size_t first, size_t end) { return {{s.body, "", s.material, first, end}}; }

Found findFaces(const std::vector<Triangle3>& tris, size_t first, size_t end, StressStudy& s) { return findFaces(tris, oneBody(s, first, end), s); }

Found findFaces(const std::vector<Triangle3>& tris, const Bodies& bodies, StressStudy& s) {
    Found out;
    auto look = [&](std::vector<StressFace>& faces, const std::string& name) {
        std::vector<std::vector<int>> list;
        for (StressFace& f : faces) {
            int on = 0;
            while (on < (int)bodies.size() && bodies[on].id != (f.body < 0 ? s.body : f.body)) on++;
            const size_t first = on < (int)bodies.size() ? bodies[on].first : 0, end = on < (int)bodies.size() ? bodies[on].end : 0;
            int seed = findFace(tris, first, end, f);
            list.push_back(seed < 0 ? std::vector<int>{} : fea::smoothFace(tris, first, end, seed));
            if (seed >= 0 && f.spot > 0) {
                if (out.all.empty()) out.all = tris;
                std::vector<Triangle3> place = spotOn(tris, list.back(), f.p, f.n, f.spot);
                list.back().clear();
                for (const Triangle3& t : place) { list.back().push_back((int)out.all.size()); out.all.push_back(t); out.placeBody.push_back(on); }
                if (place.empty()) seed = -1;
            }
            if (seed < 0 && !out.lost) { out.lost = true; out.firstLost = name; }
        }
        return list;
    };
    for (size_t i = 0; i < s.holds.size(); i++) out.holds.push_back(look(s.holds[i].faces, holdName(s, (int)i)));
    for (size_t i = 0; i < s.loads.size(); i++) out.loads.push_back(look(s.loads[i].faces, loadName(s, (int)i)));
    for (size_t i = 0; i < s.warm.size(); i++) out.warm.push_back(look(s.warm[i].faces, heatName(s, (int)i)));
    return out;
}

std::vector<Triangle3> spotOn(const std::vector<Triangle3>& tris, const std::vector<int>& face, Vector3 p, Vector3 n, float wide) {
    std::vector<Triangle3> out;
    const float r = wide / 2;
    const int sides = 24;
    const Vector3 u = Vector3Normalize(Vector3Perpendicular(n)), v = Vector3CrossProduct(n, u);
    std::vector<Vector3> poly, next;
    for (int k : face) {
        const Triangle3& t = tris[k];
        if (Vector3DotProduct(t.normal, n) < 0.2f || fea::pointTriangle(p, t) > r) continue;  // (round the back of a shaft)
        poly = {t.a, t.b, t.c};
        for (int s = 0; s < sides && poly.size() > 2; s++) {  // cut by each side of a 24-sided prism
            const float a = 2 * PI * s / sides;
            const Vector3 way = Vector3Add(Vector3Scale(u, std::cos(a)), Vector3Scale(v, std::sin(a)));
            next.clear();
            for (size_t i = 0; i < poly.size(); i++) {
                const Vector3 q0 = poly[i], q1 = poly[(i + 1) % poly.size()];
                const float d0 = Vector3DotProduct(Vector3Subtract(q0, p), way) - r, d1 = Vector3DotProduct(Vector3Subtract(q1, p), way) - r;
                if (d0 <= 0) next.push_back(q0);
                if ((d0 <= 0) != (d1 <= 0)) next.push_back(Vector3Lerp(q0, q1, d0 / (d0 - d1)));
            }
            poly.swap(next);
        }
        for (size_t i = 2; i < poly.size(); i++) out.push_back({poly[0], poly[i - 1], poly[i], t.normal});
    }
    return out;
}

bool putOnFace(const std::vector<Triangle3>& tris, size_t first, size_t end, StressFace& f, Vector3 to) {
    StressFace old = f;
    const int seed = findFace(tris, first, end, old);
    if (seed < 0) return false;
    float best = 1e30f;
    for (int k : fea::smoothFace(tris, first, end, seed)) {
        const Vector3 q = fea::closestOnTriangle(to, tris[k]);
        const float d = Vector3Distance(q, to);
        if (d < best) { best = d; f.p = q; f.n = tris[k].normal; }
    }
    return true;
}

std::vector<int> allTris(const std::vector<std::vector<int>>& faces) {
    std::vector<int> all;
    for (const auto& f : faces) all.insert(all.end(), f.begin(), f.end());
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    return all;
}

static float doubleArea(const Triangle3& t) {
    return Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
}

Vector3 forceDir(const std::vector<Triangle3>& tris, const std::vector<int>& face, const StressLoad& l) {
    const int dir = l.dir;
    if (dir == 8) return Vector3Length(l.way) > 1e-6f ? Vector3Normalize(l.way) : Vector3{0, 0, 0};
    switch (dir) {
    case 2: return {0, -1, 0};
    case 3: return {0, 1, 0};
    case 4: return {1, 0, 0};
    case 5: return {-1, 0, 0};
    case 6: return {0, 0, 1};
    case 7: return {0, 0, -1};
    default: break;
    }
    // push in / pull out: along the faces' average outward direction
    Vector3 n = {0, 0, 0};
    float area = 0;
    for (int k : face) {
        float a = doubleArea(tris[k]);
        n = Vector3Add(n, Vector3Scale(tris[k].normal, a));
        area += a;
    }
    if (Vector3Length(n) < 0.01f * area || area <= 0) return {0, 0, 0};  // a whole hole wall: no such direction
    n = Vector3Normalize(n);
    return dir == 1 ? n : Vector3Negate(n);
}

Vector3 faceMiddle(const std::vector<Triangle3>& tris, const std::vector<int>& face) {
    Vector3 c = {0, 0, 0};
    float area = 0;
    for (int k : face) {
        const Triangle3& t = tris[k];
        float a = doubleArea(t);
        c = Vector3Add(c, Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), a / 3));
        area += a;
    }
    return area > 0 ? Vector3Scale(c, 1 / area) : c;
}

Vector3 layerDir(int layers) {
    return layers == 1 ? Vector3{0, 1, 0} : layers == 2 ? Vector3{1, 0, 0} : layers == 3 ? Vector3{0, 0, 1} : Vector3{0, 0, 0};
}

// Triangle numbers of the whole design (and the round places past its end) as numbers in a Setup of only these bodies.
static std::vector<int> ownNumbers(std::vector<int> list, const Bodies& bodies, size_t whole) {
    size_t all = 0;
    for (const Body& b : bodies) all += b.end - b.first;
    for (int& k : list) {
        if (k >= (int)whole) { k = (int)(k - whole + all); continue; }
        size_t before = 0;
        for (const Body& b : bodies) {
            if (k >= (int)b.first && k < (int)b.end) { k = (int)(k - b.first + before); break; }
            before += b.end - b.first;
        }
    }
    return list;
}

fea::Setup makeSetup(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, size_t first, size_t end) {
    return makeSetup(s, found, tris, oneBody(s, first, end));
}
fea::HeatSetup makeHeat(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, size_t first, size_t end) {
    return makeHeat(s, found, tris, oneBody(s, first, end));
}

fea::Setup makeSetup(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, const Bodies& bodies) {
    fea::Setup out;
    const int known = (int)fea::materials().size() - 1;
    for (const Body& b : bodies) {
        out.tris.insert(out.tris.end(), tris.begin() + b.first, tris.begin() + b.end);
        const int m = std::clamp(b.material, 0, known);
        const fea::Material& mat = fea::materials()[m];
        out.parts.push_back({b.name, mat, b.end - b.first, mat.layer > 0 ? s.infill / 100 : 1, m});  // metals are not printed
    }
    if (!found.all.empty()) out.spots.assign(found.all.begin() + tris.size(), found.all.end());
    out.spotPart = found.placeBody;
    out.join = s.join;
    auto local = [&](std::vector<int> list) { return ownNumbers(std::move(list), bodies, tris.size()); };
    for (size_t i = 0; i < s.holds.size(); i++) out.supports.push_back({local(allTris(found.holds[i])), s.holds[i].kind == 1});
    std::vector<float> size = amounts(s);
    out.noLoads = s.kind == 1 || s.kind == 3;
    for (size_t i = 0; i < s.loads.size() && s.kind != 1; i++) {
        fea::Load l;
        std::vector<int> face = allTris(found.loads[i]);
        l.kind = s.loads[i].kind == 1 ? fea::LoadKind::Pressure : s.loads[i].kind == 2 ? fea::LoadKind::Twist : fea::LoadKind::Force;
        l.dir = forceDir(found.from(tris), face, s.loads[i]);
        l.tris = local(face);
        l.amount = size[i];
        l.name = loadName(s, (int)i);
        if (const auto& f = s.loads[i].faces; f.size() == 1 && f[0].spot > 0) {  // round a point: straight out of the part
            l.ownAxis = true;
            l.axisAt = f[0].p;
            l.axisDir = f[0].n;
        }
        out.loads.push_back(l);
    }
    if (anyWeight(s) && s.kind != 1) {
        fea::Load l;
        l.kind = fea::LoadKind::Weight;
        l.name = "Own weight";
        l.amount = s.weight ? 1.0f : 0.0f;
        out.loads.push_back(l);
    }
    out.material = fea::materials()[std::clamp(s.material, 0, known)];
    static const int cubes[] = {5000, 15000, 40000};
    out.targetElements = cubes[std::clamp(s.detail, 0, 2)];
    out.layers = layerDir(s.layers);
    out.infill = out.material.layer > 0 ? s.infill / 100 : 1;
    out.walls = s.walls;
    return out;
}

std::vector<float> amounts(const StressStudy& s) {
    std::vector<float> out;
    if (s.kind == 1) return out;  // vibration: how it shakes does not depend on the loads
    for (const StressLoad& l : s.loads)
        // twist: Nm -> N mm, and clockwise seen from outside is against the right-hand rule
        out.push_back(l.kind == 2 ? l.amount * (l.dir ? 1000.0f : -1000.0f) : l.kind == 1 && l.dir ? -l.amount : l.amount);
    if (anyWeight(s)) out.push_back(s.weight ? 1.0f : 0.0f);
    if (s.kind == 3) out.push_back(1);  // the heat
    return out;
}

fea::HeatSetup makeHeat(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, const Bodies& bodies) {
    fea::HeatSetup out;
    out.air = s.air;
    out.cooling = s.cooling;
    out.material = fea::thermalOf(s.material);
    if (bodies.size() > 1) for (const Body& b : bodies) out.parts.push_back(fea::thermalOf(b.material));
    for (size_t i = 0; i < s.warm.size(); i++) {
        out.sources.push_back({ownNumbers(allTris(found.warm[i]), bodies, tris.size()), s.warm[i].fixed, s.warm[i].amount});
    }
    return out;
}

Softest softest(const fea::Result& r, const fea::Heat& h) {
    std::vector<float> top(r.parts.size(), -1e30f);
    for (size_t c = 0; c < r.cornerNode.size(); c++)
        if ((size_t)r.cornerNode[c] < h.temp.size()) top[r.cornerPart[c]] = std::max(top[r.cornerPart[c]], h.temp[r.cornerNode[c]]);
    Softest out;
    float least = 1e30f;
    for (size_t p = 0; p < top.size(); p++) {
        const float soft = fea::thermalOf(r.parts[p].material).soft;
        if (top[p] > -1e29f && soft - top[p] < least) { least = soft - top[p]; out = {(int)p, top[p], soft}; }
    }
    return out;
}

std::string jointName(const fea::Result& r, const fea::Joint& j) { return r.parts[j.a].name + " - " + r.parts[j.b].name; }

std::string jointText(const fea::Joint& j) {
    const float all = Vector3Length(j.force);
    std::string out = shortNum(all) + " N";
    if (j.pull > 0.05f * std::max(all, 1e-3f)) out += ", pulls apart with " + shortNum(j.pull) + " N";
    return out;
}

const char* swayText(const fea::Mode& m) {
    const int most = m.share[0] > m.share[1] ? (m.share[0] > m.share[2] ? 0 : 2) : m.share[1] > m.share[2] ? 1 : 2;
    if (m.share[most] < 0.03f) return "twists or ripples";
    static const char* names[] = {"sways along X", "up and down", "sways along Y"};
    return names[most];
}

std::string trustText(const fea::Trust& t, int& good) {
    char b[128];
    const float most = std::max(std::fabs(t.moveChange), std::fabs(t.stressChange)) * 100;
    good = !t.ok ? 1 : t.sharp ? 0 : most < 5 ? 2 : 1;
    if (!t.ok) return "Could not be checked with finer cubes";
    if (t.sharp) std::snprintf(b, sizeof b, "Peak rises %.0f%%: sharp corner, round it", t.stressChange * 100);
    else if (most < 5) std::snprintf(b, sizeof b, "Good: finer cubes change it %.0f%%", std::max(1.0f, most));
    else std::snprintf(b, sizeof b, "Off by about %.0f%%: choose Fine cubes", most);
    return b;
}

// ---------------------------------------------------------------------------
// Words
// ---------------------------------------------------------------------------
const char* verdict(float safety) { return safety >= 2 ? "holds" : safety >= 1 ? "close to the limit" : "breaks"; }
std::string factorText(float safety) {
    if (!(safety < 100)) return "100+";
    char b[16];
    std::snprintf(b, sizeof b, "%.1f", std::floor(safety * 10 + 1e-3f) / 10);
    return b;
}

std::string facesText(const std::vector<StressFace>& faces) {
    size_t points = 0;
    for (const StressFace& f : faces) points += f.spot > 0;
    const size_t n = faces.size() - points;
    std::string out;
    if (n || !points) out = std::to_string(n) + (n == 1 ? " face" : " faces");
    if (points) out += (n ? " + " : "") + std::to_string(points) + (points == 1 ? " point" : " points");
    return out;
}
std::string holdText(const StressStudy& s, int i) {
    return holdName(s, i) + ": " + (s.holds[i].kind ? "slides along " : "fixed, ") + facesText(s.holds[i].faces);
}
std::string loadText(const StressStudy& s, int i) {
    const StressLoad& l = s.loads[i];
    const Vector3 way = toUser(l.way);
    char own[64];
    std::snprintf(own, sizeof own, "along (%.3g, %.3g, %.3g)", way.x, way.y, way.z);
    std::string dir = l.kind == 0 && l.dir == 8 ? own : l.kind == 2 ? (l.dir ? "counter-clockwise" : "clockwise") : dirName(l.kind, l.dir);
    if (dir[0] >= 'A' && dir[0] <= 'Z') dir[0] = (char)(dir[0] - 'A' + 'a');
    return loadName(s, i) + ": " + plain(l.amount) + " " + unitName(l.kind) + ", " + dir + ", " + facesText(l.faces);
}

std::string mostText(const StressStudy& s, const fea::Result& r, int load, float target) {
    float k = fea::mostAmount(r, amounts(s), load, target);
    if (k < 0) return "nothing";
    if (k >= 1e9f) return "no limit";
    if (s.loads[load].kind == 2) k /= 1000;  // N mm -> Nm
    return num3(k) + " " + unitName(s.loads[load].kind);
}

std::string layerText(int layers) {
    return layers == 1 ? "standing as it is drawn (layers along Z)" : layers == 2 ? "on its side (layers along X)" : layers == 3 ? "on its side (layers along Y)" : "layers not counted";
}

}  // namespace study
