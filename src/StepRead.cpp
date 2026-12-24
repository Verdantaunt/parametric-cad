// Opening STEP files.
//
// The file is a list of numbered statements that point at each other: a solid has a shell, the shell has faces, a face
// lies on a surface (a plane, a cylinder, a free shape...) and is cut out of it by loops of edges.
// Every edge is turned into a row of points once, and both faces beside it use the same points, so the triangles of
// one face fit those of the next without gaps. Each face is then covered with triangles in the surface's own flat
// coordinates (u, v), with extra points inside where it bends.

#include "StepFile.h"
#include "StepMath.h"

#include <cmath>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace step {
namespace {

struct Trouble : std::runtime_error { using std::runtime_error::runtime_error; };

// ---------------------------------------------------------------------------------------------------
// The text
// ---------------------------------------------------------------------------------------------------
struct Val {
    enum Kind { None, Num, Str, Word, Ref, List } kind = None;  // Word: .T., .MILLI. or a typed value's name
    double           num = 0;
    int              ref = 0;
    std::string      str;
    std::vector<Val> list;
    bool yes() const { return kind == Word && str == "T"; }
};
struct Part { std::string type; std::vector<Val> args; };
using Entity = std::vector<Part>;  // usually one part; "complex" statements have several

class File {
public:
    explicit File(const std::string& text) : m_text(text) {}
    std::string program;
    bool isStep = false;

    void index() {
        const std::string& s = m_text;
        size_t i = 0, n = s.size(), start = 0;
        bool data = false;
        while (i < n) {
            char c = s[i];
            if (c == '\'') { i++; while (i < n && s[i] != '\'') i++; i++; continue; }
            if (c == '/' && i + 1 < n && s[i + 1] == '*') {
                size_t e = s.find("*/", i + 2);
                i = e == std::string::npos ? n : e + 2;
                if (start + 0 == i) start = i;
                continue;
            }
            if (c == ';') {
                statement(start, i, data);
                start = ++i;
                continue;
            }
            i++;
        }
    }
    const Entity& get(int id) {
        auto c = m_cache.find(id);
        if (c != m_cache.end()) return c->second;
        auto it = m_at.find(id);
        if (it == m_at.end()) throw Trouble("a part of the file is missing (#" + std::to_string(id) + ")");
        if (m_cache.size() > 300000) m_cache.clear();
        m_i = it->second.first;
        m_end = it->second.second;
        Entity e;
        skip();
        if (peek() == '(') {
            m_i++;
            for (skip(); m_i < m_end && peek() != ')'; skip()) e.push_back(part());
        } else e.push_back(part());
        return m_cache[id] = std::move(e);
    }
    bool has(int id) const { return m_at.count(id) > 0; }
    // The arguments of a statement of this type (a complex one may have several types).
    const std::vector<Val>* as(int id, const char* type) {
        for (const Part& p : get(id)) if (p.type == type) return &p.args;
        return nullptr;
    }
    const std::string& type(int id) { return get(id)[0].type; }
    const std::vector<int>& all(const std::string& type) { return m_types[type]; }

private:
    const std::string& m_text;
    std::unordered_map<int, std::pair<size_t, size_t>> m_at;
    std::unordered_map<int, Entity>                    m_cache;
    std::map<std::string, std::vector<int>>            m_types;
    size_t m_i = 0, m_end = 0;

