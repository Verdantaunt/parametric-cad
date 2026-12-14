#include "Document.h"
#include "raymath.h"
#include "TextOutline.h"
#include <manifold/cross_section.h>
#include <nlohmann/json.hpp>
#include <cmath>

using json = nlohmann::json;

// ---------------------------------------------------------------------------
// Planes
// ---------------------------------------------------------------------------
Vector3 SketchPlane::to3D(Vector2 p, float lift) const {
    return Vector3Add(Vector3Add(Vector3Add(origin, Vector3Scale(u, p.x)), Vector3Scale(v, p.y)), Vector3Scale(n, lift));
}

Vector2 SketchPlane::to2D(Vector3 p) const {
    Vector3 d = Vector3Subtract(p, origin);
    return {Vector3DotProduct(d, u), Vector3DotProduct(d, v)};
}

bool SketchPlane::intersect(Ray ray, Vector2& out, float* distance) const {
    float denom = Vector3DotProduct(ray.direction, n);
    if (std::fabs(denom) < 1e-6f) return false;
    float t = Vector3DotProduct(Vector3Subtract(origin, ray.position), n) / denom;
    if (t <= 0) return false;
    out = to2D(Vector3Add(ray.position, Vector3Scale(ray.direction, t)));
    if (distance) *distance = t;
    return true;
}

