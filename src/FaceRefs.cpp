#include "FaceRefs.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>

using manifold::Manifold;
using manifold::mat3;
using manifold::mat3x4;
using manifold::MeshGL;
using manifold::vec3;

namespace refs {

static constexpr float kNear = 1e-3f;   // mm: the same place
static constexpr float kTurn = 0.82f;   // cos 35 degrees: an edge that bends less carries on smoothly (as App::edgePick)
static constexpr float kFar  = 0.35f;   // how far off a loosely named face may be (share of its feature's size)

static vec3    toV(Vector3 v) { return {v.x, v.y, v.z}; }
static Vector3 toR(vec3 v) { return {(float)v.x, (float)v.y, (float)v.z}; }
static mat3x4  identity() { return mat3x4({1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}); }
static vec3    place(const mat3x4& m, vec3 p) { return m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3]; }
static vec3    turn(const mat3x4& m, vec3 d) {
    vec3 r = m[0] * d.x + m[1] * d.y + m[2] * d.z;
    double l = linalg::length(r);
    return l > 1e-12 ? r / l : r;
}

mat3x4 inverse(const mat3x4& m) {
    mat3 r = linalg::inverse(mat3(m[0], m[1], m[2]));
    vec3 t = -(r[0] * m[3].x + r[1] * m[3].y + r[2] * m[3].z);
    return mat3x4(r[0], r[1], r[2], t);
}

mat3x4 compose(const mat3x4& a, const mat3x4& b) {
    auto dir = [&](vec3 d) { return a[0] * d.x + a[1] * d.y + a[2] * d.z; };
    return mat3x4(dir(b[0]), dir(b[1]), dir(b[2]), place(a, b[3]));
}

static mat3x4 runPose(const MeshGL& mesh, size_t run) {
    if (mesh.runTransform.size() < 12 * (run + 1)) return identity();
    const float* t = &mesh.runTransform[12 * run];
    return mat3x4({t[0], t[1], t[2]}, {t[3], t[4], t[5]}, {t[6], t[7], t[8]}, {t[9], t[10], t[11]});
}

mat3x4 poseOf(const Manifold& m) { return runPose(m.GetMeshGL(), 0); }

static double difference(const mat3x4& a, const mat3x4& b) {
    double d = linalg::length(a[3] - b[3]);
    for (int k = 0; k < 3; k++) d += 100 * linalg::length(a[k] - b[k]);
    return d;
}

// ---------------------------------------------------------------------------
// Keeping track of who made what
// ---------------------------------------------------------------------------
Tracker::Tracker(const Document& doc) : m_doc(doc) {}

void Tracker::add(int body, int feature, const Manifold& solid, const std::vector<Stand>& stands) {
    m_surfaces.erase(body);
    if (solid.IsEmpty()) return;
    MeshGL mesh = solid.GetMeshGL();
    manifold::Box box = solid.BoundingBox();
    std::vector<Piece>& list = m_bodies[body];
    for (size_t k = 0; k < mesh.runOriginalID.size(); k++) {
        Piece p;
        p.mark = mesh.runOriginalID[k];
        p.pose = runPose(mesh, k);
        bool known = false;
        for (const Piece& o : list) known = known || (o.mark == p.mark && difference(o.pose, p.pose) < 1e-3);
        if (known) continue;  // a mirror or pattern of the whole part also holds the part itself
        p.feature = p.source = feature;
        p.back = p.toSource = identity();
        p.lo = box.min;
        p.hi = box.max;
        p.stands = stands;
        auto first = m_first.find(p.mark);
        if (first == m_first.end()) {
            m_first[p.mark] = {p.pose, feature};
        } else if (first->second.feature != feature) {
            p.source   = first->second.feature;
            p.toSource = compose(first->second.pose, inverse(p.pose));
        }
        list.push_back(p);
    }
}

void Tracker::move(int body, const mat3x4& m) {
    m_surfaces.erase(body);
    auto it = m_bodies.find(body);
    if (it == m_bodies.end()) return;
    mat3x4 undo = inverse(m);
    for (Piece& p : it->second) {
        p.pose = compose(m, p.pose);
        p.back = compose(p.back, undo);
    }
}

bool Tracker::poseOf(int body, int feature, mat3x4& out) const {
    auto it = m_bodies.find(body);
    if (it == m_bodies.end()) return false;
    for (const Piece& p : it->second)
        if (p.feature == feature) { out = inverse(p.back); return true; }
    return false;
}

void Tracker::copyTo(int from, int to, const mat3x4& m) {
    if (from == to) return;
    m_surfaces.erase(to);
    std::vector<Piece> pieces = m_bodies[from];
    mat3x4 undo = inverse(m);
    for (Piece& p : pieces) {
        p.pose = compose(m, p.pose);
        p.back = compose(p.back, undo);
        m_bodies[to].push_back(p);
    }
}

void Tracker::slice(int from, int to, const Manifold& half) {
    m_surfaces.erase(to);
    std::vector<Piece> list = m_bodies[from];
    const manifold::Box box = half.BoundingBox();
    const MeshGL mesh = half.GetMeshGL();
    for (size_t k = 0; k < mesh.runOriginalID.size(); k++) {
        bool known = false;
        for (const Piece& o : list) known = known || o.mark == mesh.runOriginalID[k];
        if (known) continue;
        Piece p;
        p.mark = mesh.runOriginalID[k];
        p.pose = runPose(mesh, k);
        p.feature = p.source = kCutFace;
        p.back = p.toSource = identity();
        p.lo = box.min;
        p.hi = box.max;
        list.push_back(p);
    }
    m_bodies[to] = std::move(list);
}

void Tracker::drop(int body) {
    m_surfaces.erase(body);
    m_bodies.erase(body);
}

const Piece* Tracker::piece(int body, uint32_t mark, const mat3x4& pose) const {
    auto it = m_bodies.find(body);
    if (it == m_bodies.end()) return nullptr;
    const Piece* best = nullptr;
    double bestD = 0;
    for (const Piece& p : it->second) {
        if (p.mark != mark) continue;
        double d = difference(p.pose, pose);
        if (!best || d < bestD) { best = &p; bestD = d; }
    }
    return best;
}

const Piece* Tracker::pieceOf(int body, const FaceName& name) const {
    auto it = m_bodies.find(body);
    if (it != m_bodies.end())
        for (const Piece& p : it->second)
            if (p.feature == name.feature && p.source == name.source) return &p;
    return nullptr;
}

std::vector<int> Tracker::owners(int body, const MeshGL& mesh) const {
    std::vector<int> out(mesh.triVerts.size() / 3, -1);
    for (size_t k = 0; k < mesh.runOriginalID.size() && k + 1 < mesh.runIndex.size(); k++)
        if (const Piece* p = piece(body, mesh.runOriginalID[k], runPose(mesh, k)))
            for (size_t t = mesh.runIndex[k] / 3; t < mesh.runIndex[k + 1] / 3; t++) out[t] = p->feature;
    return out;
}

std::vector<int> Tracker::splits(int body, const MeshGL& mesh) const {
    std::vector<int> out;
    auto it = m_bodies.find(body);
    if (it == m_bodies.end() || std::none_of(it->second.begin(), it->second.end(), [&](const Piece& p) { return splitter(p); })) return out;
    out.assign(mesh.triVerts.size() / 3, 0);
    for (size_t k = 0; k < mesh.runOriginalID.size() && k + 1 < mesh.runIndex.size(); k++)
        if (const Piece* p = piece(body, mesh.runOriginalID[k], runPose(mesh, k)); p && splitter(*p))
            for (size_t t = mesh.runIndex[k] / 3; t < mesh.runIndex[k + 1] / 3; t++) out[t] = 1 + (int)(p - it->second.data());
    return out;
}

bool Tracker::splitter(const Piece& p) const {
    const Feature* f = p.source == kCutFace ? nullptr : m_doc.find(p.source);
    return f && f->type == FeatureType::SplitFace;
}

// ---------------------------------------------------------------------------
// Which part of its feature a face is
// ---------------------------------------------------------------------------
// The sketch line a wall stands on. `p` is a point of the wall in the sketch, `n` the way it faces there.
//   s3.1/4o   line 1 of the 4 lines of shape 3, facing its right-hand side (i: the left-hand side)
//   s3.r2/4   the rounded corner at point 2
//   s3        a curve (circle, ellipse, spline...): the whole outline is one face
// The lines that a sketch's shapes are made of, each with the name of the side that comes out of it. Kept while the model is
// built: a sketch doesn't change any more once something is made from it.
struct Outline {
    enum Kind { Curve, Line, Corner };
    struct Run {
        Kind    kind;
        int     shape, k;       // which line or corner of which shape
        int     count;          // of so many
        Vector2 a, b, dir;
        float   need;           // Line: how well a side has to face it
    };
    std::vector<Run> runs;
    explicit Outline(const Feature& sketch);
};

