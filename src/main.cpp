// ParametricCAD - sketch on the ground plane, extrude into solids, export STL.
//
// Units are millimetres. The sketch plane is the ground (X/Z), Y points up.

#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

#include "FileDialog.h"
#include "Geometry.h"
#include "OrbitCamera.h"
#include "StlExport.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Document: everything the user has made. Copying it is how undo works.
// ---------------------------------------------------------------------------
struct Profile {
    Polygon2 pts;
    bool     closed   = false;
    bool     isCircle = false;
    Vector2  center{};   // only for circles
};

struct BodyDef {
    Polygon2              outer;
    std::vector<Polygon2> holes;
    float                 height = 10.0f;
};

struct Document {
    std::vector<Profile> profiles;
    std::vector<BodyDef> bodies;
};

// A body ready to draw: the triangles, the outline edges and the GPU model.
struct Body {
    std::vector<Triangle3>                    tris;
    std::vector<std::pair<Vector3, Vector3>> edges;
    Model                                     model{};
    bool                                      loaded = false;
};

// ---------------------------------------------------------------------------
// Shading: a tiny shader that lights the model from the camera, like most CAD apps.
// ---------------------------------------------------------------------------
static const char* kVertexShader = R"(
#version 330
in vec3 vertexPosition;
in vec3 vertexNormal;
uniform mat4 mvp;
uniform mat4 matModel;
out vec3 fragPos;
out vec3 fragNormal;
void main() {
    fragPos = vec3(matModel * vec4(vertexPosition, 1.0));
    fragNormal = vertexNormal;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

static const char* kFragmentShader = R"(
#version 330
in vec3 fragPos;
in vec3 fragNormal;
uniform vec4 colDiffuse;
uniform vec3 viewPos;
out vec4 finalColor;
void main() {
    vec3 n = normalize(fragNormal);
    vec3 toCam = normalize(viewPos - fragPos);
    vec3 key = normalize(vec3(0.3, 1.0, 0.5));
    float light = 0.30 + 0.55 * max(dot(n, toCam), 0.0) + 0.25 * max(dot(n, key), 0.0);
    finalColor = vec4(colDiffuse.rgb * min(light, 1.1), colDiffuse.a);
}
)";

static Body makeBody(const Polygon2& outer, const std::vector<Polygon2>& holes, float height, Shader shader) {
    Body body;
    body.tris  = extrude(outer, holes, height);
    body.edges = extrudeEdges(outer, holes, height);
    if (body.tris.empty()) return body;

    Mesh mesh{};
    mesh.triangleCount = (int)body.tris.size();
    mesh.vertexCount   = mesh.triangleCount * 3;
    mesh.vertices = (float*)MemAlloc(mesh.vertexCount * 3 * sizeof(float));
    mesh.normals  = (float*)MemAlloc(mesh.vertexCount * 3 * sizeof(float));
    int k = 0;
    for (const Triangle3& t : body.tris) {
        for (Vector3 v : {t.a, t.b, t.c}) {
            mesh.vertices[k] = v.x;        mesh.vertices[k + 1] = v.y;        mesh.vertices[k + 2] = v.z;
            mesh.normals[k]  = t.normal.x; mesh.normals[k + 1]  = t.normal.y; mesh.normals[k + 2]  = t.normal.z;
            k += 3;
        }
    }
    UploadMesh(&mesh, false);
    body.model = LoadModelFromMesh(mesh);
    body.model.materials[0].shader = shader;
    body.loaded = true;
    return body;
}

static void freeBody(Body& body) {
    if (body.loaded) UnloadModel(body.model);
    body = Body{};
}

// ---------------------------------------------------------------------------
// The application
// ---------------------------------------------------------------------------
enum class Tool { Select, Line, Rect, Circle, Extrude };

struct ToolbarButton {
    const char* label;
    const char* key;
    int         action;  // 0..4 = Tool, 10 = undo, 11 = delete, 12 = export
};

static const ToolbarButton kButtons[] = {
    {"Select", "S", 0}, {"Line", "L", 1}, {"Rectangle", "R", 2}, {"Circle", "C", 3}, {"Extrude", "E", 4},
    {"Undo", "Ctrl+Z", 10}, {"Delete", "Del", 11}, {"Export STL", "Ctrl+S", 12},
};

const Color kBackground  = {236, 239, 243, 255};
const Color kSketchColor = {30, 70, 160, 255};
const Color kOpenColor   = {120, 120, 130, 255};
const Color kHighlight   = {235, 120, 20, 255};
const Color kBodyColor   = {150, 175, 205, 255};
const Color kEdgeColor   = {40, 45, 60, 255};

class App {
public:
    App(int argc, char** argv);
    ~App();
    void run();

private:
    // input + logic
    void handleInput();
    void handleTyping();
    void onViewportClick();
    void commitCurrent(bool fromEnter);
    void cancelCurrent();
    void setTool(Tool t);
    void doAction(int action);
    void startExtrude(int profileIndex);
    void deleteSelection();
    void exportStl();
    void pushUndo();
    void undo();
    void rebuildBodies();