SketchPlane topPlane()   { return {{0, 0, 0}, {1, 0, 0}, {0, 0, -1}, {0, 1, 0}}; }
SketchPlane frontPlane() { return {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; }
SketchPlane rightPlane() { return {{0, 0, 0}, {0, 0, -1}, {0, 1, 0}, {1, 0, 0}}; }

SketchPlane planeFromFace(Vector3 point, Vector3 normal) {
    SketchPlane p;
    p.n = Vector3Normalize(normal);
    // Pick a sensible "right" direction so face sketches line up with the world.
    if (std::fabs(p.n.y) > 0.9f) p.u = {1, 0, 0};
    else p.u = Vector3Normalize(Vector3CrossProduct({0, 1, 0}, p.n));
    p.u = Vector3Normalize(Vector3Subtract(p.u, Vector3Scale(p.n, Vector3DotProduct(p.u, p.n))));
    p.v = Vector3CrossProduct(p.n, p.u);
    // Origin: the world origin pushed onto the face's plane, so coordinates stay meaningful.
    p.origin = Vector3Scale(p.n, Vector3DotProduct(point, p.n));
    return p;
}

// ---------------------------------------------------------------------------
// Shapes
// ---------------------------------------------------------------------------
bool shapeClosed(const Shape& s) {
    return s.type != ShapeType::Polyline || (s.closed && s.pts.size() >= 3);
}

const char* shapeTypeName(ShapeType t) {
    switch (t) {
    case ShapeType::Rect:   return "Rectangle";
    case ShapeType::Circle: return "Circle";
    case ShapeType::Slot:    return "Slot";
    case ShapeType::Text:    return "Text";
    case ShapeType::Offset:  return "Offset";
    case ShapeType::Polygon: return "Polygon";
    default:                return "Line";
    }
}

Polygon2 shapeOutline(const Shape& s) {
    switch (s.type) {
    case ShapeType::Rect: {
        float x0 = std::min(s.pos.x, s.pos.x + s.w), x1 = std::max(s.pos.x, s.pos.x + s.w);
        float y0 = std::min(s.pos.y, s.pos.y + s.h), y1 = std::max(s.pos.y, s.pos.y + s.h);
        Polygon2 p = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
        return roundCorners(p, s.radius);
    }
    case ShapeType::Circle: {
        Polygon2 p;
        float r = s.diameter / 2;
        int segs = 96;
        for (int i = 0; i < segs; i++) {
            float a = i * 2.0f * PI / segs;
            p.push_back({s.pos.x + r * std::cos(a), s.pos.y + r * std::sin(a)});
        }
        return p;
    }
    case ShapeType::Slot: {
        Polygon2 p;
        float r = s.diameter / 2;
        Vector2 d = Vector2Subtract(s.pos2, s.pos);
        float base = Vector2Length(d) > 1e-5f ? std::atan2(d.y, d.x) : 0.0f;
        const int n = 24;
        for (int k = 0; k <= n; k++) {  // round end at pos2
            float a = base - PI / 2 + PI * k / n;
            p.push_back({s.pos2.x + r * std::cos(a), s.pos2.y + r * std::sin(a)});
        }
        for (int k = 0; k <= n; k++) {  // round end at pos
            float a = base + PI / 2 + PI * k / n;
            p.push_back({s.pos.x + r * std::cos(a), s.pos.y + r * std::sin(a)});
        }
        return p;
    }
    case ShapeType::Polygon: {
        Polygon2 p;
        int n = std::max(3, std::min(s.sides, 64));
        float r = s.diameter / 2;
        for (int i = 0; i < n; i++) {
            float a = (s.rotation + 90.0f) * DEG2RAD + i * 2.0f * PI / n;
            p.push_back({s.pos.x + r * std::cos(a), s.pos.y + r * std::sin(a)});
        }
        return roundCorners(p, s.radius);
    }
    case ShapeType::Text:
    case ShapeType::Offset: {
        std::vector<Polygon2> loops = shapeLoops(s, {});
        return loops.empty() ? Polygon2{} : loops[0];
    }
    case ShapeType::Polyline:
        if (hasArcs(s)) return expandBulges(s.pts, s.bulges, shapeClosed(s));
        if (shapeClosed(s)) return roundCorners(s.pts, s.radius);
        return s.pts;
    }
    return {};
}

bool hasArcs(const Shape& s) {
    for (float b : s.bulges)
        if (std::fabs(b) > 1e-5f) return true;
    return false;
}

bool isMultiLoop(const Shape& s) { return s.type == ShapeType::Text || s.type == ShapeType::Offset; }

std::vector<Polygon2> shapeLoops(const Shape& s, const std::vector<Shape>& all) {
    if (s.type == ShapeType::Text) {
        std::vector<Polygon2> loops = textOutline(s.text, std::max(0.1f, s.h));
        float a = s.rotation * DEG2RAD, ca = std::cos(a), sa = std::sin(a);
        for (Polygon2& l : loops)
            for (Vector2& p : l) p = {s.pos.x + p.x * ca - p.y * sa, s.pos.y + p.x * sa + p.y * ca};
        return loops;
    }
    if (s.type == ShapeType::Offset) {
        const Shape* src = nullptr;
        for (const Shape& o : all)
            if (o.id == s.sourceShape) src = &o;
        if (!src || src->type == ShapeType::Offset || !shapeClosed(*src)) return {};
        manifold::Polygons polys;
        for (const Polygon2& l : shapeLoops(*src, all)) {
            manifold::SimplePolygon sp;
            for (Vector2 p : l) sp.push_back({p.x, p.y});
            polys.push_back(sp);
        }
        manifold::CrossSection cs(polys, manifold::CrossSection::FillRule::EvenOdd);
        cs = cs.Offset(s.w, manifold::CrossSection::JoinType::Round, 2.0, 64);
        std::vector<Polygon2> out;
        for (const auto& sp : cs.ToPolygons()) {
            Polygon2 p;
            for (auto v : sp) p.push_back({(float)v.x, (float)v.y});
            if (p.size() >= 3) out.push_back(p);
        }
        return out;
    }
    if (!shapeClosed(s) && s.type == ShapeType::Polyline) return {shapeOutline(s)};
    return {shapeOutline(s)};
}

void translateShape(Shape& s, Vector2 d) {
    s.pos  = Vector2Add(s.pos, d);
    s.pos2 = Vector2Add(s.pos2, d);
    for (Vector2& p : s.pts) p = Vector2Add(p, d);
}

Vector3 userAxis(int axis) {
    if (axis == 0) return {1, 0, 0};
    if (axis == 1) return {0, 0, -1};
    return {0, 1, 0};
}

std::vector<Vector2> shapeKeyPoints(const Shape& s) {
    switch (s.type) {
    case ShapeType::Rect:
        return {s.pos, {s.pos.x + s.w, s.pos.y}, {s.pos.x + s.w, s.pos.y + s.h}, {s.pos.x, s.pos.y + s.h},
                {s.pos.x + s.w / 2, s.pos.y + s.h / 2}};
    case ShapeType::Circle: return {s.pos};
    case ShapeType::Slot:   return {s.pos, s.pos2};
    case ShapeType::Text:   return {s.pos};
    case ShapeType::Offset: return {};
    case ShapeType::Polygon: {
        Shape t = s;
        t.radius = 0;
        std::vector<Vector2> pts = shapeOutline(t);
        pts.push_back(s.pos);
        return pts;
    }
    case ShapeType::Polyline: return s.pts;
    }
    return {};
}

// ---------------------------------------------------------------------------
// Document
// ---------------------------------------------------------------------------
int Document::indexOf(int id) const {
    for (size_t i = 0; i < features.size(); i++)
        if (features[i].id == id) return (int)i;
    return -1;
}

Feature* Document::find(int id) {
    int i = indexOf(id);
    return i >= 0 ? &features[i] : nullptr;
}

const Feature* Document::find(int id) const {
    int i = indexOf(id);
    return i >= 0 ? &features[i] : nullptr;
}

std::string Document::newName(FeatureType t) const {
    const char* base = t == FeatureType::Sketch ? "Sketch" : t == FeatureType::Extrude ? "Extrude"
                     : t == FeatureType::Revolve ? "Revolve" : t == FeatureType::Pattern ? "Pattern"
                     : t == FeatureType::Loft ? "Loft" : "Mirror";
    int n = 1;
    for (const Feature& f : features)
        if (f.type == t) n++;
    return std::string(base) + std::to_string(n);
}

static void capRange(const Feature& f, float& lo, float& hi) {
    float d = f.distance;
    if (f.symmetric) { lo = -std::fabs(d); hi = std::fabs(d); }
    else { lo = std::min(0.0f, d); hi = std::max(0.0f, d); }
}

int findCapFace(const Document& doc, Vector3 point, Vector3 normal, int& cap) {
    for (const Feature& f : doc.features) {
        if (f.type != FeatureType::Extrude) continue;
        const Feature* sk = doc.find(f.sketchId);
        if (!sk) continue;
        if (std::fabs(Vector3DotProduct(Vector3Normalize(normal), sk->plane.n)) < 0.999f) continue;
        float h = Vector3DotProduct(Vector3Subtract(point, sk->plane.origin), sk->plane.n);
        float lo, hi;
        capRange(f, lo, hi);
        if (std::fabs(h - hi) < 0.01f) { cap = 1; return f.id; }
        if (std::fabs(h - lo) < 0.01f) { cap = 0; return f.id; }
    }
    return -1;
}

void updateAttachedPlanes(Document& doc) {
    for (Feature& s : doc.features) {
        if (s.type != FeatureType::Sketch || s.attachFeature < 0) continue;
        const Feature* f = doc.find(s.attachFeature);
        if (!f || f->type != FeatureType::Extrude) continue;
        const Feature* base = doc.find(f->sketchId);
        if (!base) continue;
        float lo, hi;
        capRange(*f, lo, hi);
        Vector3 point = Vector3Add(base->plane.origin, Vector3Scale(base->plane.n, s.attachCap ? hi : lo));
        s.plane.origin = Vector3Scale(s.plane.n, Vector3DotProduct(point, s.plane.n) + s.planeOffset);
    }
}

bool regionFor(const Feature& sketch, int shapeId, Polygon2& outer, std::vector<Polygon2>& holes) {
    const Shape* target = nullptr;
    for (const Shape& s : sketch.shapes)
        if (s.id == shapeId) target = &s;
    if (!target || !shapeClosed(*target)) return false;
    holes.clear();
    if (target->type == ShapeType::Text) {
        // Text: all its loops, filled even-odd.
        std::vector<Polygon2> loops = shapeLoops(*target, sketch.shapes);
        if (loops.empty()) return false;
        outer = loops[0];
        holes.assign(loops.begin() + 1, loops.end());
        return true;
    }
    if (target->type == ShapeType::Offset) {
        // An offset behaves like any closed curve: whatever lies inside it (like the shape it came from) is a hole.
        std::vector<Polygon2> loops = shapeLoops(*target, sketch.shapes);
        if (loops.empty()) return false;
        size_t big = 0;
        for (size_t i = 1; i < loops.size(); i++)
            if (std::fabs(signedArea(loops[i])) > std::fabs(signedArea(loops[big]))) big = i;
        outer = loops[big];
        for (size_t i = 0; i < loops.size(); i++)
            if (i != big) holes.push_back(loops[i]);
    } else {
        outer = shapeOutline(*target);
    }
    // Shapes inside become holes; text inside becomes letter-shaped holes.
    std::vector<Polygon2> inside;
    std::vector<std::vector<Polygon2>> texts;
    for (const Shape& s : sketch.shapes) {
        if (s.id == shapeId || !shapeClosed(s)) continue;
        if (isMultiLoop(s)) {
            std::vector<Polygon2> loops = shapeLoops(s, sketch.shapes);
            bool all = !loops.empty();
            for (const Polygon2& l : loops)
                if (!polygonInsidePolygon(l, outer)) all = false;
            if (!all) continue;
            if (s.type == ShapeType::Offset && loops.size() == 1) inside.push_back(loops[0]);
            else texts.push_back(loops);
            continue;
        }
        Polygon2 o = shapeOutline(s);
        if (polygonInsidePolygon(o, outer)) inside.push_back(o);
    }
    for (size_t j = 0; j < inside.size(); j++) {
        bool nested = false;
        for (size_t k = 0; k < inside.size(); k++)
            if (k != j && polygonInsidePolygon(inside[j], inside[k])) nested = true;
        for (const Polygon2& h : holes)
            if (polygonInsidePolygon(inside[j], h)) nested = true;
        if (!nested) holes.push_back(inside[j]);
    }
    // Text sitting inside one of the holes is already cut away with it.
    for (const auto& loops : texts) {
        bool nested = false;
        for (const Polygon2& h : holes)
            if (polygonInsidePolygon(loops[0], h)) nested = true;
        if (!nested) holes.insert(holes.end(), loops.begin(), loops.end());
    }
    return outer.size() >= 3;
}

// ---------------------------------------------------------------------------
// Saving / loading (JSON)
// ---------------------------------------------------------------------------
static json vec3(Vector3 v) { return {v.x, v.y, v.z}; }
static json vec2(Vector2 v) { return {v.x, v.y}; }
static Vector3 toVec3(const json& j) { return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()}; }
static Vector2 toVec2(const json& j) { return {j[0].get<float>(), j[1].get<float>()}; }

