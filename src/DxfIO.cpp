#include "DxfIO.h"
#include "Geometry.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {

using Group = std::pair<int, std::string>;

struct Entity {
    std::string        type;
    std::vector<Group> g;
    double num(int code, double def = 0) const {
        for (const Group& x : g)
            if (x.first == code) return std::atof(x.second.c_str());
        return def;
    }
    std::vector<double> all(int code) const {
        std::vector<double> out;
        for (const Group& x : g)
            if (x.first == code) out.push_back(std::atof(x.second.c_str()));
        return out;
    }
    bool mirrored() const { return num(230, 1) < 0; }  // drawn seen from below: flip x
};

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

Shape polyShape(const Polygon2& pts, const std::vector<float>& bulges, bool closed) {
    Shape s;
    s.type = ShapeType::Polyline;
    s.pts = pts;
    s.closed = closed;
    bool arcs = false;
    for (float b : bulges) arcs |= std::fabs(b) > 1e-6f;
    if (arcs) {
        s.bulges = bulges;
        s.bulges.resize(closed ? pts.size() : pts.size() - 1, 0.0f);
    }
    return s;
}

// A B-spline (or NURBS) curve as many points.
Polygon2 evalSpline(int degree, const std::vector<double>& knots, const std::vector<Vector2>& ctrl, std::vector<double> w) {
    Polygon2 out;
    size_t n = ctrl.size();
    if (n < 2 || degree < 1) return Polygon2(ctrl.begin(), ctrl.end());
    if (knots.size() != n + degree + 1) {  // no usable knots: treat the control points as the curve
        return Polygon2(ctrl.begin(), ctrl.end());
    }
    if (w.size() != n) w.assign(n, 1.0);
    double t0 = knots[degree], t1 = knots[n];
    int steps = (int)std::min<size_t>(2000, std::max<size_t>(16, n * 12));
    for (int i = 0; i <= steps; i++) {
        double t = t0 + (t1 - t0) * i / steps;
        size_t k = degree;
        while (k + 1 < n && t >= knots[k + 1]) k++;
        std::vector<double> X(degree + 1), Y(degree + 1), W(degree + 1);
        for (int j = 0; j <= degree; j++) {
            size_t c = k - degree + j;
            W[j] = w[c];
            X[j] = ctrl[c].x * w[c];
            Y[j] = ctrl[c].y * w[c];
        }
        for (int r = 1; r <= degree; r++)
            for (int j = degree; j >= r; j--) {
                size_t idx = k - degree + j;
                double den = knots[idx + degree + 1 - r] - knots[idx];
                double a = den > 1e-12 ? (t - knots[idx]) / den : 0;
                X[j] = (1 - a) * X[j - 1] + a * X[j];
                Y[j] = (1 - a) * Y[j - 1] + a * Y[j];
                W[j] = (1 - a) * W[j - 1] + a * W[j];
            }
        if (std::fabs(W[degree]) < 1e-12) continue;
        Vector2 p = {(float)(X[degree] / W[degree]), (float)(Y[degree] / W[degree])};
        if (out.empty() || Vector2Distance(out.back(), p) > 1e-5f) out.push_back(p);
    }
    return out;
}

Polygon2 reversedPts(const Polygon2& p) { return Polygon2(p.rbegin(), p.rend()); }