    // helpers
    bool    mouseOverUi() const;
    bool    mouseOnPlane(Vector2& out) const;
    Vector2 snapPoint(Vector2 raw, bool& snapped) const;
    Vector2 currentPoint();  // where the next sketch point would go
    float   typedValue(int field, bool& has) const;
    int     pickProfile(Vector2 p) const;
    int     pickBody(float& hitDistance) const;
    std::vector<Polygon2> holesFor(int profileIndex) const;
    float   pixelSize() const;  // roughly how many mm one pixel is at the target
    void    message(const std::string& text);

    // drawing
    void draw();
    void drawGrid() const;
    void drawProfile(const Profile& p, Color c, bool fill) const;
    void drawBody(const Body& b, Color c) const;
    void drawToolbar();
    void drawStatus();
    void drawLabel(Vector3 at, const std::string& text) const;

    OrbitCamera m_orbit;
    Shader      m_shader{};
    int         m_viewPosLoc = -1;

    Document              m_doc;
    std::vector<Document> m_undo;
    std::vector<Body>     m_bodies;

    Tool   m_tool = Tool::Select;
    // in-progress sketch state
    std::vector<Vector2> m_linePts;
    bool                 m_started = false;  // rectangle corner / circle centre placed
    Vector2              m_start{};
    // typed dimensions
    std::string m_fields[2];
    int         m_activeField = 0;
    // selection
    int m_selProfile = -1, m_selBody = -1;
    int m_hoverProfile = -1, m_hoverBody = -1;
    // extrude
    int   m_extrudeProfile = -1;
    float m_extrudeMouseY  = 0.0f;
    float m_extrudeHeight  = 10.0f;
    float m_previewHeight  = 0.0f;
    Body  m_preview;
    // snapping marker
    bool    m_snapped = false;
    Vector2 m_mouse2D{};
    bool    m_mouseValid = false;
    // messages
    std::string m_message;
    double      m_messageTime = -100.0;
    // test hooks
    std::string m_screenshot;
    std::string m_exportTest;
    int         m_frame = 0;
};

App::App(int argc, char** argv) {
    bool demo = false;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--demo")) demo = true;
        if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) m_screenshot = argv[++i];
        if (!std::strcmp(argv[i], "--export-test") && i + 1 < argc) m_exportTest = argv[++i];
    }

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
    InitWindow(1400, 850, "ParametricCAD");
    SetExitKey(KEY_NULL);  // Esc cancels tools instead of quitting
    SetTargetFPS(60);
    rlSetClipPlanes(0.5, 50000.0);

    m_shader     = LoadShaderFromMemory(kVertexShader, kFragmentShader);
    m_viewPosLoc = GetShaderLocation(m_shader, "viewPos");

    if (demo) {
        Profile plate;
        plate.closed = true;
        plate.pts = {{-40, -25}, {40, -25}, {40, 25}, {-40, 25}};
        m_doc.profiles.push_back(plate);
        for (float cx : {-22.0f, 22.0f}) {
            Profile c;
            c.closed = c.isCircle = true;
            c.center = {cx, 0};
            for (int i = 0; i < 96; i++) {
                float a = i * 2.0f * PI / 96;
                c.pts.push_back({cx + 9 * std::cos(a), 9 * std::sin(a)});
            }
            m_doc.profiles.push_back(c);
        }
        m_doc.bodies.push_back({plate.pts, {m_doc.profiles[1].pts, m_doc.profiles[2].pts}, 8.0f});
        Profile tri;
        tri.closed = true;
        tri.pts = {{60, -20}, {100, -20}, {80, 15}};
        m_doc.profiles.push_back(tri);
        m_selProfile = 3;
        rebuildBodies();
    }
}

App::~App() {
    for (Body& b : m_bodies) freeBody(b);
    freeBody(m_preview);
    UnloadShader(m_shader);
    CloseWindow();
}