    char peek() const { return m_i < m_end ? m_text[m_i] : '\0'; }
    int digit(int n) { int d = m_text[m_i++] - '0'; return n < 200000000 ? n * 10 + d : n; }  // one more digit of a # number
    void skip() {
        while (m_i < m_end) {
            if (std::isspace((unsigned char)m_text[m_i])) m_i++;
            else if (m_text[m_i] == '/' && m_i + 1 < m_end && m_text[m_i + 1] == '*') {
                size_t e = m_text.find("*/", m_i + 2);
                m_i = e == std::string::npos ? m_end : e + 2;
            } else break;
        }
    }
    static bool nameChar(char c) { return std::isalnum((unsigned char)c) || c == '_' || c == '-' || c == '!'; }
    void statement(size_t a, size_t b, bool& data) {
        m_i = a;
        m_end = b;
        skip();
        a = m_i;
        if (!data) {
            std::string word;
            while (nameChar(peek())) word += m_text[m_i++];
            if (word == "ISO-10303-21") isStep = true;
            if (word == "DATA") data = true;
            if (word == "FILE_NAME") {
                m_i = a;
                Part p = part();
                if (p.args.size() > 5) program = !p.args[5].str.empty() ? p.args[5].str : p.args[4].str;
            }
            return;
        }
        if (peek() != '#') { if (m_text.compare(m_i, 6, "ENDSEC") == 0) data = false; return; }
        m_i++;
        int id = 0;
        while (std::isdigit((unsigned char)peek())) id = digit(id);
        skip();
        if (peek() != '=') return;
        m_i++;
        skip();
        m_at[id] = {m_i, b};
        if (peek() != '(') {
            std::string word;
            while (nameChar(peek())) word += (char)std::toupper((unsigned char)m_text[m_i++]);
            m_types[word].push_back(id);
            return;
        }
        // a complex statement: the names one level in
        int depth = 0;
        for (size_t i = m_i; i < b; i++) {
            char c = m_text[i];
            if (c == '\'') { i++; while (i < b && m_text[i] != '\'') i++; }
            else if (c == '(') depth++;
            else if (c == ')') depth--;
            else if (depth == 1 && std::isalpha((unsigned char)c)) {
                std::string word;
                while (i < b && nameChar(m_text[i])) word += (char)std::toupper((unsigned char)m_text[i++]);
                i--;
                m_types[word].push_back(id);
            }
        }
    }
    Part part() {
        Part p;
        skip();
        while (nameChar(peek())) p.type += (char)std::toupper((unsigned char)m_text[m_i++]);
        skip();
        if (peek() != '(') { m_i++; return p; }
        p.args = list(0);
        return p;
    }
    std::vector<Val> list(int depth) {
        std::vector<Val> v;
        if (depth > 40) throw Trouble("the file is damaged");
        m_i++;
        for (skip(); m_i < m_end; skip()) {
            char c = peek();
            if (c == ')') { m_i++; break; }
            if (c == ',') { m_i++; continue; }
            v.push_back(value(depth));
        }
        return v;
    }
    Val value(int depth) {
        Val v;
        char c = peek();
        if (c == '#') {
            v.kind = Val::Ref;
            m_i++;
            while (std::isdigit((unsigned char)peek())) v.ref = digit(v.ref);
        } else if (c == '\'') {
            v.kind = Val::Str;
            m_i++;
            while (m_i < m_end) {
                if (peek() == '\'') { if (m_i + 1 < m_end && m_text[m_i + 1] == '\'') m_i++; else { m_i++; break; } }
                v.str += m_text[m_i++];
            }
            v.str = letters(v.str);
        } else if (c == '.' && m_i + 1 < m_end && (std::isalpha((unsigned char)m_text[m_i + 1]) || m_text[m_i + 1] == '_')) {
            v.kind = Val::Word;
            m_i++;
            while (m_i < m_end && peek() != '.') v.str += (char)std::toupper((unsigned char)m_text[m_i++]);
            m_i++;
        } else if (c == '(') {
            v.kind = Val::List;
            v.list = list(depth + 1);
        } else if (c == '$' || c == '*') {
            m_i++;
        } else if (std::isalpha((unsigned char)c)) {  // LENGTH_MEASURE(25.4): just the value
            Part p = part();
            if (!p.args.empty()) v = p.args[0];
        } else if (c == '"') {
            m_i++;
            while (m_i < m_end && peek() != '"') m_i++;
            m_i++;
        } else {
            v.kind = Val::Num;
            v.num = number();
        }
        return v;
    }
    double number() {  // not strtod: that reads a decimal comma in some languages
        double sign = 1, v = 0;
        if (peek() == '-') { sign = -1; m_i++; } else if (peek() == '+') m_i++;
        size_t start = m_i;
        int ten = 0;
        while (std::isdigit((unsigned char)peek())) v = v * 10 + (m_text[m_i++] - '0');
        if (peek() == '.') {
            m_i++;
            while (std::isdigit((unsigned char)peek())) { v = v * 10 + (m_text[m_i++] - '0'); ten--; }
        }
        if (peek() == 'E' || peek() == 'e') {
            m_i++;
            int es = 1, e = 0;
            if (peek() == '-') { es = -1; m_i++; } else if (peek() == '+') m_i++;
            while (std::isdigit((unsigned char)peek())) e = std::min(9999, e * 10 + (m_text[m_i++] - '0'));
            ten += es * e;
        }
        if (m_i == start) m_i++;  // something odd: step over it
        return sign * (ten < 0 ? v / std::pow(10.0, -ten) : v * std::pow(10.0, ten));
    }
    static void utf8(std::string& s, uint32_t c) {
        if (c < 0x80) s += (char)c;
        else if (c < 0x800) { s += (char)(0xc0 | c >> 6); s += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { s += (char)(0xe0 | c >> 12); s += (char)(0x80 | (c >> 6 & 63)); s += (char)(0x80 | (c & 63)); }
        else { s += (char)(0xf0 | (c >> 18 & 7)); s += (char)(0x80 | (c >> 12 & 63)); s += (char)(0x80 | (c >> 6 & 63)); s += (char)(0x80 | (c & 63)); }
    }
    static std::string letters(const std::string& t) {  // \X2\00E6\X0\ and \X\E6 back to letters
        if (t.find('\\') == std::string::npos) return t;
        std::string s;
        auto hex = [&](size_t i, size_t n) { return (uint32_t)std::strtoul(t.substr(i, n).c_str(), nullptr, 16); };
        for (size_t i = 0; i < t.size();) {
            if (t.compare(i, 2, "\\\\") == 0) { s += '\\'; i += 2; continue; }
            if (t.compare(i, 4, "\\X2\\") == 0 || t.compare(i, 4, "\\X4\\") == 0) {
                size_t n = t[i + 2] == '2' ? 4 : 8;
                for (i += 4; i + n <= t.size() && t[i] != '\\'; i += n) {
                    uint32_t c = hex(i, n);
                    if (c >= 0xd800 && c < 0xdc00 && i + 2 * n <= t.size()) { i += n; c = 0x10000 + ((c - 0xd800) << 10) + (hex(i, n) - 0xdc00); }
                    utf8(s, c);
                }
                if (t.compare(i, 4, "\\X0\\") == 0) i += 4; else i++;
                continue;
            }
            if (t.compare(i, 3, "\\X\\") == 0 && i + 5 <= t.size()) { utf8(s, hex(i + 3, 2)); i += 5; continue; }
            if (t.compare(i, 3, "\\S\\") == 0 && i + 4 <= t.size()) { utf8(s, (uint32_t)(unsigned char)t[i + 3] + 128); i += 4; continue; }
            s += t[i++];
        }
        return s;
    }
};

// ---------------------------------------------------------------------------------------------------
// Curves and surfaces
// ---------------------------------------------------------------------------------------------------
struct Frame {
    V3 o{0, 0, 0}, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    V3 to(V3 p) const { return o + x * p.x + y * p.y + z * p.z; }
    V3 in(V3 p) const { p -= o; return {dot(p, x), dot(p, y), dot(p, z)}; }
};

struct CurveIn {
    double lo = 0, hi = 0, period = 0;  // lo..hi: where a free curve begins and ends
    double bow = 0;                     // for circles and ellipses: the largest radius
    virtual ~CurveIn() = default;
    virtual V3     at(double t, V3* slope = nullptr) const = 0;
    virtual double find(V3 p) const = 0;
    virtual void   breaks(std::vector<double>&) const {}  // places it may have a corner
    virtual bool   straight() const { return false; }
};
using CurveP = std::shared_ptr<CurveIn>;

struct LineIn : CurveIn {
    V3 o, d;
    V3 at(double t, V3* s) const override { if (s) *s = d; return o + d * t; }
    double find(V3 p) const override { return dot(p - o, d) / dot(d, d); }
    bool straight() const override { return true; }
};
struct EllipseIn : CurveIn {
    Frame f;
    double a, b;
    EllipseIn() { period = 2 * kPi; }
    V3 at(double t, V3* s) const override {
        if (s) *s = f.x * (-a * std::sin(t)) + f.y * (b * std::cos(t));
        return f.o + f.x * (a * std::cos(t)) + f.y * (b * std::sin(t));
    }
    double find(V3 p) const override { V3 q = f.in(p); return std::atan2(q.y / b, q.x / a); }
};
struct ParabolaIn : CurveIn {
    Frame f;
    double k;
    V3 at(double t, V3* s) const override {
        if (s) *s = f.x * (2 * k * t) + f.y * (2 * k);
        return f.o + f.x * (k * t * t) + f.y * (2 * k * t);
    }
    double find(V3 p) const override { return f.in(p).y / (2 * k); }
};
struct HyperbolaIn : CurveIn {
    Frame f;
    double a, b;
    V3 at(double t, V3* s) const override {
        if (s) *s = f.x * (a * std::sinh(t)) + f.y * (b * std::cosh(t));
        return f.o + f.x * (a * std::cosh(t)) + f.y * (b * std::sinh(t));
    }
    double find(V3 p) const override { return std::asinh(f.in(p).y / b); }
};

struct SplineIn : CurveIn {
    Knots               kn;
    std::vector<V3>     p;
    std::vector<double> w;  // empty: all 1
    void ready() {
        lo = kn.lo();
        hi = kn.hi();
        double size = 0;
        for (V3 q : p) size = std::max(size, length(q - p[0]));
        if (length(at(lo) - at(hi)) < 1e-6 + 1e-7 * size) period = hi - lo;
        int n = std::clamp((int)p.size() * 4, 32, 2000);
        for (int i = 0; i <= n; i++) seeds.push_back(at(lo + (hi - lo) * i / n));
    }
    V3 at(double t, V3* slope = nullptr) const override {
        if (period > 0) { if (t < lo || t > hi) t = lo + std::fmod(std::fmod(t - lo, period) + period, period); }
        else t = std::clamp(t, lo, hi);
        int s = kn.span(t);
        double N[kMaxDegree + 2], D[kMaxDegree + 2];
        kn.basis(s, t, N, D);
        V3 a(0.0), da(0.0);
        double b = 0, db = 0;
        for (int i = 0; i <= kn.deg; i++) {
            size_t k = s - kn.deg + i;
            double ww = w.empty() ? 1 : w[k];
            a += p[k] * (N[i] * ww);
            da += p[k] * (D[i] * ww);
            b += N[i] * ww;
            db += D[i] * ww;
        }
        a /= b;
        if (slope) *slope = (da - a * db) / b;
        return a;
    }
    double find(V3 q) const override {
        size_t best = 0;
        double bestD = 1e300;
        for (size_t i = 0; i < seeds.size(); i++) if (double d = linalg::length2(seeds[i] - q); d < bestD) { bestD = d; best = i; }
        double step = (hi - lo) / (seeds.size() - 1), a = std::max(lo, lo + step * ((double)best - 1)), b = std::min(hi, lo + step * ((double)best + 1));
        // halve the bracket by the sign of the slope of the distance, with Newton steps when they stay inside
        double t = lo + step * best;
        auto g = [&](double u, double& h) { V3 s; V3 r = at(u, &s) - q; h = dot(s, s); return dot(r, s); };
        for (int i = 0; i < 60; i++) {
            double h, v = g(t, h);
            if (v > 0) b = t; else a = t;
            double next = h > 0 ? t - v / h : t;
            if (!(next > a && next < b)) next = (a + b) / 2;
            if (std::fabs(next - t) < 1e-13 * (std::fabs(hi) + std::fabs(lo) + 1e-9)) break;
            t = next;
        }
        if (linalg::length2(at(lo) - q) <= linalg::length2(at(t) - q)) t = lo;
        if (linalg::length2(at(hi) - q) < linalg::length2(at(t) - q)) t = hi;
        return t;
    }
    void breaks(std::vector<double>& b) const override { for (double k : kn.k) if (k > lo && k < hi) b.push_back(k); }
    bool straight() const override { return p.size() == 2; }
private:
    std::vector<V3> seeds;
};
struct TrimmedIn : CurveIn {  // a stretch of another curve, counted 0..1
    CurveP c;
    double a, b;
    TrimmedIn() { hi = 1; }
    V3 at(double t, V3* s) const override {
        V3 p = c->at(a + (b - a) * std::clamp(t, 0.0, 1.0), s);
        if (s) *s *= b - a;
        return p;
    }
    double find(V3 p) const override {
        double t = c->find(p), lo2 = std::min(a, b), hi2 = std::max(a, b);
        if (c->period > 0) { while (t < lo2 - 1e-9) t += c->period; while (t > hi2 + 1e-9 && t - c->period >= lo2 - 1e-9) t -= c->period; }
        if (t > hi2 || t < lo2) t = linalg::length2(c->at(a) - p) < linalg::length2(c->at(b) - p) ? a : b;
        return (t - a) / (b - a);
    }
    void breaks(std::vector<double>& out) const override {
        std::vector<double> in;
        c->breaks(in);
        for (double t : in) if (double u = (t - a) / (b - a); u > 0 && u < 1) out.push_back(u);
        if (c->period > 0) for (int k = 1; k < 8; k++) out.push_back(k / 8.0);
    }
    bool straight() const override { return c->straight(); }
};
struct ChainIn : CurveIn {  // several curves one after another, each one step long
    std::vector<CurveP> c;
    void ready() { hi = (double)c.size(); if (length(at(0) - at(hi)) < 1e-5) period = hi; }
    V3 at(double t, V3* s = nullptr) const override {
        if (period > 0) t = std::fmod(std::fmod(t, period) + period, period);
        size_t k = std::min(c.size() - 1, (size_t)std::max(0.0, t));
        return c[k]->at(t - k, s);
    }
    double find(V3 p) const override {
        double best = 1e300, t = 0;
        for (size_t k = 0; k < c.size(); k++) {
            double u = c[k]->find(p), d = linalg::length2(c[k]->at(u) - p);
            if (d < best) { best = d; t = k + u; }
        }
        return t;
    }
    void breaks(std::vector<double>& b) const override {
        for (size_t k = 0; k < c.size(); k++) {
            std::vector<double> in;
            c[k]->breaks(in);
            for (double t : in) b.push_back(k + t);
            if (k) b.push_back((double)k);
        }
    }
};

struct PlaneIn : SurfaceIn {
    Frame f;
    PlaneIn() { flat = true; }
    V3 at(V2 q, V3* a, V3* b) const override { if (a) *a = f.x; if (b) *b = f.y; return f.o + f.x * q.x + f.y * q.y; }
    V2 find(V3 p, const V2*) const override { V3 q = f.in(p); return {q.x, q.y}; }
};
struct CylinderIn : SurfaceIn {
    Frame f;
    double r;
    CylinderIn() { period[0] = 2 * kPi; }
    V3 at(V2 q, V3* a, V3* b) const override {
        double c = std::cos(q.x), s = std::sin(q.x);
        if (a) *a = (f.y * c - f.x * s) * r;
        if (b) *b = f.z;
        return f.o + (f.x * c + f.y * s) * r + f.z * q.y;
    }
    V2 find(V3 p, const V2*) const override { V3 q = f.in(p); return {std::atan2(q.y, q.x), q.z}; }
};
struct ConeIn : SurfaceIn {
    Frame f;
    double r, k;  // radius where v = 0, and how much it grows per mm
    ConeIn() { period[0] = 2 * kPi; }
    V3 at(V2 q, V3* a, V3* b) const override {
        double c = std::cos(q.x), s = std::sin(q.x), R = r + q.y * k;
        if (a) *a = (f.y * c - f.x * s) * R;
        if (b) *b = (f.x * c + f.y * s) * k + f.z;
        return f.o + (f.x * c + f.y * s) * R + f.z * q.y;
    }
    V2 find(V3 p, const V2*) const override {
        V3 q = f.in(p);
        double flip = r + q.z * k < 0 ? -1 : 1;  // beyond the tip
        return {std::atan2(q.y * flip, q.x * flip), q.z};
    }
};
struct BallIn : SurfaceIn {
    Frame f;
    double r;
    BallIn() { period[0] = 2 * kPi; }
    V3 at(V2 q, V3* a, V3* b) const override {
        double c = std::cos(q.x), s = std::sin(q.x), C = std::cos(q.y), S = std::sin(q.y);
        if (a) *a = (f.y * c - f.x * s) * (r * C);
        if (b) *b = (f.x * c + f.y * s) * (-r * S) + f.z * (r * C);
        return f.o + (f.x * c + f.y * s) * (r * C) + f.z * (r * S);
    }
    V2 find(V3 p, const V2*) const override { V3 q = f.in(p); return {std::atan2(q.y, q.x), std::atan2(q.z, std::hypot(q.x, q.y))}; }
};
struct RingIn : SurfaceIn {
    Frame f;
    double R, r;
    RingIn() { period[0] = period[1] = 2 * kPi; }
    V3 at(V2 q, V3* a, V3* b) const override {
        double c = std::cos(q.x), s = std::sin(q.x), C = std::cos(q.y), S = std::sin(q.y);
        V3 u = f.x * c + f.y * s;
        if (a) *a = (f.y * c - f.x * s) * (R + r * C);
        if (b) *b = u * (-r * S) + f.z * (r * C);
        return f.o + u * (R + r * C) + f.z * (r * S);
    }
    V2 find(V3 p, const V2*) const override {
        V3 q = f.in(p);
        double rho = std::hypot(q.x, q.y);
        return {std::atan2(q.y, q.x), std::atan2(q.z, rho - R)};
    }
};
struct PulledIn : SurfaceIn {  // a curve pulled in one direction
    CurveP c;
    V3 d;
    CurveP flatC;  // the curve seen along d, to find points on
    V3 at(V2 q, V3* a, V3* b) const override { V3 p = c->at(q.x, a) + d * q.y; if (b) *b = d; return p; }
    V2 find(V3 p, const V2* guess) const override {
        // the nearest point of the curve seen along d
        V3 n = unit(d);
        double best = 1e300, t = 0;
        if (c->straight() || c->hi <= c->lo) {
            t = guess ? guess->x : c->find(p);
            if (!guess && c->period > 0) for (int i = 0; i < 48; i++) {
                double u = c->period * i / 48;
                V3 r = c->at(u) - p; r -= n * dot(r, n);
                if (length(r) < best) { best = length(r); t = u; }
            }
        } else {
            if (seeds.empty()) for (int i = 0; i <= 400; i++) seeds.push_back(c->at(c->lo + (c->hi - c->lo) * i / 400));
            for (int i = 0; i <= 400; i++) {
                V3 r = seeds[i] - p; r -= n * dot(r, n);
                if (double l = length(r); l < best) { best = l; t = c->lo + (c->hi - c->lo) * i / 400; }
            }
        }
        for (int i = 0; i < 40; i++) {
            V3 s, r = c->at(t, &s) - p;
            r -= n * dot(r, n);
            s -= n * dot(s, n);
            double h = dot(s, s);
            if (h < 1e-20) break;
            double next = t - dot(r, s) / h;
            if (!c->straight() && c->period <= 0 && c->hi > c->lo) next = std::clamp(next, c->lo, c->hi);
            if (std::fabs(next - t) < 1e-13 * (1 + std::fabs(t))) { t = next; break; }
            t = next;
        }
        return {t, dot(p - c->at(t), n) / length(d)};
    }
private:
    mutable std::vector<V3> seeds;
};
struct TurnedIn : SurfaceIn {  // a curve turned about an axis: u is the angle, v runs along the curve
    CurveP c;
    V3 o, a;
    TurnedIn() { period[0] = 2 * kPi; }
    V3 turn(V3 p, double t) const { return p * std::cos(t) + cross(a, p) * std::sin(t) + a * (dot(a, p) * (1 - std::cos(t))); }
    V3 at(V2 q, V3* du, V3* dv) const override {
        V3 s, p = turn(c->at(q.y, &s) - o, q.x);
        if (du) *du = cross(a, p);
        if (dv) *dv = turn(s, q.x);
        return o + p;
    }
    V2 find(V3 p, const V2* guess) const override {
        auto flat = [&](V3 q) { q -= o; double h = dot(q, a); return V2(length(q - a * h), h); };
        V2 want = flat(p);
        double lo0 = c->lo, hi0 = c->hi, t = 0, best = 1e300;
        if (c->straight()) {
            const double t0 = c->find(p);
            V2 p0 = flat(c->at(t0)), p1 = flat(c->at(t0 + 1));
            (void)p1;
            t = guess ? guess->y : t0;
            best = length(p0 - want);
            lo0 = -1e300; hi0 = 1e300;
        } else {
            if (hi0 <= lo0) { lo0 = 0; hi0 = c->period > 0 ? c->period : 1; }
            if (seeds.empty()) for (int i = 0; i <= 300; i++) seeds.push_back(flat(c->at(lo0 + (hi0 - lo0) * i / 300)));
            for (int i = 0; i <= 300; i++) if (double l = length(seeds[i] - want); l < best) { best = l; t = lo0 + (hi0 - lo0) * i / 300; }
        }
        for (int i = 0; i < 40; i++) {
            V3 s, q = c->at(t, &s) - o;
            double h = dot(q, a), hs = dot(s, a);
            V3 rad = q - a * h;
            double rho = length(rad), rs = rho > 1e-12 ? dot(rad, s) / rho : length(s - a * hs);
            double g = (rho - want.x) * rs + (h - want.y) * hs, H = rs * rs + hs * hs;
            if (H < 1e-20) break;
            double next = t - g / H;
            if (!c->straight() && c->period <= 0) next = std::clamp(next, lo0, hi0);
            if (std::fabs(next - t) < 1e-13 * (1 + std::fabs(t))) { t = next; break; }
            t = next;
        }
        V3 from = c->at(t) - o, to = p - o;
        from -= a * dot(from, a);
        to -= a * dot(to, a);
        return {std::atan2(dot(a, cross(from, to)), dot(from, to)), t};
    }
private:
    mutable std::vector<V2> seeds;
};
struct OffsetIn : SearchedIn {
    SurfaceP s;
    double d;
    V3 plain(V2 q) const {
        V3 a, b, p = s->at(q, &a, &b), n = cross(a, b);
        if (length(n) < 1e-14) { V2 m = q + V2((s->hi[0] - s->lo[0]) * 1e-5, (s->hi[1] - s->lo[1]) * 1e-5); s->at(m, &a, &b); n = cross(a, b); }
        return p + unit(n) * d;
    }
    V3 at(V2 q, V3* du, V3* dv) const override {
        double e = 1e-5;
        if (du) *du = (plain(q + V2(e, 0)) - plain(q - V2(e, 0))) / (2 * e);
        if (dv) *dv = (plain(q + V2(0, e)) - plain(q - V2(0, e))) / (2 * e);
        return plain(q);
    }
    V2 find(V3 p, const V2* guess) const override {
        if (s->limited) return SearchedIn::find(p, guess);
        return s->find(p, guess);  // straight below it for the simple shapes
    }
};

// ---------------------------------------------------------------------------------------------------
// Triangles between points, keeping given edges (constrained Delaunay). Whole-number coordinates, so which side of a
// line a point is on is never in doubt.
// ---------------------------------------------------------------------------------------------------
class Net {
public:
    using I = long long;
    struct P { I x, y; };
    struct Tri { int v[3], n[3]; bool c[3]; };  // n[k], c[k]: beyond / fixed edge opposite v[k]
    std::vector<P>   p;
    std::vector<Tri> t;