std::string saveDocument(const Document& doc) {
    json root;
    root["app"]     = "ParametricCAD";
    root["version"] = 1;
    root["nextId"]  = doc.nextId;
    json feats = json::array();
    for (const Feature& f : doc.features) {
        json jf;
        jf["id"]     = f.id;
        jf["name"]   = f.name;
        jf["hidden"] = f.hidden;
        if (f.type == FeatureType::Sketch) {
            jf["type"]  = "sketch";
            jf["planeName"] = f.planeName;
            jf["planeOffset"] = f.planeOffset;
            jf["plane"] = {{"origin", vec3(f.plane.origin)}, {"u", vec3(f.plane.u)}, {"v", vec3(f.plane.v)}, {"n", vec3(f.plane.n)}};
            jf["nextShapeId"] = f.nextShapeId;
            jf["attachFeature"] = f.attachFeature;
            jf["attachCap"] = f.attachCap;
            json shapes = json::array();
            for (const Shape& s : f.shapes) {
                json js;
                js["id"] = s.id;
                const char* names[] = {"polyline", "rect", "circle", "slot", "polygon", "text", "offset"};
                js["type"] = names[(int)s.type];
                js["text"] = s.text;
                js["sourceShape"] = s.sourceShape;
                js["pos"] = vec2(s.pos);
                js["pos2"] = vec2(s.pos2);
                js["sides"] = s.sides;
                js["rotation"] = s.rotation;
                js["w"] = s.w; js["h"] = s.h; js["diameter"] = s.diameter; js["radius"] = s.radius;
                js["closed"] = s.closed;
                json pts = json::array();
                for (Vector2 p : s.pts) pts.push_back(vec2(p));
                js["pts"] = pts;
                if (hasArcs(s)) js["bulges"] = s.bulges;
                shapes.push_back(js);
            }
            jf["shapes"] = shapes;
        } else {
            jf["type"]      = f.type == FeatureType::Extrude ? "extrude" : f.type == FeatureType::Revolve ? "revolve"
                            : f.type == FeatureType::Pattern ? "pattern" : f.type == FeatureType::Loft ? "loft" : "mirror";
            jf["sketchId2"] = f.sketchId2;
            jf["shapeId2"]  = f.shapeId2;
            jf["taper"] = f.taper; jf["endEdge"] = f.endEdge; jf["endSize"] = f.endSize;
            jf["startEdge"] = f.startEdge; jf["startSize"] = f.startSize;
            jf["shell"] = f.shell; jf["wall"] = f.wall; jf["shellOpenEnd"] = f.shellOpenEnd;
            jf["sourceId"]  = f.sourceId;
            jf["circular"]  = f.circular;
            jf["count"]     = f.count;
            jf["spacing"]   = f.spacing;
            jf["direction"] = f.direction;
            jf["sketchId"]  = f.sketchId;
            jf["shapeId"]   = f.shapeId;
            jf["distance"]  = f.distance;
            jf["cut"]       = f.cut;
            jf["symmetric"] = f.symmetric;
            jf["axis"]      = f.axis;
            jf["angle"]     = f.angle;
        }
        feats.push_back(jf);
    }
    root["features"] = feats;
    return root.dump(2);
}

