// From a saved stress study to numbers, words and a report (see StressStudy.h).
#include "StressStudy.h"
#include "Drawing.h"

#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace study {

const char* kindName(int kind) { return kind == 1 ? "Pressure" : kind == 2 ? "Twist" : "Force"; }
const char* unitName(int kind) { return kind == 1 ? "MPa" : kind == 2 ? "Nm" : "N"; }
float startAmount(int kind) { return kind == 1 ? 0.1f : kind == 2 ? 1.0f : 100.0f; }
int dirCount(int kind) { return kind == 0 ? 9 : 2; }
const char* dirName(int kind, int dir) {
    static const char* force[] = {"Push in", "Pull out", "Down", "Up", "Along +X", "Along -X", "Along +Z", "Along -Z", "Own way"};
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
    return index < (int)s.loads.size() ? loadName(s, index) : s.weight && index == (int)s.loads.size() ? "its own weight" : "the heat";
}
std::string heatName(const StressStudy& s, int index) {
    int n = 1;
    for (int i = 0; i < index; i++) n += s.warm[i].fixed == s.warm[index].fixed;
    return (s.warm[index].fixed ? "Temp " : "Heater ") + std::to_string(n);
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

Found findFaces(const std::vector<Triangle3>& tris, size_t first, size_t end, StressStudy& s) {
    Found out;
    auto look = [&](std::vector<StressFace>& faces, const std::string& name) {
        std::vector<std::vector<int>> list;
        for (StressFace& f : faces) {
            int seed = findFace(tris, first, end, f);
            list.push_back(seed < 0 ? std::vector<int>{} : fea::smoothFace(tris, first, end, seed));
            if (seed >= 0 && f.spot > 0) {
                if (out.all.empty()) out.all = tris;
                std::vector<Triangle3> place = spotOn(tris, list.back(), f.p, f.n, f.spot);
                list.back().clear();
                for (const Triangle3& t : place) { list.back().push_back((int)out.all.size()); out.all.push_back(t); }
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

fea::Setup makeSetup(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, size_t first, size_t end) {
    fea::Setup out;
    out.tris.assign(tris.begin() + first, tris.begin() + end);
    const int whole = (int)tris.size();
    if (!found.all.empty()) out.spots.assign(found.all.begin() + whole, found.all.end());
    auto local = [&](std::vector<int> list) {
        for (int& k : list) k = k < whole ? k - (int)first : k - whole + (int)(end - first);
        return list;
    };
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
    if (s.weight && s.kind != 1) {
        fea::Load l;
        l.kind = fea::LoadKind::Weight;
        l.name = "Own weight";
        out.loads.push_back(l);
    }
    out.material = fea::materials()[std::clamp(s.material, 0, (int)fea::materials().size() - 1)];
    static const int cubes[] = {5000, 15000, 40000};
    out.targetElements = cubes[std::clamp(s.detail, 0, 2)];
    if (s.kind == 5) out.targetElements = out.targetElements * 2 / 5;  // the room to grow into is cubes too
    if (out.material.layer > 0) {  // metals are not printed
        out.layers = layerDir(s.layers);
        out.infill = s.infill / 100;
        out.walls = s.walls;
    }
    return out;
}

std::vector<float> amounts(const StressStudy& s) {
    std::vector<float> out;
    if (s.kind == 1) return out;  // vibration: how it shakes does not depend on the loads
    for (const StressLoad& l : s.loads)
        // twist: Nm -> N mm, and clockwise seen from outside is against the right-hand rule
        out.push_back(l.kind == 2 ? l.amount * (l.dir ? 1000.0f : -1000.0f) : l.kind == 1 && l.dir ? -l.amount : l.amount);
    if (s.weight) out.push_back(1);
    if (s.kind == 3) out.push_back(1);  // the heat
    return out;
}

fea::HeatSetup makeHeat(const StressStudy& s, const Found& found, const std::vector<Triangle3>& tris, size_t first, size_t end) {
    fea::HeatSetup out;
    out.air = s.air;
    out.cooling = s.cooling;
    out.material = fea::thermalOf(s.material);
    const int whole = (int)tris.size();
    for (size_t i = 0; i < s.warm.size(); i++) {
        fea::HeatSource h{allTris(found.warm[i]), s.warm[i].fixed, s.warm[i].amount};
        for (int& k : h.tris) k = k < whole ? k - (int)first : k - whole + (int)(end - first);
        out.sources.push_back(h);
    }
    return out;
}

const char* swayText(const fea::Mode& m) {
    const int most = m.share[0] > m.share[1] ? (m.share[0] > m.share[2] ? 0 : 2) : m.share[1] > m.share[2] ? 1 : 2;
    if (m.share[most] < 0.03f) return "twists or ripples";
    static const char* names[] = {"sways along X", "up and down", "sways along Z"};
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
    char own[64];
    std::snprintf(own, sizeof own, "along (%.3g, %.3g, %.3g)", l.way.x, l.way.y, l.way.z);
    std::string dir = l.kind == 0 && l.dir == 8 ? own : l.kind == 2 ? (l.dir ? "counter-clockwise" : "clockwise") : dirName(l.kind, l.dir);
    if (dir[0] >= 'A' && dir[0] <= 'Z') dir[0] = (char)(dir[0] - 'A' + 'a');
    return loadName(s, i) + ": " + plain(l.amount) + " " + unitName(l.kind) + ", " + dir + ", " + facesText(l.faces);
}

// ---------------------------------------------------------------------------
// The report (PDF, A4 pages)
// ---------------------------------------------------------------------------
namespace {

constexpr float kPageW = 210, kPageH = 297;  // mm
const Color kInk = {30, 32, 36, 255}, kGrey = {105, 110, 118, 255}, kRule = {190, 194, 200, 255};

// UTF-8 to the letters a standard PDF font has (others become '?')
std::string latin1(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        int len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        unsigned cp = c < 0x80 ? c : 0x3F;
        if (len == 2 && i + 1 < s.size()) cp = ((c & 0x1Fu) << 6) | ((unsigned char)s[i + 1] & 0x3Fu);
        out.push_back((char)(cp < 256 ? cp : '?'));
        i += len;
    }
    return out;
}
std::string escaped(const std::string& s) {
    std::string out;
    for (char ch : latin1(s)) {
        if (ch == '(' || ch == ')' || ch == '\\') out.push_back('\\');
        if ((unsigned char)ch >= 32) out.push_back(ch);
    }
    return out;
}

// Draws on the page in mm, y down from the top.
struct Page {
    std::ostringstream out;
    Page() { out.setf(std::ios::fixed); out.precision(3); }
    static float pt(float mm) { return mm * 72 / 25.4f; }
    void colour(Color c, const char* op) { out << c.r / 255.0f << " " << c.g / 255.0f << " " << c.b / 255.0f << " " << op << " "; }
    static float width(const std::string& s, float h, bool bold) { return dwg::helveticaWidth(s, h) * (bold ? 1.07f : 1.0f); }
    void text(const std::string& s, float x, float y, float h, Color c = kInk, bool bold = false, int align = 0) {
        if (align) x -= width(s, h, bold) * (align == 1 ? 0.5f : 1.0f);
        colour(c, "rg");
        out << "BT /F" << (bold ? 2 : 1) << " " << pt(h) << " Tf " << pt(x) << " " << pt(kPageH - y) << " Td (" << escaped(s) << ") Tj ET\n";
    }
    void rect(float x, float y, float w, float h, Color c) {
        colour(c, "rg");
        out << pt(x) << " " << pt(kPageH - y - h) << " " << pt(w) << " " << pt(h) << " re f\n";
    }
    void line(float x0, float y0, float x1, float y1, Color c, float w = 0.2f) {
        colour(c, "RG");
        out << pt(w) << " w " << pt(x0) << " " << pt(kPageH - y0) << " m " << pt(x1) << " " << pt(kPageH - y1) << " l S\n";
    }
    void image(const char* name, float x, float y, float w, float h) {
        out << "q " << pt(w) << " 0 0 " << pt(h) << " " << pt(x) << " " << pt(kPageH - y - h) << " cm /" << name << " Do Q\n";
    }
};

// zlib wrapping (header, check sum) round raylib's raw deflate: what PDF calls FlateDecode
std::string deflated(const std::vector<unsigned char>& raw) {
    int size = 0;
    unsigned char* d = CompressData(raw.data(), (int)raw.size(), &size);
    std::string out = "\x78\x01";
    if (d) out.append((const char*)d, size);
    MemFree(d);
    unsigned a = 1, b = 0;
    for (unsigned char c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    for (unsigned v : {b >> 8, b, a >> 8, a}) out.push_back((char)(v & 255));
    return out;
}

std::string shortened(std::string s, float h, float maxW) {
    if (dwg::helveticaWidth(s, h) <= maxW) return s;
    while (!s.empty() && dwg::helveticaWidth(s + "...", h) > maxW) {
        while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    }
    return s + "...";
}

}  // namespace

namespace {

Color safetyInk(float sf) { return sf >= 2 ? Color{40, 145, 70, 255} : sf >= 1 ? Color{205, 110, 20, 255} : Color{200, 45, 40, 255}; }
constexpr float kLeft = 16, kWide = kPageW - 2 * kLeft, kGap = 6, kHalf = (kWide - kGap) / 2;
constexpr float kText = 3.5f, kSmall = 3.1f, kRow = 5.6f, kBottom = kPageH - 18;

// The pages, the pictures on them, and the things every page has.
struct Book {
    std::vector<Page> pages;
    std::vector<const Picture*> pics;
    std::string part, date;
    float y = 0;  // where the next thing goes

    Page& p() { return pages.back(); }
    void page(const std::string& title, const std::string& under = "") {
        pages.emplace_back();
        p().text(title, kLeft, 24, 6.4f, kInk, true);
        p().text(shortened(part, kText, 80), kLeft + kWide, 24, kText, kGrey, false, 2);
        p().line(kLeft, 28, kLeft + kWide, 28, kRule, 0.3f);
        y = 34;
        if (!under.empty()) { words(under, kLeft, kWide, kText, kGrey); y += 2; }
    }
    // Text broken over lines at `wide` mm.
    void words(const std::string& s, float x, float wide, float h, Color c = kInk) {
        std::istringstream in(s);
        std::string word, line;
        auto flush = [&] { p().text(line, x, y, h, c); y += h * 1.42f; };
        while (in >> word) {
            std::string longer = line.empty() ? word : line + " " + word;
            if (!line.empty() && Page::width(longer, h, false) > wide) { flush(); line = word; }
            else line = longer;
        }
        if (!line.empty()) flush();
    }
    void heading(const std::string& t, float x, float wide) {
        p().text(t, x, y, 4.2f, kInk, true);
        p().line(x, y + 1.8f, x + wide, y + 1.8f, kRule);
        y += 7;
    }
    // A picture in a thin frame, as wide as asked; the caption stands above it. Returns its height with the caption.
    float picture(const Picture& pic, float x, float top, float w, const std::string& caption) {
        const float h = pic.w > 0 ? w * pic.h / pic.w : w * 0.7f, py = top + 4.6f;
        p().text(shortened(caption, 3.4f, w), x, top + 3, 3.4f, kGrey);
        if (pic.w > 0) {
            pics.push_back(&pic);
            p().image(("Im" + std::to_string(pics.size())).c_str(), x, py, w, h);
        }
        p().line(x, py, x + w, py, kRule); p().line(x, py + h, x + w, py + h, kRule);
        p().line(x, py, x, py + h, kRule); p().line(x + w, py, x + w, py + h, kRule);
        for (size_t i = 0; i < pic.marks.size(); i++) {
            Vector2 m = pic.marks[i];
            if (m.x < 0 || m.x > 1 || m.y < 0 || m.y > 1) continue;
            const float mx = x + m.x * w, my = py + m.y * h;
            const float bx = std::clamp(mx + 5, x + 1, x + w - 6), by = std::clamp(my - 9, py + 1, py + h - 6);
            p().line(mx, my, bx + 2.5f, by + 2.5f, kInk, 0.3f);
            number((int)i + 1, bx, by);
        }
        return h + 4.6f;
    }
    void number(int n, float x, float top) {
        p().rect(x, top, 5, 5, kInk);
        p().text(std::to_string(n), x + 2.5f, top + 3.7f, 3.4f, WHITE, true, 1);
    }
    template <typename Fn>
    void scale(float x, float top, float w, Fn&& colour, const std::string& from, const std::string& mid, const std::string& to) {
        const int n = 72;
        for (int i = 0; i < n; i++) p().rect(x + w * i / n, top, w / n + 0.05f, 2.6f, colour((float)i / (n - 1)));
        p().text(from, x, top + 6, 3, kGrey);
        if (!mid.empty()) p().text(mid, x + w / 2, top + 6, 3, kGrey, false, 1);
        p().text(to, x + w, top + 6, 3, kGrey, false, 2);
    }
    // A table: the first column left, the others right-aligned at the given right edges.
    void row(const std::vector<std::string>& cells, const std::vector<float>& ends, float x, bool head = false, Color c = kInk, bool strong = false) {
        const float h = head ? kSmall : kText;
        for (size_t i = 0; i < cells.size(); i++) {
            if (i == 0) p().text(shortened(cells[0], h, ends[0]), x, y, h, head ? kGrey : kInk, strong && !head);
            else p().text(cells[i], x + ends[i], y, h, head ? kGrey : c, strong && !head, 2);
        }
        y += head ? 2 : kRow;
        if (head) { p().line(x, y, x + ends.back(), y, kRule); y += 4.6f; }
    }
    void room(float need, const std::string& title) { if (y + need > kBottom) page(title); }

    std::string file(const std::string& title);
};

std::string Book::file(const std::string& title) {
    std::ostringstream f;
    std::vector<size_t> offs;
    f << "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    auto obj = [&](const std::string& body) {
        offs.push_back((size_t)f.tellp());
        f << offs.size() << " 0 obj\n" << body << "\nendobj\n";
    };
    // 1 catalog, 2 pages, 3-4 fonts, 5 what the pages use, then the pictures, then page + content in turn
    const size_t firstPage = 6 + pics.size();
    std::string kids, images;
    for (size_t i = 0; i < pages.size(); i++) kids += std::to_string(firstPage + i * 2) + " 0 R ";
    for (size_t i = 0; i < pics.size(); i++) images += "/Im" + std::to_string(i + 1) + " " + std::to_string(6 + i) + " 0 R ";
    obj("<< /Type /Catalog /Pages 2 0 R >>");
    obj("<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pages.size()) + " >>");
    obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>");
    obj("<< /Font << /F1 3 0 R /F2 4 0 R >> /XObject << " + images + ">> >>");
    for (const Picture* pic : pics) {
        std::string data = deflated(pic->rgb);
        obj("<< /Type /XObject /Subtype /Image /Width " + std::to_string(pic->w) + " /Height " + std::to_string(pic->h) +
            " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream");
    }
    char box[64];
    std::snprintf(box, sizeof box, "/MediaBox [0 0 %.2f %.2f]", Page::pt(kPageW), Page::pt(kPageH));
    for (size_t i = 0; i < pages.size(); i++) {
        pages[i].text("ParametricCAD, " + date, kLeft, kPageH - 10, 3, kGrey);
        pages[i].text("Page " + std::to_string(i + 1) + " of " + std::to_string(pages.size()), kLeft + kWide, kPageH - 10, 3, kGrey, false, 2);
        const std::string content = pages[i].out.str();
        obj(std::string("<< /Type /Page /Parent 2 0 R ") + box + " /Resources 5 0 R /Contents " + std::to_string(firstPage + i * 2 + 1) + " 0 R >>");
        obj("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
    }
    obj("<< /Title (" + escaped(title) + ") /Producer (ParametricCAD) >>");
    const size_t xref = (size_t)f.tellp();
    f << "xref\n0 " << offs.size() + 1 << "\n0000000000 65535 f \n";
    char line[32];
    for (size_t o : offs) {
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", o);
        f << line;
    }
    f << "trailer\n<< /Size " << offs.size() + 1 << " /Root 1 0 R /Info " << offs.size() << " 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";
    return f.str();
}

}  // namespace

std::string mostText(const StressStudy& s, const fea::Result& r, int load, float target) {
    float k = fea::mostAmount(r, amounts(s), load, target);
    if (k < 0) return "nothing";
    if (k >= 1e9f) return "no limit";
    if (s.loads[load].kind == 2) k /= 1000;  // N mm -> Nm
    return num3(k) + " " + unitName(s.loads[load].kind);
}

std::string layerText(int layers) {
    return layers == 1 ? "standing as it is drawn (layers along Y)" : layers == 2 ? "on its side (layers along X)" : layers == 3 ? "on its side (layers along Z)" : "layers not counted";
}

std::string reportPdf(const Report& r, const StressStudy& s, const fea::Result& res, std::string& pdf) {
    if (!res.ok) return "The study has no answer yet";
    const fea::Material& mat = fea::materials()[std::clamp(s.material, 0, (int)fea::materials().size() - 1)];
    const bool printed = mat.layer > 0, layered = res.layerYield > 0;
    const std::vector<float> size = amounts(s);
    const float R2 = kLeft + kHalf + kGap;
    char buf[240];
    Book b;
    b.part = r.part + (r.body.empty() ? "" : ", " + r.body);
    b.date = r.date;
    auto stressScale = [&](float x, float y, float w) {
        b.scale(x, y, w, [](float f) { return fea::stressColor(f, 1); }, "0", "Stress", num3(res.maxStress) + " MPa");
    };

    // ---- 1: the answer ----
    b.pages.emplace_back();
    b.p().text("Stress study", kLeft, 24, 8, kInk, true);
    b.p().text(r.date, kLeft + kWide, 24, 3.6f, kGrey, false, 2);
    b.p().text(shortened(b.part, 4.6f, kWide), kLeft, 31, 4.6f, kGrey);
    b.p().line(kLeft, 35, kLeft + kWide, 35, kRule, 0.3f);
    const float sf = res.safety;
    const Color sc = safetyInk(sf);
    const std::string big = factorText(sf);
    b.p().rect(kLeft, 40, 2, 17, sc);
    b.p().text("Safety factor", kLeft + 6, 45, 3.6f, kGrey);
    b.p().text(big, kLeft + 6, 56, 10.5f, sc, true);
    std::string v = verdict(sf);
    v[0] = (char)(v[0] - 'a' + 'A');
    b.p().text(v, kLeft + 40, 45.5f, 5.4f, sc, true);
    if (sf >= 100) std::snprintf(buf, sizeof buf, "The part takes more than 100 times these loads before it gives way.");
    else if (sf >= 1) std::snprintf(buf, sizeof buf, "The part takes about %s times these loads before it gives way at the weakest spot.", big.c_str());
    else std::snprintf(buf, sizeof buf, "The weakest spot gives way at about %.0f%% of these loads.", sf * 100);
    b.p().text(buf, kLeft + 40, 51.5f, 3.6f);
    if (layered && !res.spots.empty())
        b.p().text(res.spots[0].byLayers ? "The layers come apart there before the plastic itself gives way." : "There the plastic itself gives way, not the bond between the layers.", kLeft + 40, 56.5f, 3.6f);
    b.y = 63;
    b.y += b.picture(r.stress, kLeft, b.y, kWide, "Stress, seen from the weakest spot. The numbers are the weakest spots, orange is what pushes.") + 3;
    stressScale(kLeft, b.y, kWide);
    b.y += 13;
    // the figures in a row
    {
        std::vector<std::pair<std::string, std::string>> cells = {{"Highest stress", num3(res.maxStress) + " MPa"}, {"Most movement", num3(res.maxDisp) + " mm"},
                                                                  {"Weight of the part", num3(res.mass) + " g"}};
        if (layered) cells.insert(cells.begin() + 1, {"Pull between layers", num3(res.maxLayer) + " MPa"});
        const float w = kWide / cells.size();
        for (size_t i = 0; i < cells.size(); i++) {
            b.p().text(cells[i].first, kLeft + w * i, b.y, kSmall, kGrey);
            b.p().text(cells[i].second, kLeft + w * i, b.y + 6, 5, kInk, true);
        }
        b.y += 15;
    }
    b.heading("In short", kLeft, kWide);
    {
        std::vector<std::string> points;
        if (!res.spots.empty()) {
            const fea::HotSpot& h = res.spots[0];
            std::snprintf(buf, sizeof buf, "The weakest spot is at X %.1f, Y %.1f (up), Z %.1f mm", h.at.x, h.at.y, h.at.z);
            points.push_back(std::string(buf) + (res.units.size() > 1 && h.load >= 0 ? ", mostly because of " + solvedName(s, h.load) + "." : "."));
        }
        if (s.loads.size() == 1) points.push_back("It takes " + mostText(s, res, 0, 2) + " with a safety factor of 2, and gives way at about " + mostText(s, res, 0, 1) + ".");
        if (layered) {
            int best = 1;
            float bestSf = 0;
            for (int k = 1; k <= 3; k++) {
                float q = fea::safetyWithLayers(res, layerDir(k), mat.yield, res.layerYield);
                if (q > bestSf * 1.03f) { bestSf = q; best = k; }
            }
            if (best != s.layers && bestSf > sf * 1.03f) points.push_back("Printed " + layerText(best) + " the safety factor would be " + factorText(bestSf) + " instead of " + big + ".");
            else points.push_back("It is printed the way that makes it strongest.");
        }
        for (const std::string& t : points) { b.p().rect(kLeft, b.y - 1.9f, 1.2f, 1.2f, kInk); b.words(t, kLeft + 4, kWide - 4, kText); b.y += 1; }
    }

    // ---- 2: what holds and what pushes ----
    b.page("What holds and what pushes");
    b.picture(r.setupBack, R2, b.y, kHalf, "The same from behind");
    b.y += b.picture(r.setup, kLeft, b.y, kHalf, "Blue: held still. Turquoise: slides. Orange: loads.") + 8;
    b.heading("Held", kLeft, kWide);
    {
        const std::vector<float> ends = {80, 104, 128, 152, kWide};
        b.row({"What", "Along X", "Up (Y)", "Along Z", "It holds back"}, ends, kLeft, true);
        auto n = [](float f) { return num3(std::fabs(f) < 5e-4f ? 0.0f : f); };
        for (size_t i = 0; i < s.holds.size() && i < res.reactions.size(); i++) {
            const Vector3 q = res.reactions[i];
            b.row({holdText(s, (int)i), n(q.x), n(q.y), n(q.z), num3(Vector3Length(q)) + " N"}, ends, kLeft);
        }
    }
    b.y += 5;
    b.heading("Loads", kLeft, kWide);
    {
        const std::vector<float> ends = {80, 104, 126, 152, kWide};
        b.row({"What", "Stress alone", "Moves", "Safe up to (2)", "Gives way at (1)"}, ends, kLeft, true);
        for (size_t i = 0; i < res.units.size(); i++) {
            const fea::Alone one = fea::loadAlone(res, (int)i, size[i]);
            const bool own = i >= s.loads.size();
            b.row({own ? "Own weight: pulls down" : loadText(s, (int)i), num3(one.stress) + " MPa", num3(one.disp) + " mm", own ? "" : mostText(s, res, (int)i, 2), own ? "" : mostText(s, res, (int)i, 1)}, ends, kLeft);
        }
        b.y += 0.5f;
        b.words("The last two columns: how big that load may get while the others stay as they are.", kLeft, kWide, kSmall, kGrey);
    }
    b.y += 5;
    b.room(45, "Material");
    b.heading("Material and print", kLeft, kWide);
    {
        auto pair = [&](const char* name, const std::string& value) { b.p().text(name, kLeft, b.y, kText, kGrey); b.p().text(value, kLeft + 48, b.y, kText); b.y += kRow; };
        std::snprintf(buf, sizeof buf, "%s, gives way at %.0f MPa, stiffness %.0f MPa, %.2f g/cm3", mat.name, mat.yield, mat.E, mat.density);
        pair("Material", buf);
        if (layered) {
            std::snprintf(buf, sizeof buf, "%s, the bond takes %.0f MPa (%.0f%%)", layerText(s.layers).c_str(), res.layerYield, mat.layer * 100);
            pair("Layers", buf);
        } else if (printed) pair("Layers", "not counted: as strong between the layers as along them");
        if (printed) {
            if (s.infill < 99.9f) std::snprintf(buf, sizeof buf, "%.0f%% infill inside %.2g mm walls", s.infill, s.walls);
            else std::snprintf(buf, sizeof buf, "solid all through");
            pair("Inside", buf);
        }
    }

    // ---- 3: all round ----
    b.page("Stress from all sides", "The same colours in all four pictures: blue is relaxed, red is the highest stress in the part.");
    {
        float h = 0;
        for (size_t i = 0; i < r.sides.size(); i++) {
            h = b.picture(r.sides[i].second, i % 2 ? R2 : kLeft, b.y, kHalf, r.sides[i].first);
            if (i % 2 || i + 1 == r.sides.size()) b.y += h + 5;
        }
        stressScale(kLeft, b.y, kWide);
        b.y += 14;
        // how much of the part works how hard
        b.heading("How much of the part works hard", kLeft, kWide);
        const std::vector<float> share = fea::useShares(res, {1, 2, 4});
        static const char* names[] = {"gives way (under 1)", "1 to 2", "2 to 4", "over 4"};
        const Color tint[] = {fea::safetyColor(1), fea::safetyColor(1.5f), fea::safetyColor(2.6f), fea::safetyColor(8)};
        float x = kLeft;
        for (int i = 0; i < 4; i++) { b.p().rect(x, b.y - 2, kWide * share[i], 7, tint[i]); x += kWide * share[i]; }
        b.y += 11;
        for (int i = 0; i < 4; i++) {
            const float cx = kLeft + kWide / 4 * i;
            b.p().rect(cx, b.y - 2.6f, 3, 3, tint[i]);
            std::snprintf(buf, sizeof buf, share[i] > 0 && share[i] < 0.001f ? "%s: under 0.1%%" : "%s: %.1f%%", names[i], share[i] * 100);
            b.p().text(buf, cx + 4.5f, b.y, kSmall);
        }
        b.y += 6;
        b.words("Shares of the material by safety factor. Where it is far over 4 there is plastic to save.", kLeft, kWide, kSmall, kGrey);
    }

    // ---- 4: safety and movement ----
    b.page("Safety and movement");
    {
        float h = b.picture(r.safety, kLeft, b.y, kHalf, "Safety factor");
        b.picture(r.layers.w > 0 ? r.layers : r.bent, R2, b.y, kHalf, r.layers.w > 0 ? "Pull between the layers" : "The bent shape");
        b.y += h + 3;
        b.scale(kLeft, b.y, kHalf, [](float f) { return fea::safetyColor(f * 8); }, "0: breaks", "4", "8 and up");
        if (r.layers.w > 0) b.scale(R2, b.y, kHalf, [](float f) { return fea::stressColor(f, 1); }, "0", "", num3(res.maxLayer) + " MPa");
        b.y += 13;
        h = b.picture(r.move, kLeft, b.y, kHalf, "How far it moves");
        std::snprintf(buf, sizeof buf, "The bent shape, drawn %s times bigger than it is", num3(r.bend).c_str());
        if (r.layers.w > 0) b.picture(r.bent, R2, b.y, kHalf, buf);
        b.y += h + 3;
        b.scale(kLeft, b.y, kHalf, [](float f) { return fea::stressColor(f, 1); }, "0", "", num3(res.maxDisp) + " mm");
        b.y += 14;
        b.heading("Movement", kLeft, kWide);
        Vector3 most = {0, 0, 0};
        for (size_t n = 0; n * 3 + 2 < res.nodeDisp.size(); n++) {
            const float* d = &res.nodeDisp[n * 3];
            if (std::fabs(d[0]) > std::fabs(most.x)) most.x = d[0];
            if (std::fabs(d[1]) > std::fabs(most.y)) most.y = d[1];
            if (std::fabs(d[2]) > std::fabs(most.z)) most.z = d[2];
        }
        const std::vector<float> ends = {60, 90, 120, 150, kWide};
        b.row({"", "Along X", "Up (Y)", "Along Z", "In all"}, ends, kLeft, true);
        b.row({"The most anywhere, mm", num3(most.x), num3(most.y), num3(most.z), num3(res.maxDisp)}, ends, kLeft);
    }

    // ---- 5: inside ----
    if (!r.cuts.empty()) {
        b.page("Inside the part", "The part cut open through the weakest spot, in three directions. Same colours as before.");
        float h = 0;
        for (size_t i = 0; i < r.cuts.size(); i++) {
            h = b.picture(r.cuts[i].second, i % 2 ? R2 : kLeft, b.y, kHalf, r.cuts[i].first);
            if (i % 2 || i + 1 == r.cuts.size()) b.y += h + 5;
        }
        stressScale(kLeft, b.y, kWide);
        b.y += 12;
    }

    // ---- 6: the weakest spots, close up ----
    if (r.cuts.empty() || b.y + 75 > kBottom) b.page("The weakest spots");
    else { b.y += 4; b.heading("The weakest spots", kLeft, kWide); }
    for (size_t i = 0; i < res.spots.size(); i++) {
        const fea::HotSpot& h = res.spots[i];
        b.room(78, "The weakest spots");
        const float top = b.y;
        float tall = 45;
        if (i < r.spots.size()) tall = b.picture(r.spots[i], kLeft, top, kHalf, "Spot " + std::to_string(i + 1) + ", close up");
        b.y = top + 8;
        b.number((int)i + 1, R2, b.y - 3.7f);
        b.p().text("Safety factor " + factorText(h.safety), R2 + 7.5f, b.y, 4.6f, safetyInk(h.safety), true);
        b.y += 8;
        auto pair = [&](const char* name, const std::string& value) { b.p().text(name, R2, b.y, kText, kGrey); b.p().text(value, R2 + kHalf, b.y, kText, kInk, false, 2); b.y += kRow; };
        pair("Stress", num3(h.stress) + " of " + num3(res.yield) + " MPa");
        if (layered) pair("Pull between layers", num3(h.layer) + " of " + num3(res.layerYield) + " MPa");
        std::snprintf(buf, sizeof buf, "X %.1f, Y %.1f, Z %.1f mm", h.at.x, h.at.y, h.at.z);
        pair("Where", buf);
        if (res.units.size() > 1 && h.load >= 0) pair("Mostly from", solvedName(s, h.load));
        b.y += 1.5f;
        bool byHold = false;
        for (size_t n = 0; n < res.nodeAt.size() && !byHold; n++) byHold = res.nodeHeld[n] && Vector3Distance(res.nodeAt[n], h.at) < res.h * 2.6f;
        std::string say = h.byLayers ? "The layers let go first here. Print the part so that the pull runs along the layers, or make it thicker here."
                                     : "The plastic itself gives way first here. A rounded inside corner or more material here helps the most.";
        if (byHold) say += " It is right beside a held face, where the numbers are least certain.";
        bool byPoint = false;
        auto close = [&](const std::vector<StressFace>& faces) { for (const StressFace& f : faces) byPoint |= f.spot > 0 && Vector3Distance(f.p, h.at) < f.spot / 2 + res.h * 2; };
        for (const StressHold& q : s.holds) close(q.faces);
        for (const StressLoad& q : s.loads) close(q.faces);
        if (byPoint) say += " It is right at a point you picked: the stress there depends a lot on how wide that point is.";
        b.words(say, R2, kHalf, kSmall, kGrey);
        b.y = std::max(b.y, top + tall) + 6;
    }

    // ---- 7: other ways to make it ----
    b.page("Other ways to make it", "The same shape and the same loads, worked out for other print directions and materials.");
    auto bars = [&](float x, float factor) {  // a bar for a safety factor, 0 to 5
        const float w = 50;
        b.p().rect(x, b.y - 2.9f, w * std::min(factor, 5.0f) / 5, 3.4f, safetyInk(factor));
        b.p().line(x + w * 2 / 5, b.y - 3.6f, x + w * 2 / 5, b.y + 1.2f, kGrey, 0.25f);
    };
    if (printed) {
        const float bond = mat.yield * mat.layer;
        b.heading("Print direction", kLeft, kWide);
        const std::vector<float> ends = {84, 104};
        b.row({"The part is printed", "Safety factor"}, ends, kLeft, true);
        for (int k = 1; k <= 3; k++) {
            const float q = fea::safetyWithLayers(res, layerDir(k), mat.yield, bond);
            bars(kLeft + 112, q);
            b.row({layerText(k) + (k == s.layers ? "  (now)" : ""), factorText(q)}, ends, kLeft, false, safetyInk(q), k == s.layers);
        }
        b.y += 5;
    }
    b.heading("Material", kLeft, kWide);
    {
        const std::vector<float> ends = {50, 72, 90, 104};
        b.row({"", "Moves", "Weight", "Safety"}, ends, kLeft, true);
        for (int metal = 0; metal < 2; metal++)
            for (size_t m = 0; m < fea::materials().size(); m++) {
                const fea::Material& o = fea::materials()[m];
                if ((o.layer <= 0) != (metal == 1)) continue;
                const float bond = o.layer > 0 && (layered || !printed) && s.layers ? o.yield * o.layer : 0;
                const float q = fea::safetyWithLayers(res, layerDir(s.layers), o.yield, bond);
                bars(kLeft + 112, q);
                b.row({std::string(o.name) + ((int)m == s.material ? "  (now)" : ""), num3(res.maxDisp * mat.E / o.E) + " mm", num3(res.mass * o.density / mat.density) + " g", factorText(q)},
                      ends, kLeft, false, kInk, (int)m == s.material);
            }
        b.y += 1;
        b.words("Bars show the safety factor from 0 to 5, the thin line is at 2. The other materials are close estimates: the same stress held up against their strength.", kLeft, kWide, kSmall, kGrey);
    }

    // ---- points, and how it was done ----
    if (!s.probes.empty()) {
        b.y += 5;
        b.room(20 + kRow * s.probes.size(), "Points");
        b.heading("Points", kLeft, kWide);
        const std::vector<float> ends = {70, 100, 130, kWide};
        b.row({"Where", "Stress", "Movement", "Safety factor"}, ends, kLeft, true);
        for (size_t i = 0; i < s.probes.size(); i++) {
            const fea::Sample q = fea::sampleAt(res, s.probes[i].p, s.probes[i].n);
            std::snprintf(buf, sizeof buf, "%c: X %.1f, Y %.1f, Z %.1f", (char)('A' + i), s.probes[i].p.x, s.probes[i].p.y, s.probes[i].p.z);
            b.row({buf, num3(q.stress) + " MPa", num3(Vector3Length(q.disp)) + " mm", factorText(q.safety)}, ends, kLeft);
        }
    }
    b.y += 5;
    b.room(48, "How it was worked out");
    b.heading("How it was worked out", kLeft, kWide);
    std::snprintf(buf, sizeof buf, "The part was filled with %d cubes of %s mm, and the movement of every cube corner was solved from the loads.", res.elements, num3(res.h).c_str());
    b.words(buf, kLeft, kWide, kText);
    b.y += 1;
    b.words("Counted: springy material that goes back when the load is gone, and small movements. Not counted: bending for good, wear, heat, shocks, "
            "loads that come and go many times, and parts that buckle.", kLeft, kWide, kText);
    b.y += 1;
    if (printed) {
        b.words("The strengths are typical numbers from makers of filament. Your own printer, temperature and settings can be well off them, so aim for a safety factor of 2 or more.", kLeft, kWide, kText);
        b.y += 1;
    }
    b.words("This is an estimate and not a certified analysis. Do not use it where somebody can get hurt if the part breaks.", kLeft, kWide, kText);

    pdf = b.file("Stress study, " + r.part);
    return "";
}

}  // namespace study