    void begin() {
        const I far = 1LL << 29;
        p = {{-far, -far}, {far, -far}, {0, far}};
        t = {{{0, 1, 2}, {-1, -1, -1}, {false, false, false}}};
        m_last = 0;
    }
    // Adds a point; gives the number of the one that is there already when it isn't new.
    int add(P q, bool* isNew = nullptr) {
        int e, at = locate(q, e);
        if (isNew) *isNew = false;
        if (at < 0) return -1;
        for (int v : t[at].v) if (p[v].x == q.x && p[v].y == q.y) return v;
        if (isNew) *isNew = true;
        int v = (int)p.size();
        p.push_back(q);
        if (e < 0) split3(at, v);
        else split4(at, e, v);
        return v;
    }
    bool fixEdge(int a, int b) {
        if (a == b) return true;
        int at, k;
        if (findEdge(a, b, at, k)) { mark(at, k); return true; }
        // the edges in the way
        std::vector<std::pair<int, int>> way;
        int cur = -1, edge = -1;
        std::vector<int> fan = around(a);
        for (int f : fan) {
            int i = indexOf(f, a), x = t[f].v[(i + 1) % 3], y = t[f].v[(i + 2) % 3];
            I sx = side(a, b, x), sy = side(a, b, y);
            if (sx == 0 && ahead(a, b, x)) return false;
            if (sy == 0 && ahead(a, b, y)) return false;
            if (sx < 0 && sy > 0) { cur = f; edge = i; break; }
        }
        if (cur < 0) return false;
        while (true) {
            if (t[cur].c[edge]) return false;
            int x = t[cur].v[(edge + 1) % 3], y = t[cur].v[(edge + 2) % 3];
            way.push_back({x, y});
            int o = t[cur].n[edge];
            int j = backTo(o, cur), z = t[o].v[j];
            if (z == b) break;
            I s = side(a, b, z);
            if (s == 0) return false;
            // leave through the edge the line crosses next
            int keep = s > 0 ? x : y;
            cur = o;
            edge = indexOf(o, keep == x ? y : x);
        }
        std::vector<std::pair<int, int>> fresh;
        size_t guard = 0, limit = 50 * way.size() * way.size() + 2000;
        for (size_t q = 0; q < way.size(); q++) {
            if (++guard > limit) return false;
            auto [x, y] = way[q];
            if (!findEdge(x, y, at, k)) continue;
            int o = t[at].n[k], j = backTo(o, at), c = t[at].v[k], d = t[o].v[j];
            // can only swap the diagonal of a shape without a dent
            if (!(orient(p[c], p[d], p[x]) > 0) == !(orient(p[c], p[d], p[y]) > 0) || orient(p[c], p[d], p[x]) == 0 || orient(p[c], p[d], p[y]) == 0) {
                way.push_back({x, y});
                continue;
            }
            flip(at, k);
            I sc = c == a || c == b ? 0 : side(a, b, c), sd = d == a || d == b ? 0 : side(a, b, d);
            if ((sc > 0 && sd < 0) || (sc < 0 && sd > 0)) way.push_back({c, d});
            else fresh.push_back({c, d});
        }
        if (!findEdge(a, b, at, k)) return false;
        mark(at, k);
        for (auto [x, y] : fresh) if (findEdge(x, y, at, k) && !t[at].c[k]) legal(at, k, 0);
        return true;
    }
    // Which triangles are inside the fixed outline: an odd number of its edges away from the outside.
    std::vector<char> inside() const {
        std::vector<char> in(t.size(), 2);
        std::vector<int> todo;
        for (size_t i = 0; i < t.size(); i++) if (t[i].v[0] < 3 || t[i].v[1] < 3 || t[i].v[2] < 3) { in[i] = 0; todo.push_back((int)i); }
        while (!todo.empty()) {
            int f = todo.back();
            todo.pop_back();
            for (int k = 0; k < 3; k++) {
                int o = t[f].n[k];
                if (o < 0 || in[o] != 2) continue;
                in[o] = t[f].c[k] ? !in[f] : in[f];
                todo.push_back(o);
            }
        }
        return in;
    }

private:
    int m_last = 0;
    std::vector<int> m_at;  // a triangle at each point
    static I orient(P a, P b, P c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
    I side(int a, int b, int c) const { return orient(p[a], p[b], p[c]); }
    bool ahead(int a, int b, int c) const { return (p[b].x - p[a].x) * (p[c].x - p[a].x) + (p[b].y - p[a].y) * (p[c].y - p[a].y) > 0; }
    int indexOf(int f, int v) const { return t[f].v[0] == v ? 0 : t[f].v[1] == v ? 1 : 2; }
    int backTo(int f, int g) const { return t[f].n[0] == g ? 0 : t[f].n[1] == g ? 1 : 2; }
    void home(int f) { if (m_at.size() < p.size()) m_at.resize(p.size() * 2, 0); for (int v : t[f].v) m_at[v] = f; }
    void mark(int f, int k) { t[f].c[k] = true; int o = t[f].n[k]; if (o >= 0) t[o].c[backTo(o, f)] = true; }
    void link(int f, int k, int o, int from) { t[f].n[k] = o; if (o >= 0) t[o].n[backTo(o, from)] = f; }
    int locate(P q, int& edge) {
        int f = m_last < (int)t.size() ? m_last : 0;
        for (size_t step = 0; step < 4 * t.size() + 10; step++) {
            bool moved = false;
            edge = -1;
            for (int j = 0; j < 3; j++) {
                int k = (int)((step + j) % 3);
                I s = orient(p[t[f].v[(k + 1) % 3]], p[t[f].v[(k + 2) % 3]], q);
                if (s < 0) { if (t[f].n[k] < 0) return -1; f = t[f].n[k]; moved = true; break; }
                if (s == 0) edge = k;
            }
            if (!moved) { m_last = f; return f; }
        }
        return -1;
    }
    void split3(int f, int v) {
        Tri o = t[f];
        int a = f, b = (int)t.size(), c = b + 1;
        t.push_back(o);
        t.push_back(o);
        t[a] = {{v, o.v[1], o.v[2]}, {o.n[0], b, c}, {o.c[0], false, false}};
        t[b] = {{v, o.v[2], o.v[0]}, {o.n[1], c, a}, {o.c[1], false, false}};
        t[c] = {{v, o.v[0], o.v[1]}, {o.n[2], a, b}, {o.c[2], false, false}};
        if (o.n[1] >= 0) t[o.n[1]].n[backTo(o.n[1], f)] = b;
        if (o.n[2] >= 0) t[o.n[2]].n[backTo(o.n[2], f)] = c;
        for (int x : {a, b, c}) home(x);
        for (int x : {a, b, c}) legal(x, 0, 0);
    }
    void split4(int f, int k, int v) {  // v is on the edge opposite corner k
        int g = t[f].n[k];
        bool fixed = t[f].c[k];
        Tri o = t[f];
        int a = o.v[k], b = o.v[(k + 1) % 3], c = o.v[(k + 2) % 3];
        int nb = o.n[(k + 1) % 3], nc = o.n[(k + 2) % 3];  // beyond c-a, and beyond a-b
        bool cb = o.c[(k + 1) % 3], cc = o.c[(k + 2) % 3];
        int f2 = (int)t.size();
        t.push_back(o);
        if (g < 0) {
            t[f] = {{v, a, b}, {nc, g, f2}, {cc, fixed, false}};
            t[f2] = {{v, c, a}, {nb, f, g}, {cb, false, fixed}};
            if (nb >= 0) t[nb].n[backTo(nb, f)] = f2;
            home(f); home(f2);
            legal(f, 0, 0); legal(f2, 0, 0);
            return;
        }
        Tri q = t[g];
        int j = backTo(g, f), d = q.v[j];
        // in g the edge runs c -> b: corners d, c, b
        int nd1 = q.n[(j + 1) % 3], nd2 = q.n[(j + 2) % 3];  // beyond b-d, and beyond d-c
        bool c1 = q.c[(j + 1) % 3], c2 = q.c[(j + 2) % 3];
        int g2 = (int)t.size();
        t.push_back(q);
        t[f]  = {{v, a, b}, {nc, g2, f2}, {cc, fixed, false}};
        t[f2] = {{v, c, a}, {nb, f, g}, {cb, false, fixed}};
        t[g]  = {{v, d, c}, {nd2, f2, g2}, {c2, fixed, false}};
        t[g2] = {{v, b, d}, {nd1, g, f}, {c1, false, fixed}};
        if (nb >= 0) t[nb].n[backTo(nb, f)] = f2;
        if (nd1 >= 0) t[nd1].n[backTo(nd1, g)] = g2;
        for (int x : {f, f2, g, g2}) home(x);
        for (int x : {f, f2, g, g2}) legal(x, 0, 0);
    }
    void flip(int f, int k) {
        int g = t[f].n[k], j = backTo(g, f);
        int a = t[f].v[k], b = t[f].v[(k + 1) % 3], c = t[f].v[(k + 2) % 3], d = t[g].v[j];
        int fca = t[f].n[(k + 1) % 3], fab = t[f].n[(k + 2) % 3], gbd = t[g].n[(j + 1) % 3], gdc = t[g].n[(j + 2) % 3];
        bool cca = t[f].c[(k + 1) % 3], cab = t[f].c[(k + 2) % 3], cbd = t[g].c[(j + 1) % 3], cdc = t[g].c[(j + 2) % 3];
        t[f] = {{a, b, d}, {gbd, g, fab}, {cbd, false, cab}};
        t[g] = {{a, d, c}, {gdc, fca, f}, {cdc, cca, false}};
        if (gbd >= 0) t[gbd].n[backTo(gbd, g)] = f;
        if (fca >= 0) t[fca].n[backTo(fca, f)] = g;
        home(f); home(g);
    }
    bool inCircle(P a, P b, P c, P d) const {
        double ax = (double)(a.x - d.x), ay = (double)(a.y - d.y), bx = (double)(b.x - d.x), by = (double)(b.y - d.y), cx = (double)(c.x - d.x), cy = (double)(c.y - d.y);
        double A = ax * ax + ay * ay, B = bx * bx + by * by, C = cx * cx + cy * cy;
        double det = A * (bx * cy - by * cx) - B * (ax * cy - ay * cx) + C * (ax * by - ay * bx);
        return det > 1e-9 * (A + B + C) * (std::fabs(bx * cy - by * cx) + std::fabs(ax * cy - ay * cx) + std::fabs(ax * by - ay * bx));
    }
    void legal(int f, int k, int depth) {
        int o = t[f].n[k];
        if (o < 0 || t[f].c[k] || depth > 200) return;
        int j = backTo(o, f), a = t[f].v[k], b = t[f].v[(k + 1) % 3], c = t[f].v[(k + 2) % 3], d = t[o].v[j];
        if (!inCircle(p[a], p[b], p[c], p[d])) return;
        if (side(a, b, d) <= 0 || side(a, d, c) <= 0) return;
        flip(f, k);  // f = a b d, o = a d c
        legal(f, 0, depth + 1);
        int i = indexOf(o, a);
        if (t[o].v[i] == a) legal(o, i, depth + 1);
    }
    std::vector<int> around(int v) const {
        std::vector<int> out;
        int start = m_at[v], f = start;
        do {
            out.push_back(f);
            int i = indexOf(f, v);
            f = t[f].n[(i + 1) % 3];
        } while (f >= 0 && f != start && out.size() <= t.size());
        if (f < 0) {  // came to the outside: go the other way too
            f = t[start].n[(indexOf(start, v) + 2) % 3];
            while (f >= 0 && out.size() <= t.size()) { out.push_back(f); f = t[f].n[(indexOf(f, v) + 2) % 3]; }
        }
        return out;
    }
    bool findEdge(int a, int b, int& f, int& k) const {
        for (int g : around(a)) {
            int i = indexOf(g, a);
            if (t[g].v[(i + 1) % 3] == b) { f = g; k = (i + 2) % 3; return true; }
            if (t[g].v[(i + 2) % 3] == b) { f = g; k = (i + 1) % 3; return true; }
        }
        return false;
    }
};

// ---------------------------------------------------------------------------------------------------
// From statements to triangles
// ---------------------------------------------------------------------------------------------------
struct Units { double mm = 1, rad = 1; };
struct Place {  // turn (and scale) then shift
    V3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, o{0, 0, 0};
    V3 dir(V3 p) const { return x * p.x + y * p.y + z * p.z; }
    V3 to(V3 p) const { return dir(p) + o; }
    Place after(const Place& b) const { return {dir(b.x), dir(b.y), dir(b.z), to(b.o)}; }  // first b, then this
};
Place inverse(const Place& p) {
    linalg::mat<double, 3, 3> m = linalg::inverse(linalg::mat<double, 3, 3>(p.x, p.y, p.z));
    Place q;
    q.x = m[0]; q.y = m[1]; q.z = m[2];
    q.o = -(q.dir(p.o));
    return q;
}

class Reader {
public:
    Reader(File& f, ReadReport& r) : F(f), rep(r) {}
    std::vector<Solid> solids;
    bool               quick = false;  // only to check a file that was just made: fewer tries
    void run();

private:
    File&       F;
    ReadReport& rep;
    Units       unit_;
    std::string firstTrouble;
    V3          spot{0, 0, 0};  // where on a face it went wrong
    bool        collect = false;  // go on after a bad face, to find all of them
    double      tol = 0.02, turnMax = 3.75 * kPi / 180;  // how closely triangles follow a curve

    // of the solid being read
    std::vector<V3>                      pts;
    std::map<int, int>                   vertexAt;  // VERTEX_POINT -> corner
    std::map<int, std::vector<int>>      rows;      // EDGE_CURVE -> its points
    Solid                                body;
    std::map<int, int>                   surfaceAt;
    std::map<int, SurfaceP>              surfaceCache;

