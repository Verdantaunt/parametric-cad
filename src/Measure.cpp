#include "Measure.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace {

struct V { double x = 0, y = 0, z = 0; };
V      from(Vector3 v) { return {v.x, v.y, v.z}; }
Vector3 to(V v) { return {(float)v.x, (float)v.y, (float)v.z}; }
V      operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V      operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V      operator*(V a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V      cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double len(V a) { return std::sqrt(dot(a, a)); }
V      unit(V a) { const double l = len(a); return l > 0 ? a * (1 / l) : V{0, 1, 0}; }

constexpr double kFar = 1e6;  // how far something endless goes, in mm

struct Near { double d = 1e300; V a, b; };  // the square of the distance
void take(Near& best, V a, V b) { if (const V v = b - a; dot(v, v) < best.d) best = {dot(v, v), a, b}; }

// The nearest points of two pieces of line. Either can be a single point.
void lineLine(Near& best, V p1, V q1, V p2, V q2) {
    const V d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const double a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    double s = 0, t = 0;
    if (a <= 1e-18 && e <= 1e-18) { take(best, p1, p2); return; }
    if (a <= 1e-18) t = std::clamp(f / e, 0.0, 1.0);
    else {
        const double c = dot(d1, r);
        if (e <= 1e-18) s = std::clamp(-c / a, 0.0, 1.0);
        else {
            const double b = dot(d1, d2), den = a * e - b * b;
            if (den > 1e-12 * a * e) s = std::clamp((b * f - c * e) / den, 0.0, 1.0);
            t = (b * s + f) / e;
            if (t < 0) { t = 0; s = std::clamp(-c / a, 0.0, 1.0); }
            else if (t > 1) { t = 1; s = std::clamp((b - c) / a, 0.0, 1.0); }
        }
    }
    take(best, p1 + d1 * s, p2 + d2 * t);
}

// A corner of a triangle, an edge piece or a point: all kept as three corners
struct Piece { V p[3]; int corners = 3; };

// Straight down on the inside of the triangle (its edges are looked at by lineLine), and through it
void onto(Near& best, V p, const Piece& t, bool turned) {
    const V n = cross(t.p[1] - t.p[0], t.p[2] - t.p[0]);
    const double nn = dot(n, n);
    if (nn < 1e-24) return;
    const V q = p - n * (dot(p - t.p[0], n) / nn);
    for (int i = 0; i < 3; i++) if (dot(cross(t.p[(i + 1) % 3] - t.p[i], q - t.p[i]), n) < 0) return;
    if (turned) take(best, q, p); else take(best, p, q);
}
void through(Near& best, V a, V b, const Piece& t) {
    const V n = cross(t.p[1] - t.p[0], t.p[2] - t.p[0]);
    const double da = dot(a - t.p[0], n), db = dot(b - t.p[0], n);
    if (da * db > 0 || da == db) return;
    const V q = a + (b - a) * (da / (da - db));
    for (int i = 0; i < 3; i++) if (dot(cross(t.p[(i + 1) % 3] - t.p[i], q - t.p[i]), n) < 0) return;
    take(best, q, q);
}

int sides(const Piece& p) { return p.corners == 3 ? 3 : 1; }

void pieces(Near& best, const Piece& a, const Piece& b) {
    auto end = [](const Piece& p, int i) { return p.p[(i + 1) % p.corners]; };
    for (int i = 0; i < sides(a); i++)
        for (int k = 0; k < sides(b); k++) lineLine(best, a.p[i], end(a, i), b.p[k], end(b, k));
    if (b.corners == 3) {
        for (int i = 0; i < a.corners; i++) onto(best, a.p[i], b, false);
        for (int i = 0; i < sides(a); i++) through(best, a.p[i], end(a, i), b);
    }
    if (a.corners == 3) {
        for (int i = 0; i < b.corners; i++) onto(best, b.p[i], a, true);
        for (int i = 0; i < sides(b); i++) through(best, b.p[i], end(b, i), a);
    }
}

struct Box {
    V lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    void add(V p) { lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)}; hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)}; }
};
double apart(const Box& a, const Box& b) {
    const double x = std::max({0.0, a.lo.x - b.hi.x, b.lo.x - a.hi.x}), y = std::max({0.0, a.lo.y - b.hi.y, b.lo.y - a.hi.y}), z = std::max({0.0, a.lo.z - b.hi.z, b.lo.z - a.hi.z});
    return x * x + y * y + z * z;
}

