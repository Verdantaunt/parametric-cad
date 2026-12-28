#include "Parameters.h"
#include "Expr.h"
#include "Motion.h"
#include "SketchSolver.h"

#include "raymath.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <set>

const std::vector<UnitInfo> kUnits = {{"", "mm", 1}, {"cm", "cm", 10}, {"m", "m", 1000}, {"in", "in", 25.4}, {"ft", "ft", 304.8}, {"deg", "\xC2\xB0", 1}, {"none", "none", 1}};

static const UnitInfo& unitInfo(const std::string& unit) {
    for (const UnitInfo& u : kUnits) if (unit == u.id) return u;
    return kUnits[0];
}
double      unitSize(const std::string& unit) { return unitInfo(unit).mm; }
const char* unitLabel(const std::string& unit) { return unitInfo(unit).label; }
bool        unitIsLength(const std::string& unit) { return unit != "deg" && unit != "none"; }

// ---------------------------------------------------------------------------
// The numbers of a design and their names
// ---------------------------------------------------------------------------
namespace {

struct KeyInfo { const char* key; const char* label; const char* name; NumberKind kind; };
constexpr NumberKind L = NumberKind::Length, A = NumberKind::Angle, P = NumberKind::Plain;
const KeyInfo kFeatureKeys[] = {
    {"distance", "Distance", "distance", L}, {"distance2", "Distance, other way", "distance2", L}, {"startOffset", "Start offset", "start", L},
    {"angle", "Angle", "angle", A}, {"taper", "Taper angle", "taper", A}, {"twist", "Twist", "twist", A}, {"endScale", "Size at the end, %", "end", P},
    {"wrapRadius", "Wrap radius", "wrap", L}, {"knurl", "Grip depth", "grip", L}, {"pipeD", "Pipe diameter", "diameter", L}, {"pipeWall", "Pipe wall", "wall", L},
    {"thin", "Wall thickness", "thickness", L}, {"endSize", "Edges at the end", "end_edge", L}, {"startSize", "Edges at the start", "start_edge", L}, {"wall", "Wall", "wall", L},
    {"spacing", "Spacing", "spacing", L}, {"spacing2", "Row spacing", "row_spacing", L}, {"count", "Count", "count", P}, {"count2", "Rows", "rows", P},
    {"planeOffset", "Plane offset", "offset", L}, {"planeTilt", "Plane tilt", "tilt", A}, {"canvasWidth", "Picture width", "picture", L},
    {"holeDia", "Hole diameter", "diameter", L}, {"holeD2", "Head diameter", "head", L}, {"holeDepth2", "Head depth", "head_depth", L}, {"holeTip", "Drill point", "point", A},
    {"holeSink", "Countersink angle", "sink", A}, {"holeSkin", "Layer to print on", "layer", L}, {"pegD", "Peg width", "peg", L}, {"pegDeep", "Peg depth in each half", "peg_depth", L}, {"holeOff1", "From edge 1", "edge1", L}, {"holeOff2", "From edge 2", "edge2", L}, {"edgeSize", "Size", "size", L}, {"edgeSize2", "Size at the other side", "size2", L},
    {"offX", "Shift X", "shift_x", L}, {"offY", "Shift Y", "shift_y", L},
    {"moveX", "X distance", "x", L}, {"moveY", "Z distance", "z", L}, {"moveZ", "Y distance", "y", L},  // (the world has Y up, the user Z)
    {"turnX", "X angle", "x_angle", A}, {"turnY", "Z angle", "z_angle", A}, {"turnZ", "Y angle", "y_angle", A},
    {"pitch", "Pitch", "pitch", L}, {"clearance", "Clearance", "clearance", L}, {"coilTurns", "Turns", "turns", P}, {"coilWire", "Wire", "wire", L},
    {"sheetThickness", "Sheet thickness", "thickness", L}, {"bendRadius", "Bend radius", "bend_radius", L}, {"kFactor", "K-factor", "k", P},
    {"sheetWidth", "Width", "width", L}, {"widthOff1", "First offset", "offset1", L}, {"widthOff2", "Second offset", "offset2", L}, {"ownRadius", "Own bend radius", "bend_radius", L},
    {"loftPull1", "Strength at the start", "start", P}, {"loftPull2", "Strength at the end", "end", P},
    {"hemGap", "Gap in the hem", "gap", L}, {"cornerGap", "Gap in corners", "corner_gap", L}, {"reliefWidth", "Slot width", "slot_width", L}, {"reliefDepth", "Slot depth", "slot_depth", L}, {"cornerSize", "Corner hole", "corner_hole", L},
    {"motionMin", "Motion from", "from", L}, {"motionMax", "Motion to", "to", L}, {"hingeAngle", "Hinge angle", "angle", A}, {"linkRatio", "Link ratio", "ratio", P},
    {"tiltX", "Tilt X", "tilt_x", A}, {"tiltY", "Tilt Y", "tilt_y", A}, {"axesTurn", "Axes turned", "axes", A}, {"screwPitch", "Slides per turn", "pitch", L},
    {"wayMin0", "Second way, from", "from2", L}, {"wayMax0", "Second way, to", "to2", L}, {"wayMin1", "Third way, from", "from3", L}, {"wayMax1", "Third way, to", "to3", L}, {"scale", "Scale", "scale", P}, {"meshReduce", "Simplify", "simplify", L}};
const KeyInfo kShapeKeys[] = {
    {"x", "X", "x", L}, {"y", "Y", "y", L}, {"x2", "X of the end", "x2", L}, {"y2", "Y of the end", "y2", L}, {"w", "width", "width", L}, {"h", "height", "height", L},
    {"starInner", "inner size, %", "inner", P}, {"diameter", "diameter", "diameter", L}, {"radius", "corner radius", "radius", L}, {"rotation", "rotation", "rotation", A}};

const KeyInfo* keyInfo(bool ofShape, const std::string& key) {
    const std::string base = key.substr(0, key.find('@'));  // (the holes after the first)
    if (ofShape) { for (const KeyInfo& k : kShapeKeys) if (base == k.key) return &k; }
    else for (const KeyInfo& k : kFeatureKeys) if (base == k.key) return &k;
    return nullptr;
}

// Is this number of the step doing anything?
bool inUse(const Feature& f, const std::string& key, float v) {
    auto any = [&](std::initializer_list<const char*> keys) { return std::any_of(keys.begin(), keys.end(), [&](const char* k) { return key == k; }); };
    if (key == "twist" || key == "taper" || key == "startOffset" || key == "planeTilt" || key == "planeOffset" || key == "offX" || key == "offY") return v != 0;
    if (any({"moveX", "moveY", "moveZ", "turnX", "turnY", "turnZ"})) return v != 0;
    switch (f.type) {
    case FeatureType::Sketch: return key == "canvasWidth" && !f.canvasData.empty();
    case FeatureType::Extrude:
        if (key == "distance") return f.extent == 0;
        if (key == "distance2") return f.extent == 0 && f.twoSides;
        if (key == "endScale") return v != 100;
        if (any({"wrapRadius", "knurl", "thin"})) return v > 0;
        return (key == "endSize" && f.endEdge) || (key == "startSize" && f.startEdge) || (key == "wall" && f.shell);
    case FeatureType::Revolve: return key == "angle" || (key == "wall" && f.shell);
    case FeatureType::Pattern:
        if (key == "count") return true;
        if (key == "angle") return f.circular;
        if (key == "spacing") return !f.circular && !f.alongPath;
        return any({"count2", "spacing2"}) && f.count2 > 1 && !f.circular && !f.alongPath;
    case FeatureType::Hole:
        if (key == "distance") return !f.holeThrough;
        if (key == "holeDia" || key == "holeTip") return v > 0;
        if (key == "holeD2") return f.holeType != 0;
        if (key == "holeDepth2") return f.holeType == 1 || f.holeType == 3;
        if (key == "holeSkin") return v > 0;
        if (key == "holeSink") return f.holeType == 2;
        if (key.rfind("holeOff1", 0) == 0) return !f.edges.empty();
        if (key.rfind("holeOff2", 0) == 0) return f.edges.size() > 1;
        return holeThreaded(f) && any({"pitch", "clearance"});
    case FeatureType::Loft: return !f.loftClosed && ((key == "loftPull1" && f.loftStart) || (key == "loftPull2" && f.loftEnd));
    case FeatureType::Sweep: return any({"pipeD", "pipeWall"}) && v > 0;
    case FeatureType::EdgeFillet: return key == "edgeSize" || (key == "edgeSize2" && f.edgeTwo);
    case FeatureType::BodyShell: return key == "wall";
    case FeatureType::Move: return key == "angle" && v != 0;
    case FeatureType::Thread: return key == "pitch" || (key == "distance" && !f.threadFull) || (key == "clearance" && f.threadInside);
    case FeatureType::Joint:
        if (key == "distance" || key == "angle") return v != 0;
        if (key == "motionMin" || key == "motionMax") return f.motion != 0 && !(f.endless && f.motion != 2 && f.motion != 3);
        if (any({"wayMin0", "wayMax0"})) return dofCount(f) > 1 && !(f.motion == 4 && f.screwPitch != 0);
        if (any({"wayMin1", "wayMax1"})) return dofCount(f) > 2;
        if (any({"tiltX", "tiltY", "axesTurn", "screwPitch"})) return v != 0;
        return (key == "hingeAngle" && f.motion == 3) || (key == "linkRatio" && f.linkJoint >= 0);
    case FeatureType::Import:
        if (key == "canvasWidth" || key == "thin") return !f.canvasData.empty();
        if (key == "meshReduce") return v > 0;
        return (key == "scale" && v != 1) || (key == "angle" && v != 0);
    case FeatureType::FitGap: return key == "clearance";
    case FeatureType::Split: case FeatureType::PressPull: case FeatureType::Thicken: case FeatureType::Rib:
    case FeatureType::Emboss: case FeatureType::SplitFace: case FeatureType::ReplaceFace: case FeatureType::Web: case FeatureType::Bounding:
        if (f.type == FeatureType::Split && any({"pegD", "pegDeep", "clearance"})) return f.pegKind && f.combineOp == 0 && f.splitBy != 2;
        return key == "distance" && (f.splitBy != 2 || f.conId >= 0);  // (a drawing has no distance)
    case FeatureType::Scale: return key == "scale";
    case FeatureType::Coil: return any({"pitch", "coilTurns", "coilWire"});
    case FeatureType::SheetMetal:
        if (key == "distance") return f.contour;
        if (key == "cornerGap") return v >= 0;
        if (any({"reliefWidth", "reliefDepth"})) return f.cornerGap >= 0 && f.reliefKind != 0;
        if (key == "cornerSize") return f.cornerGap >= 0 && f.cornerKind != 0;
        return any({"bendRadius", "kFactor"}) || (key == "sheetThickness" && !f.convert);
    case FeatureType::Flange:
        if (key == "distance") return f.hem < 3 && f.sketchId < 0;
        if (key == "angle") return !f.hem && f.sketchId < 0;
        if (key == "hemGap") return f.hem > 1;
        if (key == "sheetWidth") return f.widthKind == 1;
        if (any({"widthOff1", "widthOff2"})) return f.widthKind == 2;
        return key == "ownRadius" && !f.hem && v >= 0;
    case FeatureType::Bend: return key == "angle" || (key == "ownRadius" && v >= 0);
    case FeatureType::Draft: return key == "angle";
    case FeatureType::Construct: return (key == "distance" && f.conKind == ConKind::OffsetPlane) || (key == "angle" && (f.conKind == ConKind::AnglePlane || f.conKind == ConKind::TangentPlane));
    default: return false;
    }
}

bool inUse(const Feature& sk, const Shape& s, const std::string& key, float v) {
    if (!s.link.empty()) return false;  // it lies where the part is
    if (key.rfind("len", 0) == 0 || key.rfind("ang", 0) == 0) return true;
    // a dimension of the sketch says it already
    auto ruled = [&](bool round, int side) {
        return std::any_of(sk.rules.begin(), sk.rules.end(), [&](const SketchRule& r) {
            if (r.driven || r.refs.size() != 1 || r.refs[0].shape != s.id) return false;
            return round ? r.type == RuleType::Diameter || r.type == RuleType::Radius : r.type == RuleType::Distance && r.refs[0].kind == RefKind::Line && r.refs[0].index % 2 == side;
        });
    };
    if (key == "radius" || key == "rotation" || key == "starInner") return v != 0;
    switch (s.type) {
    case ShapeType::Rect: return (key == "w" && !ruled(false, 0)) || (key == "h" && !ruled(false, 1));
    case ShapeType::Ellipse: return key == "w" || key == "h";
    case ShapeType::Circle: case ShapeType::Slot: case ShapeType::Polygon: return key == "diameter" && !ruled(true, 0);
    case ShapeType::Text: return key == "h";
    case ShapeType::Offset: case ShapeType::Gear: return key == "w";
    default: return false;
    }
}

const char* shapeLabel(const Shape& s, const std::string& key) {  // where it is called something else than in the list above
    if (s.type == ShapeType::Offset && key == "w") return "distance";
    if (s.type == ShapeType::Slot && key == "diameter") return "width";
    if (s.type == ShapeType::Gear && key == "w") return "module";
    return nullptr;
}

std::string wordOf(const std::string& name) {  // a step's name as the start of a number's name
    std::string out;
    for (size_t i = 0; i < name.size(); i++) {
        const unsigned char c = (unsigned char)name[i];
        if (std::isalnum(c) || c == '_' || c >= 0x80) out += (char)c;
    }
    if (!isValidName(out)) out = isValidName("n" + out) ? "n" + out : "step";
    return out;
}

const std::string* find(const std::map<std::string, std::string>& m, const std::string& key) {
    auto it = m.find(key);
    return it == m.end() ? nullptr : &it->second;
}

// The step's whole numbers, which visitNumbers can't give
void visitCounts(Feature& f, const std::function<void(const std::string& key, int& v)>& fn) {
    if (f.type != FeatureType::Pattern) return;
    fn("count", f.count);
    fn("count2", f.count2);
}

int* countAt(Document& doc, const NumberInfo& n) {
    if (n.feature < 0 || n.feature >= (int)doc.features.size() || !n.whole) return nullptr;
    int* out = nullptr;
    visitCounts(doc.features[n.feature], [&](const std::string& k, int& v) { if (k == n.key) out = &v; });
    return out;
}

template <class F> void eachFormula(Document& doc, const F& fn) {
    for (Feature& f : doc.features) {
        for (auto& [k, e] : f.exprs) fn(e);
        for (Shape& s : f.shapes) for (auto& [k, e] : s.exprs) fn(e);
        for (SketchRule& r : f.rules) for (auto& [k, e] : r.exprs) fn(e);
    }
}

std::map<std::string, std::string>* formulasOf(Document& doc, const NumberInfo& n) {
    if (n.feature < 0 || n.feature >= (int)doc.features.size()) return nullptr;
    Feature& f = doc.features[n.feature];
    if (n.rule >= 0) return n.rule < (int)f.rules.size() ? &f.rules[n.rule].exprs : nullptr;
    if (n.shape >= 0) return n.shape < (int)f.shapes.size() ? &f.shapes[n.shape].exprs : nullptr;
    return &f.exprs;
}

std::string* keepName(Document& doc, const NumberInfo& n) {
    if (n.feature < 0 || n.feature >= (int)doc.features.size()) return nullptr;
    Feature& f = doc.features[n.feature];
    if (n.rule >= 0) return n.rule < (int)f.rules.size() ? &f.rules[n.rule].name : nullptr;
    if (n.shape >= 0) return n.shape < (int)f.shapes.size() ? &f.shapes[n.shape].numberNames[n.key] : nullptr;
    return &f.numberNames[n.key];
}

}  // namespace