void App::run() {
    while (!WindowShouldClose()) {
        handleInput();
        draw();
        m_frame++;
        if (!m_exportTest.empty() && m_frame == 2) {
            std::vector<Triangle3> all;
            for (const Body& b : m_bodies) all.insert(all.end(), b.tris.begin(), b.tris.end());
            writeStl(m_exportTest, all);
            if (m_screenshot.empty()) break;
        }
        if (!m_screenshot.empty() && m_frame == 5) {
            TakeScreenshot(m_screenshot.c_str());
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------
void App::message(const std::string& text) {
    m_message     = text;
    m_messageTime = GetTime();
}

bool App::mouseOverUi() const {
    Vector2 m = GetMousePosition();
    return m.y < 52 || m.y > GetScreenHeight() - 36;
}

float App::pixelSize() const {
    float fovy = m_orbit.camera().fovy * DEG2RAD;
    return 2.0f * m_orbit.distance() * std::tan(fovy / 2) / (float)GetScreenHeight();
}

bool App::mouseOnPlane(Vector2& out) const {
    Ray ray = GetScreenToWorldRay(GetMousePosition(), m_orbit.camera());
    if (std::fabs(ray.direction.y) < 1e-6f) return false;
    float t = -ray.position.y / ray.direction.y;
    if (t <= 0) return false;
    out = {ray.position.x + ray.direction.x * t, ray.position.z + ray.direction.z * t};
    return true;
}

Vector2 App::snapPoint(Vector2 raw, bool& snapped) const {
    float tol = pixelSize() * 10.0f;
    float best = tol;
    Vector2 result = raw;
    snapped = false;
    auto consider = [&](Vector2 p) {
        float d = Vector2Distance(raw, p);
        if (d < best) { best = d; result = p; snapped = true; }
    };
    for (const Profile& p : m_doc.profiles) {
        if (p.isCircle) consider(p.center);
        else for (Vector2 v : p.pts) consider(v);
    }
    for (Vector2 v : m_linePts) consider(v);
    consider({0, 0});
    if (snapped || IsKeyDown(KEY_LEFT_ALT)) return result;

    // Snap to a 1 mm grid (5 mm when zoomed far out).
    float step = pixelSize() > 0.5f ? 5.0f : 1.0f;
    return {std::round(raw.x / step) * step, std::round(raw.y / step) * step};
}

float App::typedValue(int field, bool& has) const {
    has = false;
    const std::string& s = m_fields[field];
    if (s.empty() || s == "-" || s == ".") return 0.0f;
    has = true;
    return (float)std::atof(s.c_str());
}

Vector2 App::currentPoint() {
    Vector2 p = m_mouse2D;
    if (m_tool == Tool::Line && !m_linePts.empty()) {
        Vector2 last = m_linePts.back();
        Vector2 d = Vector2Subtract(p, last);
        // Lock to horizontal/vertical when close, like most CAD sketchers.
        if (!m_snapped) {
            if (std::fabs(d.y) < std::fabs(d.x) * 0.07f) p.y = last.y;
            else if (std::fabs(d.x) < std::fabs(d.y) * 0.07f) p.x = last.x;
            d = Vector2Subtract(p, last);
        }
        bool has;
        float len = typedValue(0, has);
        if (has && Vector2Length(d) > 1e-4f) p = Vector2Add(last, Vector2Scale(Vector2Normalize(d), len));
    }
    return p;
}

int App::pickProfile(Vector2 p) const {
    int   best = -1;
    float bestArea = 1e30f;
    for (size_t i = 0; i < m_doc.profiles.size(); i++) {
        const Profile& pr = m_doc.profiles[i];
        if (!pr.closed || !pointInPolygon(p, pr.pts)) continue;
        float a = std::fabs(signedArea(pr.pts));
        if (a < bestArea) { bestArea = a; best = (int)i; }
    }
    if (best >= 0) return best;
    // Open polylines: pick when close to a segment.
    float tol = pixelSize() * 6.0f;
    for (size_t i = 0; i < m_doc.profiles.size(); i++) {
        const Profile& pr = m_doc.profiles[i];
        if (pr.closed) continue;
        for (size_t k = 0; k + 1 < pr.pts.size(); k++) {
            Vector2 a = pr.pts[k], b = pr.pts[k + 1], ab = Vector2Subtract(b, a);
            float t = Clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-9f), 0, 1);
            if (Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t))) < tol) return (int)i;
        }
    }
    return -1;
}

int App::pickBody(float& hitDistance) const {
    Ray ray = GetScreenToWorldRay(GetMousePosition(), m_orbit.camera());
    int best = -1;
    hitDistance = 1e30f;
    for (size_t i = 0; i < m_bodies.size(); i++) {
        if (!m_bodies[i].loaded) continue;
        RayCollision hit = GetRayCollisionMesh(ray, m_bodies[i].model.meshes[0], MatrixIdentity());
        if (hit.hit && hit.distance < hitDistance) { hitDistance = hit.distance; best = (int)i; }
    }
    return best;
}

std::vector<Polygon2> App::holesFor(int index) const {
    const Polygon2& outer = m_doc.profiles[index].pts;
    std::vector<int> inside;
    for (size_t j = 0; j < m_doc.profiles.size(); j++) {
        if ((int)j == index || !m_doc.profiles[j].closed) continue;
        if (polygonInsidePolygon(m_doc.profiles[j].pts, outer)) inside.push_back((int)j);
    }
    // Only direct holes: skip shapes that sit inside another hole.
    std::vector<Polygon2> holes;
    for (int j : inside) {
        bool nested = false;
        for (int k : inside)
            if (k != j && polygonInsidePolygon(m_doc.profiles[j].pts, m_doc.profiles[k].pts)) nested = true;
        if (!nested) holes.push_back(m_doc.profiles[j].pts);
    }
    return holes;
}

