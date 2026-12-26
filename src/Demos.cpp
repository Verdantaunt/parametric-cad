// Built-in example parts. Used for screenshots (--demo, --demo2 ...) and by the self-check (--check),
// which builds every one of them and compares the result with tests/expected.txt.

#include "Demos.h"
#include "Modeler.h"
#include "SketchEdit.h"

#include <cmath>
#include <cstdio>

Shape makeRect(int id, Vector2 pos, float w, float h, float r) {
    Shape s;
    s.id = id; s.type = ShapeType::Rect; s.pos = pos; s.w = w; s.h = h; s.radius = r;
    return s;
}

Shape makeCircle(int id, Vector2 c, float d) {
    Shape s;
    s.id = id; s.type = ShapeType::Circle; s.pos = c; s.diameter = d;
    return s;
}

Document makeDemo(int n) {
    Document doc;
    if (n == 1) {
        // A plate with rounded corners and two holes, a boss on top, and a hole through the boss.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-45, -30}, 90, 60, 8));
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {-32, -17}, 6));
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {32, 17}, 6));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Extrude1";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 6;
        doc.features.push_back(e1);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2";
        s2.plane = planeFromFace({0, 6, 0}, {0, 1, 0}); s2.planeName = "Face"; s2.hidden = true;
        s2.attachFeature = e1.id;
        s2.shapes.push_back(makeCircle(s2.nextShapeId++, {0, 0}, 30));
        doc.features.push_back(s2);
        Feature e2 = e1;
        e2.id = doc.nextId++; e2.name = "Extrude2"; e2.sketchId = s2.id; e2.shapeId = 1; e2.distance = 14;
        doc.features.push_back(e2);
        Feature s3;
        s3.id = doc.nextId++; s3.type = FeatureType::Sketch; s3.name = "Sketch3";
        s3.plane = planeFromFace({0, 20, 0}, {0, 1, 0}); s3.planeName = "Face"; s3.hidden = true;
        s3.attachFeature = e2.id;
        s3.shapes.push_back(makeCircle(s3.nextShapeId++, {0, 0}, 16));
        doc.features.push_back(s3);
        Feature e3 = e1;
        e3.id = doc.nextId++; e3.name = "Extrude3"; e3.sketchId = s3.id; e3.shapeId = 1; e3.distance = -12; e3.cut = true;
        doc.features.push_back(e3);
    }
    if (n == 2) {
        // Flange: a hex plate, a slot cut, a ring of holes (circular pattern), mirrored lugs.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        Shape hex; hex.id = s1.nextShapeId++; hex.type = ShapeType::Polygon; hex.diameter = 80; hex.sides = 6; hex.radius = 4;
        s1.shapes.push_back(hex);
        Shape slot; slot.id = s1.nextShapeId++; slot.type = ShapeType::Slot; slot.pos = {-12, 0}; slot.pos2 = {12, 0}; slot.diameter = 10;
        s1.shapes.push_back(slot);
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Extrude1";
        e1.sketchId = s1.id; e1.shapeId = hex.id; e1.distance = 8;
        doc.features.push_back(e1);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2";
        s2.plane = planeFromFace({0, 8, 0}, {0, 1, 0}); s2.planeName = "Face"; s2.hidden = true; s2.attachFeature = e1.id;
        s2.shapes.push_back(makeCircle(s2.nextShapeId++, {0, 26}, 6));
        doc.features.push_back(s2);
        Feature e2 = e1;
        e2.id = doc.nextId++; e2.name = "Extrude2"; e2.sketchId = s2.id; e2.shapeId = 1; e2.distance = -8; e2.cut = true;
        doc.features.push_back(e2);
        Feature p1;
        p1.id = doc.nextId++; p1.type = FeatureType::Pattern; p1.name = "Pattern1";
        p1.sourceId = e2.id; p1.circular = true; p1.count = 6; p1.angle = 360; p1.direction = 2;
        doc.features.push_back(p1);
        Feature s3;
        s3.id = doc.nextId++; s3.type = FeatureType::Sketch; s3.name = "Sketch3";
        s3.plane = topPlane(); s3.planeName = "Top"; s3.hidden = true;
        s3.shapes.push_back(makeRect(s3.nextShapeId++, {30, -8}, 24, 16, 3));
        doc.features.push_back(s3);
        Feature e3 = e1;
        e3.id = doc.nextId++; e3.name = "Extrude3"; e3.sketchId = s3.id; e3.shapeId = 1; e3.distance = 4;
        doc.features.push_back(e3);
        Feature m1;
        m1.id = doc.nextId++; m1.type = FeatureType::Mirror; m1.name = "Mirror1"; m1.sourceId = e3.id; m1.direction = 2;
        doc.features.push_back(m1);
    }
    if (n == 3) {
        // A rounded, tapered, hollow box with a chamfered lid lip.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-40, -25}, 80, 50, 10));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Extrude1";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 30;
        e1.startEdge = 1; e1.startSize = 4; e1.taper = 3; e1.shell = true; e1.wall = 2;
        doc.features.push_back(e1);
        Feature s2 = s1;
        s2.id = doc.nextId++; s2.name = "Sketch2"; s2.shapes.clear(); s2.nextShapeId = 1;
        s2.shapes.push_back(makeCircle(s2.nextShapeId++, {80, 0}, 30));
        doc.features.push_back(s2);
        Feature e2 = e1;
        e2.id = doc.nextId++; e2.name = "Extrude2"; e2.sketchId = s2.id; e2.distance = 15;
        e2.startEdge = 2; e2.startSize = 2; e2.endEdge = 1; e2.endSize = 5; e2.taper = 0; e2.shell = false;
        doc.features.push_back(e2);
    }
    if (n == 4) {
        // A name tag: plate, a raised rim made with an offset, engraved and embossed text.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-45, -15}, 90, 30, 5));
        Shape off; off.id = s1.nextShapeId++; off.type = ShapeType::Offset; off.sourceShape = 1; off.w = 3;
        s1.shapes.push_back(off);
        Shape t; t.id = s1.nextShapeId++; t.type = ShapeType::Text; t.text = "Leander"; t.h = 12; t.pos = {-30, -5};
        s1.shapes.push_back(t);
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Plate";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 4;
        doc.features.push_back(e1);
        Feature e2 = e1;
        e2.id = doc.nextId++; e2.name = "Rim"; e2.shapeId = 2; e2.distance = 6;
        doc.features.push_back(e2);
        Feature e3 = e1;
        e3.id = doc.nextId++; e3.name = "Letters"; e3.shapeId = 3; e3.distance = 6;
        doc.features.push_back(e3);
    }
    if (n == 5) {
        // A loft from a square base to a round top, on a plate.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-20, -20}, 40, 40, 0));
        doc.features.push_back(s1);
        Feature s2 = s1;
        s2.id = doc.nextId++; s2.name = "Sketch2"; s2.shapes.clear(); s2.nextShapeId = 1;
        s2.planeOffset = 40; s2.plane.origin = {0, 40, 0};
        s2.shapes.push_back(makeCircle(s2.nextShapeId++, {0, 0}, 15));
        doc.features.push_back(s2);
        Feature l1;
        l1.id = doc.nextId++; l1.type = FeatureType::Loft; l1.name = "Loft1";
        l1.sketchId = s1.id; l1.shapeId = 1; l1.sketchId2 = s2.id; l1.shapeId2 = 1;
        doc.features.push_back(l1);
    }
    if (n == 6) {
        // A turned spool (revolve) on a plate with a counterbored hole and rounded top edges.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-30, -30}, 60, 60, 0));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Plate";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 10;
        doc.features.push_back(e1);
        Feature f1;
        f1.id = doc.nextId++; f1.type = FeatureType::EdgeFillet; f1.name = "Fillet1"; f1.edgeSize = 3;
        f1.edges.push_back({{-30, 10, 30}, {30, 10, 30}, {0, 1, 0}, {0, 0, 1}, false});
        f1.edges.push_back({{-30, 10, -30}, {30, 10, -30}, {0, 1, 0}, {0, 0, -1}, false});
        doc.features.push_back(f1);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2";
        s2.plane = planeFromFace({0, 10, 0}, {0, 1, 0}); s2.planeName = "Face"; s2.hidden = true;
        s2.attachFeature = e1.id;
        s2.shapes.push_back(makeCircle(s2.nextShapeId++, {18, 18}, 6));
        doc.features.push_back(s2);
        Feature h1;
        h1.id = doc.nextId++; h1.type = FeatureType::Hole; h1.name = "Hole1";
        h1.sketchId = s2.id; h1.shapeId = 1; h1.holeType = 1; h1.holeD2 = 11; h1.holeDepth2 = 4;
        doc.features.push_back(h1);
        Feature s3;
        s3.id = doc.nextId++; s3.type = FeatureType::Sketch; s3.name = "Sketch3";
        s3.plane = frontPlane(); s3.planeName = "Front"; s3.hidden = true;
        Shape prof; prof.id = s3.nextShapeId++; prof.type = ShapeType::Polyline; prof.closed = true;
        prof.pts = {{5, 10}, {15, 10}, {15, 14}, {8, 14}, {8, 30}, {15, 30}, {15, 34}, {5, 34}};
        prof.bulges.assign(prof.pts.size(), 0.0f);
        s3.shapes.push_back(prof);
        doc.features.push_back(s3);
        Feature r1;
        r1.id = doc.nextId++; r1.type = FeatureType::Revolve; r1.name = "Revolve1";
        r1.sketchId = s3.id; r1.shapeId = 1; r1.axis = 1; r1.angle = 360;
        doc.features.push_back(r1);
    }
    if (n == 7) {
        // A threaded M8 bolt and a nut as a second body.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {0, 0}, 8));
        Shape hex; hex.id = s1.nextShapeId++; hex.type = ShapeType::Polygon; hex.pos = {25, 0}; hex.diameter = 15; hex.sides = 6;
        s1.shapes.push_back(hex);
        Shape hole = makeCircle(s1.nextShapeId++, {25, 0}, 8); hole.construction = true;
        s1.shapes.push_back(hole);
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Rod";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 20;
        doc.features.push_back(e1);
        Feature t1;
        t1.id = doc.nextId++; t1.type = FeatureType::Thread; t1.name = "Thread1";
        t1.sketchId = s1.id; t1.shapeId = 1; t1.distance = 16; t1.pitch = 1.25f; t1.holeFlip = true;
        doc.features.push_back(t1);
        Feature e2 = e1;
        e2.id = doc.nextId++; e2.name = "Nut"; e2.shapeId = 2; e2.distance = 6.5f; e2.body = 2;
        doc.features.push_back(e2);
        Feature t2 = t1;
        t2.id = doc.nextId++; t2.name = "Thread2"; t2.shapeId = 3; t2.distance = 6.5f; t2.threadInside = true; t2.body = 2;
        doc.features.push_back(t2);
    }
    if (n == 8) {
        // Two bodies: a socket cut with a kept plug (Combine), and a lid joined onto a box (Joint), then moved.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-20, -15}, 40, 30, 4));
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {40, -10}, 20, 20, 0));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Box";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 20;
        doc.features.push_back(e1);
        Feature e2 = e1;
        e2.id = doc.nextId++; e2.name = "Plug"; e2.shapeId = 2; e2.distance = 30; e2.body = 2;
        doc.features.push_back(e2);
        Feature j1;
        j1.id = doc.nextId++; j1.type = FeatureType::Joint; j1.name = "Joint1"; j1.body = 2; j1.distance = -8; j1.angle = 0;
        j1.edges.push_back({{50, 0, 0}, {}, {0, -1, 0}, {}, false});   // the plug's bottom face
        j1.edges.push_back({{0, 20, 0}, {}, {0, 1, 0}, {}, false});    // the box's top face
        doc.features.push_back(j1);
        Feature c1;
        c1.id = doc.nextId++; c1.type = FeatureType::Combine; c1.name = "Combine1";
        c1.body = 1; c1.sourceId = 2; c1.combineOp = 1; c1.keepTool = true;
        doc.features.push_back(c1);
        Feature m1;
        m1.id = doc.nextId++; m1.type = FeatureType::Move; m1.name = "Move1"; m1.body = 1;
        m1.moveAxis = 1; m1.angle = 90; m1.move = {0, 0, 0};
        doc.features.push_back(m1);
    }
    if (n == 9) {
        // A control box with a knob (body 2) jointed onto its top; the knob turns 0 to 270 degrees.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-30, -20}, 60, 40, 5));
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {70, 0}, 24));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Box";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 25;
        doc.features.push_back(e1);
        Feature e2 = e1;
        e2.id = doc.nextId++; e2.name = "Knob"; e2.shapeId = 2; e2.distance = 12; e2.body = 2;
        doc.features.push_back(e2);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2";
        s2.plane = planeFromFace({70, 12, 0}, {0, 1, 0}); s2.planeName = "Face"; s2.hidden = true;
        s2.attachFeature = e2.id;
        s2.shapes.push_back(makeRect(s2.nextShapeId++, {68, -11}, 4, 14, 0));  // face sketches use world X/Z
        doc.features.push_back(s2);
        Feature e3 = e1;
        e3.id = doc.nextId++; e3.name = "Pointer"; e3.sketchId = s2.id; e3.shapeId = 1; e3.distance = 3; e3.body = 2;
        doc.features.push_back(e3);
        Feature j1;
        j1.id = doc.nextId++; j1.type = FeatureType::Joint; j1.name = "Joint1"; j1.body = 2; j1.sourceId = 1; j1.distance = 0; j1.angle = 0;
        j1.edges.push_back({{70, 0, 0}, {}, {0, -1, 0}, {}, false});
        j1.edges.push_back({{-10, 25, 0}, {}, {0, 1, 0}, {}, false});
        j1.motion = 1; j1.motionMin = 0; j1.motionMax = 270;
        doc.features.push_back(j1);
    }
    if (n == 10) {
        // A round knob: a cylinder with its top rim rounded (a fillet on a curved edge) on a plate
        // with a rounded inside edge where they meet.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-30, -30}, 60, 60, 6));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Plate";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 5;
        doc.features.push_back(e1);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2";
        s2.plane = planeFromFace({0, 5, 0}, {0, 1, 0}); s2.planeName = "Face"; s2.hidden = true; s2.attachFeature = e1.id;
        s2.shapes.push_back(makeCircle(s2.nextShapeId++, {0, 0}, 30));
        doc.features.push_back(s2);
        Feature e2 = e1;
        e2.id = doc.nextId++; e2.name = "Knob"; e2.sketchId = s2.id; e2.distance = 20;
        doc.features.push_back(e2);
        // pick the knob's top rim and its foot, the way clicking them would
        updateAttachedPlanes(doc);
        BuildResult b = buildModel(doc);
        Feature f;
        f.id = doc.nextId++; f.type = FeatureType::EdgeFillet; f.name = "Fillet1"; f.edgeSize = 4;
        Feature g = f;
        g.id = doc.nextId++; g.name = "Fillet2"; g.edgeSize = 3;
        for (size_t k = 0; k < b.edges.size(); k++) {
            auto [a, c] = b.edges[k];
            float ra = std::sqrt(a.x * a.x + a.z * a.z);
            EdgeRef e{a, c, b.edgeNormals[k].first, b.edgeNormals[k].second, !b.edgeConvex[k]};
            if (std::fabs(a.y - 25) < 1e-3f && std::fabs(c.y - 25) < 1e-3f) f.edges.push_back(e);
            else if (std::fabs(a.y - 5) < 1e-3f && std::fabs(c.y - 5) < 1e-3f && std::fabs(ra - 15) < 0.5f) g.edges.push_back(e);
        }
        doc.features.push_back(f);
        doc.features.push_back(g);
    }
    if (n == 11) {
        // A tab with a round end, made the way you would by hand: a rectangle and a circle, trimmed
        // where they overlap, so the leftover lines and arc close one outline. Then extruded.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top";
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-30, -10}, 40, 20));
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {10, 0}, 24));
        auto trim = [&](int id, Vector2 p) {
            TrimResult t = trimAt(s1, id, p);
            if (!t.ok) return;
            for (size_t i = 0; i < s1.shapes.size(); i++)
                if (s1.shapes[i].id == id) { s1.shapes.erase(s1.shapes.begin() + i); break; }
            for (size_t k = 0; k < t.keep.size(); k++) {
                Shape s = t.keep[k];
                if (k > 0) s.id = s1.nextShapeId++;
                s1.shapes.push_back(s);
            }
        };
        trim(1, {10, 0});   // the rectangle's right side, inside the circle
        trim(1, {8, 10});   // the ends of its top and bottom inside the circle
        trim(1, {8, -10});
        trim(2, {-2, 0});   // the circle's left part, inside the rectangle
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {10, 0}, 8));  // and a hole in the round end
        doc.features.push_back(s1);
        const auto& regs = sketchRegions(s1);
        int biggest = -1;
        float area = 0;
        for (const SketchRegion& r : regs)
            if (std::fabs(signedArea(r.shape.pts)) > area) { area = std::fabs(signedArea(r.shape.pts)); biggest = r.shape.id; }
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Extrude1";
        e1.sketchId = s1.id; e1.shapeId = biggest; e1.distance = 6;
        doc.features.push_back(e1);
    }
    if (n == 12) {
        // A spring standing on a round base: a disc, then a square-wire coil on its top face.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {0, 0}, 30));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Base";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 3;
        doc.features.push_back(e1);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2";
        s2.plane = planeFromFace({0, 3, 0}, {0, 1, 0}); s2.planeName = "Face"; s2.hidden = true; s2.attachFeature = e1.id;
        s2.shapes.push_back(makeCircle(s2.nextShapeId++, {0, 0}, 22));
        doc.features.push_back(s2);
        Feature c;
        c.id = doc.nextId++; c.type = FeatureType::Coil; c.name = "Coil1"; c.sketchId = s2.id; c.shapeId = 1;
        c.coilTurns = 6; c.pitch = 5; c.coilWire = 2; c.coilSquare = true;
        doc.features.push_back(c);
    }
    if (n == 13) {
        // A light honeycomb panel: a rounded plate with a mounting hole in each corner, filled with hexagons.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-60, -40}, 120, 80, 8));
        for (Vector2 c : {Vector2{-52, -32}, Vector2{52, -32}, Vector2{52, 32}, Vector2{-52, 32}})
            s1.shapes.push_back(makeCircle(s1.nextShapeId++, c, 4.5f));
        std::string err;
        for (Shape c : honeycomb(s1, 1, 12, 2, 4, err)) { c.id = s1.nextShapeId++; s1.shapes.push_back(c); }
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Panel";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 4;
        doc.features.push_back(e1);
    }
    if (n == 14) {
        // An L bracket with a rib (web) across its inside corner, drawn on a plane through its middle.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = frontPlane(); s1.planeName = "Front"; s1.hidden = true;
        Shape l;
        l.id = s1.nextShapeId++; l.closed = true;
        l.pts = {{0, 0}, {40, 0}, {40, 4}, {4, 4}, {4, 40}, {0, 40}};
        s1.shapes.push_back(l);
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Bracket";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 20;
        doc.features.push_back(e1);
        BuildResult b = buildModel(doc);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2";
        s2.plane = frontPlane(); s2.planeName = "Front"; s2.hidden = true;
        s2.plane.origin = {0, 0, (b.boundsMin.z + b.boundsMax.z) / 2};
        s2.planeOffset = s2.plane.origin.z;
        Shape r;
        r.id = s2.nextShapeId++;
        r.pts = {{4, 24}, {24, 4}};
        s2.shapes.push_back(r);
        doc.features.push_back(s2);
        Feature rib;
        rib.id = doc.nextId++; rib.type = FeatureType::Rib; rib.name = "Rib1";
        rib.sketchId = s2.id; rib.shapeId = 1; rib.distance = 3;
        doc.features.push_back(rib);
    }
    if (n == 15) {
        // A plate with a row of pegs following an arc: one peg, patterned along a construction curve.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-50, -25}, 100, 50, 5));
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {-40, -15}, 5));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Plate";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 3;
        doc.features.push_back(e1);
        Feature e2;
        e2.id = doc.nextId++; e2.type = FeatureType::Extrude; e2.name = "Peg";
        e2.sketchId = s1.id; e2.shapeId = 2; e2.distance = 12;
        doc.features.push_back(e2);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Path";
        s2.plane = topPlane(); s2.planeName = "Top"; s2.hidden = true;
        Shape arc;
        arc.id = s2.nextShapeId++; arc.construction = true;
        arc.pts = {{-40, -15}, {40, -15}};
        arc.bulges = {-0.5f};
        s2.shapes.push_back(arc);
        doc.features.push_back(s2);
        Feature p;
        p.id = doc.nextId++; p.type = FeatureType::Pattern; p.name = "Pattern1";
        p.sourceId = e2.id; p.alongPath = true; p.sketchId2 = s2.id; p.shapeId2 = arc.id; p.count = 9;
        doc.features.push_back(p);
    }
    if (n == 16) {
        // Two spur gears that mesh: 24 and 12 teeth, module 2, centres (24 + 12) x 2 / 2 = 36 mm apart.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Gears";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        auto gear = [&](Vector2 c, int teeth, float bore, float turn) {
            Shape g;
            g.id = s1.nextShapeId++; g.type = ShapeType::Gear; g.pos = c; g.sides = teeth; g.w = 2; g.h = 0.4f; g.rotation = turn;
            s1.shapes.push_back(g);
            s1.shapes.push_back(makeCircle(s1.nextShapeId++, c, bore));
        };
        gear({0, 0}, 24, 8, 0);
        gear({36, 0}, 12, 5, 180.0f / 12);  // a gap faces the big gear's tooth
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Big gear";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 6;
        doc.features.push_back(e1);
        Feature e2;
        e2.id = doc.nextId++; e2.type = FeatureType::Extrude; e2.name = "Small gear";
        e2.sketchId = s1.id; e2.shapeId = 3; e2.distance = 6; e2.body = 2;
        doc.features.push_back(e2);
    }
    if (n == 17) {
        // A coin: lettering around a helper circle, standing 1 mm proud of the disc.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Coin";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {0, 0}, 60));
        Shape ring = makeCircle(s1.nextShapeId++, {0, 0}, 46);
        ring.construction = true;
        s1.shapes.push_back(ring);
        Shape t;
        t.id = s1.nextShapeId++; t.type = ShapeType::Text; t.text = "PARAMETRIC  CAD  *  2026  *"; t.h = 6;
        t.sourceShape = ring.id;
        t.closed = true;  // letters on the inside, round the lower half, so they read from the front
        t.w = 72;
        s1.shapes.push_back(t);
        Shape mid;
        mid.id = s1.nextShapeId++; mid.type = ShapeType::Text; mid.text = "77"; mid.h = 18; mid.pos = {-9, -6};
        s1.shapes.push_back(mid);
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Disc";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 3;
        doc.features.push_back(e1);
        for (int id : {t.id, mid.id}) {
            Feature e;
            e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = id == t.id ? "Lettering" : "Number";
            e.sketchId = s1.id; e.shapeId = id; e.distance = 4;
            doc.features.push_back(e);
        }
    }
    if (n == 18) addPrimitiveFeatures(doc, 6, 1);
    if (n == 21) addPrimitiveFeatures(doc, 7, 1);  // a print-in-place hinge
    if (n == 25) {
        // A bottle lofted through four shapes: round foot, wider belly, rounded square shoulder, round neck.
        struct Sec { float y; Shape s; };
        std::vector<Sec> secs = {{0, makeCircle(1, {0, 0}, 50)}, {40, makeCircle(1, {0, 0}, 62)},
                                 {85, makeRect(1, {-17, -17}, 34, 34, 8)}, {110, makeCircle(1, {0, 0}, 22)}};
        std::vector<int> ids;
        const char* names[] = {"Foot", "Belly", "Shoulder", "Neck"};
        for (size_t k = 0; k < secs.size(); k++) {
            Feature sk;
            sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = names[k];
            sk.plane = topPlane(); sk.plane.origin = {0, secs[k].y, 0}; sk.planeOffset = secs[k].y; sk.planeName = "Top"; sk.hidden = true;
            sk.shapes.push_back(secs[k].s);
            sk.nextShapeId = 2;
            doc.features.push_back(sk);
            ids.push_back(sk.id);
        }
        Feature l;
        l.id = doc.nextId++; l.type = FeatureType::Loft; l.name = "Bottle";
        l.sketchId = ids[0]; l.shapeId = 1; l.sketchId2 = ids[1]; l.shapeId2 = 1; l.loftMore = {{ids[2], 1}, {ids[3], 1}};
        doc.features.push_back(l);
    }
    if (n == 24) {
        // A thumb wheel for an M5 bolt: diamond grip round the edge and a hex pocket for the bolt head.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Wheel";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {0, 0}, 36));
        Shape hole = makeCircle(s1.nextShapeId++, {0, 0}, 5.5f);
        s1.shapes.push_back(hole);
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Wheel";
        e.sketchId = s1.id; e.shapeId = 1; e.distance = 12; e.knurl = 0.8f;
        doc.features.push_back(e);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Head pocket";
        s2.plane = topPlane(); s2.plane.origin = {0, 12, 0}; s2.planeOffset = 12; s2.planeName = "Top"; s2.hidden = true;
        Shape hx;
        hx.id = s2.nextShapeId++; hx.type = ShapeType::Polygon; hx.pos = {0, 0}; hx.sides = 6; hx.diameter = 9.4f;
        s2.shapes.push_back(hx);
        doc.features.push_back(s2);
        Feature c;
        c.id = doc.nextId++; c.type = FeatureType::Extrude; c.name = "Head pocket";
        c.sketchId = s2.id; c.shapeId = hx.id; c.distance = -4; c.cut = true; c.body = 0;
        doc.features.push_back(c);
    }
    if (n == 23) {
        // A curled horn: a square swept up a bent path, turning half a turn and narrowing to 25%.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Profile";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-10, -10}, 20, 20, 3));
        doc.features.push_back(s1);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Path";
        s2.plane = frontPlane(); s2.planeName = "Front"; s2.hidden = true;
        Shape l;
        l.id = s2.nextShapeId++; l.type = ShapeType::Polyline; l.pts = {{0, 0}, {0, 30}, {50, 70}}; l.bulges = {0, -0.5f};
        s2.shapes.push_back(l);
        doc.features.push_back(s2);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Sweep; e.name = "Horn";
        e.sketchId = s1.id; e.shapeId = 1; e.sketchId2 = s2.id; e.shapeId2 = l.id; e.twist = 180; e.endScale = 25;
        doc.features.push_back(e);
    }
    if (n == 22) {
        // A light panel with an organic Voronoi pattern of holes.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Panel";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-50, -30}, 100, 60, 6));
        std::string err;
        for (Shape c : honeycomb(s1, 1, 12, 2.4f, 4, err, 1, 3)) { c.id = s1.nextShapeId++; s1.shapes.push_back(c); }
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Panel";
        e.sketchId = s1.id; e.shapeId = 1; e.distance = 3;
        doc.features.push_back(e);
    }
    if (n == 20) {
        // A pen cup with raised lettering bent round its side.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Cup";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {0, 0}, 50));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Cup";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 70; e1.shell = true; e1.wall = 2;
        doc.features.push_back(e1);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Lettering";
        s2.plane = frontPlane(); s2.plane.origin = {0, 0, 25}; s2.planeOffset = 25; s2.planeName = "Front"; s2.hidden = true;
        Shape t;
        t.id = s2.nextShapeId++; t.type = ShapeType::Text; t.text = "PENS"; t.h = 16; t.pos = {-19, 30};
        s2.shapes.push_back(t);
        doc.features.push_back(s2);
        Feature e2;
        e2.id = doc.nextId++; e2.type = FeatureType::Extrude; e2.name = "Raised letters";
        e2.sketchId = s2.id; e2.shapeId = t.id; e2.distance = 1.5f; e2.wrapRadius = 25;
        doc.features.push_back(e2);
    }
    if (n == 28) {
        // Motion study: an open box (body 1) with a lid (body 2) on a hinge along the back top edge,
        // and a knob (body 3) that turns on the lid and swings along with it.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-30, -20}, 60, 40, 0));
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {50, -20}, 60, 40, 0));
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {130, 0}, 16));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Box";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 30; e1.shell = true; e1.wall = 2;
        doc.features.push_back(e1);
        Feature e2;
        e2.id = doc.nextId++; e2.type = FeatureType::Extrude; e2.name = "Lid";
        e2.sketchId = s1.id; e2.shapeId = 2; e2.distance = 4; e2.body = 2;
        doc.features.push_back(e2);
        Feature e3 = e2;
        e3.id = doc.nextId++; e3.name = "Knob"; e3.shapeId = 3; e3.distance = 10; e3.body = 3;
        doc.features.push_back(e3);
        Feature j1;
        j1.id = doc.nextId++; j1.type = FeatureType::Joint; j1.name = "Lid hinge"; j1.body = 2; j1.sourceId = 1; j1.distance = 0; j1.angle = 0;
        j1.edges.push_back({{80, 0, 0}, {}, {0, -1, 0}, {}, false});   // the lid's bottom face
        j1.edges.push_back({{0, 30, 0}, {}, {0, 1, 0}, {}, false});    // the box's rim
        j1.motion = 3; j1.hingeA = {-30, 30, -20}; j1.hingeB = {30, 30, -20};  // the back top edge
        j1.hingeAngle = 0; j1.motionMin = 0; j1.motionMax = 110;
        doc.features.push_back(j1);
        Feature j2;
        j2.id = doc.nextId++; j2.type = FeatureType::Joint; j2.name = "Knob turn"; j2.body = 3; j2.sourceId = 2; j2.distance = 0; j2.angle = 0;
        j2.edges.push_back({{130, 0, 0}, {}, {0, -1, 0}, {}, false});  // the knob's bottom
        j2.edges.push_back({{0, 34, 0}, {}, {0, 1, 0}, {}, false});    // the lid's top
        j2.motion = 1; j2.motionMin = 0; j2.motionMax = 180;
        doc.features.push_back(j2);
    }
    // Motion examples 29-32 share these helpers: a sketch, an extrude into a body, a joint.
    auto sketchOn = [&](SketchPlane pl, const char* plane, float offset, std::vector<Shape> shapes) {
        Feature sk;
        sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = doc.newName(FeatureType::Sketch);
        sk.plane = pl; sk.planeName = plane; sk.planeOffset = offset; sk.hidden = true;
        for (Shape& sh : shapes) { sh.id = sk.nextShapeId++; sk.shapes.push_back(sh); }
        doc.features.push_back(sk);
        return sk.id;
    };
    auto extrude = [&](const char* name, int sketch, int shape, float dist, int body, bool shell = false) {
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = name;
        e.sketchId = sketch; e.shapeId = shape; e.distance = dist; e.body = body; e.shell = shell; e.wall = 2;
        doc.features.push_back(e);
        return e.id;
    };
    auto joint = [&](const char* name, int body, int onto, Vector3 p1, Vector3 n1, Vector3 p2, Vector3 n2, int motion, float from, float to) {
        Feature j;
        j.id = doc.nextId++; j.type = FeatureType::Joint; j.name = name; j.body = body; j.sourceId = onto;
        j.distance = 0; j.angle = 0;
        j.edges.push_back({p1, {}, n1, {}, false});
        j.edges.push_back({p2, {}, n2, {}, false});
        j.motion = motion; j.motionMin = from; j.motionMax = to;
        doc.features.push_back(j);
        return &doc.features.back();
    };
    auto polyline = [](std::vector<Vector2> pts) {
        Shape sh;
        sh.type = ShapeType::Polyline; sh.closed = true; sh.pts = pts;
        return sh;
    };
    if (n == 29) {
        // A laptop: the screen swings on the base's back edge, standing open at 100 degrees.
        // In the motion study, Gravity drops it back to its 115 degree stop.
        int sk = sketchOn(topPlane(), "Top", 0, {makeRect(0, {-60, -40}, 120, 80, 0), makeRect(0, {80, -40}, 120, 80, 0)});
        extrude("Base", sk, 1, 8, 1);
        extrude("Screen", sk, 2, 4, 2);
        // the joint comes before the pockets, so it sits on the whole top face
        Feature* j = joint("Screen hinge", 2, 1, {140, 0, 0}, {0, -1, 0}, {0, 8, 0}, {0, 1, 0}, 3, 0, 115);
        j->hingeA = {-60, 8, -40}; j->hingeB = {60, 8, -40};
        j->hingeAngle = 100;
        Feature cut;  // keyboard and touchpad: shallow pockets in the base
        cut.id = doc.nextId++; cut.type = FeatureType::Extrude; cut.name = "Keyboard";
        int top = sketchOn(planeFromFace({0, 8, 0}, {0, 1, 0}), "Face", 0, {makeRect(0, {-50, -12}, 100, 44, 0), makeRect(0, {-15, -34}, 30, 18, 0)});
        cut.sketchId = top; cut.shapeId = 1; cut.distance = -1; cut.cut = true; cut.attachFeature = -1;
        doc.features.push_back(cut);
        Feature pad = cut;
        pad.id = doc.nextId++; pad.name = "Touchpad"; pad.shapeId = 2;
        doc.features.push_back(pad);
    }
    if (n == 30) {
        // A pendulum: a stand with a pin lug, and an arm with a bob that turns about the lug's pin.
        // Lift it with the slider (or start Gravity from 60 degrees) and it swings and slowly settles.
        int sk = sketchOn(frontPlane(), "Front", 0, {polyline({{-40, 0}, {40, 0}, {40, 6}, {5, 6}, {5, 94}, {52, 94}, {52, 100}, {-5, 100}, {-5, 6}, {-40, 6}})});
        extrude("Stand", sk, 1, 10, 1);
        int lug = sketchOn({{0, 0, 10}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, "Front", 10, {makeRect(0, {40, 82}, 12, 12, 0)});
        extrude("Pin lug", lug, 1, 3, 1);
        int boss = sketchOn(frontPlane(), "Front", 0, {makeCircle(0, {120, 0}, 12)});
        extrude("Pivot", boss, 1, 2, 2);
        int arm = sketchOn({{0, 0, 2}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, "Front", 2, {makeRect(0, {117, -68}, 6, 74, 0), makeCircle(0, {120, -70}, 24)});
        extrude("Arm", arm, 1, 4, 2);
        extrude("Bob", arm, 2, 6, 2);
        joint("Pivot", 2, 1, {120, 0, 0}, {0, 0, -1}, {46, 88, 13}, {0, 0, 1}, 1, -75, 75);
    }
    if (n == 31) {
        // A drawer in a cabinet: the drawer slides out along the cabinet's back wall normal.
        // With Contact on it can't go further in than the back wall.
        int cab = sketchOn(frontPlane(), "Front", 0, {makeRect(0, {-30, 0}, 60, 40, 0)});
        extrude("Cabinet", cab, 1, 80, 1, true);  // shelled, open at the front
        int dr = sketchOn(topPlane(), "Top", 0, {makeRect(0, {100, -39}, 54, 78, 0)});
        extrude("Drawer", dr, 1, 34, 2, true);    // shelled, open at the top
        int fr = sketchOn({{0, 0, 39}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, "Front", 39, {makeRect(0, {97, -3}, 60, 40, 0), makeRect(0, {117, 14}, 20, 6, 3)});
        extrude("Drawer front", fr, 1, 3, 2);
        Feature handle;
        handle.id = doc.nextId++; handle.type = FeatureType::Extrude; handle.name = "Handle";
        handle.sketchId = fr; handle.shapeId = 2; handle.distance = 9; handle.body = 2;
        doc.features.push_back(handle);
        joint("Drawer slide", 2, 1, {127, 17, -39}, {0, 0, -1}, {0, 20, 2}, {0, 0, 1}, 2, 0, 60);
    }
    if (n == 32) {
        // Two gears on pegs. The big one turns; the small one is driven by it (motion link, ratio -2:
        // 24 teeth against 12, the other way round).
        int base = sketchOn(topPlane(), "Top", 0, {makeRect(0, {-30, -30}, 96, 60, 4), makeCircle(0, {0, 0}, 7), makeCircle(0, {36, 0}, 4)});
        extrude("Plate", base, 1, 4, 1);
        extrude("Pegs", base, 2, 14, 1);
        Feature pegs2;
        pegs2.id = doc.nextId++; pegs2.type = FeatureType::Extrude; pegs2.name = "Small peg";
        pegs2.sketchId = base; pegs2.shapeId = 3; pegs2.distance = 14; pegs2.body = 1;
        doc.features.push_back(pegs2);
        Shape big, small;
        big.type = small.type = ShapeType::Gear;
        big.pos = {100, 0}; big.sides = 24; big.w = 2; big.h = 0.4f;
        small.pos = {136, 0}; small.sides = 12; small.w = 2; small.h = 0.4f; small.rotation = 180.0f / 12;
        int gs = sketchOn(topPlane(), "Top", 0, {big, makeCircle(0, {100, 0}, 8), small, makeCircle(0, {136, 0}, 5)});
        extrude("Big gear", gs, 1, 6, 2);
        extrude("Small gear", gs, 3, 6, 3);
        Feature* j1 = joint("Big gear turn", 2, 1, {100, 0, 0}, {0, -1, 0}, {0, 14, 0}, {0, 1, 0}, 1, 0, 360);
        j1->distance = -9;  // down over the peg, 1 mm above the plate
        int bigId = j1->id;
        Feature* j2 = joint("Small gear turn", 3, 1, {136, 0, 0}, {0, -1, 0}, {36, 14, 0}, {0, 1, 0}, 1, 0, 720);
        j2->distance = -9;
        j2->linkJoint = bigId;
        j2->linkRatio = -2;
    }
    // Mechanisms 33-36: parts modelled where they belong, joined by "as built" joints (nothing is
    // snapped into place, the joints only say how the parts move). Turn joints turn about the centre
    // of the face they sit on, so every pivot has a small round pad centred on its axis.
    const SketchPlane topAt = topPlane(), frontAt = frontPlane(), rightAt = rightPlane();
    auto top = [&](float y) { SketchPlane p = topAt; p.origin = {0, y, 0}; return p; };
    auto front = [&](float z) { SketchPlane p = frontAt; p.origin = {0, 0, z}; return p; };
    auto right = [&](float x) { SketchPlane p = rightAt; p.origin = {x, 0, 0}; return p; };  // sketch (a, b) = world (x, b, -a)
    auto slot = [](Vector2 a, Vector2 b, float d) {
        Shape sh;
        sh.type = ShapeType::Slot; sh.pos = a; sh.pos2 = b; sh.diameter = d;
        return sh;
    };
    auto built = [&](const char* name, int body, int onto, Vector3 p1, Vector3 n1, Vector3 p2, Vector3 n2, int motion, float from, float to) {
        Feature* j = joint(name, body, onto, p1, n1, p2, n2, motion, from, to);
        j->asBuilt = true;
        return j;
    };
    if (n == 33) {
        // Robot arm: base, turntable, upper arm, forearm and gripper. Four turn joints in a chain:
        // each part carries the ones after it. Try Gravity: the arm folds down until it touches.
        extrude("Base", sketchOn(top(0), "Top", 0, {makeCircle(0, {0, 0}, 90)}), 1, 12, 1);
        extrude("Turntable", sketchOn(top(12), "Top", 12, {makeCircle(0, {0, 0}, 64)}), 1, 8, 2);
        extrude("Column", sketchOn(top(20), "Top", 20, {makeRect(0, {-12, -12}, 24, 24, 3)}), 1, 60, 2);
        extrude("Shoulder pad", sketchOn(front(12), "Front", 12, {makeCircle(0, {0, 70}, 20)}), 1, 3, 2);
        extrude("Shoulder disc", sketchOn(front(15), "Front", 15, {makeCircle(0, {0, 70}, 20)}), 1, 4, 3);
        extrude("Upper arm", sketchOn(front(19), "Front", 19, {slot({0, 70}, {0, 130}, 18)}), 1, 8, 3);
        extrude("Elbow pad", sketchOn(front(27), "Front", 27, {makeCircle(0, {0, 130}, 16)}), 1, 3, 3);
        extrude("Elbow disc", sketchOn(front(30), "Front", 30, {makeCircle(0, {0, 130}, 16)}), 1, 4, 4);
        int fa = sketchOn(front(34), "Front", 34, {makeRect(0, {0, 123}, 55, 14, 0), makeCircle(0, {0, 130}, 14)});
        extrude("Forearm", fa, 1, 7, 4);
        extrude("Forearm end", fa, 2, 7, 4);
        extrude("Wrist pad", sketchOn(right(55), "Right", 55, {makeCircle(0, {-37.5f, 130}, 10)}), 1, 3, 4);
        extrude("Wrist disc", sketchOn(right(58), "Right", 58, {makeCircle(0, {-37.5f, 130}, 10)}), 1, 3, 5);
        extrude("Gripper", sketchOn(right(61), "Right", 61, {makeRect(0, {-45, 120}, 15, 20, 2)}), 1, 6, 5);
        int fg = sketchOn(right(67), "Right", 67, {makeRect(0, {-41, 134}, 7, 5, 0), makeRect(0, {-41, 121}, 7, 5, 0)});
        extrude("Finger 1", fg, 1, 14, 5);
        extrude("Finger 2", fg, 2, 14, 5);
        built("Base turn", 2, 1, {0, 12, 0}, {0, -1, 0}, {0, 12, 0}, {0, 1, 0}, 1, -150, 150);
        built("Shoulder", 3, 2, {0, 70, 15}, {0, 0, -1}, {0, 70, 15}, {0, 0, 1}, 1, -100, 100);
        built("Elbow", 4, 3, {0, 130, 30}, {0, 0, -1}, {0, 130, 30}, {0, 0, 1}, 1, -135, 135);
        built("Wrist", 5, 4, {58, 130, 37.5f}, {-1, 0, 0}, {58, 130, 37.5f}, {1, 0, 0}, 1, -180, 180);
        doc.color = {70, 74, 82, 255};
        doc.bodyColors[2] = {236, 128, 36, 255};
        doc.bodyColors[3] = {230, 230, 235, 255};
        doc.bodyColors[4] = {236, 128, 36, 255};
        doc.bodyColors[5] = {48, 150, 220, 255};
        doc.bodyNames[1] = "Base"; doc.bodyNames[2] = "Turntable"; doc.bodyNames[3] = "Upper arm";
        doc.bodyNames[4] = "Forearm"; doc.bodyNames[5] = "Gripper";
    }
    if (n == 34) {
        // Gear train: four gears on pegs, turned by a crank on the first. The other three follow it
        // through motion links (24 teeth against 12: twice as fast, the other way round).
        int pl = sketchOn(top(0), "Top", 0, {makeRect(0, {-30, -20}, 168, 40, 4)});
        extrude("Plate", pl, 1, 4, 1);
        int pg = sketchOn(top(4), "Top", 4, {makeCircle(0, {0, 0}, 7), makeCircle(0, {36, 0}, 4), makeCircle(0, {72, 0}, 7), makeCircle(0, {108, 0}, 4)});
        for (int k = 1; k <= 4; k++) extrude(("Peg " + std::to_string(k)).c_str(), pg, k, 8, 1);
        struct G { float x; int teeth; float bore; float rot; const char* name; };
        G gears[4] = {{0, 24, 8, 0, "Gear 1"}, {36, 12, 5, 15, "Gear 2"}, {72, 24, 8, 0, "Gear 3"}, {108, 12, 5, 15, "Gear 4"}};
        for (int k = 0; k < 4; k++) {
            Shape g;
            g.type = ShapeType::Gear; g.pos = {gears[k].x, 0}; g.sides = gears[k].teeth; g.w = 2; g.h = 0.4f; g.rotation = gears[k].rot;
            int sk = sketchOn(top(6), "Top", 6, {g, makeCircle(0, {gears[k].x, 0}, gears[k].bore)});
            extrude(gears[k].name, sk, 1, 6, 2 + k);
        }
        extrude("Crank arm", sketchOn(top(12), "Top", 12, {slot({0, 0}, {18, 0}, 8)}), 1, 3, 2);
        extrude("Crank handle", sketchOn(top(15), "Top", 15, {makeCircle(0, {18, 0}, 6)}), 1, 14, 2);
        Feature* j1 = built("Crank", 2, 1, {0, 6, 0}, {0, -1, 0}, {0, 12, 0}, {0, 1, 0}, 1, 0, 360);
        int drive = j1->id;
        const float ratio[3] = {-2, 1, -2};
        for (int k = 1; k < 4; k++) {
            Feature* j = built((std::string(gears[k].name) + " turn").c_str(), 2 + k, 1, {gears[k].x, 6, 0}, {0, -1, 0}, {gears[k].x, 12, 0}, {0, 1, 0}, 1, 0, 720);
            j->linkJoint = drive;
            j->linkRatio = ratio[k - 1];
        }
        doc.color = {78, 92, 112, 255};
        doc.bodyColors[2] = {236, 128, 36, 255};
        doc.bodyColors[3] = {48, 150, 220, 255};
        doc.bodyColors[4] = {150, 200, 90, 255};
        doc.bodyColors[5] = {220, 70, 60, 255};
        doc.bodyNames[1] = "Plate"; doc.bodyNames[2] = "Gear 1 + crank"; doc.bodyNames[3] = "Gear 2";
        doc.bodyNames[4] = "Gear 3"; doc.bodyNames[5] = "Gear 4";
    }
    if (n == 35) {
        // Cabinet: a drawer on a slider at the bottom, two doors on hinges at the top, and a latch
        // that turns on the right door (it swings along with the door).
        int cab = sketchOn(front(0), "Front", 0, {makeRect(0, {-50, 0}, 100, 90, 0)});
        extrude("Cabinet", cab, 1, 60, 1, true);  // shelled: open at the front
        extrude("Shelf", sketchOn(front(2), "Front", 2, {makeRect(0, {-48, 44}, 96, 2, 0)}), 1, 58, 1);
        extrude("Drawer", sketchOn(top(4), "Top", 4, {makeRect(0, {-45, -56}, 90, 52, 0)}), 1, 36, 2, true);  // open at the top
        extrude("Drawer front", sketchOn(front(56), "Front", 56, {makeRect(0, {-48, 3}, 96, 40, 0)}), 1, 3, 2);
        extrude("Drawer handle", sketchOn(front(59), "Front", 59, {makeRect(0, {-15, 20}, 30, 6, 3)}), 1, 8, 2);
        extrude("Left door", sketchOn(front(60), "Front", 60, {makeRect(0, {-50, 46.5f}, 49.5f, 43, 0)}), 1, 3, 3);
        extrude("Left knob", sketchOn(front(63), "Front", 63, {makeCircle(0, {-8, 68}, 8)}), 1, 8, 3);
        extrude("Right door", sketchOn(front(60), "Front", 60, {makeRect(0, {0.5f, 46.5f}, 49.5f, 43, 0)}), 1, 3, 4);
        extrude("Latch boss", sketchOn(front(63), "Front", 63, {makeCircle(0, {8, 68}, 10)}), 1, 2, 4);
        extrude("Latch", sketchOn(front(65), "Front", 65, {makeRect(0, {6, 60}, 4, 16, 2)}), 1, 4, 5);
        built("Drawer slide", 2, 1, {0, 22, 4}, {0, 0, -1}, {0, 23, 2}, {0, 0, 1}, 2, 0, 45);
        Feature* l = built("Left hinge", 3, 1, {-25, 68, 60}, {0, 0, -1}, {0, 45, 60}, {0, 0, 1}, 3, 0, 120);  // (the hinge line is kept relative to the rim's centre)
        l->hingeA = {-50, 46, 60}; l->hingeB = {-50, 90, 60};
        Feature* r = built("Right hinge", 4, 1, {25, 68, 60}, {0, 0, -1}, {0, 45, 60}, {0, 0, 1}, 3, 0, 120);
        r->hingeA = {50, 46, 60}; r->hingeB = {50, 90, 60};
        built("Latch turn", 5, 4, {8, 68, 65}, {0, 0, -1}, {8, 68, 65}, {0, 0, 1}, 1, 0, 90);
        doc.color = {196, 150, 100, 255};
        doc.bodyColors[2] = {170, 120, 75, 255};
        doc.bodyColors[3] = {214, 170, 120, 255};
        doc.bodyColors[4] = {214, 170, 120, 255};
        doc.bodyColors[5] = {200, 202, 208, 255};
        doc.bodyNames[1] = "Cabinet"; doc.bodyNames[2] = "Drawer"; doc.bodyNames[3] = "Left door";
        doc.bodyNames[4] = "Right door"; doc.bodyNames[5] = "Latch";
    }
    if (n == 40) {
        // Crank, rod and piston: four joints in a ring. The last one, between piston and rod, closes it, so everything
        // follows when the crank turns, or when the piston is pulled.
        int plate = sketchOn(front(0), "Front", 0, {makeRect(0, {-36, -32}, 176, 64, 6)});
        extrude("Plate", plate, 1, 6, 1);
        extrude("Boss", sketchOn(front(6), "Front", 6, {makeCircle(0, {0, 0}, 16)}), 1, 2, 1);
        int rails = sketchOn(front(6), "Front", 6, {makeRect(0, {36, 14}, 90, 7), makeRect(0, {36, -21}, 90, 7)});
        extrude("Upper rail", rails, 1, 9, 1);
        extrude("Lower rail", rails, 2, 9, 1);
        extrude("Crank disc", sketchOn(front(8), "Front", 8, {makeCircle(0, {0, 0}, 52)}), 1, 6, 2);
        extrude("Crank pin", sketchOn(front(14), "Front", 14, {makeCircle(0, {18, 0}, 8)}), 1, 10, 2);
        int rod = sketchOn(front(16), "Front", 16, {slot({18, 0}, {88, 0}, 15), makeCircle(0, {18, 0}, 8.4f), makeCircle(0, {88, 0}, 8.4f)});
        extrude("Rod", rod, 1, 6, 3);
        extrude("Piston", sketchOn(front(7), "Front", 7, {makeRect(0, {74, -13.8f}, 34, 27.6f, 2)}), 1, 8, 4);
        extrude("Piston pin", sketchOn(front(15), "Front", 15, {makeCircle(0, {88, 0}, 8)}), 1, 9, 4);
        const Vector3 out = {0, 0, 1}, in = {0, 0, -1};
        Feature* crank = built("Crank", 2, 1, {0, 0, 8}, in, {0, 0, 8}, out, 1, 0, 360);
        crank->endless = true;
        const int first = crank->id;
        Feature* big = built("Rod on the crank", 3, 2, {53, 0, 16}, in, {18, 0, 24}, out, 1, 0, 360);
        big->endless = true;
        big->snaps[0] = {1, {-35, 0, 0}};
        big->posed = true;
        big->ringAt = {{first, 0.0f}};
        const int second = big->id;
        Feature* slide = built("Piston slides", 4, 1, {108, 0, 11}, {1, 0, 0}, {140, 0, 3}, {1, 0, 0}, 2, -40, 10);
        const int third = slide->id;
        slide->posed = true;
        Feature* ring = built("Rod on the piston", 3, 4, {53, 0, 16}, in, {88, 0, 24}, out, 1, 0, 360);
        ring->endless = ring->closes = ring->posed = true;
        ring->snaps[0] = {1, {35, 0, 0}};
        ring->ringAt = {{first, 0.0f}, {second, 0.0f}, {third, 0.0f}};
        doc.find(first)->posed = true;
        doc.color = {78, 92, 112, 255};
        doc.bodyColors[2] = {236, 128, 36, 255};
        doc.bodyColors[3] = {48, 150, 220, 255};
        doc.bodyColors[4] = {205, 208, 214, 255};
        doc.bodyNames[1] = "Block"; doc.bodyNames[2] = "Crank"; doc.bodyNames[3] = "Rod"; doc.bodyNames[4] = "Piston";
    }
    if (n == 39) {
        // An L-shaped plate drawn roughly, then pinned down by sketch rules: every corner joined, sides flat or
        // upright, sizes from parameters, holes placed from the edges. Change a parameter and it all follows.
        doc.params.push_back({"length", "70", 0, ""});
        doc.params.push_back({"height", "45", 0, ""});
        doc.params.push_back({"arm", "18", 0, ""});
        doc.params.push_back({"foot", "16", 0, ""});
        doc.params.push_back({"hole", "6", 0, ""});
        // the design table: three sizes of the same bracket (Parameters panel, Use)
        doc.variants.push_back({"S", {{"length", "50"}, {"height", "32"}, {"arm", "14"}, {"foot", "12"}, {"hole", "4"}}});
        doc.variants.push_back({"M", {{"length", "70"}, {"height", "45"}, {"arm", "18"}, {"foot", "16"}, {"hole", "6"}}});
        doc.variants.push_back({"L", {{"length", "100"}, {"height", "64"}, {"arm", "26"}, {"foot", "22"}, {"hole", "8"}}});
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        Shape l; l.id = s1.nextShapeId++; l.type = ShapeType::Polyline; l.closed = true;
        l.pts = {{1, -1}, {66, 2}, {68, 15}, {20, 14}, {17, 43}, {-2, 41}};  // drawn by hand: nothing quite straight
        l.bulges.assign(6, 0.0f);
        s1.shapes.push_back(l);
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {9, 31}, 5));
        s1.shapes.push_back(makeCircle(s1.nextShapeId++, {57, 9}, 5));
        auto P = [](int sh, int i) { return SketchRef{sh, RefKind::Point, i}; };
        auto L = [](int sh, int i) { return SketchRef{sh, RefKind::Line, i}; };
        auto C = [](int sh) { return SketchRef{sh, RefKind::Circle, 0}; };
        auto rule = [&](RuleType t, std::vector<SketchRef> refs, float v = 0, const char* formula = nullptr, int flag = 1) {
            SketchRule r; r.type = t; r.refs = refs; r.value = v; r.flag = flag;
            if (formula) r.exprs["value"] = formula;
            s1.rules.push_back(r);
        };
        rule(RuleType::Coincident, {P(1, 0), {0, RefKind::Origin, 0}});
        for (int k = 0; k < 6; k++) rule(k % 2 ? RuleType::Vertical : RuleType::Horizontal, {L(1, k)});
        rule(RuleType::Distance, {L(1, 0)}, 70, "length");
        rule(RuleType::Distance, {L(1, 5)}, 45, "height");
        rule(RuleType::Distance, {L(1, 4)}, 18, "arm");
        rule(RuleType::Distance, {L(1, 1)}, 16, "foot");
        rule(RuleType::Diameter, {C(2)}, 6, "hole");
        rule(RuleType::Equal, {C(2), C(3)});
        rule(RuleType::Distance, {C(2), L(1, 5)}, 9, "arm / 2");       // in the middle of the arm
        rule(RuleType::Distance, {C(2), L(1, 4)}, 9, "arm / 2");       // as far down from the top
        rule(RuleType::Distance, {C(3), L(1, 0)}, 8, "foot / 2");      // in the middle of the foot
        rule(RuleType::Distance, {C(3), L(1, 1)}, 8, "foot / 2");      // and as far in from the end
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Plate";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 5;
        doc.features.push_back(e1);
    }
    if (n == 36) {
        // Tower crane: the tower slews on its base, the jib tips up and down on the tower, and the
        // trolley with the hook runs along under the jib. A turn, a turn and a slider, stacked.
        extrude("Base", sketchOn(top(0), "Top", 0, {makeRect(0, {-30, -30}, 60, 60, 4)}), 1, 10, 1);
        extrude("Slew ring", sketchOn(top(10), "Top", 10, {makeCircle(0, {0, 0}, 40)}), 1, 4, 2);
        extrude("Tower", sketchOn(top(14), "Top", 14, {makeRect(0, {-8, -8}, 16, 16, 0)}), 1, 90, 2);
        extrude("Jib pad", sketchOn(front(8), "Front", 8, {makeCircle(0, {0, 96}, 12)}), 1, 3, 2);
        extrude("Jib pivot", sketchOn(front(11), "Front", 11, {makeCircle(0, {0, 96}, 12)}), 1, 3, 3);
        int jb = sketchOn(front(14), "Front", 14, {makeRect(0, {-35, 92}, 150, 8, 0), makeRect(0, {-35, 76}, 15, 16, 0), makeRect(0, {112, 78}, 3, 14, 0)});
        extrude("Jib", jb, 1, 6, 3);
        extrude("Counterweight", jb, 2, 6, 3);
        extrude("End stop", jb, 3, 6, 3);
        int tr = sketchOn(front(14), "Front", 14, {makeRect(0, {80, 82}, 20, 10, 0), makeRect(0, {84, 40}, 12, 10, 3)});
        extrude("Trolley", tr, 1, 6, 4);
        extrude("Hook block", tr, 2, 6, 4);
        extrude("Cable", sketchOn(front(16), "Front", 16, {makeRect(0, {89, 50}, 2, 32, 0)}), 1, 2, 4);
        built("Slew", 2, 1, {0, 10, 0}, {0, -1, 0}, {0, 10, 0}, {0, 1, 0}, 1, -180, 180);
        built("Jib luff", 3, 2, {0, 96, 11}, {0, 0, -1}, {0, 96, 11}, {0, 0, 1}, 1, -15, 25);
        built("Trolley run", 4, 3, {100, 87, 17}, {1, 0, 0}, {112, 85, 17}, {-1, 0, 0}, 2, 0, 95);
        doc.color = {110, 116, 124, 255};
        doc.bodyColors[2] = {240, 190, 40, 255};
        doc.bodyColors[3] = {240, 190, 40, 255};
        doc.bodyColors[4] = {60, 64, 70, 255};
        doc.bodyNames[1] = "Base"; doc.bodyNames[2] = "Tower"; doc.bodyNames[3] = "Jib"; doc.bodyNames[4] = "Trolley and hook";
    }
    if (n == 19) {
        // A twisted vase: a rounded hexagon turned 120 degrees and 30% wider at the top, hollow with an open top.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Base";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        Shape hex;
        hex.id = s1.nextShapeId++; hex.type = ShapeType::Polygon; hex.sides = 6; hex.diameter = 60; hex.radius = 8;
        s1.shapes.push_back(hex);
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Vase";
        e.sketchId = s1.id; e.shapeId = hex.id; e.distance = 100; e.twist = 120; e.endScale = 130; e.shell = true; e.wall = 1.6f;
        doc.features.push_back(e);
    }  // a box with a push-on lid, sized by parameters
    // Colours for the examples that show off a material or more than one body
    switch (n) {
        case 7:  doc.color = {196, 200, 208, 255}; doc.bodyColors[2] = {214, 168, 60, 255}; break;  // steel bolt, brass nut
        case 12: doc.color = {120, 170, 210, 255}; break;
        case 16: doc.color = {236, 128, 36, 255}; doc.bodyColors[2] = {48, 150, 220, 255}; break;
        case 17: doc.color = {222, 176, 64, 255}; break;
        case 19: doc.color = {64, 178, 170, 255}; break;
        case 21: doc.color = {240, 160, 50, 255}; break;
        case 22: doc.color = {150, 200, 90, 255}; break;
        case 23: doc.color = {170, 110, 210, 255}; break;
        case 24: doc.color = {220, 70, 60, 255}; break;
        case 25: doc.color = {80, 160, 120, 255}; break;
        default: break;
    }
    if (n == 26) {
        // Showcase gearbox: a filleted base with counterbored screw holes and engraved lettering, two meshing
        // gears on bosses, a knurled knob on the small gear and a threaded stud with a nut through the big one. Five coloured bodies.
        auto sketchAt = [&](const char* name, float y) {
            Feature s;
            s.id = doc.nextId++; s.type = FeatureType::Sketch; s.name = name;
            s.plane = topPlane(); s.plane.origin = {0, y, 0}; s.planeOffset = y; s.planeName = "Top"; s.hidden = true;
            return s;
        };
        auto extrude = [&](const char* name, const Feature& sk, int shapeId, float dist, int body) {
            Feature e;
            e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = name;
            e.sketchId = sk.id; e.shapeId = shapeId; e.distance = dist; e.body = body;
            return e;
        };
        const Vector2 big = {-22, 4}, small = {14, 4};  // 24 + 12 teeth, module 2: 36 mm apart
        Feature s1 = sketchAt("Base", 0);
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-70, -45}, 140, 90, 10));
        doc.features.push_back(s1);
        Feature e1 = extrude("Base", s1, 1, 8, 1);
        e1.endEdge = 1; e1.endSize = 2;
        doc.features.push_back(e1);
        Feature s2 = sketchAt("Screw holes", 8);
        for (Vector2 p : {Vector2{-60, -35}, Vector2{60, -35}, Vector2{-60, 35}, Vector2{60, 35}})
            s2.shapes.push_back(makeCircle(s2.nextShapeId++, p, 3.4f));
        Shape label;
        label.id = s2.nextShapeId++; label.type = ShapeType::Text; label.text = "GEARBOX  M2"; label.h = 6; label.pos = {-21, -38};
        s2.shapes.push_back(label);
        s2.shapes.push_back(makeCircle(s2.nextShapeId++, big, 16));
        s2.shapes.push_back(makeCircle(s2.nextShapeId++, small, 12));
        doc.features.push_back(s2);
        for (int k = 1; k <= 4; k++) {
            Feature h;
            h.id = doc.nextId++; h.type = FeatureType::Hole; h.name = "Screw hole " + std::to_string(k);
            h.sketchId = s2.id; h.shapeId = k; h.holeType = 1; h.holeD2 = 6.5f; h.holeDepth2 = 3.5f;
            doc.features.push_back(h);
        }
        Feature eng = extrude("Engraving", s2, label.id, -0.8f, 1);
        eng.cut = true;
        doc.features.push_back(eng);
        doc.features.push_back(extrude("Boss big", s2, 6, 3, 1));
        doc.features.push_back(extrude("Boss small", s2, 7, 3, 1));
        Feature s3 = sketchAt("Gears", 11);
        Shape g1; g1.id = s3.nextShapeId++; g1.type = ShapeType::Gear; g1.pos = big; g1.sides = 24; g1.w = 2; g1.h = 0.4f;
        s3.shapes.push_back(g1);
        s3.shapes.push_back(makeCircle(s3.nextShapeId++, big, 8.4f));
        Shape g2 = g1; g2.id = s3.nextShapeId++; g2.pos = small; g2.sides = 12; g2.rotation = 180.0f / 12;
        s3.shapes.push_back(g2);
        doc.features.push_back(s3);
        doc.features.push_back(extrude("Big gear", s3, g1.id, 8, 2));
        Feature eg2 = extrude("Small gear", s3, g2.id, 8, 3);
        doc.features.push_back(eg2);
        Feature s4 = sketchAt("Knob", 19);
        s4.shapes.push_back(makeCircle(s4.nextShapeId++, small, 22));
        doc.features.push_back(s4);
        Feature knob = extrude("Knob", s4, 1, 12, 3);
        knob.knurl = 0.7f; knob.endEdge = 2; knob.endSize = 1;
        doc.features.push_back(knob);
        Feature s5 = sketchAt("Stud", 11);
        s5.shapes.push_back(makeCircle(s5.nextShapeId++, big, 8));
        doc.features.push_back(s5);
        doc.features.push_back(extrude("Stud", s5, 1, 22, 5));
        Feature th;
        th.id = doc.nextId++; th.type = FeatureType::Thread; th.name = "Stud thread";
        th.sketchId = s5.id; th.shapeId = 1; th.distance = 22; th.pitch = 1.25f; th.holeFlip = true; th.body = 5;
        doc.features.push_back(th);
        Feature s6 = sketchAt("Nut", 19);
        Shape hex; hex.id = s6.nextShapeId++; hex.type = ShapeType::Polygon; hex.pos = big; hex.sides = 6; hex.diameter = 15;
        s6.shapes.push_back(hex);
        Shape bore = makeCircle(s6.nextShapeId++, big, 8); bore.construction = true;
        s6.shapes.push_back(bore);
        doc.features.push_back(s6);
        Feature nut = extrude("Nut", s6, hex.id, 6.5f, 4);
        nut.endEdge = 2; nut.endSize = 0.8f;
        doc.features.push_back(nut);
        Feature nth = th;
        nth.id = doc.nextId++; nth.name = "Nut thread"; nth.sketchId = s6.id; nth.shapeId = bore.id; nth.distance = 6.5f;
        nth.threadInside = true; nth.body = 4;
        doc.features.push_back(nth);
        doc.color = {78, 92, 112, 255};
        doc.bodyColors[2] = {236, 128, 36, 255};
        doc.bodyColors[3] = {48, 150, 220, 255};
        doc.bodyColors[4] = {200, 202, 208, 255};
        doc.bodyColors[5] = {200, 202, 208, 255};
        doc.bodyNames[1] = "Base"; doc.bodyNames[2] = "Big gear"; doc.bodyNames[3] = "Small gear + knob";
        doc.bodyNames[4] = "M8 nut"; doc.bodyNames[5] = "Threaded stud";
    }
    if (n == 27) {
        // Showcase rocket: a turned body with an arc nose cone, swept-back fins in a circular pattern,
        // lettering bent round the tube, a nozzle and a ring of portholes. Four coloured bodies.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Body profile";
        s1.plane = frontPlane(); s1.planeName = "Front"; s1.hidden = true;
        Shape tube; tube.id = s1.nextShapeId++; tube.closed = true;
        tube.pts = {{0, 12}, {15, 12}, {15, 100}, {0, 100}};
        tube.bulges.assign(4, 0.0f);
        s1.shapes.push_back(tube);
        Shape nose; nose.id = s1.nextShapeId++; nose.closed = true;
        nose.pts = {{0, 100}, {15, 100}, {0, 150}};
        nose.bulges = {0, 0.18f, 0};
        s1.shapes.push_back(nose);
        Shape nozzle; nozzle.id = s1.nextShapeId++; nozzle.closed = true;
        nozzle.pts = {{0, 2}, {11, 2}, {7, 12}, {0, 12}};
        nozzle.bulges.assign(4, 0.0f);
        s1.shapes.push_back(nozzle);
        Shape fin; fin.id = s1.nextShapeId++; fin.closed = true;
        fin.pts = {{14, 14}, {14, 50}, {34, 20}, {36, 0}};
        fin.bulges = {0, -0.15f, 0, 0};
        s1.shapes.push_back(fin);
        doc.features.push_back(s1);
        auto revolve = [&](const char* name, int shapeId, int body) {
            Feature r;
            r.id = doc.nextId++; r.type = FeatureType::Revolve; r.name = name;
            r.sketchId = s1.id; r.shapeId = shapeId; r.axis = 1; r.angle = 360; r.body = body;
            doc.features.push_back(r);
            return r.id;
        };
        revolve("Tube", tube.id, 1);
        revolve("Nose cone", nose.id, 2);
        revolve("Nozzle", nozzle.id, 3);
        Feature ef;
        ef.id = doc.nextId++; ef.type = FeatureType::Extrude; ef.name = "Fin";
        ef.sketchId = s1.id; ef.shapeId = fin.id; ef.distance = 1.5f; ef.symmetric = true; ef.body = 2;
        ef.endEdge = 1; ef.endSize = 0.6f;
        doc.features.push_back(ef);
        Feature p;
        p.id = doc.nextId++; p.type = FeatureType::Pattern; p.name = "Fins";
        p.sourceId = ef.id; p.circular = true; p.count = 4; p.angle = 360; p.direction = 2; p.body = 2;
        doc.features.push_back(p);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Lettering";
        // on the tube between two fins: a plane 45 degrees round, touching the tube
        const float d = std::sqrt(0.5f);
        s2.plane = {{15 * d, 0, 15 * d}, {d, 0, -d}, {0, 1, 0}, {d, 0, d}}; s2.planeName = "Face"; s2.hidden = true;
        Shape t; t.id = s2.nextShapeId++; t.type = ShapeType::Text; t.text = "PCAD-1"; t.h = 7; t.pos = {3, 22}; t.rotation = 90;
        s2.shapes.push_back(t);
        for (int k = 0; k < 3; k++) s2.shapes.push_back(makeCircle(s2.nextShapeId++, {0, 90.0f - k * 12}, 8));
        doc.features.push_back(s2);
        Feature et;
        et.id = doc.nextId++; et.type = FeatureType::Extrude; et.name = "Lettering";
        et.sketchId = s2.id; et.shapeId = t.id; et.distance = 0.8f; et.wrapRadius = 15; et.body = 4;
        doc.features.push_back(et);
        for (int k = 0; k < 3; k++) {
            Feature w = et;
            w.id = doc.nextId++; w.name = "Porthole " + std::to_string(k + 1); w.shapeId = 2 + k; w.distance = 1.2f;
            doc.features.push_back(w);
        }
        doc.color = {235, 236, 240, 255};
        doc.bodyColors[2] = {210, 44, 52, 255};
        doc.bodyColors[3] = {70, 74, 82, 255};
        doc.bodyColors[4] = {30, 90, 170, 255};
        doc.bodyNames[1] = "Tube"; doc.bodyNames[2] = "Nose and fins"; doc.bodyNames[3] = "Nozzle"; doc.bodyNames[4] = "Decals";
    }
    if (n == 37 || n == 38) {
        // Sheet metal. 37: a mounting bracket, a plate with four holes and a cut-out, flanges up
        // on both short sides and lips turned outwards on them. 38: a Z bracket, a strip bent up
        // along one sketch line and down along another.
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Plate outline";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        Feature sm;
        sm.id = 0; sm.type = FeatureType::SheetMetal; sm.name = "Sheet1";
        sm.sheetThickness = 1.5f; sm.bendRadius = 1.5f; sm.kFactor = 0.44f;
        if (n == 37) {
            s1.shapes.push_back(makeRect(s1.nextShapeId++, {-45, -30}, 90, 60));
            for (float x : {-30.0f, 30.0f})
                for (float y : {-18.0f, 18.0f}) s1.shapes.push_back(makeCircle(s1.nextShapeId++, {x, y}, 5));
            s1.shapes.push_back(makeRect(s1.nextShapeId++, {-12, -8}, 24, 16, 3));
            doc.features.push_back(s1);
            sm.id = doc.nextId++; sm.sketchId = s1.id; sm.shapeId = 1;
            doc.features.push_back(sm);
            // the rectangle's sides run (-45,-30) -> (45,-30) -> (45,30) -> (-45,30): 1 and 3 are the short ones
            int tips[2];
            for (int side = 0; side < 2; side++) {
                Feature f;
                f.id = doc.nextId++; f.type = FeatureType::Flange; f.name = side ? "Left flange" : "Right flange";
                f.sourceId = sm.id; f.edgeOwner = 0; f.edgeSeg = side ? 3 : 1; f.distance = 28; f.angle = 90;
                doc.features.push_back(f);
                tips[side] = f.id;
            }
            for (int side = 0; side < 2; side++) {
                Feature f;
                f.id = doc.nextId++; f.type = FeatureType::Flange; f.name = side ? "Left lip" : "Right lip";
                f.sourceId = sm.id; f.edgeOwner = tips[side]; f.edgeSeg = 0; f.distance = 12; f.angle = 90; f.holeFlip = true;
                doc.features.push_back(f);
            }
        } else {
            s1.shapes.push_back(makeRect(s1.nextShapeId++, {-60, -20}, 120, 40));
            s1.shapes.push_back(makeCircle(s1.nextShapeId++, {0, 0}, 8));
            for (float x : {-20.0f, 20.0f}) {
                Shape l; l.id = s1.nextShapeId++; l.pts = {{x, -25}, {x, 25}};
                s1.shapes.push_back(l);
            }
            doc.features.push_back(s1);
            sm.id = doc.nextId++; sm.sketchId = s1.id; sm.shapeId = 1;
            doc.features.push_back(sm);
            for (int k = 0; k < 2; k++) {
                Feature b;
                b.id = doc.nextId++; b.type = FeatureType::Bend; b.name = k ? "Bend down" : "Bend up";
                b.sourceId = sm.id; b.sketchId = s1.id; b.shapeId = 3 + k; b.angle = 90; b.holeFlip = k == 1;
                doc.features.push_back(b);
            }
        }
        doc.color = {176, 184, 194, 255};
    }
    return doc;
}

