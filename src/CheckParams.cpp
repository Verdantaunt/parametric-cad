// Checks for dimensions with names, formulas that use each other, and units. The answers are worked out by hand.
#include "Check.h"
#include "Expr.h"
#include "Modeler.h"
#include "Parameters.h"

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
    const Document back = reopened(doc);
    if (order(back) != "edbAFC" || back.groups.size() != 1 || back.groups[0].name != "Group1") wrong += " after saving " + order(back) + ",";
    for (int k : {1, 3, 4}) deleteStep(doc, id[k]);
    tidyGroups(doc);
    want("AFC");
    if (!doc.groups.empty()) wrong += " an empty group is left,";
    report(wrong, "step-groups", "steps join and leave, the group moves as one, saved");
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
    text();
    return s_failures;
}