void App::pushUndo() {
    m_undo.push_back(m_doc);
    if (m_undo.size() > 200) m_undo.erase(m_undo.begin());
}

void App::undo() {
    if (m_tool != Tool::Select && (m_started || !m_linePts.empty() || m_extrudeProfile >= 0)) {
        cancelCurrent();
        return;
    }
    if (m_undo.empty()) { message("Nothing to undo"); return; }
    m_doc = m_undo.back();
    m_undo.pop_back();
    m_selProfile = m_selBody = -1;
    rebuildBodies();
}

void App::rebuildBodies() {
    for (Body& b : m_bodies) freeBody(b);
    m_bodies.clear();
    for (const BodyDef& d : m_doc.bodies) m_bodies.push_back(makeBody(d.outer, d.holes, d.height, m_shader));
}

void App::setTool(Tool t) {
    cancelCurrent();
    if (t == Tool::Extrude) {
        if (m_selProfile >= 0 && m_doc.profiles[m_selProfile].closed) { startExtrude(m_selProfile); return; }
        message("Click a closed shape to extrude it");
    }
    m_tool = t;
    if (t != Tool::Select && t != Tool::Extrude) m_selProfile = m_selBody = -1;
}

void App::cancelCurrent() {
    // Esc on an unfinished polyline keeps what's been drawn so far.
    if (m_tool == Tool::Line && m_linePts.size() >= 2) {
        pushUndo();
        Profile p;
        p.pts = m_linePts;
        m_doc.profiles.push_back(p);
    }
    m_linePts.clear();
    m_started = false;
    m_fields[0].clear();
    m_fields[1].clear();
    m_activeField = 0;
    if (m_extrudeProfile >= 0) {
        m_extrudeProfile = -1;
        freeBody(m_preview);
        m_tool = Tool::Select;
    }
}

void App::startExtrude(int index) {
    m_tool           = Tool::Extrude;
    m_extrudeProfile = index;
    m_selProfile     = index;
    m_extrudeMouseY  = GetMousePosition().y;
    m_extrudeHeight  = 10.0f;
    m_previewHeight  = 0.0f;
    m_fields[0].clear();
}

void App::deleteSelection() {
    if (m_selBody >= 0) {
        pushUndo();
        m_doc.bodies.erase(m_doc.bodies.begin() + m_selBody);
        m_selBody = -1;
        rebuildBodies();
    } else if (m_selProfile >= 0) {
        pushUndo();
        m_doc.profiles.erase(m_doc.profiles.begin() + m_selProfile);
        m_selProfile = -1;
    } else {
        message("Select a shape or body first");
    }
}

void App::exportStl() {
    std::vector<Triangle3> all;
    for (const Body& b : m_bodies) all.insert(all.end(), b.tris.begin(), b.tris.end());
    if (all.empty()) { message("Nothing to export yet: extrude something first"); return; }
    std::string path = saveStlDialog();
    if (path.empty()) return;
    if (writeStl(path, all)) message("Saved " + path);
    else message("Could not write " + path);
}

void App::doAction(int action) {
    if (action <= 4) setTool((Tool)action);
    else if (action == 10) undo();
    else if (action == 11) deleteSelection();
    else if (action == 12) exportStl();
}