std::vector<NumberInfo> documentNumbers(const Document& given) {
    Document& doc = const_cast<Document&>(given);  // (the visitors want one that can be changed; nothing is)
    std::vector<NumberInfo> out;
    std::set<std::string> taken;
    for (const Param& p : doc.params) taken.insert(p.name);
    auto add = [&](NumberInfo n, const std::string* own, const std::string* expr, const std::string& start, const char* end) {
        if (own && !own->empty() && taken.insert(*own).second) { n.name = *own; n.named = true; }
        else n.name = start + "_" + end;
        if (expr) n.expr = *expr;
        out.push_back(std::move(n));
    };
    for (size_t i = 0; i < doc.features.size(); i++) {
        Feature& f = doc.features[i];
        const std::string start = wordOf(f.name);
        auto ofFeature = [&](const std::string& k, float v, bool whole) {
            const std::string *own = find(f.numberNames, k), *expr = find(f.exprs, k);
            if (!own && !expr && !inUse(f, k, v)) return;
            const KeyInfo* info = keyInfo(false, k);
            NumberInfo n;
            n.feature = (int)i;
            n.key     = k;
            n.label   = info ? info->label : k;
            n.kind    = info ? info->kind : L;
            if (f.type == FeatureType::EdgeFillet) n.label = f.edgeChamfer ? "Distance" : "Radius";
            if (k.rfind("motion", 0) == 0) n.kind = f.motion == 2 ? L : A;
            if (k.rfind("way", 0) == 0) n.kind = f.motion == 7 ? A : L;
            if (const size_t at = k.find('@'); at != std::string::npos)
                for (int h = 1; h < holeCount(f); h++) if (k.substr(at + 1) == std::to_string(holeShape(f, h))) n.label = "Hole " + std::to_string(h + 1) + ", " + n.label;
            n.whole = whole;
            const bool flip = shownFlipped(f, k);
            n.value = flip ? flipped(v) : v;
            const std::string turned = expr && flip ? flippedFormula(*expr) : "";
            add(n, own, expr && flip ? &turned : expr, start, info ? info->name : "value");
        };
        visitNumbers(f, [&](const std::string& k, float& v) { ofFeature(k, v, false); });
        visitCounts(f, [&](const std::string& k, int& v) { ofFeature(k, (float)v, true); });
        for (size_t k = 0; k < f.shapes.size(); k++) {
            Shape& s = f.shapes[k];
            visitNumbers(s, [&](const std::string& key, float& v) {
                const std::string *own = find(s.numberNames, key), *expr = find(s.exprs, key);
                if (!own && !expr && !inUse(f, s, key, v)) return;
                const KeyInfo* info = keyInfo(true, key);
                NumberInfo n;
                n.feature = (int)i;
                n.shape   = (int)k;
                n.key     = key;
                n.kind    = info ? info->kind : key.rfind("ang", 0) == 0 ? A : L;
                n.value   = v;
                const char* other = shapeLabel(s, key);
                std::string what = other ? other : info ? info->label : "", end = other ? other : info ? info->name : "value";
                if (int at = 0; !info) {  // a side or point of a line
                    char axis = 0;
                    if (std::sscanf(key.c_str(), "len%d", &at) == 1) { what = "side " + std::to_string(at + 1); end = "side" + std::to_string(at + 1); }
                    else if (std::sscanf(key.c_str(), "ang%d", &at) == 1) { what = "corner " + std::to_string(at + 1); end = "corner" + std::to_string(at + 1); }
                    else if (std::sscanf(key.c_str(), "p%d%c", &at, &axis) == 2) { what = "point " + std::to_string(at + 1) + " " + (char)std::toupper(axis); end = "point" + std::to_string(at + 1) + axis; }
                }
                n.label = std::string(shapeTypeName(s.type)) + " " + what;
                add(n, own, expr, start, end.c_str());
            });
        }
        for (size_t k = 0; k < f.rules.size(); k++) {
            const SketchRule& r = f.rules[k];
            if (!ruleHasValue(r.type)) continue;
            NumberInfo n;
            n.feature  = (int)i;
            n.rule     = (int)k;
            n.key      = "value";
            n.label    = ruleName(r.type);
            n.kind     = r.type == RuleType::Angle ? A : L;
            n.measured = r.driven;
            n.value    = r.value;
            const char* end = r.type == RuleType::Angle ? "angle" : r.type == RuleType::Diameter ? "diameter" : r.type == RuleType::Radius ? "radius" : "dimension";
            add(n, &r.name, find(r.exprs, "value"), start, end);
        }
    }
    for (NumberInfo& n : out) {  // the ones that nobody named: a number behind it when there are more of them
        if (n.named) continue;
        std::string name = n.name;
        for (int k = 2; !taken.insert(name).second; k++) name = n.name + std::to_string(k);
        n.name = name;
    }
    return out;
}

