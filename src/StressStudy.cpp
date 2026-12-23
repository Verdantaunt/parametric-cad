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
    return index < (int)s.loads.size() ? loadName(s, index) : "its own weight";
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
            if (seed < 0 && !out.lost) { out.lost = true; out.firstLost = name; }
        }
        return list;
    };
    for (size_t i = 0; i < s.holds.size(); i++) out.holds.push_back(look(s.holds[i].faces, holdName(s, (int)i)));
    for (size_t i = 0; i < s.loads.size(); i++) out.loads.push_back(look(s.loads[i].faces, loadName(s, (int)i)));
    return out;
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
    auto local = [&](std::vector<int> list) {
        for (int& k : list) k -= (int)first;
        return list;
    };
    for (size_t i = 0; i < s.holds.size(); i++) out.supports.push_back({local(allTris(found.holds[i])), s.holds[i].kind == 1});
    std::vector<float> size = amounts(s);
    for (size_t i = 0; i < s.loads.size(); i++) {
        fea::Load l;
        std::vector<int> face = allTris(found.loads[i]);
        l.kind = s.loads[i].kind == 1 ? fea::LoadKind::Pressure : s.loads[i].kind == 2 ? fea::LoadKind::Twist : fea::LoadKind::Force;
        l.dir = forceDir(tris, face, s.loads[i]);
        l.tris = local(face);
        l.amount = size[i];
        l.name = loadName(s, (int)i);
        out.loads.push_back(l);
    }
    if (s.weight) {
        fea::Load l;
        l.kind = fea::LoadKind::Weight;
        l.name = "Own weight";
        out.loads.push_back(l);
    }
    out.material = fea::materials()[std::clamp(s.material, 0, (int)fea::materials().size() - 1)];
    static const int cubes[] = {5000, 15000, 40000};
    out.targetElements = cubes[std::clamp(s.detail, 0, 2)];
    if (out.material.layer > 0) {  // metals are not printed
        out.layers = layerDir(s.layers);
        out.infill = s.infill / 100;
        out.walls = s.walls;
    }
    return out;
}