void App::commitCurrent(bool fromEnter) {
    bool hasA, hasB;
    float a = typedValue(0, hasA);
    float b = typedValue(1, hasB);

    switch (m_tool) {
    case Tool::Line: {
        if (m_linePts.empty()) {
            if (fromEnter) return;
            m_linePts.push_back(m_mouse2D);
            return;
        }
        if (fromEnter && !hasA) {  // Enter with nothing typed finishes the polyline
            cancelCurrent();
            return;
        }
        Vector2 p = currentPoint();
        if (Vector2Distance(p, m_linePts.back()) < 1e-4f) return;
        if (m_linePts.size() >= 3 && Vector2Distance(p, m_linePts.front()) < 1e-4f) {
            pushUndo();
            Profile prof;
            prof.pts    = m_linePts;
            prof.closed = true;
            m_doc.profiles.push_back(prof);
            m_linePts.clear();
        } else {
            m_linePts.push_back(p);
        }
        m_fields[0].clear();
        return;
    }
    case Tool::Rect: {
        if (!m_started) {
            if (fromEnter) return;
            m_start = m_mouse2D;
            m_started = true;
            return;
        }
        Vector2 d = Vector2Subtract(m_mouse2D, m_start);
        float w = hasA ? std::copysign(std::fabs(a), d.x == 0 ? 1.0f : d.x) : d.x;
        float h = hasB ? std::copysign(std::fabs(b), d.y == 0 ? 1.0f : d.y) : d.y;
        if (std::fabs(w) < 1e-4f || std::fabs(h) < 1e-4f) return;
        pushUndo();
        Profile prof;
        prof.closed = true;
        prof.pts = {m_start, {m_start.x + w, m_start.y}, {m_start.x + w, m_start.y + h}, {m_start.x, m_start.y + h}};
        m_doc.profiles.push_back(prof);
        m_started = false;
        m_fields[0].clear(); m_fields[1].clear(); m_activeField = 0;
        return;
    }
    case Tool::Circle: {
        if (!m_started) {
            if (fromEnter) return;
            m_start = m_mouse2D;
            m_started = true;
            return;
        }
        float r = hasA ? std::fabs(a) / 2.0f : Vector2Distance(m_start, m_mouse2D);
        if (r < 1e-4f) return;
        pushUndo();
        Profile prof;
        prof.closed = prof.isCircle = true;
        prof.center = m_start;
        int segments = 96;
        for (int i = 0; i < segments; i++) {
            float ang = i * 2.0f * PI / segments;
            prof.pts.push_back({m_start.x + r * std::cos(ang), m_start.y + r * std::sin(ang)});
        }
        m_doc.profiles.push_back(prof);
        m_started = false;
        m_fields[0].clear();
        return;
    }
    case Tool::Extrude: {
        if (m_extrudeProfile < 0) return;
        float h = hasA ? a : m_extrudeHeight;
        if (std::fabs(h) < 1e-4f) return;
        pushUndo();
        m_doc.bodies.push_back({m_doc.profiles[m_extrudeProfile].pts, holesFor(m_extrudeProfile), h});
        rebuildBodies();
        m_extrudeProfile = -1;
        freeBody(m_preview);
        m_fields[0].clear();
        m_tool = Tool::Select;
        m_selProfile = -1;
        m_selBody = (int)m_bodies.size() - 1;
        return;
    }
    case Tool::Select:
        return;
    }
}

void App::onViewportClick() {
    if (m_tool == Tool::Select || (m_tool == Tool::Extrude && m_extrudeProfile < 0)) {
        float bodyDist;
        int body = pickBody(bodyDist);
        int prof = m_mouseValid ? pickProfile(m_mouse2D) : -1;
        // A body in front of the sketch plane wins.
        Ray ray = GetScreenToWorldRay(GetMousePosition(), m_orbit.camera());
        float planeDist = std::fabs(ray.direction.y) > 1e-6f ? -ray.position.y / ray.direction.y : 1e30f;
        if (body >= 0 && (prof < 0 || bodyDist < planeDist - 0.01f)) prof = -1;
        else body = -1;

        if (m_tool == Tool::Extrude) {
            if (prof >= 0 && m_doc.profiles[prof].closed) startExtrude(prof);
            else message("Pick a closed shape (rectangle, circle or closed polyline)");
            return;
        }
        m_selProfile = prof;
        m_selBody    = body;
        return;
    }
    commitCurrent(false);
}

void App::handleTyping() {
    bool typingAllowed = (m_tool == Tool::Line && !m_linePts.empty()) ||
                         ((m_tool == Tool::Rect || m_tool == Tool::Circle) && m_started) ||
                         (m_tool == Tool::Extrude && m_extrudeProfile >= 0);
    int ch;
    while ((ch = GetCharPressed()) != 0) {
        if (!typingAllowed) continue;
        std::string& f = m_fields[m_activeField];
        if (ch >= '0' && ch <= '9') f += (char)ch;
        else if ((ch == '.' || ch == ',') && f.find('.') == std::string::npos) f += '.';
        else if (ch == '-' && f.empty()) f += '-';
    }
    if (!typingAllowed) return;
    if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) {
        if (!m_fields[m_activeField].empty()) m_fields[m_activeField].pop_back();
    }
    if (IsKeyPressed(KEY_TAB) && m_tool == Tool::Rect) m_activeField = 1 - m_activeField;
}