float* numberAt(Document& doc, const NumberInfo& n) {
    if (n.whole || n.feature < 0 || n.feature >= (int)doc.features.size()) return nullptr;
    Feature& f = doc.features[n.feature];
    if (n.rule >= 0) return n.rule < (int)f.rules.size() ? &f.rules[n.rule].value : nullptr;
    float* out = nullptr;
    const NumberVisitor look = [&](const std::string& k, float& v) { if (k == n.key) out = &v; };
    if (n.shape < 0) visitNumbers(f, look);
    else if (n.shape < (int)f.shapes.size()) visitNumbers(f.shapes[n.shape], look);
    return out;
}

std::string numberName(const Document& doc, const float* p) {
    for (const NumberInfo& n : documentNumbers(doc)) if (n.named && numberAt(const_cast<Document&>(doc), n) == p) return n.name;
    return "";
}

void setNumberName(Document& doc, const float* p, const std::string& name) {
    for (const NumberInfo& n : documentNumbers(doc)) if (numberAt(doc, n) == p) { nameNumber(doc, n, name); return; }
}

bool nameTaken(const Document& doc, const std::string& name) {
    for (const Param& p : doc.params) if (p.name == name) return true;
    for (const NumberInfo& n : documentNumbers(doc)) if (n.name == name) return true;
    return false;
}

