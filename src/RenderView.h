#pragma once
// What the RENDER workspace keeps on the graphics card and what it is working on. For AppRender.cpp and AppRenderPanel.cpp.
#include "App.h"
#include "Render.h"
#include "RenderTrace.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

constexpr float kRenderPanelW = 300;  // the settings panel docked on the right
constexpr int   kMaxDecals = 4;       // on one body, in the quick picture (the ray tracer takes any number)

// One thing to draw on the graphics card: the part of a body with one material
struct RenderItem {
    Model  model{};
    Matrix xf = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    int    body = 0;
    int    look = 0;   // index into RenderGpu::looks
};
struct RenderLook {
    int   material = 0;
    Color colour{200, 200, 200, 255};
    float rough = 0.3f, scale = 1;
    bool operator==(const RenderLook& o) const { return material == o.material && ColorIsEqual(colour, o.colour) && rough == o.rough && scale == o.scale; }
};
// A decal ready to draw: where it is (before the body is moved), and its picture
struct DecalPic {
    Shared<std::string> data;
    Texture2D tex{};
    int w = 0, h = 0;
    std::shared_ptr<const std::vector<Color>> px;
};
struct DecalSpot { int index = 0, body = 0; Vector3 at{}, right{}, up{}, out{}; float w = 1, h = 1, depth = 1; };

// The part as triangles for the ray tracer: made in the background, the first time it is asked for
struct ShapeBox {
    std::vector<pt::Triangle>  tris;
    std::vector<pt::Body>      bodies;
    std::vector<pt::SharpEdge> edges;
    std::mutex lock;
    std::shared_ptr<const pt::Shapes> made;
    std::shared_ptr<const pt::Shapes> get() {
        std::lock_guard<std::mutex> g(lock);
        if (!made) made = std::make_shared<pt::Shapes>(std::move(tris), std::move(bodies), std::move(edges));
        return made;
    }
};

struct RenderShot {  // a finished render, in the gallery
    std::string path, name;
    int       w = 0, h = 0;
    Texture2D small{};
};

struct App::RenderGpu {
    Shader shade{}, depth{}, resolve{};
    std::map<std::string, int> locs;
    int  at(const char* name) { auto [it, fresh] = locs.insert({name, 0}); if (fresh) it->second = GetShaderLocation(shade, name); return it->second; }
    int    invCountLoc = -1;
    Model  floor{}, sky{};
    RenderTexture2D shadow{}, ground{};
    int    shadowSize = 0;
    Matrix lightVP{}, groundVP{};
    Vector3 groundInfo{};
    float  groundSpan = 1;
    float  shadowWorld = 1;   // mm per shadow map texel
    // what is drawn (filled by App::fillRenderItems)
    std::vector<RenderItem> items;
    std::vector<RenderLook> looks;
    std::vector<int>        triLook;       // by triangle of m_build
    std::vector<int>        triFace;       // which face each of them is on (only when faces have materials or are picked)
    int                     triFaceBuild = -1;   // m_buildCount it is from
    std::vector<int>        lookFace;      // the face each of the scene's faces is now, -1 = gone
    std::vector<Model>      split;         // bodies whose faces differ, cut up by material
    uint64_t                splitStamp = 0;
    std::map<std::pair<int, int>, int> splitAt;  // body, look -> index into split
    std::vector<DecalPic>   pics;          // by decal
    std::vector<DecalSpot>  decals;
    std::shared_ptr<ShapeBox> shapes;
    uint64_t                shapesStamp = 0;
    Vector3 lo{-10, 0, -10}, hi{10, 10, 10};
    RenderScene scene;
    // surroundings
    std::shared_ptr<const rnd::Around> around;
    uint64_t  aroundStamp = 0;
    std::shared_ptr<const rnd::Picture> own;  // the user's .hdr
    std::optional<Shared<std::string>>  ownData;
    Texture2D envSharp{}, envBlur{};
    // the view: quick passes added up while nothing moves, until the traced picture takes over
    RenderTexture2D sample{}, acc{};
    int      viewW = 0, viewH = 0;
    int      passes = 0;
    uint64_t viewStamp = 0, sceneStamp = 0, shadowStamp = 0, groundStamp = 0;
    double   stillSince = 0;
    pt::Job  view;
    bool     viewStarted = false, tracedShown = false;
    Texture2D traced{};
    // a render that is saved
    pt::Job   big;
    bool      bigOpen = false, bigSaved = false;  // the window is open; the picture is in the gallery
    bool      bigFresh = false;           // it has to be written (again)
    float     bigExposure = 1;            // of the surroundings it was made in
    int       bigW = 0, bigH = 0;
    std::string bigName;
    Texture2D bigTex{};
    pt::Tone  bigTone;
    std::vector<Color> bigPx;
    // finished ones
    std::vector<RenderShot> shots;
    bool      shotsRead = false;
    int       shown = -1;                 // the one that is open, -1 = the render of now
    Texture2D shownTex{};
    // material library: a ball of each, made in the background once and kept in a file
    Texture2D balls{};
    std::vector<Color> ballPx;            // all of them in one picture, kBallCols wide
    std::mutex   ballLock;
    std::atomic<int>  ballsMade{0};
    std::atomic<bool> ballsQuit{false};
    int          ballsShown = -1;
    std::thread  ballThread;

    Vector3 centre() const { return Vector3{(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, (lo.z + hi.z) / 2}; }
    float   radius() const;
};
constexpr int kBall = 112, kBallCols = 10;  // pixels, balls in a row