// Pieces in a tree of boxes: whole branches that are further away than what was found already are left out
class Tree {
public:
    explicit Tree(std::vector<Piece> list) : m_list(std::move(list)) { if (!m_list.empty()) split(0, (int)m_list.size()); }
    void nearest(Near& best, const Tree& o) const { if (!m_nodes.empty() && !o.m_nodes.empty()) walk(best, 0, o, 0); }

private:
    struct Node { Box box; int from, to, left = -1, right = -1; };
    int split(int from, int to) {
        const int at = (int)m_nodes.size();
        m_nodes.push_back({{}, from, to});
        Box box;
        for (int i = from; i < to; i++) for (int k = 0; k < m_list[i].corners; k++) box.add(m_list[i].p[k]);
        m_nodes[at].box = box;
        if (to - from <= 4) return at;
        const V size = box.hi - box.lo;
        double V::*axis = size.x > size.y && size.x > size.z ? &V::x : size.y > size.z ? &V::y : &V::z;
        const int mid = (from + to) / 2;
        auto middle = [&](const Piece& p) { double s = 0; for (int k = 0; k < p.corners; k++) s += p.p[k].*axis; return s / p.corners; };
        std::nth_element(m_list.begin() + from, m_list.begin() + mid, m_list.begin() + to, [&](const Piece& a, const Piece& b) { return middle(a) < middle(b); });
        const int l = split(from, mid), r = split(mid, to);
        m_nodes[at].left  = l;
        m_nodes[at].right = r;
        return at;
    }
    void walk(Near& best, int i, const Tree& o, int k) const {
        const Node &a = m_nodes[i], &b = o.m_nodes[k];
        if (best.d <= 0 || apart(a.box, b.box) >= best.d) return;
        if (a.left < 0 && b.left < 0) {
            for (int p = a.from; p < a.to; p++) for (int q = b.from; q < b.to; q++) pieces(best, m_list[p], o.m_list[q]);
            return;
        }
        const bool first = b.left < 0 || (a.left >= 0 && a.to - a.from > b.to - b.from);  // open the bigger one, the nearest half first
        std::pair<int, int> one = first ? std::make_pair(a.left, k) : std::make_pair(i, b.left), two = first ? std::make_pair(a.right, k) : std::make_pair(i, b.right);
        if (apart(m_nodes[two.first].box, o.m_nodes[two.second].box) < apart(m_nodes[one.first].box, o.m_nodes[one.second].box)) std::swap(one, two);
        walk(best, one.first, o, one.second);
        walk(best, two.first, o, two.second);
    }
    std::vector<Piece> m_list;
    std::vector<Node>  m_nodes;
};

std::vector<Piece> piecesOf(const MeasureThing& t) {
    std::vector<Piece> out;
    for (const auto& c : t.tris) out.push_back({{from(c[0]), from(c[1]), from(c[2])}, 3});
    if (out.empty()) for (const auto& [a, b] : t.lines) out.push_back({{from(a), from(b), {}}, 2});
    if (t.kind == MeasureThing::Axis) { const V d = unit(from(t.dir)) * kFar; out = {{{from(t.at) - d, from(t.at) + d, {}}, 2}}; }
    if (out.empty()) out.push_back({{from(t.at), {}, {}}, 1});
    return out;
}

// The nearest points of an endless plane and the pieces of something
Near toPlane(const std::vector<Piece>& list, V at, V n) {
    Near best;
    V low, high;
    double least = 1e300, most = -1e300;
    for (const Piece& p : list)
        for (int k = 0; k < p.corners; k++) {
            const double d = dot(p.p[k] - at, n);
            if (d < least) { least = d; low = p.p[k]; }
            if (d > most) { most = d; high = p.p[k]; }
        }
    if (least < 0 && most > 0) { const V q = low + (high - low) * (-least / (most - least)); take(best, q, q); return best; }  // it goes through
    const V p = least >= 0 ? low : high;
    take(best, p, p - n * dot(p - at, n));
    return best;
}