// Join open pieces whose ends meet into longer chains, closing loops.
void joinPieces(std::vector<Shape>& shapes) {
    std::vector<Shape> open, done;
    for (Shape& s : shapes) (s.type == ShapeType::Polyline && !s.closed && !s.spline ? open : done).push_back(s);
    const float tol = 0.01f;
    std::vector<char> used(open.size(), 0);
    auto bul = [](const Shape& s) { std::vector<float> b = s.bulges; b.resize(s.pts.size() - 1, 0.0f); return b; };
    auto rev = [&](const Shape& s, Polygon2& pts, std::vector<float>& b) {
        pts = reversedPts(s.pts);
        std::vector<float> o = bul(s);
        b.assign(o.rbegin(), o.rend());
        for (float& x : b) x = -x;
    };
    for (size_t i = 0; i < open.size(); i++) {
        if (used[i]) continue;
        used[i] = 1;
        Polygon2 pts = open[i].pts;
        std::vector<float> b = bul(open[i]);
        for (bool grew = true; grew;) {
            grew = false;
            if (Vector2Distance(pts.front(), pts.back()) < tol && pts.size() > 2) break;
            for (size_t j = 0; j < open.size(); j++) {
                if (used[j]) continue;
                const Shape& o = open[j];
                Polygon2 op;
                std::vector<float> ob;
                if (Vector2Distance(o.pts.front(), pts.back()) < tol) { op = o.pts; ob = bul(o); }
                else if (Vector2Distance(o.pts.back(), pts.back()) < tol) rev(o, op, ob);
                if (!op.empty()) {
                    pts.insert(pts.end(), op.begin() + 1, op.end());
                    b.insert(b.end(), ob.begin(), ob.end());
                    used[j] = grew = true;
                    break;
                }
                if (Vector2Distance(o.pts.back(), pts.front()) < tol) { op = o.pts; ob = bul(o); }
                else if (Vector2Distance(o.pts.front(), pts.front()) < tol) rev(o, op, ob);
                if (!op.empty()) {
                    Polygon2 np = op;
                    np.insert(np.end(), pts.begin() + 1, pts.end());
                    ob.insert(ob.end(), b.begin(), b.end());
                    pts = np;
                    b = ob;
                    used[j] = grew = true;
                    break;
                }
            }
        }
        bool closed = pts.size() > 2 && Vector2Distance(pts.front(), pts.back()) < tol;
        if (closed) pts.pop_back();  // the last segment now runs back to the first point
        Shape s = polyShape(pts, b, closed);
        s.construction = open[i].construction;
        done.push_back(s);
    }
    shapes = done;
}

}  // namespace