Outline::Outline(const Feature& sketch) {
    for (const Shape& s : sketch.shapes) {
        if (s.construction || s.type == ShapeType::Text) continue;
        bool lines = s.type == ShapeType::Rect || (s.type == ShapeType::Polyline && !s.spline && s.pts.size() <= 300);
        if (!lines) {
            for (const Polygon2& loop : shapeLoops(s, sketch.shapes)) {
                size_t segs = shapeClosed(s) ? loop.size() : loop.size() - (loop.empty() ? 0 : 1);
                for (size_t k = 0; k < segs; k++) runs.push_back({Curve, s.id, 0, 0, loop[k], loop[(k + 1) % loop.size()], {0, 0}, 0});
            }
            continue;
        }
        Polygon2 pts = s.pts;
        if (s.type == ShapeType::Rect) {
            float x0 = std::min(s.pos.x, s.pos.x + s.w), x1 = std::max(s.pos.x, s.pos.x + s.w);
            float y0 = std::min(s.pos.y, s.pos.y + s.h), y1 = std::max(s.pos.y, s.pos.y + s.h);
            pts = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
        }
        bool closed = shapeClosed(s);
        int count = (int)(closed ? pts.size() : pts.size() - (pts.empty() ? 0 : 1));
        for (int k = 0; k < count; k++) {
            Vector2 a = pts[k], b = pts[(k + 1) % pts.size()];
            float bulge = s.type == ShapeType::Polyline && k < (int)s.bulges.size() ? s.bulges[k] : 0;
            Polygon2 run = {a};
            if (bulge != 0) for (Vector2 q : arcPoints(a, b, bulge)) run.push_back(q);
            else run.push_back(b);
            for (size_t j = 0; j + 1 < run.size(); j++)
                runs.push_back({Line, s.id, k, count, run[j], run[j + 1], Vector2Normalize(Vector2Subtract(run[j + 1], run[j])), bulge != 0 ? 0.95f : 0.995f});
        }
        // walls that turn between two lines: a rounded corner, or the end of a thin wall
        for (size_t k = 0; k < pts.size(); k++) runs.push_back({Corner, s.id, (int)k, count, pts[k], pts[k], {0, 0}, 0});
    }
}

std::string Tracker::sideRole(const Feature& sketch, int shapeId, Vector2 p, Vector2 n, float within) const {
    std::shared_ptr<const Outline> kept;
    {
        std::lock_guard<std::mutex> hold(m_outlinesLock);
        std::shared_ptr<const Outline>& there = m_outlines[sketch.id];
        if (!there) there = std::make_shared<const Outline>(sketch);
        kept = there;
    }
    const Outline::Run* best = nullptr;
    float bestD = 1e30f;
    for (const Outline::Run& r : kept->runs) {
        if (r.kind == Outline::Line && std::fabs(n.x * r.dir.y - n.y * r.dir.x) < r.need) continue;
        const Vector2 ab = Vector2Subtract(r.b, r.a);
        const float t = Clamp(Vector2DotProduct(Vector2Subtract(p, r.a), ab) / std::max(Vector2DotProduct(ab, ab), 1e-12f), 0, 1);
        float d = Vector2Distance(p, Vector2Add(r.a, Vector2Scale(ab, t)));
        if (r.kind == Outline::Corner) d += 0.02f;
        if (r.shape != shapeId) d += 1e-3f;  // two shapes in one place: the feature's own
        if (d < bestD) { bestD = d; best = &r; }
    }
    if (!best || bestD > within) return "";
    const std::string id = "s" + std::to_string(best->shape), of = std::to_string(best->k) + "/" + std::to_string(best->count);
    if (best->kind == Outline::Curve) return id;
    if (best->kind == Outline::Corner) return id + ".r" + of;
    return id + "." + of + (n.x * best->dir.y - n.y * best->dir.x > 0 ? "o" : "i");  // 1 = faces the line's right-hand side
}

std::string Tracker::role(const Piece& piece, vec3 at, vec3 normal) const {
    const Feature* f = m_doc.find(piece.source);
    if (!f) return "";
    const Feature* sk = m_doc.find(f->sketchId);
    if (!sk || sk->type != FeatureType::Sketch) return "";
    vec3 p = place(piece.toSource, place(piece.back, at));
    vec3 n = turn(piece.toSource, turn(piece.back, normal));
    const SketchPlane& pl = sk->plane;
    vec3 d = p - toV(pl.origin);
    double x = linalg::dot(d, toV(pl.u)), y = linalg::dot(d, toV(pl.v)), z = linalg::dot(d, toV(pl.n));
    double nx = linalg::dot(n, toV(pl.u)), ny = linalg::dot(n, toV(pl.v)), nz = linalg::dot(n, toV(pl.n));

    if (f->type == FeatureType::Hole) return nz > 0.999 ? "c+" : nz < -0.999 ? "c-" : "";
    if (f->type == FeatureType::Extrude) {
        if (f->wrapRadius > 1e-3f) return "";
        double far = f->spanSet ? f->spanEnd : f->distance, start = f->spanSet ? f->spanStart : f->symmetric ? -f->distance : 0;
        if (std::fabs(nz) > 0.9999) {  // an end: the far one, the one at the sketch, or a floor inside a shell
            if (std::fabs(z - far) < 1e-2) return "cEnd";
            if (std::fabs(z - start) < 1e-2) return "cStart";
            return nz > 0 ? "c+" : "c-";
        }
        if (f->twist != 0) return "";
        double len = std::sqrt(nx * nx + ny * ny);
        if (len < 1e-6) return "";
        // rounded or bevelled ends belong to the end, not to a side
        double lean = std::fabs(f->taper) > 0.01f || f->endScale != 100 ? 0.95 : 0.02;
        if (std::fabs(nz) > lean) return std::fabs(z - far) < std::fabs(z - start) ? "eEnd" : "eStart";
        if (f->endScale != 100) return "";
        return sideRole(*sk, f->shapeId, {(float)x, (float)y}, {(float)(nx / len), (float)(ny / len)});
    }
    if (f->type == FeatureType::SheetMetal && !f->contour) {  // the plate itself has names; its flanges are found by where they are
        const double lo = f->holeFlip ? -f->sheetThickness : 0, hi = lo + f->sheetThickness;
        if (nz > 0.9999 && std::fabs(z - hi) < 1e-2) return "cEnd";
        if (nz < -0.9999 && std::fabs(z - lo) < 1e-2) return "cStart";
        const double len = std::sqrt(nx * nx + ny * ny);
        if (len < 1e-6 || std::fabs(nz) > 0.02 || z < lo - 1e-2 || z > hi + 1e-2) return "";
        return sideRole(*sk, f->shapeId, {(float)x, (float)y}, {(float)(nx / len), (float)(ny / len)}, 0.05f);
    }
    if (f->type == FeatureType::Revolve) {
        Vector2 o = {0, 0}, dir = f->axis == 0 ? Vector2{1, 0} : Vector2{0, 1};
        if (f->axis == 2) {
            const Shape* line = nullptr;
            for (const Shape& s : sk->shapes)
                if (s.id == f->shapeId2 && s.pts.size() >= 2) line = &s;
            if (!line) return "";
            o = line->pts[0];
            dir = Vector2Normalize(Vector2Subtract(line->pts[1], line->pts[0]));
        } else if (f->axis == 3) {  // a construction axis
            o = sk->plane.to2D(f->con.origin);
            dir = Vector2Normalize({Vector3DotProduct(f->con.n, sk->plane.u), Vector3DotProduct(f->con.n, sk->plane.v)});
        }
        Vector2 perp = {dir.y, -dir.x};
        double along = (x - o.x) * dir.x + (y - o.y) * dir.y, across = (x - o.x) * perp.x + (y - o.y) * perp.y;
        double r = std::sqrt(across * across + z * z);
        if (r < 1e-6) return "";
        double nAlong = nx * dir.x + ny * dir.y, nAcross = nx * perp.x + ny * perp.y;
        double nOut = (nAcross * across + nz * z) / r;
        double nRound = (nz * across - nAcross * z) / r;
        if (std::fabs(nRound) > 0.9) return std::fabs(z) < 1e-2 ? "cStart" : "cEnd";  // the flat ends of a part turn
        double len = std::sqrt(nAlong * nAlong + nOut * nOut);
        if (len < 1e-6) return "";
        // the shape may be on either side of the axis: the side where a shape is near wins
        auto spot = [&](double side) { return Vector2{(float)(o.x + dir.x * along + perp.x * r * side), (float)(o.y + dir.y * along + perp.y * r * side)}; };
        Polygon2 outer;
        std::vector<Polygon2> holes;
        double side = 1;
        if (featureRegion(*sk, *f, outer, holes)) {
            double sum = 0;
            for (Vector2 q : outer) sum += (q.x - o.x) * perp.x + (q.y - o.y) * perp.y;
            side = sum < 0 ? -1 : 1;
        }
        Vector2 n2 = {(float)((dir.x * nAlong + perp.x * nOut * side) / len), (float)((dir.y * nAlong + perp.y * nOut * side) / len)};
        return sideRole(*sk, f->shapeId, spot(side), n2);
    }
    return "";
}

bool precise(const FaceName& n) {
    return n.feature == kCutFace || n.role.rfind("cEnd", 0) == 0 || n.role.rfind("cStart", 0) == 0 || n.role.find('.') != std::string::npos;
}

// A face of a sheet without a name of its own: one of a flange, or any of them in a file from v1.28 and before. Only where it
// is can tell, so it may be one that has a name now.
static bool unnamed(const Document& doc, const FaceName& n) {
    if (!n.role.empty()) return false;
    const Feature* f = doc.find(n.source);
    return f && f->type == FeatureType::SheetMetal;
}

// Same feature, and both on the same shape of its sketch (or the same kind of end): what is left of a name when lines were
// added to or taken from the shape, so that its lines are numbered anew.
static bool akin(const Document& doc, const FaceName& a, const FaceName& b) {
    if (a.feature != b.feature || a.source != b.source) return false;
    if (a.role == b.role) return true;
    if (unnamed(doc, a) || unnamed(doc, b)) return true;
    if (a.role.empty() || b.role.empty() || a.role[0] != 's' || b.role[0] != 's') return false;
    std::string sa = a.role.substr(0, a.role.find('.')), sb = b.role.substr(0, b.role.find('.'));
    if (sa != sb) return false;
    // the same number of lines: the numbers still hold, so a different one is a different line
    auto count = [](const std::string& r) {
        size_t k = r.find('/');
        return k == std::string::npos ? -1 : std::atoi(r.c_str() + k + 1);
    };
    return count(a.role) != count(b.role);
}