void renameInFormulas(Document& doc, const std::string& from, const std::string& to) {
    for (Param& p : doc.params) p.expr = replaceName(p.expr, from, to);
    eachFormula(doc, [&](std::string& e) { e = replaceName(e, from, to); });
    for (Variant& v : doc.variants) {  // the design table: same column under its new name
        for (auto& [k, e] : v.values) e = replaceName(e, from, to);
        if (auto it = v.values.find(from); it != v.values.end()) { std::string e = it->second; v.values.erase(it); v.values[to] = e; }
    }
}

int usesOf(const Document& doc, const std::string& name) {
    int n = 0;
    auto count = [&](const std::string& e) {
        const std::vector<std::string> all = namesIn(e);
        n += std::find(all.begin(), all.end(), name) != all.end();
    };
    for (const Param& p : doc.params) count(p.expr);
    eachFormula(const_cast<Document&>(doc), [&](const std::string& e) { count(e); });
    return n;
}

std::string nameNumber(Document& doc, const NumberInfo& n, const std::string& name) {
    if (name == n.name) return "";
    if (!isValidName(name)) return "A name starts with a letter and has only letters, digits and _";
    if (nameTaken(doc, name)) return "Something else is called " + name + " already";
    std::string* slot = keepName(doc, n);
    if (!slot) return "That number is gone";
    *slot = name;
    renameInFormulas(doc, n.name, name);
    return "";
}

