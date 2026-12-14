#include "SvgImport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>

namespace {

// A 2D affine transform: x' = a x + c y + e, y' = b x + d y + f (SVG's matrix order).
struct Xform {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Xform operator*(const Xform& o) const {  // this after o
        return {a * o.a + c * o.b, b * o.a + d * o.b, a * o.c + c * o.d, b * o.c + d * o.d,
                a * o.e + c * o.f + e, b * o.e + d * o.f + f};
    }
    Vector2 apply(double x, double y) const { return {(float)(a * x + c * y + e), (float)(b * x + d * y + f)}; }
};

const double kPi = 3.14159265358979323846;

// Numbers in SVG can run together: "1.5.5" is 1.5 and .5, "1-2" is 1 and -2.
struct NumReader {
    const char* p;
    const char* end;
    void skip() {
        while (p < end && (std::isspace((unsigned char)*p) || *p == ',')) p++;
    }
    bool more() {
        skip();
        return p < end && (std::isdigit((unsigned char)*p) || *p == '-' || *p == '+' || *p == '.');
    }
    bool num(double& v) {
        skip();
        if (p >= end) return false;
        const char* s = p;
        if (*p == '+' || *p == '-') p++;
        bool dot = false, digits = false;
        while (p < end && (std::isdigit((unsigned char)*p) || (*p == '.' && !dot))) {
            if (*p == '.') dot = true; else digits = true;
            p++;
        }
        if (!digits) { p = s; return false; }
        if (p < end && (*p == 'e' || *p == 'E')) {
            const char* q = p + 1;
            if (q < end && (*q == '+' || *q == '-')) q++;
            if (q < end && std::isdigit((unsigned char)*q)) {
                p = q;
                while (p < end && std::isdigit((unsigned char)*p)) p++;
            }
        }
        v = std::strtod(std::string(s, p).c_str(), nullptr);
        return true;
    }
    bool flag(double& v) {  // arc flags may be written without separators: "a1 1 0 011 1"
        skip();
        if (p < end && (*p == '0' || *p == '1')) { v = *p - '0'; p++; return true; }
        return false;
    }
};

Xform parseTransform(const std::string& s) {
    Xform t;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && !std::isalpha((unsigned char)s[i])) i++;
        size_t nameStart = i;
        while (i < s.size() && std::isalpha((unsigned char)s[i])) i++;
        std::string name = s.substr(nameStart, i - nameStart);
        size_t open = s.find('(', i), close = s.find(')', i);
        if (name.empty() || open == std::string::npos || close == std::string::npos) break;
        std::string args = s.substr(open + 1, close - open - 1);
        std::vector<double> v;
        NumReader r{args.c_str(), args.c_str() + args.size()};
        double x;
        while (r.num(x)) v.push_back(x);
        i = close + 1;
        Xform m;
        if (name == "matrix" && v.size() >= 6) m = {v[0], v[1], v[2], v[3], v[4], v[5]};
        else if (name == "translate" && !v.empty()) { m.e = v[0]; m.f = v.size() > 1 ? v[1] : 0; }
        else if (name == "scale" && !v.empty()) { m.a = v[0]; m.d = v.size() > 1 ? v[1] : v[0]; }
        else if (name == "rotate" && !v.empty()) {
            double r0 = v[0] * kPi / 180, cs = std::cos(r0), sn = std::sin(r0);
            Xform rot{cs, sn, -sn, cs, 0, 0};
            if (v.size() >= 3) {
                Xform to{1, 0, 0, 1, v[1], v[2]}, back{1, 0, 0, 1, -v[1], -v[2]};
                m = to * rot * back;
            } else {
                m = rot;
            }
        } else if (name == "skewX" && !v.empty()) m.c = std::tan(v[0] * kPi / 180);
        else if (name == "skewY" && !v.empty()) m.b = std::tan(v[0] * kPi / 180);
        t = t * m;
    }
    return t;
}