std::string Tracker::reason(const EdgeRef& pick) const {
    for (const auto& [n1, n2] : pick.names)
        for (const FaceName* n : {&n1, &n2})
            for (int id : {n->feature, n->source}) {
                if (id < 0 || id == kCutFace) continue;
                const Feature* f = m_doc.find(id);
                if (!f) return "the feature that made it was deleted";
                if (f->suppressed) return f->name + " is switched off";
            }
    for (const auto& [n1, n2] : pick.names) {
        int late = m_doc.indexOf(n1.feature) >= m_doc.indexOf(n2.feature) ? n1.feature : n2.feature;
        if (const Feature* f = m_doc.find(late)) return f->name + " no longer makes it";
    }
    return "the part has changed there";
}

constexpr float kSliver = 0.004f;  // narrower than this (mm): left over from a cut, not a face

std::vector<EdgeUse> edgeUses(const std::vector<uint32_t>& triVerts, size_t corners) {
    // sorted by the lowest corner by counting, then the few at each corner among themselves
    std::vector<uint32_t> from(corners + 1, 0);
    for (size_t i = 0; i < triVerts.size(); i++) from[std::min(triVerts[i], triVerts[i % 3 == 2 ? i - 2 : i + 1]) + 1]++;
    for (size_t v = 0; v < corners; v++) from[v + 1] += from[v];
    std::vector<EdgeUse> out(triVerts.size());
    std::vector<uint32_t> at(from.begin(), from.end() - 1);
    for (size_t i = 0; i < triVerts.size(); i++) {
        const uint32_t a = triVerts[i], b = triVerts[i % 3 == 2 ? i - 2 : i + 1];
        out[at[std::min(a, b)]++] = {std::min(a, b), std::max(a, b), (uint32_t)i};
    }
    for (size_t v = 0; v < corners; v++)
        std::sort(out.begin() + from[v], out.begin() + from[v + 1], [](const EdgeUse& a, const EdgeUse& b) { return a.high != b.high ? a.high < b.high : a.side < b.side; });
    return out;
}

std::vector<std::array<int, 3>> besides(const std::vector<EdgeUse>& uses, size_t triangles) {
    std::vector<std::array<int, 3>> out(triangles, {-1, -1, -1});
    for (size_t at = 0, end; at < uses.size(); at = end) {
        for (end = at + 1; end < uses.size() && uses[end].low == uses[at].low && uses[end].high == uses[at].high; end++) {}
        for (size_t k = at; k < end; k++)
            for (size_t o = at; o < end; o++)
                if (uses[o].side / 3 != uses[k].side / 3) out[uses[k].side / 3][uses[k].side % 3] = (int)(uses[o].side / 3);
    }
    return out;
}

std::vector<int> speakers(const std::vector<std::array<int, 3>>& beside, const std::vector<Vector3>& normals, const std::vector<float>& areas,
                          const std::function<Vector3(int, int)>& corner) {
    std::vector<int> speaks(areas.size()), slivers;
    for (size_t t = 0; t < areas.size(); t++) {
        // A long one can have some area and still be too narrow to have a direction of its own.
        float longest = 0;
        for (int c = 0; c < 3; c++) longest = std::max(longest, Vector3Distance(corner((int)t, c), corner((int)t, (c + 1) % 3)));
        speaks[t] = areas[t] < 1e-3f || 2 * areas[t] < kSliver * longest ? -1 : (int)t;
        if (speaks[t] < 0) slivers.push_back((int)t);
    }
    // Long sides first: a needle that lies in one face can end at another one, and still lie in line with that.
    for (bool more = !slivers.empty(), ends = false; more || !ends;) {
        if (!more) ends = true;
        more = false;
        std::vector<std::pair<int, int>> next;
        for (int t : slivers) {
            if (speaks[t] >= 0) continue;
            float side[3], longest = 0;
            for (int c = 0; c < 3; c++) longest = std::max(longest, side[c] = Vector3Distance(corner(t, c), corner(t, (c + 1) % 3)));
            int best = -1;
            for (int k = 0; k < 3; k++) {
                const int o = beside[t][k], s = o < 0 ? -1 : speaks[o];
                if (s < 0 || (best >= 0 && areas[s] <= areas[best]) || (!ends && side[k] < 0.5f * longest)) continue;
                bool flat = true;
                for (int c = 0; c < 3; c++) flat = flat && std::fabs(Vector3DotProduct(normals[s], Vector3Subtract(corner(t, c), corner(s, 0)))) < kSliver;
                if (flat) best = s;
            }
            if (best >= 0) next.push_back({t, best});
        }
        for (auto [t, s] : next) { speaks[t] = s; more = true; }
        if (more) ends = false;
    }
    return speaks;
}

// ---------------------------------------------------------------------------
// The faces and sharp edges of one body
// ---------------------------------------------------------------------------
class Surface {
public:
    struct Tri {
        Vector3 v[3];
        Vector3 n{0, 0, 0};
        float   area = 0;
        const Piece* piece = nullptr;
        int     face = -1;
    };
    struct Known {
        FaceName     name;
        const Piece* base = nullptr;  // the piece that the name is from: positions are measured on it
    };
    struct Face {
        Vector3 n{0, 0, 0}, centre{0, 0, 0};
        float   offset = 0, area = 0;
        std::vector<int> tris;
        std::map<const Piece*, FaceName> names;  // filled in when asked for
        std::map<const Piece*, Known> known;     // the same
        std::map<const Piece*, float> shares;    // how much of its area each feature made, filled in when asked for
        float bend = -1;                         // the most it turns gently at any of its sides, filled in when asked for
    };
    struct Seg {
        int     va = 0, vb = 0;
        Vector3 a{}, b{}, n1{}, n2{};
        bool    concave = false;
        int     t1 = 0, t2 = 0;
    };
    // An edge piece as remembered: names, and position and normals relative to the feature that made it.
    struct Named {
        FaceName f1, f2;
        Vector3  a{}, b{}, n1{}, n2{};
    };

    const Tracker&    tracker;
    std::vector<Tri>  tris;
    std::vector<Face> faces;
    std::vector<Seg>  segs;
    std::vector<std::array<int, 3>> beside;  // the triangle across each side

    Surface(const Tracker& t, int body, const Manifold& solid) : tracker(t), m_body(body) {
        MeshGL mesh = solid.GetMeshGL();
        size_t n = mesh.triVerts.size() / 3;
        tris.resize(n);
        auto vert = [&](uint32_t i) {
            const float* p = &mesh.vertProperties[i * mesh.numProp];
            return Vector3{p[0], p[1], p[2]};
        };
        for (size_t k = 0; k < mesh.runOriginalID.size() && k + 1 < mesh.runIndex.size(); k++) {
            const Piece* p = t.piece(body, mesh.runOriginalID[k], runPose(mesh, k));
            for (size_t i = mesh.runIndex[k] / 3; i < mesh.runIndex[k + 1] / 3; i++) tris[i].piece = p;
        }
        for (size_t i = 0; i < n; i++) {
            Tri& tr = tris[i];
            for (int k = 0; k < 3; k++) tr.v[k] = vert(mesh.triVerts[3 * i + k]);
            // exactly along an axis when it is as good as that: a sketch on a face that is a hair off leaves a film over its holes
            vec3 c = linalg::cross(toV(tr.v[1]) - toV(tr.v[0]), toV(tr.v[2]) - toV(tr.v[0]));
            const double l = linalg::length(c);
            tr.area = (float)(l / 2);
            if (l > 0) {
                c /= l;
                for (int k = 0; k < 3; k++)
                    if (std::fabs(c[k]) > 1 - 1e-11) { const double way = c[k] < 0 ? -1 : 1; c = vec3(0, 0, 0); c[k] = way; }
                tr.n = toR(c);
            }
        }
        beside = besides(edgeUses(mesh.triVerts, mesh.vertProperties.size() / mesh.numProp), n);
        std::set<const Piece*> own;  // what Split face made: a face of its own in the middle of another one
        for (const Tri& t : tris) if (t.piece && !own.count(t.piece) && tracker.splitter(*t.piece)) own.insert(t.piece);
        auto apart = [&](int a, int b) { return !own.empty() && tris[a].piece != tris[b].piece && (own.count(tris[a].piece) || own.count(tris[b].piece)); };
        // flat faces: triangles side by side in one plane, starting from the big ones (slivers have no real normal)
        std::vector<int> order(n);
        for (size_t i = 0; i < n; i++) order[i] = (int)i;
        std::sort(order.begin(), order.end(), [&](int a, int b) { return tris[a].area != tris[b].area ? tris[a].area > tris[b].area : a < b; });
        for (int s : order) {
            if (tris[s].face >= 0 || tris[s].area < 1e-9f) continue;
            int id = (int)faces.size();
            faces.push_back({});
            Face& f = faces.back();
            f.n = tris[s].n;
            f.offset = Vector3DotProduct(tris[s].v[0], f.n);
            tris[s].face = id;
            std::vector<int> todo = {s};
            while (!todo.empty()) {
                int t0 = todo.back();
                todo.pop_back();
                f.tris.push_back(t0);
                for (int k = 0; k < 3; k++) {
                    const int o = beside[t0][k];
                    if (o < 0 || tris[o].face >= 0 || apart(t0, o)) continue;
                    if (tris[o].area > 1e-3f && Vector3DotProduct(tris[o].n, f.n) < 0.9999f) continue;
                    bool flat = true;
                    for (const Vector3& v : tris[o].v) flat = flat && std::fabs(Vector3DotProduct(v, f.n) - f.offset) < kNear;
                    if (!flat) continue;
                    tris[o].face = id;
                    todo.push_back(o);
                }
            }
            Vector3 sum{0, 0, 0};
            for (int t0 : f.tris) {
                f.area += tris[t0].area;
                sum = Vector3Add(sum, Vector3Scale(Vector3Add(Vector3Add(tris[t0].v[0], tris[t0].v[1]), tris[t0].v[2]), tris[t0].area / 3));
            }
            f.centre = Vector3Scale(sum, 1 / f.area);
        }
        // sharp edges, by the same rule as the ones drawn and picked (finish() in Modeler.cpp)
        std::vector<Vector3> normals(n);
        std::vector<float> areas(n);
        for (size_t i = 0; i < n; i++) { normals[i] = tris[i].n; areas[i] = tris[i].area; }
        const std::vector<int> speaks = speakers(beside, normals, areas, [&](int t, int k) { return tris[t].v[k]; });
        for (size_t i = 0; i < n; i++)
            for (int k = 0; k < 3; k++) {
                uint32_t va = mesh.triVerts[3 * i + k], vb = mesh.triVerts[3 * i + (k + 1) % 3];
                const int x = (int)i, y = beside[i][k];
                if (y < x) continue;  // (each edge once)
                const int sx = speaks[x], sy = speaks[y];
                if (sx < 0 || sy < 0 || Vector3DotProduct(tris[sx].n, tris[sy].n) >= 0.9f) continue;
                Seg s;
                s.va = (int)va; s.vb = (int)vb;
                s.a = tris[i].v[k]; s.b = tris[i].v[(k + 1) % 3];
                s.n1 = tris[sx].n; s.n2 = tris[sy].n;
                s.t1 = sx; s.t2 = sy;
                // Triangle x has its corners the same way round as seen from outside, so the edge itself says which way it folds.
                // (Comparing with where the other face lies goes wrong when that is a ring, or a sliver is in between.)
                s.concave = Vector3DotProduct(Vector3CrossProduct(s.n1, s.n2), Vector3Subtract(s.b, s.a)) < 0;
                segs.push_back(s);
            }
        for (size_t k = 0; k < segs.size(); k++) { m_at[segs[k].va].push_back((int)k); m_at[segs[k].vb].push_back((int)k); }
    }