std::string setNumber(Document& doc, const NumberInfo& n, const std::string& text) {
    if (n.measured) return "This dimension only shows what the sketch comes to. Let it steer first (right-click it in the sketch)";
    auto* formulas = formulasOf(doc, n);
    float* at = numberAt(doc, n);
    int*   count = countAt(doc, n);
    if (!formulas || (!at && !count)) return "That number is gone";
    double v = 0, alone;
    std::string error, no;
    if (!evalWithParams(doc, text, v, error, at)) return error;
    const bool plain = evalExpr(text, NameLookup{}, alone, no);
    if (n.feature < (int)doc.features.size() && n.shape < 0 && n.rule < 0 && shownFlipped(doc.features[n.feature], n.key)) {
        v = -v;
        if (!plain) (*formulas)[n.key] = flippedFormula(text);
    } else if (!plain) (*formulas)[n.key] = text;
    if (plain) formulas->erase(n.key);
    if (count) *count = std::clamp((int)std::lround(v), 1, 1000);
    if (!at) return "";
    if (Feature& f = doc.features[n.feature]; n.shape >= 0) {
        Shape& s = f.shapes[n.shape];
        const float w = s.w, h = s.h, d = s.diameter;
        *at = (float)v;
        sizeChanged(s, w, h, d);
    } else if (f.type == FeatureType::Sketch && n.key == "planeOffset") {
        f.plane.origin = Vector3Add(f.plane.origin, Vector3Scale(f.plane.n, (float)v - *at));
        *at = (float)v;
    } else if (f.type == FeatureType::Sketch && n.key == "planeTilt") {
        tiltPlane(f.plane, (float)v - *at);
        *at = (float)v;
    } else *at = (float)v;
    return "";
}

