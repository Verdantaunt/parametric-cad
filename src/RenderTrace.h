#pragma once
// The ray tracer of the RENDER workspace: follows light backwards from the eye through the scene, so shadows, reflections,
// light that bounces from one part to the next, and glass come out the way they do in a photo. Works on the processor, on
// all its cores, and needs no graphics card, so --check can test it. The picture gets smoother pass by pass; what grain is
// left is smoothed away with the help of the shapes and colours behind it (Tracer::picture).
//
// The library, the surroundings and the saved scene are in Render.h / Document.h, the workspace in AppRender.cpp.
#include "Render.h"

#include "raylib.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace pt {

// ---- shapes: made again only when the part changes or moves --------------------------------------
struct Triangle {
    Vector3 a, b, c;      // where it stands in the scene
    Vector3 na, nb, nc;   // smooth normals at the corners
    int     body = 0;     // index into Shapes::bodies
    int     look = 0;     // index into Looks::list
};
struct SharpEdge { Vector3 a, b, n1, n2; };  // an outside corner of the part, that Look::edge rounds
struct Body {
    Matrix toPart = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};  // from the scene to where the body was made: its pattern moves along with it
    int    id = 0;
};
class Shapes {
public:
    Shapes(std::vector<Triangle> tris, std::vector<Body> bodies, std::vector<SharpEdge> edges);
    ~Shapes();
    Vector3 lo{0, 0, 0}, hi{0, 0, 0};
    size_t  size() const;
    struct Data;
    const Data& data() const { return *m_data; }
private:
    std::unique_ptr<Data> m_data;
};

// ---- how they look ---------------------------------------------------------------------------------
struct Look {
    rnd::Material material;            // colours in it are ignored, these are used:
    Vector3 base{0.5f, 0.5f, 0.5f};    // linear
    Vector3 second{0.2f, 0.2f, 0.2f};
};
struct Decal {
    int     body = 0;                  // index into Shapes::bodies
    Vector3 at, right, up, out;        // middle, and the way it is turned (scene)
    float   w = 10, h = 10, depth = 5; // mm; how far from its plane it still sticks
    float   opacity = 1;
    int     picW = 0, picH = 0;
    std::shared_ptr<const std::vector<Color>> pic;
};
struct Eye {
    Vector3 pos{0, 0, 100}, forward{0, 0, -1}, up{0, 1, 0};
    float   height = 1;                // of the picture, 1 mm in front of the eye; in all when flat
    bool    flat = false;              // no perspective
    float   focus = 100, blur = 0;     // sharp at this distance; radius of the lens opening, mm
};
struct Scene {
    std::shared_ptr<const Shapes>      shapes;
    std::vector<Look>                  looks;   // by Triangle::look
    std::vector<Decal>                 decals;
    std::shared_ptr<const rnd::Around> around;  // light and backdrop
    float   turn = 0;                  // degrees the surroundings are turned
    int     back = 0;                  // rnd::Back
    Vector3 backColour{1, 1, 1};       // linear light, for Back::Colour
    bool    floor = true;
    float   floorY = 0;
    float   mirror = 0;                // how much the floor reflects, 0..1
    float   mirrorRough = 0.2f;
    float   edge = 0;                  // sharp outside corners look rounded by this radius, mm
    Eye     eye;
};

// ---- the picture ------------------------------------------------------------------------------------
struct Tone { float exposure = 1, contrast = 0, warmth = 0, saturation = 1; };
Color   tone(Vector3 light, const Tone& t);     // light -> what is shown
Vector3 lightFor(Color shown, float exposure);  // the light that is shown as this colour (Tone with only exposure)

class Tracer {
public:
    Tracer() = default;
    ~Tracer() { stop(); }
    Tracer(const Tracer&) = delete;
    Tracer& operator=(const Tracer&) = delete;
    // Starts in the background. clean: parts of the picture with less grain than this are left alone (0 = never).
    void  start(std::shared_ptr<const Scene> scene, int w, int h, int passes, float clean, int threads = 0);
    void  stop();                      // waits for the threads
    bool  running() const { return m_running > 0; }
    bool  done() const { return m_w > 0 && m_left == 0; }
    float progress() const;            // 0..1
    int   passes() const;                      // on average; 0 until every pixel has had one
    int   width() const { return m_w; }
    int   height() const { return m_h; }
    // The picture as it is now (also while it runs). smooth: take the grain away.
    std::vector<Color> picture(const Tone& t, bool smooth, const std::atomic<bool>* quit = nullptr) const;  // quit: gives up when it turns true
    // The light in one pixel, averaged (tests)
    Vector3 light(int x, int y) const;
private:
    struct Pixel { float r = 0, g = 0, b = 0, a = 0, sq = 0; float cr = 0, cg = 0, cb = 0, cq = 0, nx = 0, ny = 0, nz = 0, aimed = 0, reached = 0; };
    struct Tile { std::atomic_flag busy = ATOMIC_FLAG_INIT; int passes = 0; bool done = false; };
    void work();
    void settle(Tile& t, int tx, int ty);
    std::shared_ptr<const Scene> m_scene;
    int   m_w = 0, m_h = 0, m_tw = 0, m_th = 0, m_goal = 0;
    float m_clean = 0;
    std::vector<Pixel> m_px;
    std::unique_ptr<Tile[]> m_tiles;
    std::vector<std::thread> m_threads;
    std::atomic<int64_t> m_next{0};
    std::atomic<int64_t> m_work{0};       // tile passes done or not needed
    std::atomic<int> m_left{0}, m_running{0}, m_first{0};
    std::atomic<bool> m_quit{false};
};

// A render that looks after itself in the background: makes the scene, traces it and shapes the picture now and then.
class Job {
public:
    Job() = default;
    ~Job() { stop(); }
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;
    // make: called in the background. every: seconds between pictures while it runs (0: only the finished one)
    void  start(std::function<std::shared_ptr<const Scene>()> make, int w, int h, int passes, float clean, const Tone& tone, double every);
    void  stop();
    void  finish() { m_enough = true; }     // no more passes: shape the picture from what there is
    void  setTone(const Tone& t);           // also when it is done
    bool  take(std::vector<Color>& picture);  // true: here is a newer picture (w x h)
    bool  active() const { return m_thread.joinable(); }
    bool  done() const { return m_done; }     // traced to the end, and the picture is ready to take or taken
    float progress() const { return m_done ? 1.0f : m_tracer.progress(); }
    int   passes() const { return m_tracer.passes(); }
    int   width() const { return m_w; }
    int   height() const { return m_h; }
    double seconds() const { return m_seconds; }
private:
    void run();
    std::function<std::shared_ptr<const Scene>()> m_make;
    Tracer m_tracer;
    int    m_w = 0, m_h = 0, m_passes = 0;
    float  m_clean = 0;
    double m_every = 0;
    std::thread m_thread;
    std::mutex  m_lock;               // for what is below
    Tone   m_tone;
    int    m_toneNo = 0;
    std::vector<Color> m_picture;
    bool   m_fresh = false;
    std::atomic<bool> m_quit{false}, m_done{false}, m_enough{false};
    std::atomic<double> m_seconds{0};
};

const char* patternSource();  // the surfaces of RenderPatterns.h as GLSL
int cores();  // threads worth using, one is left for the window

}  // namespace pt