    const FaceName& nameOf(int tri) {
        static const FaceName none;
        const Tri& t = tris[tri];
        if (t.face < 0 || !t.piece) return none;
        Face& f = faces[t.face];
        auto it = f.names.find(t.piece);
        if (it != f.names.end()) return it->second;
        int big = tri;  // the biggest triangle this feature has in the face says it best
        for (int o : f.tris)
            if (tris[o].piece == t.piece && tris[o].area > tris[big].area) big = o;
        const Tri& b = tris[big];
        Vector3 mid = Vector3Scale(Vector3Add(Vector3Add(b.v[0], b.v[1]), b.v[2]), 1.0f / 3);
        FaceName name{t.piece->feature, t.piece->source, tracker.role(*t.piece, toV(mid), toV(f.n))};
        return f.names.emplace(t.piece, name).first->second;
    }

    // The name to remember a face by. A step without a sketch of its own (Press pull, Draft, a fillet...) can't tell its faces
    // apart. Where one of those carries on in the plane of a face that has a proper name, or took the place of one, it is
    // that face: the side of a box that was pulled higher is still the side of the box.
    const Known& knownAs(int tri) {
        static const Known none;
        const Tri& t = tris[tri];
        if (t.face < 0 || !t.piece) return none;
        Face& f = faces[t.face];
        auto it = f.known.find(t.piece);
        if (it != f.known.end()) return it->second;
        Known k{nameOf(tri), t.piece};
        if (!precise(k.name)) {
            const vec3 at = place(t.piece->back, toV(t.v[0])), n = turn(t.piece->back, toV(f.n));
            const Stand* best = nullptr;
            double close = 0;
            for (const Stand& s : t.piece->stands) {
                const double d = linalg::dot(s.normal, n);
                if (s.lean > 0 ? d < std::cos((s.lean + 0.2) * PI / 180) : d < 0.9999 || std::fabs(linalg::dot(at, s.normal) - s.offset) > 2e-3) continue;
                if (!best || d > close) { best = &s; close = d; }
            }
            if (best) {
                k.name = best->name;
                if (const Piece* p = tracker.pieceOf(m_body, best->name)) k.base = p;
            } else {
                int first = 1 << 30;
                std::map<const Piece*, int> others;
                for (int o : f.tris) if (tris[o].piece && tris[o].piece != t.piece && tris[o].area > 1e-3f) others.insert({tris[o].piece, o});
                for (const auto& [p, o] : others) {
                    const FaceName& name = nameOf(o);
                    const int when = tracker.m_doc.indexOf(name.feature);
                    if (!precise(name) || when > first) continue;
                    if (when == first && !(name < k.name)) continue;
                    first = when;
                    k = {name, p};
                }
            }
        }
        return f.known.emplace(t.piece, k).first->second;
    }

    // Is the flat face this triangle lies in really a part of its feature? A rounding that runs into the top leaves slivers that
    // lie flat in the top, and through those the top would look like a part of the rounding.
    bool isPartOf(int tri) {
        Face& f = faces[tris[tri].face];
        if (f.shares.empty())
            for (int t : f.tris) f.shares[tris[t].piece] += tris[t].area;
        return f.shares[tris[tri].piece] > 0.05f * f.area;
    }

    static float turnOf(const Face& a, const Face& b) { return Vector3Distance(a.n, b.n); }
    float bendOf(int face) {
        Face& f = faces[face];
        if (f.bend >= 0) return f.bend;
        f.bend = 0;
        for (int t : f.tris)
            for (int o : beside[t])
                if (o >= 0 && tris[o].face >= 0 && tris[o].face != face && Vector3DotProduct(f.n, faces[tris[o].face].n) >= kTurn)
                    f.bend = std::max(f.bend, turnOf(f, faces[tris[o].face]));
        return f.bend;
    }

    // Do two flat pieces beside each other belong to one curved face? They bend a little and have the same name.
    bool sameCurve(int s, int t) {
        const Tri &a = tris[s], &b = tris[t];
        // the faces' own normals: a sliver's says nothing
        if (!a.piece || !b.piece || Vector3DotProduct(faces[a.face].n, faces[b.face].n) < kTurn) return false;
        if (a.piece != b.piece) {  // the inside of a shell is put together from several solids
            const Feature* made = tracker.m_doc.find(a.piece->feature);
            if (a.piece->feature != b.piece->feature || a.piece->source != b.piece->source || !made || made->type != FeatureType::BodyShell) return false;
        }
        if (!isPartOf(s) || !isPartOf(t)) return false;
        const FaceName& name = nameOf(s);
        if (name != nameOf(t) || name.role.rfind("c", 0) == 0) return false;
        const Feature* f = tracker.m_doc.find(name.source);
        if (f && (f->type == FeatureType::Import || f->type == FeatureType::BodyShell || f->type == FeatureType::Thread)) {
            // these have no names to tell a flat side from the rounding that runs into it, or the end of a screw from its thread: the size does
            const float x = faces[a.face].area, y = faces[b.face].area;
            return std::max(x, y) < 6 * std::min(x, y);
        }
        if (f && isSheetFeature(f->type)) {
            // A plate and its bends are one feature. A bend turns by the same step from strip to strip, but only half a step
            // where it meets the flat, so that is where the bend ends.
            return turnOf(faces[a.face], faces[b.face]) > 0.75f * std::max(bendOf(a.face), bendOf(b.face));
        }
        return true;
    }

    std::vector<int> whole() {
        std::vector<int> out(tris.size(), -1);
        int count = 0;
        for (size_t s = 0; s < tris.size(); s++) {
            if (out[s] >= 0 || tris[s].face < 0) continue;
            std::vector<int> todo = {(int)s};
            out[s] = count;
            while (!todo.empty()) {
                const int t = todo.back();
                todo.pop_back();
                std::vector<int> next(beside[t].begin(), beside[t].end()), thin;
                for (size_t k = 0; k < next.size(); k++) {
                    const int o = next[k];
                    if (o < 0 || out[o] >= 0) continue;
                    if (tris[o].face < 0) {  // a sliver between two faces: what is on the other side of it?
                        if (thin.size() > 20 || std::find(thin.begin(), thin.end(), o) != thin.end()) continue;
                        thin.push_back(o);
                        next.insert(next.end(), beside[o].begin(), beside[o].end());
                        continue;
                    }
                    if (tris[o].face != tris[t].face && !sameCurve(t, o)) continue;
                    out[o] = count;
                    todo.push_back(o);
                }
            }
            count++;
        }
        for (bool more = true; more;) {  // slivers go with what is beside them
            more = false;
            for (size_t t = 0; t < out.size(); t++)
                if (out[t] < 0)
                    for (int o : beside[t]) if (o >= 0 && out[o] >= 0) { out[t] = out[o]; more = true; break; }
        }
        for (int& f : out) if (f < 0) f = count++;
        gatherCrumbs(out, count);
        return out;
    }

