// Steps from different corners of the program in one part: names of numbers, groups in the timeline, split faces, bevels with two
// sizes, sheet metal, joints and rigid groups. Each has checks of its own; these are for where they meet.
#include "Check.h"
#include "CheckMaker.h"
#include "Motion.h"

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

}  // namespace

std::string togetherFile() { return saveDocument(everything()); }

int checkTogether() {
    s_failures = 0;
    checkSplitAndNames();
    checkBevelComesAlong();
    checkSheetInGroup();
    checkLooks();
    return s_failures;
}