std::map<std::string, std::string> parseAttrs(const std::string& tag) {
    std::map<std::string, std::string> a;
    size_t i = 0;
    while (i < tag.size() && !std::isspace((unsigned char)tag[i])) i++;  // skip the element name
    while (i < tag.size()) {
        while (i < tag.size() && std::isspace((unsigned char)tag[i])) i++;
        size_t ks = i;
        while (i < tag.size() && tag[i] != '=' && !std::isspace((unsigned char)tag[i]) && tag[i] != '/') i++;
        std::string key = tag.substr(ks, i - ks);
        while (i < tag.size() && std::isspace((unsigned char)tag[i])) i++;
        if (i >= tag.size() || tag[i] != '=') { i++; continue; }
        i++;
        while (i < tag.size() && std::isspace((unsigned char)tag[i])) i++;
        if (i >= tag.size()) break;
        char q = tag[i];
        if (q != '"' && q != '\'') continue;
        size_t ve = tag.find(q, i + 1);
        if (ve == std::string::npos) break;
        a[key] = tag.substr(i + 1, ve - i - 1);
        i = ve + 1;
    }
    return a;
}

double attrNum(const std::map<std::string, std::string>& a, const char* key, double def = 0) {
    auto it = a.find(key);
    if (it == a.end()) return def;
    return std::strtod(it->second.c_str(), nullptr);
}

// A length with a unit, in mm. Plain numbers and px are 96 per inch.
double lengthMm(const std::string& s, bool& ok) {
    char* endp = nullptr;
    double v = std::strtod(s.c_str(), &endp);
    ok = endp != s.c_str();
    std::string u = endp ? std::string(endp) : "";
    u.erase(std::remove_if(u.begin(), u.end(), [](char ch) { return std::isspace((unsigned char)ch); }), u.end());
    if (u == "mm") return v;
    if (u == "cm") return v * 10;
    if (u == "in") return v * 25.4;
    if (u == "pt") return v * 25.4 / 72;
    if (u == "pc") return v * 25.4 / 6;
    if (u == "%") { ok = false; return 0; }
    return v * 25.4 / 96;
}

struct PathBuilder {
    Xform                 xf;
    std::vector<SvgLoop>& out;
    SvgLoop               cur;
    void move(double x, double y) {
        flush();
        cur.pts.push_back(xf.apply(x, y));
    }
    void line(double x, double y) { cur.pts.push_back(xf.apply(x, y)); }
    void close() {
        cur.closed = true;
        flush();
    }
    void flush() {
        if (cur.pts.size() >= 2) out.push_back(cur);
        cur = SvgLoop{};
    }
};

void cubic(PathBuilder& b, double x0, double y0, double x1, double y1, double x2, double y2, double x3, double y3) {
    double len = std::hypot(x1 - x0, y1 - y0) + std::hypot(x2 - x1, y2 - y1) + std::hypot(x3 - x2, y3 - y2);
    int n = std::clamp((int)(len / 2), 8, 64);
    for (int i = 1; i <= n; i++) {
        double t = (double)i / n, u = 1 - t;
        double x = u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3;
        double y = u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3;
        b.line(x, y);
    }
}

// SVG arc (endpoint form) to points, following the SVG spec's conversion to centre form.
void arc(PathBuilder& b, double x1, double y1, double rx, double ry, double phiDeg, bool large, bool sweep, double x2, double y2) {
    if (rx == 0 || ry == 0) { b.line(x2, y2); return; }
    rx = std::fabs(rx); ry = std::fabs(ry);
    double phi = phiDeg * kPi / 180, cs = std::cos(phi), sn = std::sin(phi);
    double dx = (x1 - x2) / 2, dy = (y1 - y2) / 2;
    double xp = cs * dx + sn * dy, yp = -sn * dx + cs * dy;
    double lam = xp * xp / (rx * rx) + yp * yp / (ry * ry);
    if (lam > 1) { rx *= std::sqrt(lam); ry *= std::sqrt(lam); }
    double num = rx * rx * ry * ry - rx * rx * yp * yp - ry * ry * xp * xp;
    double den = rx * rx * yp * yp + ry * ry * xp * xp;
    double k = den > 0 ? std::sqrt(std::max(0.0, num / den)) : 0;
    if (large == sweep) k = -k;
    double cxp = k * rx * yp / ry, cyp = -k * ry * xp / rx;
    double cx = cs * cxp - sn * cyp + (x1 + x2) / 2, cy = sn * cxp + cs * cyp + (y1 + y2) / 2;
    auto ang = [](double ux, double uy, double vx, double vy) {
        double a = std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
        return a;
    };
    double t1 = ang(1, 0, (xp - cxp) / rx, (yp - cyp) / ry);
    double dt = ang((xp - cxp) / rx, (yp - cyp) / ry, (-xp - cxp) / rx, (-yp - cyp) / ry);
    if (!sweep && dt > 0) dt -= 2 * kPi;
    if (sweep && dt < 0) dt += 2 * kPi;
    int n = std::clamp((int)(std::fabs(dt) / (2 * kPi) * 64), 4, 64);
    for (int i = 1; i <= n; i++) {
        double t = t1 + dt * i / n;
        double ex = rx * std::cos(t), ey = ry * std::sin(t);
        b.line(cs * ex - sn * ey + cx, sn * ex + cs * ey + cy);
    }
}