// ---------------------------------------------------------------------------
// Working them out
// ---------------------------------------------------------------------------
namespace {

// Answers names in formulas. What a name stands for is worked out when somebody asks for it, so the order doesn't matter.
class Values {
public:
    explicit Values(Document& d) : m_doc(d) {
        for (size_t i = 0; i < d.params.size(); i++) m_params.insert({d.params[i].name, (int)i});  // (the first with that name counts)
    }

    bool lookup(const std::string& name, Quantity& out) {
        if (auto it = m_params.find(name); it != m_params.end()) {
            const Param& p = m_doc.params[it->second];
            if (!param(it->second)) { if (m_why.empty()) m_why = name + " has a problem: " + p.error; return false; }
            out = {p.value, unitIsLength(p.unit) ? 1.0f : 0.0f};
            return true;
        }
        numbers();
        auto it = m_byName.find(name);
        return it != m_byName.end() && number(it->second, out);
    }

    // Work out parameter i. False: it has an error.
    bool param(int i) {
        Param& p = m_doc.params[i];
        const std::string mark = "p" + std::to_string(i);
        if (m_done.count(mark)) return p.error.empty();
        if (!m_open.insert(mark).second) { m_why = "It goes round in a circle: " + p.name + " needs itself"; return false; }
        double v = 0;
        std::string error;
        if (!isValidName(p.name)) error = "Name must start with a letter (letters, digits, _)";
        else if (m_params[p.name] != i) error = "Another parameter has this name";
        else eval(p.expr, unitSize(p.unit), v, error);
        m_open.erase(mark);
        m_done.insert(mark);
        p.error = error;
        if (error.empty()) p.value = v;
        return error.empty();
    }

    bool eval(const std::string& text, double unit, double& v, std::string& error) {
        m_why.clear();
        if (evalExpr(text, [this](const std::string& name, Quantity& q) { return lookup(name, q); }, unit, v, error)) return true;
        if (!m_why.empty()) error = m_why;  // (better than "unknown name")
        return false;
    }