bool readDxf(const std::string& text, std::vector<Shape>& shapes, std::string& error) {
    std::istringstream in(text);
    std::vector<Group> groups;
    std::string codeLine, value;
    while (std::getline(in, codeLine) && std::getline(in, value)) {
        std::string c = trim(codeLine);
        if (c.empty() || (!std::isdigit((unsigned char)c[0]) && c[0] != '-')) { error = "This is not a text DXF file (binary DXF is not supported)"; return false; }
        groups.push_back({std::atoi(c.c_str()), trim(value)});
    }
    if (groups.empty()) { error = "The DXF file is empty"; return false; }
    // units, and the entities
    double unit = 1;
    std::vector<Entity> ents;
    std::string section;
    for (size_t i = 0; i < groups.size(); i++) {
        const Group& g = groups[i];
        if (g.first == 0 && g.second == "SECTION" && i + 1 < groups.size()) { section = groups[i + 1].second; i++; continue; }
        if (g.first == 0 && g.second == "ENDSEC") { section.clear(); continue; }
        if (section == "HEADER" && g.first == 9 && g.second == "$INSUNITS" && i + 1 < groups.size()) {
            int u = std::atoi(groups[i + 1].second.c_str());
            unit = u == 1 ? 25.4 : u == 2 ? 304.8 : u == 5 ? 10 : u == 6 ? 1000 : u == 8 ? 0.0254 : 1;
        }
        if (section != "ENTITIES") continue;
        if (g.first == 0) ents.push_back({g.second, {}});
        else if (!ents.empty()) ents.back().g.push_back(g);
    }
    auto P = [&](double x, double y, bool mir) { return Vector2{(float)((mir ? -x : x) * unit), (float)(y * unit)}; };
    int skipped = 0;
    for (size_t i = 0; i < ents.size(); i++) {
        const Entity& e = ents[i];
        bool mir = e.mirrored();
        if (e.type == "LINE") {
            Shape s = polyShape({P(e.num(10), e.num(20), false), P(e.num(11), e.num(21), false)}, {}, false);
            if (Vector2Distance(s.pts[0], s.pts[1]) > 1e-6f) shapes.push_back(s);
        } else if (e.type == "CIRCLE") {
            Shape s;
            s.type = ShapeType::Circle;
            s.pos = P(e.num(10), e.num(20), mir);
            s.diameter = (float)(2 * e.num(40) * unit);
            if (s.diameter > 1e-6f) shapes.push_back(s);
        } else if (e.type == "ARC") {
            double r = e.num(40), a0 = e.num(50), a1 = e.num(51);
            if (mir) { double t = a0; a0 = 180 - a1; a1 = 180 - t; }
            double sweep = std::fmod(a1 - a0 + 720.0, 360.0);
            if (sweep < 1e-9) sweep = 360;
            Vector2 c = P(e.num(10), e.num(20), mir);
            auto at = [&](double deg) { return Vector2{c.x + (float)(r * unit * std::cos(deg * DEG2RAD)), c.y + (float)(r * unit * std::sin(deg * DEG2RAD))}; };
            if (sweep > 359.999) {  // a full circle drawn as an arc
                Shape s;
                s.type = ShapeType::Circle; s.pos = c; s.diameter = (float)(2 * r * unit);
                shapes.push_back(s);
            } else {
                shapes.push_back(polyShape({at(a0), at(a0 + sweep)}, {(float)std::tan(sweep * DEG2RAD / 4)}, false));
            }
        } else if (e.type == "LWPOLYLINE") {
            Polygon2 pts;
            std::vector<float> b;
            for (const Group& x : e.g) {
                if (x.first == 10) { pts.push_back({(float)std::atof(x.second.c_str()), 0}); b.push_back(0); }
                else if (x.first == 20 && !pts.empty()) pts.back().y = (float)std::atof(x.second.c_str());
                else if (x.first == 42 && !b.empty()) b.back() = (float)std::atof(x.second.c_str());
            }
            for (Vector2& p : pts) p = P(p.x, p.y, mir);
            if (mir) for (float& x : b) x = -x;
            bool closed = ((int)e.num(70) & 1) != 0;
            if (pts.size() >= 2) {
                if (!closed && pts.size() > 2 && Vector2Distance(pts.front(), pts.back()) < 1e-6f) { pts.pop_back(); closed = true; }
                shapes.push_back(polyShape(pts, b, closed));
            }
        } else if (e.type == "POLYLINE") {
            bool closed = ((int)e.num(70) & 1) != 0;
            Polygon2 pts;
            std::vector<float> b;
            for (i++; i < ents.size() && ents[i].type == "VERTEX"; i++) {
                if ((int)ents[i].num(70) & 16) continue;  // spline frame points
                pts.push_back(P(ents[i].num(10), ents[i].num(20), mir));
                b.push_back((float)(mir ? -ents[i].num(42) : ents[i].num(42)));
            }
            if (i < ents.size() && ents[i].type != "SEQEND") i--;
            if (pts.size() >= 2) {
                if (!closed && pts.size() > 2 && Vector2Distance(pts.front(), pts.back()) < 1e-6f) { pts.pop_back(); closed = true; }
                shapes.push_back(polyShape(pts, b, closed));
            }
        } else if (e.type == "SPLINE") {
            std::vector<double> xs = e.all(10), ys = e.all(20), fx = e.all(11), fy = e.all(21);
            std::vector<Vector2> ctrl;
            for (size_t k = 0; k < std::min(xs.size(), ys.size()); k++) ctrl.push_back({(float)xs[k], (float)ys[k]});
            Polygon2 pts;
            if (ctrl.size() >= 2) pts = evalSpline((int)e.num(71, 3), e.all(40), ctrl, e.all(41));
            else
                for (size_t k = 0; k < std::min(fx.size(), fy.size()); k++) pts.push_back({(float)fx[k], (float)fy[k]});
            for (Vector2& p : pts) p = P(p.x, p.y, false);
            bool closed = ((int)e.num(70) & 1) != 0 || (pts.size() > 2 && Vector2Distance(pts.front(), pts.back()) < 1e-4f);
            if (closed && pts.size() > 2 && Vector2Distance(pts.front(), pts.back()) < 1e-4f) pts.pop_back();
            if (pts.size() >= 2) shapes.push_back(polyShape(pts, {}, closed));
        } else if (e.type == "ELLIPSE") {
            Vector2 c = {(float)e.num(10), (float)e.num(20)}, maj = {(float)e.num(11), (float)e.num(21)};
            double ratio = e.num(40, 1), t0 = e.num(41, 0), t1 = e.num(42, 2 * PI);
            Vector2 mn = {(float)(-maj.y * ratio), (float)(maj.x * ratio)};
            double span = t1 - t0;
            while (span <= 0) span += 2 * PI;
            bool full = span > 2 * PI - 1e-6;
            if (full) {  // a whole ellipse stays an ellipse (editable sizes)
                Vector2 pc = P(c.x, c.y, mir), pa = P(c.x + maj.x, c.y + maj.y, mir), pb = P(c.x + mn.x, c.y + mn.y, mir);
                Shape el;
                el.type = ShapeType::Ellipse;
                el.pos = pc;
                el.w = 2 * Vector2Distance(pc, pa);
                el.h = 2 * Vector2Distance(pc, pb);
                el.rotation = std::atan2(pa.y - pc.y, pa.x - pc.x) * RAD2DEG;
                if (el.w > 1e-6f && el.h > 1e-6f) { shapes.push_back(el); continue; }
            }
            int n = std::max(8, (int)std::ceil(span / (2 * PI) * 96));
            Polygon2 pts;
            for (int k = 0; k < (full ? n : n + 1); k++) {
                double t = t0 + span * k / n;
                Vector2 p = Vector2Add(c, Vector2Add(Vector2Scale(maj, (float)std::cos(t)), Vector2Scale(mn, (float)std::sin(t))));
                pts.push_back(P(p.x, p.y, mir));
            }
            shapes.push_back(polyShape(pts, {}, full));
        } else if (e.type != "SEQEND" && e.type != "VERTEX" && e.type != "POINT") {
            skipped++;
        }
    }
    joinPieces(shapes);
    if (shapes.empty()) {
        error = skipped ? "No lines, arcs or circles found in the DXF (blocks, text and hatches are not read)" : "No lines, arcs or circles found in the DXF";
        return false;
    }
    return true;
}