void parsePath(const std::string& d, PathBuilder& b) {
    NumReader r{d.c_str(), d.c_str() + d.size()};
    double cx = 0, cy = 0, sx = 0, sy = 0;     // current point, subpath start
    double lcx = 0, lcy = 0;                   // last control point (for S and T)
    char cmd = 0, prev = 0;
    while (true) {
        r.skip();
        if (r.p >= r.end) break;
        if (std::isalpha((unsigned char)*r.p)) cmd = *r.p++;
        else if (!cmd) break;
        bool rel = std::islower((unsigned char)cmd);
        char C = (char)std::toupper((unsigned char)cmd);
        double v[7];
        auto need = [&](int n) {
            for (int i = 0; i < n; i++)
                if (!r.num(v[i])) return false;
            return true;
        };
        if (C == 'Z') {
            b.close();
            cx = sx; cy = sy;
            b.cur.pts.clear();
            prev = 'Z';
            cmd = 0;
            continue;
        }
        if (C == 'M') {
            if (!need(2)) break;
            cx = rel ? cx + v[0] : v[0]; cy = rel ? cy + v[1] : v[1];
            sx = cx; sy = cy;
            b.move(cx, cy);
            cmd = rel ? 'l' : 'L';  // further pairs are lines
        } else if (C == 'L') {
            if (!need(2)) break;
            cx = rel ? cx + v[0] : v[0]; cy = rel ? cy + v[1] : v[1];
            if (b.cur.pts.empty()) b.move(sx, sy);
            b.line(cx, cy);
        } else if (C == 'H') {
            if (!need(1)) break;
            cx = rel ? cx + v[0] : v[0];
            if (b.cur.pts.empty()) b.move(sx, sy);
            b.line(cx, cy);
        } else if (C == 'V') {
            if (!need(1)) break;
            cy = rel ? cy + v[0] : v[0];
            if (b.cur.pts.empty()) b.move(sx, sy);
            b.line(cx, cy);
        } else if (C == 'C' || C == 'S') {
            double x1, y1;
            int o = 0;
            if (C == 'C') {
                if (!need(6)) break;
                x1 = rel ? cx + v[0] : v[0]; y1 = rel ? cy + v[1] : v[1];
                o = 2;
            } else {
                if (!need(4)) break;
                bool smooth = prev == 'C' || prev == 'S';
                x1 = smooth ? 2 * cx - lcx : cx; y1 = smooth ? 2 * cy - lcy : cy;
            }
            double x2 = rel ? cx + v[o] : v[o], y2 = rel ? cy + v[o + 1] : v[o + 1];
            double x3 = rel ? cx + v[o + 2] : v[o + 2], y3 = rel ? cy + v[o + 3] : v[o + 3];
            if (b.cur.pts.empty()) b.move(sx, sy);
            cubic(b, cx, cy, x1, y1, x2, y2, x3, y3);
            lcx = x2; lcy = y2; cx = x3; cy = y3;
        } else if (C == 'Q' || C == 'T') {
            double qx, qy, x, y;
            if (C == 'Q') {
                if (!need(4)) break;
                qx = rel ? cx + v[0] : v[0]; qy = rel ? cy + v[1] : v[1];
                x = rel ? cx + v[2] : v[2]; y = rel ? cy + v[3] : v[3];
            } else {
                if (!need(2)) break;
                bool smooth = prev == 'Q' || prev == 'T';
                qx = smooth ? 2 * cx - lcx : cx; qy = smooth ? 2 * cy - lcy : cy;
                x = rel ? cx + v[0] : v[0]; y = rel ? cy + v[1] : v[1];
            }
            if (b.cur.pts.empty()) b.move(sx, sy);
            // a quadratic is a cubic with its controls 2/3 of the way to the quadratic control
            cubic(b, cx, cy, cx + 2.0 / 3 * (qx - cx), cy + 2.0 / 3 * (qy - cy), x + 2.0 / 3 * (qx - x), y + 2.0 / 3 * (qy - y), x, y);
            lcx = qx; lcy = qy; cx = x; cy = y;
        } else if (C == 'A') {
            double fl, fs;
            if (!r.num(v[0]) || !r.num(v[1]) || !r.num(v[2]) || !r.flag(fl) || !r.flag(fs) || !r.num(v[3]) || !r.num(v[4])) break;
            double x = rel ? cx + v[3] : v[3], y = rel ? cy + v[4] : v[4];
            if (b.cur.pts.empty()) b.move(sx, sy);
            arc(b, cx, cy, v[0], v[1], v[2], fl != 0, fs != 0, x, y);
            cx = x; cy = y;
        } else {
            break;  // unknown command: stop reading this path
        }
        prev = C;
        if (!r.more() && !(r.p < r.end && std::isalpha((unsigned char)*r.p))) {
            // fall through to the next command letter
        }
    }
    b.flush();
}