const char* demoName(int n) {
    static const char* names[] = {"",
        "Plate with a boss", "Flange", "Tapered box with lid lip", "Name tag", "Loft: square to round",
        "Turned spool", "M8 bolt and nut", "Socket, plug and lid", "Box with a turning knob", "Round knob",
        "Tab drawn by trimming", "Spring on a base", "Honeycomb panel", "L bracket with rib", "Pegs along an arc",
        "Meshing gears", "Coin with lettering", "Box with push-on lid", "Twisted vase", "Pen cup with lettering", "Print-in-place hinge", "Voronoi panel", "Twisted horn", "Knurled thumb wheel", "Bottle lofted through four shapes",
        "Showcase: gearbox", "Showcase: rocket", "Hinged box (motion study)", "Laptop with a hinged screen", "Pendulum", "Drawer in a cabinet", "Gears turning together",
        "Robot arm (4 joints)", "Gear train with crank (linked joints)", "Cabinet: drawer, doors, latch", "Tower crane (turn, tip, slide)",
        "Sheet metal mounting bracket", "Sheet metal Z bracket", "L plate held by sketch constraints", "Crank, rod and piston (a loop of joints)"};
    return n >= 1 && n <= kDemoCount ? names[n] : "";
}

const std::vector<int>& listedDemos() {
    // the bigger examples: mechanisms with several joints first, then the showcase parts
    static const std::vector<int> list = {33, 40, 34, 35, 36, 39, 26, 27, 37, 7, 21};
    return list;
}