std::vector<float> amounts(const StressStudy& s) {
    std::vector<float> out;
    for (const StressLoad& l : s.loads)
        // twist: Nm -> N mm, and clockwise seen from outside is against the right-hand rule
        out.push_back(l.kind == 2 ? l.amount * (l.dir ? 1000.0f : -1000.0f) : l.kind == 1 && l.dir ? -l.amount : l.amount);
    if (s.weight) out.push_back(1);
    return out;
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

static std::string facesText(size_t n) { return std::to_string(n) + (n == 1 ? " face" : " faces"); }
std::string holdText(const StressStudy& s, int i) {
    return holdName(s, i) + ": " + (s.holds[i].kind ? "slides along " : "fixed, ") + facesText(s.holds[i].faces.size());
}
std::string loadText(const StressStudy& s, int i) {
    const StressLoad& l = s.loads[i];
    char own[64];
    std::snprintf(own, sizeof own, "along (%.3g, %.3g, %.3g)", l.way.x, l.way.y, l.way.z);
    std::string dir = l.kind == 0 && l.dir == 8 ? own : l.kind == 2 ? (l.dir ? "counter-clockwise" : "clockwise") : dirName(l.kind, l.dir);
    if (dir[0] >= 'A' && dir[0] <= 'Z') dir[0] = (char)(dir[0] - 'A' + 'a');
    return loadName(s, i) + ": " + plain(l.amount) + " " + unitName(l.kind) + ", " + dir + ", " + facesText(l.faces.size());
}

// ---------------------------------------------------------------------------
// The report (PDF, one A4 page)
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

std::string reportPdf(const Report& r, const StressStudy& s, const fea::Result& res, std::string& pdf) {
    if (!res.ok) return "The study has no answer yet";
    const fea::Material& mat = fea::materials()[std::clamp(s.material, 0, (int)fea::materials().size() - 1)];
    const float L = 16, W = kPageW - 2 * L, half = (W - 6) / 2, R2 = L + half + 6;
    Page p;
    char buf[200];

    // heading
    p.text("Stress study", L, 24, 8, kInk, true);
    p.text(r.date, L + W, 24, 3.6f, kGrey, false, 2);
    p.text(shortened(r.part + (r.body.empty() ? "" : ", " + r.body), 4.6f, W), L, 31, 4.6f, kGrey);
    p.line(L, 35, L + W, 35, kRule, 0.3f);

    // the answer first
    const float sf = res.safety;
    Color sc = sf >= 2 ? Color{40, 145, 70, 255} : sf >= 1 ? Color{205, 110, 20, 255} : Color{200, 45, 40, 255};
    p.rect(L, 40, 2, 17, sc);
    std::string big = factorText(sf);
    p.text("Safety factor", L + 6, 45, 3.6f, kGrey);
    p.text(big, L + 6, 56, 10.5f, sc, true);
    const float tx = L + 40;
    std::string v = verdict(sf);
    v[0] = (char)(v[0] - 'a' + 'A');
    p.text(v, tx, 47.5f, 5.4f, sc, true);
    if (sf >= 100) std::snprintf(buf, sizeof buf, "The part takes more than 100 times these loads before it gives way.");
    else if (sf >= 1) std::snprintf(buf, sizeof buf, "The part takes about %s times these loads before it gives way at the weakest spot.", big.c_str());
    else std::snprintf(buf, sizeof buf, "The weakest spot gives way at about %.0f%% of these loads.", sf * 100);
    p.text(buf, tx, 54.5f, 3.6f);

    // pictures
    const float py = 63, ph = half * 0.75f;
    auto picture = [&](const Picture& pic, const char* name, float x, const std::string& caption) {
        p.text(caption, x, py + 3, 3.4f, kGrey);
        if (pic.w > 0) p.image(name, x, py + 5, half, ph);
        p.line(x, py + 5, x + half, py + 5, kRule); p.line(x, py + 5 + ph, x + half, py + 5 + ph, kRule);
        p.line(x, py + 5, x, py + 5 + ph, kRule); p.line(x + half, py + 5, x + half, py + 5 + ph, kRule);
        for (size_t i = 0; i < pic.marks.size(); i++) {
            Vector2 m = pic.marks[i];
            if (m.x < 0 || m.x > 1 || m.y < 0 || m.y > 1) continue;
            float mx = x + m.x * half, my = py + 5 + m.y * ph;
            float bx = std::clamp(mx + 5, x + 1, x + half - 6), by = std::clamp(my - 9, py + 6, py + ph - 1);
            p.line(mx, my, bx + 2.5f, by + 2.5f, kInk, 0.3f);
            p.rect(bx, by, 5, 5, kInk);
            p.text(std::to_string(i + 1), bx + 2.5f, by + 3.7f, 3.4f, WHITE, true, 1);
        }
    };
    picture(r.setup, "Im1", L, "Setup (blue: held, orange: loads)");
    picture(r.stress, "Im2", R2, "Stress (numbers: the weakest spots)");
    // colour scale under the stress picture
    float y = py + 5 + ph + 3;
    for (int i = 0; i < 60; i++) p.rect(R2 + half * i / 60, y, half / 60 + 0.05f, 3, fea::stressColor((float)i, 59));
    p.text("0", R2, y + 6.5f, 3, kGrey);
    p.text(num3(res.maxStress) + " MPa", R2 + half, y + 6.5f, 3, kGrey, false, 2);

    // left: the setup in words. right: the numbers
    y += 14;
    const float top = y, step = 5.2f, th = 3.5f;
    auto heading = [&](const char* t, float x) { p.text(t, x, y, 4.2f, kInk, true); p.line(x, y + 1.8f, x + half, y + 1.8f, kRule); y += 7; };
    heading("Setup", L);
    std::vector<std::string> lines;
    std::snprintf(buf, sizeof buf, "Material: %s (gives way at %.0f MPa)", mat.name, mat.yield);
    lines.push_back(buf);
    for (size_t i = 0; i < s.holds.size(); i++) lines.push_back(holdText(s, (int)i));
    for (size_t i = 0; i < s.loads.size(); i++) lines.push_back(loadText(s, (int)i));
    if (s.weight) lines.push_back("Own weight: pulls down");
    const size_t most = 20;
    if (lines.size() > most) {
        size_t extra = lines.size() - most + 1;
        lines.resize(most - 1);
        lines.push_back("... and " + std::to_string(extra) + " more");
    }
    for (const std::string& l : lines) { p.text(shortened(l, th, half), L, y, th); y += step; }
    float bottom = y;

    y = top;
    heading("Results", R2);
    auto row = [&](const char* name, const std::string& value) {
        p.text(name, R2, y, th, kGrey);
        p.text(value, R2 + half, y, th, kInk, false, 2);
        y += step;
    };
    row("Highest stress", num3(res.maxStress) + " MPa");
    row("Most movement", num3(res.maxDisp) + " mm");
    row("Worked out with", std::to_string(res.elements) + " cubes of " + num3(res.h) + " mm");
    y += 4;
    heading("Weakest spots", R2);
    for (size_t i = 0; i < res.spots.size(); i++) {
        const fea::HotSpot& h = res.spots[i];
        p.rect(R2, y - 3.6f, 4.6f, 4.6f, kInk);
        p.text(std::to_string(i + 1), R2 + 2.3f, y - 0.1f, 3.2f, WHITE, true, 1);
        std::snprintf(buf, sizeof buf, "%s MPa, safety factor %s", num3(h.stress).c_str(), factorText(mat.yield / h.stress).c_str());
        p.text(buf, R2 + 7, y, th);
        y += 4.6f;
        std::snprintf(buf, sizeof buf, "at X %.1f, Y %.1f (up), Z %.1f mm", h.at.x, h.at.y, h.at.z);
        std::string where = buf;
        if (res.units.size() > 1 && h.load >= 0) where += ", mostly from " + solvedName(s, h.load);
        p.text(shortened(where, 3.1f, half - 7), R2 + 7, y, 3.1f, kGrey);
        y += 6.4f;
    }
    y = std::max(y, bottom) + 4;
    p.line(L, y, L + W, y, kRule);
    y += 5;
    for (const char* t : {"This is an estimate for solid material that is not bent for good, not a certified analysis. 3D-printed parts are weaker across",
                          "their layers and when they are not printed solid: aim for a safety factor of 2 or more and let the load run along the layers."}) {
        p.text(t, L, y, 3.1f, kGrey);
        y += 4.4f;
    }
    p.text("ParametricCAD", L + W, kPageH - 10, 3, kGrey, false, 2);

    // the file
    std::ostringstream f;
    f.setf(std::ios::fixed);
    f.precision(2);
    std::vector<size_t> offs;
    f << "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    auto obj = [&](const std::string& body) {
        offs.push_back((size_t)f.tellp());
        f << offs.size() << " 0 obj\n" << body << "\nendobj\n";
    };
    auto image = [&](const Picture& pic) {
        std::vector<unsigned char> white = {255, 255, 255};
        bool has = pic.w > 0 && pic.h > 0 && pic.rgb.size() == (size_t)pic.w * pic.h * 3;
        std::string data = deflated(has ? pic.rgb : white);
        obj("<< /Type /XObject /Subtype /Image /Width " + std::to_string(has ? pic.w : 1) + " /Height " + std::to_string(has ? pic.h : 1) +
            " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream");
    };
    std::string content = p.out.str();
    std::snprintf(buf, sizeof buf, "/MediaBox [0 0 %.2f %.2f]", Page::pt(kPageW), Page::pt(kPageH));
    obj("<< /Type /Catalog /Pages 2 0 R >>");
    obj("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    obj(std::string("<< /Type /Page /Parent 2 0 R ") + buf +
        " /Resources << /Font << /F1 4 0 R /F2 5 0 R >> /XObject << /Im1 6 0 R /Im2 7 0 R >> >> /Contents 8 0 R >>");
    obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>");
    image(r.setup);
    image(r.stress);
    obj("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
    obj("<< /Title (" + escaped("Stress study, " + r.part) + ") /Producer (ParametricCAD) >>");
    size_t xref = (size_t)f.tellp();
    f << "xref\n0 " << offs.size() + 1 << "\n0000000000 65535 f \n";
    for (size_t o : offs) {
        std::snprintf(buf, sizeof buf, "%010zu 00000 n \n", o);
        f << buf;
    }
    f << "trailer\n<< /Size " << offs.size() + 1 << " /Root 1 0 R /Info 9 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";
    pdf = f.str();
    return "";
}

}  // namespace study
