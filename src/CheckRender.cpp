// Checks for the RENDER workspace: what is saved, materials that follow their face, and the ray tracer. None of it needs a window.
#include "Check.h"
#include "Demos.h"
#include "Document.h"
#include "Modeler.h"
#include "Parameters.h"
#include "Render.h"
#include "RenderTrace.h"

#include "raymath.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {

int s_failures = 0;

// Runs one check: `want` notes what is wrong
void check(const char* name, const char* good, const std::function<void(const std::function<void(bool, const std::string&)>&)>& f) {
    std::vector<std::string> bad;
    f([&](bool c, const std::string& what) { if (!c) bad.push_back(what); });
    std::printf("%s %-24s %s\n", bad.empty() ? "ok  " : "FAIL", name, bad.empty() ? good : bad[0].c_str());
    if (!bad.empty()) s_failures++;
}

// ---- a box 20 x 20 x 20 on the floor, for the ray tracer ----
std::shared_ptr<const pt::Shapes> box(float s = 10) {
    std::vector<pt::Triangle> tris;
    const Vector3 n[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (Vector3 d : n) {
        const Vector3 u = std::fabs(d.y) > 0.5f ? Vector3{0, 0, d.y} : Vector3{0, 1, 0}, r = Vector3CrossProduct(u, d);
        auto at = [&](float a, float b) { return Vector3Scale(Vector3Add(d, Vector3Add(Vector3Scale(r, a), Vector3Scale(u, b))), s); };
        for (int k = 0; k < 2; k++) {
            pt::Triangle t;
            t.a = at(-1, -1); t.b = k ? at(1, 1) : at(1, -1); t.c = k ? at(-1, 1) : at(1, 1);
            t.na = t.nb = t.nc = d;
            tris.push_back(t);
        }
    }
    return std::make_shared<const pt::Shapes>(tris, std::vector<pt::Body>(1), std::vector<pt::SharpEdge>());
}

rnd::Material plain(Color c, float rough, float metal = 0) {
    rnd::Material m = rnd::material(rnd::kDefaultMaterial);
    m.base = c; m.useBodyColour = false; m.rough = rough; m.metal = metal; m.coat = 0; m.pattern = rnd::kPlain;
    return m;
}

pt::Scene sceneOf(const rnd::Material& m, std::shared_ptr<const rnd::Around> around) {
    pt::Scene s;
    s.shapes = box();
    pt::Look l;
    l.material = m;
    l.base = rnd::linear(m.base);
    l.second = rnd::linear(m.second);
    s.looks = {l};
    s.around = around;
    s.floorY = -10.01f;
    s.eye.pos = {0, 60, 100};
    s.eye.forward = Vector3Normalize(Vector3Negate(s.eye.pos));
    s.eye.height = 0.7f;
    return s;
}

std::unique_ptr<pt::Tracer> trace(const pt::Scene& s, int w, int h, int passes) {
    auto t = std::make_unique<pt::Tracer>();
    t->start(std::make_shared<const pt::Scene>(s), w, h, passes, 0);
    for (int k = 0; k < 6000 && !t->done(); k++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    t->stop();
    return t;
}

bool near(Color a, Color b, int by) { return std::abs(a.r - b.r) <= by && std::abs(a.g - b.g) <= by && std::abs(a.b - b.b) <= by; }

BuildResult build(Document& doc) {
    applyParameters(doc);
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc);
    rememberPicks(doc, r);
    return r;
}

}  // namespace