bool loadDocument(const std::string& text, Document& doc, std::string& error) {
    try {
        json root = json::parse(text);
        if (root.value("app", "") != "ParametricCAD") { error = "Not a ParametricCAD file"; return false; }
        Document d;
        d.nextId = root.value("nextId", 1);
        for (const json& jf : root.at("features")) {
            Feature f;
            f.id     = jf.at("id").get<int>();
            f.name   = jf.value("name", "");
            f.hidden = jf.value("hidden", false);
            std::string type = jf.at("type").get<std::string>();
            if (type == "sketch") {
                f.type = FeatureType::Sketch;
                f.planeName = jf.value("planeName", "");
                f.planeOffset = jf.value("planeOffset", 0.0f);
                const json& p = jf.at("plane");
                f.plane = {toVec3(p.at("origin")), toVec3(p.at("u")), toVec3(p.at("v")), toVec3(p.at("n"))};
                f.nextShapeId = jf.value("nextShapeId", 1);
                f.attachFeature = jf.value("attachFeature", -1);
                f.attachCap = jf.value("attachCap", 1);
                for (const json& js : jf.at("shapes")) {
                    Shape s;
                    s.id = js.at("id").get<int>();
                    std::string st = js.at("type").get<std::string>();
                    s.type = st == "rect" ? ShapeType::Rect : st == "circle" ? ShapeType::Circle
                           : st == "slot" ? ShapeType::Slot : st == "polygon" ? ShapeType::Polygon
                           : st == "text" ? ShapeType::Text : st == "offset" ? ShapeType::Offset : ShapeType::Polyline;
                    s.text = js.value("text", "");
                    s.sourceShape = js.value("sourceShape", -1);
                    s.pos = toVec2(js.at("pos"));
                    if (js.contains("pos2")) s.pos2 = toVec2(js.at("pos2"));
                    s.sides = js.value("sides", 6);
                    s.rotation = js.value("rotation", 0.0f);
                    s.w = js.value("w", 0.0f); s.h = js.value("h", 0.0f);
                    s.diameter = js.value("diameter", 0.0f); s.radius = js.value("radius", 0.0f);
                    s.closed = js.value("closed", false);
                    for (const json& p2 : js.at("pts")) s.pts.push_back(toVec2(p2));
                    if (js.contains("bulges")) s.bulges = js.at("bulges").get<std::vector<float>>();
                    f.shapes.push_back(s);
                }
            } else {
                f.type      = type == "revolve" ? FeatureType::Revolve : type == "pattern" ? FeatureType::Pattern
                            : type == "mirror" ? FeatureType::Mirror : type == "loft" ? FeatureType::Loft : FeatureType::Extrude;
                f.sketchId2 = jf.value("sketchId2", -1);
                f.shapeId2  = jf.value("shapeId2", -1);
                f.taper = jf.value("taper", 0.0f);
                f.endEdge = jf.value("endEdge", 0); f.endSize = jf.value("endSize", 2.0f);
                f.startEdge = jf.value("startEdge", 0); f.startSize = jf.value("startSize", 2.0f);
                f.shell = jf.value("shell", false); f.wall = jf.value("wall", 2.0f);
                f.shellOpenEnd = jf.value("shellOpenEnd", true);
                f.sourceId  = jf.value("sourceId", -1);
                f.circular  = jf.value("circular", false);
                f.count     = jf.value("count", 3);
                f.spacing   = jf.value("spacing", 20.0f);
                f.direction = jf.value("direction", 0);
                f.sketchId  = jf.value("sketchId", -1);
                f.shapeId   = jf.value("shapeId", -1);
                f.distance  = jf.value("distance", 10.0f);
                f.cut       = jf.value("cut", false);
                f.symmetric = jf.value("symmetric", false);
                f.axis      = jf.value("axis", 1);
                f.angle     = jf.value("angle", 360.0f);
            }
            d.features.push_back(f);
        }
        doc = d;
        return true;
    } catch (const std::exception& e) {
        error = std::string("Could not read file: ") + e.what();
        return false;
    }
}