std::string writeDxf(const Feature& sketch) {
    std::ostringstream o;
    auto g = [&](int code, const std::string& v) { o << code << "\n" << v << "\n"; };
    auto num = [&](int code, double v) {
        char buf[48];
        std::snprintf(buf, sizeof buf, "%.6f", v);
        g(code, buf);
    };
    g(0, "SECTION"); g(2, "HEADER");
    g(9, "$ACADVER"); g(1, "AC1009");
    g(9, "$INSUNITS"); g(70, "4");
    g(0, "ENDSEC");
    g(0, "SECTION"); g(2, "ENTITIES");
    auto poly = [&](const Polygon2& pts, const std::vector<float>& bulges, bool closed) {
        if (pts.size() < 2) return;
        g(0, "POLYLINE"); g(8, "0"); g(66, "1");
        num(10, 0); num(20, 0); num(30, 0);
        g(70, closed ? "1" : "0");
        for (size_t k = 0; k < pts.size(); k++) {
            g(0, "VERTEX"); g(8, "0");
            num(10, pts[k].x); num(20, pts[k].y); num(30, 0);
            if (k < bulges.size() && std::fabs(bulges[k]) > 1e-7f) num(42, bulges[k]);
        }
        g(0, "SEQEND"); g(8, "0");
    };
    for (const Shape& s : sketch.shapes) {
        if (s.construction) continue;
        bool closed = shapeClosed(s);
        if (s.type == ShapeType::Circle) {
            g(0, "CIRCLE"); g(8, "0");
            num(10, s.pos.x); num(20, s.pos.y); num(30, 0); num(40, s.diameter / 2);
        } else if (s.type == ShapeType::Polyline && !s.spline && !(closed && s.radius > 0)) {
            if (s.pts.size() == 2 && !closed && (s.bulges.empty() || std::fabs(s.bulges[0]) < 1e-7f)) {
                g(0, "LINE"); g(8, "0");
                num(10, s.pts[0].x); num(20, s.pts[0].y); num(30, 0);
                num(11, s.pts[1].x); num(21, s.pts[1].y); num(31, 0);
            } else {
                poly(s.pts, s.bulges, closed);
            }
        } else if (isMultiLoop(s)) {
            for (const Polygon2& l : shapeLoops(s, sketch.shapes)) poly(l, {}, true);
        } else {
            poly(shapeOutline(s), {}, closed);
        }
    }
    g(0, "ENDSEC");
    g(0, "EOF");
    return o.str();
}