    void forbid(const float* p) {  // the number that the formula is for
        numbers();
        for (size_t i = 0; i < m_list.size(); i++) if (numberAt(m_doc, m_list[i]) == p) m_open.insert("n" + std::to_string(i));
    }

    // Names that are used from now on stay what they are
    void keepNames() {
        std::set<std::string> used;
        auto look = [&](const std::string& e) { for (const std::string& n : namesIn(e)) if (!m_params.count(n)) used.insert(n); };
        for (const Param& p : m_doc.params) look(p.expr);
        eachFormula(m_doc, look);
        if (used.empty()) return;
        numbers();
        for (NumberInfo& n : m_list)
            if (!n.named && used.count(n.name))
                if (std::string* slot = keepName(m_doc, n)) { *slot = n.name; n.named = true; }
    }

    // A number that was used got another value after that (the sketch solver moved it): everything once more
    bool settled(std::string& moved) const {
        for (const auto& [i, was] : m_used)
            if (const float* now = numberAt(m_doc, m_list[i]); now && std::fabs(*now - was) > std::max(1e-4f, std::fabs(was) * 1e-5f)) { moved = m_list[i].name; return false; }
        return true;
    }

private:
    void numbers() {
        if (m_listed) return;
        m_listed = true;
        m_list = documentNumbers(m_doc);
        for (size_t i = 0; i < m_list.size(); i++) m_byName.insert({m_list[i].name, (int)i});
    }

    bool number(int i, Quantity& out) {
        const NumberInfo& n = m_list[i];
        const std::string mark = "n" + std::to_string(i);
        out.dim = n.kind == NumberKind::Length ? 1.0f : 0.0f;
        if (m_open.count(mark)) { m_why = "It goes round in a circle: " + n.name + " needs itself"; return false; }
        if (!n.expr.empty() && !n.measured) {  // it has a formula of its own
            m_open.insert(mark);
            std::string error;
            const bool ok = eval(n.expr, 1, out.value, error);
            m_open.erase(mark);
            if (!ok) { m_why = error; return false; }
            if (n.whole) out.value = std::clamp(std::round(out.value), 1.0, 1000.0);
            return true;
        }
        if (n.whole) { out.value = n.value; return true; }
        const float* p = numberAt(m_doc, n);
        if (!p) return false;
        m_used[i] = *p;
        const bool flip = n.shape < 0 && n.rule < 0 && shownFlipped(m_doc.features[n.feature], n.key);
        out.value = flip ? flipped(*p) : *p;
        return true;
    }

    Document& m_doc;
    std::map<std::string, int> m_params, m_byName;
    bool m_listed = false;
    std::vector<NumberInfo> m_list;
    std::set<std::string> m_open, m_done;  // being worked out, and worked out
    std::map<int, float> m_used;
    std::string m_why;
};

std::string applyOnce(Document& doc, Values& values) {
    std::string first;
    for (size_t i = 0; i < doc.params.size(); i++)
        if (!values.param((int)i) && first.empty()) first = doc.params[i].name + ": " + doc.params[i].error;
    auto work = [&](std::map<std::string, std::string>& exprs, const std::string& key, double& v) {
        auto it = exprs.find(key);
        if (it == exprs.end()) return false;
        std::string err;
        if (values.eval(it->second, 1, v, err)) return true;
        if (first.empty()) first = it->second + ": " + err;
        return false;
    };
    auto apply = [&](std::map<std::string, std::string>& exprs, const std::string& key, float& v) { if (double r; work(exprs, key, r)) v = (float)r; };
    for (Feature& f : doc.features) {
        if (!f.exprs.empty()) {
            float oldOffset = f.planeOffset, oldTilt = f.planeTilt;
            visitNumbers(f, [&](const std::string& k, float& v) { apply(f.exprs, k, v); });
            visitCounts(f, [&](const std::string& k, int& v) { if (double r; work(f.exprs, k, r)) v = (int)std::clamp(std::round(r), 1.0, 1000.0); });
            if (f.type == FeatureType::Sketch && f.planeOffset != oldOffset)
                f.plane.origin = Vector3Add(f.plane.origin, Vector3Scale(f.plane.n, f.planeOffset - oldOffset));
            if (f.type == FeatureType::Sketch && f.planeTilt != oldTilt) tiltPlane(f.plane, f.planeTilt - oldTilt);
        }
        for (Shape& s : f.shapes) {
            if (!s.exprs.empty()) {
                const float w = s.w, h = s.h, d = s.diameter;
                visitNumbers(s, [&](const std::string& k, float& v) { apply(s.exprs, k, v); });
                sizeChanged(s, w, h, d);
            }
            if (!s.cons.empty() && !solveConstraints(s) && first.empty())
                first = f.name + ": its constraints can't all be met";
        }
        if (f.type == FeatureType::Sketch && !f.dims.empty()) applySketchDims(f);
        if (f.type == FeatureType::Sketch && !f.rules.empty()) {
            for (SketchRule& r : f.rules) apply(r.exprs, "value", r.value);
            if (!solveSketchRules(f) && first.empty()) first = f.name + ": its constraints can't all be met";
            measureDriven(f);
        }
    }
    return first;
}

// A copy of a step or shape has the same names as the original: they belong to the first one
void dropDoubleNames(Document& doc) {
    std::set<std::string> seen;
    for (const Param& p : doc.params) seen.insert(p.name);
    auto clean = [&](std::map<std::string, std::string>& names) {
        for (auto it = names.begin(); it != names.end();) it = it->second.empty() || !seen.insert(it->second).second ? names.erase(it) : std::next(it);
    };
    for (Feature& f : doc.features) {
        clean(f.numberNames);
        for (Shape& s : f.shapes) clean(s.numberNames);
        for (SketchRule& r : f.rules) if (!r.name.empty() && !seen.insert(r.name).second) r.name.clear();
    }
}

}  // namespace

