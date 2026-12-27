// Checks for dimensions with names, formulas that use each other, and units. The answers are worked out by hand.
#include "Check.h"
#include "Expr.h"
#include "Measure.h"
#include "Modeler.h"
#include "Parameters.h"
#include "SketchLines.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>

namespace {

int s_failures = 0;

void report(const std::string& wrong, const std::string& name, const std::string& fine) {
    std::printf("%s %-24s %s\n", wrong.empty() ? "ok  " : "FAIL", name.c_str(), wrong.empty() ? fine.c_str() : ("wrong:" + wrong).c_str());
    if (!wrong.empty()) s_failures++;
}

bool is(double a, double b) { return std::fabs(a - b) < 2e-3; }

// Sketch1: a rectangle 40 x 20, Extrude1: 10 high
Document plate() {
    Document doc;
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1";
    Shape s;
    s.id = sk.nextShapeId++; s.type = ShapeType::Rect; s.w = 40; s.h = 20;
    sk.shapes.push_back(s);
    doc.features.push_back(sk);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = sk.id; e.shapeId = 1; e.distance = 10;
    doc.features.push_back(e);
    return doc;
}

const NumberInfo* called(const std::vector<NumberInfo>& all, const std::string& name) {
    for (const NumberInfo& n : all) if (n.name == name) return &n;
    return nullptr;
}

std::string set(Document& doc, const std::string& name, const std::string& text) {
    const auto all = documentNumbers(doc);
    const NumberInfo* n = called(all, name);
    if (!n) return "no " + name;
    const std::string why = setNumber(doc, *n, text);
    return why.empty() ? applyParameters(doc) : why;
}

Document reopened(const Document& doc) {
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    applyParameters(back);
    return back;
}

void names() {
    std::string wrong;
    Document doc = plate();
    const std::string plain = saveDocument(doc);
    applyParameters(doc);
    if (saveDocument(doc) != plain) wrong += " a part without formulas is saved another way,";
    if (!set(doc, "Extrude1_distance", "Sketch1_width / 4 + 1").empty() || !is(doc.features[1].distance, 11)) wrong += " height from width,";
    if (!set(doc, "Sketch1_width", "60").empty() || !is(doc.features[1].distance, 16)) wrong += " the height did not follow,";
    // the step gets another name: the number keeps the one that is used, also in the file
    doc.features[0].name = "Outline";
    Document back = reopened(doc);
    if (!set(back, "Sketch1_width", "80").empty() || !is(back.features[1].distance, 21)) wrong += " after another name and saving,";
    if (!called(documentNumbers(back), "Outline_height")) wrong += " the unused one has its old name,";
    // a name of one's own
    const auto all = documentNumbers(back);
    if (!nameNumber(back, *called(all, "Sketch1_width"), "br\xC3\xA6t").empty() || back.features[1].exprs["distance"] != "br\xC3\xA6t / 4 + 1" || !applyParameters(back).empty()) wrong += " renamed,";
    if (nameNumber(back, *called(all, "Extrude1_distance"), "br\xC3\xA6t").empty()) wrong += " two with one name,";
    if (nameNumber(back, *called(all, "Extrude1_distance"), "2a").empty()) wrong += " a bad name,";
    // the one that is used goes away: what it gave stays
    const Document before = back;
    deleteStep(back, back.features[0].id);
    for (Feature& f : back.features) if (!f.exprs.empty()) wrong += " a formula without its number,";
    Document less = before;
    less.features[0].shapes.clear();
    dropGoneNumbers(before, less);
    if (!less.features[1].exprs.empty() || !is(less.features[1].distance, 21)) wrong += " value after deleting,";
    // the rectangle becomes single lines: its width is a dimension now, with the same name
    Document lines = before;
    loosen(lines.features[0], 1);
    dropGoneNumbers(before, lines);
    if (!set(lines, "br\xC3\xA6t", "100").empty() || !is(lines.features[1].distance, 26)) wrong += " a rectangle that became lines,";
    // a copy has numbers of its own
    Document twice = before;
    addCopies(twice.features[0], {before.features[0].shapes[0]}, {});
    if (!twice.features[0].shapes.back().numberNames.empty()) wrong += " a copy with the same name,";
    report(wrong, "param-names", "one dimension uses another, under its own name, also after saving");
}

void circles() {
    std::string wrong;
    Document doc = plate();
    set(doc, "Extrude1_distance", "Sketch1_width / 4");
    if (set(doc, "Sketch1_width", "Extrude1_distance * 2").find("circle") == std::string::npos) wrong += " two that need each other,";
    if (!is(doc.features[0].shapes[0].w, 40) || doc.features[0].shapes[0].exprs.count("w")) wrong += " it was kept,";
    if (set(doc, "Sketch1_width", "Sketch1_width + 1").find("circle") == std::string::npos) wrong += " one that needs itself,";
    // parameters in any order, and in a circle
    doc.params.resize(2);
    doc.params[0].name = "a"; doc.params[0].expr = "b * 2";
    doc.params[1].name = "b"; doc.params[1].expr = "Extrude1_distance + 1";
    if (!applyParameters(doc).empty() || !is(doc.params[0].value, 22)) wrong += " a parameter before the one it uses,";
    doc.params[1].expr = "a";
    if (applyParameters(doc).find("circle") == std::string::npos) wrong += " parameters in a circle,";
    report(wrong, "param-circles", "said, and nothing is changed; the order doesn't matter");
}

void units() {
    std::string wrong;
    Document doc = plate();
    auto param = [&](const char* name, const char* expr, const char* unit) { Param p; p.name = name; p.expr = expr; p.unit = unit; p.comment = "why"; doc.params.push_back(p); };
    param("wall", "2", "cm");
    param("more", "wall + 1", "in");       // 20 + 25.4
    param("twice", "wall * 2", "in");      // 40
    param("count", "3", "none");
    param("all", "count * wall + 1", "");  // 61
    param("mixed", "5 mm + 1", "cm");      // 15
    const std::string problem = applyParameters(doc);
    const double want[] = {20, 45.4, 40, 3, 61, 15};
    for (int i = 0; i < 6; i++) if (!is(doc.params[i].value, want[i])) wrong += " " + doc.params[i].name + " is " + std::to_string(doc.params[i].value) + ",";
    if (!problem.empty()) wrong += " " + problem;
    if (!set(doc, "Extrude1_distance", "wall + 1").empty() || !is(doc.features[1].distance, 21)) wrong += " used in a dimension,";
    const Document back = reopened(doc);
    if (back.params.size() != 6 || back.params[1].unit != "in" || back.params[1].comment != "why" || !is(back.params[1].value, 45.4) || !is(back.features[1].distance, 21)) wrong += " after saving,";
    report(wrong, "param-units", "cm, inches, plain numbers, comments");
}

void counts() {
    std::string wrong;
    Document doc = plate();
    Feature p;
    p.id = doc.nextId++; p.type = FeatureType::Pattern; p.name = "Pattern1"; p.sourceId = doc.features[1].id; p.count = 2; p.spacing = 50;
    doc.features.push_back(p);
    if (!set(doc, "Pattern1_count", "Sketch1_width / 10 + 0.2").empty() || doc.features[2].count != 4) wrong += " the number of copies,";
    if (!set(doc, "Pattern1_spacing", "Sketch1_width + 10").empty()) wrong += " the spacing,";
    const BuildResult r = buildModel(doc);
    for (const std::string& why : r.errors) if (!why.empty()) wrong += " " + why + ",";
    if (!is((r.boundsMax.x - r.boundsMin.x) / 10, 19)) wrong += " the part is " + std::to_string(r.boundsMax.x - r.boundsMin.x) + " long,";
    if (reopened(doc).features[2].exprs.size() != 2) wrong += " after saving,";
    report(wrong, "param-counts", "four copies, one for every 10 mm");
}

// Groups in the timeline: a row of steps that stays one
void groups() {
    std::string wrong;
    Document doc;
    std::vector<int> id;
    for (int i = 0; i < 6; i++) {
        Feature f;
        f.id = doc.nextId++; f.type = FeatureType::Sketch; f.name = std::string(1, (char)('A' + i));
        id.push_back(f.id);
        doc.features.push_back(f);
    }
    auto order = [&](const Document& d) { std::string out; for (const Feature& f : d.features) out += (groupOf(d, f.id) >= 0 ? (char)std::tolower(f.name[0]) : f.name[0]); return out; };
    auto want = [&](const char* what) { if (order(doc) != what) wrong += std::string(" ") + order(doc) + " (want " + what + "),"; };
    makeGroup(doc, {id[1], id[3]});
    want("AbcdEF");
    moveSteps(doc, {id[4]}, 2);  // dropped in the middle: part of it
    want("AbecdF");
    moveSteps(doc, {id[2]}, 6);  // taken out
    want("AbedFC");
    moveSteps(doc, doc.groups[0].steps, 0);  // the whole group
    want("bedAFC");
    moveSteps(doc, {id[1]}, 3);  // from its start to its end: still in it
    want("edbAFC");
    doc.views.push_back({"Corner", {1, 2, 3}, 40, 25, 300});
    const Document back = reopened(doc);
    if (back.views.size() != 1 || back.views[0].name != "Corner" || !is(back.views[0].target.z, 3) || !is(back.views[0].distance, 300)) wrong += " the saved view,";
    if (order(back) != "edbAFC" || back.groups.size() != 1 || back.groups[0].name != "Group1") wrong += " after saving " + order(back) + ",";
    for (int k : {1, 3, 4}) deleteStep(doc, id[k]);
    tidyGroups(doc);
    want("AFC");
    if (!doc.groups.empty()) wrong += " an empty group is left,";
    report(wrong, "step-groups", "steps join and leave, the group moves as one, saved");
}

void measuring() {
    std::string wrong;
    using T = MeasureThing;
    auto make = [](T::Kind kind, Vector3 at, Vector3 dir) { T t; t.kind = kind; t.at = at; t.dir = dir; return t; };
    auto square = [&](Vector3 at, Vector3 u, Vector3 v) {  // a flat face from `at` along u and v
        T t = make(T::Flat, at, {0, 0, 0});
        const Vector3 b{at.x + u.x, at.y + u.y, at.z + u.z}, c{b.x + v.x, b.y + v.y, b.z + v.z}, d{at.x + v.x, at.y + v.y, at.z + v.z};
        t.tris = {{at, b, c}, {at, c, d}};
        const Vector3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
        const float l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        t.dir = {n.x / l, n.y / l, n.z / l};
        return t;
    };
    auto edge = [&](Vector3 a, Vector3 b) {
        const float l = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y) + (b.z - a.z) * (b.z - a.z));
        T t = make(T::Line, a, {(b.x - a.x) / l, (b.y - a.y) / l, (b.z - a.z) / l});
        t.lines = {{a, b}};
        return t;
    };
    auto want = [&](const char* what, double got, double right) { if (!is(got, right)) wrong += std::string(" ") + what + " " + std::to_string(got) + " (want " + std::to_string(right) + "),"; };
    const T floor = square({0, 0, 0}, {0, 0, 10}, {10, 0, 0}), above = square({20, 5, 0}, {0, 0, 10}, {10, 0, 0});  // both look up
    MeasureResult r = measureBetween(floor, above);
    want("two faces", r.distance, std::sqrt(125.0));
    want("straight out", r.hasPlane ? r.plane : -1, 5);
    want("parallel", r.hasAngle ? r.angle : -1, 0);
    want("face and slope", measureBetween(floor, square({10, 0, 0}, {0, 0, 10}, {7, -7, 0})).angle, 135);
    want("point over face", measureBetween(make(T::Point, {3, 4, 3}, {}), floor).distance, 4);
    r = measureBetween(edge({0, 0, 0}, {10, 0, 0}), edge({0, 0, 0}, {-5, 5, 0}));
    want("edges that meet", r.angle, 135);
    want("... touch", r.distance, 0);
    want("edges that cross in the air", measureBetween(edge({0, 0, 0}, {10, 0, 0}), edge({5, 3, -5}, {5, 3, 5})).distance, 3);
    want("edge through a face", measureBetween(edge({5, -5, 5}, {5, 5, 5}), floor).distance, 0);
    want("edge and face angle", measureBetween(edge({0, 1, 0}, {5, 6, 0}), floor).angle, 45);
    want("axis and point", measureBetween(make(T::Axis, {0, 0, 0}, {0, 1, 0}), make(T::Point, {3, 900, 4}, {})).distance, 5);
    want("plane and point", measureBetween(make(T::Plane, {0, 7, 0}, {0, 1, 0}), make(T::Point, {300, 1, 4}, {})).distance, 6);
    want("two planes", measureBetween(make(T::Plane, {0, 7, 0}, {0, 1, 0}), make(T::Plane, {50, 2, 9}, {0, -1, 0})).distance, 5);
    // two holes of 3 mm radius, 20 apart: 14 between their edges
    auto circle = [&](float x) {
        T t = make(T::Circle, {x, 0, 0}, {0, 1, 0});
        t.radius = 3;
        for (int i = 0; i < 64; i++) { const float a = i * 2 * PI / 64, b = (i + 1) * 2 * PI / 64; t.lines.push_back({{x + 3 * std::cos(a), 0, 3 * std::sin(a)}, {x + 3 * std::cos(b), 0, 3 * std::sin(b)}}); }
        return t;
    };
    r = measureBetween(circle(0), circle(20));
    want("between holes", r.distance, 14);
    want("between centres", r.hasCentre ? r.centre : -1, 20);
    T one = circle(0), two = circle(20);
    one.kind = two.kind = T::Round;
    two.at.y = 50;  // (the middle of its axis is higher up)
    want("between axes", measureBetween(one, two).centre, 20);
    report(wrong, "measure", "faces, edges, points, planes, holes");
}

void text() {
    std::string wrong, e;
    double v = 0;
    auto gives = [&](const char* t, double want) { if (!evalExpr(t, NameLookup{}, v, e) || !is(v, want)) wrong += std::string(" ") + t + " = " + std::to_string(v) + ","; };
    gives("min(3; 5)", 3);
    gives("max(3; 5)", 5);
    gives("atan(1)", 45);
    gives("asin(0.5) + acos(0.5)", 90);
    gives("1 ft", 304.8);
    if (replaceName("wall * walls + 2 * wall", "wall", "w") != "w * walls + 2 * w") wrong += " replaceName,";
    if (replaceName("sin(sin)", "sin", "s") != "sin(s)") wrong += " a name like a function,";
    if (namesIn("a + sqrt(b) * 2 mm").size() != 2) wrong += " namesIn,";
    report(wrong, "param-text", "functions, feet, other names");
}

}  // namespace

int checkParams() {
    s_failures = 0;
    names();
    circles();
    units();
    counts();
    groups();
    measuring();
    text();
    return s_failures;
}