    // The inside of a shell has small bits left over beside its big curved faces. Alone they would be faces that light up as a
    // little triangle: they go with the curved face that they run into.
    void gatherCrumbs(std::vector<int>& out, int count) {
        const auto fromShell = [&](int t) {
            const Feature* f = tris[t].piece ? tracker.m_doc.find(tris[t].piece->feature) : nullptr;
            return f && f->type == FeatureType::BodyShell;
        };
        std::vector<char> shell(tris.size());
        bool any = false;
        std::map<const Piece*, bool> known;
        for (size_t t = 0; t < tris.size(); t++) {
            auto [k, fresh] = known.insert({tris[t].piece, false});
            if (fresh) k->second = fromShell((int)t);
            shell[t] = k->second;
            any = any || shell[t];
        }
        if (!any) return;
        std::vector<float> area(count, 0);
        std::vector<int> flat(count, -1);  // the plane it lies in, -2: curved
        std::vector<char> inside(count, 1);
        for (size_t t = 0; t < tris.size(); t++) {
            const int g = out[t];
            area[g] += tris[t].area;
            if (!shell[t]) inside[g] = 0;
            if (tris[t].face < 0 || tris[t].area < 1e-3f) continue;
            if (flat[g] == -1) flat[g] = tris[t].face;
            else if (flat[g] >= 0 && flat[g] != tris[t].face && Vector3DotProduct(faces[flat[g]].n, tris[t].n) < 0.9999f) flat[g] = -2;
        }
        std::map<std::pair<int, int>, float> border;  // crumb, curved face -> how long they meet
        for (size_t t = 0; t < tris.size(); t++) {
            const int g = out[t];
            if (!inside[g] || tris[t].face < 0) continue;
            for (int k = 0; k < 3; k++) {
                const int o = beside[t][k], h = o < 0 ? g : out[o];
                if (h == g || !inside[h] || flat[h] != -2 || tris[o].face < 0 || area[g] > 0.01f * area[h]) continue;
                if (Vector3DotProduct(faces[tris[t].face].n, faces[tris[o].face].n) < kTurn) continue;
                border[{g, h}] += Vector3Distance(tris[t].v[k], tris[t].v[(k + 1) % 3]);
            }
        }
        std::vector<int> to(count, -1);
        std::vector<float> most(count, 0);
        for (const auto& [pair, length] : border)
            if (length > most[pair.first]) { most[pair.first] = length; to[pair.first] = pair.second; }
        for (int& f : out) while (to[f] >= 0) f = to[f];  // (always to a bigger one, so this ends)
    }

    static Vector3 relative(const Piece& p, Vector3 at) {
        vec3 q = place(p.back, toV(at)), size = p.hi - p.lo, r = q - p.lo;
        for (int k = 0; k < 3; k++) r[k] /= size[k] > 1e-3 ? size[k] : 1.0;
        return toR(r);
    }

    // a and b: which stretch of the edge to remember (usually its own ends)
    Named named(const Seg& s, Vector3 a, Vector3 b) {
        Named out;
        const Known k1 = knownAs(s.t1), k2 = knownAs(s.t2);
        out.f1 = k1.name;
        out.f2 = k2.name;
        const Piece *p1 = k1.base, *p2 = k2.base;
        if (!p1 || !p2) return out;
        // positions are measured on the later feature: a hole's rim belongs to the hole, not the plate
        int i1 = tracker.m_doc.indexOf(p1->feature), i2 = tracker.m_doc.indexOf(p2->feature);
        const Piece& base = i1 > i2 || (i1 == i2 && !(out.f2 < out.f1)) ? *p1 : *p2;
        out.a = relative(base, a);
        out.b = relative(base, b);
        out.n1 = toR(turn(base.back, toV(s.n1)));
        out.n2 = toR(turn(base.back, toV(s.n2)));
        return out;
    }

    // Do both faces turn gently from seg i to seg k, and does the edge run on in about the same direction?
    bool carriesOn(int i, int k) const {
        const Seg &p = segs[i], &q = segs[k];
        if (i == k || p.concave != q.concave) return false;
        int corner = p.va == q.va || p.va == q.vb ? p.va : p.vb;
        Vector3 into = Vector3Normalize(corner == p.vb ? Vector3Subtract(p.b, p.a) : Vector3Subtract(p.a, p.b));
        Vector3 out = Vector3Normalize(corner == q.va ? Vector3Subtract(q.b, q.a) : Vector3Subtract(q.a, q.b));
        if (Vector3DotProduct(into, out) < kTurn) return false;
        return std::max(std::min(Vector3DotProduct(p.n1, q.n1), Vector3DotProduct(p.n2, q.n2)),
                        std::min(Vector3DotProduct(p.n1, q.n2), Vector3DotProduct(p.n2, q.n1))) > kTurn;
    }

    // Everything reached from `start` along smooth edges, only through `allowed` if given.
    std::vector<int> chain(std::vector<int> start, const std::set<int>* allowed) const {
        std::set<int> in(start.begin(), start.end());
        for (size_t k = 0; k < start.size(); k++)
            for (int v : {segs[start[k]].va, segs[start[k]].vb})
                for (int o : m_at.at(v))
                    if (!in.count(o) && (!allowed || allowed->count(o)) && carriesOn(start[k], o)) { in.insert(o); start.push_back(o); }
        return start;
    }

    // Pieces of one straight edge joined end to end, as picking makes them.
    std::vector<EdgeRef> joined(const std::vector<int>& list) const {
        std::vector<EdgeRef> out;
        std::set<int> left(list.begin(), list.end());
        while (!left.empty()) {
            int s = *left.begin();
            left.erase(left.begin());
            Vector3 dir = Vector3Normalize(Vector3Subtract(segs[s].b, segs[s].a));
            EdgeRef e{segs[s].a, segs[s].b, segs[s].n1, segs[s].n2, segs[s].concave};
            int ends[2] = {segs[s].va, segs[s].vb};
            for (int side = 0; side < 2; side++)
                for (bool grew = true; grew;) {
                    grew = false;
                    for (int o : m_at.at(ends[side])) {
                        if (!left.count(o)) continue;
                        const Seg& q = segs[o];
                        if (std::fabs(Vector3DotProduct(Vector3Normalize(Vector3Subtract(q.b, q.a)), dir)) < 0.99999f) continue;
                        bool same = (Vector3DotProduct(q.n1, e.n1) > 0.9999f && Vector3DotProduct(q.n2, e.n2) > 0.9999f) ||
                                    (Vector3DotProduct(q.n1, e.n2) > 0.9999f && Vector3DotProduct(q.n2, e.n1) > 0.9999f);
                        if (!same) continue;
                        bool atA = q.va == ends[side];
                        ends[side] = atA ? q.vb : q.va;
                        (side ? e.b : e.a) = atA ? q.b : q.a;
                        left.erase(o);
                        grew = true;
                        break;
                    }
                }
            out.push_back(e);
        }
        return out;
    }

    // Is `p` (on the face's plane) inside the face?
    bool over(const Face& f, Vector3 p) const {
        for (int t : f.tris) {
            const Tri& tr = tris[t];
            if (tr.area < 1e-6f) continue;
            bool in = true;
            for (int k = 0; k < 3; k++) {
                Vector3 side = Vector3Subtract(tr.v[(k + 1) % 3], tr.v[k]);
                float d = Vector3DotProduct(Vector3CrossProduct(side, Vector3Subtract(p, tr.v[k])), f.n) / std::max(Vector3Length(side), 1e-9f);
                in = in && d > -kNear;
            }
            if (in) return true;
        }
        return false;
    }

private:
    int m_body;
    std::unordered_map<int, std::vector<int>> m_at;  // corner -> the sharp edges that end there
};

Tracker::~Tracker() = default;

void Tracker::restore(const State& s) {
    m_surfaces.clear();
    m_bodies = s.bodies;
    m_first = s.first;
}

Surface& Tracker::surface(int body, const Manifold& solid) const {
    std::unique_ptr<Surface>& s = m_surfaces[body];
    if (!s) s = std::make_unique<Surface>(*this, body, solid);
    return *s;
}

static float pointSegment(Vector3 p, Vector3 a, Vector3 b) {
    Vector3 ab = Vector3Subtract(b, a);
    float t = Clamp(Vector3DotProduct(Vector3Subtract(p, a), ab) / std::max(Vector3DotProduct(ab, ab), 1e-12f), 0, 1);
    return Vector3Distance(p, Vector3Add(a, Vector3Scale(ab, t)));
}

// Distance from a point to a triangle.
static float pointTriangle(Vector3 p, Vector3 a, Vector3 b, Vector3 c) {
    Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a)));
    bool in = Vector3Length(n) > 0.5f;
    const Vector3 v[3] = {a, b, c};
    for (int k = 0; k < 3 && in; k++)
        in = Vector3DotProduct(Vector3CrossProduct(Vector3Subtract(v[(k + 1) % 3], v[k]), Vector3Subtract(p, v[k])), n) >= 0;
    if (in) return std::fabs(Vector3DotProduct(Vector3Subtract(p, a), n));
    return std::min({pointSegment(p, a, b), pointSegment(p, b, c), pointSegment(p, c, a)});
}