void App::handleInput() {
    bool overUi = mouseOverUi();
    m_orbit.setEnabled(!overUi);
    m_orbit.update();

    Vector2 raw;
    m_mouseValid = mouseOnPlane(raw);
    if (m_mouseValid) m_mouse2D = snapPoint(raw, m_snapped);

    handleTyping();
    bool typing = !m_fields[0].empty() || !m_fields[1].empty();
    bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);

    // Keyboard shortcuts
    if (ctrl && IsKeyPressed(KEY_Z)) undo();
    else if (ctrl && IsKeyPressed(KEY_S)) exportStl();
    else if (!ctrl) {
        if (IsKeyPressed(KEY_ESCAPE)) {
            if (m_tool == Tool::Select) m_selProfile = m_selBody = -1;
            else if (m_started || !m_linePts.empty() || m_extrudeProfile >= 0) cancelCurrent();
            else setTool(Tool::Select);
        }
        if (IsKeyPressed(KEY_S)) setTool(Tool::Select);
        if (IsKeyPressed(KEY_L)) setTool(Tool::Line);
        if (IsKeyPressed(KEY_R)) setTool(Tool::Rect);
        if (IsKeyPressed(KEY_C)) setTool(Tool::Circle);
        if (IsKeyPressed(KEY_E) && m_extrudeProfile < 0) setTool(Tool::Extrude);
        if (IsKeyPressed(KEY_DELETE) || (IsKeyPressed(KEY_BACKSPACE) && !typing && m_tool == Tool::Select))
            deleteSelection();
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) commitCurrent(true);
    }

    // Toolbar clicks
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        Vector2 m = GetMousePosition();
        float x = 10;
        bool hitButton = false;
        for (const ToolbarButton& b : kButtons) {
            float w = (float)MeasureText(b.label, 18) + 24;
            if (CheckCollisionPointRec(m, {x, 8, w, 36})) { doAction(b.action); hitButton = true; }
            x += w + 6;
            if (b.action == 4 || b.action == 11) x += 14;
        }
        if (!hitButton && !overUi && m_mouseValid) onViewportClick();
    }

    // Hover
    m_hoverProfile = m_hoverBody = -1;
    if (!overUi && (m_tool == Tool::Select || (m_tool == Tool::Extrude && m_extrudeProfile < 0))) {
        float dist;
        m_hoverBody = pickBody(dist);
        if (m_hoverBody < 0 && m_mouseValid) m_hoverProfile = pickProfile(m_mouse2D);
    }

    // Live extrude preview: drag the mouse up/down, or type a height.
    if (m_extrudeProfile >= 0) {
        float delta = (m_extrudeMouseY - GetMousePosition().y) * pixelSize() * 1.5f;
        m_extrudeHeight = std::round(10.0f + delta);
        if (std::fabs(m_extrudeHeight) < 1.0f) m_extrudeHeight = 1.0f;
        bool has;
        float typed = typedValue(0, has);
        float h = has ? typed : m_extrudeHeight;
        if (h != m_previewHeight) {
            freeBody(m_preview);
            m_preview = makeBody(m_doc.profiles[m_extrudeProfile].pts, holesFor(m_extrudeProfile), h, m_shader);
            m_previewHeight = h;
        }
    }
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------
static std::string fmt(float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    std::string s = buf;
    if (s.size() > 2 && s.substr(s.size() - 2) == ".0") s.resize(s.size() - 2);
    return s;
}

void App::drawGrid() const {
    const int extent = 200;
    for (int i = -extent; i <= extent; i += 10) {
        Color c = (i % 50 == 0) ? Color{185, 190, 200, 255} : Color{215, 219, 226, 255};
        DrawLine3D({(float)i, 0, (float)-extent}, {(float)i, 0, (float)extent}, c);
        DrawLine3D({(float)-extent, 0, (float)i}, {(float)extent, 0, (float)i}, c);
    }
    DrawLine3D({0, 0.01f, 0}, {60, 0.01f, 0}, RED);
    DrawLine3D({0, 0.01f, 0}, {0, 0.01f, 60}, BLUE);
    DrawLine3D({0, 0, 0}, {0, 60, 0}, GREEN);
}

static Vector3 lift(Vector2 p) { return {p.x, 0.05f, p.y}; }

void App::drawProfile(const Profile& p, Color c, bool fill) const {
    if (fill && p.closed) {
        Color f = c;
        f.a = 70;
        int idx = -1;
        for (size_t i = 0; i < m_doc.profiles.size(); i++)
            if (&m_doc.profiles[i] == &p) idx = (int)i;
        std::vector<Vector2> tris = triangulate(p.pts, idx >= 0 ? holesFor(idx) : std::vector<Polygon2>{});
        rlDrawRenderBatchActive();  // flush before changing GL state
        rlDisableBackfaceCulling();
        for (size_t i = 0; i + 2 < tris.size(); i += 3)
            DrawTriangle3D(lift(tris[i]), lift(tris[i + 1]), lift(tris[i + 2]), f);
        rlDrawRenderBatchActive();
        rlEnableBackfaceCulling();
    }
    size_t n = p.pts.size();
    for (size_t i = 0; i + 1 < n; i++) DrawLine3D(lift(p.pts[i]), lift(p.pts[i + 1]), c);
    if (p.closed && n > 2) DrawLine3D(lift(p.pts[n - 1]), lift(p.pts[0]), c);
}

void App::drawBody(const Body& b, Color c) const {
    if (!b.loaded) return;
    DrawModel(b.model, {0, 0, 0}, 1.0f, c);
    // Nudge edges toward the camera so they don't flicker into the faces.
    Vector3 cam = m_orbit.camera().position;
    auto nudge = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(Vector3Subtract(cam, p), 0.002f)); };
    for (const auto& e : b.edges) DrawLine3D(nudge(e.first), nudge(e.second), kEdgeColor);
}