bool flat(const MeasureThing& t) { return t.kind == MeasureThing::Flat || t.kind == MeasureThing::Plane; }
bool straight(const MeasureThing& t) { return t.kind == MeasureThing::Line || t.kind == MeasureThing::Axis || t.kind == MeasureThing::Round; }
bool hasMiddle(const MeasureThing& t) { return t.kind == MeasureThing::Circle || t.kind == MeasureThing::Round; }

Near nearest(const MeasureThing& a, const MeasureThing& b) {
    if (b.kind == MeasureThing::Plane) {
        if (a.kind == MeasureThing::Plane) {
            Near best;
            const V n = unit(from(b.dir)), p = from(a.at);
            if (std::fabs(dot(unit(from(a.dir)), n)) > 1 - 1e-9) take(best, p, p - n * dot(p - from(b.at), n));
            else take(best, p, p);  // they cross somewhere
            return best;
        }
        return toPlane(piecesOf(a), from(b.at), unit(from(b.dir)));
    }
    if (a.kind == MeasureThing::Plane) { Near best = nearest(b, a); std::swap(best.a, best.b); return best; }
    Near best;
    Tree(piecesOf(a)).nearest(best, Tree(piecesOf(b)));
    return best;
}

double degrees(double c) { return std::acos(std::clamp(c, -1.0, 1.0)) * 180 / 3.14159265358979323846; }

}  // namespace

float angleAt(Vector3 corner, Vector3 a, Vector3 b) { return (float)degrees(dot(unit(from(a) - from(corner)), unit(from(b) - from(corner)))); }

MeasureResult measureBetween(const MeasureThing& a, const MeasureThing& b) {
    MeasureResult out;
    const Near near = nearest(a, b);
    out.distance = (float)std::sqrt(near.d);
    out.a = to(near.a);
    out.b = to(near.b);

    const V da = unit(from(a.dir)), db = unit(from(b.dir));
    if ((flat(a) || straight(a)) && (flat(b) || straight(b))) {
        out.hasAngle = true;
        double c = dot(da, db);
        if (flat(a) != flat(b)) out.angle = (float)(90 - degrees(std::fabs(c)));
        else if (a.kind == MeasureThing::Flat && b.kind == MeasureThing::Flat) out.angle = (float)(180 - degrees(c));  // the angle in the corner between them
        else {
            out.angle = (float)degrees(std::fabs(c));
            if (a.lines.size() == 1 && b.lines.size() == 1)  // two edges that meet: the angle in their corner
                for (const auto& [p, q] : {a.lines[0], std::make_pair(a.lines[0].second, a.lines[0].first)})
                    for (const auto& [r, s] : {b.lines[0], std::make_pair(b.lines[0].second, b.lines[0].first)})
                        if (len(from(p) - from(r)) < 1e-3) out.angle = angleAt(p, q, s);
        }
        if (out.angle > 179.995f || out.angle < 0.005f) out.angle = 0;
    }
    if (hasMiddle(a) || hasMiddle(b)) {
        auto middle = [](MeasureThing t) {
            if (t.kind == MeasureThing::Circle) t.kind = MeasureThing::Point;
            else if (t.kind == MeasureThing::Round) t.kind = MeasureThing::Axis;
            else return t;
            t.lines.clear();
            t.tris.clear();
            return t;
        };
        Near m = nearest(middle(a), middle(b));
        if (a.kind == MeasureThing::Round && b.kind == MeasureThing::Round && std::fabs(dot(da, db)) > 1 - 1e-9) {  // side by side: shown at the first one
            const V p = from(a.at), v = from(b.at) - p;
            m = {};
            take(m, p, p + v - da * dot(v, da));
        }
        out.hasCentre = true;
        out.centre = (float)std::sqrt(m.d);
        out.ca = to(m.a);
        out.cb = to(m.b);
    }
    for (const auto& [f, o] : {std::make_pair(&a, &b), std::make_pair(&b, &a)}) {
        if (f->kind != MeasureThing::Flat) continue;
        const double across = std::fabs(dot(from(o->at) - from(f->at), unit(from(f->dir)))), c = std::fabs(dot(da, db));
        if (!(o->kind == MeasureThing::Point || (o->kind == MeasureThing::Flat && c > 1 - 1e-7) || (o->kind == MeasureThing::Line && c < 1e-4))) continue;
        if (std::fabs(across - out.distance) < 1e-3) continue;
        out.hasPlane = true;
        out.plane = (float)across;
        break;
    }
    return out;
}