// ---------------------------------------------------------------------------
// Edges
// ---------------------------------------------------------------------------
EdgeResult Tracker::findEdges(const std::vector<EdgeRef>& picks, int body, const Manifold& solid) const {
    EdgeResult out;
    Surface& sf = surface(body, solid);
    std::vector<Surface::Named> names;
    names.reserve(sf.segs.size());
    for (const Surface::Seg& s : sf.segs) names.push_back(sf.named(s, s.a, s.b));

    // The pieces of the part's edges that lie on the pick, and whether they are all of it and nothing more.
    auto onPick = [&](const EdgeRef& e, const std::set<int>* only, bool& whole) {
        std::vector<int> list;
        std::vector<std::pair<float, float>> spans;
        whole = false;
        Vector3 d = Vector3Subtract(e.b, e.a);
        float len = Vector3Length(d);
        if (len < 1e-5f) return list;
        d = Vector3Scale(d, 1 / len);
        for (int k = 0; k < (int)sf.segs.size(); k++) {
            const Surface::Seg& s = sf.segs[k];
            if (only && !only->count(k)) continue;
            Vector3 pa = Vector3Subtract(s.a, e.a), pb = Vector3Subtract(s.b, e.a);
            float ta = Vector3DotProduct(pa, d), tb = Vector3DotProduct(pb, d);
            const float in = std::min(kNear, len / 4);  // (an edge can be shorter than what counts as near)
            if (std::min(ta, tb) > len - in || std::max(ta, tb) < in) continue;
            if (Vector3Distance(pa, Vector3Scale(d, ta)) > kNear || Vector3Distance(pb, Vector3Scale(d, tb)) > kNear) continue;
            bool faces = (Vector3DotProduct(s.n1, e.n1) > 0.995f && Vector3DotProduct(s.n2, e.n2) > 0.995f) ||
                         (Vector3DotProduct(s.n1, e.n2) > 0.995f && Vector3DotProduct(s.n2, e.n1) > 0.995f);
            if (!faces) continue;
            list.push_back(k);
            spans.push_back({std::min(ta, tb), std::max(ta, tb)});
        }
        if (list.empty()) return list;
        std::sort(spans.begin(), spans.end());
        float reach = spans[0].second;
        bool gap = std::fabs(spans[0].first) > 2 * kNear;
        for (const auto& s : spans) {
            if (s.first > reach + 2 * kNear) gap = true;
            reach = std::max(reach, s.second);
        }
        whole = !gap && std::fabs(reach - len) < 2 * kNear;
        return list;
    };
    // Where it is on the feature that made it, as that is now
    auto measure = [&](EdgeRef& e, const std::vector<int>& on) {
        const auto length = [&](int k) { return Vector3Distance(sf.segs[k].a, sf.segs[k].b); };
        const int longest = *std::max_element(on.begin(), on.end(), [&](int p, int q) { return length(p) < length(q); });
        const Surface::Named r = sf.named(sf.segs[longest], e.a, e.b);
        e.relA = r.a; e.relB = r.b; e.relN1 = r.n1; e.relN2 = r.n2;
    };
    auto giveNames = [&](EdgeRef& e, const std::vector<int>& on) {
        e.names.clear();
        for (int k : on) {
            std::pair<FaceName, FaceName> p = {names[k].f1, names[k].f2};
            if (p.first.feature < 0 || p.second.feature < 0) continue;
            if (std::find(e.names.begin(), e.names.end(), p) == e.names.end() &&
                std::find(e.names.begin(), e.names.end(), std::make_pair(p.second, p.first)) == e.names.end()) e.names.push_back(p);
        }
        measure(e, on);
    };

    // The faces beside the pick as they lean now. They count as the same up to 5 degrees, so a draft that was changed
    // or taken away can leave the edge in its place with other faces beside it.
    auto leaning = [&](EdgeRef e, const std::vector<int>& on) {
        const auto length = [&](int k) { return Vector3Distance(sf.segs[k].a, sf.segs[k].b); };
        const Surface::Seg& s = sf.segs[*std::max_element(on.begin(), on.end(), [&](int p, int q) { return length(p) < length(q); })];
        const bool turned = Vector3DotProduct(s.n1, e.n1) + Vector3DotProduct(s.n2, e.n2) < Vector3DotProduct(s.n1, e.n2) + Vector3DotProduct(s.n2, e.n1);
        e.n1 = turned ? s.n2 : s.n1;
        e.n2 = turned ? s.n1 : s.n2;
        return e;
    };

    // An edge that ran on smoothly into one that was not picked: the rest was left out on purpose, and stays out.
    std::set<int> picked;
    if (std::any_of(picks.begin(), picks.end(), [](const EdgeRef& e) { return e.names.empty(); }))
        for (const EdgeRef& e : picks) {
            bool whole = false;
            for (int k : onPick(e, nullptr, whole)) picked.insert(k);
        }

    std::set<int> taken;  // pieces already in `found`
    std::map<std::vector<std::pair<FaceName, FaceName>>, std::set<int>> matched[2];
    for (const EdgeRef& pick : picks) {
        EdgeRef e = pick;
        bool whole = false;
        std::vector<int> here = onPick(e, nullptr, whole);
        if (e.names.empty()) {  // just clicked, or from a file made before edges had names
            if (here.empty()) { out.stored.push_back(e); out.lost.push_back(e); continue; }
            giveNames(e, here);
            if (e.names.empty()) { out.stored.push_back(e); out.found.push_back(leaning(e, here)); continue; }
            e.alone = false;
            for (int k : sf.chain(here, nullptr)) e.alone = e.alone || !picked.count(k);
        }
        auto matching = [&](bool loose) -> const std::set<int>& {
            auto [at, fresh] = matched[loose].insert({e.names, {}});  // (the pieces of one round edge all have the same names)
            std::set<int>& s = at->second;
            if (!fresh) return s;
            for (int k = 0; k < (int)names.size(); k++)
                for (const auto& [f1, f2] : e.names) {
                    auto fits = [&, &f1 = f1, &f2 = f2](const FaceName& a, const FaceName& b) {
                        return loose ? (akin(m_doc, a, f1) && akin(m_doc, b, f2)) || (akin(m_doc, a, f2) && akin(m_doc, b, f1)) : (a == f1 && b == f2) || (a == f2 && b == f1);
                    };
                    // (files from before v1.27 have the names of the pieces themselves)
                    if (fits(names[k].f1, names[k].f2) || fits(sf.nameOf(sf.segs[k].t1), sf.nameOf(sf.segs[k].t2))) { s.insert(k); break; }
                }
            return s;
        };
        auto keep = [&](const std::vector<int>& on) {  // it is where it was
            bool fresh = false;
            for (int k : on) fresh = taken.insert(k).second || fresh;
            if (fresh) out.found.push_back(leaning(e, on));
            // The feature may have grown somewhere else since, or be from an older version that made it bigger. Measured on
            // what it was, the edge would be looked for in the wrong place when it moves next.
            measure(e, on);
            out.stored.push_back(e);
        };
        const bool vague = std::any_of(e.names.begin(), e.names.end(), [&](const auto& n) { return unnamed(m_doc, n.first) || unnamed(m_doc, n.second); });
        std::set<int> cands = matching(vague);
        if (!cands.empty()) {
            bool all = false;
            std::vector<int> on = onPick(e, &cands, all);
            if (all) {
                const std::vector<int> longer = sf.chain(on, &cands);  // it may run on further now: a box that was pulled higher
                if (longer.size() == on.size()) { keep(on); continue; }
                std::vector<int> fresh;
                for (int k : longer) if (taken.insert(k).second) fresh.push_back(k);
                for (EdgeRef& n : sf.joined(fresh)) out.found.push_back(n);
                measure(e, on);
                out.stored.push_back(e);
                continue;
            }
        }
        bool loose = vague;
        if (cands.empty() && whole) { giveNames(e, here); keep(here); continue; }  // the same edge, now made by something else
        if (cands.empty()) { cands = matching(true); loose = true; }

        if (vague) {  // most edges of the sheet, then: only those that go the same way, or its whole outline is one run
            const Vector3 way = Vector3Normalize(Vector3Subtract(e.b, e.a));
            std::set<int> along;
            for (int k : cands) if (std::fabs(Vector3DotProduct(way, Vector3Normalize(Vector3Subtract(sf.segs[k].b, sf.segs[k].a)))) > 0.9999f) along.insert(k);
            if (!along.empty()) cands = along;
        }

        // Smooth runs among the candidates, and how well each one fits
        std::vector<std::vector<int>> runs;
        std::set<int> left = cands;
        while (!left.empty()) {
            runs.push_back(sf.chain({*left.begin()}, &cands));
            for (int k : runs.back()) left.erase(k);
        }
        Vector3 mid = Vector3Scale(Vector3Add(e.relA, e.relB), 0.5f), rd = Vector3Subtract(e.relB, e.relA);
        float rl = Vector3Length(rd);
        if (rl > 1e-9f) rd = Vector3Scale(rd, 1 / rl);
        std::vector<int> chosen;
        int best = -1;
        float bestD = 1e30f;
        for (size_t r = 0; r < runs.size(); r++) {
            float d = 1e30f, over = 0, total = 0;
            for (int k : runs[r]) {
                const Surface::Named& c = names[k];
                float turned = std::min(2 - Vector3DotProduct(c.n1, e.relN1) - Vector3DotProduct(c.n2, e.relN2),
                                        2 - Vector3DotProduct(c.n1, e.relN2) - Vector3DotProduct(c.n2, e.relN1));
                d = std::min(d, pointSegment(mid, c.a, c.b) + 0.5f * turned);
                float ta = Vector3DotProduct(Vector3Subtract(c.a, e.relA), rd), tb = Vector3DotProduct(Vector3Subtract(c.b, e.relA), rd);
                bool inLine = Vector3Distance(Vector3Subtract(c.a, e.relA), Vector3Scale(rd, ta)) < 0.02f &&
                              Vector3Distance(Vector3Subtract(c.b, e.relA), Vector3Scale(rd, tb)) < 0.02f && turned < 0.05f;
                total += Vector3Distance(c.a, c.b);
                if (inLine) over += std::max(0.0f, std::min(rl, std::max(ta, tb)) - std::max(0.0f, std::min(ta, tb)));
            }
            // an edge that was split in two: every part that lies in the old stretch
            if (over > 0.5f * total || (rl > 1e-6f && over > 0.5f * rl)) chosen.push_back((int)r);
            if (d < bestD) { bestD = d; best = (int)r; }
        }
        if (chosen.empty() && best >= 0) {
            bool sure = !loose;
            for (const auto& [f1, f2] : e.names) sure = sure && precise(f1) && precise(f2);
            if (sure || bestD < kFar) chosen.push_back(best);
        }
        if (chosen.empty()) { out.stored.push_back(e); out.lost.push_back(e); continue; }
        std::vector<int> pieces;
        for (int r : chosen) pieces.insert(pieces.end(), runs[r].begin(), runs[r].end());
        std::vector<int> fresh;
        for (int k : e.alone ? pieces : sf.chain(pieces, nullptr))
            if (taken.insert(k).second) fresh.push_back(k);
        const std::vector<EdgeRef> now = sf.joined(fresh);
        out.found.insert(out.found.end(), now.begin(), now.end());
        if (const std::vector<EdgeRef> self = vague ? sf.joined(pieces) : std::vector<EdgeRef>(); self.size() == 1) {  // found by where it was: from now on by its name, where it is now
            const bool turned = Vector3DotProduct(Vector3Subtract(self[0].b, self[0].a), Vector3Subtract(e.b, e.a)) < 0;
            const EdgeRef old = e;
            e.a = turned ? self[0].b : self[0].a;
            e.b = turned ? self[0].a : self[0].b;
            giveNames(e, pieces);
            if (e.names.empty()) e = old;
            else e = leaning(e, pieces);
        }
        out.stored.push_back(e);
    }
    // The roundings along a rim are gone because the step that rounded those corners was deleted or switched off. The rim is
    // still there and is followed through the corner: nothing is missing.
    auto gone = [&](const EdgeRef& e) {
        for (const auto& [f1, f2] : e.names)
            for (int id : {f1.feature, f2.feature}) {
                const Feature* f = id < 0 || id == kCutFace ? nullptr : m_doc.find(id);
                if (id >= 0 && id != kCutFace && (!f || f->suppressed)) return true;
            }
        return false;
    };
    auto touch = [](const EdgeRef& p, const EdgeRef& q) {
        for (Vector3 x : {p.a, p.b}) for (Vector3 y : {q.a, q.b}) if (Vector3Distance(x, y) < 2 * kNear) return true;
        return false;
    };
    auto isLost = [&](const EdgeRef& e) { return std::any_of(out.lost.begin(), out.lost.end(), [&](const EdgeRef& l) { return Vector3Equals(l.a, e.a) && Vector3Equals(l.b, e.b); }); };
    std::vector<EdgeRef> rim;
    if (std::any_of(out.lost.begin(), out.lost.end(), gone))
        for (const EdgeRef& e : out.stored) if (!isLost(e)) rim.push_back(e);
    for (size_t k = 0; k < rim.size() && !out.lost.empty(); k++)
        for (size_t l = 0; l < out.lost.size();)
            if (gone(out.lost[l]) && touch(rim[k], out.lost[l])) {
                rim.push_back(out.lost[l]);
                out.lost.erase(out.lost.begin() + l);
            } else l++;
    return out;
}