void ellipse(PathBuilder& b, double cx, double cy, double rx, double ry) {
    if (rx <= 0 || ry <= 0) return;
    for (int i = 0; i < 64; i++) {
        double t = 2 * kPi * i / 64;
        if (i == 0) b.move(cx + rx * std::cos(t), cy + ry * std::sin(t));
        else b.line(cx + rx * std::cos(t), cy + ry * std::sin(t));
    }
    b.close();
}

}  // namespace

bool readSvg(const std::string& text, std::vector<SvgLoop>& loops, std::string& error, bool* realUnits) {
    loops.clear();
    if (realUnits) *realUnits = false;
    std::vector<SvgLoop> raw;
    std::vector<Xform> stack = {Xform{}};
    Xform rootScale;  // user units -> mm, from the <svg> element
    bool haveRoot = false;
    int skipDepth = 0;  // inside <defs>, <clipPath> and the like
    size_t i = 0;
    while ((i = text.find('<', i)) != std::string::npos) {
        if (text.compare(i, 4, "<!--") == 0) { size_t e = text.find("-->", i); i = e == std::string::npos ? text.size() : e + 3; continue; }
        if (text.compare(i, 2, "<?") == 0 || text.compare(i, 2, "<!") == 0) { size_t e = text.find('>', i); i = e == std::string::npos ? text.size() : e + 1; continue; }
        size_t e = i + 1;
        char q = 0;
        while (e < text.size() && (q || text[e] != '>')) {
            if (q && text[e] == q) q = 0;
            else if (!q && (text[e] == '"' || text[e] == '\'')) q = text[e];
            e++;
        }
        if (e >= text.size()) break;
        std::string tag = text.substr(i + 1, e - i - 1);
        i = e + 1;
        bool closing = !tag.empty() && tag[0] == '/';
        bool selfClose = !tag.empty() && tag.back() == '/';
        if (selfClose) tag.pop_back();
        std::string name;
        for (size_t k = closing ? 1 : 0; k < tag.size() && !std::isspace((unsigned char)tag[k]); k++) name += tag[k];
        if (size_t colon = name.find(':'); colon != std::string::npos) name = name.substr(colon + 1);
        static const char* hiddenParents[] = {"defs", "clipPath", "mask", "symbol", "marker", "pattern", "style", "metadata", "title", "desc"};
        bool isHidden = false;
        for (const char* h : hiddenParents) isHidden |= name == h;
        if (skipDepth > 0) {  // inside something that isn't drawn: just keep count of nesting
            if (closing) skipDepth--;
            else if (!selfClose) skipDepth++;
            continue;
        }
        if (closing) {
            if ((name == "g" || name == "svg" || name == "a") && stack.size() > 1) stack.pop_back();
            continue;
        }
        auto a = parseAttrs(tag);
        bool none = a.count("style") && a["style"].find("display:none") != std::string::npos;
        if (a.count("display") && a["display"] == "none") none = true;
        if (isHidden || none) {
            if (!selfClose) skipDepth = 1;
            continue;
        }
        Xform t = stack.back() * (a.count("transform") ? parseTransform(a["transform"]) : Xform{});
        if (name == "svg" && !haveRoot) {
            haveRoot = true;
            double vbx = 0, vby = 0, vbw = 0, vbh = 0;
            if (a.count("viewBox")) {
                NumReader r{a["viewBox"].c_str(), a["viewBox"].c_str() + a["viewBox"].size()};
                r.num(vbx); r.num(vby); r.num(vbw); r.num(vbh);
            }
            bool okW = false, okH = false;
            double wmm = a.count("width") ? lengthMm(a["width"], okW) : 0;
            double hmm = a.count("height") ? lengthMm(a["height"], okH) : 0;
            double sx = 25.4 / 96, sy = 25.4 / 96;
            auto real = [&](const char* k) {
                if (!a.count(k)) return false;
                const std::string& s = a[k];
                return s.find("mm") != std::string::npos || s.find("cm") != std::string::npos || s.find("in") != std::string::npos ||
                       s.find("pt") != std::string::npos || s.find("pc") != std::string::npos;
            };
            if (realUnits) *realUnits = real("width") || real("height");
            if (vbw > 0 && vbh > 0) {
                if (okW) sx = wmm / vbw;
                if (okH) sy = hmm / vbh;
                if (okW && !okH) sy = sx;
                if (okH && !okW) sx = sy;
            }
            rootScale = {sx, 0, 0, sy, -vbx * sx, -vby * sy};
            stack.back() = rootScale;
            if (!selfClose) stack.push_back(stack.back());
            continue;
        }
        if (name == "g" || name == "svg" || name == "a") {
            if (!selfClose) stack.push_back(t);
            continue;
        }
        PathBuilder b{t, raw, {}};
        if (name == "path" && a.count("d")) {
            parsePath(a["d"], b);
        } else if (name == "rect") {
            double x = attrNum(a, "x"), y = attrNum(a, "y"), w = attrNum(a, "width"), h = attrNum(a, "height");
            if (w > 0 && h > 0) { b.move(x, y); b.line(x + w, y); b.line(x + w, y + h); b.line(x, y + h); b.close(); }
        } else if (name == "circle") {
            double r0 = attrNum(a, "r");
            ellipse(b, attrNum(a, "cx"), attrNum(a, "cy"), r0, r0);
        } else if (name == "ellipse") {
            ellipse(b, attrNum(a, "cx"), attrNum(a, "cy"), attrNum(a, "rx"), attrNum(a, "ry"));
        } else if (name == "line") {
            b.move(attrNum(a, "x1"), attrNum(a, "y1"));
            b.line(attrNum(a, "x2"), attrNum(a, "y2"));
            b.flush();
        } else if ((name == "polyline" || name == "polygon") && a.count("points")) {
            NumReader r{a["points"].c_str(), a["points"].c_str() + a["points"].size()};
            double x, y;
            bool first = true;
            while (r.num(x) && r.num(y)) {
                if (first) b.move(x, y); else b.line(x, y);
                first = false;
            }
            if (name == "polygon") b.close(); else b.flush();
        }
    }
    // Clean up: drop repeated points, flip Y (SVG points down), centre the drawing.
    float minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
    for (SvgLoop& l : raw) {
        SvgLoop c;
        c.closed = l.closed;
        for (Vector2 p : l.pts) {
            p.y = -p.y;
            if (!c.pts.empty() && std::hypot(p.x - c.pts.back().x, p.y - c.pts.back().y) < 1e-3f) continue;
            c.pts.push_back(p);
        }
        if (c.closed && c.pts.size() > 1 && std::hypot(c.pts[0].x - c.pts.back().x, c.pts[0].y - c.pts.back().y) < 1e-3f) c.pts.pop_back();
        // An open subpath that ends where it began is closed too.
        if (!c.closed && c.pts.size() >= 3 && std::hypot(c.pts[0].x - c.pts.back().x, c.pts[0].y - c.pts.back().y) < 1e-2f) {
            c.pts.pop_back();
            c.closed = true;
        }
        if (c.pts.size() < (c.closed ? 3u : 2u)) continue;
        for (Vector2 p : c.pts) {
            minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        }
        loops.push_back(c);
    }
    if (loops.empty()) { error = "No shapes found in this SVG (text must be converted to paths first)"; return false; }
    float ox = (minX + maxX) / 2, oy = (minY + maxY) / 2;
    for (SvgLoop& l : loops)
        for (Vector2& p : l.pts) { p.x -= ox; p.y -= oy; }
    return true;
}
