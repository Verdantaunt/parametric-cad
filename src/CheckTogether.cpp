// Steps from different corners of the program in one part: names of numbers, groups in the timeline, split faces, bevels with two
// sizes, sheet metal, joints and rigid groups. Each has checks of its own; these are for where they meet.
#include "Check.h"
#include "CheckMaker.h"
#include "Components.h"
#include "Drawing.h"
#include "Motion.h"
#include "SketchFollow.h"

namespace {

Document reopened(const Document& doc) {
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    applyParameters(back);
    updateAttachedPlanes(back);
    return back;
}

std::string errorsOf(const Document& doc, const BuildResult& r) {
    std::string out;
    for (size_t i = 0; i < r.errors.size(); i++) if (!r.errors[i].empty()) out += " " + doc.features[i].name + ": " + r.errors[i] + ".";
    return out;
}

// One half of a split top is pulled up by half the height of the box
void checkSplitAndNames() {
    Maker m;
    const int box = m.box(40, 40, 10);
    Feature split;
    split.edges = {m.face({5, 10, 5}, kUp)};
    split.splitBy = 0; split.moveAxis = 0; split.distance = 0;
    const int cut = m.add(split, FeatureType::SplitFace);
    const int pull = m.onFaces(FeatureType::PressPull, {m.face({10, 10, 0}, kUp)}, 1);
    m.at(pull).pullRound = true;
    m.at(pull).exprs["distance"] = "Extrude1_distance / 2";
    expect("together-half-a-face", m, 16000 + 800 * 5);
    makeGroup(m.doc, {cut, pull});
    m.doc.rigidGroups.push_back({m.doc.nextId++, "Rigid group 1", {1, 2}});
    m.at(box).distance = 20;
    expect("together-formula", m, 32000 + 800 * 10);
    const Document back = reopened(m.doc);
    const bool kept = back.groups.size() == 1 && back.groups[0].steps == std::vector<int>{cut, pull} && back.rigidGroups.size() == 1 && back.rigidGroups[0].name == "Rigid group 1";
    report(kept, "together-two-groups", "steps in a group and parts in a rigid group are both in the file");
}

// The top goes up and the bevel with two sizes comes along
void checkBevelComesAlong() {
    Maker m;
    m.box(40, 40, 10);
    const int bevel = m.fillet(2, [](Vector3 p) { return is(p.y, 10) && is(p.x, 20); });
    m.at(bevel).edgeChamfer = m.at(bevel).edgeTwo = true;
    m.at(bevel).edgeSize2 = 4;
    expect("together-bevel", m, 16000 - 160);
    const int pull = m.onFaces(FeatureType::PressPull, {m.face({0, 10, 0}, kUp)}, 5);
    m.at(pull).pullRound = true;
    expect("together-bevel-pulled", m, 24000 - 160);
}

// A bent sheet lies in a rigid group that a joint turns: the hole in it is still in the flat pattern
void checkSheetInGroup() {
    Maker m;
    m.box(100, 100, 10);
    m.extrude(m.sketch(10, {{0, 0, 20, 20}}), 10, false, 2);
    Feature sheet;
    sheet.sketchId = m.sketch(30, {{0, 0, 40, 20}}); sheet.shapeId = 1; sheet.body = 3;
    sheet.sheetThickness = 2; sheet.bendRadius = 2; sheet.kFactor = 0.5f;
    const int plate = m.add(sheet, FeatureType::SheetMetal);
    Feature wall;
    wall.sourceId = plate; wall.edgeOwner = 0; wall.edgeSeg = 1; wall.distance = 15; wall.angle = 90; wall.body = 3;
    m.add(wall, FeatureType::Flange);
    m.extrude(m.sketch(25, {{-8, 0, 6, 0}}), 20, true, 3);
    Feature turn;
    turn.edges = {m.face({0, 10, 0}, kDown), m.face({0, 10, 0}, kUp)};
    turn.edges[0].a = turn.edges[0].b = turn.edges[1].a = turn.edges[1].b = {0, 10, 0};
    turn.body = 2; turn.sourceId = 1; turn.distance = turn.angle = 0;
    setMotion(turn, 1);
    const int joint = m.add(turn, FeatureType::Joint);
    BuildResult r = m.build();
    auto flat = [&](std::string& why) {
        sheet::Layout L;
        std::string error, note;
        if (!flatPattern(m.doc, r, plate, L, error, note)) why += " " + error;
        else if (!note.empty()) why += " " + note;
        return (float)sheet::solid(L, true).Volume();
    };
    std::string why = errorsOf(m.doc, r);
    // (The bend is drawn with flat steps, so it weighs a hair less than the plate it came from)
    const float before = flat(why), bent = volume(r, 3);
    if (std::fabs(before - bent) > 1) why += " flat " + std::to_string(before) + ", bent " + std::to_string(bent);
    m.doc.rigidGroups.push_back({m.doc.nextId++, "Rigid group 1", {2, 3}, false, joint, valuesUnder(m.doc, r, {2, 3})});
    const Vector3 was = bodyStats(r)[2].centre;
    setRest(m.at(joint), 0, 90);
    r = m.build();
    why += errorsOf(m.doc, r);
    if (Vector3Distance(bodyStats(r)[2].centre, was) < 1) why += " the sheet didn't go along";
    const float after = flat(why);
    if (std::fabs(after - before) > 0.05f) why += " the flat pattern went from " + std::to_string(before) + " to " + std::to_string(after);
    report(why.empty(), "together-sheet-in-group", why.empty() ? "turned by a joint, with its hole in the flat pattern" : why);
}

// A part with a bit of everything that has its own place in the file: names, groups, a joint and a rigid group, sheet metal with holes
// and what it is unfolded to, a tilted view, faces with materials of their own, a decal.
Document everything() {
    Maker m;
    const int box = m.box(100, 100, 10);
    m.extrude(m.sketch(10, {{0, 0, 20, 20}}), 10, false, 2);
    const int pull = m.onFaces(FeatureType::PressPull, {m.face({0, 20, 0}, kUp)}, 5);
    m.at(pull).body = 2;
    m.at(pull).pullRound = true;
    m.at(pull).exprs["distance"] = "Extrude1_distance / 2";
    Feature sheet;
    sheet.sketchId = m.sketch(40, {{0, 0, 40, 20}}); sheet.shapeId = 1; sheet.body = 3;
    sheet.sheetThickness = 2; sheet.bendRadius = 2;
    const int plate = m.add(sheet, FeatureType::SheetMetal);
    Feature wall;
    wall.sourceId = plate; wall.edgeOwner = 0; wall.edgeSeg = 1; wall.distance = 15; wall.angle = 90; wall.body = 3;
    wall.moreEdges = {{0, 2}};
    m.add(wall, FeatureType::Flange);
    m.extrude(m.sketch(45, {{-8, 0, 6, 0}}), 20, true, 3);
    Feature flat;
    flat.sourceId = plate; flat.body = 3;
    m.add(flat, FeatureType::Unfold);
    m.add(flat, FeatureType::Refold);
    Feature turn;
    turn.edges = {m.face({0, 10, 0}, kDown), m.face({0, 10, 0}, kUp)};
    turn.body = 2; turn.sourceId = 1;
    setMotion(turn, 1);
    m.add(turn, FeatureType::Joint);
    makeGroup(m.doc, {box, pull});
    m.doc.rigidGroups.push_back({m.doc.nextId++, "Rigid group 1", {2, 3}});
    m.doc.render.faces.push_back({});
    m.doc.render.faces[0].body = 1;
    m.doc.render.faces[0].face = m.face({30, 10, 30}, kUp);
    m.doc.render.faces[0].material = 3;
    m.doc.render.decals.push_back({});
    RenderDecal& d = m.doc.render.decals[0];
    d.body = 1; d.name = "logo"; d.data = "iVBORw0KGgo="; d.face = m.face({-30, 10, 30}, kUp);
    return m.doc;
}

// Faces with a look of their own follow the part, through a file as well
void checkLooks() {
    Document doc = everything();
    BuildMemory* none = nullptr;
    applyParameters(doc);
    BuildResult r = buildModel(doc, none);
    std::string why = errorsOf(doc, r);
    rememberPicks(doc, r);
    for (Feature& f : doc.features) if (f.type == FeatureType::Extrude) { f.distance = 14; break; }
    doc = reopened(doc);
    r = buildModel(doc, none);
    why += errorsOf(doc, r);
    if (r.lookFaces.size() != 2) why += " " + std::to_string(r.lookFaces.size()) + " looks";
    for (const BuildResult::LookFace& l : r.lookFaces)
        if (!l.found || !is(l.middle.y, 14)) why += " a look is at " + std::to_string(l.middle.x) + " " + std::to_string(l.middle.y) + " " + std::to_string(l.middle.z) + (l.found ? "" : ", not found");
    report(why.empty(), "together-looks", why.empty() ? "a material and a decal went up with their face" : why);
}

// Four blocks that something hangs on, each with a number for itself
Document blocks() {
    Maker m;
    for (int k = 0; k < 4; k++) m.extrude(m.sketch(0, {{50.0f * k, 0, 10, 10}}), 10, false, k + 1);
    return m.doc;
}

int stepOf(const Document& doc, int body) {
    for (const Feature& f : doc.features) if (f.type == FeatureType::Extrude && f.body == body) return f.id;
    return -1;
}

// The next new body gets the number of one that was deleted, and nothing else of it
void checkNumbersAgain() {
    Document doc = blocks();
    doc.bodyNames = {{3, "Wheel"}, {4, "Axle"}};
    doc.bodyColors = {{3, {1, 2, 3, 255}}, {4, {200, 0, 0, 255}}};
    doc.hiddenBodies = {3, 4};
    doc.render.materials = {{3, 2}, {4, 5}};
    doc.render.tweaks[4].rough = 0.5f;
    doc.render.faces.resize(2);
    doc.render.faces[0].body = 3;
    doc.render.faces[1].body = 4;
    doc.render.decals.resize(1);
    doc.render.decals[0].body = 4;
    doc.okTouch = {{1, 2}, {2, 4}};
    Component c;
    c.id = doc.nextId++; c.name = "Component1"; c.bodies = {3, 4};
    doc.components = {c};
    doc.rigidGroups.push_back({doc.nextId++, "Rigid group 1", {1, 2, 4}});
    doc.stress.body = 1;
    doc.stress.more = {{4, 0}};
    doc.stress.holds.push_back({0, {{{0, 0, 0}, {0, -1, 0}}}});
    doc.stress.loads.push_back({0, {{{150, 10, 0}, {0, 1, 0}, 0, 4}}});
    doc.drawing.balloons = {{3}, {4}};
    doc.drawing.partMaterials = {{3, "Steel"}, {4, "Brass"}};
    deleteStep(doc, stepOf(doc, 4));
    std::string why;
    auto want = [&](bool ok, const char* what) { if (!ok) why += std::string(why.empty() ? "" : ", ") + what; };
    want(doc.maxBody() == 3, "body 4 is still used");
    want(doc.bodyNames.size() == 1 && doc.bodyNames.count(3), "name");
    want(doc.bodyColors.size() == 1 && doc.bodyColors.count(3), "colour");
    want(doc.hiddenBodies == std::set<int>{3}, "hidden");
    want(doc.render.materials.size() == 1 && doc.render.tweaks.empty() && doc.render.faces.size() == 1 && doc.render.faces[0].body == 3 && doc.render.decals.empty(), "look");
    want(doc.okTouch.size() == 1 && doc.okTouch[0].second == 2, "parts that may touch");
    want(doc.components.size() == 1 && doc.components[0].bodies == std::vector<int>{3}, "component");
    want(doc.rigidGroups.size() == 1 && doc.rigidGroups[0].bodies == std::vector<int>{1, 2}, "rigid group");
    want(doc.stress.body == 1 && doc.stress.more.empty() && doc.stress.loads.empty() && doc.stress.holds.size() == 1, "stress study");
    want(doc.drawing.balloons.size() == 1 && doc.drawing.partMaterials.size() == 1, "drawing");
    // a number in the middle isn't given out again: what is known of it stays, for when a step makes it once more
    deleteStep(doc, stepOf(doc, 2));
    want(doc.rigidGroups[0].bodies.size() == 2, "body 2 was forgotten");
    report(why.empty(), "together-number-again", why.empty() ? "a new body takes over nothing from the deleted one" : "wrong: " + why);
}

// A component goes, and a move that copied it goes on with the others: each copy is still the copy of the same body
void checkCopiesStay() {
    Maker m;
    m.doc = blocks();
    m.doc.params.push_back({"far", "Extrude2_distance * 3", 0, ""});
    m.at(stepOf(m.doc, 1)).exprs["distance"] = "Extrude2_distance";
    Feature move;
    move.moveBodies = {1, 2, 3}; move.copyBodies = {5, 6, 7}; move.move = {0, 0, 40}; move.body = 1;
    const int id = m.add(move, FeatureType::Move);
    m.doc.bodyNames[7] = "Third again";
    Component c;
    c.id = m.doc.nextId++; c.name = "Component1"; c.bodies = {2};
    m.doc.components = {c};
    m.build();
    deleteComponent(m.doc, c.id);
    const BuildResult r = m.build();
    std::string why = errorsOf(m.doc, r);
    if (const Feature* f = m.doc.find(id); !f || f->moveBodies != std::vector<int>{1, 3} || f->copyBodies != std::vector<int>{5, 7}) why += " the copies changed numbers";
    if (r.bodyIds != std::vector<int>{1, 3, 4, 5, 7}) why += " " + std::to_string(r.bodyIds.size()) + " bodies";
    if (!m.doc.features[1].exprs.empty() || !is(m.doc.features[1].distance, 10) || !is((float)m.doc.params[0].value, 30) || !m.doc.params[0].error.empty()) why += " a formula lost what it uses";
    if (const Feature* f = m.doc.find(id)) {  // the same step once more
        Feature again = *f;
        ownCopies(m.doc, again);
        if (again.copyBodies != std::vector<int>{8, 9}) why += " a second copy lands in the first";
    }
    report(why.empty(), "together-copies-stay", why.empty() ? "a component goes, the other copies keep their numbers" : why);
}

// The first body leaves a stress study: the next one takes its place, with its own faces
void checkStudyLoses() {
    StressStudy st;
    st.kind = 5;
    st.body = 1; st.material = 1;
    st.more = {{2, 3}, {3, 4}};
    st.dropOn = 6;
    st.dropSpot = {{0, 0, 0}, {0, -1, 0}};
    st.touches = {{1, 2, 1}, {2, 3, 2}};
    st.holds.push_back({0, {{{0, 0, 0}, {0, -1, 0}}, {{50, 0, 0}, {0, -1, 0}, 0, 2}}});
    st.probes = {{{0, 10, 0}, {0, 1, 0}}, {{100, 10, 0}, {0, 1, 0}, 0, 3}};
    dropFromStudy(st, 1);
    bool ok = st.body == 2 && st.material == 3 && st.more.size() == 1 && st.more[0].body == 3 && st.dropOn == 0 && st.touches.size() == 1 && st.touches[0].a == 2;
    ok = ok && st.holds.size() == 1 && st.holds[0].faces.size() == 1 && st.holds[0].faces[0].body == -1 && is(st.holds[0].faces[0].p.x, 50) && st.probes.size() == 1 && st.probes[0].body == 3;
    dropFromStudy(st, 3);
    dropFromStudy(st, 2);
    ok = ok && st.body == -1 && st.more.empty() && st.holds.empty() && st.probes.empty() && st.touches.empty();
    report(ok, "together-study-loses", ok ? "faces, drop spot and touching go with a body, the next one comes first" : "something of the body is left");
}

// A number goes away that a variant uses: the variant keeps what it was there
void checkVariantFormula() {
    Document doc = blocks();
    doc.params = {{"w", "10", 0, ""}, {"h", "w * 2", 0, ""}};
    doc.variants = {{"S", {{"w", "10"}, {"h", "w * 2"}}}, {"L", {{"w", "40"}, {"h", "w * 3"}}}};
    applyParameters(doc);
    const Document before = doc;
    doc.params.erase(doc.params.begin());
    dropGoneNumbers(before, doc);
    std::string why;
    for (int k : {0, 1}) {
        useVariant(doc, k);
        why += applyParameters(doc);
        if (!is((float)doc.params[0].value, k ? 120 : 20)) why += " " + doc.variants[k].name + " gives " + std::to_string(doc.params[0].value);
    }
    report(why.empty(), "together-variants", why.empty() ? "they stay as they were without the parameter" : why);
}

// A folded box made of a solid, opened again from its file: what the bends are isn't saved, and a drawing of it still has them in a table
void checkConvertedOnDrawing() {
    Maker m;
    m.box(60, 40, 30);
    m.extrude(m.sketch(2, {{0, 0, 56, 36}}), 40, true);
    Feature sheet;
    sheet.convert = true; sheet.edges = {m.face({0, 0, 0}, kDown)};
    sheet.bendRadius = 2; sheet.kFactor = 0.5f; sheet.cornerGap = 0.4f; sheet.reliefKind = 1; sheet.reliefWidth = 2; sheet.reliefDepth = 1;
    const int plate = m.add(sheet, FeatureType::SheetMetal);
    m.build();
    DrawingView v;
    v.kind = 2; v.parent = -1; v.sheet = plate; v.pos = {150, 80};
    m.doc.drawing.views = {v};
    m.doc.drawing.bendView = dwg::FirstExtra;
    Document back = reopened(m.doc);
    const BuildResult r = buildModel(back);
    rememberPicks(back, r);  // (as the program does after each build)
    std::string why = errorsOf(back, r);
    dwg::Model model;
    dwg::readFlats(model, back, r, back.drawing);
    dwg::refresh(model, r, {}, back.drawing, true);
    const dwg::Scene scene = dwg::makeScene(back, model, "check");
    if (scene.bendTable.rows != 4) why += " " + std::to_string(scene.bendTable.rows) + " bends in the table (want 4)";
    report(why.empty(), "together-converted-drawn", why.empty() ? "a solid made into a sheet, reopened: 4 bends in the table" : why);
}

// The line round a post is taken over from the sketch below. The post grows, and so do what stands on it and the roundings at its foot
void checkPostFollows() {
    Maker m;
    m.box(80, 80, 10);
    const int low = m.sketch(10, {{0, 0, 20, 20}});
    m.extrude(low, 20);
    const int foot = m.fillet(3, [](Vector3 p) { return is(p.y, 10) && std::fabs(p.x) < 11 && std::fabs(p.z) < 11; });
    const int high = m.sketch(30, {});
    Shape s;
    std::string why;
    if (!takeFromSketch(m.at(low), 1, -1, m.at(high), s, why)) why += " not taken over";
    s.id = m.at(high).nextShapeId++;
    m.at(high).shapes.push_back(s);
    m.extrude(high, 5);
    BuildResult r = m.build();
    why += errorsOf(m.doc, r);
    // four roundings of 3, each as long as the side, and a mitre at the corners
    auto want = [](float w) { const double k = (1 - PI / 4) * 9; return 64000 + w * w * 25 + 4 * w * k; };
    const double before = volume(r), square = 4.0 * 9 * 3 / 3;  // (the corners add no more than this)
    if (m.at(foot).edges.size() != 4 || before < want(20) || before > want(20) + square) why += " volume " + std::to_string(before) + ", want a little over " + std::to_string(want(20));
    Shape& post = m.at(low).shapes[0];
    post.pos = {-15, -15}; post.w = post.h = 30;
    r = m.build();
    why += errorsOf(m.doc, r);
    if (volume(r) < want(30) || volume(r) > want(30) + square) why += " grown: " + std::to_string(volume(r)) + ", want a little over " + std::to_string(want(30));
    if (const int open = openEdges(m.doc)) why += " " + std::to_string(open) + " open edges";
    report(why.empty(), "together-post-follows", why.empty() ? "a shape from the sketch below and the roundings at the foot grow along" : why);
}

}  // namespace

std::string togetherFile() { return saveDocument(everything()); }

int checkTogether() {
    s_failures = 0;
    checkSplitAndNames();
    checkBevelComesAlong();
    checkSheetInGroup();
    checkLooks();
    checkNumbersAgain();
    checkCopiesStay();
    checkStudyLoses();
    checkVariantFormula();
    checkConvertedOnDrawing();
    checkPostFollows();
    return s_failures;
}