    const std::vector<Val>& args(int id, const char* type, size_t least) {
        const std::vector<Val>* a = F.as(id, type);
        if (!a || a->size() < least) throw Trouble("#" + std::to_string(id) + " is not a proper " + type);
        return *a;
    }
    V3 triple(int id, const char* type) {
        const std::vector<Val>& a = args(id, type, 2);
        V3 v(0.0);
        for (size_t k = 0; k < 3 && k < a[1].list.size(); k++) v[(int)k] = a[1].list[k].num;
        return v;
    }
    V3 point(int id) { return triple(id, "CARTESIAN_POINT") * unit_.mm; }
    V3 direction(int id) { return unit(triple(id, "DIRECTION")); }
    Frame frame(int id) {
        Frame f;
        if (const std::vector<Val>* a = F.as(id, "AXIS1_PLACEMENT")) {
            f.o = point((*a)[1].ref);
            if (a->size() > 2 && (*a)[2].ref) f.z = direction((*a)[2].ref);
            f.x = across(f.z);
        } else {
            std::vector<Val> b = args(id, "AXIS2_PLACEMENT_3D", 2);
            f.o = point(b[1].ref);
            if (b.size() > 2 && b[2].ref) f.z = direction(b[2].ref);
            V3 x = b.size() > 3 && b[3].ref ? direction(b[3].ref) : V3(1, 0, 0);
            x -= f.z * dot(x, f.z);
            f.x = length(x) > 1e-9 ? unit(x) : across(f.z);
        }
        f.y = cross(f.z, f.x);
        return f;
    }
    static std::vector<double> knots(const std::vector<Val>& mult, const std::vector<Val>& at) {
        std::vector<double> k;
        for (size_t i = 0; i < at.size() && i < mult.size(); i++) for (int j = 0; j < (int)mult[i].num && j < 100; j++) k.push_back(at[i].num);
        return k;
    }
    static std::vector<double> evenKnots(int deg, int count, bool bezier, bool uniform) {
        std::vector<double> k;
        if (uniform) { for (int i = 0; i < count + deg + 1; i++) k.push_back(i - deg); return k; }
        if (bezier) {
            for (int j = 0; j <= deg; j++) k.push_back(0);
            for (int s = 1; s < (count - 1) / deg; s++) for (int j = 0; j < deg; j++) k.push_back(s);
            while ((int)k.size() < count + deg + 1) k.push_back((count - 1) / deg);
            return k;
        }
        for (int j = 0; j < deg; j++) k.push_back(0);
        for (int i = 0; i <= count - deg; i++) k.push_back(i);
        for (int j = 0; j < deg; j++) k.push_back(count - deg);
        return k;
    }
    static void checkKnots(const Knots& k, size_t count) {
        if (k.deg < 1 || k.deg > kMaxDegree || k.k.size() != count + k.deg + 1 || count < (size_t)k.deg + 1 || !(k.hi() > k.lo())) throw Trouble("a free curve in the file is damaged");
        for (size_t i = 1; i < k.k.size(); i++) if (k.k[i] < k.k[i - 1]) throw Trouble("a free curve in the file is damaged");
    }
    CurveP curve(int id, int depth = 0);
    SurfaceP surface(int id, int depth = 0);
    const std::vector<int>& edge(int id);
    int  corner(int vertexPoint);
    int  addPoint(V3 p) { pts.push_back(p); return (int)pts.size() - 1; }
    void face(int id, bool flip);
    void sample(const CurveIn& c, double a, double b, std::vector<double>& out);
    void triangles(const SurfaceIn& s, std::vector<std::vector<std::pair<int, V2>>>& loops, bool flip, int tag);
    void cutOpen(const SurfaceIn& s, std::vector<std::vector<std::pair<int, V2>>>& loops, bool noLoops, V2 start = V2(0.0));
    std::vector<std::pair<int, V2>> bridge(const SurfaceIn& s, int a, V2 pa, int b, V2 pb);
    static bool asFree(const SurfaceIn& s, const std::vector<std::vector<std::pair<int, V2>>>& loops, Surface& out);
    void shell(int id, bool flip, std::vector<uint32_t>& tris, std::vector<int>& tags);
    bool closeUp(std::vector<uint32_t>& tris);
    bool solid(int id, const Units& u, Solid& out);
    Units unitsOf(int rep);
    Color colourOf(int id, int depth);
    void  readColours(const std::map<int, int>& usage);
    Color bodyColour(int id, int rep, const std::vector<int>& uses);
    std::map<int, Color> colours;                       // solid, shell, face or representation -> its colour
    std::map<std::pair<int, int>, Color> coloursAt;     // ... only where the part is used in this place of an assembly
    std::map<int, double> faceArea;                     // of the solid worked out last
    std::vector<uint32_t> outT;
    std::vector<int>      outTag;
};

CurveP Reader::curve(int id, int depth) {
    if (depth > 12) throw Trouble("the file is damaged");
    for (const char* t : {"SURFACE_CURVE", "SEAM_CURVE", "INTERSECTION_CURVE"})
        if (const std::vector<Val>* a = F.as(id, t)) return curve(a->at(1).ref, depth + 1);
    if (const std::vector<Val>* a = F.as(id, "LINE")) {
        std::vector<Val> b = *a;
        auto c = std::make_shared<LineIn>();
        std::vector<Val> v = args(b.at(2).ref, "VECTOR", 3);
        c->o = point(b[1].ref);
        c->d = direction(v[1].ref) * unit_.mm * (v[2].num != 0 ? v[2].num : 1);
        return c;
    }
    if (F.as(id, "CIRCLE")) {
        std::vector<Val> b = args(id, "CIRCLE", 3);
        auto c = std::make_shared<EllipseIn>();
        c->f = frame(b[1].ref);
        c->a = c->b = c->bow = b[2].num * unit_.mm;
        return c;
    }
    if (F.as(id, "ELLIPSE")) {
        std::vector<Val> b = args(id, "ELLIPSE", 4);
        auto c = std::make_shared<EllipseIn>();
        c->f = frame(b[1].ref);
        c->a = b[2].num * unit_.mm;
        c->b = b[3].num * unit_.mm;
        c->bow = std::max(c->a, c->b);
        return c;
    }
    if (F.as(id, "PARABOLA")) {
        std::vector<Val> b = args(id, "PARABOLA", 3);
        auto c = std::make_shared<ParabolaIn>();
        c->f = frame(b[1].ref);
        c->k = b[2].num * unit_.mm;
        return c;
    }
    if (F.as(id, "HYPERBOLA")) {
        std::vector<Val> b = args(id, "HYPERBOLA", 4);
        auto c = std::make_shared<HyperbolaIn>();
        c->f = frame(b[1].ref);
        c->a = b[2].num * unit_.mm;
        c->b = b[3].num * unit_.mm;
        return c;
    }
    if (F.as(id, "POLYLINE")) {
        std::vector<Val> b = args(id, "POLYLINE", 2);
        auto c = std::make_shared<SplineIn>();
        for (const Val& v : b[1].list) c->p.push_back(point(v.ref));
        c->kn.deg = 1;
        c->kn.k = evenKnots(1, (int)c->p.size(), false, false);
        checkKnots(c->kn, c->p.size());
        c->ready();
        return c;
    }
    if (F.as(id, "TRIMMED_CURVE")) {
        std::vector<Val> b = args(id, "TRIMMED_CURVE", 6);
        auto c = std::make_shared<TrimmedIn>();
        c->c = curve(b[1].ref, depth + 1);
        bool conic = c->c->period > 0 && c->c->hi <= c->c->lo;
        auto end = [&](const Val& v, bool last) {
            double t = last ? c->c->hi : c->c->lo;
            bool found = false;
            for (const Val& k : v.list) if (k.kind == Val::Num) { t = k.num * (conic ? unit_.rad : 1); found = true; }
            if (!found) for (const Val& k : v.list) if (k.kind == Val::Ref) t = c->c->find(point(k.ref));
            return t;
        };
        c->a = end(b[2], false);
        c->b = end(b[3], true);
        bool with = b[4].yes();
        if (c->c->period > 0) {
            if (with && c->b <= c->a + 1e-12) c->b += c->c->period;
            if (!with && c->b >= c->a - 1e-12) c->b -= c->c->period;
        }
        if (c->a == c->b) throw Trouble("a curve in the file has no length");
        return c;
    }
    if (F.as(id, "COMPOSITE_CURVE")) {
        std::vector<Val> b = args(id, "COMPOSITE_CURVE", 2);
        auto c = std::make_shared<ChainIn>();
        for (const Val& v : b[1].list) {
            std::vector<Val> s = args(v.ref, "COMPOSITE_CURVE_SEGMENT", 3);
            auto part = std::make_shared<TrimmedIn>();
            part->c = curve(s[2].ref, depth + 1);
            part->a = part->c->lo;
            part->b = part->c->hi > part->c->lo ? part->c->hi : part->c->lo + part->c->period;
            if (!s[1].yes()) std::swap(part->a, part->b);
            if (part->a == part->b) throw Trouble("a curve in the file has no length");
            c->c.push_back(part);
        }
        if (c->c.empty()) throw Trouble("a curve in the file is empty");
        c->ready();
        return c;
    }
    // Free curves: one statement, or a complex one when the points have weights
    const std::vector<Val>* full = nullptr;
    for (const char* t : {"B_SPLINE_CURVE_WITH_KNOTS", "QUASI_UNIFORM_CURVE", "UNIFORM_CURVE", "BEZIER_CURVE"})
        if (const std::vector<Val>* a = F.as(id, t)) if (a->size() >= 6) full = a;
    const std::vector<Val>* base = F.as(id, "B_SPLINE_CURVE");
    if (full || base) {
        std::vector<Val> a = full ? *full : *base, kv;
        size_t from = full ? 1 : 0;  // the full form starts with a name
        if (F.as(id, "B_SPLINE_CURVE_WITH_KNOTS")) {
            kv = *F.as(id, "B_SPLINE_CURVE_WITH_KNOTS");
            if (full) kv.erase(kv.begin(), kv.begin() + 6);
        }
        bool bezier = F.as(id, "BEZIER_CURVE") != nullptr, uniform = F.as(id, "UNIFORM_CURVE") != nullptr;
        std::vector<Val> weights;
        if (const std::vector<Val>* r = F.as(id, "RATIONAL_B_SPLINE_CURVE")) weights = r->back().list;
        auto c = std::make_shared<SplineIn>();
        c->kn.deg = (int)a.at(from).num;
        for (const Val& v : a.at(from + 1).list) c->p.push_back(point(v.ref));
        for (const Val& v : weights) c->w.push_back(v.num);
        if (kv.size() >= 2) c->kn.k = knots(kv[0].list, kv[1].list);
        else if (c->kn.deg >= 1) c->kn.k = evenKnots(c->kn.deg, (int)c->p.size(), bezier, uniform);
        checkKnots(c->kn, c->p.size());
        if (!c->w.empty() && c->w.size() != c->p.size()) throw Trouble("a free curve in the file is damaged");
        c->ready();
        return c;
    }
    throw Trouble("it has a curve this program doesn't know (" + F.type(id) + ")");
}

SurfaceP Reader::surface(int id, int depth) {
    if (depth > 12) throw Trouble("the file is damaged");
    auto keep = [](Surface::Type t, const Frame& f, double r, double r2) {
        Surface s;
        s.type = t;
        for (int k = 0; k < 3; k++) { s.at[k] = f.o[k]; s.axis[k] = f.z[k]; }
        s.r = r;
        s.r2 = r2;
        return s;
    };
    if (F.as(id, "PLANE")) {
        auto s = std::make_shared<PlaneIn>();
        s->f = frame(args(id, "PLANE", 2)[1].ref);
        s->kind = keep(Surface::Plane, s->f, 0, 0);
        return s;
    }
    if (F.as(id, "CYLINDRICAL_SURFACE")) {
        std::vector<Val> a = args(id, "CYLINDRICAL_SURFACE", 3);
        auto s = std::make_shared<CylinderIn>();
        s->f = frame(a[1].ref);
        s->r = a[2].num * unit_.mm;
        s->kind = keep(Surface::Cylinder, s->f, s->r, 0);
        return s;
    }
    if (F.as(id, "CONICAL_SURFACE")) {
        std::vector<Val> a = args(id, "CONICAL_SURFACE", 4);
        auto s = std::make_shared<ConeIn>();
        s->f = frame(a[1].ref);
        s->r = a[2].num * unit_.mm;
        double half = a[3].num * unit_.rad;
        s->k = std::tan(half);
        if (std::fabs(s->k) < 1e-12) throw Trouble("it has a cone without a slope");
        double v = -s->r / s->k;
        s->poles.push_back({1, v, s->f.o + s->f.z * v, true});
        Frame tip = s->f;
        tip.o = s->poles[0].p;
        if (half < 0) tip.z = -tip.z;
        s->kind = keep(Surface::Cone, tip, std::fabs(half), 0);
        return s;
    }
    if (F.as(id, "SPHERICAL_SURFACE")) {
        std::vector<Val> a = args(id, "SPHERICAL_SURFACE", 3);
        auto s = std::make_shared<BallIn>();
        s->f = frame(a[1].ref);
        s->r = a[2].num * unit_.mm;
        s->poles.push_back({1, -kPi / 2, s->f.o - s->f.z * s->r, true});
        s->poles.push_back({1, kPi / 2, s->f.o + s->f.z * s->r, false});
        s->kind = keep(Surface::Sphere, s->f, s->r, 0);
        return s;
    }
    for (const char* t : {"TOROIDAL_SURFACE", "DEGENERATE_TOROIDAL_SURFACE"})
        if (F.as(id, t)) {
            std::vector<Val> a = args(id, t, 4);
            auto s = std::make_shared<RingIn>();
            s->f = frame(a[1].ref);
            s->R = a[2].num * unit_.mm;
            s->r = a[3].num * unit_.mm;
            if (s->R > s->r) s->kind = keep(Surface::Torus, s->f, s->R, s->r);
            else {
                double v = std::acos(std::clamp(-s->R / s->r, -1.0, 1.0)), h = s->r * std::sin(v);  // where it meets its own axis
                s->poles.push_back({1, v, s->f.o + s->f.z * h, false});
                s->poles.push_back({1, -v, s->f.o - s->f.z * h, true});
                s->period[1] = 0;
            }
            return s;
        }
    if (F.as(id, "SURFACE_OF_LINEAR_EXTRUSION")) {
        std::vector<Val> a = args(id, "SURFACE_OF_LINEAR_EXTRUSION", 3), v = args(a[2].ref, "VECTOR", 3);
        auto s = std::make_shared<PulledIn>();
        s->c = curve(a[1].ref);
        s->d = direction(v[1].ref);
        s->period[0] = s->c->period;
        s->flat = s->c->straight();
        return s;
    }
    if (F.as(id, "SURFACE_OF_REVOLUTION")) {
        std::vector<Val> a = args(id, "SURFACE_OF_REVOLUTION", 3);
        auto s = std::make_shared<TurnedIn>();
        s->c = curve(a[1].ref);
        Frame f = frame(a[2].ref);
        s->o = f.o;
        s->a = f.z;
        s->period[1] = s->c->period;
        if (s->c->hi > s->c->lo)
            for (bool low : {true, false}) {
                double t = low ? s->c->lo : s->c->hi;
                V3 p = s->c->at(t), q = p - s->o;
                if (length(q - s->a * dot(q, s->a)) < 1e-6) { s->poles.push_back({1, t, p, low}); s->period[1] = 0; }
            }
        return s;
    }
    if (F.as(id, "OFFSET_SURFACE")) {
        std::vector<Val> a = args(id, "OFFSET_SURFACE", 3);
        auto s = std::make_shared<OffsetIn>();
        s->s = surface(a[1].ref, depth + 1);
        s->d = a[2].num * unit_.mm;
        for (int k = 0; k < 2; k++) { s->period[k] = s->s->period[k]; s->lo[k] = s->s->lo[k]; s->hi[k] = s->s->hi[k]; }
        s->limited = s->s->limited;
        s->flat = s->s->flat;
        for (SurfaceIn::Pole p : s->s->poles) if (dynamic_cast<BallIn*>(s->s.get())) { p.p += unit(p.p - ((BallIn*)s->s.get())->f.o) * s->d; s->poles.push_back(p); }
        return s;
    }
    if (F.as(id, "RECTANGULAR_TRIMMED_SURFACE")) return surface(args(id, "RECTANGULAR_TRIMMED_SURFACE", 2)[1].ref, depth + 1);
    if (F.as(id, "CURVE_BOUNDED_SURFACE")) return surface(args(id, "CURVE_BOUNDED_SURFACE", 2)[1].ref, depth + 1);

    const std::vector<Val>* full = nullptr;
    for (const char* t : {"B_SPLINE_SURFACE_WITH_KNOTS", "QUASI_UNIFORM_SURFACE", "UNIFORM_SURFACE", "BEZIER_SURFACE"})
        if (const std::vector<Val>* a = F.as(id, t)) if (a->size() >= 8) full = a;
    const std::vector<Val>* base = F.as(id, "B_SPLINE_SURFACE");
    if (full || base) {
        std::vector<Val> a = full ? *full : *base, kv;
        size_t from = full ? 1 : 0;
        if (F.as(id, "B_SPLINE_SURFACE_WITH_KNOTS")) {
            kv = *F.as(id, "B_SPLINE_SURFACE_WITH_KNOTS");
            if (full) kv.erase(kv.begin(), kv.begin() + 8);
        }
        bool bezier = F.as(id, "BEZIER_SURFACE") != nullptr, uniform = F.as(id, "UNIFORM_SURFACE") != nullptr;
        std::vector<Val> weights;
        if (const std::vector<Val>* r = F.as(id, "RATIONAL_B_SPLINE_SURFACE")) weights = r->back().list;
        auto s = std::make_shared<FreeIn>();
        s->ku.deg = (int)a.at(from).num;
        s->kv.deg = (int)a.at(from + 1).num;
        std::vector<Val> grid = a.at(from + 2).list;
        for (const Val& row : grid) {
            if (s->nvp && s->nvp != (int)row.list.size()) throw Trouble("a free surface in the file is damaged");
            s->nvp = (int)row.list.size();
            for (const Val& v : row.list) s->p.push_back(point(v.ref));
        }
        for (const Val& row : weights) for (const Val& v : row.list) s->w.push_back(v.num);
        if (!s->w.empty() && s->w.size() != s->p.size()) throw Trouble("a free surface in the file is damaged");
        int nu = (int)grid.size();
        if (kv.size() >= 4) { s->ku.k = knots(kv[0].list, kv[2].list); s->kv.k = knots(kv[1].list, kv[3].list); }
        else if (s->ku.deg >= 1 && s->kv.deg >= 1) { s->ku.k = evenKnots(s->ku.deg, nu, bezier, uniform); s->kv.k = evenKnots(s->kv.deg, s->nvp, bezier, uniform); }
        checkKnots(s->ku, nu);
        checkKnots(s->kv, s->nvp);
        s->ready();
        return s;
    }
    throw Trouble("it has a surface this program doesn't know (" + F.type(id) + ")");
}

int Reader::corner(int id) {
    auto it = vertexAt.find(id);
    if (it != vertexAt.end()) return it->second;
    V3 p = F.as(id, "CARTESIAN_POINT") ? point(id) : point(args(id, "VERTEX_POINT", 2)[1].ref);
    return vertexAt[id] = addPoint(p);
}

// Parameters between a and b (without the ends) so that straight steps stay close to the curve.
void Reader::sample(const CurveIn& c, double a, double b, std::vector<double>& out) {
    if (c.straight()) return;
    if (c.bow > 0) {
        double step = turnMax;
        if (c.bow > tol) step = std::clamp(2 * std::acos(1 - tol / c.bow), turnMax / 4, turnMax);
        int n = std::max(1, (int)std::ceil(std::fabs(b - a) / step - 1e-6));
        for (int k = 1; k < n; k++) out.push_back(a + (b - a) * k / n);
        return;
    }
    std::vector<double> cut = {a};
    std::vector<double> br;
    c.breaks(br);
    double lo = std::min(a, b), hi = std::max(a, b), eps = 1e-9 * (hi - lo);
    if (c.period > 0) { size_t n = br.size(); for (size_t i = 0; i < n; i++) { br.push_back(br[i] + c.period); br.push_back(br[i] - c.period); } br.push_back(c.lo + c.period); br.push_back(c.lo); }
    std::sort(br.begin(), br.end());
    if (b < a) std::reverse(br.begin(), br.end());
    for (double t : br) if (t > lo + eps && t < hi - eps && std::fabs(t - cut.back()) > eps) cut.push_back(t);
    if (cut.size() == 1) for (int k = 1; k < 4; k++) cut.push_back(a + (b - a) * k / 4);
    cut.push_back(b);
    std::function<void(double, V3, double, V3, int)> go = [&](double t0, V3 p0, double t1, V3 p1, int depth) {
        double tm = (t0 + t1) / 2;
        V3 pm = c.at(tm), d = p1 - p0;
        double l = length(d), off = 0;
        for (double k : {0.25, 0.5, 0.75}) {
            V3 q = k == 0.5 ? pm : c.at(t0 + (t1 - t0) * k);
            double s = l > 1e-12 ? std::clamp(dot(q - p0, d) / (l * l), 0.0, 1.0) : 0;
            off = std::max(off, length(q - p0 - d * s));
        }
        if (depth < 12 && (off > tol || off > l * std::tan(turnMax / 3))) {
            go(t0, p0, tm, pm, depth + 1);
            out.push_back(tm);
            go(tm, pm, t1, p1, depth + 1);
        }
    };
    // knots that lie closer than needed are left out: merge straight runs
    std::vector<double> keep = {cut[0]};
    for (size_t k = 1; k + 1 < cut.size(); k++) {
        double t0 = keep.back(), t1 = cut[k + 1];
        V3 p0 = c.at(t0), p1 = c.at(t1), m = c.at(cut[k]), d = p1 - p0;
        double l2 = std::max(1e-30, dot(d, d)), l = std::sqrt(l2);
        double off = length(m - p0 - d * std::clamp(dot(m - p0, d) / l2, 0.0, 1.0));
        if (off > tol / 4 || off > l * std::tan(turnMax / 3)) keep.push_back(cut[k]);
    }
    keep.push_back(cut.back());
    for (size_t k = 0; k + 1 < keep.size(); k++) {
        if (k) out.push_back(keep[k]);
        go(keep[k], c.at(keep[k]), keep[k + 1], c.at(keep[k + 1]), 0);
    }
}

const std::vector<int>& Reader::edge(int id) {
    auto it = rows.find(id);
    if (it != rows.end()) return it->second;
    std::vector<Val> a = args(id, "EDGE_CURVE", 5);
    int v0 = corner(a[1].ref), v1 = corner(a[2].ref);
    CurveP c = curve(a[3].ref);
    bool with = a[4].yes();
    V3 p0 = pts[v0], p1 = pts[v1];
    if (!with) std::swap(p0, p1);  // go along the curve, turn round at the end
    std::vector<int> row;
    if (!c->straight()) {
        double t0 = c->find(p0), t1 = c->find(p1);
        bool same = v0 == v1 || length(p0 - p1) < 1e-7;
        if (c->period > 0) {
            double eps = 1e-7 * c->period;
            if (c->hi > c->lo) {  // the ends of a closed free curve are one place: take the end that leads forward
                if (std::fabs(t0 - c->hi) < eps) t0 = c->lo;
                if (std::fabs(t1 - c->lo) < eps) t1 = c->hi;
            }
            if (same) t1 = t0 + c->period;
            else { while (t1 <= t0 + eps * 1e-3) t1 += c->period; while (t1 > t0 + c->period) t1 -= c->period; }
        } else if (same && c->hi > c->lo) { t0 = c->lo; t1 = c->hi; }
        std::vector<double> ts;
        sample(*c, t0, t1, ts);
        if (same && ts.size() < 2) { ts.clear(); for (int k = 1; k < 8; k++) ts.push_back(t0 + (t1 - t0) * k / 8); }
        for (double t : ts) row.push_back(addPoint(c->at(t)));
    }
    if (!with) std::reverse(row.begin(), row.end());
    row.insert(row.begin(), v0);
    row.push_back(v1);
    return rows[id] = row;
}

// New points along the straight line from a to b in (u, v), close enough together to follow the surface.
std::vector<std::pair<int, V2>> Reader::bridge(const SurfaceIn& s, int a, V2 pa, int b, V2 pb) {
    std::vector<std::pair<int, V2>> out;
    (void)a; (void)b;
    std::function<void(V2, V3, V2, V3, int)> go = [&](V2 q0, V3 p0, V2 q1, V3 p1, int depth) {
        V2 qm = (q0 + q1) / 2.0;
        V3 pm = s.at(qm), m = (p0 + p1) / 2.0;
        double l = length(p1 - p0);
        if (depth < 9 && (length(pm - m) > tol || length(pm - m) > l * std::tan(turnMax / 2) || (depth < 1 && !s.flat && l > 1e-6 && dynamic_cast<const CylinderIn*>(&s) == nullptr && dynamic_cast<const ConeIn*>(&s) == nullptr))) {
            go(q0, p0, qm, pm, depth + 1);
            out.push_back({addPoint(pm), qm});
            go(qm, pm, q1, p1, depth + 1);
        }
    };
    go(pa, s.at(pa), pb, s.at(pb), 0);
    return out;
}

// Loops that run all the way round a surface (the two rims of a pipe) are joined with a cut from one to the other, so
// that together they enclose a flat piece. A single rim is joined to the tip or pole it goes round.
void Reader::cutOpen(const SurfaceIn& s, std::vector<std::vector<std::pair<int, V2>>>& loops, bool none, V2 start) {
    using L = std::vector<std::pair<int, V2>>;
    if (none) {
        // the whole surface
        L all;
        if (s.poles.size() == 2 && s.poles[0].side == 1) {
            double lo = std::min(s.poles[0].value, s.poles[1].value), hi = std::max(s.poles[0].value, s.poles[1].value), P = s.period[0], u = start.x;
            int a = addPoint(s.at({u, lo})), b = addPoint(s.at({u, hi}));
            L up = bridge(s, a, {u, lo}, b, {u, hi});
            all.push_back({a, {u + P, lo}});
            for (auto& q : up) all.push_back({q.first, q.second + V2(P, 0)});
            all.push_back({b, {u + P, hi}});
            all.push_back({b, {u, hi}});
            std::reverse(up.begin(), up.end());
            all.insert(all.end(), up.begin(), up.end());
            all.push_back({a, {u, lo}});
        } else if (s.period[0] > 0 && s.period[1] > 0) {
            double P = s.period[0], Q = s.period[1];
            V2 o = start;
            int a = addPoint(s.at(o));
            L right = bridge(s, a, o, a, o + V2(P, 0)), up = bridge(s, a, o, a, o + V2(0, Q));
            auto put = [&](const L& l, V2 shift, bool back) {
                L c = l;
                if (back) std::reverse(c.begin(), c.end());
                for (auto& q : c) all.push_back({q.first, q.second + shift});
            };
            all.push_back({a, o}); put(right, V2(0, 0), false);
            all.push_back({a, o + V2(P, 0)}); put(up, V2(P, 0), false);
            all.push_back({a, o + V2(P, Q)}); put(right, V2(0, Q), true);
            all.push_back({a, o + V2(0, Q)}); put(up, V2(0, 0), true);
        } else throw Trouble("a face has no outline");
        all.push_back(all.front());
        loops.push_back(all);
        return;
    }
    // how far each loop has come round when it is back where it started
    auto wraps = [&](const L& l, int k) { return s.period[k] > 0 ? (int)std::lround((l.back().second[k] - l.front().second[k]) / s.period[k]) : 0; };
    for (int k = 0; k < 2; k++) {
        std::vector<size_t> plus, minus;
        for (size_t i = 0; i < loops.size(); i++) {
            int w = wraps(loops[i], k);
            if (w > 0) plus.push_back(i);
            if (w < 0) minus.push_back(i);
        }
        if (plus.empty() && minus.empty()) continue;
        const double P = s.period[k];
        std::vector<size_t> used;
        auto crosses = [&](V2 a, V2 b, size_t skipA, size_t skipB) {  // does the cut run into another outline?
            auto side = [](V2 p, V2 q, V2 r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
            for (size_t i = 0; i < loops.size(); i++)
                for (size_t j = 0; j + 1 < loops[i].size(); j++)
                    for (int turn = -2; turn <= 2; turn++) {
                        V2 shift(0.0);
                        shift[k] = turn * P;
                        V2 c = loops[i][j].second + shift, d = loops[i][j + 1].second + shift;
                        if ((i == skipA || i == skipB) && (length(c - a) < 1e-9 || length(d - a) < 1e-9 || length(c - b) < 1e-9 || length(d - b) < 1e-9)) continue;
                        if (side(a, b, c) * side(a, b, d) <= 0 && side(c, d, a) * side(c, d, b) <= 0) return true;
                    }
            return false;
        };
        if (plus.size() == 1 && minus.size() == 1) {
            L A = loops[plus[0]], B = loops[minus[0]];
            A.pop_back();  // the last is the first again, one turn on
            B.pop_back();
            if (double Q = s.period[1 - k]; Q > 0) {  // round both ways: the second rim lies on the face's side of the first
                double a = 0, b = 0;
                for (auto& q : A) a += q.second[1 - k] / A.size();
                for (auto& q : B) b += q.second[1 - k] / B.size();
                double d = k == 0 ? b - a : a - b, want = d - std::floor(d / Q) * Q;
                if (want < 1e-6 * Q) want = Q;
                for (auto& q : B) q.second[1 - k] += (k == 0 ? 1 : -1) * (want - d);
            }
            struct Cut { double d; int i, j; double shift; };
            std::vector<Cut> cuts;
            size_t sa = std::max<size_t>(1, A.size() / 60), sb = std::max<size_t>(1, B.size() / 400);
            for (size_t i = 0; i < A.size(); i += sa)
                for (size_t j = 0; j < B.size(); j += sb) {
                    double shift = std::round((A[i].second[k] - B[j].second[k]) / P) * P;
                    V2 q = B[j].second;
                    q[k] += shift;
                    // prefer a cut straight along the surface
                    cuts.push_back({std::fabs(q[k] - A[i].second[k]) * 1000 / P + std::fabs(q[1 - k] - A[i].second[1 - k]) * 1e-6, (int)i, (int)j, shift});
                }
            std::sort(cuts.begin(), cuts.end(), [](const Cut& x, const Cut& y) { return x.d < y.d; });
            bool found = false;
            Cut c{};
            for (size_t n = 0; n < cuts.size() && n < 4000 && !found; n++) {
                c = cuts[n];
                V2 q = B[c.j].second;
                q[k] += c.shift;
                found = !crosses(A[c.i].second, q, plus[0], minus[0]);
            }
            if (!found) throw Trouble("a round face could not be cut open");
            auto from = [&](L& l, int i) {  // start at i and end there, a whole turn on
                L r;
                double dir = &l == &A ? P : -P;
                for (size_t n = 0; n <= l.size(); n++) {
                    auto q = l[(i + n) % l.size()];
                    if (i + n >= l.size()) q.second[k] += dir;
                    r.push_back(q);
                }
                return r;
            };
            L a = from(A, c.i), b = from(B, c.j);
            for (auto& q : b) q.second[k] += c.shift;
            V2 turn(0.0);
            turn[k] = P;
            L seam = bridge(s, a[0].first, a[0].second, b[0].first, b[0].second), all = a;
            for (auto& q : seam) all.push_back({q.first, q.second + turn});
            for (auto& q : b) all.push_back({q.first, q.second + turn});
            std::reverse(seam.begin(), seam.end());
            all.insert(all.end(), seam.begin(), seam.end());
            all.push_back(all.front());
            loops[plus[0]] = all;
            loops.erase(loops.begin() + minus[0]);
            return;
        }
        if (plus.size() + minus.size() == 1) {
            size_t i = plus.empty() ? minus[0] : plus[0];
            bool up = !plus.empty();
            // the face is on the left: above a loop that goes forwards in u (below when k is v)
            bool wantHigh = k == 0 ? up : !up;
            const SurfaceIn::Pole* pole = nullptr;
            for (const SurfaceIn::Pole& q : s.poles) if (q.side == 1 - k && (q.below != wantHigh || s.poles.size() == 1)) pole = &q;
            if (!pole) throw Trouble("a round face has only one edge");
            L a = loops[i];
            int tip = -1;
            for (auto& [id, n] : vertexAt) if (length(pts[n] - pole->p) < 1e-5) tip = n;
            if (tip < 0) tip = addPoint(pole->p);
            V2 turn(0.0);
            turn[k] = up ? P : -P;
            size_t n = a.size() - 1;
            for (size_t at = 0; at < n; at++) {
                V2 q = a[at].second;
                q[1 - k] = pole->value;
                if (crosses(a[at].second, q, i, i) && at + 1 < n) continue;
                L r;
                for (size_t j = 0; j <= n; j++) { auto x = a[(at + j) % n]; if (at + j >= n) x.second += turn; r.push_back(x); }
                L seam = bridge(s, r[0].first, r[0].second, tip, q);
                L all = r;
                for (auto& x : seam) all.push_back({x.first, x.second + turn});
                all.push_back({tip, q + turn});
                all.push_back({tip, q});
                std::reverse(seam.begin(), seam.end());
                all.insert(all.end(), seam.begin(), seam.end());
                all.push_back(all.front());
                loops[i] = all;
                return;
            }
        }
        throw Trouble("a round face has edges that don't fit together");
    }
    // Nothing runs all the way round. If the biggest loop is a hole, the face is the whole ball or ring around it.
    if ((s.poles.size() == 2 && s.poles[0].side == 1 && s.period[0] > 0) || (s.period[0] > 0 && s.period[1] > 0)) {
        double big = 0;
        for (L& l : loops) {
            double a = 0;
            for (size_t i = 0; i + 1 < l.size(); i++) a += l[i].second.x * l[i + 1].second.y - l[i].second.y * l[i + 1].second.x;
            if (a < 0) {
                // One that runs along the same cut both ways is an outline, not a hole: some files give it back to front
                std::set<std::pair<int, int>> steps;
                bool cut = false;
                for (size_t i = 0; i + 1 < l.size(); i++) { cut = cut || steps.count({l[i + 1].first, l[i].first}); steps.insert({l[i].first, l[i + 1].first}); }
                if (cut) { std::reverse(l.begin(), l.end()); a = -a; }
            }
            if (std::fabs(a) > std::fabs(big)) big = a;
        }
        if (big >= 0) return;
        V2 at(0.0);
        for (int k = 0; k < 2; k++) {  // cut it open in the middle of the widest stretch without holes
            const double P = s.period[k];
            if (P <= 0) continue;
            std::vector<char> hit(720, 0);
            for (const L& l : loops) {
                double lo = 1e300, hi = -1e300;
                for (auto& q : l) { lo = std::min(lo, q.second[k]); hi = std::max(hi, q.second[k]); }
                for (int i = (int)std::floor(lo / P * 720) - 1; i <= (int)std::ceil(hi / P * 720) + 1; i++) hit[((i % 720) + 720) % 720] = 1;
            }
            int best = 0, bestLen = 0;
            for (int i = 0; i < 720; i++) { int n = 0; while (n < 720 && !hit[(i + n) % 720]) n++; if (n > bestLen) { bestLen = n; best = i + n / 2; } }
            if (!bestLen) throw Trouble("a round face could not be cut open");
            at[k] = best * P / 720;
        }
        cutOpen(s, loops, true, at);
    }
}

void Reader::triangles(const SurfaceIn& s, std::vector<std::vector<std::pair<int, V2>>>& loops, bool flip, int tag) {
    auto put = [&](int a, int b, int c) {
        if (flip) std::swap(b, c);
        outT.insert(outT.end(), {(uint32_t)a, (uint32_t)b, (uint32_t)c});
        outTag.push_back(tag);
    };
    if (s.flat && loops.size() == 1 && loops[0].size() == 4 && loops[0].front().first == loops[0].back().first) {  // a triangle: nothing to work out
        const auto& l = loops[0];
        V2 a = l[1].second - l[0].second, b = l[2].second - l[0].second;
        if (a.x * b.y - a.y * b.x > 1e-12) { put(l[0].first, l[1].first, l[2].first); return; }
    }
    // stretch u and v so that lengths are about right on the surface
    V2 lo(1e300), hi(-1e300);
    for (auto& l : loops) for (auto& q : l) { lo = linalg::min(lo, q.second); hi = linalg::max(hi, q.second); }
    V2 scale(1.0);
    if (!s.flat) {
        double su = 0, sv = 0;
        for (int i = 0; i < 5; i++) for (int j = 0; j < 5; j++) {
            V3 a, b;
            s.at(lo + (hi - lo) * V2((i + 0.5) / 5, (j + 0.5) / 5), &a, &b);
            su += length(a) / 25; sv += length(b) / 25;
        }
        scale = {std::max(su, 1e-9), std::max(sv, 1e-9)};
    } else if (dynamic_cast<const PlaneIn*>(&s) == nullptr) {
        V3 a, b;
        s.at(lo, &a, &b);
        scale = {std::max(length(a), 1e-9), std::max(length(b), 1e-9)};
    }
    V2 size = (hi - lo) * scale;
    double grid = (double)(1LL << 27) / std::max({size.x, size.y, 1e-9});
    auto whole = [&](V2 q) { V2 z = (q - (lo + hi) / 2.0) * scale * grid; return Net::P{std::llround(z.x), std::llround(z.y)}; };
    Net net;
    net.begin();
    std::vector<int> id(3, -1);
    std::vector<V2>  uv(3, V2(0.0));
    std::vector<std::pair<int, int>> fix;
    for (auto& l : loops) {
        int before = -1, first = -1;
        for (size_t i = 0; i + 1 < l.size() || (i < l.size() && i == 0); i++) {
            bool fresh;
            int v = net.add(whole(l[i].second), &fresh);
            if (v < 0) throw Trouble("a face is damaged");
            if (fresh) { id.push_back(l[i].first); uv.push_back(l[i].second); }
            else if (id[v] != l[i].first) { spot = pts[l[i].first]; throw Trouble("two edges of a face touch"); }
            if (before >= 0) fix.push_back({before, v}); else first = v;
            before = v;
        }
        if (before != first) fix.push_back({before, first});
    }
    for (auto [a, b] : fix) if (!net.fixEdge(a, b)) { spot = (pts[id[a]] + pts[id[b]]) / 2.0; throw Trouble("the edges of a face cross"); }
    if (!s.flat) {  // more points where straight triangles stray from the surface
        size_t start = net.p.size();
        for (int pass = 0; pass < 24 && net.p.size() < start + 60000; pass++) {
            std::vector<char> in = net.inside();
            std::vector<V2> add;
            std::vector<char> busy(net.t.size(), 0);
            for (size_t t = 0; t < net.t.size(); t++) {
                if (in[t] != 1) continue;
                for (int k = 0; k < 3; k++) {
                    int o = net.t[t].n[k];
                    if (net.t[t].c[k] || o < (int)t || busy[t] || busy[o]) continue;
                    int a = net.t[t].v[(k + 1) % 3], b = net.t[t].v[(k + 2) % 3];
                    V2 q = (uv[a] + uv[b]) / 2.0;
                    if (id[a] == id[b]) continue;
                    V3 A = pts[id[a]], B = pts[id[b]], du, dv, m = s.at(q, &du, &dv);
                    double l = length(A - B);
                    if (l < tol * 0.5) continue;
                    // How deep the straight edge lies under the surface, and how far it runs beside the line it stands
                    // for. The edges round the face stray up to tol themselves, so the limit here is looser: a
                    // stricter one would put endless points along them.
                    V3 n = unit(cross(du, dv)), d = (B - A) / l, e = m - A - d * dot(m - A, d);
                    double deep = length(n) > 0.5 ? std::fabs(dot(e, n)) : length(e), beside = std::sqrt(std::max(0.0, dot(e, e) - deep * deep));
                    if (deep < tol * 0.05) deep = 0;
                    if (deep < tol * 1.6 && deep < 1.2 * l * std::tan(turnMax / 2) && beside < 0.2 * l) continue;
                    add.push_back(q);
                    busy[t] = busy[o] = 1;
                }
            }
            if (add.empty()) break;
            for (V2 q : add) {
                bool fresh;
                int v = net.add(whole(q), &fresh);
                if (v >= 0 && fresh) { id.push_back(addPoint(s.at(q))); uv.push_back(q); }
            }
        }
    }
    std::vector<char> in = net.inside();
    for (size_t t = 0; t < net.t.size(); t++) {
        if (in[t] != 1) continue;
        int a = id[net.t[t].v[0]], b = id[net.t[t].v[1]], c = id[net.t[t].v[2]];
        if (a == b || b == c || c == a) continue;
        put(a, b, c);
    }
}

// A free shape, or a free curve pulled or turned, as one free shape to keep with the triangles.
bool Reader::asFree(const SurfaceIn& s, const std::vector<std::vector<std::pair<int, V2>>>& loops, Surface& out) {
    out.type = Surface::Free;
    if (const FreeIn* f = dynamic_cast<const FreeIn*>(&s)) { out.shape = f->pack(); return true; }
    FreeIn f;
    if (const PulledIn* q = dynamic_cast<const PulledIn*>(&s)) {
        const SplineIn* c = dynamic_cast<const SplineIn*>(q->c.get());
        if (!c) return false;
        double lo = 1e300, hi = -1e300;
        for (auto& l : loops) for (auto& p : l) { lo = std::min(lo, p.second.y); hi = std::max(hi, p.second.y); }
        double more = 0.05 * (hi - lo) + 0.1;
        f.ku = c->kn;
        f.kv.deg = 1;
        f.kv.k = {lo - more, lo - more, hi + more, hi + more};
        f.nvp = 2;
        for (size_t i = 0; i < c->p.size(); i++)
            for (double v : {lo - more, hi + more}) { f.p.push_back(c->p[i] + q->d * v); if (!c->w.empty()) f.w.push_back(c->w[i]); }
        out.shape = f.pack();
        return true;
    }
    if (const TurnedIn* q = dynamic_cast<const TurnedIn*>(&s)) {
        const SplineIn* c = dynamic_cast<const SplineIn*>(q->c.get());
        if (!c) return false;
        // the stretch that is used, as arcs of a quarter circle at most, each made of three weighted points
        double lo = 1e300, hi = -1e300;
        for (auto& l : loops) for (auto& p : l) { lo = std::min(lo, p.second.x); hi = std::max(hi, p.second.x); }
        double spare = std::min(0.02, (2 * kPi - (hi - lo)) / 3);
        if (spare > 1e-6) { lo -= spare; hi += spare; }
        int arcs = std::max(1, (int)std::ceil((hi - lo) / (kPi / 2) - 1e-9));
        double half = (hi - lo) / arcs / 2, shrink = std::cos(half);
        f.kv = c->kn;
        f.nvp = (int)c->p.size();
        f.ku.deg = 2;
        for (int k = 0; k <= arcs; k++) for (int j = 0; j < (k % arcs ? 2 : 3); j++) f.ku.k.push_back(lo + 2 * half * k);
        for (int k = 0; k <= 2 * arcs; k++)
            for (size_t i = 0; i < c->p.size(); i++) {
                V3 d = c->p[i] - q->o, up = q->a * dot(d, q->a), r = d - up;
                f.p.push_back(q->o + up + q->turn(r, lo + half * k) / (k % 2 ? shrink : 1.0));
                f.w.push_back((c->w.empty() ? 1 : c->w[i]) * (k % 2 ? shrink : 1.0));
            }
        out.shape = f.pack();
        return true;
    }
    return false;
}

void Reader::face(int id, bool flip) {
    rep.faces++;
    const Entity& e = F.get(id);
    std::vector<Val> a;
    for (const char* t : {"ADVANCED_FACE", "FACE_SURFACE", "FACE"}) if (a.empty()) if (const std::vector<Val>* p = F.as(id, t)) a = *p;
    if (a.empty()) throw Trouble("it has a face this program doesn't know (" + e[0].type + ")");
    bool sense = a.size() < 4 || a[3].yes();
    using L = std::vector<std::pair<int, V2>>;
    std::vector<std::vector<int>> rings;
    for (const Val& b : a.at(1).list) {
        std::vector<Val> bound;
        for (const char* t : {"FACE_BOUND", "FACE_OUTER_BOUND"}) if (const std::vector<Val>* p = F.as(b.ref, t)) bound = *p;
        if (bound.size() < 3) throw Trouble("a face is damaged");
        int loop = bound[1].ref;
        std::vector<int> ring;
        if (F.as(loop, "VERTEX_LOOP")) { corner(args(loop, "VERTEX_LOOP", 2)[1].ref); continue; }
        if (const std::vector<Val>* p = F.as(loop, "POLY_LOOP")) {
            std::vector<Val> list = p->at(1).list;
            for (const Val& v : list) ring.push_back(corner(v.ref));
        } else {
            std::vector<Val> list = args(loop, "EDGE_LOOP", 2)[1].list;
            int end = -1;
            for (const Val& v : list) {
                std::vector<Val> oe = args(v.ref, "ORIENTED_EDGE", 5);
                std::vector<int> row = edge(oe[3].ref);
                if (!oe[4].yes()) std::reverse(row.begin(), row.end());
                if (end >= 0 && end != row.front() && length(pts[end] - pts[row.front()]) > 1e-2) throw Trouble("the edges round a face don't join up");
                ring.insert(ring.end(), row.begin(), row.end() - 1);
                end = row.back();
            }
            if (end >= 0 && end != ring.front() && length(pts[end] - pts[ring.front()]) > 1e-2) throw Trouble("the edges round a face don't join up");
        }
        bool turn = bound[2].yes() == !sense;  // so that the face is on the left, seen with the surface's normal up
        if (turn) std::reverse(ring.begin(), ring.end());
        std::vector<int> clean;
        for (int v : ring) if (clean.empty() || clean.back() != v) clean.push_back(v);
        while (clean.size() > 1 && clean.front() == clean.back()) clean.pop_back();
        if (clean.size() >= 2) rings.push_back(clean);
    }
    SurfaceP s;
    int tag = -1;
    if (a.size() > 2 && a[2].ref) {
        int sid = a[2].ref;
        auto it = surfaceCache.find(sid);
        s = it != surfaceCache.end() ? it->second : surfaceCache[sid] = surface(sid);
        if (s->kind.type == Surface::Other && !s->flat) rep.freeform++;
    } else {  // a flat face without a surface: its plane from the outline
        if (rings.empty()) return;
        auto p = std::make_shared<PlaneIn>();
        V3 n(0.0);
        for (size_t i = 0; i < rings[0].size(); i++) n += cross(pts[rings[0][i]] - pts[rings[0][0]], pts[rings[0][(i + 1) % rings[0].size()]] - pts[rings[0][0]]);
        p->f.o = pts[rings[0][0]];
        p->f.z = unit(n);
        p->f.x = across(p->f.z);
        p->f.y = cross(p->f.z, p->f.x);
        s = p;
    }
    std::vector<L> loops;
    for (std::vector<int>& ring : rings) {
        auto poleAt = [&](int v) { for (const SurfaceIn::Pole& q : s->poles) if (length(pts[v] - q.p) < 1e-5) return &q; return (const SurfaceIn::Pole*)nullptr; };
        size_t start = 0;
        while (start < ring.size() && poleAt(ring[start])) start++;
        if (start == ring.size()) throw Trouble("a face is damaged");
        std::rotate(ring.begin(), ring.begin() + start, ring.end());
        L l;
        const SurfaceIn::Pole* wait = nullptr;  // passed a pole: the side it goes on from comes from the next point
        int poleId = -1;
        for (size_t i = 0; i <= ring.size(); i++) {
            int v = ring[i % ring.size()];
            if (const SurfaceIn::Pole* q = poleAt(v)) {
                V2 at = l.back().second;
                at[q->side] = q->value;
                l.push_back({v, at});
                wait = q;
                poleId = v;
                continue;
            }
            V2 guess = l.empty() ? V2(0.0) : l.back().second;
            V2 q = s->find(pts[v], l.empty() || wait ? nullptr : &guess);
            if (!l.empty())
                for (int k = 0; k < 2; k++)
                    if (s->period[k] > 0) q[k] += std::round((l.back().second[k] - q[k]) / s->period[k]) * s->period[k];
            if (wait) {
                int k = 1 - wait->side;
                double P = s->period[k];
                if (P > 0) {
                    // the face is on the left, so along a pole at the top it runs backwards, at the bottom forwards
                    bool back = !wait->below == (k == 0);
                    double from = l.back().second[k], d = q[k] - from;
                    d -= std::floor(d / P) * P;  // 0..P forwards
                    if (back) d = d > P * 1e-6 && d < P * (1 - 1e-6) ? d - P : -P;
                    else if (d < P * 1e-6 || d > P * (1 - 1e-6)) d = P;
                    q[k] = from + d;
                }
                V2 at = q;
                at[wait->side] = wait->value;
                l.push_back({poleId, at});
                wait = nullptr;
            }
            l.push_back({v, q});
        }
        loops.push_back(l);
    }
    cutOpen(*s, loops, loops.empty(), V2(s->lo[0], s->lo[1]));
    if (loops.size() > 1 && (s->period[0] > 0 || s->period[1] > 0)) {
        // a hole may have been found a whole turn away from the outline it belongs in
        auto area = [](const L& l) { double a = 0; for (size_t i = 0; i + 1 < l.size(); i++) a += l[i].second.x * l[i + 1].second.y - l[i].second.y * l[i + 1].second.x; return a / 2; };
        size_t outer = 0;
        for (size_t i = 1; i < loops.size(); i++) if (std::fabs(area(loops[i])) > std::fabs(area(loops[outer]))) outer = i;
        auto within = [&](V2 q) {
            bool in = false;
            const L& o = loops[outer];
            for (size_t i = 0; i + 1 < o.size(); i++) {
                V2 a = o[i].second, b = o[i + 1].second;
                if ((a.y > q.y) != (b.y > q.y) && q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x) in = !in;
            }
            return in;
        };
        for (size_t i = 0; i < loops.size(); i++) {
            if (i == outer) continue;
            V2 best(0.0);
            int most = -1;
            for (int du : {0, 1, -1, 2, -2}) for (int dv : {0, 1, -1, 2, -2}) {
                if ((du && s->period[0] <= 0) || (dv && s->period[1] <= 0)) continue;
                V2 shift(du * s->period[0], dv * s->period[1]);
                int hits = 0;
                for (auto& q : loops[i]) hits += within(q.second + shift);
                if (hits > most) { most = hits; best = shift; }
            }
            for (auto& q : loops[i]) q.second += best;
        }
    }
    if (int sid = a.size() > 2 ? a[2].ref : 0; sid && s->kind.type != Surface::Other) {
        auto [at, fresh] = surfaceAt.insert({sid, (int)body.surfaces.size()});
        if (fresh) body.surfaces.push_back(s->kind);
        tag = at->second;
    } else if (Surface free; sid && !s->flat && asFree(*s, loops, free)) {
        tag = (int)body.surfaces.size();
        body.surfaces.push_back(free);
    }
    triangles(*s, loops, !sense != flip, tag);
}

void Reader::shell(int id, bool flip, std::vector<uint32_t>& tris, std::vector<int>& tags) {
    if (const std::vector<Val>* a = F.as(id, "ORIENTED_CLOSED_SHELL")) { shell(a->at(2).ref, flip, tris, tags); return; }
    std::vector<Val> list;
    for (const char* t : {"CLOSED_SHELL", "OPEN_SHELL", "CONNECTED_FACE_SET"}) if (const std::vector<Val>* a = F.as(id, t)) list = a->at(1).list;
    outT.clear();
    outTag.clear();
    for (const Val& f : list) {
        int face_ = f.ref;
        bool turn = flip;
        if (const std::vector<Val>* a = F.as(face_, "ORIENTED_FACE")) { if (!a->at(3).yes()) turn = !turn; face_ = a->at(2).ref; }
        const size_t before = outT.size();
        try { face(face_, turn); }
        catch (const Trouble& t) {
            if (!collect) throw;
            if (rep.badFaces.empty()) firstTrouble = t.what();
            rep.badFaces.push_back({rep.faces - 1, {spot.x, spot.y, spot.z}});
        }
        double area = 0;
        for (size_t k = before; k + 2 < outT.size(); k += 3) area += length(cross(pts[outT[k + 1]] - pts[outT[k]], pts[outT[k + 2]] - pts[outT[k]])) / 2;
        faceArea[f.ref] = area;
    }
    if (!rep.badFaces.empty() && collect) throw Trouble(firstTrouble);
    tris = outT;
    tags = outTag;
}

// Is every triangle edge shared by exactly two? If not, join corners that are in the same place and look again.
bool Reader::closeUp(std::vector<uint32_t>& tris) {
    auto closed = [&]() {
        std::map<std::pair<uint32_t, uint32_t>, int> use;
        for (size_t t = 0; t < tris.size(); t += 3) for (int k = 0; k < 3; k++) {
            uint32_t a = tris[t + k], b = tris[t + (k + 1) % 3];
            use[std::minmax(a, b)] += a < b ? 1 : -1;
        }
        for (auto& u : use) if (u.second) return false;
        return !tris.empty();
    };
    if (closed()) return true;
    for (double near : {1e-5, 1e-3, 1e-2}) {
        std::map<std::array<long long, 3>, std::vector<int>> cells;
        std::vector<int> as(pts.size(), -1);
        for (uint32_t v : tris) {
            if (as[v] >= 0) continue;
            std::array<long long, 3> c;
            for (int k = 0; k < 3; k++) c[k] = (long long)std::floor(pts[v][k] / near);
            int found = -1;
            for (int d = 0; d < 27 && found < 0; d++) {
                auto it = cells.find({c[0] + d % 3 - 1, c[1] + d / 3 % 3 - 1, c[2] + d / 9 - 1});
                if (it != cells.end()) for (int o : it->second) if (length(pts[o] - pts[v]) <= near) found = o;
            }
            as[v] = found >= 0 ? found : (int)v;
            if (found < 0) cells[c].push_back(v);
        }
        for (uint32_t& v : tris) v = as[v];
        for (size_t t = 0; t < tris.size(); t += 3) if (tris[t] == tris[t + 1] || tris[t + 1] == tris[t + 2] || tris[t + 2] == tris[t]) { tris[t] = tris[t + 1] = tris[t + 2] = 0; }
        if (closed()) return true;
    }
    return false;
}

bool Reader::solid(int id, const Units& u, Solid& out) {
    unit_ = u;
    std::vector<std::pair<int, bool>> shells;  // the outside, then the hollows
    std::string name;
    bool sheet = false;
    if (F.as(id, "BREP_WITH_VOIDS")) {
        std::vector<Val> b = args(id, "BREP_WITH_VOIDS", 1);
        if (b.size() >= 3) { name = b[0].str; shells.push_back({b[1].ref, false}); for (const Val& v : b[2].list) shells.push_back({v.ref, true}); }
        else {  // the complex form: the name and the outside are in other parts of the statement
            if (const std::vector<Val>* n = F.as(id, "REPRESENTATION_ITEM")) name = n->at(0).str;
            shells.push_back({args(id, "MANIFOLD_SOLID_BREP", 1).back().ref, false});
            for (const Val& v : b.back().list) shells.push_back({v.ref, true});
        }
    } else if (F.as(id, "SHELL_BASED_SURFACE_MODEL")) {
        std::vector<Val> a = args(id, "SHELL_BASED_SURFACE_MODEL", 2);
        name = a[0].str;
        for (const Val& v : a[1].list) shells.push_back({v.ref, false});
        sheet = true;
    } else {
        for (const char* t : {"MANIFOLD_SOLID_BREP", "FACETED_BREP"}) if (const std::vector<Val>* a = F.as(id, t)) if (a->size() >= 2) { name = (*a)[0].str; shells.push_back({a->at(1).ref, false}); }
    }
    if (shells.empty()) throw Trouble("a solid is damaged");
    std::string why;
    // coarse first; finer when the straight steps make edges of a narrow face cross
    int facesBefore = rep.faces, freeBefore = rep.freeform;
    for (double fine : quick ? std::vector<double>{1.0, 0.12} : std::vector<double>{1.0, 0.4, 0.12, 0.03}) {
        pts.clear(); vertexAt.clear(); rows.clear(); surfaceAt.clear(); surfaceCache.clear(); faceArea.clear();
        body = {};
        body.name = name;
        collect = quick ? fine < 1 : fine < 0.05;
        rep.badFaces.clear();
        rep.faces = facesBefore;
        rep.freeform = freeBefore;
        tol = 0.02 * fine;
        turnMax = 3.75 * kPi / 180 * std::max(0.25, std::sqrt(fine));
        try {
            std::vector<uint32_t> all;
            std::vector<int> tags;
            for (auto [sh, hollow] : shells) {
                std::vector<uint32_t> t;
                std::vector<int> g;
                shell(sh, false, t, g);
                if (!closeUp(t)) { if (sheet) { rep.openShells++; continue; } throw Trouble("its faces don't close"); }
                double v = 0;
                V3 o = pts[t[0]];
                for (size_t k = 0; k < t.size(); k += 3) v += dot(pts[t[k]] - o, cross(pts[t[k + 1]] - o, pts[t[k + 2]] - o)) / 6;
                if ((v < 0) != hollow) for (size_t k = 0; k < t.size(); k += 3) std::swap(t[k + 1], t[k + 2]);
                for (size_t k = 0; k < g.size(); k++) if (t[3 * k] != t[3 * k + 1]) { all.insert(all.end(), {t[3 * k], t[3 * k + 1], t[3 * k + 2]}); tags.push_back(g[k]); }
            }
            if (all.empty()) return false;
            std::vector<int> number(pts.size(), -1);
            for (uint32_t& v : all) {
                if (number[v] < 0) { number[v] = (int)(body.verts.size() / 3); body.verts.insert(body.verts.end(), {pts[v].x, pts[v].y, pts[v].z}); }
                v = number[v];
            }
            body.tris = all;
            body.triSurface = tags;
            out = body;
            return true;
        } catch (const Trouble& t) {
            why = t.what();
            if (why.find("doesn't know") != std::string::npos) break;
        } catch (const std::out_of_range&) { why = "a statement in the file is too short"; break; }
    }
    throw Trouble(why);
}

Units Reader::unitsOf(int repId) {
    Units u;
    const Entity& e = F.get(repId);
    int ctx = 0;
    for (const Part& p : e) if (!p.args.empty() && p.args.back().kind == Val::Ref) ctx = p.args.back().ref;
    if (!ctx || !F.has(ctx)) return u;
    const std::vector<Val>* g = F.as(ctx, "GLOBAL_UNIT_ASSIGNED_CONTEXT");
    if (!g || g->empty()) return u;
    std::vector<Val> list = g->back().list;
    std::function<double(int, int)> size = [&](int id, int depth) -> double {  // in metres or radians
        if (depth > 6) return 1;
        if (const std::vector<Val>* c = F.as(id, "CONVERSION_BASED_UNIT")) {
            int m = c->back().ref;
            const Entity me = F.get(m);
            for (const Part& p : me) if (p.args.size() >= 2 && p.args[0].kind == Val::Num) return p.args[0].num * size(p.args[1].ref, depth + 1);
            return 1;
        }
        if (const std::vector<Val>* s = F.as(id, "SI_UNIT")) {
            static const std::map<std::string, double> pre = {{"MILLI", 1e-3}, {"CENTI", 1e-2}, {"DECI", 1e-1}, {"MICRO", 1e-6}, {"NANO", 1e-9}, {"KILO", 1e3}, {"DECA", 10}, {"HECTO", 100}};
            size_t at = s->size() >= 2 ? s->size() - 2 : 0;
            auto it = pre.find((*s)[at].str);
            return s->size() >= 2 && it != pre.end() ? it->second : 1;
        }
        return 1;
    };
    for (const Val& v : list) {
        if (!F.has(v.ref)) continue;
        if (F.as(v.ref, "LENGTH_UNIT")) u.mm = size(v.ref, 0) * 1000;
        if (F.as(v.ref, "PLANE_ANGLE_UNIT")) u.rad = size(v.ref, 0);
    }
    return u;
}

Color Reader::colourOf(int id, int depth) {
    Color none{0, 0, 0, 0};
    if (depth > 9 || !F.has(id)) return none;
    if (const std::vector<Val>* a = F.as(id, "COLOUR_RGB")) {
        auto c = [&](size_t k) { return (unsigned char)std::lround(std::clamp(a->at(k).num, 0.0, 1.0) * 255); };
        if (a->size() >= 4) return {c(1), c(2), c(3), 255};
    }
    if (const std::vector<Val>* a = F.as(id, "DRAUGHTING_PRE_DEFINED_COLOUR")) {
        static const std::map<std::string, Color> named = {{"red", {255, 0, 0, 255}}, {"green", {0, 255, 0, 255}}, {"blue", {0, 0, 255, 255}}, {"yellow", {255, 255, 0, 255}},
            {"magenta", {255, 0, 255, 255}}, {"cyan", {0, 255, 255, 255}}, {"black", {0, 0, 0, 255}}, {"white", {255, 255, 255, 255}}};
        auto it = named.find(a->at(0).str);
        if (it != named.end()) return it->second;
    }
    const Entity e = F.get(id);
    for (const Part& p : e) {
        if (p.type.find("CURVE_STYLE") != std::string::npos || p.type == "POINT_STYLE") continue;
        for (const Val& v : p.args) {
            if (v.kind == Val::Ref) if (Color c = colourOf(v.ref, depth + 1); c.a) return c;
            for (const Val& w : v.list) if (w.kind == Val::Ref) if (Color c = colourOf(w.ref, depth + 1); c.a) return c;
        }
    }
    return none;
}

// usage: relationship between two representations -> the place in the assembly it stands for
void Reader::readColours(const std::map<int, int>& usage) {
    // a colour for one place of a part names a representation that belongs to that place
    std::set<int> places;
    for (auto [link, use] : usage) places.insert(use);
    std::map<int, int> placeOf;
    for (int id : std::vector<int>(F.all("SHAPE_DEFINITION_REPRESENTATION"))) {
        std::vector<Val> a = args(id, "SHAPE_DEFINITION_REPRESENTATION", 2);
        const std::vector<Val>* d = F.has(a[0].ref) ? F.as(a[0].ref, "PRODUCT_DEFINITION_SHAPE") : nullptr;
        if (d && d->size() >= 3 && places.count((*d)[2].ref)) placeOf[a[1].ref] = (*d)[2].ref;
    }
    std::set<int> done;
    // the overriding ones come last, so that they win
    for (const char* t : {"STYLED_ITEM", "OVER_RIDING_STYLED_ITEM", "CONTEXT_DEPENDENT_OVER_RIDING_STYLED_ITEM"})
        for (int id : std::vector<int>(F.all(t))) {
            // name, styles, item: under its own name, or (in the complex form) spread over the names it is made of
            std::vector<Val> a;
            const std::vector<Val>* own = F.as(id, t);
            if (own && own->size() >= 3) a = *own;
            else if (const std::vector<Val>* s = F.as(id, "STYLED_ITEM"); s && s->size() >= 2) { a = *s; if (a.size() == 2) a.insert(a.begin(), Val()); }
            if (a.size() < 3) continue;
            for (const Val& s : a[1].list) {
                const Color c = colourOf(s.ref, 0);
                if (!c.a) continue;
                const std::vector<Val>* by = F.as(s.ref, "PRESENTATION_STYLE_BY_CONTEXT");
                auto at = by && by->size() >= 2 ? placeOf.find(by->back().ref) : placeOf.end();
                if (at != placeOf.end()) coloursAt[{a[2].ref, at->second}] = c;
                else colours[a[2].ref] = c;
                break;
            }
        }
}

// The colour a solid shows most of. A body has one colour here; in the file each face may have its own.
// uses: the places in the assembly it is in, outermost first.
Color Reader::bodyColour(int id, int rep, const std::vector<int>& uses) {
    auto known = [&](int item) { auto c = colours.find(item); return c == colours.end() ? Color{0, 0, 0, 0} : c->second; };
    for (int use : uses)
        for (int item : {id, rep}) if (auto c = coloursAt.find({item, use}); c != coloursAt.end()) return c->second;
    std::map<std::array<int, 3>, double> area;
    Color whole = known(id);
    if (!whole.a) whole = known(rep);
    std::vector<int> shells;
    for (const Part& p : F.get(id)) for (const Val& v : p.args) {
        if (v.kind == Val::Ref) shells.push_back(v.ref);
        for (const Val& w : v.list) if (w.kind == Val::Ref) shells.push_back(w.ref);
    }
    for (int s : shells) {
        const int first = s;
        if (F.has(s)) if (const std::vector<Val>* o = F.as(s, "ORIENTED_CLOSED_SHELL")) s = o->at(2).ref;
        if (!F.has(s)) continue;
        Color shell = known(first);
        if (!shell.a) shell = known(s);
        if (!shell.a) shell = whole;
        for (const char* t : {"CLOSED_SHELL", "OPEN_SHELL", "CONNECTED_FACE_SET"}) if (const std::vector<Val>* a = F.as(s, t))
            for (const Val& f : std::vector<Val>(a->at(1).list)) {
                Color c = known(f.ref);
                if (!c.a && F.has(f.ref)) if (const std::vector<Val>* o = F.as(f.ref, "ORIENTED_FACE")) c = known(o->at(2).ref);
                if (!c.a) c = shell;
                if (c.a) area[{c.r, c.g, c.b}] += faceArea.count(f.ref) ? faceArea[f.ref] : 0;
            }
    }
    double most = -1;
    for (auto& [c, size] : area) if (size > most) { most = size; whole = {(unsigned char)c[0], (unsigned char)c[1], (unsigned char)c[2], 255}; }
    return whole;
}

void Reader::run() {
    // Representations hold solids and copies of other representations. Two that are only linked are one node.
    std::map<int, int> up;
    std::function<int(int)> top = [&](int r) { auto it = up.find(r); return it == up.end() || it->second == r ? r : it->second = top(it->second); };
    struct Child { int rep; Place place; int use; };  // use: the place in the assembly, 0 = not said
    std::map<int, std::vector<Child>> kids;
    std::set<int> inner;
    std::map<int, std::string> names;       // representation -> product
    std::map<int, int> productOf, repOf;    // representation <-> product definition
    std::map<int, int> usage;               // relationship -> next assembly usage
    auto definition = [&](int pds) {
        const std::vector<Val>* a = F.as(pds, "PRODUCT_DEFINITION_SHAPE");
        return a && a->size() >= 3 ? (*a)[2].ref : 0;
    };
    for (int id : std::vector<int>(F.all("SHAPE_DEFINITION_REPRESENTATION"))) {
        std::vector<Val> a = args(id, "SHAPE_DEFINITION_REPRESENTATION", 2);
        int pd = F.has(a[0].ref) ? definition(a[0].ref) : 0;
        if (!pd || !F.has(pd) || !F.as(pd, "PRODUCT_DEFINITION")) continue;
        productOf[a[1].ref] = pd;
        repOf[pd] = a[1].ref;
        std::string name;
        std::vector<Val> d = args(pd, "PRODUCT_DEFINITION", 3);
        for (const Part& f : Entity(F.get(d[2].ref))) if (f.args.size() >= 3) if (F.has(f.args[2].ref)) if (const std::vector<Val>* p = F.as(f.args[2].ref, "PRODUCT")) name = p->at(1).str.empty() ? p->at(0).str : p->at(1).str;
        names[a[1].ref] = name;
    }
    for (int id : std::vector<int>(F.all("CONTEXT_DEPENDENT_SHAPE_REPRESENTATION"))) {
        std::vector<Val> a = args(id, "CONTEXT_DEPENDENT_SHAPE_REPRESENTATION", 2);
        if (F.has(a[1].ref)) usage[a[0].ref] = definition(a[1].ref);
    }
    readColours(usage);
    auto spot = [&](int id, double mm) {
        Place p;
        Units keep = unit_;
        unit_.mm = mm;
        if (F.as(id, "AXIS2_PLACEMENT_3D")) { Frame f = frame(id); p.x = f.x; p.y = f.y; p.z = f.z; p.o = f.o; }
        else for (const char* t : {"CARTESIAN_TRANSFORMATION_OPERATOR_3D", "CARTESIAN_TRANSFORMATION_OPERATOR"})
            if (const std::vector<Val>* q = F.as(id, t)) {
                std::vector<Val> a = *q;
                size_t k = a.size() >= 7 ? 2 : 1;  // name(s), axis 1, axis 2, origin, scale, axis 3
                p.x = a[k].ref ? direction(a[k].ref) : V3(1, 0, 0);
                p.y = a.size() > k + 1 && a[k + 1].ref ? direction(a[k + 1].ref) : V3(0, 1, 0);
                p.z = a.size() > k + 4 && a[k + 4].ref ? direction(a[k + 4].ref) : cross(p.x, p.y);
                if (a.size() > k + 2 && a[k + 2].ref) p.o = point(a[k + 2].ref);
                double s = a.size() > k + 3 && a[k + 3].kind == Val::Num && a[k + 3].num > 0 ? a[k + 3].num : 1;
                p.x *= s; p.y *= s; p.z *= s;
                break;
            }
        unit_ = keep;
        return p;
    };
    struct Link { int child, parent; Place place; int use; };
    std::vector<Link> links;
    std::set<int> done;
    for (const char* t : {"SHAPE_REPRESENTATION_RELATIONSHIP", "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION", "REPRESENTATION_RELATIONSHIP"})
        for (int id : std::vector<int>(F.all(t))) {
            if (!done.insert(id).second) continue;
            const std::vector<Val>* r = F.as(id, "REPRESENTATION_RELATIONSHIP");
            if (!r || r->size() < 4) r = F.as(id, "SHAPE_REPRESENTATION_RELATIONSHIP");
            if (!r || r->size() < 4) continue;
            int r1 = (*r)[2].ref, r2 = (*r)[3].ref;
            if (!F.has(r1) || !F.has(r2)) continue;
            const std::vector<Val>* w = F.as(id, "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION");
            if (!w) { up.emplace(r1, r1); up.emplace(r2, r2); up[top(r1)] = top(r2); continue; }
            int idt = w->back().ref;
            Place p;
            if (F.has(idt)) {
                if (const std::vector<Val>* q = F.as(idt, "ITEM_DEFINED_TRANSFORMATION")) {
                    int a1 = q->at(2).ref, a2 = q->at(3).ref;
                    p = spot(a2, unitsOf(r2).mm).after(inverse(spot(a1, unitsOf(r1).mm)));
                } else p = spot(idt, unitsOf(r2).mm);
            }
            int child = r1, parent = r2;
            auto u = usage.find(id);
            if (u != usage.end() && F.has(u->second)) if (const std::vector<Val>* n = F.as(u->second, "NEXT_ASSEMBLY_USAGE_OCCURRENCE")) {
                int pd1 = n->at(3).ref, pd2 = n->at(4).ref;  // the assembly, the part in it
                if (repOf.count(pd1) && repOf.count(pd2) && repOf[pd1] == r1 && repOf[pd2] == r2) { child = r2; parent = r1; p = inverse(p); }
            }
            links.push_back({child, parent, p, u == usage.end() ? 0 : u->second});
        }
    std::map<int, std::vector<int>> items;  // node -> solids in it
    std::map<int, Units> unitAt;
    std::map<int, int> repAt;               // solid -> the representation that lists it
    std::set<int> reps;
    for (const char* t : {"SHAPE_REPRESENTATION", "ADVANCED_BREP_SHAPE_REPRESENTATION", "FACETED_BREP_SHAPE_REPRESENTATION", "MANIFOLD_SURFACE_SHAPE_REPRESENTATION",
                          "GEOMETRICALLY_BOUNDED_SURFACE_SHAPE_REPRESENTATION", "GEOMETRICALLY_BOUNDED_WIREFRAME_SHAPE_REPRESENTATION", "REPRESENTATION"})
        for (int id : F.all(t)) reps.insert(id);
    std::set<int> placed;
    for (int id : reps) {
        std::vector<Val> list;
        for (const Part& p : F.get(id)) if (p.args.size() >= 2 && p.args[p.args.size() - 2].kind == Val::List) list = p.args[p.args.size() - 2].list;
        int node = top(id);
        for (const Val& v : list) {
            if (!F.has(v.ref)) continue;
            const std::string type = F.type(v.ref);
            bool brep = false;
            for (const char* t : {"MANIFOLD_SOLID_BREP", "BREP_WITH_VOIDS", "FACETED_BREP", "SHELL_BASED_SURFACE_MODEL"}) brep = brep || F.as(v.ref, t);
            if (brep) { items[node].push_back(v.ref); unitAt[v.ref] = unitsOf(id); repAt[v.ref] = id; placed.insert(v.ref); }
            if (F.as(v.ref, "MAPPED_ITEM")) {
                std::vector<Val> m = args(v.ref, "MAPPED_ITEM", 3), map = args(m[1].ref, "REPRESENTATION_MAP", 2);
                int from = map[1].ref;
                if (!F.has(from)) continue;
                links.push_back({from, id, spot(m[2].ref, unitsOf(id).mm).after(inverse(spot(map[0].ref, unitsOf(from).mm))), 0});
            }
        }
    }
    for (const Link& l : links) {
        int c = top(l.child), p = top(l.parent);
        if (c == p) continue;
        kids[p].push_back({c, l.place, l.use});
        inner.insert(c);
    }
    std::map<int, std::string> nodeName;
    for (auto& [r, n] : names) if (!n.empty()) nodeName[top(r)] = n;
    std::set<int> nodes;
    for (int id : reps) nodes.insert(top(id));
    std::map<int, Solid> made;
    std::map<int, bool>  failed;
    std::map<int, std::map<int, double>> areas;  // of the faces, for the colour
    std::string why;
    auto emit = [&](int id, const Units& u, const Place& at, const std::string& product, int home, const std::vector<int>& uses) {
        if (failed[id]) return;
        auto it = made.find(id);
        if (it == made.end()) {
            Solid s;
            try {
                if (!solid(id, u, s)) { failed[id] = true; return; }
            } catch (const Trouble& t) { why = t.what(); rep.badSolids++; failed[id] = true; return; }
            areas[id] = faceArea;
            it = made.emplace(id, std::move(s)).first;
        }
        Solid s = it->second;
        faceArea = areas[id];
        s.color = bodyColour(id, home, uses);
        for (size_t k = 0; k < s.verts.size(); k += 3) {
            V3 p = at.to({s.verts[k], s.verts[k + 1], s.verts[k + 2]});
            s.verts[k] = p.x; s.verts[k + 1] = p.y; s.verts[k + 2] = p.z;
        }
        double grow = length(at.x);
        for (Surface& f : s.surfaces) {
            V3 p = at.to({f.at[0], f.at[1], f.at[2]}), d = unit(at.dir({f.axis[0], f.axis[1], f.axis[2]}));
            for (int k = 0; k < 3; k++) { f.at[k] = p[k]; f.axis[k] = d[k]; }
            if (f.type != Surface::Cone) f.r *= grow;
            f.r2 *= grow;
            moveShape(f, [&](double* p) { V3 q = at.to({p[0], p[1], p[2]}); p[0] = q.x; p[1] = q.y; p[2] = q.z; });
        }
        if (dot(cross(at.x, at.y), at.z) < 0) for (size_t k = 0; k < s.tris.size(); k += 3) std::swap(s.tris[k + 1], s.tris[k + 2]);
        auto dull = [](const std::string& n) { return n.empty() || n == "NONE" || n == "None" || n == "' '"; };
        if (dull(s.name)) s.name = product;
        if (!dull(product)) s.product = product;
        solids.push_back(std::move(s));
    };
    std::vector<int> uses;
    std::function<void(int, const Place&, int)> walk = [&](int node, const Place& at, int depth) {
        if (depth > 30 || solids.size() > 5000) return;
        for (int id : items[node]) emit(id, unitAt[id], at, nodeName[node], repAt[id], uses);
        for (const Child& c : std::vector<Child>(kids[node])) {
            if (c.use) uses.push_back(c.use);
            walk(c.rep, at.after(c.place), depth + 1);
            if (c.use) uses.pop_back();
        }
    };
    for (int n : nodes) if (!inner.count(n)) walk(n, Place(), 0);
    if (solids.empty() && rep.badSolids == 0)  // solids that no representation mentions
        for (const char* t : {"MANIFOLD_SOLID_BREP", "BREP_WITH_VOIDS", "FACETED_BREP"})
            for (int id : std::vector<int>(F.all(t))) if (!placed.count(id)) emit(id, Units(), Place(), "", 0, uses);
    if (solids.empty() && !why.empty()) throw Trouble(why);
}

}  // namespace

void nameApart(std::vector<Solid>& solids, std::set<std::string> taken) {
    auto plain = [](const std::string& n) {  // "Body1", "Solid 2", "Body": says nothing
        size_t end = n.find_last_not_of("0123456789 ");
        std::string word = end == std::string::npos ? "" : n.substr(0, end + 1);
        for (char& c : word) c = (char)std::tolower((unsigned char)c);
        return word.empty() || word == "body" || word == "solid" || word == "brep" || word == "part";
    };
    std::map<std::string, std::set<std::string>> owners;                 // name -> the components that use it
    std::map<std::string, std::set<std::string>> inside;                 // component -> the names in it
    for (const Solid& s : solids) { owners[s.name].insert(s.product); inside[s.product].insert(s.name); }
    for (Solid& s : solids) {
        if (s.product.empty()) continue;
        const bool alone = inside[s.product].size() == 1, shared = owners[s.name].size() > 1;
        if (alone && (shared || plain(s.name))) s.name = s.product;
        else if (!alone && shared) s.name = s.product + " " + s.name;
    }
    for (Solid& s : solids) {
        if (s.name.empty()) continue;  // gets the program's own BodyN
        const std::string first = s.name;
        for (int n = 2; !taken.insert(s.name).second; n++) s.name = first + " " + std::to_string(n);
    }
}

bool read(const std::string& text, std::vector<Solid>& out, ReadReport& report, std::string& error, bool quick) {
    out.clear();
    report = {};
    File f(text);
    try {
        f.index();
        if (!f.isStep) { error = "That is not a STEP file"; return false; }
        report.program = f.program;
        Reader r(f, report);
        r.quick = quick;
        r.run();
        out = std::move(r.solids);
    } catch (const Trouble& t) {
        error = std::string("Could not open the STEP file: ") + t.what();
        return false;
    } catch (const std::out_of_range&) {
        error = "Could not open the STEP file: it is damaged";
        return false;
    }
    if (out.empty()) {
        error = report.openShells ? "The STEP file only holds loose surfaces, not closed solids"
              : !f.all("TRIANGULATED_FACE").empty() || !f.all("COMPLEX_TRIANGULATED_FACE").empty() || !f.all("TESSELLATED_SOLID").empty()
                  ? "The STEP file only holds triangles. Export it as a solid, or use STL"
                  : "There are no solids in the STEP file";
        return false;
    }
    return true;
}

}  // namespace step