void App::drawLabel(Vector3 at, const std::string& text) const {
    Vector2 s = GetWorldToScreen(at, m_orbit.camera());
    int w = MeasureText(text.c_str(), 18);
    DrawRectangle((int)s.x - w / 2 - 5, (int)s.y - 12, w + 10, 22, {255, 255, 255, 220});
    DrawRectangleLines((int)s.x - w / 2 - 5, (int)s.y - 12, w + 10, 22, {150, 160, 175, 255});
    DrawText(text.c_str(), (int)s.x - w / 2, (int)s.y - 9, 18, DARKGRAY);
}

void App::drawToolbar() {
    DrawRectangle(0, 0, GetScreenWidth(), 52, {250, 251, 253, 255});
    DrawLine(0, 52, GetScreenWidth(), 52, {200, 205, 215, 255});
    Vector2 m = GetMousePosition();
    float x = 10;
    for (const ToolbarButton& b : kButtons) {
        float w = (float)MeasureText(b.label, 18) + 24;
        Rectangle r = {x, 8, w, 36};
        bool active = b.action <= 4 && (int)m_tool == b.action;
        bool hover  = CheckCollisionPointRec(m, r);
        Color bg = active ? Color{60, 110, 200, 255} : hover ? Color{225, 232, 245, 255} : Color{243, 245, 249, 255};
        DrawRectangleRounded(r, 0.25f, 6, bg);
        DrawText(b.label, (int)x + 12, 17, 18, active ? WHITE : Color{40, 45, 60, 255});
        if (hover) {
            std::string tip = std::string("Shortcut: ") + b.key;
            DrawText(tip.c_str(), (int)x, 58, 16, GRAY);
        }
        x += w + 6;
        if (b.action == 4 || b.action == 11) {
            DrawLine((int)x + 3, 12, (int)x + 3, 40, {200, 205, 215, 255});
            x += 14;
        }
    }
}

void App::drawStatus() {
    int h = GetScreenHeight(), w = GetScreenWidth();
    DrawRectangle(0, h - 36, w, 36, {250, 251, 253, 255});
    DrawLine(0, h - 36, w, h - 36, {200, 205, 215, 255});

    std::string hint;
    std::vector<std::string> fieldNames;
    switch (m_tool) {
    case Tool::Select:  hint = "Click a shape or body to select it. Right drag: orbit, middle drag: pan, wheel: zoom."; break;
    case Tool::Line:
        hint = m_linePts.empty() ? "Click to start a line." : "Click the next point, or type a length + Enter. Click the start point to close. Esc/Enter: finish.";
        if (!m_linePts.empty()) fieldNames = {"Length"};
        break;
    case Tool::Rect:
        hint = m_started ? "Click the opposite corner, or type width, Tab, height + Enter." : "Click the first corner.";
        if (m_started) fieldNames = {"Width", "Height"};
        break;
    case Tool::Circle:
        hint = m_started ? "Click to set the size, or type a diameter + Enter." : "Click the centre.";
        if (m_started) fieldNames = {"Diameter"};
        break;
    case Tool::Extrude:
        hint = m_extrudeProfile < 0 ? "Click a closed shape to extrude." : "Move the mouse up/down or type a height + Enter. Shapes inside become holes. Esc: cancel.";
        if (m_extrudeProfile >= 0) fieldNames = {"Height"};
        break;
    }

    int x = 12;
    for (size_t i = 0; i < fieldNames.size(); i++) {
        std::string label = fieldNames[i] + ":";
        DrawText(label.c_str(), x, h - 27, 18, DARKGRAY);
        x += MeasureText(label.c_str(), 18) + 6;
        Rectangle box = {(float)x, (float)h - 31, 90, 26};
        DrawRectangleRec(box, WHITE);
        DrawRectangleLinesEx(box, (int)i == m_activeField ? 2.0f : 1.0f,
                             (int)i == m_activeField ? Color{60, 110, 200, 255} : LIGHTGRAY);
        std::string v = m_fields[i].empty() ? "" : m_fields[i] + " mm";
        DrawText(v.c_str(), x + 6, h - 27, 18, BLACK);
        x += 100;
    }
    if (!fieldNames.empty()) x += 10;
    DrawText(hint.c_str(), x, h - 27, 18, {70, 75, 90, 255});

    if (GetTime() - m_messageTime < 4.0) {
        int mw = MeasureText(m_message.c_str(), 20);
        DrawRectangleRounded({(float)(w - mw) / 2 - 14, 70, (float)mw + 28, 34}, 0.3f, 6, {40, 45, 60, 230});
        DrawText(m_message.c_str(), (w - mw) / 2, 77, 20, WHITE);
    }
}

