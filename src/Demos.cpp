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
    if (n == 26) {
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
    return doc;
}

const char* demoName(int n) {
    static const char* names[] = {"",
        "Plate with a boss", "Flange", "Tapered box with lid lip", "Name tag", "Loft: square to round",
        "Turned spool", "M8 bolt and nut", "Socket, plug and lid", "Box with a turning knob", "Round knob",
        "Tab drawn by trimming", "Spring on a base", "Honeycomb panel", "L bracket with rib", "Pegs along an arc",
        "Meshing gears", "Coin with lettering", "Box with push-on lid", "Twisted vase", "Pen cup with lettering", "Print-in-place hinge", "Voronoi panel", "Twisted horn", "Knurled thumb wheel", "Bottle lofted through four shapes", "Hinged box (motion study)"};
    return n >= 1 && n <= kDemoCount ? names[n] : "";
}