EdgeResult Tracker::followEdges(const std::vector<EdgeRef>& edges, Vector3 normal, float distance, int body, const Manifold& solid) const {
    EdgeResult out;
    Surface& sf = surface(body, solid);
    std::set<int> taken;
    std::vector<std::pair<EdgeRef, Vector3>> missing;  // and where its middle should be
    bool alone = false;
    for (const EdgeRef& e : edges) {
        const float len = Vector3Distance(e.a, e.b);
        if (len < 5 * kNear) continue;  // (a crumb: it comes along with the edge it is part of, or is gone)
        // Where it may be now: slid along the wall beside the moved face, moved together with it, or where it was.
        std::vector<Vector3> ways;
        for (const auto& [top, wall] : {std::pair{e.n1, e.n2}, std::pair{e.n2, e.n1}}) {
            if (Vector3DotProduct(top, normal) < 0.9999f) continue;
            const float c = Vector3DotProduct(top, wall);
            if (std::fabs(c) < 0.99f) ways.push_back(Vector3Scale(Vector3Subtract(top, Vector3Scale(wall, c)), distance / (1 - c * c)));
        }
        if (ways.empty()) ways = {{0, 0, 0}, Vector3Scale(normal, distance)};
        std::vector<int> on;
        for (size_t w = 0; w < ways.size() && on.empty(); w++) {
            const Vector3 a = Vector3Add(e.a, ways[w]), d = Vector3Scale(Vector3Subtract(e.b, e.a), 1 / len);
            for (int k = 0; k < (int)sf.segs.size(); k++) {
                const Surface::Seg& s = sf.segs[k];
                const Vector3 pa = Vector3Subtract(s.a, a), pb = Vector3Subtract(s.b, a);
                const float ta = Vector3DotProduct(pa, d), tb = Vector3DotProduct(pb, d);
                const float both = std::min(len, std::max(ta, tb)) - std::max(0.0f, std::min(ta, tb));
                if (both < 0.5f * std::min(len, Vector3Distance(s.a, s.b)) || both < kNear) continue;
                if (Vector3Distance(pa, Vector3Scale(d, ta)) > 2 * kNear || Vector3Distance(pb, Vector3Scale(d, tb)) > 2 * kNear) continue;
                if (std::max(std::min(Vector3DotProduct(s.n1, e.n1), Vector3DotProduct(s.n2, e.n2)),
                             std::min(Vector3DotProduct(s.n1, e.n2), Vector3DotProduct(s.n2, e.n1))) > 0.995f) on.push_back(k);
            }
        }
        if (on.empty()) for (Vector3 w : ways) missing.push_back({e, Vector3Add(Vector3Lerp(e.a, e.b, 0.5f), w)});
        alone = alone || e.alone;
        taken.insert(on.begin(), on.end());
    }
    if (!alone && !taken.empty())  // walls that lean apart: the edges run on further than they did
        for (int k : sf.chain({taken.begin(), taken.end()}, nullptr)) taken.insert(k);
    // Walls that lean towards each other can close in over a bit of the edge: then there is no edge at all where it should be.
    for (const auto& [e, mid] : missing)
        for (int k = 0; k < (int)sf.segs.size(); k++) {
            const Surface::Seg& s = sf.segs[k];
            if (taken.count(k) || pointSegment(mid, s.a, s.b) > 0.2f + 0.5f * Vector3Distance(e.a, e.b)) continue;
            if (std::max(std::min(Vector3DotProduct(s.n1, e.n1), Vector3DotProduct(s.n2, e.n2)),
                         std::min(Vector3DotProduct(s.n1, e.n2), Vector3DotProduct(s.n2, e.n1))) < 0.8f) continue;
            out.lost.push_back(e);
            break;
        }
    out.found = sf.joined({taken.begin(), taken.end()});
    out.stored = out.found;
    return out;
}

bool Tracker::findEdge(EdgeRef& pick, const Bodies& bodies, EdgeRef& now, std::vector<std::pair<Vector3, Vector3>>& curve) const {
    curve.clear();
    for (const auto& [id, solid] : bodies) {
        if (!solid || solid->IsEmpty()) continue;
        EdgeResult r = findEdges({pick}, id, *solid);
        if (!r.lost.empty() || r.found.empty() || r.stored.empty()) continue;
        Surface& sf = surface(id, *solid);
        // the pieces of the part's edges on what was found, and the one that fits the pick best
        std::vector<int> on;
        float bestD = 1e30f;
        const EdgeRef& kept = r.stored[0];
        for (const EdgeRef& e : r.found) {
            int one = -1;
            for (int k = 0; k < (int)sf.segs.size(); k++) {
                const Surface::Seg& s = sf.segs[k];
                if (pointSegment(s.a, e.a, e.b) > 2 * kNear || pointSegment(s.b, e.a, e.b) > 2 * kNear) continue;
                on.push_back(k);
                if (one < 0 || Vector3Distance(s.a, s.b) > Vector3Distance(sf.segs[one].a, sf.segs[one].b)) one = k;
            }
            if (one < 0) continue;
            Surface::Named n = sf.named(sf.segs[one], e.a, e.b);
            Vector3 was = Vector3Subtract(kept.relB, kept.relA), is = Vector3Subtract(n.b, n.a);
            float turned = 1 - std::fabs(Vector3DotProduct(Vector3Normalize(was), Vector3Normalize(is)));
            float d = Vector3Distance(Vector3Scale(Vector3Add(kept.relA, kept.relB), 0.5f), Vector3Scale(Vector3Add(n.a, n.b), 0.5f)) + turned;
            if (d >= bestD) continue;
            bestD = d;
            now = e;
            if (Vector3DotProduct(was, is) < 0) std::swap(now.a, now.b);
        }
        if (on.empty() || bestD > 1e29f) continue;
        pick = kept;
        std::sort(on.begin(), on.end());
        on.erase(std::unique(on.begin(), on.end()), on.end());
        for (int k : sf.chain(on, nullptr)) curve.push_back({sf.segs[k].a, sf.segs[k].b});
        return true;
    }
    return false;
}