void App::draw() {
    BeginDrawing();
    ClearBackground(kBackground);

    Vector3 cam = m_orbit.camera().position;
    SetShaderValue(m_shader, m_viewPosLoc, &cam, SHADER_UNIFORM_VEC3);

    BeginMode3D(m_orbit.camera());
    drawGrid();

    for (size_t i = 0; i < m_bodies.size(); i++) {
        Color c = kBodyColor;
        if ((int)i == m_selBody) c = {240, 170, 100, 255};
        else if ((int)i == m_hoverBody) c = {185, 205, 230, 255};
        drawBody(m_bodies[i], c);
    }
    if (m_extrudeProfile >= 0) drawBody(m_preview, {120, 170, 240, 255});

    for (size_t i = 0; i < m_doc.profiles.size(); i++) {
        const Profile& p = m_doc.profiles[i];
        bool sel = (int)i == m_selProfile, hov = (int)i == m_hoverProfile;
        Color c = sel || hov ? kHighlight : (p.closed ? kSketchColor : kOpenColor);
        drawProfile(p, c, sel || hov);
    }

    // Shape being drawn right now
    if (m_mouseValid) {
        Vector2 cur = currentPoint();
        bool hasA, hasB;
        float a = typedValue(0, hasA), b = typedValue(1, hasB);
        if (m_tool == Tool::Line && !m_linePts.empty()) {
            for (size_t i = 0; i + 1 < m_linePts.size(); i++) DrawLine3D(lift(m_linePts[i]), lift(m_linePts[i + 1]), kHighlight);
            DrawLine3D(lift(m_linePts.back()), lift(cur), kHighlight);
        }
        if (m_tool == Tool::Rect && m_started) {
            Vector2 d = Vector2Subtract(m_mouse2D, m_start);
            float w = hasA ? std::copysign(std::fabs(a), d.x == 0 ? 1.0f : d.x) : d.x;
            float h = hasB ? std::copysign(std::fabs(b), d.y == 0 ? 1.0f : d.y) : d.y;
            Vector2 p[4] = {m_start, {m_start.x + w, m_start.y}, {m_start.x + w, m_start.y + h}, {m_start.x, m_start.y + h}};
            for (int i = 0; i < 4; i++) DrawLine3D(lift(p[i]), lift(p[(i + 1) % 4]), kHighlight);
        }
        if (m_tool == Tool::Circle && m_started) {
            float r = hasA ? std::fabs(a) / 2 : Vector2Distance(m_start, m_mouse2D);
            for (int i = 0; i < 96; i++) {
                float a0 = i * 2 * PI / 96, a1 = (i + 1) * 2 * PI / 96;
                DrawLine3D(lift({m_start.x + r * std::cos(a0), m_start.y + r * std::sin(a0)}),
                           lift({m_start.x + r * std::cos(a1), m_start.y + r * std::sin(a1)}), kHighlight);
            }
        }
    }
    EndMode3D();

    // 2D overlays: snap marker and live dimensions
    if (m_mouseValid && !mouseOverUi() && m_tool != Tool::Select && m_tool != Tool::Extrude) {
        Vector2 cur = currentPoint();
        Vector2 s = GetWorldToScreen(lift(cur), m_orbit.camera());
        if (m_snapped) DrawCircleLines((int)s.x, (int)s.y, 7, kHighlight);
        else DrawCircle((int)s.x, (int)s.y, 3, kHighlight);

        bool hasA, hasB;
        float a = typedValue(0, hasA), b = typedValue(1, hasB);
        if (m_tool == Tool::Line && !m_linePts.empty()) {
            Vector2 last = m_linePts.back();
            Vector2 mid = Vector2Scale(Vector2Add(last, cur), 0.5f);
            drawLabel(lift(mid), fmt(Vector2Distance(last, cur)) + " mm");
        }
        if (m_tool == Tool::Rect && m_started) {
            Vector2 d = Vector2Subtract(m_mouse2D, m_start);
            float w = hasA ? std::fabs(a) : std::fabs(d.x), h = hasB ? std::fabs(b) : std::fabs(d.y);
            float sx = (d.x < 0 ? -1.0f : 1.0f), sy = (d.y < 0 ? -1.0f : 1.0f);
            drawLabel(lift({m_start.x + sx * w / 2, m_start.y}), fmt(w) + " mm");
            drawLabel(lift({m_start.x + sx * w, m_start.y + sy * h / 2}), fmt(h) + " mm");
        }
        if (m_tool == Tool::Circle && m_started) {
            float d = hasA ? std::fabs(a) : 2 * Vector2Distance(m_start, m_mouse2D);
            drawLabel(lift(m_start), "D " + fmt(d) + " mm");
        }
    }
    if (m_extrudeProfile >= 0) {
        bool has;
        float typed = typedValue(0, has);
        float h = has ? typed : m_extrudeHeight;
        Vector2 c{};
        for (Vector2 p : m_doc.profiles[m_extrudeProfile].pts) c = Vector2Add(c, p);
        c = Vector2Scale(c, 1.0f / m_doc.profiles[m_extrudeProfile].pts.size());
        drawLabel({c.x, h, c.y}, "Height " + fmt(h) + " mm");
    }

    drawToolbar();
    drawStatus();
    EndDrawing();
}

int main(int argc, char** argv) {
    App app(argc, argv);
    app.run();
    return 0;
}