bool evalWithParams(const Document& doc, const std::string& text, double& out, std::string& error, const float* self) {
    Document& d = const_cast<Document&>(doc);
    // The parameters are worked out already: only their values are needed
    bool ofNumbers = false;
    for (const std::string& n : namesIn(text)) ofNumbers |= std::none_of(doc.params.begin(), doc.params.end(), [&](const Param& p) { return p.name == n; });
    if (!ofNumbers && !self) {
        return evalExpr(text, [&](const std::string& name, Quantity& q) {
            for (const Param& p : doc.params)
                if (p.name == name && p.error.empty()) { q = {p.value, unitIsLength(p.unit) ? 1.0f : 0.0f}; return true; }
            return false;
        }, 1, out, error);
    }
    Document copy;  // (working out a parameter writes in it)
    copy.params = doc.params;
    copy.features.swap(d.features);  // lent, not copied: the addresses of the numbers stay the same
    bool ok;
    {
        Values own(copy);
        if (self) own.forbid(self);
        ok = own.eval(text, 1, out, error);
    }
    copy.features.swap(d.features);
    return ok;
}

std::string applyParameters(Document& doc) {
    dropDoubleNames(doc);
    std::string first, moved;
    for (int round = 0; round < 8; round++) {
        Values values(doc);
        if (round == 0) values.keepNames();
        first = applyOnce(doc, values);
        if (values.settled(moved)) return first;
    }
    return first.empty() ? "The formulas that use " + moved + " change it again every time" : first;
}

void dropGoneNumbers(const Document& before, Document& now) {
    std::map<std::string, float> gone;  // name -> its last value
    for (const NumberInfo& n : documentNumbers(before)) if (n.named) gone[n.name] = n.value;
    for (const Param& p : before.params) gone[p.name] = (float)p.value;
    if (gone.empty()) return;
    for (const Param& p : now.params) gone.erase(p.name);
    for (const NumberInfo& n : documentNumbers(now)) gone.erase(n.name);
    if (gone.empty()) return;
    auto uses = [&](const std::string& e) { const auto names = namesIn(e); return std::any_of(names.begin(), names.end(), [&](const std::string& n) { return gone.count(n) > 0; }); };
    auto drop = [&](std::map<std::string, std::string>& exprs) { for (auto it = exprs.begin(); it != exprs.end();) it = uses(it->second) ? exprs.erase(it) : std::next(it); };
    auto plain = [](const Param& p) {
        char text[32];
        std::snprintf(text, sizeof text, "%.6g", p.value / unitSize(p.unit));
        return std::string(text);
    };
    for (Param& p : now.params)
        if (uses(p.expr)) p.expr = plain(p);
    for (size_t i = 0; i < now.variants.size() && i < before.variants.size(); i++) {  // each with what it was in that variant
        auto& values = now.variants[i].values;
        if (std::none_of(values.begin(), values.end(), [&](const auto& v) { return uses(v.second); })) continue;
        Document then = before;
        useVariant(then, (int)i);
        applyParameters(then);
        for (const Param& p : then.params)
            if (auto it = values.find(p.name); it != values.end() && uses(it->second)) it->second = plain(p);
    }
    for (Feature& f : now.features) {
        drop(f.exprs);
        for (Shape& s : f.shapes) drop(s.exprs);
        for (SketchRule& r : f.rules) drop(r.exprs);
    }
}