float Tracker::roomFor(const std::vector<EdgeRef>& edges, bool bevel, int body, const Manifold& solid) const {
    Surface& sf = surface(body, solid);
    const std::vector<int> whole = sf.whole();
    std::map<int, std::set<int>> flats;  // whole face -> its flat pieces
    for (size_t t = 0; t < whole.size(); t++) if (sf.tris[t].face >= 0 && sf.tris[t].area > 1e-3f) flats[whole[t]].insert(sf.tris[t].face);
    struct Side { int face; Vector3 a, b, dir, in; float per; };  // `in`: across the face, away from the edge; per: how far a size of 1 reaches
    std::vector<Side> sides;
    for (const EdgeRef& e : edges) {
        if (Vector3Distance(e.a, e.b) < 1e-3f) continue;
        const Vector3 dir = Vector3Normalize(Vector3Subtract(e.b, e.a)), mid = Vector3Scale(Vector3Add(e.a, e.b), 0.5f);
        for (const Surface::Seg& s : sf.segs) {
            if (pointSegment(mid, s.a, s.b) > kNear || (Vector3DotProduct(s.n1, e.n1) + Vector3DotProduct(s.n2, e.n2) < 1.99f && Vector3DotProduct(s.n1, e.n2) + Vector3DotProduct(s.n2, e.n1) < 1.99f)) continue;
            const float turn = std::acos(Clamp(Vector3DotProduct(s.n1, s.n2), -1, 1));
            for (int k = 0; k < 2; k++) {
                const int t = k ? s.t2 : s.t1;
                if (flats[whole[t]].size() != 1) continue;  // (a curved one)
                const Vector3 n = k ? s.n2 : s.n1, o = k ? s.n1 : s.n2;
                Vector3 in = Vector3Normalize(Vector3Subtract(o, Vector3Scale(n, Vector3DotProduct(n, o))));
                if (!s.concave) in = Vector3Negate(in);
                sides.push_back({sf.tris[t].face, e.a, e.b, dir, in, bevel ? 1 : std::tan(turn / 2)});
            }
            break;
        }
    }
    float room = 1e30f;
    for (const Side& s : sides) {
        float far = 0;
        for (int t : sf.faces[s.face].tris) for (const Vector3& v : sf.tris[t].v) far = std::max(far, Vector3DotProduct(Vector3Subtract(v, s.a), s.in));
        room = std::min(room, far / s.per);
        for (const Side& o : sides) {  // the edge across the same face is rounded too
            if (o.face != s.face || Vector3DotProduct(o.in, s.in) > -0.999f) continue;
            const float across = Vector3DotProduct(Vector3Subtract(o.a, s.a), s.in);
            const float a = Vector3DotProduct(Vector3Subtract(o.a, s.a), s.dir), b = Vector3DotProduct(Vector3Subtract(o.b, s.a), s.dir);
            if (across < kNear || std::max(a, b) < kNear || std::min(a, b) > Vector3Distance(s.a, s.b) - kNear) continue;  // (not beside each other)
            room = std::min(room, across / (s.per + o.per));
        }
        // An edge that curves around the face (a box with rounded corners): past the middle of that curve the pieces beside each
        // other would cross. Measured over a good bit of the curve, because a crumb in it can point anywhere.
        const Side* at = &s;
        Vector3 end = s.b, dir = s.dir;
        float turned = 0, length = Vector3Distance(s.a, s.b) / 2;
        for (int step = 0; step < 64 && turned < 0.35f; step++) {
            const Side* next = nullptr;
            for (const Side& o : sides) {
                if (o.face != s.face || &o == at || (Vector3Distance(end, o.a) >= kNear && Vector3Distance(end, o.b) >= kNear)) continue;
                next = &o;
                break;
            }
            if (!next) break;
            const bool ahead = Vector3Distance(end, next->a) < kNear;
            const Vector3 on = ahead ? next->dir : Vector3Negate(next->dir);
            const float turn = std::acos(Clamp(Vector3DotProduct(dir, on), -1, 1));
            if (turn > 0.6f) break;  // (a corner)
            turned += Vector3DotProduct(on, at->in) < 0 ? -turn : turn;
            const float l = Vector3Distance(next->a, next->b);
            length += turned < 0.35f ? l : l / 2;
            at = next; end = ahead ? next->b : next->a; dir = on;
        }
        if (turned >= 0.35f) room = std::min(room, length / turned / s.per);
    }
    return room;
}

std::vector<std::array<Vector3, 3>> Tracker::triangles(int body, const Bodies& bodies) const {
    std::vector<std::array<Vector3, 3>> out;
    for (const auto& [id, solid] : bodies)
        if (id == body && solid)
            for (const Surface::Tri& t : surface(id, *solid).tris) out.push_back({t.v[0], t.v[1], t.v[2]});
    return out;
}

// ---------------------------------------------------------------------------
// Faces
// ---------------------------------------------------------------------------
std::vector<int> Tracker::wholeFaces(int body, const Manifold& solid) const { return surface(body, solid).whole(); }

std::vector<int> Tracker::facesApart(int body, const Manifold& solid) const { return Surface(*this, body, solid).whole(); }

static FaceHit hitOf(const Surface& sf, const Surface::Face& f, int body) {
    FaceHit h;
    h.body = body;
    h.centre = f.centre;
    h.normal = f.n;
    h.offset = f.offset;
    for (int t : f.tris) h.tris.push_back({sf.tris[t].v[0], sf.tris[t].v[1], sf.tris[t].v[2]});
    h.tri = f.tris[0];
    return h;
}

bool Tracker::findFace(const EdgeRef& pick, const Bodies& bodies, FaceHit& hit) const {
    if (pick.names.empty()) return false;
    const FaceName& want = pick.names[0].first;
    float bestD[2] = {1e30f, 1e30f};  // by its full name / by a loose one
    FaceHit found[2], same;
    bool samePlace = false;
    for (const auto& [id, solid] : bodies) {
        if (!solid || solid->IsEmpty()) continue;
        Surface& sf = surface(id, *solid);
        for (Surface::Face& f : sf.faces) {
            if (!samePlace && Vector3DotProduct(f.n, pick.n1) > 0.9999f && std::fabs(Vector3DotProduct(pick.a, f.n) - f.offset) < kNear &&
                (sf.over(f, pick.a) || Vector3Distance(f.centre, pick.a) < kNear)) {
                same = hitOf(sf, f, id);
                samePlace = true;
            }
            std::set<const Piece*> seen;
            for (int t : f.tris) {
                const Piece* own = sf.tris[t].piece;
                if (!own || !seen.insert(own).second) continue;
                const Surface::Known known = sf.knownAs(t);
                for (const Surface::Known& k : {known, Surface::Known{sf.nameOf(t), own}}) {  // (older files have the piece's own name)
                    if (k.name.feature != want.feature || k.name.source != want.source) continue;
                    const bool exact = k.name == want && !unnamed(m_doc, want);
                    if (!exact && !akin(m_doc, k.name, want)) continue;
                    const float facing = Vector3DotProduct(toR(turn(k.base->back, toV(f.n))), pick.relN1);
                    if (facing < 0.2f) continue;
                    float d = 1e30f;
                    for (int o : f.tris)
                        if (sf.tris[o].piece == own)
                            d = std::min(d, pointTriangle(pick.relA, Surface::relative(*k.base, sf.tris[o].v[0]), Surface::relative(*k.base, sf.tris[o].v[1]), Surface::relative(*k.base, sf.tris[o].v[2])));
                    d += 1 - facing;
                    if (!(exact && precise(want)) && d > kFar) continue;
                    if (d < bestD[exact ? 0 : 1]) { bestD[exact ? 0 : 1] = d; found[exact ? 0 : 1] = hitOf(sf, f, id); }
                }
            }
        }
    }
    if (bestD[0] < 1e29f) { hit = found[0]; return true; }
    if (samePlace) { hit = same; return true; }
    if (bestD[1] < 1e29f) { hit = found[1]; return true; }
    return false;
}

bool Tracker::nameFace(EdgeRef& pick, Vector3 point, Vector3 normal, const Bodies& bodies, bool anywhere) const {
    float bestD = 1e30f;
    normal = Vector3Normalize(normal);
    for (const auto& [id, solid] : bodies) {
        if (!solid || solid->IsEmpty()) continue;
        Surface& sf = surface(id, *solid);
        for (Surface::Face& f : sf.faces) {
            if (Vector3DotProduct(f.n, normal) < 0.9999f || std::fabs(Vector3DotProduct(point, f.n) - f.offset) > 2 * kNear) continue;
            float d = 1e30f;
            int at = f.tris[0];
            for (int t : f.tris) {
                float dt = pointTriangle(point, sf.tris[t].v[0], sf.tris[t].v[1], sf.tris[t].v[2]);
                if (dt < d) { d = dt; at = t; }
            }
            bool centre = Vector3Distance(f.centre, point) < 2 * kNear;  // a ring's centre is in its hole
            if (centre) d = 0;
            if (d >= bestD || (!anywhere && d > 2 * kNear)) continue;
            const Surface::Known known = sf.knownAs(at);
            const Piece* p = known.base;
            const FaceName& name = known.name;
            if (!p || name.feature < 0) continue;
            bestD = d;
            pick.names = {{name, FaceName{}}};
            pick.relA = pick.relB = Surface::relative(*p, point);
            pick.relN1 = toR(turn(p->back, toV(f.n)));
        }
    }
    return bestD < 1e29f;
}

}  // namespace refs