int checkRenderScene() {
    s_failures = 0;

    check("render-library", "materials, groups, search", [](auto want) {
        for (const rnd::Material& m : rnd::kMaterials) {
            want(rnd::matches(m, "") && rnd::matches(m, m.name), std::string("search finds ") + m.name);
            bool in = false;
            for (const std::string& g : rnd::groups()) in = in || g == m.group;
            want(in, std::string("group of ") + m.name);
        }
        want(!rnd::matches(rnd::material(0), "xyzzy"), "search leaves out what doesn't fit");
        // the names in files from before: they must go on meaning the same
        for (const char* n : {"Plastic, glossy", "Aluminium, brushed", "Chrome", "Wood, oak", "Glass"}) want(rnd::findMaterial(n) >= 0, std::string("material is gone: ") + n);
    });

    check("render-saved", "faces, decals, own light, camera", [](auto want) {
        Document doc = makeDemo(26), back;
        RenderScene& s = doc.render;
        s.back = rnd::kBackColour; s.backColour = {10, 20, 30, 255};
        s.contrast = 0.25f; s.warmth = -0.5f; s.saturation = 1.5f; s.edge = 0.5f; s.lens = 85; s.blur = 30;
        s.focusSet = true; s.focus = {1, 2, 3};
        s.size = rnd::kSizeOwn; s.ownW = 1234; s.ownH = 567;
        s.env = rnd::kEnvFile; s.ownName = "sky"; s.ownData = toBase64("not really a picture");
        s.tweaks[2] = {{1, 2, 3, 255}, 0.7f, 2};
        RenderFace f;
        f.body = 1; f.material = rnd::findMaterial("Chrome"); f.face.a = {4, 5, 6}; f.face.n1 = {0, 1, 0}; f.tweak.rough = 0.4f;
        s.faces.push_back(f);
        RenderDecal d;
        d.name = "logo"; d.data = toBase64("png"); d.ext = ".png"; d.body = 1; d.move = {7, 8}; d.width = 9; d.turn = 10; d.opacity = 50; d.mirrored = true;
        d.face = f.face;
        s.decals.push_back(d);
        std::string err;
        const std::string file = saveDocument(doc);
        want(loadDocument(file, back, err), "load: " + err);
        const RenderScene& r = back.render;
        want(r.back == s.back && ColorIsEqual(r.backColour, s.backColour), "backdrop");
        want(r.contrast == s.contrast && r.warmth == s.warmth && r.saturation == s.saturation, "colours of the picture");
        want(r.edge == s.edge && r.lens == s.lens && r.blur == s.blur && r.focusSet && Vector3Equals(r.focus, s.focus), "camera");
        want(r.size == s.size && r.ownW == 1234 && r.ownH == 567, "own size");
        want(r.env == rnd::kEnvFile && r.ownName == "sky" && r.ownData == s.ownData, "own light");
        want(r.tweaks.size() == 1 && r.tweaks.count(2) && r.tweaks.at(2) == s.tweaks.at(2), "changed material");
        want(r.faces.size() == 1 && r.faces[0].body == 1 && r.faces[0].material == f.material && r.faces[0].tweak == f.tweak && Vector3Equals(r.faces[0].face.a, f.face.a), "material of a face");
        want(r.decals.size() == 1 && r.decals[0].data == d.data && r.decals[0].move.y == 8 && r.decals[0].width == 9 && r.decals[0].turn == 10 && r.decals[0].opacity == 50 && r.decals[0].mirrored, "decal");
        want(saveDocument(back) == file, "saved again it is another file");
        // a design from before: only a plain backdrop, yes or no
        Document old = makeDemo(1);
        old.render.back = rnd::kBackPlain;
        old.render.env = 2;
        want(loadDocument(saveDocument(old), back, err) && back.render.back == rnd::kBackPlain && back.render.env == 2, "plain backdrop of older files");
    });

    check("render-face-follows", "a material stays on its face when the part changes", [](auto want) {
        Document doc;
        Feature sk;
        sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "S";
        Shape s;
        s.id = sk.nextShapeId++; s.type = ShapeType::Rect; s.w = 40; s.h = 20;
        sk.shapes.push_back(s);
        doc.features.push_back(sk);
        Feature ex;
        ex.id = doc.nextId++; ex.type = FeatureType::Extrude; ex.name = "Box"; ex.sketchId = sk.id; ex.shapeId = 1; ex.body = 1; ex.distance = 10;
        doc.features.push_back(ex);
        BuildResult r = build(doc);
        want(r.bodyIds.size() == 1, "one body");
        if (r.bodyIds.empty()) return;
        // the face furthest along +y
        RenderFace f;
        f.body = r.bodyIds[0];
        float top = -1e9f;
        for (const Triangle3& t : r.tris) if (t.normal.y > 0.99f && t.a.y > top) { top = t.a.y; f.face.a = Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3); f.face.n1 = t.normal; }
        doc.render.faces.push_back(f);
        r = build(doc);
        want(r.lookFaces.size() == 1 && r.lookFaces[0].found, "found where it was picked");
        doc.features[1].distance = 35;
        doc.features[0].shapes[0].w = 90;
        r = build(doc);
        want(r.lookFaces.size() == 1 && r.lookFaces[0].found && r.lookFaces[0].normal.y > 0.99f, "found on the bigger part");
        float now = -1e9f;
        for (const Triangle3& t : r.tris) now = std::max(now, t.a.y);
        want(r.lookFaces.size() == 1 && std::fabs(r.lookFaces[0].on.y - now) < 0.01f, "it is the top again");
        doc.render.faces[0].body = 999;
        r = build(doc);
        want(r.lookFaces.size() == 1 && !r.lookFaces[0].found, "a body that is gone has no face");
    });

    check("render-light", "surroundings, HDR pictures", [](auto want) {
        for (int e = 0; e < rnd::kEnvCount; e++) {
            const auto a = rnd::makeAround(e, 50, 0.45f);
            bool good = a && a->all.w > 0 && a->exposure > 0;
            for (const Vector3& c : a->all.px) good = good && std::isfinite(c.x + c.y + c.z) && c.x >= 0 && c.y >= 0 && c.z >= 0;
            want(good, std::string("surroundings: ") + rnd::kEnvNames[e]);
        }
        rnd::Picture p, q;
        p.w = 16; p.h = 8;
        for (int i = 0; i < 128; i++) p.px.push_back({0.01f * i, 3.0f, i == 20 ? 5000.0f : 0.5f});
        std::string err;
        want(rnd::readHdr(rnd::writeHdr(p), q, err) && q.w == 16 && q.h == 8, "read an HDR picture");
        for (size_t i = 0; i < q.px.size() && i < p.px.size(); i++) want(Vector3Distance(p.px[i], q.px[i]) <= 0.01f * Vector3Length(p.px[i]) + 1e-3f, "light in the HDR picture");
        want(!rnd::readHdr("this is not a picture", q, err) && !err.empty(), "say no to another file");
        want(!rnd::readHdr(rnd::writeHdr(p).substr(0, 90), q, err), "say no to half a file");
    });

    check("render-tracer", "backdrop, shadow, light kept, decal, see-through", [](auto want) {
        const auto studio = rnd::makeAround(0, 50, 0.45f);
        const pt::Tone tone = {studio->exposure};
        const int W = 60, H = 40;
        // one colour behind the part: exactly that colour, also on the floor away from it
        pt::Scene s = sceneOf(plain({200, 200, 200, 255}, 0.5f), studio);
        const Color back = {120, 40, 200, 255};
        s.turn = 90;
        s.back = rnd::kBackColour;
        s.backColour = pt::lightFor(back, tone.exposure);
        auto t = trace(s, W, H, 16);
        std::vector<Color> px = t->picture(tone, true);
        want(px.size() == (size_t)W * H, "size of the picture");
        if (px.size() != (size_t)W * H) return;
        want(near(px[0], back, 2) && near(px[W - 1], back, 2), "the backdrop has the chosen colour");
        // the floor beside the box is the same colour, only darker (the box itself is grey)
        int shaded = 0;
        for (const Color& c : px) shaded += c.b > c.g * 2 && c.b < 175;
        want(shaded > 15, "the part casts a shadow on the floor");
        // nothing behind it
        s.back = rnd::kBackNone;
        s.floor = false;
        px = trace(s, W, H, 8)->picture(tone, true);
        want(px[0].a == 0 && px[(size_t)H / 2 * W + W / 2].a == 255, "see-through behind the part");
        // the same light from everywhere: a white part gives back what it gets, never more
        rnd::Picture even;
        even.w = 64; even.h = 32;
        even.px.assign(64 * 32, Vector3{1, 1, 1});
        const auto all = rnd::makeAround(rnd::kEnvFile, 50, 0.45f, &even);
        for (float metal : {0.0f, 1.0f})
            for (float rough : {0.05f, 0.35f, 0.8f}) {
                pt::Scene w = sceneOf(plain(WHITE, rough, metal), all);
                w.floor = false;
                const auto e = trace(w, 24, 16, 64);
                const float l = e->light(12, 8).y;
                char buf[96];
                std::snprintf(buf, sizeof(buf), "light kept, metal %.0f rough %.2f: %.3f", metal, rough, l);
                want(l > 0.78f && l < 1.03f, buf);
            }
        // a red picture on top of the box
        pt::Scene d = sceneOf(plain({230, 230, 230, 255}, 0.6f), studio);
        pt::Decal o;
        o.at = {0, 10, 0}; o.right = {1, 0, 0}; o.up = {0, 0, -1}; o.out = {0, 1, 0};
        o.w = o.h = 14; o.depth = 2; o.picW = 1; o.picH = 1;
        o.pic = std::make_shared<const std::vector<Color>>(1, Color{220, 0, 0, 255});
        d.decals = {o};
        px = trace(d, W, H, 16)->picture(tone, true);
        int red = 0;
        for (const Color& c : px) red += c.r > 100 && c.r > c.g * 2;
        want(red > 8 && red < 40, "the decal is on its face: " + std::to_string(red) + " points");
    });
    return s_failures;
}
