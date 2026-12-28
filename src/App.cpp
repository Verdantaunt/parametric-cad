// App logic: modes, input and document changes. Drawing and widgets live in AppDraw.cpp.

#include "App.h"
#include "BuildCache.h"
#include "Parameters.h"
#include "CrashSave.h"
#include "Desktop.h"
#include "TimeLimit.h"
#include "Render.h"
#include "ImageTrace.h"
#include "SketchEdit.h"
#include "Demos.h"
#include "MeshImport.h"
#include "SvgImport.h"
#include "DxfIO.h"
#include "TextOutline.h"
#include "AppFiles.h"
#include "FileDialog.h"
#include "StlExport.h"
#include "ThreeMfExport.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <unordered_map>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

extern const unsigned char logo_png[];
extern const std::size_t   logo_png_size;

// ---------------------------------------------------------------------------
// Shading: light from the camera, like most CAD apps.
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
    fragNormal = mat3(matModel) * vertexNormal;  // bodies only ever turn and move (joint motion)
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

static const char* kFragmentShader = R"(
#version 330
in vec3 fragPos;
in vec3 fragNormal;
uniform vec4 colDiffuse;
uniform vec3 viewPos;
uniform vec4 clipPlane;   // section view: hide everything on the + side of this plane
uniform int  clipOn;
uniform vec3 cutColor;    // the inside of the part, seen through the cut
out vec4 finalColor;
void main() {
    if (clipOn == 1 && dot(fragPos, clipPlane.xyz) > clipPlane.w) discard;
    if (clipOn == 1 && !gl_FrontFacing) { finalColor = vec4(cutColor, 1.0); return; }
    vec3 n = normalize(fragNormal);
    vec3 toCam = normalize(viewPos - fragPos);
    vec3 key = normalize(vec3(0.3, 1.0, 0.5));
    float light = 0.30 + 0.55 * max(dot(n, toCam), 0.0) + 0.25 * max(dot(n, key), 0.0);
    finalColor = vec4(colDiffuse.rgb * min(light, 1.1), colDiffuse.a);
}
)";

void dropPart(PartMesh& part) {
    if (part.loaded) UnloadModel(part.model);
    if (part.edges.vaoId) UnloadMesh(part.edges);
    part = PartMesh{};
}

// The corners and how the light falls on them, ready to be sent to the graphics card. Can be done on any thread.
static Mesh shadedMesh(const Triangle3* tris, size_t count) {
    Mesh mesh{};
    mesh.triangleCount = (int)count;
    mesh.vertexCount   = mesh.triangleCount * 3;
    mesh.vertices = (float*)MemAlloc(mesh.vertexCount * 3 * sizeof(float));
    mesh.normals  = (float*)MemAlloc(mesh.vertexCount * 3 * sizeof(float));
    // Smooth shading: each corner gets the average normal of the triangles meeting there that bend
    // less than about 35 degrees from this one (weighted by area). Sharp edges stay sharp; curved
    // faces (cylinders, fillets, twists) look round instead of striped.
    auto key = [](Vector3 v) {
        auto q = [](float x) { return (uint64_t)std::llround(x * 1000.0); };
        uint64_t h = q(v.x) * 0x9e3779b97f4a7c15ull;
        h = (h ^ h >> 29 ^ q(v.y)) * 0xbf58476d1ce4e5b9ull;
        h = (h ^ h >> 32 ^ q(v.z)) * 0x94d049bb133111ebull;
        return h ^ h >> 31;
    };
    // the corners, those at the same place next to each other
    std::vector<std::pair<uint64_t, int>> corners(count * 3);
    std::vector<Vector3> weighted(count);
    for (size_t i = 0; i < count; i++) {
        const Triangle3& t = tris[i];
        weighted[i] = Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a));  // length = 2 x area
        int k = (int)i * 3;
        for (Vector3 v : {t.a, t.b, t.c}) {
            mesh.vertices[k * 3] = v.x; mesh.vertices[k * 3 + 1] = v.y; mesh.vertices[k * 3 + 2] = v.z;
            corners[k] = {key(v), k};
            k++;
        }
    }
    std::sort(corners.begin(), corners.end());
    const float crease = std::cos(35.0f * DEG2RAD);
    std::vector<std::pair<Vector3, Vector3>> done;  // face direction -> smooth normal here, for flat faces with many triangles
    for (size_t first = 0, end; first < corners.size(); first = end) {
        for (end = first + 1; end < corners.size() && corners[end].first == corners[first].first; end++) {}
        done.clear();
        for (size_t c = first; c < end; c++) {
            Vector3 mine = tris[corners[c].second / 3].normal, n = {0, 0, 0};
            bool found = false;
            for (const auto& [face, normal] : done)
                if (face.x == mine.x && face.y == mine.y && face.z == mine.z) { n = normal; found = true; break; }
            if (!found) {
                for (size_t o = first; o < end; o++) {
                    int j = corners[o].second / 3;
                    if (Vector3DotProduct(tris[j].normal, mine) > crease) n = Vector3Add(n, weighted[j]);
                }
                n = Vector3Length(n) > 1e-12f ? Vector3Normalize(n) : mine;
                done.push_back({mine, n});
            }
            int k = corners[c].second * 3;
            mesh.normals[k] = n.x; mesh.normals[k + 1] = n.y; mesh.normals[k + 2] = n.z;
        }
    }
    return mesh;
}

static void sendPart(PartMesh& part, Mesh mesh, Shader shader) {
    UploadMesh(&mesh, false);
    part.model = LoadModelFromMesh(mesh);
    part.model.materials[0].shader = shader;
    part.loaded = true;
}

void uploadPart(PartMesh& part, const std::vector<Triangle3>& tris, Shader shader) {
    part = PartMesh{};
    if (!tris.empty()) sendPart(part, shadedMesh(tris.data(), tris.size()), shader);
}


// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------
static std::string recentPath() { return files::path("recent.txt"); }

App::App(int argc, char** argv) {
    files::moveFromProgramFolder();  // from v1.23 and older
    loadSettings();  // the command line below can still override these
    int demoNo = 0;  // --demo, --demo2, --demo3 ...: open a built-in example part
    int uiScaleArg = -1, sizeW = 0, sizeH = 0;
    int themeArg = -1, editArg = 0, viewArg = -1, shapeArg = 0;
    bool camArg = false;
    float camYaw = 0, camPitch = 0, camZoom = 1;
    std::string openPath, libraryArg;
    std::vector<std::string> openPaths;  // designs named on the command line, each in its own tab
    std::vector<int> renderArgs;
    std::vector<float> lightArgs;
    std::vector<std::pair<int, int>> materialArgs;
    bool forceAutosave = false;
    int fakeUpdate = -1;
    std::string fakeTag;
    for (int i = 1; i < argc; i++) {
        if (!std::strncmp(argv[i], "--demo", 6)) demoNo = argv[i][6] ? std::atoi(argv[i] + 6) : 1;
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) m_screenshot = argv[++i];
        else if (!std::strcmp(argv[i], "--picture") && i + 1 < argc) m_picturePending = argv[++i];  // tests: save a picture
        else if (!std::strcmp(argv[i], "--motion-gif") && i + 1 < argc) m_motionFilm = argv[++i];  // tests: a film of the joints
        else if (!std::strcmp(argv[i], "--gif") && i + 1 < argc) m_turntablePending = argv[++i];  // tests: save a spinning GIF
        else if (!std::strcmp(argv[i], "--theme") && i + 1 < argc) themeArg = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--size") && i + 2 < argc) { sizeW = std::atoi(argv[++i]); sizeH = std::atoi(argv[++i]); }  // screenshots: window size
        else if (!std::strcmp(argv[i], "--uiscale") && i + 1 < argc) uiScaleArg = std::atoi(argv[++i]);  // screenshots: UI size in %
        else if (!std::strcmp(argv[i], "--menu") && i + 1 < argc) m_menuOpen = std::atoi(argv[++i]);  // for screenshots
        else if (!std::strcmp(argv[i], "--shape") && i + 1 < argc) shapeArg = std::atoi(argv[++i]);  // screenshots: select shape N of the edited sketch
        else if (!std::strcmp(argv[i], "--camera") && i + 3 < argc) {  // screenshots: yaw, pitch (degrees), zoom (1 = fitted)
            camYaw = (float)std::atof(argv[++i]); camPitch = (float)std::atof(argv[++i]); camZoom = (float)std::atof(argv[++i]);
            camArg = true;
        }
        else if (!std::strcmp(argv[i], "--view") && i + 1 < argc) viewArg = std::atoi(argv[++i]);  // screenshots: 0-3 like the keys
        else if (!std::strcmp(argv[i], "--edit") && i + 1 < argc) editArg = std::atoi(argv[++i]);  // for screenshots
        else if (!std::strcmp(argv[i], "--tool") && i + 1 < argc) m_menuPick = std::atoi(argv[++i]);  // screenshots: start a tool
        else if (!std::strcmp(argv[i], "--tab") && i + 1 < argc) m_designTab = std::atoi(argv[++i]);  // screenshots: DESIGN tab (5 = SHEET METAL)
        else if (!std::strcmp(argv[i], "--properties")) m_massPanel = true;  // screenshots
        else if (!std::strcmp(argv[i], "--keys")) m_keysPanel = true;
        else if (!std::strcmp(argv[i], "--history")) m_historyOpen = true;  // screenshots
        else if (!std::strcmp(argv[i], "--settings") && i + 1 < argc) { m_settingsOpen = true; m_settingsTab = std::atoi(argv[++i]); }  // screenshots
        else if (!std::strcmp(argv[i], "--section")) m_section = true;  // screenshots
        else if (!std::strcmp(argv[i], "--section-at") && i + 2 < argc) {  // screenshots: section across X, Y or Z (0-2) at an offset (mm)
            m_section = true;
            sectionAcross(std::clamp(std::atoi(argv[i + 1]), 0, 2), (float)std::atof(argv[i + 2]));
            i += 2;
        }
        else if (!std::strcmp(argv[i], "--xray")) m_xray = true;  // screenshots
        else if (!std::strcmp(argv[i], "--explode")) m_explodeOn = true;  // screenshots
        else if (!std::strcmp(argv[i], "--ortho")) m_orbit.setOrtho(true);  // screenshots
        else if (!std::strcmp(argv[i], "--rollback") && i + 1 < argc) m_rollback = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--overhang")) m_overhang = true;  // screenshots
        else if (!std::strcmp(argv[i], "--stress")) { m_stressOpen = m_stressAutoPending = true; }  // screenshots: study the first body
        else if (!std::strcmp(argv[i], "--stress-kind") && i + 1 < argc) {  // 0 stress, 1 vibration, 2 buckling, 3 heat, 4 lighter, 5 drop
            m_stressOpen = m_stressAutoPending = true;
            m_scriptKind = std::clamp(std::atoi(argv[++i]), 0, 5);
        }
        else if (!std::strcmp(argv[i], "--stress-bent")) { m_stressOpen = m_stressAutoPending = m_stressDeform = true; }
        else if (!std::strcmp(argv[i], "--stress-view") && i + 1 < argc) m_stressView = std::atoi(argv[++i]);  // 0 setup, 1 stress, 2 safety
        else if (!std::strcmp(argv[i], "--stress-report") && i + 1 < argc) { m_stressOpen = m_stressAutoPending = true; m_scriptStress = argv[++i]; }
        else if (!std::strcmp(argv[i], "--thin") && i + 1 < argc) { m_thin = true; m_thinLimit = (float)std::atof(argv[++i]); }  // screenshots
        else if (!std::strcmp(argv[i], "--interference")) m_interference = true;  // screenshots
        else if (!std::strcmp(argv[i], "--printcheck")) m_printOpen = true;  // screenshots
        else if (!std::strcmp(argv[i], "--motion")) { m_motionPlaying = true; m_studyTime = 1.3; }  // screenshots: mid-swing
        else if (!std::strcmp(argv[i], "--study")) m_studyOpen = true;  // screenshots: the motion study panel
        else if (!std::strcmp(argv[i], "--joint") && i + 2 < argc) { m_scriptJoint = std::atoi(argv[i + 1]); m_scriptJointValue = (float)std::atof(argv[i + 2]); i += 2; }
        else if (!std::strcmp(argv[i], "--export") && i + 1 < argc) m_scriptExport = argv[++i];
        else if (!std::strcmp(argv[i], "--monkey") && i + 2 < argc) { m_monkeyDice.seed((unsigned)std::atoi(argv[++i])); m_monkeyCount = std::atoi(argv[++i]); }  // tests: random clicks
        else if (!std::strcmp(argv[i], "--step-seconds") && i + 1 < argc) g_stepSeconds = std::atof(argv[++i]);  // tests: stop slow steps sooner
        else if (!std::strcmp(argv[i], "--bench")) m_bench = true;  // tests: print how long rebuilding, picking and drawing take
        else if (!std::strcmp(argv[i], "--drawing")) m_drawingWs = true;  // start in the DRAWING workspace
        else if (!std::strcmp(argv[i], "--render")) m_renderWs = true;    // start in the RENDER workspace
        else if (!std::strcmp(argv[i], "--render-export") && i + 1 < argc) m_scriptRender = argv[++i];  // tests: render a PNG
        else if (!std::strcmp(argv[i], "--render-samples") && i + 1 < argc) m_scriptRenderSamples = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--render-scene") && i + 4 < argc) {  // tests: light, floor reflection, size, plain backdrop
            renderArgs = {std::atoi(argv[i + 1]), std::atoi(argv[i + 2]), std::atoi(argv[i + 3]), std::atoi(argv[i + 4])};
            i += 4;
        }
        else if (!std::strcmp(argv[i], "--render-light") && i + 3 < argc) {  // tests: turn, height, softness
            lightArgs = {(float)std::atof(argv[i + 1]), (float)std::atof(argv[i + 2]), (float)std::atof(argv[i + 3])};
            i += 3;
        }
        else if (!std::strcmp(argv[i], "--material") && i + 2 < argc) { materialArgs.push_back({std::atoi(argv[i + 1]), std::atoi(argv[i + 2])}); i += 2; }  // tests: body, material
        else if (!std::strcmp(argv[i], "--drawing-export") && i + 1 < argc) m_scriptDrawing = argv[++i];  // tests: write the drawing (.pdf/.dxf/.csv)
        else if (!std::strcmp(argv[i], "--sheet-dxf") && i + 1 < argc) m_scriptSheetDxf = argv[++i];  // tests: write the flat pattern
        else if (!std::strcmp(argv[i], "--mesh") && i + 1 < argc) m_scriptMesh = argv[++i];
        else if (!std::strcmp(argv[i], "--variant") && i + 1 < argc) m_scriptVariant = std::atoi(argv[++i]) - 1;  // tests
        else if (!std::strcmp(argv[i], "--component") && i + 1 < argc) m_scriptComponent = argv[++i];  // tests: insert a design
        else if (!std::strcmp(argv[i], "--import") && i + 1 < argc) m_scriptImport = argv[++i];
        else if (!std::strcmp(argv[i], "--svg") && i + 1 < argc) m_scriptSvg = argv[++i];
        else if (!std::strcmp(argv[i], "--trace") && i + 1 < argc) m_scriptTrace = argv[++i];
        else if (!std::strcmp(argv[i], "--canvas") && i + 1 < argc) m_scriptCanvas = argv[++i];
        else if (!std::strcmp(argv[i], "--autosave")) forceAutosave = true;  // testing
        else if (!std::strcmp(argv[i], "--library") && i + 1 < argc) libraryArg = argv[++i];  // tests: another library folder
        else if (!std::strcmp(argv[i], "--home") && i + 1 < argc) m_startPage = argv[++i];    // screenshots: home, models, examples, deleted, data, save or a project's name
        else if (!std::strcmp(argv[i], "--doc") && i + 1 < argc) m_startDoc = argv[++i];      // ... with this note or file open ("" = just the tab)
        else if (!std::strcmp(argv[i], "--fake-update") && i + 2 < argc) { fakeUpdate = std::atoi(argv[++i]); fakeTag = argv[++i]; }  // screenshots
        else if (argv[i][0] != '-') openPaths.push_back(argv[i]);  // double-clicked .pcad file
    }
    if (!openPaths.empty()) openPath = openPaths[0];
    m_tabs.resize(1);
    m_tabs[0].id = m_nextTabId++;
    // Only a normal start (no test flags) keeps an autosave copy, and only if it isn't switched off in Settings
    if (libraryArg.empty()) m_monkeyCount = 0;  // it saves and deletes: never in the real library
    m_autosaveAllowed = forceAutosave || argc == 1 + (int)openPaths.size();
    m_autosaveOn = m_autosaveAllowed && (m_autosaveMinutes > 0 || forceAutosave);
    if (forceAutosave && m_autosaveMinutes <= 0) m_autosaveMinutes = 1;

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
    InitWindow(1500, 900, "ParametricCAD");
    desk::watchInput();
    {
        // On a high-DPI monitor (Windows scale 125%, 150%...) start with a window of the same
        // size on screen as on a normal one, but never bigger than the monitor.
        float dpi = desk::screenScale();
        int mon = GetCurrentMonitor();
        int mw = GetMonitorWidth(mon), mh = GetMonitorHeight(mon);
        if (dpi > 1.01f && mw > 0 && mh > 0) {
            int w = std::min((int)(1500 * dpi), mw * 9 / 10), h = std::min((int)(900 * dpi), mh * 85 / 100);
            SetWindowSize(w, h);
            Vector2 mp = GetMonitorPosition(mon);
            SetWindowPosition((int)mp.x + (mw - w) / 2, (int)mp.y + (mh - h) / 2);
        }
        SetWindowMinSize((int)(900 * std::min(dpi, 1.25f)), (int)(560 * std::min(dpi, 1.25f)));
        if (sizeW > 0 && sizeH > 0) SetWindowSize(sizeW, sizeH);
    }
    SetExitKey(KEY_NULL);  // Esc cancels things instead of quitting
    SetTargetFPS(60);
    rlSetClipPlanes(0.5, 50000.0);

    ui::setScaleSetting(uiScaleArg >= 0 ? uiScaleArg : loadUiScaleSetting());
    ui::updateScale();
    ui::loadFonts();
    setTheme(themeArg >= 0 ? themeArg : loadThemeSetting());
    {
        // The logo (assets/logo, built into the exe): window icon and the mark in the app bar
        Image logo = LoadImageFromMemory(".png", logo_png, (int)logo_png_size);
        if (logo.data) {
            ImageFormat(&logo, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            SetWindowIcon(logo);
            m_logo = LoadTextureFromImage(logo);
            GenTextureMipmaps(&m_logo);
            SetTextureFilter(m_logo, TEXTURE_FILTER_TRILINEAR);
            UnloadImage(logo);
        }
    }
    m_cube = LoadRenderTexture(kCubeSize * 2, kCubeSize * 2);
    SetTextureFilter(m_cube.texture, TEXTURE_FILTER_BILINEAR);
    m_shader     = LoadShaderFromMemory(kVertexShader, kFragmentShader);
    m_edgeLines.load();
    m_viewPosLoc = GetShaderLocation(m_shader, "viewPos");
    m_clipPlaneLoc = GetShaderLocation(m_shader, "clipPlane");
    m_clipOnLoc    = GetShaderLocation(m_shader, "clipOn");
    m_cutColorLoc  = GetShaderLocation(m_shader, "cutColor");

    if (demoNo) { m_doc = makeDemo(demoNo); m_suggestName = demoName(demoNo); m_dirty = false; }
    {
        std::ifstream rin(std::filesystem::u8path(recentPath()), std::ios::binary);
        std::string line;
        while (std::getline(rin, line))
            if (!line.empty() && m_recent.size() < 8) m_recent.push_back(line);
    }
    // Unsaved work from a crash comes first, also when the program was started by double-clicking a design
    if (m_autosaveOn) crash::onCrash([this] { autosave(true); });
    bool recovered = m_autosaveOn && !demoNo && recoverAutosave();
    if (!openPath.empty() && !recovered && (step::isStepName(openPath) || isMeshName(openPath))) {
        if (isMeshName(openPath) ? insertMesh(openPath) : insertStep(openPath)) m_suggestName = lib::stem(openPath);
    } else if (!openPath.empty() && !recovered) {
        std::string data, err;
        if (!lib::readFile(openPath, data)) {
            message("Could not open " + openPath);
        } else if (loadDocument(data, m_doc, err)) {
            m_path = openPath;
            m_hiddenBodies = m_doc.hiddenBodies;
            rememberRecent(openPath);
            std::string notes;
            if (refreshComponents(m_doc, m_path, false, notes) > 0) m_dirty = true;  // linked parts that changed meanwhile
            if (!notes.empty()) message("Components: " + notes);
        }
        else message(err);
    }
    initLibrary(libraryArg);
    // A normal start with nothing to open: the home screen
    if (argc == 1 && m_showStart && !m_dirty) goHome();
    // Updates: tidy up after one, then (on a normal start) look for the next in the background
    m_updater.loadToken();
    if (upd::Updater::cleanUpAfterUpdate()) message(std::string("Updated to ") + upd::currentVersion() + ". See what's new in Settings > Updates.");
    if (fakeUpdate >= 0) {
        m_updater.fake((upd::State)fakeUpdate, fakeTag,
                       "- **Motion study.** Hinges swing, gravity pulls, parts stop when they touch.\n"
                       "- **Updates from GitHub**: the program finds and installs new versions itself.\n"
                       "  - nested detail\n- New logo.\n\n### Easier assemblies\n\n"
                       "- **Insert your own models:** press Insert on the ASSEMBLE tab and pick one, or drag a model out of the data panel and drop\n"
                       "  it where it should stand. It shows where it will land while you drag.\n"
                       "- **An inserted model keeps its bodies apart**, with their names and colours. It is one component: a click takes all of it,\n"
                       "  and it moves in one piece. Assemblies can hold other assemblies.\n"
                       "- **Drag a part to move it.** Hold `Shift` for up and down, `Alt` for no snapping.\n"
                       "- **Lock a component in place.** It can't be dragged, and in a joint the other part comes to it.\n");
        m_updateSeen = (upd::State)fakeUpdate;
    } else if (m_autosaveAllowed && m_updateCheckOnStart) {
        m_updater.check();
    }
    rebuild();
    if (!m_build.empty) fitView();
    if (viewArg >= 0) setStandardView(viewArg);
    if (renderArgs.size() == 4) {
        m_doc.render.env = std::clamp(renderArgs[0], 0, rnd::kEnvCount - 1);
        m_doc.render.reflect = std::clamp(renderArgs[1], 0, 2);
        m_doc.render.size = std::clamp(renderArgs[2], 0, rnd::kSizeCount - 1);
        m_doc.render.back = std::clamp(renderArgs[3], 0, (int)rnd::kBackNone);
    }
    for (auto [b, m] : materialArgs) m_doc.render.materials[b] = m;
    if (lightArgs.size() == 3) { m_doc.render.lightTurn = lightArgs[0]; m_doc.render.lightHeight = lightArgs[1]; m_doc.render.softness = lightArgs[2]; }
    if (camArg) m_orbit.setView(m_orbit.target(), camYaw, camPitch, m_orbit.distance() / std::max(0.05f, camZoom));
    updateTitle();
    // --edit N: open feature number N (1 = first) for editing, handy for screenshots
    if (editArg > 0 && editArg <= (int)m_doc.features.size()) {
        const Feature& f = m_doc.features[editArg - 1];
        if (f.type == FeatureType::Sketch) {
            editSketch(f.id);
            if (shapeArg > 0 && shapeArg <= (int)f.shapes.size()) m_selectedShape = f.shapes[shapeArg - 1].id;
        } else {
            editFeature(f.id);
        }
    }
    if (openPaths.size() > 1 || (recovered && !openPaths.empty())) {  // more designs: a tab each, with the first one shown
        std::string note = m_message;
        if (recovered) this->openPath(openPaths[0]);
        int first = m_tabs[m_tab].id;
        for (size_t i = 1; i < openPaths.size(); i++) this->openPath(openPaths[i]);
        switchTab(first);
        if (recovered) message(note);
    }
}

App::~App() {
    m_rgpu.reset();  // shaders and render targets go before the window does
    dropBefore();
    for (PartMesh& p : m_parts)
        dropPart(p);
    for (DocTab& t : m_tabs)
        for (PartMesh& p : t.parts)
            dropPart(p);
    UnloadShader(m_shader);
    m_edgeLines.unload();
    UnloadRenderTexture(m_cube);
    if (m_logo.id) UnloadTexture(m_logo);
    ui::unloadFonts();
    CloseWindow();
}

// One frame. An error in it (no memory left for a pattern of a million copies) shouldn't take the unsaved work with it.
void App::safeFrame() {
    try {
        frame();
        m_failedFrames = 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        m_building = false;
        if (++m_failedFrames > 5 || m_monkeyCount > 0) throw;  // it doesn't get better: stop, with the work saved (CrashSave.h)
        if (m_autosaveOn) autosave();
        EndScissorMode();
        EndTextureMode();
        EndDrawing();  // (reads the next input, or the same click would do it again)
        message("Something went wrong in that step. Take it back with Ctrl+Z. Your work so far is kept.");
    }
}

void App::run() {
    struct Off { ~Off() { crash::onCrash(nullptr); } } off;
    while (true) {
        if (WindowShouldClose()) guardAllTabs([this] { m_quitRequested = true; });
        if (m_quitRequested) {
            flushNote();
            for (DocTab& t : m_tabs) dropAutosave(t);  // closed on purpose: nothing to recover next time
            break;
        }
        updateUpdater();
        if (m_lostWaits && m_focusField < 0) tellLost();
        if (m_autosaveOn && GetTime() - m_lastAutosave > 60.0 * std::max(1, m_autosaveMinutes)) autosave();
        if (m_scriptVariant >= 0 && m_frame == 1) {  // testing: switch to a variant
            switchVariant(m_scriptVariant);
            m_scriptVariant = -1;
        }
        if (!m_scriptComponent.empty() && m_frame == 1) {  // testing: insert a design as a linked component
            insertComponent(m_scriptComponent);
            m_scriptComponent.clear();
        }
        if (!m_scriptMesh.empty() && m_frame == 1) {  // testing: import a mesh as a body
            startImport(m_scriptMesh);
            m_scriptMesh.clear();
        }
        if (!m_scriptImport.empty() && m_frame == 1) {  // testing: any file, as from the Import button
            importFile(m_scriptImport);
            m_scriptImport.clear();
        }
        if (!m_scriptSvg.empty() && m_frame == 1) {  // testing: import into a new sketch on the Top plane
            createSketch(topPlane(), "Top");
            importSvg(m_scriptSvg);
            m_scriptSvg.clear();
        }
        if (!m_scriptTrace.empty() && m_frame == 1) {
            createSketch(topPlane(), "Top");
            tracePicture(m_scriptTrace);
            m_scriptTrace.clear();
        }
        if (!m_scriptCanvas.empty() && m_frame == 1) {  // testing: a picture on a new sketch
            if (!currentSketch()) createSketch(topPlane(), "Top");
            setCanvas(m_scriptCanvas);
            m_scriptCanvas.clear();
        }
        if (m_monkeyCount > 0 && m_frame > 2) monkeyStep();
        if (m_monkeyCount > 0 && m_frame == 2) monkeyStart();
        if (m_stressAutoPending) m_stressOpen = true;  // (opening a file closes the panel)
        safeFrame();
        m_frame++;
        if (m_bench && m_frame == 3) { runBench(); break; }
        if (!m_scriptExport.empty() && m_frame == 2) {
            for (int id : m_build.timedOut) std::fprintf(stderr, "Warning: step %d took too long and is missing from the part\n", id);
            if (m_scriptExport.size() > 4 && m_scriptExport.substr(m_scriptExport.size() - 4) == ".3mf")
                write3mf(m_scriptExport, mfBodies());
            else if (m_scriptExport.size() > 5 && m_scriptExport.substr(m_scriptExport.size() - 5) == ".pcad")
                std::ofstream(m_scriptExport, std::ios::binary) << ::saveDocument(forFile());  // tests: the design file
            else if (step::isStepName(m_scriptExport)) {
                step::WriteReport rep;
                std::string error;
                double t0 = GetTime();
                writeStep(m_scriptExport, {}, rep, error);
                std::printf("%s: %d bodies, %d flat, %d round, %d curved, %d facets, %d rough, %.2f s %s\n", m_scriptExport.c_str(), rep.solids, rep.planes - rep.facets,
                            rep.round, rep.curved, rep.facets, rep.roughBodies, GetTime() - t0, error.c_str());
            } else
                writeStl(m_scriptExport, m_build.tris);
            if (m_screenshot.empty()) break;
        }
        if (!m_scriptRender.empty() && m_frame == 3) {
            int w, h;
            rnd::sizeOf(m_doc.render.size, GetScreenWidth(), GetScreenHeight(), w, h, m_doc.render.ownW, m_doc.render.ownH);
            double t0 = GetTime();
            bool ok = renderPng(m_scriptRender, w, h, m_scriptRenderSamples > 0 ? m_scriptRenderSamples : 16);
            std::printf("%s %s (%d x %d, %.1f s)\n", ok ? "Rendered" : "Could not render", m_scriptRender.c_str(), w, h, GetTime() - t0);
            if (m_screenshot.empty()) break;
        }
        if (!m_scriptSheetDxf.empty() && m_frame == 2) {
            exportFlatDxf(m_scriptSheetDxf);
            std::printf("%s\n", m_message.c_str());
            if (m_screenshot.empty()) break;
        }
        if (!m_scriptStress.empty() && m_frame == 2) {
            std::string err = writeStressReport(m_scriptStress);
            std::printf("%s\n", err.empty() ? "Saved the stress report" : err.c_str());
            if (m_screenshot.empty()) break;
        }
        if (!m_scriptDrawing.empty() && m_frame == 2) {
            const std::string end = m_scriptDrawing.size() > 4 ? m_scriptDrawing.substr(m_scriptDrawing.size() - 4) : "";
            exportDrawing(end == ".pdf" ? kDwgPdf : end == ".csv" ? kDwgCsv : kDwgDxf, m_scriptDrawing);
            std::printf("%s\n", m_message.c_str());
            if (m_screenshot.empty()) break;
        }
        if (!m_screenshot.empty() && m_frame >= 6 && (m_previewJobs.empty() || m_frame > 600)) {
            TakeScreenshot(m_screenshot.c_str());
            break;
        }
    }
}

// How long the slow parts take on the open design (--bench). Run before and after a speed change.
void App::runBench() {
    auto time = [](const char* what, int n, const std::function<void(int)>& f) {
        double t0 = GetTime();
        for (int i = 0; i < n; i++) f(i);
        std::printf("%-30s %9.2f ms\n", what, (GetTime() - t0) * 1000 / n);
        std::fflush(stdout);
    };
    std::printf("%zu features, %zu triangles, %zu edges\n", m_doc.features.size(), m_build.tris.size(), m_build.edges.size());
    SetTargetFPS(0);
    m_undo.clear();
    // change the last (then the first) solid feature a little, as dragging a number does
    auto nudge = [&](bool last) {
        int at = -1;
        for (int i = 0; i < (int)m_doc.features.size(); i++)
            if (m_doc.features[i].type == FeatureType::Extrude && (at < 0 || last)) at = i;
        return at;
    };
    for (bool last : {true, false})
        if (int at = nudge(last); at >= 0)
            time(last ? "edit the last extrude" : "edit the first extrude", 3, [&](int i) { m_doc.features[at].distance += 0.1f + 0.1f * i; rebuild(); });
    // How long the program doesn't answer: pulling the arrow of a step in the middle of the timeline, and closing its dialog
    std::vector<int> pulls;
    for (const Feature& f : m_doc.features) if (f.type == FeatureType::Extrude) pulls.push_back(f.id);
    for (const bool beside : {false, true}) {
        if (pulls.empty()) break;
        const int id = pulls[pulls.size() / 3];
        editFeature(id);
        frame();
        double worst = 0, sum = 0;
        auto step = [&](const std::function<void()>& f) { const double t0 = GetTime(); f(); frame(); m_frame++; const double t = (GetTime() - t0) * 1000; worst = std::max(worst, t); sum += t; };
        for (int k = 0; k < 20; k++) step([&] { m_doc.find(id)->distance += 0.07f; if (beside) rebuildSoon(); else rebuild(); });
        while (m_job) frame();
        std::printf("%-30s %9.2f ms a picture, %.2f ms at worst\n", beside ? "pulling an arrow" : "the same, waiting each time", sum / 20, worst);
        m_doc.find(id)->distance += 0.07f;
        worst = 0;
        if (beside) m_closing = m_frame;
        const double t0 = GetTime();
        step([&] { finishFeature(true); });
        while (m_job) step([] {});
        std::printf("%-30s %9.2f ms at worst, ready after %.2f ms\n", beside ? "OK" : "the same, waiting", worst, (GetTime() - t0) * 1000);
    }
    std::string file;
    time("making the file's text", 3, [&](int) { file = ::saveDocument(forFile()); });
    time("reading it", 3, [&](int) { Document d; std::string err; loadDocument(file, d, err); });
    std::printf("%-30s %9.2f MB\n", "the file", file.size() / 1e6);
    if (std::ifstream status("/proc/self/status"); status)  // (Linux only)
        for (std::string line; std::getline(status, line);)
            if (line.rfind("VmRSS", 0) == 0 || line.rfind("VmHWM", 0) == 0) std::printf("%-30s %9.0f MB\n", line[2] == 'R' ? "memory" : "memory at most", std::atof(line.c_str() + 6) / 1024);
    Vector2 mid = {(float)GetScreenWidth() / 2, (float)GetScreenHeight() / 2};
    int hits = 0;
    time("body under the mouse", 20, [&](int i) { SetMousePosition((int)mid.x + i, (int)mid.y); hits += pickBody() >= 0; });
    time("frame, mouse still", 20, [&](int) { frame(); });
    time("frame, turning the view", 20, [&](int i) { m_orbit.setView(m_orbit.target(), 30.0f + i, 30, m_orbit.distance()); frame(); });
    m_showEdges = false;
    time("frame, edges hidden", 20, [&](int) { frame(); });
    m_showEdges = true;
    m_section = true;
    time("frame, section view", 10, [&](int) { frame(); });
    m_section = false;
    m_massPanel = true;
    time("frame, properties open", 10, [&](int) { frame(); });
    m_massPanel = false;
    const Feature* big = nullptr;  // the sketch with the most shapes
    for (const Feature& f : m_doc.features)
        if (f.type == FeatureType::Sketch && (!big || f.shapes.size() > big->shapes.size())) big = &f;
    auto wiggle = [&](int i) { SetMousePosition((int)mid.x + 3 * i, (int)mid.y + i); frame(); };
    if (big) {
        std::printf("%zu shapes in the biggest sketch\n", big->shapes.size());
        editSketch(big->id);
        time("frame, sketch open", 10, wiggle);
        setSketchTool(SketchTool::Line);
        time("frame, drawing a line", 10, wiggle);
        enterModel();
        m_mode = Mode::PickProfile;
        time("frame, picking a shape", 10, wiggle);
    }
    enterModel();
    m_mode = Mode::Measure;
    time("frame, measuring", 10, wiggle);
    enterModel();
    time("undo step", 10, [&](int) { beginChange(); });
}

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
// Interference: look for bodies that share space, now and while joints move. Shown until the next
// change to the part (rebuild) or until the panel is closed.
void App::runInterference() {
    m_overlaps = findOverlaps(m_build);
    m_gaps = findGaps(m_build);
    m_motionHits = findMotionHits(m_doc, m_build);
    m_interference = true;
}

void App::message(const std::string& text) {
    m_messageDone = false;
    m_message     = text;
    m_messageTime = GetTime();
}

// ---------------------------------------------------------------------------
// Theme: remembered in a small text file in the program's own folder (AppFiles.h)
// ---------------------------------------------------------------------------
static std::string themeSettingPath() { return files::path("theme.txt"); }

int loadThemeSetting() {
    std::ifstream in(std::filesystem::u8path(themeSettingPath()));
    int t = 0;
    if (in >> t) return t;
    return 0;
}

// UI size: 0 = automatic, otherwise percent. Kept in uisize.txt in the same folder.
static std::string uiScaleSettingPath() { return files::path("uisize.txt"); }

int loadUiScaleSetting() {
    std::ifstream in(std::filesystem::u8path(uiScaleSettingPath()));
    int p = 0;
    if (in >> p) return p;
    return 0;
}

void App::setUiScale(int percent) {
    ui::setScaleSetting(percent);
    std::ofstream out(std::filesystem::u8path(uiScaleSettingPath()));
    if (out) out << ui::scaleSetting() << "\n";
    ui::updateScale();
    int now = (int)std::lround(ui::scale() * 100);
    if (ui::scaleSetting() == 0) message("UI size: automatic (" + std::to_string(now) + "%)");
    else if (now != ui::scaleSetting()) message("UI size: " + std::to_string(ui::scaleSetting()) + "% (" + std::to_string(now) + "% fits this window)");
    else message("UI size: " + std::to_string(now) + "%");
}

// Ctrl + / Ctrl -: one step bigger or smaller than what is used now
void App::stepUiScale(int dir) {
    static const int steps[] = {75, 90, 100, 110, 125, 150, 175, 200, 250, 300};
    int now = (int)std::lround(ui::scale() * 100);
    int pick = now;
    if (dir > 0) {
        for (int st : steps) if (st > now) { pick = st; break; }
    } else {
        for (int k = (int)(sizeof(steps) / sizeof(steps[0])) - 1; k >= 0; k--) if (steps[k] < now) { pick = steps[k]; break; }
    }
    setUiScale(pick);
}

void applyLayout() {
    kRibbonH  = 64;
    kToolbarH = kAppBarH + kTabH + kRibbonH;
    kViewLeft = kDataW + (ui::theme.floatingBrowser ? 0 : kTimelineW);
    kPanelLeft = kDataW + kTimelineW;
}

void App::setTheme(int index) {
    ui::applyTheme(index);
    applyLayout();
    auto rgb = [](Color c) { return desk::Rgb{c.r, c.g, c.b}; };
    desk::titleBar(ui::theme.dark, rgb(ui::col::appBar), rgb(ui::col::appBarText));
}

void App::cycleTheme() { pickTheme((ui::currentTheme() + 1) % ui::themeCount()); }

void App::pickTheme(int index) {
    setTheme(index);
    std::ofstream out(std::filesystem::u8path(themeSettingPath()));
    if (out) out << ui::currentTheme() << "\n";
    message(std::string("Theme: ") + ui::themeName(ui::currentTheme()));
}

// ---------------------------------------------------------------------------
// Settings: everything else the Settings window changes, in settings.txt in
// the same folder ("name value" on each line). Theme and UI size keep their own files.
// ---------------------------------------------------------------------------
static std::string settingsPath() { return files::path("settings.txt"); }

void App::loadSettings() {
    std::ifstream in(std::filesystem::u8path(settingsPath()));
    std::string key;
    float v;
    while (in >> key >> v) {
        if (key == "autosave") m_autosaveMinutes = std::clamp((int)v, 0, 60);
        else if (key == "grid") m_showGrid = v != 0;
        else if (key == "edges") m_showEdges = v != 0;
        else if (key == "sketchsnap") m_snapGrid = v != 0;
        else if (key == "sketchareas") m_showProfiles = v != 0;
        else if (key == "sketchpoints") m_showPoints = v != 0;
        else if (key == "firstscales") m_firstScales = v != 0;
        else if (key == "sketchdims") m_showDims = v != 0;
        else if (key == "sketchrules") m_showRules = v != 0;
        else if (key == "sketchhelpers") m_showConstruction = v != 0;
        else if (key == "ortho") m_orbit.setOrtho(v != 0);
        else if (key == "orbit") m_orbit.orbitSpeed = std::clamp(v, 0.1f, 3.0f);
        else if (key == "zoominvert") m_orbit.invertZoom = v != 0;
        else if (key == "start") m_showStart = v != 0;
        else if (key == "material") m_material = std::clamp((int)v, 0, 3);
        else if (key == "infill") m_infill = std::clamp(v, 0.0f, 100.0f);
        else if (key == "versions") m_versionOnSave = v != 0;
        else if (key == "datapanel") m_dataOpen = v != 0;
        else if (key == "collisions") m_warnCollisions = v != 0;
        else if (key == "printx") m_bed.x = std::clamp(v, 10.0f, 5000.0f);
        else if (key == "printy") m_bed.y = std::clamp(v, 10.0f, 5000.0f);
        else if (key == "printz") m_bed.z = std::clamp(v, 10.0f, 5000.0f);
        else if (key == "printwall") m_printWall = std::clamp(v, 0.05f, 10.0f);
        else if (key == "printlean") m_overhangAngle = std::clamp(v, 0.0f, 89.0f);
        else if (key == "printroom") m_fitRoom = std::clamp(v, 0.01f, 5.0f);
        else if (key == "liblist") m_libList = v != 0;
        else if (key == "libbyname") m_libByName = v != 0;
        else if (key == "updatecheck") m_updateCheckOnStart = v != 0;
    }
}

void App::saveSettings() const {
    std::ofstream out(std::filesystem::u8path(settingsPath()));
    if (!out) return;  // a read-only folder: settings just last until the program closes
    out << "autosave " << m_autosaveMinutes << "\n"
        << "grid " << (m_showGrid ? 1 : 0) << "\n"
        << "edges " << (m_showEdges ? 1 : 0) << "\n"
        << "sketchsnap " << (m_snapGrid ? 1 : 0) << "\n"
        << "sketchareas " << (m_showProfiles ? 1 : 0) << "\n"
        << "sketchpoints " << (m_showPoints ? 1 : 0) << "\n"
        << "firstscales " << (m_firstScales ? 1 : 0) << "\n"
        << "sketchdims " << (m_showDims ? 1 : 0) << "\n"
        << "sketchrules " << (m_showRules ? 1 : 0) << "\n"
        << "sketchhelpers " << (m_showConstruction ? 1 : 0) << "\n"
        << "ortho " << (m_orbit.orthoChosen() ? 1 : 0) << "\n"
        << "orbit " << m_orbit.orbitSpeed << "\n"
        << "zoominvert " << (m_orbit.invertZoom ? 1 : 0) << "\n"
        << "start " << (m_showStart ? 1 : 0) << "\n"
        << "material " << m_material << "\n"
        << "infill " << m_infill << "\n"
        << "versions " << (m_versionOnSave ? 1 : 0) << "\n"
        << "datapanel " << (m_dataOpen ? 1 : 0) << "\n"
        << "collisions " << (m_warnCollisions ? 1 : 0) << "\n"
        << "printx " << m_bed.x << "\n"
        << "printy " << m_bed.y << "\n"
        << "printz " << m_bed.z << "\n"
        << "printwall " << m_printWall << "\n"
        << "printlean " << m_overhangAngle << "\n"
        << "printroom " << m_fitRoom << "\n"
        << "liblist " << (m_libList ? 1 : 0) << "\n"
        << "libbyname " << (m_libByName ? 1 : 0) << "\n"
        << "updatecheck " << (m_updateCheckOnStart ? 1 : 0) << "\n";
}

void App::resetSettings() {
    m_autosaveMinutes = 1;
    m_autosaveOn = m_autosaveAllowed;
    m_showGrid = true;
    m_showEdges = true;
    m_orbit.setOrtho(false);
    m_orbit.orbitSpeed = 1.0f;
    m_orbit.invertZoom = false;
    m_firstScales = true;
    m_showStart = true;
    m_material = 0;
    m_infill = 20;
    m_versionOnSave = true;
    m_updateCheckOnStart = true;
    m_bed = {220, 220, 250};
    m_printWall = 0.8f;
    m_overhangAngle = 45;
    m_fitRoom = 0.2f;
    m_printFor = -1;
    saveSettings();
    if (ui::currentTheme() != 0) pickTheme(0);
    setUiScale(0);
    message("Settings back to the defaults");
}

bool App::panelVisible() const {
    return (m_mode != Mode::Model && m_mode != Mode::Parameters) || (m_mode == Mode::Model && (m_selectedFeature >= 0 || m_bodyPanel));
}

bool App::browserHit(Vector2 m) const {
    if (!CheckCollisionPointRec(m, m_browserRect)) return false;
    if (!ui::theme.floatingBrowser) return true;
    for (const Rectangle& r : m_browserRows)
        if (CheckCollisionPointRec(m, r)) return true;
    return false;
}

bool App::mouseInViewport() const {
    if (m_drawingWs || m_home || m_modal != Modal::None) return false;  // the sheet has its own mouse handling
    if (renderPanelHit()) return false;
    if (m_cubeHeld) return false;  // turning the view with the cube
    Vector2 m = GetMousePosition();
    if (!(m.x > kViewLeft && m.x < ui::screenWi() && m.y > kToolbarH && m.y < ui::screenHi() - kStatusH)) return false;
    if (panelVisible() && CheckCollisionPointRec(m, m_dialogRect)) return false;
    if (ui::theme.floatingBrowser && browserHit(m)) return false;
    if (ui::theme.navBar && CheckCollisionPointRec(m, m_navRect)) return false;
    if (m_menuOpen >= 0) return false;  // a click closes the menu first
    if (m_cmdOpen) return false;        // the command search is open
    if (m_exportOpen) return false;     // the export dialog waits for an answer
    if (m_settingsOpen && CheckCollisionPointRec(m, m_settingsRect)) return false;
    if (m_historyOpen && CheckCollisionPointRec(m, m_historyRect)) return false;
    if (m_mode == Mode::Parameters && CheckCollisionPointRec(m, m_paramsRect)) return false;
    if (m_help.frame >= m_frame - 1 && CheckCollisionPointRec(m, m_help.box)) return false;
    if (m_stressOpen && CheckCollisionPointRec(m, m_stressRect)) return false;
    if (CheckCollisionPointRec(m, m_clashBar)) return false;
    Rectangle cube = cubeRect();
    cube.height += 22;
    return !CheckCollisionPointRec(m, cube);
}

// The view toolbar and the cube only turn the view: a click there doesn't end the number being typed.
bool App::onViewTools(Vector2 m) const {
    if (ui::theme.navBar && CheckCollisionPointRec(m, m_navRect)) return true;
    Rectangle cube = cubeRect();
    cube.height += 22;
    return !m_home && !m_drawingWs && !m_renderWs && CheckCollisionPointRec(m, cube);
}

float App::floatRight() const { return ui::screenW() - (panelVisible() ? kPanelW + 8.0f : 14.0f); }

Rectangle App::cubeRect() const {
    float x = ui::screenW() - kCubeSize - 14 - (panelVisible() && m_dialogBesideCube ? kPanelW : 0);
    return {x, (float)kToolbarH + 8, (float)kCubeSize, (float)kCubeSize};
}

float App::pixelSize() const {
    if (m_orbit.ortho()) return m_orbit.camera().fovy / ui::screenH();
    float fovy = m_orbit.camera().fovy * DEG2RAD;
    return 2.0f * m_orbit.distance() * std::tan(fovy / 2) / ui::screenH();
}

float App::typed(int field, bool& has) const {
    has = false;
    const std::string& s = m_fields[field];
    if (s.empty() || s == "-" || s == ".") return 0.0f;
    float v = 0;
    std::string why;
    has = typedValue(s, v, why);
    return v;
}

// A number or a formula, like "width / 2" or "2 cm". An = in front is for one that starts with a letter: that would pick another tool.
bool App::typedValue(const std::string& s, float& v, std::string& why) const {
    if (s.find_first_not_of("0123456789.-") == std::string::npos) { v = (float)std::atof(s.c_str()); return true; }
    double d = 0;
    if (!evalWithParams(m_doc, s[0] == '=' ? s.substr(1) : s, d, why) || !std::isfinite(d) || std::fabs(d) > 1e5) return false;
    v = (float)d;
    return true;
}

// The formula that was typed for this new dimension goes with it.
void App::keepFormula(SketchRule& r) const {
    for (const std::string& s : m_fields) {
        double d = 0, plain = 0;
        std::string why;
        const std::string f = s.empty() || s[0] != '=' ? s : s.substr(1);
        if (f.find_first_not_of("0123456789.-") == std::string::npos || !evalWithParams(m_doc, f, d, why) || std::fabs(std::fabs(d) - r.value) > 1e-3) continue;
        if (evalExpr(f, NameLookup{}, plain, why)) continue;  // ("2 cm" is just a number)
        r.exprs["value"] = d < 0 ? "-(" + f + ")" : f;
        return;
    }
}

std::string App::designName() const { return m_path.empty() ? "Untitled" : lib::stem(m_path); }

void App::updateTitle() {
    std::string name = designName();
    std::string ver = upd::currentVersion();
    if (!ver.empty() && ver[0] >= '0' && ver[0] <= '9') ver = "v" + ver;
    std::string title = "ParametricCAD " + ver + " - " + name + (m_dirty ? " *" : "");
    SetWindowTitle(title.c_str());
}

void App::lookAt(const SketchPlane& p) {
    // straight up or down has no direction of its own: a rounding error in it must not turn the view round
    float yaw   = std::hypot(p.n.x, p.n.z) < 1e-4f ? 0 : std::atan2(p.n.x, p.n.z) * RAD2DEG;
    float pitch = std::asin(Clamp(p.n.y, -1.0f, 1.0f)) * RAD2DEG;
    m_orbit.setView(p.origin, yaw, pitch, m_orbit.distance());
    m_orbit.faceOn(m_orbit.yaw(), m_orbit.pitch());
}

bool App::allInView() const {
    for (int k = 0; k < 8; k++) {
        const Vector3 lo = m_build.boundsMin, hi = m_build.boundsMax;
        const Vector2 p = ui::toScreen({k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z}, m_orbit.camera());
        if (p.x < 0 || p.x > ui::screenW() - kPanelW || p.y < kToolbarH || p.y > ui::screenH() - kStatusH) return false;
    }
    return true;
}

void App::fitView() {
    Vector3 lo = m_build.boundsMin, hi = m_build.boundsMax;
    bool any = !m_build.empty;
    for (const Feature& f : m_doc.features) {  // what is drawn too: the open sketch and the ones that show
        if (f.type != FeatureType::Sketch || !(m_mode == Mode::Sketch ? f.id == m_sketchId : !f.hidden)) continue;
        for (const Shape& s : f.shapes)
            for (const Polygon2& loop : shapeLoops(s, f.shapes))
                for (Vector2 q : loop) {
                    const Vector3 p = f.plane.to3D(q);
                    lo = any ? Vector3Min(lo, p) : p;
                    hi = any ? Vector3Max(hi, p) : p;
                    any = true;
                }
    }
    if (!any) { lo = {-50, 0, -50}; hi = {50, 0, 50}; }
    Vector3 c = Vector3Scale(Vector3Add(lo, hi), 0.5f);
    float size = Vector3Length(Vector3Subtract(hi, lo));
    m_orbit.setView(c, m_orbit.yaw(), m_orbit.pitch(), std::max(size * 1.6f, 40.0f));
    m_roomAsk = !m_renderWs && !m_drawingWs;
}

Vector2 App::sidePanel(float w, bool alone) {
    if (!alone && (m_studyOpen || m_stressOpen)) return {(float)kPanelLeft + 12, (float)kToolbarH + 12};
    const Rectangle cube = cubeRect();
    const float x = std::max((float)kPanelLeft + 12, floatRight() - w);
    m_sideLeft = std::min(m_sideLeft, x);
    return {x, cube.y + cube.height + 10};
}

float App::freeRight(bool dialog) const {
    float right = std::min(ui::screenW(), m_sideLeft);
    if (dialog && panelVisible()) right = std::min(right, m_dialogRect.x);
    return right;
}

// Called when the windows are drawn. The part moves only when one of them opens or grows over it, or when the view is fitted.
void App::makeRoom() {
    const bool opened = m_sideLeft < m_sideWas - 1;
    if ((opened || m_roomAsk) && (IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE))) return;  // not under the hand
    const bool dialog = m_roomAsk;
    m_sideWas = m_sideLeft;
    m_roomAsk = false;
    if ((!opened && !dialog) || m_build.empty || m_mode == Mode::Sketch) return;
    const float gap = 16, right = freeRight(dialog) - gap, tree = m_browserRect.x + m_browserRect.width + gap;
    if (right > ui::screenW() - gap - 1) return;
    const float left = right - tree > 260 ? tree : (float)kViewLeft + gap;
    for (int pass = 0; pass < 2; pass++) {  // (nearer or further away, it is also seen a little differently)
        float from = 1e9f, to = -1e9f;
        for (int k = 0; k < 8; k++) {
            const Vector3 lo = m_build.boundsMin, hi = m_build.boundsMax;
            const Vector2 p = ui::toScreen({k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z}, m_orbit.camera());
            from = std::min(from, p.x);
            to = std::max(to, p.x);
        }
        if (to <= right || from >= to) return;
        if (!pass && !dialog && (from < -0.2f * ui::screenW() || to > 1.2f * ui::screenW())) return;  // looking at something close up: leave it
        if (to - from > right - left) m_orbit.zoom((to - from) / (right - left));
        else {
            m_orbit.slide((to - right) * pixelSize());
            return;
        }
        float mid = 0;  // smaller now: into the middle of what is free
        for (int k = 0; k < 8; k++) {
            const Vector3 lo = m_build.boundsMin, hi = m_build.boundsMax;
            mid += ui::toScreen({k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z}, m_orbit.camera()).x / 8;
        }
        m_orbit.slide((mid - (left + right) / 2) * pixelSize());
    }
}

void App::centreFree() {
    const float right = freeRight(true), left = m_browserRect.x + m_browserRect.width, mid = ui::screenW() / 2;
    if (mid < right - 160 || right - left < 200) return;
    m_orbit.slide((mid - (left + right) / 2) * pixelSize());
}

bool App::pickPart(Vector3& point, Vector3& normal, float& distance, int* tri) const {
    Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
    TriangleHit hit = hitPart(m_build, ray, seenOnly());
    distance = hit.distance;
    if (!hit) return false;
    point  = hit.point;
    normal = m_build.tris[hit.tri].normal;
    if (tri) *tri = hit.tri;
    return true;
}

const std::vector<BodyStats>& App::stats() const {
    if (m_statsFor != m_buildCount) {
        m_stats = bodyStats(m_build);
        m_statsFor = m_buildCount;
    }
    return m_stats;
}

// What the mouse points at: a spot on the part, or beside it, the same distance away as the middle of the view.
Vector3 App::zoomPoint() const {
    const Camera3D& cam = m_orbit.camera();
    const Ray ray = ui::toWorldRay(GetMousePosition(), cam);
    if (const TriangleHit hit = hitPart(m_build, ray, seenOnly())) return hit.point;
    const Vector3 ahead = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    const float along = Vector3DotProduct(ray.direction, ahead);
    if (along < 1e-4f) return m_orbit.target();
    return Vector3Add(ray.position, Vector3Scale(ray.direction, Vector3DotProduct(Vector3Subtract(m_orbit.target(), ray.position), ahead) / along));
}

// What the mouse can hit: not hidden bodies, and not the half that the section view cuts away.
PickFilter App::seenOnly() const {
    if (m_hiddenBodies.empty() && !sectionOn()) return {};
    return [this, on = sectionOn(), pl = sectionPlane()](int body, Vector3 p) {
        if (m_hiddenBodies.count(body)) return false;
        return !on || p.x * pl.x + p.y * pl.y + p.z * pl.z <= pl.w + 1e-4f;
    };
}

// Is this edge in front, where the mouse is on it? (See-through part: all of them are.)
bool App::edgeInSight(const BuildResult& r, int k, Vector2 mouse) const {
    if (m_xray) return true;
    ui::ScreenView screen(m_orbit.camera());
    auto [a, b] = r.edges[k];
    for (int i = 0; i < 24; i++) {  // the spot of the edge nearest to the mouse on the screen: halve towards it
        const Vector3 m = Vector3Scale(Vector3Add(a, b), 0.5f);
        (Vector2Distance(screen(Vector3Lerp(a, b, 0.499f)), mouse) < Vector2Distance(screen(Vector3Lerp(a, b, 0.501f)), mouse) ? b : a) = m;
    }
    const Ray ray = ui::toWorldRay(screen(a), m_orbit.camera());
    const TriangleHit hit = hitPart(r, ray, seenOnly());
    const float far = Vector3DotProduct(Vector3Subtract(a, ray.position), ray.direction);
    return !hit || hit.distance > far - std::max(0.05f, far * 2e-3f);
}

// An area so thin on the screen that the mouse can hardly be put on it (the ring of a tube from far away): it is
// picked from a few pixels beside it too. `under` is what the mouse is in, it keeps most of its own middle.
int App::thinArea(const Feature& sketch, Vector2 p, int under) const {
    const size_t print = shapesPrint(sketch);
    const ThinAreas* areas = nullptr;
    for (const ThinAreas& a : m_thinAreas)
        if (a.print == print) areas = &a;
    if (!areas) {
        ThinAreas made;
        made.print = print;
        std::vector<int> ids;
        for (const Shape& s : sketch.shapes)
            if (isProfile(s) && s.type != ShapeType::Text) ids.push_back(s.id);
        for (const SketchRegion& r : sketchRegions(sketch)) ids.push_back(r.shape.id);
        if (ids.size() <= 150)
            for (int id : ids) {
                ThinAreas::Area a;
                a.id = id;
                Polygon2 outer;
                std::vector<Polygon2> holes;
                if (!regionFor(sketch, id, outer, holes)) continue;
                float area = std::fabs(signedArea(outer)), round = 0;
                for (const Polygon2& h : holes) area -= std::fabs(signedArea(h));
                a.loops = std::move(holes);
                a.loops.push_back(std::move(outer));
                for (const Polygon2& l : a.loops)
                    for (size_t i = 0; i < l.size(); i++) round += Vector2Distance(l[i], l[(i + 1) % l.size()]);
                a.width = round > 0 ? 2 * area / round : 0;
                made.areas.push_back(std::move(a));
            }
        if (m_thinAreas.size() >= 8) m_thinAreas.erase(m_thinAreas.begin());
        m_thinAreas.push_back(std::move(made));
        areas = &m_thinAreas.back();
    }
    const float px = pixelSize();
    float best = 6 * px;
    for (const ThinAreas::Area& a : areas->areas)
        if (a.id == under) {
            if (a.width < 8 * px) return under;
            best = std::min(best, a.width / 4);
        }
    int found = under;
    for (const ThinAreas::Area& a : areas->areas) {
        if (a.width <= 0 || a.width >= 8 * px) continue;
        for (const Polygon2& l : a.loops)
            for (size_t i = 0; i < l.size(); i++) {
                const Vector2 from = l[i], ab = Vector2Subtract(l[(i + 1) % l.size()], from);
                const float t = Clamp(Vector2DotProduct(Vector2Subtract(p, from), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-9f), 0, 1);
                if (const float d = Vector2Distance(p, Vector2Add(from, Vector2Scale(ab, t))); d < best) { best = d; found = a.id; }
            }
    }
    return found;
}

int App::pickShape(const Feature& sketch, Vector2 p, bool profilesOnly) const {
    int   best = -1;
    float bestArea = 1e30f;
    for (const Shape& s : sketch.shapes) {
        if (!shapeClosed(s) || (profilesOnly && s.construction)) continue;
        if (isMultiLoop(s)) {
            // Text: anywhere in its box. Offsets: inside an odd number of its loops.
            std::vector<Polygon2> loops = shapeLoops(s, sketch.shapes);
            if (loops.empty()) continue;
            float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f, area = 0;
            int inside = 0;
            for (const Polygon2& l : loops) {
                for (Vector2 v : l) { x0 = std::min(x0, v.x); y0 = std::min(y0, v.y); x1 = std::max(x1, v.x); y1 = std::max(y1, v.y); }
                if (pointInPolygon(p, l)) inside++;
                area += std::fabs(signedArea(l));
            }
            bool hit = s.type == ShapeType::Text ? (p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1) : (inside % 2 == 1);
            if (s.type == ShapeType::Text) area = (x1 - x0) * (y1 - y0);
            if (hit && area < bestArea) { bestArea = area; best = s.id; }
            continue;
        }
        Polygon2 o = shapeOutline(s);
        if (!pointInPolygon(p, o)) continue;
        float a = std::fabs(signedArea(o));
        if (a < bestArea) { bestArea = a; best = s.id; }
    }
    if (profilesOnly)  // areas closed by separate lines and arcs
        for (const SketchRegion& r : sketchRegions(sketch)) {
            if (!pointInPolygon(p, r.shape.pts)) continue;
            float a = std::fabs(signedArea(r.shape.pts));
            if (a < bestArea - 1e-4f) { bestArea = a; best = r.shape.id; }
        }
    if (profilesOnly) best = thinArea(sketch, p, best);
    return best >= 0 ? best : pickLine(sketch, p);
}

int App::pickLine(const Feature& sketch, Vector2 p) const {
    float tol = pixelSize() * 6.0f;
    for (const Shape& s : sketch.shapes) {
        if (shapeClosed(s)) continue;
        if (s.pts.size() == 1 && picksLoft()) {  // a point can be the end of a loft
            if (Vector2Distance(p, s.pts[0]) < 1.5f * tol) return s.id;
            continue;
        }
        Polygon2 o = shapeOutline(s);
        for (size_t k = 0; k + 1 < o.size(); k++) {
            Vector2 a = o[k], b = o[k + 1], ab = Vector2Subtract(b, a);
            float t = Clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-9f), 0, 1);
            if (Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t))) < tol) return s.id;
        }
    }
    return -1;
}

// Does a click choose a shape for a loft now?
bool App::picksLoft() const { return (m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Loft) || (m_mode == Mode::EditFeature && m_loftAdding); }

bool App::pickProfileUnderMouse(int& sketchId, int& shapeId) const {
    Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
    float best = 1e30f;
    const Feature* had = nullptr;
    bool hadShown = false;
    const TriangleHit part = hitPart(m_build, ray, seenOnly());
    const float wall = part ? part.distance : 1e30f;  // what lies behind the part can't be seen
    sketchId = shapeId = -1;
    auto size = [](const Feature& f, int id) {
        for (const Shape& s : f.shapes)
            if (s.id == id) {
                float a = 0;
                for (const Polygon2& l : shapeLoops(s, f.shapes)) a = std::max(a, std::fabs(signedArea(l)));
                return a;
            }
        for (const SketchRegion& r : sketchRegions(f))
            if (r.shape.id == id) return std::fabs(signedArea(r.shape.pts));
        return 1e30f;
    };
    for (const Feature& f : m_doc.features) {
        if (f.type == FeatureType::Sketch && pickingDrawing() && !offersDrawing(f)) continue;
        if (f.type != FeatureType::Sketch || (f.hidden && (m_mode == Mode::Model || (m_mode == Mode::PickProfile && !offersHidden() && f.id != m_pickSketch)))) continue;
        Vector2 p;
        float dist;
        if (!f.plane.intersect(ray, p, &dist)) continue;
        if (m_mode == Mode::Model && dist > wall + std::max(0.05f, dist * 2e-3f)) continue;  // behind the part
        int id = -1;
        if (const Feature* tool = pickingDrawing() ? drawnTool() : nullptr; tool && tool->type != FeatureType::Emboss) id = pickLine(f, p);  // a line wins over the area it lies in
        if (id < 0 && picksLoft())  // a point, also when it lies inside a shape
            if (const int at = pickLine(f, p); at >= 0 && std::any_of(f.shapes.begin(), f.shapes.end(), [&](const Shape& s) { return s.id == at && s.pts.size() == 1; })) id = at;
        if (id < 0) id = pickShape(f, p, true);
        if (id < 0) continue;
        bool closed = false;
        for (const Shape& s : f.shapes)
            if (s.id == id) closed = isProfile(s) || (picksLoft() && s.type == ShapeType::Polyline && s.pts.size() == 1);
        if (id >= kRegionIdBase) closed = true;
        bool pathPick = m_mode == Mode::PickProfile && ((m_newFeatureType == FeatureType::Sweep && (m_loftFirstSketch >= 0 || m_newPipe)) || m_newFeatureType == FeatureType::Rib || isSheetFeature(m_newFeatureType) || m_newFeatureType == FeatureType::Extrude);
        if (const Feature* tool = pickingDrawing() ? drawnTool() : nullptr) {
            if (closed ? tool->type == FeatureType::Web : tool->type == FeatureType::Emboss) continue;
            pathPick = true;
        }
        if (closed && m_mode == Mode::PickProfile && (m_newFeatureType == FeatureType::Flange || m_newFeatureType == FeatureType::Bend)) continue;  // these follow a line
        if (!closed && !pathPick) continue;  // a sweep path may be an open line
        // A sketch that is shown wins over a hidden one, then the nearest, then (in the same plane) the smallest area
        const float same = std::max(0.01f, dist * 1e-4f);
        if (m_mode == Mode::PickProfile && (m_newFeatureType == FeatureType::Thread || m_newFeatureType == FeatureType::Coil) &&
            std::none_of(f.shapes.begin(), f.shapes.end(), [&](const Shape& s) { return s.id == id && s.type == ShapeType::Circle; })) continue;  // these go around a circle
        const bool shown = f.id == m_pickSketch || (!f.hidden && dist < wall + std::max(0.05f, dist * 2e-3f));
        bool wins = !had || (shown != hadShown ? shown : dist < best - same || (dist < best + same && size(f, id) < size(*had, shapeId) * 0.999f));
        if (wins) { best = dist; had = &f; hadShown = shown; sketchId = f.id; shapeId = id; }
    }
    return sketchId >= 0;
}

// Extrude and revolve: while the dialog is open, a click on another closed area of the sketch adds it.
bool App::pickingAreas() const {
    if (m_mode != Mode::EditFeature || toolOpen() != ToolKind::None) return false;
    const Feature* f = m_doc.find(m_featureId);
    return f && (f->type == FeatureType::Extrude || f->type == FeatureType::Revolve) && m_doc.find(f->sketchId);
}

int App::areaUnderMouse() const {
    const Feature* sk = m_doc.find(m_doc.find(m_featureId)->sketchId);
    Vector2 p;
    if (!mouseInViewport() || !sk->plane.intersect(ui::toWorldRay(GetMousePosition(), m_orbit.camera()), p)) return -1;
    const int id = pickShape(*sk, p, true);
    if (m_doc.find(m_featureId)->thin > 0) return isOpenCurve(*sk, id) ? id : -1;  // walls along lines: one more line
    if (id >= kRegionIdBase) return id;
    for (const Shape& s : sk->shapes)
        if (s.id == id && isProfile(s)) return id;
    return -1;
}

Feature* App::currentSketch() {
    Feature* f = m_doc.find(m_sketchId);
    return (f && f->type == FeatureType::Sketch) ? f : nullptr;
}

// ---------------------------------------------------------------------------
// Document changes
// ---------------------------------------------------------------------------
void App::beginChange() {
    m_changes++;
    m_wasDirty = m_dirty;
    m_oldRedo = std::move(m_redo);
    m_redo.clear();
    m_undo.push_back(m_doc);
    if (m_mode != Mode::EditFeature) m_bodiesBefore = {m_build.bodyIds.begin(), m_build.bodyIds.end()};
    while (m_undo.size() > 300) {  // the oldest goes, but never the one an open dialog goes back to on Cancel
        bool guard = m_mode == Mode::EditFeature && m_editBase == 0;
        m_undo.erase(m_undo.begin() + (guard ? 1 : 0));
        if (!guard) m_editBase--;
    }
    m_dirty = true;
    updateTitle();
}

void App::takeBack() {
    m_doc = m_undo.back();
    m_undo.pop_back();
    m_redo  = std::move(m_oldRedo);
    m_dirty = m_wasDirty;
    updateTitle();
}

// A feature's dialog opens. Whatever is changed until it closes (typing, dragging the arrow, picking edges)
// is one thing: Cancel goes back to how the design is in m_undo[m_editBase].
void App::beginEdit(bool isNew) {
    if (!isNew) beginChange();  // (a new feature did that before it was added)
    m_editBase     = (int)m_undo.size() - 1;
    m_editDirty    = m_wasDirty;
    m_editRedo     = std::move(m_oldRedo);
    m_mode         = Mode::EditFeature;
    m_colorPicker  = false;
    m_featureIsNew = isNew;
    m_openedBroken = false;
    m_dirty        = isNew || m_editDirty;  // just looking changes nothing
}

// Another version of the design (undo, redo, Cancel). The marker in the timeline stays between the same features.
void App::showVersion(Document next) {
    int marker = -1;
    if (m_rollback >= 0 && m_rollback < (int)m_doc.features.size()) {
        for (size_t i = m_rollback; i < m_doc.features.size() && marker < 0; i++) marker = next.indexOf(m_doc.features[i].id);
        for (int i = m_rollback - 1; i >= 0 && marker < 0; i--)
            if (int at = next.indexOf(m_doc.features[i].id); at >= 0) marker = at + 1;
    }
    m_rollback = marker >= 0 && marker < (int)next.features.size() ? marker : -1;
    m_doc = std::move(next);
    m_keptSketch.id = -1;  // that version is right as it is
}

// Something new in the open sketch doesn't cut holes in what was made from it earlier.
void App::keepSolid() {
    const Feature* sk = m_mode == Mode::Sketch ? currentSketch() : nullptr;
    if (!sk) { m_keptSketch.id = -1; return; }
    const size_t print = shapesPrint(*sk);
    // One change can be many builds: a number that is typed (6, then 60), a point that is dragged. What an area became is worked out
    // from how it was before the change each time, or an area that is gone for a moment on the way would stay out.
    if (m_areasBefore.change != m_changes || m_areasBefore.sketch.id != m_keptSketch.id || m_meantAsHoles) {
        m_areasBefore.change = m_changes;
        m_areasBefore.sketch = m_meantAsHoles ? *sk : m_keptSketch;
        m_areasBefore.of.clear();
        for (const Feature& f : m_doc.features)
            if (f.sketchId == sk->id) m_areasBefore.of[f.id] = {f.shapeId, f.moreShapes};
    }
    if (m_keptSketch.id == sk->id && m_keptPrint != print && !m_meantAsHoles) {
        currentSketch()->hidden = m_areasBefore.sketch.hidden;
        for (Feature& f : m_doc.features) {
            std::vector<int> kept;
            if (f.sketchId != sk->id) continue;
            if (auto it = m_areasBefore.of.find(f.id); it != m_areasBefore.of.end()) { f.shapeId = it->second.first; f.moreShapes = it->second.second; }
            if (!keepAreas(f, m_areasBefore.sketch, *sk, kept) || kept.empty()) continue;
            currentSketch()->hidden = false;  // there is something in it again that can be extruded
            message(f.name + " stays solid there. Want a hole? Press E, click the new shape and pull it through the part");
        }
    }
    m_meantAsHoles = false;
    m_keptSketch = *sk;
    m_keptPrint  = print;
}

void App::addFeature(const Feature& f) {
    m_justAdded = f.id;
    foldAgain();
    if (m_rollback >= 0 && m_rollback < (int)m_doc.features.size()) {
        m_doc.features.insert(m_doc.features.begin() + m_rollback, f);
        m_rollback++;
    } else {
        m_rollback = -1;
        m_doc.features.push_back(f);
    }
}

// The meshes of bodies that the new build leaves exactly as they were: they don't have to be sent to
// the graphics card again.
// The edges of one body, to be drawn with it.
void uploadEdgesOf(PartMesh& part, const BuildResult& r, int body) {
    const auto [a, b] = std::equal_range(r.edgeBody.begin(), r.edgeBody.end(), body);  // (bodies are in number order)
    part.edges = uploadEdges(r.edges.data() + (a - r.edgeBody.begin()), b - a);
}

std::vector<PartMesh> App::keepMeshes(const BuildResult& next) {
    std::vector<PartMesh> out(next.bodyIds.size());
    for (size_t n = 0; n < out.size(); n++)
        for (size_t o = 0; o < m_build.bodyIds.size() && o < m_parts.size(); o++) {
            if (m_build.bodyIds[o] != next.bodyIds[n] || !m_parts[o].loaded) continue;
            auto [a, b] = m_build.bodyTris[o];
            auto [c, d] = next.bodyTris[n];
            if (b - a != d - c || std::memcmp(&m_build.tris[a], &next.tris[c], (b - a) * sizeof(Triangle3)) != 0) continue;
            out[n] = m_parts[o];
            m_parts[o] = PartMesh{};
        }
    return out;
}

bool App::goesOn() {
    const int field = m_typedFrame == m_frame || m_typedLate ? m_focusField : -1, press = IsMouseButtonDown(MOUSE_BUTTON_LEFT) ? m_presses : -1;
    const bool same = (field >= 0 && field == m_firmField) || (press >= 0 && press == m_firmPress);
    if (m_carryOn) return true;
    m_firmField = field;
    m_firmPress = press;
    return same;
}

void App::rebuild() {
    if (m_buildSeconds > 0.25 && m_typedFrame == m_frame) {  // "12.5" is one change, not three
        m_rebuildAt = GetTime() + 0.45;
        return;
    }
    dropBuild();
    const BuildAsk ask = startBuild();
    finishBuild(work(m_doc, ask, m_buildMemory.get()));
}

// Gets the design ready to be built, and says what is to be built of it.
App::BuildAsk App::startBuild() {
    m_rebuildAt = 0;
    m_building = true;
    m_firmPicks.beforeBuild(m_doc, goesOn());
    m_paramError = applyParameters(m_doc);
    updateAttachedPlanes(m_doc);
    keepSolid();
    if (m_autoOp >= 0)
        if (const Feature* f = m_doc.find(m_autoOp); !f || !hasOperation(f->type)) m_autoOp = -1;
    if (m_rollback >= (int)m_doc.features.size()) m_rollback = -1;
    syncComponents(m_doc);
    tidyGroups(m_doc);
    if (editingJoint()) {  // in a loop, what is typed in the dialog stays
        m_doc.loopHold.clear();
        for (int way = 0; way < dofCount(*m_doc.find(m_featureId)); way++) m_doc.loopHold.push_back(dofKey(m_featureId, way));
    }
    m_builtUpTo = buildLimit();
    g_previewShell = editingFaces() ? m_featureId : -1;
    return {m_builtUpTo, g_previewShell, m_autoOp, m_hiddenBodies};
}

// The part is worked out: from here on it is the one that is shown.
void App::finishBuild(Built built) {
    m_building = false;
    m_buildCount++;
    if (built.operation)
        if (Feature* f = m_doc.find(m_autoOp)) { f->cut = built.operation->cut; f->body = built.operation->body; }
    if (m_monkeyCount > 0 && m_buildCount % 4 == 0 && !editingFaces()) monkeyCompare(built.doc, built.part);  // (a shell's preview may use the finer one it has)
    m_builtSteps.clear();
    for (const Feature& f : m_doc.features) m_builtSteps.push_back(f.id);
    std::vector<PartMesh> meshes = keepMeshes(built.part);
    m_build = std::move(built.part);
    if (built.faces.triFace.size() == m_build.tris.size() && !m_build.empty) {  // as makeFaces does
        m_edgeBuild = std::move(built.faces);
        m_conBodies.clear();
        m_pickedOf = m_roundOf = m_chainBuild = nullptr;
        m_pickBuilt = m_buildCount;
        m_pickMesh  = m_edgeBuild.tris.data();
    }
    if (m_interference) runInterference();  // keep the interference results up to date
    m_buildSeconds = built.seconds;
    if (m_monkeyCount > 0 && m_buildSeconds > 1) {
        const Feature* f = m_doc.find(m_featureId >= 0 ? m_featureId : m_selectedFeature);
        std::fprintf(stderr, "  SLOW BUILD: %.1f s, %zu triangles, at %s (type %d)\n", m_buildSeconds, m_build.tris.size(), f ? f->name.c_str() : "?", f ? (int)f->type : -1);
        if (const char* to = std::getenv("PCAD_SLOW")) lib::writeFile(std::string(to) + "/slow-" + std::to_string(m_buildCount) + ".pcad", ::saveDocument(m_doc));
    }
    m_limitsValid = false;  // the motion study works out where parts touch again
    m_gravityModel.clear();
    m_doc.loopHold.clear();
    m_firmPicks.remember(m_doc, m_build);  // names for new picks; sketches and joints moved along with their faces
    for (auto it = m_lostSeen.begin(); it != m_lostSeen.end();) {  // (features that aren't built now keep their place on the list)
        int at = m_doc.indexOf(*it);
        if (at < 0 || ((m_builtUpTo < 0 || at < m_builtUpTo) && m_build.errors[at].empty())) it = m_lostSeen.erase(it);
        else ++it;
    }
    tellLost();
    for (const int top = m_doc.maxBody(); !m_hiddenBodies.empty() && *m_hiddenBodies.rbegin() > top;) m_hiddenBodies.erase(*m_hiddenBodies.rbegin());  // or the next new body can't be seen
    for (auto it = m_selBodies.begin(); it != m_selBodies.end();)  // what is gone can't stay selected
        if (std::find(m_build.bodyIds.begin(), m_build.bodyIds.end(), *it) == m_build.bodyIds.end()) it = m_selBodies.erase(it);
        else ++it;
    m_projTri = m_projEdge = -1;  // triangle numbers change with the mesh
    m_projLine = {};
    m_projLoops.clear();
    forgetMeasure();
    for (PartMesh& p : m_parts)
        dropPart(p);
    m_parts = std::move(meshes);
    std::vector<size_t> fresh;
    for (size_t i = 0; i < m_build.bodyIds.size(); i++)
        if (!m_parts[i].loaded && m_build.bodyTris[i].second > m_build.bodyTris[i].first) fresh.push_back(i);
    std::vector<Mesh> ready(fresh.size());
    sideBySide(fresh.size(), [&](size_t k) {
        const auto [a, b] = m_build.bodyTris[fresh[k]];
        ready[k] = shadedMesh(&m_build.tris[a], b - a);
    });
    for (size_t k = 0; k < fresh.size(); k++) {
        sendPart(m_parts[fresh[k]], ready[k], m_shader);
        uploadEdgesOf(m_parts[fresh[k]], m_build, m_build.bodyIds[fresh[k]]);
    }
    m_bodyCentres.assign(m_build.bodyIds.size(), Vector3{});
    for (size_t i = 0; i < m_build.bodyIds.size(); i++) {
        Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = {-1e30f, -1e30f, -1e30f};
        for (size_t t = m_build.bodyTris[i].first; t < m_build.bodyTris[i].second; t++)
            for (Vector3 v : {m_build.tris[t].a, m_build.tris[t].b, m_build.tris[t].c}) { lo = Vector3Min(lo, v); hi = Vector3Max(hi, v); }
        if (lo.x <= hi.x) m_bodyCentres[i] = Vector3Scale(Vector3Add(lo, hi), 0.5f);
    }
}

int App::buildLimit() const {
    int n = (int)m_doc.features.size(), limit = m_rollback >= 0 ? m_rollback : n;
    if (m_mode == Mode::EditFeature)
        if (const Feature* f = m_doc.find(m_featureId); f && f->type != FeatureType::Joint && f->parts.empty())  // (a joint, or where a component stands, is about the whole assembly)
            limit = std::min(limit, m_doc.indexOf(f->id) + 1);
    return limit >= n ? -1 : limit;
}

bool App::missingSteps(std::function<void()> again) {
    needWholePart();
    if (m_build.timedOut.empty() || m_exportAnyway) return false;
    std::string names;
    for (int id : m_build.timedOut)
        if (const Feature* f = m_doc.find(id)) names += (names.empty() ? "" : ", ") + f->name;
    askConfirm("The part is not complete", names + (m_build.timedOut.size() == 1 ? " took too long and is missing from the part." : " took too long and are missing from the part."),
               "Export without it", [this, again] {
        m_exportAnyway = true;
        again();
        m_exportAnyway = false;
    });
    m_modalText += "\nTo get it: right-click it in the timeline, Let it run to the end.";
    return true;
}

void App::runToEnd(int id) {
    const Feature* f = m_doc.find(id);
    if (!f) return;
    askConfirm("Let it run to the end", f->name + " may take many minutes.\nThe program doesn't answer until it is done. Save first if you are unsure.", "Run it", [this, id] {
        const Feature* step = m_doc.find(id);
        if (!step) return;
        message("Working on " + step->name + ". This can take many minutes...");
        m_runToEnd = id;
        m_runToEndFrame = m_frame + 3;  // the message is shown first
    });
}

void App::needWholePart() {
    if (m_mode == Mode::EditFeature && m_builtUpTo != m_rollback) finishFeature(true);
    landBuild();
}

void App::undo() {
    if (m_mode == Mode::Sketch && (m_started || !m_linePts.empty())) { sketchCancel(); return; }
    if (m_drawingWs && dwgDraws() && m_dwgStep > 0) {  // one point back
        m_dwgDraw.pts.pop_back();
        if (m_dwgDraw.pts.empty()) m_dwgStep = 0;
        return;
    }
    if (m_drawingWs && m_dwgStep > 0) { dwgCancel(); return; }  // halfway through placing something: that is what to undo
    if (m_undo.empty()) { message("Nothing to undo"); return; }
    m_redo.push_back(m_doc);
    showVersion(m_undo.back());
    m_undo.pop_back();
    const bool tell = m_mode == Mode::Model;
    if ((m_mode == Mode::EditFeature && !toolStays()) || (m_mode == Mode::Sketch && !currentSketch())) enterModel();
    clearPicked();
    m_dirty = true;
    rebuild();
    updateTitle();
    if (tell) tellUndone("Undone: ", m_doc, m_redo.back());
}

void App::redo() {
    if (m_drawingWs) { m_dwgDraw = {}; dwgCancel(); }
    if (m_redo.empty()) { message("Nothing to redo"); return; }
    m_undo.push_back(m_doc);
    showVersion(m_redo.back());
    m_redo.pop_back();
    const bool tell = m_mode == Mode::Model;
    if ((m_mode == Mode::EditFeature && !toolStays()) || (m_mode == Mode::Sketch && !currentSketch())) enterModel();
    clearPicked();
    m_dirty = true;
    rebuild();
    updateTitle();
    if (tell) tellUndone("Done again: ", m_undo.back(), m_doc);
}

void App::newDocument() {
    freshTab();
    m_home = false;
    rebuild();
    fitView();
    updateTitle();
    message("New design");
}

void App::rememberRecent(const std::string& path) {
    if (path.empty()) return;
    m_recent.erase(std::remove(m_recent.begin(), m_recent.end(), path), m_recent.end());
    m_recent.insert(m_recent.begin(), path);
    if (m_recent.size() > 8) m_recent.resize(8);
    std::ofstream out(std::filesystem::u8path(recentPath()), std::ios::binary);
    for (const std::string& p : m_recent) out << p << "\n";
}

void App::clearRecent() {
    m_recent.clear();
    std::ofstream out(std::filesystem::u8path(recentPath()), std::ios::binary);
    message("Recent files list cleared");
}

void App::openExample(int n) {
    freshTab();
    m_doc = makeDemo(n);
    m_suggestName = demoName(n);
    rebuild();
    fitView();
    updateTitle();
    m_home = false;
    message(std::string("Example: ") + demoName(n) + ".  Ctrl+S keeps your own copy.");
}

void App::openDocument() {
    std::string path = openFileDialog("Design, STEP or mesh file", "pcad;*.step;*.stp;*.stl;*.3mf;*.obj");
    if (path.empty()) return;
    requestOpen(path);
}

void App::openPath(const std::string& path) {
    if (step::isStepName(path)) { openStep(path); return; }
    if (isMeshName(path)) { openMesh(path); return; }
    if (int tab = tabWith(path); tab >= 0) { switchTab(tab); return; }  // it is open already
    std::string data;
    if (!lib::readFile(path, data)) {
        message("Could not open " + path);
        m_recent.erase(std::remove(m_recent.begin(), m_recent.end(), path), m_recent.end());  // gone: forget it
        return;
    }
    Document d;
    std::string err;
    if (!loadDocument(data, d, err)) { message(err); return; }
    freshTab();
    m_home = false;
    m_doc  = d;
    m_path = path;
    m_hiddenBodies = m_doc.hiddenBodies;
    std::string linkNotes;
    int linked = refreshComponents(m_doc, m_path, false, linkNotes);  // parts that changed while this was closed
    m_lastLinkCheck = GetTime();
    rebuild();
    fitView();
    updateTitle();
    rememberRecent(path);
    std::string name = designName();
    if (!linkNotes.empty()) message("Opened " + name + ". Components: " + linkNotes);
    else if (linked) { m_dirty = true; message("Opened " + name + " and updated " + std::to_string(linked) + (linked == 1 ? " component" : " components") + " whose file changed"); }
    else message("Opened " + name);
}

void App::saveDocument(bool saveAs) {
    if (m_path.empty() || saveAs) {
        if (m_path.empty() && m_doc.features.empty()) { message("Nothing to save yet"); return; }
        openSaveBox(!m_path.empty());
        return;
    }
    saveTo(m_path);
}

// The design as it goes into a file: with what is hidden right now, so it looks the same when it is opened again.
const Document& App::forFile() {
    m_doc.hiddenBodies = m_hiddenBodies;
    return m_doc;
}

bool App::saveTo(const std::string& path) {
    for (Feature& f : m_doc.features)  // components: remember where they are from this file's folder
        if (f.type == FeatureType::Import && !f.linkPath.empty()) {
            std::string file = componentFile(f, m_path);
            if (fileStamp(file)) { f.linkPath = file; f.linkRel = componentRelPath(file, path); }
        }
    if (!lib::writeFile(path, ::saveDocument(forFile()))) { message("Could not save " + path); return false; }
    m_path  = path;
    m_dirty = false;
    updateTitle();
    clearAutosave();
    rememberRecent(path);
    messageDone(designName());
    if (m_versionOnSave) {
        bool made = saveVersion(m_versionMsg, true);
        if (made) m_versionMsg.clear();
        if (made || m_messageDone)  // (otherwise the message says why there is no version)
            messageDone(designName() + ", version " + std::to_string(m_historyLog.size()) + (m_historyBranch == "main" ? "" : " on " + m_historyBranch));
    }
    if (m_versionOnSave || m_lib.contains(path)) {
        // a new preview picture, made before the next frame is drawn
        forgetPreview(path);
        m_previewJobs.push_back(path);
    }
    scanLibrary(true);
    return true;
}

// Each design with unsaved work has its own copy: autosave.pcad, autosave-2.pcad, ... and beside it a small file with
// the path the design was opened from, which program has it open, and how often it was brought back only for the
// program to stop again.
static std::string autosavePath(int no) {
    return files::path("autosave" + (no > 1 ? "-" + std::to_string(no) : "") + ".pcad");
}
static std::string autosaveNamePath(int no) {
    return files::path("autosave" + (no > 1 ? "-" + std::to_string(no) : "") + "-name.txt");
}
constexpr int kMaxAutosaves = 99;

// crashing: the program is going down (CrashSave.h). Nothing but writing files then.
void App::autosave(bool crashing) {
    m_lastAutosave = GetTime();
    auto keep = [&](DocTab& t, const Document& doc, const std::string& path) {
        if (!crashing) t.autosaveTries = 0;  // it has been open for a while: the design is all right
        else if (doc.features.empty() && t.autosaveNo) return;  // (it was just being moved to its tab)
        else if (m_building && &t == &m_tabs[m_tab]) t.autosaveTries++;  // working out the part is what failed
        std::string text = ::saveDocument(doc);
        std::string kept = (t.autosaveTries ? std::to_string(t.autosaveTries) : "") + path + "\n" + text;  // (a renamed model needs a new name file)
        if (t.autosaveNo && kept == t.autosaveText) return;
        int no = t.autosaveNo;
        for (int k = 1; !no && k <= kMaxAutosaves; k++)
            if (!lib::exists(autosavePath(k))) no = k;  // (a file nobody here made is from a crash: leave it)
        if (!no) return;
        // the name file first: it says that this copy belongs to a program that is running
        if (!lib::writeFile(autosaveNamePath(no), path + "\n" + runningMark() + "\n" + (t.autosaveTries ? std::to_string(t.autosaveTries) + "\n" : ""))) return;  // a read-only folder: just no autosave
        if (!lib::writeFile(autosavePath(no), text)) return;  // (whole or not at all: a crash halfway leaves the last one)
        t.autosaveNo = no;
        t.autosaveText = std::move(kept);
    };
    if (m_dirty) keep(m_tabs[m_tab], forFile(), m_path);
    for (int i = 0; i < (int)m_tabs.size(); i++) {
        DocTab& t = m_tabs[i];
        if (i == m_tab || !t.autosaveDue) continue;
        keep(t, t.doc, t.path);
        t.autosaveDue = false;  // it can't change while it waits
    }
}

void App::dropAutosave(DocTab& t) {
    t.autosaveDue = false;
    t.autosaveText.clear();
    if (!t.autosaveNo) return;
    std::error_code ec;
    std::filesystem::remove(std::filesystem::u8path(autosavePath(t.autosaveNo)), ec);
    std::filesystem::remove(std::filesystem::u8path(autosaveNamePath(t.autosaveNo)), ec);
    t.autosaveNo = 0;
}

void App::clearAutosave() { dropAutosave(m_tabs[m_tab]); }

bool App::recoverAutosave() {
    std::vector<DocTab> found;
    int left = 0;  // steps switched off
    for (int no = 1; no <= kMaxAutosaves; no++) {
        std::string data, names, path, mark, tries;
        if (!lib::readFile(autosavePath(no), data)) continue;
        lib::readFile(autosaveNamePath(no), names);
        std::stringstream lines(names);
        std::getline(lines, path);
        std::getline(lines, mark);
        std::getline(lines, tries);
        if (markRuns(mark)) continue;  // another ParametricCAD is open with this one: not a crash
        DocTab t;
        t.autosaveNo = no;
        std::string err;
        if (!loadDocument(data, t.doc, err)) {  // out of the way, but not gone: somebody may still get something out of it
            std::error_code ec;
            std::filesystem::rename(std::filesystem::u8path(autosavePath(no)), std::filesystem::u8path(files::path("damaged-autosave-" + std::to_string(std::time(nullptr)) + "-" + std::to_string(no) + ".pcad")), ec);
            if (!ec) dropAutosave(t);
            continue;
        }
        // The program stopped again right after bringing it back: leave out one more of the last steps each time
        t.autosaveTries = std::clamp(std::atoi(tries.c_str()), 0, 1000);
        int leave = t.autosaveTries;
        for (size_t k = t.doc.features.size(); k-- > 0 && leave > 0;)
            if (Feature& f = t.doc.features[k]; f.type != FeatureType::Sketch && !f.suppressed) { f.suppressed = true; leave--; left++; }
        t.hiddenBodies = t.doc.hiddenBodies;
        t.path = path;
        t.dirty = true;  // still unsaved
        found.push_back(std::move(t));
    }
    if (found.empty()) return false;
    if (!askRecover()) {
        for (DocTab& t : found) dropAutosave(t);
        return false;
    }
    size_t n = found.size();
    // From now on they belong to this program. The first one is built now: if the program stops while it does, that is one more try.
    for (DocTab& t : found)
        lib::writeFile(autosaveNamePath(t.autosaveNo), t.path + "\n" + runningMark() + "\n" + std::to_string(t.autosaveTries + (&t == &found[0])) + "\n");
    m_lastAutosave = GetTime() - 60.0 * std::max(1, m_autosaveMinutes) + 10;  // it is all right when it still runs in a few seconds
    m_tabs = std::move(found);
    for (DocTab& t : m_tabs) t.id = m_nextTabId++;
    loadTab(0);  // (the others are built when they are looked at)
    message(n == 1 ? std::string("Brought back the unsaved work from last time. Save it with Ctrl+S.")
                   : "Brought back " + std::to_string(n) + " designs with unsaved work from last time. Save each with Ctrl+S.");
    if (left) message("Brought back the unsaved work. The last " + (left == 1 ? std::string("step is") : std::to_string(left) + " steps are") +
                      " switched off, because the program stopped while building it. Right-click a step to switch it on.");
    return true;
}

// Asks where to save something made from the design (STL, PDF, pictures...). Suggests the folder of the design, or the
// library when it isn't saved there, and never the folder Windows happens to stand in, which is often Downloads.
// Picking another folder makes that the suggestion from then on; picking the usual one goes back to the usual.
std::string App::askExportFile(const char* description, const char* extension, const std::string& name) {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::string usual = m_lib.root(), chosen;
    if (m_lib.contains(m_path)) usual = fs::u8path(m_path).parent_path().u8string();
    else if (!usual.empty()) fs::create_directories(fs::u8path(usual), ec);  // (nothing saved yet)
    std::string keep = files::path("export-folder.txt");
    lib::readFile(keep, chosen);
    if (chosen.empty() || !fs::is_directory(fs::u8path(chosen), ec)) chosen = usual;
    std::string path = saveFileDialog(description, extension, files::suggest(chosen, name));
    std::string where = fs::u8path(path).parent_path().u8string();
    if (where.empty() || lib::samePath(where, chosen)) return path;  // cancelled, or as suggested
    if (lib::samePath(where, usual)) fs::remove(fs::u8path(keep), ec);
    else lib::writeFile(keep, where);
    return path;
}

std::vector<MfBody> App::mfBodies() const {
    std::vector<MfBody> out;
    for (size_t i = 0; i < m_build.bodyIds.size(); i++) {
        int id = m_build.bodyIds[i];
        Color c = m_doc.bodyColor(id);
        auto [a, b] = m_build.bodyTris[i];
        out.push_back({m_doc.bodyName(id), std::vector<Triangle3>(m_build.tris.begin() + a, m_build.tris.begin() + b),
                       c.a ? c : Color{200, 200, 205, 255}});
    }
    return out;
}

void App::export3mf() {
    if (missingSteps([this] { export3mf(); })) return;
    if (m_build.tris.empty()) { message("Nothing to export yet: extrude something first"); return; }
    std::string def = "part.3mf";
    if (!m_path.empty()) {
        size_t slash = m_path.find_last_of("/\\");
        std::string name = slash == std::string::npos ? m_path : m_path.substr(slash + 1);
        size_t dot = name.find_last_of('.');
        def = (dot == std::string::npos ? name : name.substr(0, dot)) + ".3mf";
    }
    std::string path = askExportFile("3MF file", "3mf", def);
    if (path.empty()) return;
    if (write3mf(path, mfBodies())) message("Exported " + path);
    else message("Could not write " + path);
}

void App::exportPicture() {
    if (missingSteps([this] { exportPicture(); })) return;
    if (m_build.tris.empty()) { message("Nothing to take a picture of yet"); return; }
    std::string def = "part.png";
    if (!m_path.empty()) {
        size_t slash = m_path.find_last_of("/\\");
        std::string name = slash == std::string::npos ? m_path : m_path.substr(slash + 1);
        size_t dot = name.find_last_of('.');
        def = (dot == std::string::npos ? name : name.substr(0, dot)) + ".png";
    }
    std::string path = askExportFile("PNG picture", "png", def);
    if (!path.empty()) m_picturePending = path;
}

void App::exportStl() {
    if (missingSteps([this] { exportStl(); })) return;
    if (m_build.tris.empty()) { message("Nothing to export yet: extrude something first"); return; }
    std::string def = "part.stl";
    if (!m_path.empty()) {
        size_t slash = m_path.find_last_of("/\\");
        std::string name = slash == std::string::npos ? m_path : m_path.substr(slash + 1);
        size_t dot = name.find_last_of('.');
        def = (dot == std::string::npos ? name : name.substr(0, dot)) + ".stl";
    }
    std::string path = askExportFile("STL file", "stl", def);
    if (path.empty()) return;
    if (writeStl(path, m_build.tris)) message("Exported " + path);
    else message("Could not write " + path);
}

// One STL per body (name_Body1.stl, name_Body2.stl ...), for printing the parts separately.
void App::exportStlPerBody(const std::string& given) {
    if (given.empty() && missingSteps([this] { exportStlPerBody(""); })) return;
    needWholePart();
    if (m_build.bodyIds.empty()) { message("Nothing to export yet: extrude something first"); return; }
    std::string def = "part.stl";
    if (!m_path.empty()) {
        size_t slash = m_path.find_last_of("/\\");
        std::string name = slash == std::string::npos ? m_path : m_path.substr(slash + 1);
        size_t dot = name.find_last_of('.');
        def = (dot == std::string::npos ? name : name.substr(0, dot)) + ".stl";
    }
    std::string path = given.empty() ? askExportFile("STL files (one per body)", "stl", def) : given;
    if (path.empty()) return;
    if (path.size() > 4 && (path.substr(path.size() - 4) == ".stl" || path.substr(path.size() - 4) == ".STL")) path = path.substr(0, path.size() - 4);
    int written = 0;
    for (size_t i = 0; i < m_build.bodyIds.size(); i++) {
        auto [a, b] = m_build.bodyTris[i];
        if (b <= a) continue;
        std::vector<Triangle3> tris(m_build.tris.begin() + a, m_build.tris.begin() + b);
        if (writeStl(path + "_Body" + std::to_string(m_build.bodyIds[i]) + ".stl", tris)) written++;
    }
    message("Exported " + counted(written, "STL file", "STL files") + ": " + path + "_Body1.stl ...");
}

// Variants (design table): switch the parameters to a saved set, and export every variant at once.
void App::switchVariant(int index) {
    if (index < 0 || index >= (int)m_doc.variants.size()) return;
    beginChange();
    useVariant(m_doc, index);
    m_lastVariant = index;
    m_dirty = true;
    rebuild();
    message("Variant " + m_doc.variants[index].name + (m_paramError.empty() ? "" : ": " + m_paramError));
}

void App::exportVariants(const std::string& given) {
    if (given.empty() && missingSteps([this] { exportVariants(""); })) return;
    needWholePart();
    if (m_doc.variants.empty()) { message("No variants yet: save the parameters as a variant first"); return; }
    std::string def = "part.stl";
    if (!m_path.empty()) {
        size_t slash = m_path.find_last_of("/\\");
        std::string name = slash == std::string::npos ? m_path : m_path.substr(slash + 1);
        size_t dot = name.find_last_of('.');
        def = (dot == std::string::npos ? name : name.substr(0, dot)) + ".stl";
    }
    std::string path = given.empty() ? askExportFile("STL files (one per variant)", "stl", def) : given;
    if (path.empty()) return;
    if (path.size() > 4 && (path.substr(path.size() - 4) == ".stl" || path.substr(path.size() - 4) == ".STL")) path = path.substr(0, path.size() - 4);
    int written = 0;
    std::string problems;
    std::set<std::string> used;
    for (size_t i = 0; i < m_doc.variants.size(); i++) {
        Document d = m_doc;
        useVariant(d, (int)i);
        std::string err = applyParameters(d);
        updateAttachedPlanes(d);  // sketches on faces that moved
        BuildResult b = buildModel(d);
        std::string name = lib::cleanFileName(m_doc.variants[i].name);
        if (name.empty() || !used.insert(lib::lower(name)).second) name += std::to_string(i + 1);
        if (!b.timedOut.empty() && !m_exportAnyway) { problems += (problems.empty() ? "" : ", ") + m_doc.variants[i].name + " (a step took too long)"; continue; }
        if (b.tris.empty()) { problems += (problems.empty() ? "" : ", ") + m_doc.variants[i].name; continue; }
        if (writeStl(path + "_" + name + ".stl", b.tris)) written++;
    }
    std::string msg = "Exported " + counted(written, "STL file", "STL files") + ": " + path + "_<variant>.stl";
    if (!problems.empty()) msg += ". Nothing to export for: " + problems;
    message(msg);
}

// All bodies set down side by side in one STL, so a box and its lid (or a hinge's leaves) go on the
// print plate in one go without moving anything in the design.
void App::exportPrintLayout(const std::string& given) {
    if (given.empty() && missingSteps([this] { exportPrintLayout(""); })) return;
    needWholePart();
    if (m_build.tris.empty()) { message("Nothing to export yet: extrude something first"); return; }
    std::string path = given.empty() ? askExportFile("STL file (laid out for printing)", "stl", "plate.stl") : given;
    if (path.empty()) return;
    std::vector<Triangle3> tris = layoutForPrint(m_build);
    if (writeStl(path, tris)) message("Exported " + std::to_string(m_build.bodyIds.size()) + " bodies side by side to " + path);
    else message("Could not write " + path);
}

// ---------------------------------------------------------------------------
// Modes
// ---------------------------------------------------------------------------
void App::enterModel() {
    sketchCancel();
    if (m_mode == Mode::Sketch) {
        if (Feature* sk = currentSketch()) dropUnusedEdges(*sk);
        // back to how the part was seen before, unless the view was turned meanwhile
        const ViewBack& v = m_viewBack;
        if (v.on && std::fabs(m_orbit.yaw() - v.inYaw) < 0.01f && std::fabs(m_orbit.pitch() - v.inPitch) < 0.01f) m_orbit.setView(v.target, v.yaw, v.pitch, v.distance);
        m_viewBack.on = false;
    }
    m_sketchImport.clear();
    m_mode = Mode::Model;
    m_autoOp = m_throughOp = -1;
    m_firstTool = SketchTool::Select;
    m_sketchId = m_featureId = -1;
    clearPicked();
    m_focusField = -1;
    forgetMeasure();
    if (m_replaceSketch >= 0) {  // done with (or gave up) picking a new face for a sketch
        m_replaceSketch = -1;
        m_rollback = m_replaceRollback;
        rebuild();
    }
    if (m_builtUpTo != buildLimit()) {  // a dialog is closed: what comes after that feature is back
        if (m_closing == m_frame) rebuildSoon();
        else rebuild();
    }
}

// Put a sketch on another plane or face: the timeline rolls back to it, so only what it can sit on is there to click.
void App::startReplaceSketch(int id) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    enterModel();
    int idx = m_doc.indexOf(id);
    if (idx < 0) return;
    m_replaceSketch   = id;
    m_replaceRollback = m_rollback;
    m_rollback        = idx;
    m_mode            = Mode::PickPlane;
    m_selectedFeature = id;
    rebuild();
}

void App::placeSketch(const SketchPlane& plane, const std::string& planeName, int conId) {
    bool face = planeName == "Face";
    int id = m_replaceSketch;
    if (id < 0) {
        createSketch(plane, planeName, conId);
    } else {
        beginChange();
        Feature* s = m_doc.find(id);
        if (!s) { enterModel(); return; }
        s->plane = plane;
        s->planeName = planeName;
        s->conId = conId;
        s->planeOffset = s->planeTilt = 0;
        s->exprs.erase("planeOffset");
        s->exprs.erase("planeTilt");
    }
    Feature* s = id < 0 ? currentSketch() : m_doc.find(id);
    if (!s) return;
    s->attachFeature = face ? m_hoverFaceAttach : -1;
    s->attachCap     = m_hoverFaceCap;
    s->edges.clear();
    if (face) s->edges.push_back({m_hoverFacePoint, m_hoverFacePoint, plane.n, {0, 0, 0}, false});
    if (id < 0) rebuild();
    else {
        std::string name = s->name;
        enterModel();  // puts the timeline marker back and builds
        m_selectedFeature = id;
        message(name + " sits on its new " + (face ? "face" : "plane"));
    }
}

void App::dropLostPicks(Feature& f) {
    auto it = m_build.lostEdges.find(f.id);
    if (it == m_build.lostEdges.end()) return;
    if (f.type == FeatureType::ReplaceFace && firstFace(f) && !f.edges.empty())  // where the faces go: its place in the list stays
        for (const EdgeRef& gone : it->second)
            if (Vector3Distance(f.edges[0].a, gone.a) < 1e-4f && Vector3Distance(f.edges[0].n1, gone.n1) < 1e-4f) { f.edges[0] = EdgeRef{}; m_pickOneFace = true; }
    for (const EdgeRef& gone : it->second)
        f.edges.erase(std::remove_if(f.edges.begin(), f.edges.end(), [&](const EdgeRef& e) {
            return Vector3Distance(e.a, gone.a) < 1e-4f && Vector3Distance(e.b, gone.b) < 1e-4f && Vector3Distance(e.n1, gone.n1) < 1e-4f;
        }), f.edges.end());
}

void App::startSketch(SketchTool first) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    const Feature* on = m_mode == Mode::Model ? m_doc.find(m_selectedFeature) : nullptr;
    const ConGeom* plane = on ? conGeom(on->id) : nullptr;
    const int before = on ? m_doc.indexOf(on->id) : -1;
    const PartPick* face = flatPick();
    const PartPick there = face ? *face : PartPick{};
    enterModel();
    m_firstTool = first;
    if (there.tri >= 0) {  // a flat face is picked: on that one
        const Vector3 n = m_edgeBuild.tris[there.tri].normal;
        m_hoverFacePlane  = planeFromFace(there.at, n);
        m_hoverFacePoint  = there.at;
        m_hoverFaceAttach = findCapFace(m_doc, there.at, n, m_hoverFaceCap, there.tri < (int)m_edgeBuild.triFeature.size() ? m_edgeBuild.triFeature[there.tri] : -1);
        placeSketch(m_hoverFacePlane, "Face");
        return;
    }
    if (plane && plane->type == ConGeom::Plane && (m_rollback < 0 || before < m_rollback)) {  // a construction plane is selected: on that one
        const SketchPlane p = plane->plane;
        createSketch(p, on->name, on->id);
        return;
    }
    m_mode = Mode::PickPlane;
    m_selectedFeature = -1;
}

void App::createSketch(const SketchPlane& plane, const std::string& planeName, int conId) {
    const std::string drawing = std::move(m_sketchImport);  // (editSketch forgets it)
    m_sketchImport.clear();
    const SketchTool first = m_firstTool;
    beginChange();
    Feature f;
    f.id        = m_doc.nextId++;
    f.type      = FeatureType::Sketch;
    f.name      = m_doc.newName(FeatureType::Sketch);
    f.plane     = plane;
    f.planeName = planeName;
    f.conId     = conId;
    addFeature(f);
    rebuild();
    openSketch(f.id);
    m_tool = first;
    if (!drawing.empty()) importSvg(drawing);
}

void App::editSketch(int id) {
    Feature* f = m_doc.find(id);
    if (!f || f->type != FeatureType::Sketch) return;
    enterModel();
    m_mode     = Mode::Sketch;
    m_sketchId = id;
    m_selectedFeature = id;
    m_tool     = SketchTool::Select;
    m_keptSketch = *f;
    m_keptPrint  = shapesPrint(*f);
}

void App::openSketch(int id) {
    const Feature* f = m_doc.find(id);
    if (!f || f->type != FeatureType::Sketch) return;
    enterModel();  // (another sketch may be open: its view goes back first)
    ViewBack was;
    was.on = true;
    was.target = m_orbit.target(); was.yaw = m_orbit.yaw(); was.pitch = m_orbit.pitch(); was.distance = m_orbit.distance();
    editSketch(id);
    f = m_doc.find(id);
    // what is there in the middle, and big enough to work on
    SketchPlane middle = f->plane;
    Vector2 lo = {1e30f, 1e30f}, hi = {-1e30f, -1e30f};
    auto take = [&](Vector2 p) { lo = Vector2Min(lo, p); hi = Vector2Max(hi, p); };
    for (const Shape& s : f->shapes)
        for (Vector2 p : shapeOutline(s)) take(p);
    if (!m_build.empty)
        for (int k = 0; k < 8; k++)
            take(f->plane.to2D({k & 1 ? m_build.boundsMin.x : m_build.boundsMax.x, k & 2 ? m_build.boundsMin.y : m_build.boundsMax.y, k & 4 ? m_build.boundsMin.z : m_build.boundsMax.z}));
    if (lo.x <= hi.x) {
        middle.origin = f->plane.to3D(Vector2Scale(Vector2Add(lo, hi), 0.5f));
        lookAt(middle);
        float size = std::max(Vector2Distance(lo, hi), 10.0f), d = m_orbit.distance();
        if (d < 1.2f * size || d > 5 * size) m_orbit.setView(middle.origin, m_orbit.yaw(), m_orbit.pitch(), 1.8f * size);
    } else {
        lookAt(middle);
    }
    was.inYaw = m_orbit.yaw();
    was.inPitch = m_orbit.pitch();
    m_viewBack = was;
}

void App::finishSketch() {
    int id = m_sketchId;
    enterModel();
    m_selectedFeature = id;
}

void App::setSketchTool(SketchTool t) {
    bool chain = (m_tool == SketchTool::Line || m_tool == SketchTool::Arc) && (t == SketchTool::Line || t == SketchTool::Arc);
    if (chain && !m_linePts.empty()) {
        // Switching between line and arc keeps the chain going.
        m_arcPending = false;
        m_fields[0].clear();
        m_fields[1].clear();
        m_activeField = 0;
        m_tool = t;
        return;
    }
    sketchCancel();
    m_sketchWait = SketchWait::None;
    m_dimFirstShape = -1;
    m_rulePicks.clear();
    m_tool = t;
    m_cornerRule = {-1, 0};
    if (t != SketchTool::Select) clearPicked();
}

void App::startFeature(FeatureType type) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (type == FeatureType::Extrude && !takePicks(false, true).empty()) { startPressPull(); return; }  // a face is pulled out
    if (type == FeatureType::Thread)
        if (const std::vector<PartPick> faces = takePicks(false, true); faces.size() == 1 && threadOnRound(faces[0].tri, false)) return;
    // If a sketch is open with a closed shape selected, use that shape directly.
    int sketchId = -1, shapeId = -1;
    if (m_mode == Mode::Sketch && m_selectedShape >= 0) {
        if (Feature* s = currentSketch())
            for (const Shape& sh : s->shapes)
                if (sh.id == m_selectedShape && isProfile(sh)) { sketchId = s->id; shapeId = sh.id; }
    }
    const std::vector<int> areas = pickedAreas();
    if (!areas.empty() && type != FeatureType::Rib && !isSheetFeature(type)) { sketchId = m_selectedFeature; shapeId = areas[0]; }
    const Feature* only = m_mode == Mode::Sketch ? currentSketch() : m_mode == Mode::Model ? m_doc.find(m_selectedFeature) : nullptr;
    if (sketchId < 0 && only && only->type == FeatureType::Sketch) {
        // The sketch that is open, or picked (it is right after Finish sketch), with exactly one shape that fits: no need to click it.
        int fits = 0;
        const bool line = type == FeatureType::Rib;
        for (const Shape& sh : only->shapes)
            if (line ? !sh.construction && !shapeClosed(sh) : isProfile(sh)) { fits++; shapeId = sh.id; }
        if (!line) for (const SketchRegion& r : sketchRegions(*only)) { fits++; shapeId = r.shape.id; }
        if (!fits && type == FeatureType::SheetMetal)  // a bent profile
            for (const Shape& sh : only->shapes)
                if (!sh.construction && !shapeClosed(sh) && sh.type == ShapeType::Polyline) { fits++; shapeId = sh.id; }
        if (fits == 1) sketchId = only->id;
        if (!fits && !only->shapes.empty() && (type == FeatureType::Extrude || type == FeatureType::Revolve || type == FeatureType::Loft))
            if (std::string why = openingIn(*only); !why.empty())
                message(why + (type == FeatureType::Extrude ? " Click a line to make a wall along it instead." : ""));
    }
    if (type == FeatureType::Hole) {  // the circle that is picked, or else a place on the part
        const Shape* circle = nullptr;
        if (const Feature* s = m_doc.find(sketchId))
            for (const Shape& sh : s->shapes) if (sh.id == shapeId && sh.type == ShapeType::Circle) circle = &sh;
        if (!circle) { startHole(); return; }
    }
    const int from = only && only->type == FeatureType::Sketch ? only->id : -1;
    enterModel();
    m_newFeatureType = type;
    m_pickSketch = from;
    m_pullBuild = -1;
    m_loftFirstSketch = m_loftFirstShape = -1;
    m_newPipe = false;
    if (type == FeatureType::Loft || type == FeatureType::Sweep) {
        // A loft (or sweep) needs two shapes: a selected one counts as the first.
        if (sketchId >= 0) { m_loftFirstSketch = sketchId; m_loftFirstShape = shapeId; }
        m_mode = Mode::PickProfile;
        return;
    }
    if (sketchId >= 0) {
        createFeature(sketchId, shapeId);
        Feature* f = m_doc.find(m_featureId);
        if (areas.size() > 1 && m_mode == Mode::EditFeature && f && f->sketchId == sketchId && (type == FeatureType::Extrude || type == FeatureType::Revolve)) {
            f->moreShapes.assign(areas.begin() + 1, areas.end());
            rebuild();
        }
        return;
    }
    m_mode = Mode::PickProfile;
}

bool App::copiesAlone(FeatureType t) {
    switch (t) {
    case FeatureType::Sketch: case FeatureType::EdgeFillet: case FeatureType::BodyShell: case FeatureType::Move: case FeatureType::Thread:
    case FeatureType::Combine: case FeatureType::Joint: case FeatureType::Construct: case FeatureType::Remove: case FeatureType::FitGap:
    case FeatureType::DeleteFace: case FeatureType::Draft: case FeatureType::SplitFace: case FeatureType::ReplaceFace: return false;
    default: return true;
    }
}

void App::startCopy(FeatureType type) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_mode == Mode::Sketch) finishSketch();
    const Feature* src = m_doc.find(m_selectedFeature);
    int srcId = 0;  // 0 = the whole part
    if (src && copiesAlone(src->type)) srcId = src->id;
    else if (m_build.empty) {
        message("Make a solid first, then Pattern or Mirror copies it");
        return;
    }
    const ConGeom* g = src ? conGeom(src->id) : nullptr;  // a selected plane or axis is the one to use
    const int use = g && g->type == (type == FeatureType::Mirror ? ConGeom::Plane : ConGeom::Axis) ? src->id : -1;
    enterModel();
    beginChange();
    Feature f;
    f.id       = m_doc.nextId++;
    f.type     = type;
    f.name     = m_doc.newName(type);
    f.conId    = use;
    f.circular = type == FeatureType::Pattern && use >= 0;
    f.sourceId = srcId;
    f.count    = 3;
    f.spacing  = 20.0f;
    f.angle    = 360.0f;
    f.direction = type == FeatureType::Mirror ? 2 : 0;
    const Feature* drawn = srcId ? m_doc.find(src->sketchId) : nullptr;
    if (type == FeatureType::Pattern && !f.circular && drawn && std::fabs(drawn->plane.n.x) > 0.7f) f.direction = 1;  // along the face it is drawn on, not into it
    f.body = workBody();
    if (type == FeatureType::Mirror && srcId && use < 0) f.mirrorAt = 1;  // a hole or a rib: over to the other side of the body
    if (type == FeatureType::Mirror && srcId && use < 0 && src->type == FeatureType::Mirror && src->mirrorAt < 2 && src->conId < 0) {
        // Mirrored once more: the same way would only give the first ones back. The other way along the face, so one hole becomes four.
        const Feature* first = src;
        while (first && first->type == FeatureType::Mirror) first = m_doc.find(first->sourceId);
        const Feature* on = first ? m_doc.find(first->sketchId) : nullptr;
        for (int way : {2, 0, 1}) {
            const Vector3 n = way == 0 ? Vector3{0, 1, 0} : way == 1 ? Vector3{0, 0, 1} : Vector3{1, 0, 0};
            if (way == src->direction || (on && std::fabs(Vector3DotProduct(on->plane.n, n)) > 0.7f)) continue;
            f.direction = way;
            break;
        }
    }
    if (srcId == 0 && type == FeatureType::Pattern) {  // the whole part: far enough apart that the copies stand free
        float lo = 1e30f, hi = -1e30f;
        for (size_t b = 0; b < m_build.bodyIds.size(); b++)
            if (m_build.bodyIds[b] == f.body)
                for (size_t t = m_build.bodyTris[b].first; t < m_build.bodyTris[b].second; t++)
                    for (Vector3 v : {m_build.tris[t].a, m_build.tris[t].b, m_build.tris[t].c}) { lo = std::min(lo, v.x); hi = std::max(hi, v.x); }
        if (hi - lo >= f.spacing) f.spacing = std::ceil((hi - lo) / 5) * 5 + 5;
    }
    addFeature(f);
    if (type == FeatureType::Mirror || type == FeatureType::Pattern) m_edgeBuild = buildModelBefore(m_doc, f.id, buildMemory());  // to click a face of
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    focusMainField(f);
}

// Tells about each step that got a problem, once. Not while a number is being typed: the 9 of 90 can lose what 90 has. And not
// about the step whose dialog is open: that says so itself.
void App::tellLost() {
    const int justAdded = std::exchange(m_justAdded, -1);  // its dialog is about to open: it can't be whole before anything is picked
    m_lostWaits = m_focusField >= 0 && std::any_of(m_build.errors.begin(), m_build.errors.end(), [](const std::string& e) { return !e.empty(); });
    if (m_lostWaits) return;
    const int open = m_mode == Mode::EditFeature ? m_featureId : m_mode == Mode::Sketch ? m_sketchId : -1;
    std::vector<size_t> fresh;
    for (size_t i = 0; i < m_build.errors.size() && i < m_doc.features.size(); i++)
        if (const Feature& f = m_doc.features[i]; !m_build.errors[i].empty() && f.id != open && f.id != justAdded && m_lostSeen.insert(f.id).second) fresh.push_back(i);
    if (fresh.empty()) return;
    const std::string first = m_doc.features[fresh[0]].name + ": " + m_build.errors[fresh[0]];
    if (fresh.size() == 1) { message(first); return; }
    std::string names;
    for (size_t k = 0; k < fresh.size() && k < 3; k++) names += (k ? ", " : "") + m_doc.features[fresh[k]].name;
    if (fresh.size() > 3) names += " and " + std::to_string(fresh.size() - 3) + " more";
    message(names + " have a problem now. " + first);
}

void App::setStandardView(int which, bool fit) {
    Vector3 t = m_build.empty ? Vector3{0, 0, 0} : Vector3Scale(Vector3Add(m_build.boundsMin, m_build.boundsMax), 0.5f);
    float d = m_orbit.distance();
    if (which == 0) m_orbit.setView(t, 35, 30, d);
    if (which == 1) m_orbit.setView(t, 0, 0, d);
    if (which == 2) m_orbit.setView(t, 0, 90, d);
    if (which == 3) m_orbit.setView(t, 90, 0, d);
    if (fit) fitView();
}

void App::createFeature(int sketchId, int shapeId) {
    const Shape* circle = nullptr;
    if (m_newFeatureType == FeatureType::Hole || m_newFeatureType == FeatureType::Thread || m_newFeatureType == FeatureType::Coil) {
        if (const Feature* sk = m_doc.find(sketchId))
            for (const Shape& s : sk->shapes)
                if (s.id == shapeId && s.type == ShapeType::Circle) circle = &s;
        if (!circle) { message(m_newFeatureType == FeatureType::Hole ? "Click a circle: the hole goes where the circle is"
                               : m_newFeatureType == FeatureType::Coil ? "Click a circle: the coil winds around it"
                                                                       : "Click a circle: the thread gets its size and place"); return; }
    }
    if (m_newFeatureType == FeatureType::Rib) {
        bool open = false;
        if (const Feature* sk = m_doc.find(sketchId))
            for (const Shape& s : sk->shapes)
                if (s.id == shapeId) open = !shapeClosed(s);
        if (!open) { message("Click an open line for the rib"); return; }
    }
    if (isSheetFeature(m_newFeatureType) && !sheetPickOk(sketchId, shapeId)) return;
    float holeD = circle ? circle->diameter : 0.0f;
    bool holeFlip = false;
    if (circle && !m_build.empty) {
        holeFlip = drillsForward(m_build, m_doc.find(sketchId)->plane, *circle);
    }
    beginChange();
    Feature f;
    f.id       = m_doc.nextId++;
    f.type     = m_newFeatureType;
    f.name     = m_doc.newName(f.type);
    f.sketchId = sketchId;
    f.shapeId  = shapeId;
    if (f.type == FeatureType::Loft || f.type == FeatureType::Sweep) {
        f.sketchId  = m_loftFirstSketch;
        f.shapeId   = m_loftFirstShape;
        f.sketchId2 = sketchId;
        f.shapeId2  = shapeId;
        if (Feature* s = m_doc.find(m_loftFirstSketch)) s->hidden = true;
        if (m_newPipe) {
            f.sketchId = f.sketchId2 = sketchId;
            f.shapeId = f.shapeId2 = shapeId;
            f.pipeD = 8;
            for (int n = 1;; n++)
                if (f.name = "Pipe" + std::to_string(n); std::none_of(m_doc.features.begin(), m_doc.features.end(), [&](const Feature& o) { return o.name == f.name; })) break;
            if (Feature* s = m_doc.find(sketchId)) s->hidden = true;
            m_newPipe = false;
        }
    }
    f.distance = 10.0f;
    f.angle    = 360.0f;
    if (f.type == FeatureType::Thread) {
        f.holeFlip = holeFlip;
        f.pitch = coarsePitch(holeD, false);
        f.distance = 10.0f;
        // Inside (nut) when the circle sits in solid material seen from above, outside (bolt) when there is a rod
        f.threadInside = false;
    }
    if (f.type == FeatureType::Rib) {
        f.distance = 3;
    }
    if (f.type == FeatureType::Coil) {
        f.coilWire  = std::clamp(std::round(holeD * 0.1f * 2) / 2, 0.5f, 4.0f);
        f.pitch     = f.coilWire * 2.5f;
        f.coilTurns = 5;
    }
    if (f.type == FeatureType::Extrude)
        if (Feature* s = m_doc.find(sketchId); s && isOpenCurve(*s, shapeId)) {  // an open line: a wall along it and what it joins
            f.thin = 2.0f;
            f.moreShapes = linesJoined(*s, shapeId);
            f.moreShapes.erase(f.moreShapes.begin());
        }
    if (f.type == FeatureType::Hole) {
        f.cut        = true;
        f.holeFlip   = holeFlip;
        f.holeD2     = std::round(holeD * 1.8f * 10) / 10;
        f.holeDepth2 = std::round(holeD * 0.6f * 10) / 10;
    }
    // Sketching on a face and pulling inward usually means cutting a pocket; we start with adding.
    if (f.type == FeatureType::Revolve) {
        // Spin around whichever sketch axis the shape doesn't cross.
        Polygon2 outer;
        std::vector<Polygon2> holes;
        if (Feature* s = m_doc.find(sketchId); s && regionFor(*s, shapeId, outer, holes)) {
            float minX = 1e30f, maxX = -1e30f;
            for (Vector2 p : outer) { minX = std::min(minX, p.x); maxX = std::max(maxX, p.x); }
            f.axis = (minX >= -1e-4f || maxX <= 1e-4f) ? 1 : 0;
        }
    }
    if (f.type != FeatureType::Sketch && f.type != FeatureType::Combine) f.body = bodyUnder(f);
    if (isSheetFeature(f.type)) setupSheetFeature(f);
    addFeature(f);
    m_autoOp = f.id;
    openTool(f.id);
    if (Feature* s = m_doc.find(sketchId)) s->hidden = true;
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    focusMainField(f);
}

void App::focusMainField(const Feature& f) {
    if (toolKind(f) != ToolKind::None) { focusTool(); return; }
    // Put the cursor in the main number so the user can just type.
    if (isSheetFeature(f.type)) { focusSheetField(f); return; }
    if (f.type == FeatureType::Move || (f.type == FeatureType::Import && !f.parts.empty())) {
        m_focusField = 1;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%g", f.move.x);
        m_fieldBuf   = buf;
        if (auto it = f.exprs.find("moveX"); it != f.exprs.end()) m_fieldBuf = it->second;
        m_fieldFresh = true;
        m_focusFrame = m_frame;
        return;
    }
    if (f.type == FeatureType::Coil) {
        m_focusField = 1;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%g", f.coilTurns);
        m_fieldBuf   = buf;
        if (auto it = f.exprs.find("coilTurns"); it != f.exprs.end()) m_fieldBuf = it->second;
        m_fieldFresh = true;
        m_focusFrame = m_frame;
        return;
    }
    if (f.type == FeatureType::Scale || f.type == FeatureType::Import) {
        m_focusField = 1;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%g", f.scale);
        m_fieldBuf   = buf;
        if (auto it = f.exprs.find("scale"); it != f.exprs.end()) m_fieldBuf = it->second;
        m_fieldFresh = true;
        m_focusFrame = m_frame;
        return;
    }
    if (f.type == FeatureType::EdgeFillet || f.type == FeatureType::BodyShell) {
        bool shell = f.type == FeatureType::BodyShell;
        m_focusField = 1;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%g", shell ? f.wall : f.edgeSize);
        m_fieldBuf   = buf;
        if (auto it = f.exprs.find(shell ? "wall" : "edgeSize"); it != f.exprs.end()) m_fieldBuf = it->second;
        m_fieldFresh = true;
        m_focusFrame = m_frame;
        return;
    }
    if (f.type == FeatureType::Sweep && f.pipeD > 0) {
        m_focusField = 110;
        m_fieldBuf   = fmt(f.pipeD);
        if (auto it = f.exprs.find("pipeD"); it != f.exprs.end()) m_fieldBuf = it->second;
        m_fieldFresh = true;
        m_focusFrame = m_frame;
        return;
    }
    if (f.type == FeatureType::Mirror || f.type == FeatureType::Loft || f.type == FeatureType::Sweep || f.type == FeatureType::DeleteFace || (f.type == FeatureType::SplitFace && f.splitBy == 2 && f.conId < 0) || (f.type == FeatureType::Extrude && f.extent) || (f.type == FeatureType::Hole && f.holeThrough)) {
        m_focusField = -1;
        return;
    }
    if (f.type == FeatureType::Construct && !(conFilled(f) && (f.conKind == ConKind::OffsetPlane || f.conKind == ConKind::AnglePlane || f.conKind == ConKind::TangentPlane))) {
        m_focusField = -1;
        return;
    }
    if (f.type == FeatureType::Split && f.splitBy == 2) { m_focusField = -1; return; }
    if (f.type == FeatureType::Split || f.type == FeatureType::SplitFace || f.type == FeatureType::Emboss || f.type == FeatureType::ReplaceFace || f.type == FeatureType::Web || f.type == FeatureType::Bounding) {
        if (Feature* s = m_doc.find(f.id)) focusNumber(1, s->distance);
        return;
    }
    if (f.type == FeatureType::FitGap) {
        if (Feature* s = m_doc.find(f.id)) focusNumber(10323, s->clearance);  // (FitRoom in AppPrint.cpp)
        return;
    }
    const bool offset = f.type == FeatureType::Construct && f.conKind == ConKind::OffsetPlane;
    char buf[32];
    float v = (offset || f.type == FeatureType::Extrude || f.type == FeatureType::Hole || f.type == FeatureType::Thread || f.type == FeatureType::Joint || f.type == FeatureType::PressPull || f.type == FeatureType::Thicken || f.type == FeatureType::Rib) ? f.distance : f.type == FeatureType::Pattern ? (float)f.count : f.angle;
    std::snprintf(buf, sizeof(buf), "%g", v);
    m_focusField = 1;
    m_fieldBuf   = buf;
    const char* key = (offset || f.type == FeatureType::Extrude || f.type == FeatureType::Hole || f.type == FeatureType::Thread || f.type == FeatureType::Joint || f.type == FeatureType::PressPull || f.type == FeatureType::Thicken || f.type == FeatureType::Rib) ? "distance" : f.type == FeatureType::Pattern ? "" : "angle";
    if (auto it = f.exprs.find(key); it != f.exprs.end()) m_fieldBuf = it->second;  // show the formula
    m_fieldFresh = true;
    m_focusFrame = m_frame;
}

bool App::editingEdges() const {
    const Feature* f = m_doc.find(m_featureId);
    return m_mode == Mode::EditFeature && f && f->type == FeatureType::EdgeFillet;
}

bool App::editingMirror() const {
    const Feature* f = m_doc.find(m_featureId);
    return m_mode == Mode::EditFeature && f && f->type == FeatureType::Mirror;
}

bool App::editingPattern() const {
    const Feature* f = m_doc.find(m_featureId);
    return m_mode == Mode::EditFeature && f && f->type == FeatureType::Pattern && !f->alongPath;
}

int App::edgeUnderMouse(float reach) const {
    // nearest edge on screen, within a few pixels
    Vector2 mouse = GetMousePosition();
    float best = reach;
    ui::ScreenView screen(m_orbit.camera());
    PickFilter seen = seenOnly();
    std::vector<std::pair<float, int>> near;
    for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
        const auto& [ea, eb] = m_edgeBuild.edges[k];
        if (k < m_edgeBuild.edgeNormals.size() && Vector3DotProduct(m_edgeBuild.edgeNormals[k].first, m_edgeBuild.edgeNormals[k].second) > 0.95f) continue;  // a line that Split face put on a face: no corner
        if (seen) {
            int body = k < m_edgeBuild.edgeBody.size() ? m_edgeBuild.edgeBody[k] : 0;
            if (!seen(body, ea) && !seen(body, eb)) continue;
        }
        Vector2 a = screen(ea), b = screen(eb);
        Vector2 ab = Vector2Subtract(b, a);
        float t = Clamp(Vector2DotProduct(Vector2Subtract(mouse, a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-6f), 0, 1);
        float d = Vector2Distance(mouse, Vector2Add(a, Vector2Scale(ab, t)));
        if (d >= best) continue;
        // At a corner all of its edges are about as near. The mouse has room on a long one elsewhere, so there a short one wins.
        const float length = Vector2Length(ab), toEnd = std::min(t, 1 - t) * length;
        const float held = length > 30 && toEnd < 10 ? 2.5f * (1 - toEnd / 10) : 0;
        near.push_back({d + held, (int)k});
    }
    std::sort(near.begin(), near.end());
    for (const auto& [d, k] : near)  // the nearest one that isn't behind the part
        if (edgeInSight(m_edgeBuild, k, mouse)) return k;
    return -1;
}

bool App::editingFaces() const {
    const Feature* f = m_doc.find(m_featureId);
    return m_mode == Mode::EditFeature && f && f->type == FeatureType::BodyShell;
}

bool App::editingLayFlat() const {
    const Feature* f = m_doc.find(m_featureId);
    return m_mode == Mode::EditFeature && f && f->type == FeatureType::LayFlat;
}

bool App::editingJoint() const {
    const Feature* f = m_doc.find(m_featureId);
    return m_mode == Mode::EditFeature && f && f->type == FeatureType::Joint;
}

bool App::pickingHinge() const {
    const Feature* f = m_doc.find(m_featureId);
    return editingJoint() && f->motion == 3 && f->edges.size() >= 2;
}

bool App::sameFace(const EdgeRef& f, Vector3 p, Vector3 n) const {
    return Vector3DotProduct(f.n1, n) > 0.999f && std::fabs(Vector3DotProduct(Vector3Subtract(p, f.a), f.n1)) < 1e-3f;
}

void App::startMove(const std::vector<int>& copyOf) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.empty) { message("Make a solid first, then move it"); return; }
    // what is selected, with what it is joined to; nothing selected: the body worked on last
    std::vector<int> bodies;
    for (int b : m_selBodies)
        for (int k : joinedBodies(m_doc, m_build, b))
            if (std::find(bodies.begin(), bodies.end(), k) == bodies.end()) bodies.push_back(k);
    if (bodies.empty() && copyOf.empty() && !m_doc.components.empty()) { message("Click the part to move first, then press M. Or just drag it."); return; }
    if (!copyOf.empty()) bodies = copyOf;
    else if (std::string lock = lockedPart(bodies); !lock.empty()) { message(lock + " is locked in place. Right-click it to unlock it."); return; }
    enterModel();
    beginChange();
    Feature f;
    f.id    = m_doc.nextId++;
    f.type  = FeatureType::Move;
    f.name  = m_doc.newName(f.type);
    f.angle = 0;
    if (f.type != FeatureType::Sketch && f.type != FeatureType::Combine) f.body = bodies.empty() ? currentBody() : bodies[0];
    if (bodies.size() > 1) f.moveBodies = bodies;
    f.pivotKind = 1;  // turns around its own middle
    if (!copyOf.empty()) {  // beside the originals, where it can be seen
        float lo = 1e30f, hi = -1e30f;
        for (size_t b = 0; b < m_build.bodyIds.size(); b++)
            if (std::find(bodies.begin(), bodies.end(), m_build.bodyIds[b]) != bodies.end())
                for (size_t t = m_build.bodyTris[b].first; t < m_build.bodyTris[b].second; t++)
                    for (Vector3 v : {m_build.tris[t].a, m_build.tris[t].b, m_build.tris[t].c}) { lo = std::min(lo, v.x); hi = std::max(hi, v.x); }
        if (lo < hi) f.move.x = std::ceil(hi - lo) + 10;
        int next = maxBody(-1);
        for (size_t k = 0; k < bodies.size(); k++) f.copyBodies.push_back(++next);
        if (bodies.size() == 1) { f.copyBody = f.copyBodies[0]; f.copyBodies.clear(); }
    }
    addFeature(f);
    openTool(f.id);
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    focusMainField(f);
}

// The body new features go into: the one the last feature worked on.
int App::currentBody() const {
    int last = 0;
    std::set<int> removed;
    for (auto it = m_doc.features.rbegin(); it != m_doc.features.rend(); ++it) {
        if (it->type == FeatureType::Sketch || it->type == FeatureType::Construct) continue;
        if (it->type == FeatureType::Remove) {
            if (!it->suppressed) removed.insert(it->moveBodies.begin(), it->moveBodies.end());
            continue;
        }
        const int body = std::max(1, it->body);
        if (removed.count(body)) continue;
        if (!m_hiddenBodies.count(body)) return body;  // not one that nobody can see
        if (!last) last = body;
    }
    return std::max(1, last);
}

// The body a feature made from a sketch works on: one that has a face under the drawing, the last one used when several have.
int App::bodyUnder(const Feature& f) const {
    const int last = currentBody();
    const Feature* sk = m_doc.find(f.sketchId);
    Polygon2 outer;
    std::vector<Polygon2> holes;
    if (!sk || m_build.bodyIds.size() < 2 || !regionFor(*sk, f.shapeId, outer, holes)) return last;
    const std::vector<Vector2> fill = fillTriangles(outer, holes);
    int found = 0;
    for (size_t t = 0; t < m_build.tris.size(); t++) {
        const Triangle3& q = m_build.tris[t];
        if (std::fabs(Vector3DotProduct(q.normal, sk->plane.n)) < 0.999f || std::fabs(Vector3DotProduct(Vector3Subtract(q.a, sk->plane.origin), sk->plane.n)) > 0.01f) continue;
        const int body = bodyOfTri(m_build, (int)t);
        if (body == found || m_hiddenBodies.count(body)) continue;
        const Vector2 a = sk->plane.to2D(q.a), b = sk->plane.to2D(q.b), c = sk->plane.to2D(q.c);
        for (size_t k = 0; k + 2 < fill.size(); k += 3)
            if (CheckCollisionPointTriangle(Vector2Scale(Vector2Add(fill[k], Vector2Add(fill[k + 1], fill[k + 2])), 1 / 3.0f), a, b, c)) {
                if (body == last) return last;
                found = body;
                break;
            }
    }
    return found ? found : last;
}

// The highest body number used by any feature except `exceptId`.
int App::maxBody(int exceptId) const {
    return m_doc.maxBody(exceptId);
}

std::vector<EdgeRef> App::faceEdges(int tri) const {
    std::vector<EdgeRef> out;
    if (tri < 0 || tri >= (int)m_edgeBuild.tris.size()) return out;
    const Triangle3& t = m_edgeBuild.tris[tri];
    int body = bodyOfTri(m_edgeBuild, tri);
    for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
        if (k < m_edgeBuild.edgeBody.size() && m_edgeBuild.edgeBody[k] != body) continue;
        auto [n1, n2] = m_edgeBuild.edgeNormals[k];
        if (Vector3Length(n1) < 0.5f) continue;
        if (Vector3DotProduct(n1, t.normal) < 0.999f && Vector3DotProduct(n2, t.normal) < 0.999f) continue;
        auto [a, b] = m_edgeBuild.edges[k];
        if (std::fabs(Vector3DotProduct(Vector3Subtract(a, t.a), t.normal)) > 1e-3f || std::fabs(Vector3DotProduct(Vector3Subtract(b, t.a), t.normal)) > 1e-3f) continue;
        out.push_back({a, b, n1, n2, !m_edgeBuild.edgeConvex[k]});
    }
    return out;
}

void App::startCombine() {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.bodyIds.size() < 2) { message("Combine needs two bodies. Extrude with Operation set to New body first"); return; }
    enterModel();
    beginChange();
    Feature f;
    f.id        = m_doc.nextId++;
    f.type      = FeatureType::Combine;
    f.name      = m_doc.newName(f.type);
    std::vector<int> two(m_selBodies.begin(), m_selBodies.end());  // the two that are selected
    if (two.size() != 2) two = {m_build.bodyIds.front(), m_build.bodyIds.back()};
    f.body      = two[0];
    f.sourceId  = two[1];
    f.combineOp = 0;
    addFeature(f);
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
}

// Lay flat: click a face, and the body turns so that face lies on the bed.
void App::startLayFlat() {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.empty) { message("Make a solid first"); return; }
    enterModel();
    beginChange();
    Feature f;
    f.id    = m_doc.nextId++;
    f.type  = FeatureType::LayFlat;
    f.name  = m_doc.newName(f.type);
    f.body  = workBody();
    f.angle = 0;
    addFeature(f);
    m_edgeBuild = buildModelBefore(m_doc, f.id, buildMemory());
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    m_focusField      = -1;
}

void App::bestWayUp(int which) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.empty) { message("Make a solid first"); return; }
    const int body = which ? which : workBody();
    double now = 0, best = 0;
    Vector3 down = bestWayDown(m_build, body, m_overhangAngle, now, best);
    if (down.y < -0.999f) {
        message("It is already the best way up (" + std::to_string((int)std::lround(now)) + " mm\xC2\xB2 needs support)");
        return;
    }
    enterModel();
    beginChange();
    Feature f;
    f.id    = m_doc.nextId++;
    f.type  = FeatureType::LayFlat;
    f.name  = "Best way up";
    f.body  = body;
    f.angle = 0;
    f.edges = {{{0, 0, 0}, {0, 0, 0}, down, {0, 0, 0}, false}};
    addFeature(f);
    rebuild();
    m_selectedFeature = f.id;
    message("Turned for printing: support " + std::to_string((int)std::lround(now)) + " -> " + std::to_string((int)std::lround(best)) +
            " mm\xC2\xB2. Undo or delete \"Best way up\" to turn it back.");
}

// Split a body in two with a plane, or scale it. Works on the current body.
void App::startSplitScale(FeatureType type) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.empty) { message(type == FeatureType::Split ? "Make a solid first, then split it" : "Make a solid first, then scale it"); return; }
    const ConGeom* g = conGeom(m_selectedFeature);  // a selected plane is where to split
    const int along = type == FeatureType::Split && g && g->type == ConGeom::Plane ? m_selectedFeature : -1;
    const Drawn drawn = type == FeatureType::Split && along < 0 ? takeDrawing(type) : Drawn{};
    m_drawPick = false;
    m_drawHid  = -1;
    enterModel();
    beginChange();
    Feature f;
    f.id   = m_doc.nextId++;
    f.type = type;
    f.name = m_doc.newName(f.type);
    f.body = workBody();
    f.conId = along;
    if (type == FeatureType::Split) {
        f.moveAxis = 1;
        f.sourceId = maxBody(-1) + 1;
        f.combineOp = 0;
        // start halfway up the body
        for (size_t b = 0; b < m_build.bodyIds.size(); b++) {
            if (m_build.bodyIds[b] != f.body) continue;
            float lo = 1e30f, hi = -1e30f;
            for (size_t t = m_build.bodyTris[b].first; t < m_build.bodyTris[b].second; t++)
                for (Vector3 v : {m_build.tris[t].a, m_build.tris[t].b, m_build.tris[t].c}) { lo = std::min(lo, v.y); hi = std::max(hi, v.y); }
            f.distance = std::round((lo + hi) / 2 * 100) / 100;
        }
        if (along >= 0) f.distance = 0;
        if (drawn.sketch >= 0) { f.splitBy = 2; f.distance = 0; }
    } else {
        f.scale = 1;
    }
    addFeature(f);
    if (drawn.sketch >= 0) useDrawing(*m_doc.find(f.id), drawn.sketch, drawn.shapes);
    if (type == FeatureType::Split) m_edgeBuild = buildModelBefore(m_doc, f.id, buildMemory());
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    focusMainField(f);
}

static std::string endingOf(const std::string& path) {
    size_t dot = path.find_last_of("./\\");
    return dot == std::string::npos || path[dot] != '.' ? "" : lib::lower(path.substr(dot));
}

bool App::canImport(const std::string& path) {
    const std::string e = endingOf(path);
    for (const char* known : {".stl", ".obj", ".3mf", ".step", ".stp", ".svg", ".dxf", ".pcad"}) if (e == known) return true;
    return false;
}

// The Import button (Ctrl+I), and files dropped on the open design: the kind of file decides what happens to it.
void App::importFile(const std::string& given) {
    std::string path = given.empty() ? openFileDialog("All files it can import", "stl;*.3mf;*.obj;*.step;*.stp;*.svg;*.dxf;*.pcad") : given;
    if (path.empty()) return;
    if (!canImport(path)) { message("Can't import " + lib::fileName(path) + ". It can be STL, 3MF, OBJ, STEP, SVG, DXF or a design (.pcad)"); return; }
    const std::string e = endingOf(path);
    if (e == ".pcad") { insertComponent(path); return; }
    if (e != ".svg" && e != ".dxf") { startImport(path); return; }  // (hands STEP files on)
    if (m_mode == Mode::Sketch) { importSvg(path); return; }
    // A drawing needs a sketch to lie in. Look at the file first, so a bad one doesn't leave an empty sketch behind.
    std::string data, error;
    if (!lib::readFile(path, data)) { message("Could not open " + path); return; }
    std::vector<Shape> shapes;
    std::vector<SvgLoop> loops;
    if (!(e == ".dxf" ? readDxf(data, shapes, error) : readSvg(data, loops, error))) { message(error); return; }
    startSketch();
    if (m_mode == Mode::Sketch) importSvg(path);  // a construction plane was selected: the sketch is there already
    else m_sketchImport = path;                   // the click on a plane or face makes it
}

void App::startLithophane(const std::string& given) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    std::string path = given.empty() ? openFileDialog("Picture", "png;*.jpg;*.jpeg;*.bmp") : given;
    if (path.empty()) return;
    std::ifstream in(path, std::ios::binary);
    if (!in) { message("Could not open " + path); return; }
    std::stringstream ss;
    ss << in.rdbuf();
    std::string bytes = ss.str();
    if (bytes.size() > 8 * 1024 * 1024) { message("That picture is too big (over 8 MB): make it smaller first"); return; }
    size_t dot = path.find_last_of('.');
    std::string ext = dot == std::string::npos ? ".png" : path.substr(dot);
    for (char& ch : ext) ch = (char)std::tolower((unsigned char)ch);
    ImportedMesh test;
    std::string err;
    if (!lithophaneMesh(bytes, ext, 100, 0.8f, 3, false, test, err)) { message("Could not read that picture (PNG, JPG or BMP)"); return; }
    enterModel();
    beginChange();
    Feature f;
    f.id          = m_doc.nextId++;
    f.type        = FeatureType::Import;
    f.name        = "Lithophane" + std::to_string(f.id);
    f.meshFile    = path.substr(path.find_last_of("/\\") + 1);
    f.canvasData  = toBase64(bytes);
    f.canvasExt   = ext;
    f.canvasWidth = 100;
    f.thin        = 0.8f;
    f.distance    = 3.0f;
    f.body        = m_build.empty ? 1 : maxBody(-1) + 1;
    addFeature(f);
    rebuild();
    fitView();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    message("Lithophane made from " + f.meshFile + ": set its width and thickness in the panel");
}

void App::startBodyShell() {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.empty) { message("Make a solid first, then hollow it out"); return; }
    const std::vector<PartPick> given = takePicks(false, true);  // the open sides
    enterModel();
    beginChange();
    Feature f;
    f.id   = m_doc.nextId++;
    f.type = FeatureType::BodyShell;
    f.name = m_doc.newName(f.type);
    f.wall = 2;
    f.body = given.empty() ? workBody() : given[0].body;
    for (const PartPick& p : given)
        if (p.flat) f.edges.push_back(faceRef(p));
    addFeature(f);
    m_edgeBuild = buildModelBefore(m_doc, f.id, buildMemory());
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    focusMainField(f);
}

void App::startEdgeFillet(bool chamfer) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.empty) { message("Make a solid first, then round its edges"); return; }
    const std::vector<PartPick> given = takePicks(true, true);  // edges, or all edges of a face
    enterModel();
    beginChange();
    Feature f;
    f.id          = m_doc.nextId++;
    f.type        = FeatureType::EdgeFillet;
    f.name        = m_doc.newName(f.type);
    f.edgeChamfer = chamfer;
    f.edgeSize    = 2;
    if (chamfer) {
        int n = 1;
        for (const Feature& o : m_doc.features)
            if (o.type == FeatureType::EdgeFillet && o.edgeChamfer) n++;
        f.name = "Chamfer" + std::to_string(n);
    }
    f.body = given.empty() ? workBody() : given[0].body;
    for (const PartPick& p : given) {
        std::vector<EdgeRef> of = p.edges.empty() ? faceEdges(p.tri) : p.edges;
        for (const EdgeRef& e : of)
            if (std::none_of(f.edges.begin(), f.edges.end(), [&](const EdgeRef& o) { return Vector3Distance(o.a, e.a) + Vector3Distance(o.b, e.b) < 1e-3f || Vector3Distance(o.a, e.b) + Vector3Distance(o.b, e.a) < 1e-3f; })) f.edges.push_back(e);
    }
    addFeature(f);
    m_edgeBuild = buildModelBefore(m_doc, f.id, buildMemory());
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    focusMainField(f);
}

EdgeRef App::edgeChain(int seg) const {
    // Grow the picked segment along straight, matching neighbours (a box edge may be split in pieces).
    const auto& E = m_edgeBuild.edges;
    const auto& N = m_edgeBuild.edgeNormals;
    Vector3 a = E[seg].first, b = E[seg].second;
    Vector3 dir = Vector3Normalize(Vector3Subtract(b, a));
    Vector3 n1 = N[seg].first, n2 = N[seg].second;
    auto sameFaces = [&](size_t k) {
        Vector3 m1 = N[k].first, m2 = N[k].second;
        return (Vector3DotProduct(m1, n1) > 0.999f && Vector3DotProduct(m2, n2) > 0.999f) ||
               (Vector3DotProduct(m1, n2) > 0.999f && Vector3DotProduct(m2, n1) > 0.999f);
    };
    bool grew = true;
    std::vector<bool> used(E.size(), false);
    used[seg] = true;
    while (grew) {
        grew = false;
        for (size_t k = 0; k < E.size(); k++) {
            if (used[k] || !sameFaces(k)) continue;
            Vector3 p = E[k].first, q = E[k].second;
            Vector3 dk = Vector3Normalize(Vector3Subtract(q, p));
            if (std::fabs(Vector3DotProduct(dk, dir)) < 0.9999f) continue;
            auto near = [](Vector3 u, Vector3 v) { return Vector3Distance(u, v) < 1e-3f; };
            if (near(p, b)) { b = q; } else if (near(q, b)) { b = p; }
            else if (near(p, a)) { a = q; } else if (near(q, a)) { a = p; }
            else continue;
            used[k] = true;
            grew = true;
        }
    }
    return {a, b, n1, n2, !m_edgeBuild.edgeConvex[seg]};
}

std::vector<EdgeRef> App::edgePick(int seg) const {
    // Walk from the picked segment along neighbours that carry on smoothly (turning less than about
    // 35 degrees, between faces that turn gently too): the round top edge of a cylinder, or the
    // outline of a rounded rectangle. A plain straight edge stays one piece.
    const auto& E = m_edgeBuild.edges;
    const auto& N = m_edgeBuild.edgeNormals;
    const float turn = 0.82f;  // cos 35 degrees
    auto near = [](Vector3 u, Vector3 v) { return Vector3Distance(u, v) < 1e-3f; };
    auto facesAlike = [&](size_t i, size_t k) {
        Vector3 a1 = N[i].first, a2 = N[i].second, b1 = N[k].first, b2 = N[k].second;
        auto pairOk = [&](Vector3 p1, Vector3 p2, Vector3 q1, Vector3 q2) {
            float d1 = Vector3DotProduct(p1, q1), d2 = Vector3DotProduct(p2, q2);
            return (d1 > 0.999f && d2 > turn) || (d2 > 0.999f && d1 > turn) || (d1 > turn && d2 > turn);
        };
        return pairOk(a1, a2, b1, b2) || pairOk(a1, a2, b2, b1);
    };
    std::vector<int> chain = {seg};
    std::vector<bool> used(E.size(), false);
    used[seg] = true;
    bool curved = false;
    for (int side = 0; side < 2; side++) {
        int cur = seg;
        Vector3 end = side == 0 ? E[seg].second : E[seg].first;
        Vector3 dir = Vector3Normalize(side == 0 ? Vector3Subtract(E[seg].second, E[seg].first) : Vector3Subtract(E[seg].first, E[seg].second));
        while (true) {
            int next = -1;
            Vector3 nextEnd{}, nextDir{};
            for (size_t k = 0; k < E.size(); k++) {
                if (used[k] || Vector3Length(N[k].first) < 0.5f) continue;
                Vector3 p = E[k].first, q = E[k].second;
                if (near(q, end)) std::swap(p, q);
                else if (!near(p, end)) continue;
                Vector3 d = Vector3Normalize(Vector3Subtract(q, p));
                if (Vector3DotProduct(d, dir) < turn || !facesAlike((size_t)cur, k)) continue;
                if (!m_edgeChain) {  // one line or one arc: the pieces of an arc are all about as long
                    const float was = Vector3Distance(E[cur].first, E[cur].second), now = Vector3Distance(p, q);
                    if (now > 2 * was || was > 2 * now) continue;
                }
                next = (int)k; nextEnd = q; nextDir = d;
                break;
            }
            if (next < 0) break;
            if (Vector3DotProduct(nextDir, dir) < 0.9999f) curved = true;
            used[next] = true;
            if (side == 0) chain.push_back(next); else chain.insert(chain.begin(), next);
            cur = next; end = nextEnd; dir = nextDir;
        }
    }
    if (!curved) return {edgeChain(seg)};
    std::vector<EdgeRef> out;
    for (int k : chain) out.push_back({E[k].first, E[k].second, N[k].first, N[k].second, !m_edgeBuild.edgeConvex[k]});
    return out;
}

void App::editFeature(int id) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    Feature* f = m_doc.find(id);
    if (!f) return;
    if (int idx = m_doc.indexOf(id); m_rollback >= 0 && idx >= m_rollback) {  // rolled back past it: roll forward to it
        m_rollback = idx + 1 >= (int)m_doc.features.size() ? -1 : idx + 1;
        rebuild();
    }
    if (f->type == FeatureType::Sketch) { openSketch(id); return; }
    if (f->type == FeatureType::Remove) {  // nothing to set
        if (m_mode == Mode::Sketch) finishSketch();
        if (m_mode != Mode::Model) enterModel();
        m_selectedFeature = id;
        message(f->name + " takes " + bodyNames(f->moveBodies) + " away. Delete this step to get it back.");
        return;
    }
    if (f->type == FeatureType::EdgeFillet || f->type == FeatureType::BodyShell || f->type == FeatureType::Joint || f->type == FeatureType::LayFlat || f->type == FeatureType::Mirror || f->type == FeatureType::Pattern || isFaceFeature(f->type) || f->type == FeatureType::Split || f->convert || f->type == FeatureType::Bounding ||
        (f->type == FeatureType::Extrude && f->extent == 2)) m_edgeBuild = buildModelBefore(m_doc, id, buildMemory());
    m_pickedOf = m_roundOf = m_chainBuild = nullptr;
    m_pickOneFace = f->type == FeatureType::Extrude && f->extent == 2 && f->edges.empty();
    m_faceChain   = f->type == FeatureType::Draft || f->type == FeatureType::Thicken;
    m_drawPick    = false;
    m_drawHid     = -1;
    if (f->type == FeatureType::Construct) openConstruct(id);
    enterModel();
    openTool(id);
    if (f->type == FeatureType::Joint && m_builtUpTo < 0) followFromNow(m_doc, m_build);
    beginEdit(false);
    m_featureId       = id;
    m_openedBroken    = !stepError(id).empty();
    m_selectedFeature = id;
    m_fieldUndoTaken  = true;
    if (auto now = m_build.foundEdges.find(id); now != m_build.foundEdges.end()) {
        // the picks start from where the edges are now, so clicking one takes it out; lost ones stay on the list
        std::vector<EdgeRef> list = now->second;
        if (auto gone = m_build.lostEdges.find(id); gone != m_build.lostEdges.end()) list.insert(list.end(), gone->second.begin(), gone->second.end());
        m_doc.find(id)->edges = list;
        rebuild();
    }
    if (m_builtUpTo != buildLimit()) rebuild();  // show the part as it was at this feature
    focusMainField(*m_doc.find(id));
}

void App::finishFeature(bool keep) {
    if (keep && m_featureIsNew) keepNewBodies();
    m_loftAdding = m_drawPick = false;
    if (m_motionOnly >= 0) { m_motionPlaying = false; m_motionOnly = -1; m_jointValues.clear(); }  // the joint dialog's Play ends with the dialog
    bool known = m_mode == Mode::EditFeature && m_editBase >= 0 && m_editBase < (int)m_undo.size();
    bool unchanged = keep && known && !m_featureIsNew && sameDocument(m_doc, m_undo[m_editBase]);
    // Nothing was picked for a new plane, axis or hole: there is none to keep. Whoever closes the dialog may still use the feature list
    // as it is, so it goes at the start of the next frame.
    const Feature* open = m_doc.find(m_featureId);
    const bool nothing = keep && known && m_featureIsNew && open && (editingConstruct() ? !conFilled(*open) : open->type == FeatureType::Hole && open->sketchId < 0);
    if (nothing) m_conEmpty.insert(m_featureId);
    if (known && (!keep || unchanged || nothing)) {  // as if the dialog was never opened
        if (!keep) showVersion(m_undo[m_editBase]);
        m_undo.resize(m_editBase);
        m_redo  = std::move(m_editRedo);
        m_dirty = m_editDirty;
        if (!keep) rebuild();
    } else if (keep) {
        m_dirty = true;
    }
    m_editRedo.clear();
    m_editBase = -1;
    updateTitle();
    int id = m_featureId;
    bool wasShell = editingFaces();
    const bool first = keep && !nothing && m_featureIsNew && !m_build.empty &&
                       std::count_if(m_doc.features.begin(), m_doc.features.end(), [](const Feature& f) { return f.type != FeatureType::Sketch && f.type != FeatureType::Construct; }) == 1;
    enterModel();
    if (first && !allInView()) fitView();  // the first solid is taller than the view was made for
    m_selectedFeature = m_doc.find(id) ? id : -1;
    if (keep && wasShell && m_closing == m_frame) rebuildSoon();
    else if (keep && wasShell) rebuild();  // the shell was a rough preview while editing; build it properly
}

void App::duplicateFeature(int id) {
    int idx = m_doc.indexOf(id);
    if (idx < 0 || m_doc.features[idx].type == FeatureType::Remove) return;  // (gone is gone, twice is no more)
    if (const Component* c = m_doc.component(id); c && c->inserted) { insertAgain(id); return; }  // (a copy needs bodies of its own)
    beginChange();
    Feature f = m_doc.features[idx];
    std::vector<Feature> add;
    // a feature drawn from a sketch gets its own copy of the sketch, so the two can be changed apart
    int skIdx = f.type != FeatureType::Sketch && f.sketchId >= 0 ? m_doc.indexOf(f.sketchId) : -1;
    if (skIdx >= 0 && m_doc.features[skIdx].type == FeatureType::Sketch) {
        Feature sk = m_doc.features[skIdx];
        sk.id = m_doc.nextId++;
        sk.name += " copy";
        sk.hidden = true;
        f.sketchId = sk.id;
        add.push_back(sk);
    }
    f.id = m_doc.nextId++;
    f.name += " copy";
    if (f.type == FeatureType::Move) ownCopies(m_doc, f);
    add.push_back(f);
    m_doc.features.insert(m_doc.features.begin() + idx + 1, add.begin(), add.end());
    if (m_rollback > idx) m_rollback += (int)add.size();
    m_dirty = true;
    rebuild();
    updateTitle();
    m_selectedFeature = f.id;
    message(std::string("Copied ") + m_doc.features[idx].name + ". Double-click the copy to change it (a Move after it shifts it)");
}

void App::deleteFeature(int id) { deleteSteps({id}); }

void App::deleteSteps(const std::vector<int>& ids) {
    if (ids.empty() || m_doc.indexOf(ids[0]) < 0) return;
    const std::set<int> failed = failedSteps();
    const std::string name = ids.size() == 1 ? m_doc.find(ids[0])->name : std::to_string(ids.size()) + " steps";
    beginChange();
    Document next = m_doc;
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) {  // (the last first: what is made from the others)
        if (next.indexOf(*it) < 0) continue;  // it went along with another one
        if (const Component* c = next.component(*it); c && c->inserted) deleteComponent(next, *it);  // with its joints, names and colours
        else deleteStep(next, *it);
    }
    showVersion(std::move(next));
    m_selectedFeature = -1;
    enterModel();
    rebuild();
    tellDeleted(m_undo.back(), failed, name, std::set<int>(ids.begin(), ids.end()));
}

// Delete on bodies: a step in the timeline that takes them away. What they were made from stays, so other bodies
// that were cut or copied from them don't change, and deleting the step brings them back.
void App::removeBodies() {
    std::vector<int> bodies;
    for (int b : m_selBodies)
        if (std::find(m_build.bodyIds.begin(), m_build.bodyIds.end(), b) != m_build.bodyIds.end()) bodies.push_back(b);
    if (bodies.empty()) return;
    beginChange();
    Feature f;
    f.id = m_doc.nextId++;
    f.type = FeatureType::Remove;
    f.name = m_doc.newName(f.type);
    f.body = bodies[0];
    f.moveBodies = bodies;
    addFeature(f);
    m_selBodies.clear();
    m_bodyPanel = false;
    m_dirty = true;
    enterModel();
    rebuild();
    updateTitle();
    message("Deleted " + bodyNames(bodies) + ". Ctrl+Z brings " + (bodies.size() > 1 ? "them" : "it") + " back, or delete " + f.name + " in the timeline.");
}

std::string App::bodyNames(const std::vector<int>& bodies) const {
    return bodies.size() == 1 ? m_doc.bodyName(bodies[0]) : std::to_string(bodies.size()) + " bodies";
}

void App::deleteSelected() {
    if (m_selectedFeature >= 0) deleteSteps(pickedSteps());
    else if (const Component* c = m_doc.component(selectedComponent()); !m_picks.empty() && !(c && c->inserted)) deletePicked();
    else if (selectedComponent() >= 0) removeComponent(selectedComponent());
    else if (!m_selBodies.empty()) removeBodies();
    else message("Nothing is selected. Click a face, double-click a body or click a step in the timeline, then press Del.");
}

// ---------------------------------------------------------------------------
// Sketching
// ---------------------------------------------------------------------------
float App::pendingBulge(Vector2 p) const {
    if (m_tool != SketchTool::Arc || m_linePts.empty()) return 0.0f;
    if (m_arcPending) return threePointBulge(m_linePts.back(), m_arcEnd, p);
    size_t n = m_linePts.size();
    if (n < 2) return 0.0f;
    Vector2 t = arcEndTangent(m_linePts[n - 2], m_linePts[n - 1], m_lineBulges[n - 2]);
    return tangentBulge(t, m_linePts[n - 1], p);
}

Polygon2 App::chainPreview(Vector2 p) const {
    if (m_tool == SketchTool::Spline) {
        Polygon2 pts = m_linePts;
        pts.push_back(p);
        return splinePoints(pts, false);
    }
    Polygon2 pts = m_linePts;
    std::vector<float> b = m_lineBulges;
    if (m_tool == SketchTool::Arc && m_linePts.size() == 1 && !m_arcPending) {
        pts.push_back(p);  // first arc point not picked yet: just a straight hint
        b.push_back(0.0f);
    } else {
        b.push_back(pendingBulge(p));
        pts.push_back(m_arcPending ? m_arcEnd : p);
    }
    return expandBulges(pts, b, false);
}

Vector2 App::sketchPoint() {
    Vector2 p = m_mouse2D;
    if (m_tool == SketchTool::Line && !m_linePts.empty()) {
        Vector2 last = m_linePts.back();
        Vector2 d = Vector2Subtract(p, last);
        bool hasAngle;
        float angle = typed(1, hasAngle);
        float side = d.y < 0 ? -1.0f : 1.0f;  // a typed angle is measured from flat, up or down as the mouse is
        bool has;
        float len = typed(0, has);
        if (hasAngle) {
            float r = angle * DEG2RAD, l = has ? len : Vector2Length(d);
            Vector2 way = {std::cos(r), side * std::sin(r)};
            if (std::fabs(way.x) < 1e-5f) way.x = 0;  // 90 is exactly upright, 0 and 180 exactly flat
            if (std::fabs(way.y) < 1e-5f) way.y = 0;
            p = Vector2Add(last, Vector2Scale(way, l));
        } else if (has && Vector2Length(d) > 1e-4f) p = Vector2Add(last, Vector2Scale(Vector2Normalize(d), len));
    }
    return p;
}

void App::sketchCancel() {
    if (m_mode == Mode::Sketch && (m_tool == SketchTool::Line || m_tool == SketchTool::Arc || m_tool == SketchTool::Spline) && m_linePts.size() >= 2) {
        if (Feature* sk = currentSketch()) {
            (void)sk;
            Shape s;
            s.pts = m_linePts;
            s.spline = m_tool == SketchTool::Spline;
            s.bulges = m_lineBulges;
            addDrawn(s);
        }
    }
    clearAids();
    m_linePts.clear();
    m_lineBulges.clear();
    m_arcPending = false;
    m_started = false;
    m_c3Pts.clear();
    m_fields[0].clear();
    m_fields[1].clear();
    m_activeField = 0;
    m_tanLines.clear();
    m_tanAt.clear();
    m_mvFrom = m_trimHold = false;
    m_filletFirst = -1;
}

void App::sketchClick() {
    bool idle = m_tool == SketchTool::Select || (m_tool == SketchTool::Rule && m_rulePicks.empty());
    if (idle && ruleMarkClick()) return;  // a rule's mark or a dimension number: select it
    m_selRule = -1;
    if (m_tool == SketchTool::Select) {
        Feature* sk = currentSketch();
        SketchPart part = sk ? pickSketchPart(*sk) : SketchPart{};
        m_focusField = -1;
        bool again = GetTime() - m_partClickTime < 0.4 && Vector2Distance(GetMousePosition(), m_partClickAt) < 5;
        m_partClickTime = again ? -1 : GetTime();
        m_partClickAt = GetMousePosition();
        bool add = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
        if (part.shape < 0) {
            // empty space: drag a box over several shapes
            if (!add) clearPicked();
            m_boxPending = true;
            m_boxStart = GetMousePosition();
            return;
        }
        if (again && !add) {  // double click: everything joined to it, as one group
            clearPicked();
            m_pickLater = false;
            m_selectedShape = part.shape;
            for (int id : connectedShapes(*sk, part.shape)) m_selShapes.insert(id);
            message(m_selShapes.size() > 1 ? "The whole chain is selected: drag it to move all of it" : "The whole shape is selected: drag it to move it");
        } else {
            pickPart(part, add);
        }
        if (m_sketchWait != SketchWait::None) { shapeArrived(); return; }
        if (!pickedShapes().count(part.shape)) return;  // taken out of the group
        beginSketchDrag(*sk, part);  // (undo is recorded once it actually moves)
        return;
    }
    sketchCommit(false);
}

void App::startSketchPattern() {
    const std::vector<CopyOf> which = pickedToCopy();
    if (which.empty()) { waitForShape(SketchWait::Pattern); return; }
    setSketchTool(SketchTool::Pattern);
    m_spWhat = which;
    m_spCentre = {0, 0};
}

std::vector<Shape> App::sketchPatternCopies(std::string& error, std::vector<int>* from) const {
    error.clear();
    const Feature* sk = m_doc.find(m_sketchId);
    int count = std::clamp((int)std::lround(m_spCount), 2, 100);
    std::vector<Shape> out;
    bool found = false;
    for (int k = 1; sk && k < count; k++)
        for (const Shape& src : copiesOf(*sk, m_spWhat)) {
            found = true;
            if (from) from->push_back(src.id);
            if (m_spCircular) {
                bool full = std::fabs(std::fabs(m_spAngle) - 360) < 1e-3f;
                float step = full ? m_spAngle / count : m_spAngle / (count - 1);
                Shape c = rotateShape(src, m_spCentre, step * k, error);
                if (!error.empty()) return {};
                out.push_back(c);
            } else {
                Shape c = src;
                translateShape(c, {m_spDx * k, m_spDy * k});
                out.push_back(c);
            }
        }
    if (!found) error = "The shape is gone";
    return out;
}

void App::applySketchPattern() {
    Feature* sk = currentSketch();
    if (!sk) return;
    std::string err;
    std::vector<int> from;
    std::vector<Shape> copies = sketchPatternCopies(err, &from);
    if (!err.empty()) { message(err); return; }
    beginChange();
    sk = currentSketch();
    for (size_t k = 0; k < copies.size(); k++) {
        Shape c = copies[k];
        c.id = sk->nextShapeId++;
        sk->shapes.push_back(c);
        if (copies.size() <= 40) tieSizes(*sk, from[k], c.id);  // change one hole, and all of them follow
    }
    m_selectedShape = m_spWhat.empty() ? -1 : m_spWhat[0].shape;
    m_tool = SketchTool::Select;
    m_spWhat.clear();
    m_dirty = true;
    message(std::to_string(copies.size()) + (copies.size() == 1 ? " copy added" : " copies added"));
    rebuild();
}

void App::applyHoneycomb() {
    Feature* sk = currentSketch();
    if (!sk) return;
    std::string err;
    std::vector<Shape> cells = honeycomb(*sk, m_hcSource, m_hcCell, m_hcWall, m_hcMargin, err, m_hcStyle, m_hcSeed);
    if (!err.empty()) { message(err); return; }
    beginChange();
    sk = currentSketch();
    for (Shape c : cells) {
        c.id = sk->nextShapeId++;
        sk->shapes.push_back(c);
    }
    m_selectedShape = m_hcSource;
    m_tool = SketchTool::Select;
    m_hcSource = -1;
    m_dirty = true;
    message(std::to_string(cells.size()) + (m_hcStyle ? " cells added" : " hexagons added") + ": extrude the shape and they become holes, or cut them");
    m_meantAsHoles = true;
    rebuild();
}

void App::startSketchMirror() {
    const std::vector<CopyOf> which = pickedToCopy();
    if (which.empty()) { waitForShape(SketchWait::Mirror); return; }
    setSketchTool(SketchTool::Mirror);
    m_mirrorWhat = which;
    message("Now click the line to mirror across (or the red or green axis)");
}

void App::projectFace() {
    Feature* sk = currentSketch();
    if (!sk) return;
    const bool cut = m_tool == SketchTool::Intersect;
    if (m_projLoops.empty() && cut) { message(m_cutEdges.empty() ? "The plane of this sketch doesn't cut through the part" : "Click inside the outline where the sketch cuts the part, or one of its edges"); return; }
    if (m_projLoops.empty()) { message("Click a flat face of the part, an edge that lies in this sketch, or a line of another sketch"); return; }
    if (!cut && m_projLine.sketch >= 0) { projectLine(); return; }
    beginChange();
    sk = currentSketch();
    if (m_projEdge >= 0) {
        SketchRef ref{kPartShape + m_projEdge, RefKind::Line, 0};
        tie(*sk, ref);
        for (Shape& s : sk->shapes)
            if (s.id == ref.shape) { s.borrowed = false; s.construction = m_newConstruction; }
        rebuild();
        message("The edge is in the sketch now, and stays on the part when that changes");
        return;
    }
    // the edges round the face, to tie the outline to. Only what is there before the sketch.
    const int at = m_doc.indexOf(sk->id);
    const bool early = !cut && m_projTri < (int)m_build.triFeature.size() && m_doc.indexOf(m_build.triFeature[m_projTri]) < at;
    std::vector<PartEdge> edges;
    if (cut) edges = m_cutEdges;
    if (early) edges = edgesIn(at + 1 < (int)m_doc.features.size() ? buildModelBefore(m_doc, sk->id, buildMemory()) : m_build, planeFromFace(m_projLoops[0][0], m_build.tris[m_projTri].normal));
    int added = 0, tied = 0, known = 0;
    for (const auto& loop : m_projLoops) {
        Shape t;
        if (tiedOutline(loop, edges, sk->plane, t)) {
            bool there = false;
            for (const Shape& o : sk->shapes)
                there = there || (o.link.size() == t.link.size() && !o.borrowed && o.type == t.type && o.bulges.size() == t.bulges.size() && Vector2Distance(o.pos, t.pos) < 1e-3f && std::fabs(o.diameter - t.diameter) < 1e-3f &&
                                  std::equal(o.pts.begin(), o.pts.end(), t.pts.begin(), t.pts.end(), [](Vector2 a, Vector2 b) { return Vector2Distance(a, b) < 1e-3f; }));
            if (there) { known++; continue; }
            t.construction = m_newConstruction;
            t.id = sk->nextShapeId++;
            sk->shapes.push_back(t);
            added++;
            tied++;
            continue;
        }
        Polygon2 pts;
        for (Vector3 p : loop) {
            Vector2 q = sk->plane.to2D(p);
            if (!pts.empty() && Vector2Distance(q, pts.back()) < 1e-3f) continue;
            pts.push_back(q);
        }
        // drop points in the middle of straight runs
        for (size_t i = 0; pts.size() > 3 && i < pts.size();) {
            Vector2 a = pts[(i + pts.size() - 1) % pts.size()], b = pts[i], c = pts[(i + 1) % pts.size()];
            Vector2 u = Vector2Subtract(b, a), v = Vector2Subtract(c, b);
            float cross = u.x * v.y - u.y * v.x;
            if (std::fabs(cross) < 1e-4f * Vector2Length(u) * Vector2Length(v) + 1e-9f && Vector2DotProduct(u, v) > 0) pts.erase(pts.begin() + i);
            else i++;
        }
        if (pts.size() < 3 || std::fabs(signedArea(pts)) < 1e-4f) continue;  // the face is edge-on to the sketch
        Shape s;
        s.type   = ShapeType::Polyline;
        s.closed = true;
        s.pts    = pts;
        s.id     = sk->nextShapeId++;
        sk->shapes.push_back(s);
        added++;
    }
    if (!added && known) { m_undo.pop_back(); message(cut ? "That outline is in the sketch already" : "That face is in the sketch already"); return; }
    if (!added) { message("That face is edge-on to this sketch, so there is nothing to copy"); return; }
    m_dirty = true;
    rebuild();
    if (cut) {
        message(std::string("The outline where the sketch cuts the part is in the sketch now") +
                (tied == added ? ", and follows the part" : ". What is curved in other ways than a circle is a copy: it doesn't follow the part"));
        return;
    }
    message(std::string(added == 1 ? "The outline of the face is in the sketch now" : "The outline of the face (with its holes) is in the sketch now") +
            (tied == added ? ", and stays on the part when that changes" : tied ? ". The curved parts are copies: they don't follow the part" : ". It is a copy: it doesn't follow the part"));
}

void App::sketchCommit(bool fromEnter) {
    Feature* sk = currentSketch();
    if (!sk) return;
    bool hasA, hasB;
    float a = typed(0, hasA), b = typed(1, hasB);
    for (const std::string& s : m_fields) {
        float v = 0;
        std::string why;
        if (s.size() > 1 && !typedValue(s, v, why)) { message("Can't use \"" + s + "\": " + (why.empty() ? "that number is too big" : why)); return; }
    }

    auto addShape = [&](Shape s) { addDrawn(s); };
    // a size that was typed becomes a dimension
    auto sized = [&](bool has, RuleType t, SketchRef ref, float value) {
        if (!has) return;
        SketchRule r;
        r.type = t;
        r.refs = {ref};
        r.value = std::fabs(value);
        keepFormula(r);
        m_newRules.push_back(r);
    };
    // One side of a rectangle was typed. The other one ended where the mouse snapped, and stays tied to that.
    // `end` = the corner at the mouse, moved along the free side if what it snapped to is slanted.
    auto tieFreeSide = [&](bool freeX, Vector2& end, int corner) {
        const SnapHit& hit = m_aim.hit;
        if (hit.kind == SnapHit::None) return;
        const SketchRef mine{kNewShape, RefKind::Point, corner};
        auto with = [&](RuleType t, const SketchRef& ref) {
            SketchRule r;
            r.type = t;
            r.refs = {mine, ref};
            m_newRules.push_back(r);
        };
        const bool point = hit.hasRef && (hit.ref.kind == RefKind::Point || hit.ref.kind == RefKind::Origin);
        if (point) { with(freeX ? RuleType::Vertical : RuleType::Horizontal, hit.ref); return; }
        const Feature* sk = currentSketch();
        if (!sk) return;
        for (const SketchRef* ref : {&hit.ref, &hit.ref2}) {
            if (!(ref == &hit.ref ? hit.hasRef : hit.hasRef2) || (ref->kind != RefKind::Line && ref->kind != RefKind::AxisX && ref->kind != RefKind::AxisY)) continue;
            for (const SketchEntity& e : sketchEntities(withPart(*sk, hit.pos))) {
                if (!(e.ref == *ref)) continue;
                Vector2 d = Vector2Normalize(Vector2Subtract(e.b, e.a));
                if (std::fabs(freeX ? d.y : d.x) < 0.2f) continue;  // runs along the free side: says nothing about how long it is
                Vector2 on = end;
                if (freeX) on.x = e.a.x + d.x * (end.y - e.a.y) / d.y;
                else on.y = e.a.y + d.y * (end.x - e.a.x) / d.x;
                float was = freeX ? end.x - m_start.x : end.y - m_start.y, now = freeX ? on.x - m_start.x : on.y - m_start.y;
                if (was * now <= 0 || std::fabs(now) < 1e-3f) continue;
                end = on;
                with(RuleType::PointOnLine, *ref);
                return;
            }
        }
    };
    const SketchRef side0{kNewShape, RefKind::Line, 0}, side1{kNewShape, RefKind::Line, 1}, round0{kNewShape, RefKind::Circle, 0};

    switch (m_tool) {
    case SketchTool::Spline: {
        if (fromEnter) { sketchCancel(); return; }  // Enter: keep it as an open curve
        Vector2 p = m_mouse2D;
        if (!m_linePts.empty() && Vector2Distance(p, m_linePts.back()) < 1e-4f) return;
        if (m_linePts.size() >= 3 && Vector2Distance(p, m_linePts.front()) < 1e-4f) {
            Shape s;  // back at the start: a closed, smooth outline
            s.pts = m_linePts;
            s.spline = true;
            s.closed = true;
            m_linePts.clear();
            addShape(s);
            return;
        }
        m_linePts.push_back(p);
        return;
    }
    case SketchTool::Line:
    case SketchTool::Arc: {
        if (m_linePts.empty()) {
            if (!fromEnter) { m_linePts.push_back(m_mouse2D); keepHit(); }
            return;
        }
        if (fromEnter && !hasA && !hasB) { sketchCancel(); return; }
        Vector2 p = sketchPoint();
        float bulge = 0.0f;
        if (m_tool == SketchTool::Arc) {
            if (m_linePts.size() == 1 && !m_arcPending) {
                // No direction to continue from yet: pick the end, then a point the arc passes through.
                if (fromEnter || Vector2Distance(p, m_linePts.back()) < 1e-4f) return;
                m_arcEnd = p;
                keepHit();
                m_arcPending = true;
                return;
            }
            bulge = pendingBulge(p);
            if (m_arcPending) { p = m_arcEnd; m_arcPending = false; }
            else {
                keepHit();
                if (m_linePts.size() >= 2) {  // it carries on from the piece before it
                    int seg = (int)m_linePts.size() - 1;
                    bool arc = std::fabs(m_lineBulges[seg - 1]) > 1e-5f;
                    SketchRule r;
                    r.type = RuleType::Tangent;
                    r.refs = {{kNewShape, arc ? RefKind::Circle : RefKind::Line, seg - 1}, {kNewShape, RefKind::Circle, seg}};
                    if (std::fabs(bulge) > 1e-5f) m_newRules.push_back(r);
                }
            }
        }
        if (Vector2Distance(p, m_linePts.back()) < 1e-4f) {
            if (m_tool == SketchTool::Line && !fromEnter) {  // pressed on the last point: pull for an arc, let go to stop
                m_arcHold = true;
                m_arcHoldFrom = GetMousePosition();
            }
            return;
        }
        if (m_tool == SketchTool::Line) {
            // Like Fusion: what the line lined up with, and the numbers typed for it, become rules.
            int seg = (int)m_linePts.size() - 1;
            Vector2 last = m_linePts.back(), v = Vector2Subtract(p, last);
            SketchRef me{kNewShape, RefKind::Line, seg};
            if (Vector2Distance(p, m_aim.to) < 1e-4f) keepHit();
            if (!hasB) {
                m_newRules.insert(m_newRules.end(), m_aim.rules.begin(), m_aim.rules.end());
            } else {
                SketchRule r;
                r.type = std::fabs(v.y) < 1e-4f ? RuleType::Horizontal : std::fabs(v.x) < 1e-4f ? RuleType::Vertical : RuleType::Angle;
                r.refs = {me};
                if (r.type == RuleType::Angle) { r.refs = {{0, RefKind::AxisX, 0}, me}; r.value = std::fabs(std::atan2(v.y, v.x)) * RAD2DEG; keepFormula(r); }
                m_newRules.push_back(r);
            }
            sized(hasA, RuleType::Distance, me, a);
        }
        bool curved = std::fabs(bulge) > 1e-5f;
        for (float b : m_lineBulges) curved = curved || std::fabs(b) > 1e-5f;
        // Closing needs 3 corners, or 2 if an arc gives it some area (like a D shape).
        if (Vector2Distance(p, m_linePts.front()) < 1e-4f && (m_linePts.size() >= 3 || (m_linePts.size() == 2 && curved))) {
            Shape s;
            s.pts    = m_linePts;
            s.bulges = m_lineBulges;
            s.bulges.push_back(bulge);
            s.closed = true;
            m_linePts.clear();
            m_lineBulges.clear();
            addShape(s);
        } else {
            m_linePts.push_back(p);
            m_lineBulges.push_back(bulge);
        }
        m_fields[0].clear();
        m_fields[1].clear();
        m_activeField = 0;
        return;
    }
    case SketchTool::Rect: {
        if (!m_started) {
            if (!fromEnter) { m_start = m_mouse2D; m_started = true; keepHit(); }
            return;
        }
        Vector2 d = Vector2Subtract(m_mouse2D, m_start);
        float w = hasA ? std::copysign(std::fabs(a), d.x == 0 ? 1.0f : d.x) : d.x;
        float h = hasB ? std::copysign(std::fabs(b), d.y == 0 ? 1.0f : d.y) : d.y;
        if (std::fabs(w) < 1e-4f || std::fabs(h) < 1e-4f) return;
        if (hasA != hasB) {
            Vector2 end = Vector2Add(m_start, {w, h});
            tieFreeSide(!hasA, end, h > 0 ? (w > 0 ? 2 : 3) : (w > 0 ? 1 : 0));
            w = end.x - m_start.x;
            h = end.y - m_start.y;
        }
        // Store with a positive size so the numbers in the panel make sense.
        Vector2 pos = {std::min(m_start.x, m_start.x + w), std::min(m_start.y, m_start.y + h)};
        m_started = false;
        if (!hasA && !hasB) keepHit();
        sized(hasA, RuleType::Distance, side0, w);
        sized(hasB, RuleType::Distance, side1, h);
        m_fields[0].clear(); m_fields[1].clear(); m_activeField = 0;
        addShape(makeRect(0, pos, std::fabs(w), std::fabs(h)));
        return;
    }
    case SketchTool::Gear: {
        if (fromEnter) return;
        std::vector<Shape> parts = gearShapes(m_mouse2D, (int)std::lround(m_gearTeeth), m_gearModule, m_gearBore, m_gearPlay);
        // the gear itself stays a gear (teeth and size can be changed later); the bore is a normal circle
        Shape gear;
        gear.type = ShapeType::Gear;
        gear.pos = m_mouse2D;
        gear.sides = std::clamp((int)std::lround(m_gearTeeth), 6, 200);
        gear.w = std::max(0.1f, m_gearModule);
        gear.h = std::max(0.0f, m_gearPlay);
        parts[0] = gear;
        beginChange();
        Feature* target = currentSketch();
        for (Shape s : parts) { s.id = target->nextShapeId++; target->shapes.push_back(s); }
        rebuild();
        message("Gear added: extrude it (the bore becomes a hole). Two gears mesh when their centres are (teeth1 + teeth2) x module / 2 apart");
        return;
    }
    case SketchTool::Paste: {
        if (fromEnter || !m_hasClip) return;
        bool helper = std::exchange(m_newConstruction, false);  // a copy is what it was
        std::vector<Shape> now = m_clip;
        for (Shape& s : now) translateShape(s, Vector2Subtract(m_mouse2D, m_clipAnchor));
        beginChange();
        sk = currentSketch();
        const std::vector<int> ids = addCopies(*sk, now, m_clipRules);  // with the constraints and dimensions between them
        for (int id : ids) joinShape(*sk, id, {}, {});
        const std::set<int> made(ids.begin(), ids.end());
        clearAids();
        rebuild();
        m_newConstruction = helper;
        setSketchTool(SketchTool::Select);
        m_selectedShape = *made.begin();
        if (made.size() > 1) m_selShapes = made;
        return;
    }
    case SketchTool::Circle3: {
        if (fromEnter) return;
        if (!m_c3Pts.empty() && Vector2Distance(m_c3Pts.back(), m_mouse2D) < 1e-4f) return;
        if (m_c3Pts.size() < 2) { m_c3Pts.push_back(m_mouse2D); return; }
        Vector2 c;
        float r;
        if (!circleThrough3(m_c3Pts[0], m_c3Pts[1], m_mouse2D, c, r)) { message("The three points are in a line: no circle goes through them"); return; }
        m_c3Pts.clear();
        addShape(makeCircle(0, c, 2 * r));
        return;
    }
    case SketchTool::Circle2: {  // the two ends of a diameter
        if (!m_started) {
            if (!fromEnter) { m_start = m_mouse2D; m_started = true; keepHit(); }
            return;
        }
        Vector2 end = m_mouse2D, d = Vector2Subtract(end, m_start);
        if (Vector2Length(d) < 1e-4f) return;
        if (hasA) end = Vector2Add(m_start, Vector2Scale(Vector2Normalize(d), std::fabs(a)));
        float dia = Vector2Distance(m_start, end);
        if (dia < 1e-4f) return;
        std::vector<SnapHit> ends = m_snapHits;
        if (!hasA && m_aim.hit.kind != SnapHit::None) ends.push_back(m_aim.hit);
        for (const SnapHit& h : ends)
            if (h.hasRef && (h.ref.kind == RefKind::Point || h.ref.kind == RefKind::Origin)) {
                SketchRule r;
                r.type = RuleType::PointOnCircle;
                r.refs = {h.ref, round0};
                m_newRules.push_back(r);
            }
        m_snapHits.clear();
        sized(hasA, RuleType::Diameter, round0, dia);
        m_started = false;
        m_fields[0].clear();
        addShape(makeCircle(0, Vector2Scale(Vector2Add(m_start, end), 0.5f), dia));
        return;
    }
    case SketchTool::Rect3: {  // one side at any angle, then how wide
        if (fromEnter) return;
        if (!m_c3Pts.empty() && Vector2Distance(m_c3Pts.back(), m_mouse2D) < 1e-4f) return;
        if (m_c3Pts.size() < 2) { m_c3Pts.push_back(m_mouse2D); keepHit(); return; }
        Vector2 q[4];
        if (!turnedRect(q)) return;
        Shape s;
        s.pts.assign(q, q + 4);
        s.closed = true;
        auto with = [&](RuleType t, int i, int j) {
            SketchRule r;
            r.type = t;
            r.refs = {{kNewShape, RefKind::Line, i}, {kNewShape, RefKind::Line, j}};
            m_newRules.push_back(r);
        };
        with(RuleType::Perpendicular, 0, 1);
        with(RuleType::Parallel, 0, 2);
        with(RuleType::Parallel, 1, 3);
        m_c3Pts.clear();
        addShape(s);
        return;
    }
    case SketchTool::ArcCentre: {  // centre, where it starts, where it ends
        if (fromEnter) return;
        if (!m_c3Pts.empty() && Vector2Distance(m_c3Pts[0], m_mouse2D) < 1e-4f) return;
        if (m_c3Pts.size() < 2) {
            if (!m_c3Pts.empty()) keepHit();
            m_c3Pts.push_back(m_mouse2D);
            m_arcTurn = 0;
            return;
        }
        Vector2 end;
        float bulge;
        if (!centreArc(end, bulge)) return;
        Shape s;
        s.pts = {m_c3Pts[1], end};
        s.bulges = {bulge};
        m_c3Pts.clear();
        addShape(s);
        return;
    }
    case SketchTool::Ellipse: {
        // centre, then the end of the long axis (sets width and angle), then the height
        if (!m_started) {
            if (!fromEnter) { m_start = m_mouse2D; m_started = true; m_c3Pts.clear(); keepHit(); }
            return;
        }
        if (m_c3Pts.empty() && !hasA) {
            if (fromEnter || Vector2Distance(m_start, m_mouse2D) < 1e-4f) return;
            m_c3Pts.push_back(m_mouse2D);
            return;
        }
        Vector2 axis = m_c3Pts.empty() ? Vector2{1, 0} : Vector2Normalize(Vector2Subtract(m_c3Pts[0], m_start));
        float w = hasA ? std::fabs(a) : 2 * Vector2Distance(m_start, m_c3Pts[0]);
        Vector2 n = {-axis.y, axis.x};
        float h = hasB ? std::fabs(b) : (m_c3Pts.empty() ? w / 2 : 2 * std::fabs(Vector2DotProduct(Vector2Subtract(m_mouse2D, m_start), n)));
        if (w < 1e-4f || h < 1e-4f) return;
        Shape s;
        s.type = ShapeType::Ellipse;
        s.pos = m_start;
        s.w = w;
        s.h = h;
        s.rotation = std::atan2(axis.y, axis.x) * RAD2DEG;
        m_started = false;
        m_c3Pts.clear();
        m_fields[0].clear(); m_fields[1].clear(); m_activeField = 0;
        addShape(s);
        return;
    }
    case SketchTool::RectCenter: {
        if (!m_started) {
            if (!fromEnter) { m_start = m_mouse2D; m_started = true; keepHit(); }
            return;
        }
        Vector2 d = Vector2Subtract(m_mouse2D, m_start);
        float w = hasA ? std::fabs(a) : 2 * std::fabs(d.x);
        float h = hasB ? std::fabs(b) : (hasA ? w : 2 * std::fabs(d.y));
        if (w < 1e-4f || h < 1e-4f) return;
        if (hasB && !hasA) {
            Vector2 end = Vector2Add(m_start, {std::copysign(w / 2, d.x), std::copysign(h / 2, d.y)});
            tieFreeSide(true, end, d.y > 0 ? (d.x > 0 ? 2 : 3) : (d.x > 0 ? 1 : 0));
            w = 2 * std::fabs(end.x - m_start.x);
        }
        m_started = false;
        if (!hasA && !hasB) keepHit();
        sized(hasA, RuleType::Distance, side0, w);
        sized(hasB, RuleType::Distance, side1, h);
        m_fields[0].clear(); m_fields[1].clear(); m_activeField = 0;
        addShape(makeRect(0, {m_start.x - w / 2, m_start.y - h / 2}, w, h));
        return;
    }
    case SketchTool::Circle: {
        if (!m_started) {
            if (!fromEnter) { m_start = m_mouse2D; m_started = true; keepHit(); }
            return;
        }
        float dia = hasA ? std::fabs(a) : 2 * Vector2Distance(m_start, m_mouse2D);
        if (dia < 1e-4f) return;
        m_started = false;
        m_fields[0].clear();
        sized(hasA, RuleType::Diameter, round0, dia);
        if (!hasA && m_aim.hit.hasRef && (m_aim.hit.ref.kind == RefKind::Point || m_aim.hit.ref.kind == RefKind::Origin)) {
            SketchRule r;  // drawn out to a point: it goes through that point
            r.type = RuleType::PointOnCircle;
            r.refs = {m_aim.hit.ref, round0};
            m_newRules.push_back(r);
        }
        addShape(makeCircle(0, m_start, dia));
        return;
    }
    case SketchTool::Slot: case SketchTool::SlotOverall: case SketchTool::SlotCentre: case SketchTool::SlotArc:
    case SketchTool::Polygon: case SketchTool::MidLine: case SketchTool::Point: case SketchTool::TanCircle: case SketchTool::Offset:
        commitNewShape(fromEnter);
        return;
    case SketchTool::Break:
        if (!fromEnter) breakClick();
        return;
    case SketchTool::Move:
        if (!fromEnter) moveClick();
        return;
    case SketchTool::Project:
    case SketchTool::Intersect:
        if (!fromEnter) projectFace();
        return;
    case SketchTool::Pattern:  // set up in the panel, applied with its button or Enter
        if (!fromEnter && m_spCircular) m_spCentre = m_mouse2D;
        return;
    case SketchTool::Rule:
        ruleClick(fromEnter);
        return;
    case SketchTool::Dimension: {
        if (fromEnter) return;
        if (m_dimHoverShape < 0) { message("Click a corner, end or centre point of a shape (or the origin)"); return; }
        if (m_dimFirstShape < 0) {
            m_dimFirstShape = m_dimHoverShape;
            m_dimFirstPt = m_dimHoverPt;
            return;
        }
        if (m_dimHoverShape == m_dimFirstShape) { message("Pick a point on another shape (the shape's own sizes are in its panel)"); return; }
        if (m_dimHoverShape == 0) { message("The origin can't move: click the origin first, then the shape"); return; }
        for (const SketchDim& d : sk->dims)
            if (d.shapeB == m_dimHoverShape) { message("That shape is already placed by a dimension: change that one in the panel"); return; }
        Vector2 a, b;
        if (!dimPoint(*sk, m_dimFirstShape, m_dimFirstPt, a) || !dimPoint(*sk, m_dimHoverShape, m_dimHoverPt, b)) return;
        beginChange();
        sk = currentSketch();
        auto tidy = [](float v) { return std::round(v * 100) / 100; };
        sk->dims.push_back({m_dimFirstShape, m_dimFirstPt, m_dimHoverShape, m_dimHoverPt, tidy(b.x - a.x), tidy(b.y - a.y)});
        m_dimFirstShape = -1;
        m_dirty = true;
        rebuild();
        // put the cursor in the new dimension's X so it can be typed right away
        m_focusField = 800 + 2 * ((int)sk->dims.size() - 1);
        m_fieldBuf = std::to_string(sk->dims.back().dx);
        m_fieldFresh = true;
        m_focusFrame = m_frame;
        m_fieldUndoTaken = true;
        return;
    }
    case SketchTool::Mirror: {
        if (fromEnter) return;
        if (!m_mirrorHover) { message("Click a straight line (or the red/green axis) to mirror across"); return; }
        Feature test = *sk;
        SketchRef axis = m_mirrorAxis;
        tie(test, axis);
        std::string err;
        const std::vector<int> made = mirrorTied(test, m_mirrorWhat, axis, err);
        if (!err.empty()) { message(err); return; }
        m_tool = SketchTool::Select;
        m_mirrorWhat.clear();
        if (made.empty()) return;
        beginChange();
        *currentSketch() = test;
        clearPicked();
        m_selShapes.insert(made.begin(), made.end());
        m_selectedShape = made[0];
        if (made.size() == 1) m_selShapes.clear();
        m_dirty = true;
        rebuild();
        message("Mirrored. The copy follows the original from now on");
        return;
    }
    case SketchTool::Extend: {
        if (fromEnter) return;
        Shape out;
        Vector2 from, to;
        if (!extendAt(*sk, m_mouseRaw2D, pixelSize() * 12, out, from, to)) { message("Click near the straight end of a line that points at another shape"); return; }
        beginChange();
        sk = currentSketch();
        Feature before = *sk;
        for (Shape& s : sk->shapes)
            if (s.id == out.id) s = out;
        carryRules(before, *sk, out.id, {out.id});
        SnapHit end = snapToSketch(*sk, to, 1e-2f, {[&](const Shape& s) { return s.id == out.id; }, {}, true, true});
        end.pos = to;
        joinShape(*sk, out.id, {end}, {});  // its end stays on what it reached
        m_trimPreview.clear();
        m_dirty = true;
        rebuild();
        char buf[64];
        std::snprintf(buf, sizeof buf, "Extended by %.2f mm", Vector2Distance(from, to));
        message(buf);
        return;
    }
    case SketchTool::Trim: {
        if (fromEnter) return;
        m_trimFrom = GetMousePosition();
        if (!m_trimHold && m_trimShape < 0) message("Click the piece of a line, arc or circle to cut away, or hold the button down and run over several");
        m_trimHold = true;
        m_trimWas = m_mouseRaw2D;
        if (m_trimShape < 0) return;
        Feature loose = *sk;  // the sides of a rectangle stay flat and upright when one of them is cut
        loosen(loose, m_trimShape);
        TrimResult t = trimAt(loose, m_trimShape, m_mouseRaw2D);
        if (!t.ok) { message("That shape can't be trimmed"); return; }
        beginChange();
        *currentSketch() = loose;
        sk = currentSketch();
        int id = m_trimShape;
        Feature before = *sk;
        std::vector<int> now;
        size_t at = 0;
        for (size_t i = 0; i < sk->shapes.size(); i++)
            if (sk->shapes[i].id == id) { at = i; sk->shapes.erase(sk->shapes.begin() + i); break; }
        for (size_t k = 0; k < t.keep.size(); k++) {
            Shape s = t.keep[k];
            if (k > 0) s.id = sk->nextShapeId++;
            now.push_back(s.id);
            sk->shapes.insert(sk->shapes.begin() + std::min(at + k, sk->shapes.size()), s);
        }
        for (size_t i = 0; i < sk->dims.size();)  // its points moved: dimensions on it go
            if (sk->dims[i].shapeA == id || sk->dims[i].shapeB == id) sk->dims.erase(sk->dims.begin() + i);
            else i++;
        // rules on it move to the same lines and points of what is left, and the new ends stay on what cut them
        carryRules(before, *sk, id, now);
        std::set<int> pieces(now.begin(), now.end());
        std::vector<Vector2> oldEnds;
        for (const Shape& s : before.shapes)
            if (s.id == id) oldEnds = shapeKeyPoints(s);
        for (int piece : now) {
            std::vector<SnapHit> ends;
            for (const Shape& s : sk->shapes) {
                if (s.id != piece || s.pts.empty()) continue;
                for (Vector2 p : {s.pts.front(), s.pts.back()}) {
                    bool old = false;
                    for (Vector2 q : oldEnds) old = old || Vector2Distance(p, q) < 1e-3f;
                    if (old) continue;
                    SnapHit h = snapToSketch(*sk, p, 1e-2f, {[&](const Shape& o) { return pieces.count(o.id) > 0; }, {}, true, false});
                    h.pos = p;
                    ends.push_back(h);
                }
            }
            joinShape(*sk, piece, ends, {});
        }
        if (m_selectedShape == id) m_selectedShape = -1;
        m_trimShape = -1;
        m_trimPreview.clear();
        m_dirty = true;
        dropGoneNumbers(m_undo.back(), m_doc);
        rebuild();
        message(t.keep.empty() ? "Removed the whole shape (nothing crosses it)" : "Trimmed");
        return;
    }
    case SketchTool::Fillet:
        if (!fromEnter) filletClick();
        return;
    case SketchTool::Text: {
        if (fromEnter) return;
        Shape s;
        s.type = ShapeType::Text;
        s.pos = m_mouse2D;
        s.h = 10;
        s.text = "Text";
        addShape(s);
        // Select it and put the cursor in the text box so the user can type right away.
        if (Feature* t = currentSketch()) m_selectedShape = t->shapes.back().id;
        m_tool = SketchTool::Select;
        m_focusField = 90;
        m_fieldBuf = "Text";
        m_fieldFresh = true;
        m_focusFrame = m_frame;
        m_fieldUndoTaken = false;
        return;
    }
    case SketchTool::Select:
        return;
    }
}

// Bring the outlines of an SVG drawing (a logo, a shape from Inkscape) into the open sketch.
void App::importSvg(const std::string& given) {
    if (!currentSketch()) { message("Open a sketch first, then import the drawing into it"); return; }
    std::string path = given.empty() ? openFileDialog("SVG or DXF drawing", "svg;*.dxf") : given;
    if (path.empty()) return;
    std::ifstream in(path, std::ios::binary);
    if (!in) { message("Could not open " + path); return; }
    std::stringstream ss;
    ss << in.rdbuf();
    std::string ext = path.size() > 4 ? path.substr(path.size() - 4) : "";
    for (char& ch : ext) ch = (char)std::tolower((unsigned char)ch);
    if (ext == ".dxf") {
        std::vector<Shape> shapes;
        std::string error;
        if (!readDxf(ss.str(), shapes, error)) { message(error); return; }
        beginChange();
        Feature* sk = currentSketch();
        float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
        for (Shape& s : shapes) {
            s.id = sk->nextShapeId++;
            sk->shapes.push_back(s);
            for (const Polygon2& l : shapeLoops(s, sk->shapes))
                for (Vector2 p : l) { minX = std::min(minX, p.x); maxX = std::max(maxX, p.x); minY = std::min(minY, p.y); maxY = std::max(maxY, p.y); }
        }
        m_selectedShape = -1;
        m_tool = SketchTool::Select;
        rebuild();
        char size[64];
        std::snprintf(size, sizeof(size), "%.1f x %.1f mm", maxX - minX, maxY - minY);
        message("Imported " + counted(shapes.size(), "shape", "shapes") + " from the DXF, " + size);
        return;
    }
    std::vector<SvgLoop> loops;
    std::string error;
    bool realUnits = false;
    if (!readSvg(ss.str(), loops, error, &realUnits)) { message(error); return; }
    // Icons without real units (24 px and so on) come in tiny, some drawings huge: bring those to 50 mm across.
    float lo = 1e30f, hi = -1e30f, loY = 1e30f, hiY = -1e30f;
    for (const SvgLoop& l : loops)
        for (Vector2 p : l.pts) { lo = std::min(lo, p.x); hi = std::max(hi, p.x); loY = std::min(loY, p.y); hiY = std::max(hiY, p.y); }
    float span = std::max(hi - lo, hiY - loY);
    std::string note;
    if (span > 0 && ((!realUnits && span < 20) || span > 1000)) {
        float k = 50 / span;
        for (SvgLoop& l : loops)
            for (Vector2& p : l.pts) p = Vector2Scale(p, k);
        note = " (scaled to fit 50 mm)";
    }
    beginChange();
    Feature* sk = currentSketch();
    float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
    for (const SvgLoop& l : loops) {
        Shape s;
        s.id     = sk->nextShapeId++;
        s.type   = ShapeType::Polyline;
        s.pts    = l.pts;
        s.closed = l.closed;
        sk->shapes.push_back(s);
        for (Vector2 p : l.pts) {
            minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        }
    }
    m_selectedShape = -1;
    m_tool = SketchTool::Select;
    rebuild();
    char size[64];
    std::snprintf(size, sizeof(size), "%.1f x %.1f mm", maxX - minX, maxY - minY);
    message("Imported " + counted(loops.size(), "shape", "shapes") + ", " + size + note);
}

void App::tracePicture(const std::string& given) {
    if (!currentSketch()) { message("Open a sketch first, then trace the picture into it"); return; }
    std::string path = given.empty() ? openFileDialog("Picture", "png;*.jpg;*.jpeg;*.bmp") : given;
    if (path.empty()) return;
    Image img = LoadImage(path.c_str());
    if (!img.data) { message("Could not read " + path); return; }
    float used = 0;
    std::vector<Polygon2> loops = traceImage(img, -1, 50, &used);
    UnloadImage(img);
    if (loops.empty()) { message("Found nothing dark to trace in that picture"); return; }
    beginChange();
    Feature* sk = currentSketch();
    float minY = 1e30f, maxY = -1e30f;
    for (const Polygon2& l : loops) {
        Shape s;
        s.id = sk->nextShapeId++;
        s.type = ShapeType::Polyline;
        s.pts = l;
        s.closed = true;
        sk->shapes.push_back(s);
        for (Vector2 p : l) { minY = std::min(minY, p.y); maxY = std::max(maxY, p.y); }
    }
    m_selectedShape = -1;
    m_tool = SketchTool::Select;
    rebuild();
    char note[160];
    std::snprintf(note, sizeof(note), "Traced %d outline(s), 50 x %.1f mm (split at %d%% brightness). Shapes inside shapes become holes.",
                  (int)loops.size(), maxY - minY, (int)std::lround(used * 100));
    message(note);
}

void App::setCanvas(const std::string& given) {
    if (!currentSketch()) { message("Open a sketch first, then put a picture on it"); return; }
    std::string path = given.empty() ? openFileDialog("Picture", "png;*.jpg;*.jpeg;*.bmp") : given;
    if (path.empty()) return;
    std::ifstream in(path, std::ios::binary);
    if (!in) { message("Could not open " + path); return; }
    std::stringstream ss;
    ss << in.rdbuf();
    std::string bytes = ss.str();
    if (bytes.size() > 8 * 1024 * 1024) { message("That picture is too big (over 8 MB): make it smaller first"); return; }
    size_t dot = path.find_last_of('.');
    std::string ext = dot == std::string::npos ? ".png" : path.substr(dot);
    for (char& ch : ext) ch = (char)std::tolower((unsigned char)ch);
    Image img = LoadImageFromMemory(ext.c_str(), (const unsigned char*)bytes.data(), (int)bytes.size());
    if (!img.data) { message("Could not read that picture (PNG, JPG or BMP)"); return; }
    UnloadImage(img);
    beginChange();
    Feature* sk = currentSketch();
    sk->canvasData = toBase64(bytes);
    sk->canvasExt = ext;
    sk->canvasWidth = 100;
    sk->canvasPos = {0, 0};
    m_dirty = true;
    message("Picture added: set its width in the panel so a known length matches, then trace over it");
}

void App::chooseFont(int shapeId, const std::string& given) {
    if (!currentSketch()) return;
    std::string path = given.empty() ? openFileDialog("Font", "ttf;*.otf") : given;
    if (path.empty()) return;
    std::ifstream in(path, std::ios::binary);
    if (!in) { message("Could not open " + path); return; }
    std::stringstream ss;
    ss << in.rdbuf();
    std::string bytes = ss.str();
    size_t slash = path.find_last_of("/\\"), dot = path.find_last_of('.');
    std::string name = path.substr(slash == std::string::npos ? 0 : slash + 1);
    if (dot != std::string::npos && dot > (slash == std::string::npos ? 0 : slash)) name = name.substr(0, name.size() - (path.size() - dot));
    if (!registerFont(name, bytes)) { message("That file isn't a font this program can read (TrueType or OpenType)"); return; }
    beginChange();
    m_doc.fonts[name] = toBase64(bytes);
    for (Shape& s : currentSketch()->shapes)
        if (s.id == shapeId) s.font = name;
    // fonts no text uses any more are dropped from the file
    std::set<std::string> used;
    for (const Feature& f : m_doc.features)
        for (const Shape& s : f.shapes)
            if (!s.font.empty()) used.insert(s.font);
    for (auto it = m_doc.fonts.begin(); it != m_doc.fonts.end();) it = used.count(it->first) ? std::next(it) : m_doc.fonts.erase(it);
    m_dirty = true;
    rebuild();
    message("Font " + name + " is used and saved inside the file");
}

void App::exportDxf(const std::string& given) {
    const Feature* sk = currentSketch();
    if (!sk) { message("Open a sketch first, then export it as DXF"); return; }
    std::string path = given.empty() ? askExportFile("DXF drawing", "dxf", sk->name + ".dxf") : given;
    if (path.empty()) return;
    std::ofstream out(path, std::ios::binary);
    if (!out) { message("Could not write " + path); return; }
    out << writeDxf(*sk);
    message("Saved the sketch as " + path + " (in mm)");
}

void App::exportSectionDxf(const std::string& given) {
    if (given.empty() && missingSteps([this] { exportSectionDxf(""); })) return;
    needWholePart();
    std::vector<Polygon2> loops = sectionLoops(m_build, m_sectionAxis, m_sectionOffset);
    if (loops.empty()) { message("The section plane doesn't cut the part here: move it with - / +"); return; }
    const char* axes[3] = {"X", "Y", "Z"};
    std::string name = std::string("section_") + axes[swapUpAxis(m_sectionAxis)] + ".dxf";
    std::string path = given.empty() ? askExportFile("DXF drawing", "dxf", name) : given;
    if (path.empty()) return;
    Feature sk;
    sk.type = FeatureType::Sketch;
    for (const Polygon2& l : loops) {
        Shape s;
        s.id = sk.nextShapeId++;
        s.pts = l;
        s.closed = true;
        s.bulges.assign(l.size(), 0.0f);
        sk.shapes.push_back(s);
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) { message("Could not write " + path); return; }
    out << writeDxf(sk);
    message("Saved the cut outline (" + std::to_string(loops.size()) + " loop(s)) as " + path);
}

void App::offsetSelectedShape() {
    Feature* sk = currentSketch();
    if (!sk) return;
    const Shape* src = nullptr;
    for (const Shape& s : sk->shapes)
        if (s.id == m_selectedShape) src = &s;
    if (src && src->type == ShapeType::Text) { message("Text can't be offset"); return; }
    const int id = src ? src->id : -1;
    setSketchTool(SketchTool::Offset);
    if (id >= 0) startOffset(id);
}

void App::moveFeature(int id, int dir) {
    const int i = m_doc.indexOf(id);
    if (i < 0) return;
    // (its own sketch lies right before it and goes along)
    moveFeatureTo(id, i + dir - (dir < 0 && i > 0 && ownSketch(m_doc, m_doc.features[i]) == m_doc.features[i - 1].id ? 1 : 0));
}

void App::moveFeatureTo(int id, int to) {
    const int i = m_doc.indexOf(id);
    if (i < 0 || to < 0 || to >= (int)m_doc.features.size() || to == i) return;
    moveStepsTo({id}, to > i ? to + 1 : to);
}

// Steps go in before step number `gap`. Not when something would break there.
void App::moveStepsTo(const std::vector<int>& ids, int gap) {
    if (ids.empty() || !m_doc.find(ids[0])) return;
    if (m_rollback >= 0) { message("Drag the timeline marker back to the end first"); return; }
    Document next = m_doc;
    if (const std::string why = moveSteps(next, ids, gap); !why.empty()) { message(why); return; }
    bool same = true;
    for (size_t i = 0; i < next.features.size() && same; i++) same = next.features[i].id == m_doc.features[i].id && groupOf(next, next.features[i].id) == groupOf(m_doc, next.features[i].id);
    if (same) return;
    const std::set<int> before = failedSteps();
    beginChange();
    m_doc = std::move(next);
    rebuild();
    const std::set<int> after = failedSteps();
    const auto broken = std::find_if(after.begin(), after.end(), [&](int k) { return !before.count(k); });
    if (broken != after.end()) {  // put it back, and say what would have gone wrong
        const bool one = ids.size() == 1, own = std::find(ids.begin(), ids.end(), *broken) != ids.end();
        const std::string name = one ? m_doc.find(ids[0])->name : std::to_string(ids.size()) + " steps", other = m_doc.find(*broken)->name, why = m_build.errors[m_doc.indexOf(*broken)];
        takeBack();
        rebuild();
        message(name + (one ? " stays where it was. There, " : " stay where they were. There, ") + (one && own ? "it" : other) + " would have a problem: " + why);
        return;
    }
    m_dirty = true;
    updateTitle();
    if (std::find(ids.begin(), ids.end(), m_selectedFeature) == ids.end()) m_selectedFeature = ids[0];
}

void App::addPrimitive(int kind) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    // What was picked before the tool was started: a flat face or a construction plane to stand on
    const PartPick* face = flatPick();
    const PartPick there = face ? *face : PartPick{};
    SketchPlane stand;
    int cap = 1, attach = -1;
    if (face) {
        const Vector3 n = m_edgeBuild.tris[there.tri].normal;
        stand  = planeFromFace(there.at, n);
        attach = findCapFace(m_doc, there.at, n, cap, there.tri < (int)m_edgeBuild.triFeature.size() ? m_edgeBuild.triFeature[there.tri] : -1);
    }
    const Feature* on = m_mode == Mode::Model ? m_doc.find(m_selectedFeature) : nullptr;
    const ConGeom* geom = on ? conGeom(on->id) : nullptr;
    const bool onPlane = !face && geom && geom->type == ConGeom::Plane && (m_rollback < 0 || m_doc.indexOf(on->id) < m_rollback);
    const int planeId = onPlane ? on->id : -1;
    if (onPlane) stand = geom->plane;
    enterModel();
    beginChange();
    const bool dirty = m_wasDirty;
    std::vector<Document> redo = std::move(m_oldRedo);
    int at = (m_rollback >= 0 && m_rollback < (int)m_doc.features.size()) ? m_rollback : -1;
    size_t before = m_doc.features.size();
    int id = addPrimitiveFeatures(m_doc, kind, currentBody(), at);
    if (at >= 0) m_rollback += (int)(m_doc.features.size() - before);
    if (kind == 10 && !m_build.empty)  // beside the part that is there
        for (size_t k = 0, from = at >= 0 ? (size_t)at : before; k < m_doc.features.size() - before; k++)
            if (Feature& f = m_doc.features[from + k]; f.type == FeatureType::Sketch) f.plane.origin.x = std::ceil(m_build.boundsMax.x) + 45;
    rebuild();
    if (!m_build.empty && (kind == 10 || ((int)m_doc.features.size() <= 5 && there.tri < 0 && !onPlane))) fitView();
    if (kind != 10) editFeature(id);  // (nothing to set on the fit test)
    if (m_mode == Mode::EditFeature) {  // adding it and its dialog are one step: Cancel takes it away again
        m_undo.pop_back();
        m_editBase--;
        m_editDirty    = dirty;
        m_editRedo     = std::move(redo);
        m_featureIsNew = true;
        m_dirty        = true;
    }
    static const char* tips[] = {"", "", "", "",  // their dialogs say it all
                                 "M5 x 16 bolt added, with a printable thread. Length: double-click Shaft in the timeline",
                                 "M5 nut added, with a printable thread (0.2 mm play, change it in the thread)",
                                 "Box with lid added. Change box_w, box_d, box_h, box_wall and box_play in Parameters to resize it",
                                 "Hinge added: print it flat in one go, then snap it loose. Change hinge_l, hinge_w and hinge_play in Parameters",
                                 "",
                                 "Snap-fit hook added. Change snap_l, snap_t, snap_catch and snap_w in Parameters; print it lying on its side for strength",
                                 "Fit test added. Print it once: the tightest hole that the pin goes into tells how much room your printer needs"};
    if (tips[kind][0]) message(tips[kind]);
    if (const Feature* f = m_doc.find(id); f && f->primitive && m_mode == Mode::EditFeature) {  // a plain box, ball...: stands it free, or does it touch the part?
        m_autoOp = id;
        if (there.tri >= 0) {
            m_hoverFacePoint  = there.at;
            m_hoverFaceAttach = attach;
            m_hoverFaceCap    = cap;
            m_doc.find(id)->body = there.body;  // it grows out of that part
            shapeOn(stand, "Face", there.at);
        } else if (onPlane) shapeOn(stand, m_doc.find(planeId)->name, stand.origin, planeId);
        else rebuild();
    }
}

void App::transformSelected(bool scale) {
    Feature* sk = currentSketch();
    if (!sk || m_selectedShape < 0) return;
    for (Shape& s : sk->shapes)
        if (s.id == m_selectedShape) {
            Polygon2 o = s.type == ShapeType::Text ? Polygon2{s.pos} : shapeOutline(s);
            if (o.empty()) return;
            Vector2 lo = o[0], hi = o[0];
            for (Vector2 p : o) { lo = Vector2Min(lo, p); hi = Vector2Max(hi, p); }
            Vector2 c = Vector2Scale(Vector2Add(lo, hi), 0.5f);
            std::string err;
            Shape t = scale ? scaleShape(s, c, m_xfScale, err) : rotateShape(s, c, m_xfAngle, err);
            if (!err.empty()) { message(err); return; }
            beginChange();
            for (Shape& q : currentSketch()->shapes)
                if (q.id == m_selectedShape) { int id = q.id; q = t; q.id = id; }
            rebuild();
            return;
        }
}

void App::copyShape() {
    Feature* sk = currentSketch();
    const std::vector<CopyOf> which = pickedToCopy();
    if (!sk || which.empty()) { message("Select a shape first, then Ctrl+C to copy it"); return; }
    std::vector<Shape> clip;
    Vector2 lo = {1e30f, 1e30f}, hi = {-1e30f, -1e30f};
    bool offset = false;
    for (Shape s : copiesOf(*sk, which)) {
        if (s.type == ShapeType::Offset) { offset = true; continue; }
        Polygon2 o = shapeOutline(s);
        if (s.type == ShapeType::Text || o.empty()) o = {s.pos};
        for (Vector2 p : o) { lo = Vector2Min(lo, p); hi = Vector2Max(hi, p); }
        s.exprs.clear();  // formulas belonged to the original
        s.numberNames.clear();
        s.link = {};      // and so did its place on the part
        s.borrowed = s.section = false;
        clip.push_back(s);
    }
    const char* noOffset = "An offset can't be copied: copy the original and offset the copy";
    if (clip.empty()) { message(noOffset); return; }
    m_clip = clip;
    m_clipRules.clear();
    std::set<int> whole;
    for (const CopyOf& c : which)
        if (c.lines.empty()) whole.insert(c.shape);
    for (const SketchRule& r : sk->rules)
        if (std::all_of(r.refs.begin(), r.refs.end(), [&](const SketchRef& f) { return whole.count(f.shape) > 0; })) {
            m_clipRules.push_back(r);
            m_clipRules.back().exprs.clear();  // (it can land in a design without those parameters)
        }
    m_hasClip = true;
    m_clipAnchor = Vector2Scale(Vector2Add(lo, hi), 0.5f);
    message(offset ? noOffset : clip.size() > 1 ? "Copied " + std::to_string(clip.size()) + " shapes. Ctrl+V places them, here or in another sketch"
                                                : std::string("Copied. Ctrl+V places a copy, here or in another sketch"));
}

void App::startPaste() {
    if (!currentSketch()) return;
    if (!m_hasClip) { message("Nothing copied yet: select a shape and press Ctrl+C"); return; }
    setSketchTool(SketchTool::Paste);
}

// ---------------------------------------------------------------------------
// Per-frame input
// ---------------------------------------------------------------------------
void App::updateHover() {
    m_hoverShape = m_hoverSketch = m_hoverProfile = m_hoverPlane = m_hoverCon = -1;
    m_conHover = {};
    if (m_mode != Mode::Model || !mouseInViewport()) m_overFace = m_overEdge = -1;
    if (!mouseInViewport()) { m_hoverBody = -1; return; }
    Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());

    if (m_mode == Mode::Model && !m_boxSel) {
        // only worked out again when something changed (it tests every triangle)
        static Vector2 s_lastMouse{-1, -1};
        static int s_lastBuild = -1;
        Vector2 mm = GetMousePosition();
        if (mm.x != s_lastMouse.x || mm.y != s_lastMouse.y || s_lastBuild != m_buildCount || m_studyOpen || m_motionPlaying ||
            IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || GetMouseWheelMove() != 0) {
            m_hoverBody = bodyHere();
            updateOver();
            s_lastMouse = mm;
            s_lastBuild = m_buildCount;
        }
        m_hoverSketch  = m_doc.find(m_overSketch) ? m_overSketch : -1;
        m_hoverProfile = m_hoverSketch >= 0 ? m_overArea : -1;
    }
    switch (m_mode) {
    case Mode::PickPlane: {
        float best = 1e30f;
        Vector3 pt, n;
        float d;
        int tri = -1;
        if (pickPart(pt, n, d, &tri)) {
            best = d;
            m_hoverPlane = 3;
            m_hoverFacePlane = planeFromFace(pt, n);
            m_hoverFacePoint = pt;
            int owner = tri >= 0 && tri < (int)m_build.triFeature.size() ? m_build.triFeature[tri] : -1;
            m_hoverFaceAttach = findCapFace(m_doc, pt, n, m_hoverFaceCap, owner);
        }
        // The see-through origin planes don't hide the part: a face behind one is what the mouse is on.
        SketchPlane planes[3] = {topPlane(), frontPlane(), rightPlane()};
        for (int i = 0; i < 3 && m_hoverPlane != 3; i++) {
            Vector2 p;
            float dist;
            if (planes[i].intersect(ray, p, &dist) && std::fabs(p.x) < 50 && std::fabs(p.y) < 50 && dist < best) {
                best = dist;
                m_hoverPlane = i;
            }
        }
        float dist;
        if (int id = pickConstruct(1 << ConGeom::Plane, false, &dist); id >= 0 && dist < best && canSketchOn(id)) { m_hoverPlane = 4; m_hoverCon = id; }
        break;
    }
    case Mode::PickProfile:
        pickProfileUnderMouse(m_hoverSketch, m_hoverProfile);
        faceUnderExtrude();
        break;
    case Mode::EditFeature:
        m_hoverEdge = -1;
        m_hoverFace = -1;
        if (editingFlange()) { sheetHover(); break; }
        if (convertTool()) { convertHover(); break; }
        if (fillTool()) { fillHover(); break; }
        if (editingConstruct()) { conUpdateHover(); break; }
        if (toolOpen() != ToolKind::None) { toolHover(); break; }
        if (solidPicks()) { solidHover(); break; }
        if (int type = conWanted(); type >= 0) {
            m_hoverCon = pickConstruct(1 << type, false);
            if (m_hoverCon < 0 && editingMirror()) {
                const TriangleHit hit = hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly());
                if (hit && flatFace(hit.tri)) { m_hoverFace = hit.tri; m_hoverFacePoint = hit.point; }
            }
            if (m_hoverCon < 0 && editingPattern()) {
                m_hoverEdge = edgeUnderMouse();
                if (m_hoverEdge >= 0 && Vector3Length(m_edgeBuild.edgeNormals[m_hoverEdge].first) < 0.5f) m_hoverEdge = -1;
                if (m_hoverEdge < 0) m_hoverEdge = edgeOfRound(hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly()).tri);
            }
            break;
        }
        if (m_loftAdding) { pickProfileUnderMouse(m_hoverSketch, m_hoverProfile); break; }
        if (pickingAreas() && !pickingEnd()) { m_hoverProfile = areaUnderMouse(); m_hoverSketch = m_hoverProfile >= 0 ? m_doc.find(m_featureId)->sketchId : -1; break; }
        if (pickingFace()) {
            Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
            m_hoverFace = hitPart(m_edgeBuild, ray, seenOnly()).tri;
            if (editingJoint() && m_doc.find(m_featureId)->edges.size() >= 2) m_hoverFace = -1;  // both are picked
            updateFacePoints();
        }
        if (editingEdges() || pickingHinge()) {
            m_hoverEdge = edgeUnderMouse();
            if (m_hoverEdge < 0 && editingEdges()) {  // over a face instead: clicking it picks all its edges
                m_hoverFace = hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly()).tri;
            }
        }
        break;
    case Mode::Sketch:
        if (m_tool == SketchTool::Select)
            if (Feature* sk = currentSketch(); sk && m_mouseOnPlane && !m_dragging) {
                m_hoverPart = pickSketchPart(*sk);
                if (m_hoverPart.what == SketchPart::Whole) m_hoverShape = m_hoverPart.shape;  // (a line or point lights up on its own)
            }
        if (m_tool == SketchTool::Extend) {
            m_trimPreview.clear();
            Shape out;
            Vector2 from, to;
            if (Feature* sk = currentSketch(); sk && m_mouseOnPlane && extendAt(*sk, m_mouseRaw2D, pixelSize() * 12, out, from, to))
                m_trimPreview = {from, to};
        }
        if (m_tool == SketchTool::Trim) {
            m_trimShape = -1;
            m_trimPreview.clear();
            if (Feature* sk = currentSketch(); sk && m_mouseOnPlane) {
                m_trimShape = trimPick(*sk, m_mouseRaw2D, pixelSize() * 8);
                if (m_trimShape >= 0) {
                    TrimResult t = trimAt(*sk, m_trimShape, m_mouseRaw2D);
                    if (t.ok) m_trimPreview = t.removed;
                    else m_trimShape = -1;
                }
            }
        }
        if (m_tool == SketchTool::Fillet) {
            m_cornerShape = m_cornerVertex = m_cornerShape2 = m_cornerVertex2 = m_filletOver = -1;
            if (Feature* sk = currentSketch()) {
                Vector2 mouse = GetMousePosition();
                float best = 14.0f;
                for (const Shape& s : sk->shapes) {
                    const bool sides = s.type == ShapeType::Rect || s.type == ShapeType::Polygon;
                    if ((!sides && s.type != ShapeType::Polyline) || s.radius > 0) continue;
                    const Polygon2 corners = sides ? shapeOutline(s) : s.pts;
                    int n = (int)corners.size();
                    for (int i = 0; i < n; i++) {
                        if (!sides && !s.closed && (i == 0 || i == n - 1)) continue;
                        float d = Vector2Distance(ui::toScreen(sk->plane.to3D(corners[i]), m_orbit.camera()), mouse);
                        if (d < best) { best = d; m_cornerAt = corners[i]; m_cornerShape = s.id; m_cornerVertex = i; m_cornerShape2 = m_cornerVertex2 = -1; }
                    }
                }
                // corners where the ends of two separate lines meet
                for (const Shape& a : sk->shapes) {
                    if (a.type != ShapeType::Polyline || a.spline || shapeClosed(a) || a.pts.size() < 2) continue;
                    for (const Shape& b : sk->shapes) {
                        if (b.id <= a.id || b.type != ShapeType::Polyline || b.spline || shapeClosed(b) || b.pts.size() < 2) continue;
                        for (int ea = 0; ea < 2; ea++)
                            for (int eb = 0; eb < 2; eb++) {
                                Vector2 pa = ea ? a.pts.back() : a.pts.front(), pb = eb ? b.pts.back() : b.pts.front();
                                if (Vector2Distance(pa, pb) > 1e-3f) continue;
                                float d = Vector2Distance(ui::toScreen(sk->plane.to3D(pa), m_orbit.camera()), mouse);
                                if (d < best) {
                                    best = d;
                                    m_cornerAt = pa;
                                    m_cornerShape = a.id; m_cornerVertex = ea ? (int)a.pts.size() - 1 : 0;
                                    m_cornerShape2 = b.id; m_cornerVertex2 = eb ? (int)b.pts.size() - 1 : 0;
                                }
                            }
                    }
                }
            }
        }
        if (m_tool == SketchTool::Fillet && m_cornerShape < 0 && m_mouseOnPlane)  // no corner here: a line of two that don't meet
            if (const Feature* sk = currentSketch()) {
                std::vector<SketchEntity> lines;
                for (const SketchEntity& e : sketchEntities(*sk))
                    for (const Shape& s : sk->shapes)
                        if (s.id == e.ref.shape && e.ref.kind == RefKind::Line && s.type == ShapeType::Polyline && segmentCount(s) == 1 && s.link.empty()) lines.push_back(e);
                SketchEntity e;
                Vector2 on;
                if (nearestPart(*sk, lines, m_mouseRaw2D, pixelSize() * 8, e, on)) m_filletOver = e.ref.shape;
            }
        if (m_tool == SketchTool::TanCircle || m_tool == SketchTool::Break || m_tool == SketchTool::Offset)
            if (const Feature* sk = currentSketch()) lineToolHover(*sk);
        if (m_tool == SketchTool::Dimension) {
            m_dimHoverShape = -1;
            if (Feature* sk = currentSketch()) {
                Vector2 mouse = GetMousePosition();
                float best = 12.0f;
                auto consider = [&](int shape, int pt, Vector2 p) {
                    if (m_dimFirstShape >= 0 && shape == m_dimFirstShape) return;  // the second point is on another shape
                    float d = Vector2Distance(ui::toScreen(sk->plane.to3D(p), m_orbit.camera()), mouse);
                    if (d < best) { best = d; m_dimHoverShape = shape; m_dimHoverPt = pt; }
                };
                for (const Shape& s : sk->shapes) {
                    std::vector<Vector2> k = shapeKeyPoints(s);
                    for (size_t i = 0; i < k.size(); i++) consider(s.id, (int)i, k[i]);
                }
                consider(0, 0, {0, 0});  // the sketch origin (last: a shape's point on top of it wins)
            }
        }
        if (m_tool == SketchTool::Mirror) {
            m_mirrorHover = false;
            if (Feature* sk = currentSketch()) {
                const Feature all = withPart(*sk, m_mouseRaw2D);
                std::vector<SketchEntity> lines;
                for (const SketchEntity& e : sketchEntities(all))
                    if (e.ref.kind == RefKind::Line && std::none_of(m_mirrorWhat.begin(), m_mirrorWhat.end(), [&](const CopyOf& c) { return c.shape == e.ref.shape && (c.lines.empty() || c.lines.count(e.ref.index)); })) lines.push_back(e);
                SketchEntity e;
                Vector2 on;
                const float px = pixelSize();
                if (m_mouseOnPlane && nearestPart(all, lines, m_mouseRaw2D, px * 10, e, on)) {
                    m_mirrorHover = true;
                    m_mirrorAxis = e.ref; m_mirrorA = e.a; m_mirrorB = e.b;
                } else if (m_mouseOnPlane && std::min(std::fabs(m_mouseRaw2D.x), std::fabs(m_mouseRaw2D.y)) < px * 10) {  // the sketch's own axes
                    const bool flat = std::fabs(m_mouseRaw2D.y) < std::fabs(m_mouseRaw2D.x);
                    m_mirrorHover = true;
                    m_mirrorAxis = {0, flat ? RefKind::AxisX : RefKind::AxisY, 0};
                    m_mirrorA = flat ? Vector2{-100, 0} : Vector2{0, -100};
                    m_mirrorB = flat ? Vector2{100, 0} : Vector2{0, 100};
                }
            }
        }
        if (m_tool == SketchTool::Intersect) sectionHover();
        if (m_tool == SketchTool::Project && !otherSketchHover(ray)) {
            int best = hitPart(m_build, ray, seenOnly()).tri, edge = -1;
            if (const Feature* sk = currentSketch(); sk && m_mouseOnPlane) {  // an edge, when the mouse is right on one (a rim is narrow, and is a face)
                const Feature all = withPart(*sk, m_mouseRaw2D);
                SketchEntity e;
                Vector2 on;
                if (nearestPart(all, sketchEntities(all), m_mouseRaw2D, pixelSize() * (best >= 0 ? 3 : 6), e, on, [](const Shape& s) { return s.id < kPartShape; })) edge = e.ref.shape - kPartShape;
                if (edge >= 0 && edge != m_projEdge) {
                    showEdge(*sk, m_partEdges[edge]);
                }
            }
            if (edge >= 0) { m_projEdge = edge; m_projTri = best; }
            else if (best != m_projTri || m_projEdge >= 0) {
                m_projEdge = -1;
                m_projTri = best;
                m_projLoops = best >= 0 ? flatFaceLoops(m_build, best) : std::vector<std::vector<Vector3>>{};
            }
        }
        break;
    case Mode::Measure: updateMeasure(); break;
    default:
        break;
    }
}

void App::handleViewportClick() {
    switch (m_mode) {
    case Mode::Model:
        if (m_stressOpen && m_stressPick) { stressClick(); break; }  // stress study: clicks pick faces
        // a click (on release) picks the body or sketch under the mouse; a drag becomes a box
        m_boxPending = true;
        m_boxStart = GetMousePosition();
        m_partDrag = PartDrag{};
        if (int b = pickBody(&m_partDrag.grab); canDrag(b)) m_partDrag.body = b;
        break;
    case Mode::PickPlane:
        if (m_hoverPlane == 0) placeSketch(topPlane(), "Top");
        else if (m_hoverPlane == 1) placeSketch(frontPlane(), "Front");
        else if (m_hoverPlane == 2) placeSketch(rightPlane(), "Right");
        else if (m_hoverPlane == 3) placeSketch(m_hoverFacePlane, "Face");
        else if (m_hoverPlane == 4) placeSketchOn(m_hoverCon);
        break;
    case Mode::Sketch:
        if (m_mouseOnPlane) sketchClick();
        break;
    case Mode::PickProfile: {
        if (m_hoverSketch < 0 && pickFaceToPull()) break;
        if (m_newFeatureType == FeatureType::Thread && m_hoverSketch < 0) {
            if (m_hoverFace < 0 || !threadOnRound(m_hoverFace)) message("Click a round face, like a rod or a hole, or a circle in a sketch");
            break;
        }
        if (m_hoverSketch < 0) { message(m_newFeatureType == FeatureType::Rib || m_newFeatureType == FeatureType::Flange ? "Click an open line" : m_newFeatureType == FeatureType::Bend ? "Click a straight line across the plate" : offersHidden() ? "Click inside a closed shape" : "Click inside a closed shape. A hidden sketch: click its eye in the browser first"); break; }
        bool twoPicks = (m_newFeatureType == FeatureType::Loft || m_newFeatureType == FeatureType::Sweep) && !m_newPipe;
        if (twoPicks && m_loftFirstSketch < 0) {
            m_loftFirstSketch = m_hoverSketch;
            m_loftFirstShape  = m_hoverProfile;
            break;
        }
        if (twoPicks && m_hoverSketch == m_loftFirstSketch) {
            message(m_newFeatureType == FeatureType::Sweep ? "Pick the path in a different sketch" : "Pick the second shape in a different sketch");
            break;
        }
        createFeature(m_hoverSketch, m_hoverProfile);
        break;
    }
    case Mode::Parameters:
        break;
    case Mode::Measure: measureClick(); break;
    case Mode::EditFeature: {
        if (editingFlange()) { sheetClick(); break; }
        if (convertTool()) { convertClick(); break; }
        if (fillTool()) { fillClick(); break; }
        if (editingConstruct()) { conClick(); break; }
        if (toolOpen() != ToolKind::None) { toolClick(); break; }
        if (solidPicks()) { solidClick(); break; }
        if (conWanted() >= 0) {
            if (m_hoverCon >= 0) conUse(m_hoverCon);
            else if (m_hoverFace >= 0 && editingMirror()) {
                Feature* f = m_doc.find(m_featureId);
                const Vector3 n = m_edgeBuild.tris[m_hoverFace].normal;
                f->mirrorAt = 2;
                f->conId    = -1;
                f->edges    = {{m_hoverFacePoint, m_hoverFacePoint, n, {0, 0, 0}, false}};
                m_dirty     = true;
                rebuild();
            } else if (m_hoverEdge >= 0 && editingPattern()) {
                Feature* f = m_doc.find(m_featureId);
                const auto& [a, b] = m_edgeBuild.edges[m_hoverEdge];
                const auto& [n1, n2] = m_edgeBuild.edgeNormals[m_hoverEdge];
                f->edges    = {edgePick(m_hoverEdge).size() > 1 ? EdgeRef{a, b, n1, n2, !m_edgeBuild.edgeConvex[m_hoverEdge]} : edgeChain(m_hoverEdge)};
                f->mirrorAt = 2;
                f->conId    = -1;
                if (isRoundEdge(m_hoverEdge)) f->circular = true;  // something round: go around it
                m_dirty     = true;
                rebuild();
                focusMainField(*f);
            }
            break;
        }
        if (m_loftAdding) {
            Feature* f = m_doc.find(m_featureId);
            if (!f || f->type != FeatureType::Loft) { m_loftAdding = false; break; }
            if (m_hoverSketch < 0) { message(m_newFeatureType == FeatureType::Rib || m_newFeatureType == FeatureType::Flange ? "Click an open line" : m_newFeatureType == FeatureType::Bend ? "Click a straight line across the plate" : "Click inside a closed shape"); break; }
            int lastSketch = f->loftMore.empty() ? f->sketchId2 : f->loftMore.back().first;
            if (m_hoverSketch == lastSketch) { message("Pick a shape in a different sketch"); break; }
            if (m_doc.indexOf(m_hoverSketch) > m_doc.indexOf(f->id)) { message("That sketch comes after the loft in the timeline"); break; }
            if (Feature* sk = m_doc.find(m_hoverSketch)) sk->hidden = true;
            f->loftMore.push_back({m_hoverSketch, m_hoverProfile});
            m_loftAdding = false;
            m_dirty = true;
            rebuild();
            break;
        }
        if (pickingEnd()) { faceClick(); break; }
        if (pickingAreas()) {  // one more area of the sketch, or one less
            Feature* f = m_doc.find(m_featureId);
            if (m_hoverProfile < 0) { focusMainField(*f); break; }  // a click beside it: carry on typing
            std::vector<int> all = f->moreShapes;
            all.insert(all.begin(), f->shapeId);
            auto it = std::find(all.begin(), all.end(), m_hoverProfile);
            if (it == all.end()) all.push_back(m_hoverProfile);
            else if (all.size() > 1) all.erase(it);
            else { focusMainField(*f); break; }  // the only one: it stays
            f->shapeId = all[0];
            f->moreShapes.assign(all.begin() + 1, all.end());
            m_dirty = true;
            rebuild();
            focusMainField(*m_doc.find(m_featureId));  // carry on typing
            break;
        }
        if (faceTool()) { faceClick(); break; }
        if (editingLayFlat()) {
            if (m_hoverFace < 0) break;
            Feature* f = m_doc.find(m_featureId);
            const Triangle3& t = m_edgeBuild.tris[m_hoverFace];
            f->body = bodyOfTri(m_edgeBuild, m_hoverFace);
            f->edges = {{faceCentre(m_edgeBuild, m_hoverFace), {0, 0, 0}, t.normal, {0, 0, 0}}};
            m_dirty = true;
            rebuild();
            break;
        }
        if (pickingHinge() && m_hoverEdge >= 0) {
            Feature* f = m_doc.find(m_featureId);
            int body = m_hoverEdge < (int)m_edgeBuild.edgeBody.size() ? m_edgeBuild.edgeBody[m_hoverEdge] : -1;
            if (body != f->sourceId) { message("Click an edge of " + m_doc.bodyName(f->sourceId) + ", the body it sits on"); break; }
            // the edge the mouse is over may be one piece of a longer straight edge: use the whole edge
            Vector3 a = m_edgeBuild.edges[m_hoverEdge].first, b = m_edgeBuild.edges[m_hoverEdge].second;
            Vector3 u = Vector3Normalize(Vector3Subtract(b, a));
            for (bool grew = true; grew;) {
                grew = false;
                for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
                    if (k < m_edgeBuild.edgeBody.size() && m_edgeBuild.edgeBody[k] != body) continue;
                    Vector3 p = m_edgeBuild.edges[k].first, q = m_edgeBuild.edges[k].second;
                    Vector3 d = Vector3Subtract(q, p);
                    if (Vector3Length(d) < 1e-6f || std::fabs(Vector3DotProduct(Vector3Normalize(d), u)) < 0.9999f) continue;
                    for (int side = 0; side < 2; side++) {
                        Vector3 m = side ? q : p, o = side ? p : q;
                        if (Vector3Distance(m, b) < 1e-3f && Vector3DotProduct(Vector3Subtract(o, b), u) > 1e-3f) { b = o; grew = true; }
                        if (Vector3Distance(m, a) < 1e-3f && Vector3DotProduct(Vector3Subtract(o, a), u) < -1e-3f) { a = o; grew = true; }
                    }
                }
            }
            // opened hinges show bodies swung: store the edge where it is on the closed assembly
            Matrix back = m_edgeBuild.bodyPose.count(body) ? MatrixInvert(m_edgeBuild.bodyPose.at(body)) : MatrixIdentity();
            f->hingeA = Vector3Transform(a, back);
            f->hingeB = Vector3Transform(b, back);
            m_dirty = true;
            rebuild();
            break;
        }
        if (editingJoint()) { jointClick(); break; }
        if (editingFaces()) {
            if (m_hoverFace < 0) break;
            const Triangle3& t = m_edgeBuild.tris[m_hoverFace];
            Feature* f = m_doc.find(m_featureId);
            bool removed = false;
            for (size_t i = 0; i < f->edges.size(); i++)
                if (wholeFace(faceTri(f->edges[i], std::max(1, f->body))) == wholeFace(m_hoverFace)) { f->edges.erase(f->edges.begin() + i); removed = true; break; }
            if (!removed) {
                dropLostPicks(*f);
                if (f->edges.empty()) f->body = bodyOfTri(m_edgeBuild, m_hoverFace);
                f->edges.push_back({t.a, t.a, t.normal, {0, 0, 0}});
            }
            m_dirty = true;
            rebuild();
            focusMainField(*f);
            break;
        }
        if (!editingEdges()) break;
        auto near = [](Vector3 u, Vector3 v) { return Vector3Distance(u, v) < 1e-3f; };
        auto same = [&](const EdgeRef& o, const EdgeRef& e) { return (near(o.a, e.a) && near(o.b, e.b)) || (near(o.a, e.b) && near(o.b, e.a)); };
        if (m_hoverEdge < 0 && m_hoverFace >= 0) {
            // a face: pick every edge around it, or take them all out if they are all picked already
            std::vector<EdgeRef> around = faceEdges(m_hoverFace);
            if (around.empty()) break;
            Feature* f = m_doc.find(m_featureId);
            bool all = true;
            for (const EdgeRef& e : around) {
                bool has = false;
                for (const EdgeRef& o : f->edges) has = has || same(o, e);
                all = all && has;
            }
            if (all) {
                for (const EdgeRef& e : around)
                    for (size_t i = 0; i < f->edges.size(); i++)
                        if (same(f->edges[i], e)) { f->edges.erase(f->edges.begin() + i); break; }
            } else {
                dropLostPicks(*f);
                if (f->edges.empty()) f->body = bodyOfTri(m_edgeBuild, m_hoverFace);
                for (const EdgeRef& e : around) {
                    bool has = false;
                    for (const EdgeRef& o : f->edges) has = has || same(o, e);
                    if (!has) f->edges.push_back(e);
                }
            }
            m_dirty = true;
            rebuild();
            focusMainField(*f);
            break;
        }
        if (m_hoverEdge < 0) break;
        if (Vector3Length(m_edgeBuild.edgeNormals[m_hoverEdge].first) < 0.5f) break;
        std::vector<EdgeRef> picked = edgePick(m_hoverEdge);
        Feature* f = m_doc.find(m_featureId);
        bool removed = false;
        // clicking an edge that is already picked takes it (all its pieces) out again
        for (const EdgeRef& e : picked)
            for (size_t i = 0; i < f->edges.size(); i++)
                if (same(f->edges[i], e)) { f->edges.erase(f->edges.begin() + i); removed = true; break; }
        if (!removed) {
            dropLostPicks(*f);
            if (f->edges.empty() && m_hoverEdge < (int)m_edgeBuild.edgeBody.size()) f->body = m_edgeBuild.edgeBody[m_hoverEdge];
            f->edges.insert(f->edges.end(), picked.begin(), picked.end());
        }
        m_dirty = true;
        rebuild();
        focusMainField(*f);  // keep the radius ready for typing
        break;
    }
    }
}

// The letters that pick a tool in a sketch. True when one was pressed.
bool App::sketchToolKey() {
    const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    struct Key { int key; bool shift; int id; SketchTool tool; };  // id: of its button
    static const Key keys[] = {{KEY_L, false, 20, SketchTool::Line}, {KEY_A, false, 33, SketchTool::Arc}, {KEY_R, false, 21, SketchTool::Rect}, {KEY_C, false, 22, SketchTool::Circle},
                               {KEY_F, false, 35, SketchTool::Fillet}, {KEY_P, false, 34, SketchTool::Project}, {KEY_T, false, 72, SketchTool::Trim}, {KEY_U, false, 75, SketchTool::Extend},
                               {KEY_W, false, 39, SketchTool::Spline}, {KEY_O, true, 23, SketchTool::Slot}, {KEY_P, true, 24, SketchTool::Polygon}, {KEY_T, true, 31, SketchTool::Text}};
    for (const Key& k : keys)
        if (shift == k.shift && IsKeyPressed(k.key)) { setSketchTool(k.tool); toolUsed(k.id); return true; }
    if (!shift && IsKeyPressed(KEY_D)) { startRuleTool(RkDimension); toolUsed(140); }
    else if (!shift && IsKeyPressed(KEY_O)) { offsetSelectedShape(); toolUsed(32); }
    else if (!shift && IsKeyPressed(KEY_X)) toggleConstruction();
    else if (!shift && IsKeyPressed(KEY_M)) { startSketchMove(); toolUsed(9207); }
    else if (shift && IsKeyPressed(KEY_I)) { startSketchMirror(); toolUsed(36); }
    else return false;
    return true;
}

// D while the box of a dimension is open: done with that number, and on to the next dimension. Not when the letter can be
// a part of what is typed, like the name of a parameter.
bool App::nextDimension() {
    if (m_mode != Mode::Sketch || m_focusField < 0 || !IsKeyPressed(KEY_D) || !m_fieldBad.empty()) return false;
    const bool dimension = m_focusField >= 900 && currentSketch() && m_focusField < 900 + (int)currentSketch()->rules.size();
    if (!dimension) return false;
    if (m_fieldFresh) {
        for (const Param& p : m_doc.params)
            if (!p.name.empty() && (p.name[0] == 'd' || p.name[0] == 'D')) return false;
    } else if (m_fieldBuf.empty() || m_fieldBuf.find_first_not_of("0123456789.,-") != std::string::npos) {
        return false;
    }
    m_focusField = -1;
    m_chars.clear();
    startRuleTool(RkDimension);
    return true;
}

void App::handleShortcuts() {
    // Ctrl+Alt is something else than Ctrl: it is also what AltGr sends on Windows, to type @, { and the like
    const bool alt = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT), control = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    bool ctrl  = control && !alt;
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    bool fieldFocused = m_focusField >= 0;

    if (IsKeyPressed(KEY_F11)) ToggleBorderlessWindowed();  // fullscreen on/off
    if (m_modal != Modal::None) {
        if (IsKeyPressed(KEY_ESCAPE)) closeModal();
        else if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) confirmModal();
        return;
    }
    if (m_menuOpen >= 0 && IsKeyPressed(KEY_ESCAPE)) { m_menuOpen = -1; return; }  // only the list closes
    if (m_menuOpen == 98 && dropKeys()) return;
    if (control && alt) {  // Fusion's keys for showing and hiding the panels
        if (!fieldFocused && !m_cmdOpen && IsKeyPressed(KEY_P)) toggleDataPanel();
        if (!fieldFocused && !m_cmdOpen && IsKeyPressed(KEY_B) && !m_home) m_browserOpen = !m_browserOpen;
        if (!m_cmdOpen) return;
    }
    if (tabKeys(ctrl, shift)) return;
    if (m_home) { homeKeys(ctrl, shift); return; }
    if (ctrl && IsKeyPressed(KEY_K)) { openCommandSearch(!m_cmdOpen); return; }
    if (m_exportOpen) return;  // the export dialog waits for an answer (it reads Esc itself)
    if (commandKeys()) return;  // the search box takes the keyboard while it's open
    if (ctrl && IsKeyPressed(KEY_COMMA)) { m_settingsOpen = !m_settingsOpen; m_historyOpen = false; return; }
    if (ctrl && IsKeyPressed(KEY_H)) { toggleHistory(); return; }
    if (ctrl && IsKeyPressed(KEY_G) && m_mode == Mode::Model && !m_drawingWs) { groupSteps(); return; }
    if (m_studyOpen && !m_historyOpen && !fieldFocused && !ctrl && IsKeyPressed(KEY_SPACE) && !movingJoints(m_doc, m_build).empty()) {
        m_motionPlaying = !m_motionPlaying;
        m_gravityOn = false;
        m_motionOnly = -1;
        return;
    }
    if (m_historyOpen) {
        // the Version history window takes the keyboard: Enter saves / creates, Esc closes
        bool enterKey = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER);
        if (fieldFocused && enterKey && m_focusField == 855) {
            m_focusField = -1;
            if (!m_path.empty() && lib::writeFile(m_path, ::saveDocument(forFile()))) { m_dirty = false; updateTitle(); }
            if (saveVersion(m_versionMsg, false)) m_versionMsg.clear();
            return;
        }
        if (fieldFocused && enterKey && m_focusField == 856) {
            m_focusField = -1;
            if (!m_branchName.empty()) createBranch(m_branchName, m_branchFrom);
            return;
        }
        if (IsKeyPressed(KEY_ESCAPE)) {
            if (m_branchNaming && m_focusField == 856) { m_branchNaming = false; m_focusField = -1; }
            else { m_historyOpen = false; m_focusField = -1; }
            return;
        }
        if (!ctrl) return;
    }
    if (m_settingsOpen && !fieldFocused) {
        // the Settings window takes the keyboard: Esc or Enter closes it
        if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) m_settingsOpen = false;
        if (!ctrl) return;
    }
    if (ctrl) {
        if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD)) stepUiScale(+1);
        if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT)) stepUiScale(-1);
        if (IsKeyPressed(KEY_ZERO) || IsKeyPressed(KEY_KP_0)) setUiScale(0);
        if (IsKeyPressed(KEY_Z) && !shift && m_mode == Mode::Sketch && !m_linePts.empty()) { undoChainPoint(); return; }  // just the last point
        if (IsKeyPressed(KEY_Z)) { if (shift) redo(); else undo(); }
        if (IsKeyPressed(KEY_Y)) redo();
        if (IsKeyPressed(KEY_S)) saveDocument(shift);
        if (IsKeyPressed(KEY_O)) openDocument();
        if (IsKeyPressed(KEY_N)) newDocument();
        if (IsKeyPressed(KEY_P)) toggleDataPanel();
        if (IsKeyPressed(KEY_E)) openExportDialog(0);
        if (IsKeyPressed(KEY_I) && !m_drawingWs && !m_renderWs) importFile();
        if (fieldFocused && (IsKeyPressed(KEY_A) || IsKeyPressed(KEY_C) || IsKeyPressed(KEY_X) || IsKeyPressed(KEY_V) || IsKeyPressed(KEY_D))) {
            // these belong to the number being typed, not to the shapes behind it
            if (IsKeyPressed(KEY_A)) m_fieldFresh = true;
            if (IsKeyPressed(KEY_C) || IsKeyPressed(KEY_X)) SetClipboardText(m_fieldBuf.c_str());
            if (IsKeyPressed(KEY_X)) { m_fieldBuf.clear(); m_fieldFresh = false; }
            if (IsKeyPressed(KEY_V))
                if (const char* clip = GetClipboardText())
                    for (const char* c = clip; *c && *c != '\n' && *c != '\r'; c++)
                        if ((unsigned char)*c < 128) m_chars.push_back(*c);
            return;
        }
        if (m_drawingWs || m_renderWs) return;  // the rest is about bodies and steps, which can't be seen here
        if (IsKeyPressed(KEY_B) && m_mode == Mode::Model) {  // Compute All
            dropBuild();
            m_buildMemory = makeBuildMemory();
            rebuild();
            const size_t bad = failedSteps().size();
            message(bad ? "Everything is built again. " + std::to_string(bad) + (bad > 1 ? " steps have" : " step has") + " an error" : std::string("Everything is built again"));
        }
        if (IsKeyPressed(KEY_A) && m_mode == Mode::Model) runContextPick(5032);
        if (IsKeyPressed(KEY_A) && m_mode == Mode::Sketch) runContextPick(5047);
        if (m_mode == Mode::Sketch && IsKeyPressed(KEY_C)) copyShape();
        if (m_mode == Mode::Sketch && IsKeyPressed(KEY_V)) startPaste();
        if (m_mode == Mode::Sketch && IsKeyPressed(KEY_D)) { copyShape(); startPaste(); }
        if (m_mode == Mode::Model && IsKeyPressed(KEY_C)) copyBodies();
        if (m_mode == Mode::Model && IsKeyPressed(KEY_V)) {
            if (m_bodyClip.empty()) message("Nothing copied yet: click a body and press Ctrl+C");
            else pasteBodies(m_bodyClip);
        }
        if (m_mode == Mode::Model && IsKeyPressed(KEY_D)) {
            if (m_selectedFeature >= 0) duplicateFeature(m_selectedFeature);
            else if (!m_selBodies.empty()) pasteBodies({m_selBodies.begin(), m_selBodies.end()});
            else message("Nothing is selected. Click a body, or a step in the timeline, then press Ctrl+D.");
        }
        return;
    }

    bool enter = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER);
    if (enter && fieldFocused && m_help.frame >= m_frame - 1 && m_help.field == m_focusField && m_help.sel >= 0) { takeHelp(m_help.sel); return; }  // the marked name
    bool esc   = IsKeyPressed(KEY_ESCAPE) || std::exchange(m_escape, false);  // (or Cancel in the right-click menu)

    if (m_drawingWs) {
        if (fieldFocused) {
            if (enter || esc) m_focusField = -1;
            return;
        }
        drawingKeys();
        return;
    }
    if (m_renderWs) {
        if (fieldFocused) {
            if (enter || esc) m_focusField = -1;
            return;
        }
        renderKeys();
        return;
    }

    // these two never type anything, so they also work in the middle of a number
    if (IsKeyPressed(KEY_F6)) fitView();
    if (IsKeyPressed(KEY_F1)) m_keysPanel = !m_keysPanel;

    if (m_mode == Mode::EditFeature) {
        if (esc && (m_loftAdding || m_drawPick)) m_loftAdding = m_drawPick = false;  // stop picking, keep the rest
        else if (enter) {
            m_closing = m_frame;
            if (const char* why = cantFinish(); why[0]) message(why);
            else finishFeature(true);
        }
        else if (esc) finishFeature(false);
        return;
    }
    if (fieldFocused) {
        // A click on a dimension opens its number. Nothing typed yet, so Del is for the dimension itself, as the panel says.
        if (IsKeyPressed(KEY_DELETE) && m_mode == Mode::Sketch && m_fieldFresh && m_selRule >= 0 && !CheckCollisionPointRec(GetMousePosition(), m_dialogRect)) { deleteRule(m_selRule); return; }
        if (nextDimension()) return;
        if (enter && !m_fieldBad.empty()) message(m_fieldBad);
        else if (enter || esc) {
            if (m_focusField == 98) m_bodyPanel = false;  // F2 on a body: the new name is in, so the panel has done its job
            const bool move = enter && m_focusField >= 9210 && m_focusField <= 9213 && m_mode == Mode::Sketch && m_tool == SketchTool::Move;
            m_focusField = -1;
            if (move) applySketchMove();
        }
        return;
    }

    bool drawing = m_mode == Mode::Sketch && (m_started || !m_linePts.empty());
    if (drawing) {
        // Typed dimensions while drawing
        // The first letter of one of your parameters starts its name, like in Fusion. (A and L switch between arcs and lines.)
        const bool lines = m_tool == SketchTool::Line || m_tool == SketchTool::Arc;
        auto startsName = [&](int ch) {
            const int low = std::tolower(ch);
            if (!std::isalpha(ch) || (lines && (low == 'a' || low == 'l'))) return false;
            return std::any_of(m_doc.params.begin(), m_doc.params.end(), [&](const Param& p) { return !p.name.empty() && std::tolower((unsigned char)p.name[0]) == low; });
        };
        for (int ch : m_chars) {
            std::string& f = m_fields[m_activeField];
            if (ch >= '0' && ch <= '9') f += (char)ch;
            else if (ch < 128 && (f.empty() ? ch == '=' || ch == '(' || startsName(ch) : std::isalnum(ch) || std::strchr(" _+-*/^();\"", ch) || (ch == '.' && f.find_first_not_of("0123456789.-") != std::string::npos))) f += (char)ch;  // a formula
            else if ((ch == '.' || ch == ',') && f.find('.') == std::string::npos) f += '.';
            else if (ch == '-' && f.empty()) f += '-';
        }
        const bool writing = !m_fields[m_activeField].empty();  // letters belong to the formula then
        if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && writing)
            m_fields[m_activeField].pop_back();
        if (IsKeyPressed(KEY_TAB) && (m_tool == SketchTool::Line || m_tool == SketchTool::Rect || m_tool == SketchTool::RectCenter || (slotTool() && m_tool != SketchTool::SlotArc) || m_tool == SketchTool::Polygon || m_tool == SketchTool::Ellipse)) m_activeField = 1 - m_activeField;
        if (!writing && (m_tool == SketchTool::Line || m_tool == SketchTool::Arc)) {
            // Switch between straight and curved without breaking the chain.
            if (IsKeyPressed(KEY_A)) setSketchTool(SketchTool::Arc);
            if (IsKeyPressed(KEY_L)) setSketchTool(SketchTool::Line);
        }
        if (enter) sketchCommit(true);
        else if (esc) sketchCancel();
        // another tool: like in Fusion the lines drawn so far stay, and a shape with only its first point goes
        else if (writing || sketchToolKey()) {}
        else if (!shift && IsKeyPressed(KEY_S)) openCommandSearch(true, true);
        else if (!shift && IsKeyPressed(KEY_E)) { sketchCancel(); startFeature(FeatureType::Extrude); }
        return;
    }

    if (esc && m_colorPicker) { m_colorPicker = false; return; }
    if (esc && m_partDrag.live) { endPartDrag(false); return; }
    if (esc) {
        if (m_mode == Mode::Sketch) {
            // one step back at a time; like in Fusion it never leaves the sketch (Enter or the green tick does)
            if (m_tool == SketchTool::Rule && !m_rulePicks.empty()) m_rulePicks.clear();
            else if (m_tool == SketchTool::Move && m_mvFrom) m_mvFrom = false;
            else if (m_tool == SketchTool::Fillet && m_filletFirst >= 0) m_filletFirst = -1;
            else if (m_tool == SketchTool::TanCircle && !m_tanLines.empty()) sketchCancel();
            else if (m_tool != SketchTool::Select || m_sketchWait != SketchWait::None) setSketchTool(SketchTool::Select);
            else { clearPicked(); m_selRule = m_showFree = -1; }
        } else if (m_mode == Mode::Model && m_stressOpen && m_stressPick) {
            m_stressPick = 0;
        } else if (m_mode == Mode::Model) {
            m_selectedFeature = -1;
            m_bodyPanel = false;
            m_selBodies.clear();
        } else {
            const int back = m_mode == Mode::Measure ? std::exchange(m_measureSketch, -1) : -1;
            const ViewBack view = m_viewBack;
            m_viewBack.on = false;
            enterModel();
            if (back >= 0 && m_doc.find(back)) { editSketch(back); m_tool = SketchTool::Select; m_viewBack = view; }
        }
        return;
    }
    // The letters are Fusion's. What Fusion has no letter for, and used to have one here, is on Shift + that letter.
    auto key = [&](int k) { return !shift && IsKeyPressed(k); };
    auto shifted = [&](int k) { return shift && IsKeyPressed(k); };
    // A number typed while a dimension follows the mouse: it goes down there, with that number.
    if (m_mode == Mode::Sketch && m_tool == SketchTool::Rule && !m_rulePicks.empty() && typeDimension()) return;
    if (IsKeyPressed(KEY_ZERO) || IsKeyPressed(KEY_KP_0)) setStandardView(0, true);
    if (IsKeyPressed(KEY_ONE) || IsKeyPressed(KEY_KP_1)) setStandardView(1);
    if (IsKeyPressed(KEY_TWO) || IsKeyPressed(KEY_KP_2)) setStandardView(2);
    if (IsKeyPressed(KEY_THREE) || IsKeyPressed(KEY_KP_3)) setStandardView(3);

    if (m_mode == Mode::Sketch) {
        sketchToolKey();
        if ((IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE)) && m_selRule >= 0) deleteRule(m_selRule);
        else if (IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE)) deleteSelectedShape();
        if (enter && m_tool == SketchTool::Rule) ruleClick(true);
        else if (enter && m_tool == SketchTool::Pattern) applySketchPattern();
        else if (enter && m_tool == SketchTool::Move) applySketchMove();
        else if (enter && m_tool == SketchTool::Honeycomb) applyHoneycomb();
        else if (enter && (m_tool != SketchTool::Select || m_sketchWait != SketchWait::None)) setSketchTool(SketchTool::Select);  // the tool is done, not the sketch
        else if (enter) finishSketch();
    } else {
        if ((IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE)) && m_mode == Mode::Model) deleteSelected();
        if (IsKeyPressed(KEY_F2) && m_mode == Mode::Model) { renameSelected(); return; }
        if (enter && m_mode == Mode::Model && m_selectedFeature >= 0) editFeature(m_selectedFeature);
    }
    if (key(KEY_S)) { openCommandSearch(true, true); return; }
    if (key(KEY_K)) { startSketch(); toolUsed(40); }
    if (key(KEY_E)) { startFeature(FeatureType::Extrude); toolUsed(41); }
    if (shifted(KEY_V)) { startFeature(FeatureType::Revolve); toolUsed(42); }
    if (key(KEY_H)) { startFeature(FeatureType::Hole); toolUsed(54); }
    if (key(KEY_Q)) { startPressPull(); toolUsed(71); }
    if (key(KEY_I)) { startMeasure(); toolUsed(45); return; }
    if (m_mode != Mode::Sketch) {
        if (key(KEY_M)) { startMove(); toolUsed(56); }
        if (key(KEY_J)) { startJoint(); toolUsed(60); }
        if (shifted(KEY_J)) { startJoint(1, true); toolUsed(9404); }
        if (key(KEY_F)) { m_designTab = 0; m_menuPick = 49; }  // as if the button was clicked
        if (key(KEY_A)) { m_designTab = 0; m_menuPick = 47; }
    }
    if (m_mode == Mode::Model) {
        if (key(KEY_V)) {
            const Feature* f = m_doc.find(m_selectedFeature);
            const bool can = !m_selBodies.empty() || (f && (f->type == FeatureType::Sketch || f->type == FeatureType::Construct));
            if (!can && !m_hiddenBodies.empty()) {
                m_hiddenBodies.clear();
                message("All bodies are shown again");
            } else if (can) toggleShown();
            else message("V hides or shows a body, a sketch or a construction plane: select one first. Revolve is on Shift+V");
        }
        // drawing tools without a sketch: first where it goes, then draw
        if (key(KEY_L)) startSketch(SketchTool::Line);
        if (key(KEY_R)) startSketch(SketchTool::Rect);
        if (key(KEY_C)) startSketch(SketchTool::Circle);
        if (key(KEY_D)) {  // the picked sketch opens for it
            const Feature* f = m_doc.find(m_selectedFeature);
            if (f && f->type == FeatureType::Sketch) { editFeature(f->id); startRuleTool(RkDimension); }
            else message("D puts a dimension in a sketch. Double-click a sketch to open it, or press K for a new one. To measure the part: I");
        }
        if (shifted(KEY_A)) { startCopy(FeatureType::Pattern); toolUsed(43); }
        if (shifted(KEY_I)) { startCopy(FeatureType::Mirror); toolUsed(44); }
    }
}

void App::frame() {
    ui::updateScale();  // window may have been resized, maximized or moved to another monitor
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_presses++;
    tendBuild();
    if (m_rebuildAt > 0 && (GetTime() > m_rebuildAt || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_TAB) || IsKeyPressed(KEY_ESCAPE) ||
                            IsKeyDown(KEY_LEFT_CONTROL) || IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))) {
        m_typedFrame = -1;
        m_typedLate = true;
        if (GetTime() > m_rebuildAt) rebuildSoon();
        else rebuild();
        m_typedLate = false;
    }
    runLater();
    dropEmptyConstruct();
    if (m_runToEnd >= 0 && m_frame >= m_runToEndFrame) {
        int id = m_runToEnd;
        m_runToEnd = -1;
        if (m_doc.find(id)) {
            beginChange();
            Feature* f = m_doc.find(id);
            f->runToEnd = true;
            m_dirty = true;
            rebuild();
            f = m_doc.find(id);
            const int at = m_doc.indexOf(id);
            const bool failed = at < (int)m_build.errors.size() && !m_build.errors[at].empty();
            if (f) message(f->name + (failed ? ": " + m_build.errors[at] : " is done"));
        }
    }
    takeDroppedFiles();
    kDataW = m_dataOpen && !m_home && !m_drawingWs && !m_renderWs ? 330 : 0;
    applyLayout();
    ui::setViewShift(kDataW / 2.0f);
    m_chars.clear();
    for (int ch = GetCharPressed(); ch != 0; ch = GetCharPressed()) m_chars.push_back(ch);
    m_chars.insert(m_chars.end(), m_monkeyChars.begin(), m_monkeyChars.end());
    m_monkeyChars.clear();
    m_mouseUsed = m_formulaPick = false;
    m_fieldOrderWas = std::move(m_fieldOrder);
    m_fieldOrder.clear();
    if (m_focusField < 0) m_fieldBad.clear();
    checkPicks();

    // If something we were editing vanished (undo, delete), go back to normal.
    if (m_mode == Mode::Sketch && !currentSketch()) enterModel();
    if (m_mode == Mode::EditFeature && !m_doc.find(m_featureId)) enterModel();
    if (m_selectedFeature >= 0 && !m_doc.find(m_selectedFeature)) m_selectedFeature = -1;

    if (m_home) {  // the design waits behind the home screen
        handleShortcuts();
        draw();
        return;
    }
    if (m_builtUpTo != buildLimit()) rebuildSoon();
    updateMotion(GetFrameTime());
    if (m_mode != Mode::EditFeature) checkComponents(false);  // a linked part's file changed?

    bool inView = mouseInViewport();
    m_orbit.setEnabled(inView);
    m_orbit.setZoomPoint(inView && GetMouseWheelMove() != 0 ? std::optional<Vector3>(zoomPoint()) : std::nullopt);
    m_orbit.update();

    m_mouseOnPlane = false;
    if (Feature* sk = currentSketch()) {
        Vector2 raw;
        Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
        if (sk->plane.intersect(ray, raw)) {
            m_mouseOnPlane = true;
            m_mouseRaw2D = raw;
            if (!m_dragging) updateAim(*sk, raw);
            else m_mouse2D = raw;
        }
    }

    updateSketchDrag();  // points, lines and shapes dragged in a sketch
    updateLabelDrag();
    updateArcHold();
    updateTrimHold();

    handleShortcuts();
    updateHover();
    updateRuleHover();
    updateRuleEdit();
    // Dragging the extrude arrow
    bool onArrow = updateToolDrag(inView);
    if (m_mode == Mode::EditFeature && toolOpen() == ToolKind::None) {
        Vector2 tip, handle, dir;
        float ppm;
        bool shown = dragArrow(tip, handle, dir, ppm);
        Feature* f = m_doc.find(m_featureId);
        const char* key = "";
        if (m_arrowDrag && (!shown || !f || !IsMouseButtonDown(MOUSE_BUTTON_LEFT))) {
            m_arrowDrag = false;
            if (f) focusMainField(*f);  // let go: the number is ready to be typed over
        }
        Rectangle box;
        if (f && inView && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && arrowBox(box) && CheckCollisionPointRec(GetMousePosition(), box)) {
            focusMainField(*f);  // the number in the view is the main field of the dialog
            onArrow = true;
        }
        if (shown && f && !onArrow && !m_arrowDrag && inView && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
            Vector2Distance(GetMousePosition(), handle) < 16) {
            beginChange();
            m_arrowStartDist = arrowValue(*f, key);
            f->exprs.erase(key);  // dragging replaces a formula with a plain number
            m_arrowDrag = true;
            m_focusField = -1;  // the typed field would fight the drag
            m_arrowStartMouse = GetMousePosition();
            onArrow = true;
        }
        if (m_arrowDrag && f) {
            float along = Vector2DotProduct(Vector2Subtract(GetMousePosition(), m_arrowStartMouse), dir) / ppm;
            float step = IsKeyDown(KEY_LEFT_SHIFT) ? 0.1f : 0.5f;  // Shift: fine steps
            float sign = f->symmetric && m_arrowStartDist < 0 ? -1.0f : 1.0f;
            float d = std::round((m_arrowStartDist + sign * along) / step) * step;
            if (std::fabs(d) < step) d = d < 0 ? -step : step;
            if (f->type == FeatureType::EdgeFillet || f->type == FeatureType::Flange) d = std::max(d, step);
            float& value = arrowValue(*f, key);
            if (d != value) {
                value = d;
                m_dirty = true;
                rebuildSoon();
            }
            onArrow = true;
        }
    } else {
        m_arrowDrag = false;
    }
    if (inView && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !onArrow)
        if (const std::string name = dimensionUnderMouse(); !name.empty()) {  // "20 + " and then a click on a dimension: its name
            m_fieldBuf += name;
            m_caretBack = 0;
            m_formulaPick = onArrow = true;
        }
    if (inView && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !onArrow) {
        if (m_focusField >= 0 && m_mode != Mode::EditFeature) m_focusField = -1;
        if (m_mode == Mode::EditFeature && m_focusField >= 0) m_focusFrame = m_frame;  // a click in the view doesn't take the number box away: carry on typing
        if (m_renderWs) renderClick();  // picks bodies for materials
        else handleViewportClick();
    }
    if (m_boxPending) updateBoxSelect();
    if (inView && IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) {  // the wheel clicked twice: fit, like in Fusion
        const Vector2 m = GetMousePosition();
        const bool again = GetTime() - m_middleTime < 0.4 && Vector2Distance(m, m_middleAt) < 5;
        m_middleTime = again ? -1 : GetTime();
        m_middleAt   = m;
        if (again && m_drawingWs) m_dwgZoom = 0;
        else if (again) fitView();
    }
    updatePartDrag();
    updateClashes();
    // Right button: dragging orbits the view, a click without moving opens the menu
    if (inView && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        m_rightArmed = true;
        m_rightMoved = false;
        m_rightDown = GetMousePosition();
    }
    if (m_rightArmed) {
        if (Vector2Distance(GetMousePosition(), m_rightDown) > 4) m_rightMoved = true;
        if (!IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            m_rightArmed = false;
            if (!m_rightMoved && !m_drawingWs) {
                if (m_mode == Mode::Model) {
                    // right-clicking a body picks it first (unless it is already in the selection)
                    int b = bodyHere();
                    bool onEdge = false;
                    updateOver();
                    if (m_overSketch >= 0 && !(m_selBodies.count(b) && m_picks.empty())) {  // a closed area of a sketch
                        b = -1;
                        const std::vector<int> areas = pickedAreas();
                        if (m_selectedFeature != m_overSketch || std::find(areas.begin(), areas.end(), m_overArea) == areas.end()) {
                            m_partClickTime = -1;
                            areaClick(m_overSketch, m_overArea, false);
                        }
                        m_partClickTime = -1;
                    }
                    if (b >= 0 && !(m_selBodies.count(b) && m_picks.empty())) {  // (a whole body that is selected stays so)
                        PartPick p;
                        const Component* comp = m_doc.componentOf(b);
                        if (comp && comp->inserted) {  // its shape can't be changed here: the menu is about the whole of it
                            dropPicks();
                            selectPart(b, false);
                        } else if (pickUnderMouse(p)) {
                            onEdge = !p.edges.empty();
                            if (!pickedAlready(p)) pick(p, false);
                        } else if (!m_selBodies.count(b)) selectPart(b, false);
                    }
                    if (b >= 0) m_selectedFeature = -1;  // (on empty space the selection stays: the menu is for it)
                    const TriangleHit hit = b >= 0 ? hitPart(m_build, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly()) : TriangleHit{};
                    m_ctxOnFace = b >= 0 && hit && !onEdge;
                    if (m_ctxOnFace) m_ctxFace = {hit.point, hit.point, m_build.tris[hit.tri].normal, {0, 0, 0}, false};
                    m_ctxTri = hit.tri;
                    m_ctxFlat = false;
                    if (m_ctxOnFace) {
                        if (!facesReady()) {
                            const bool back = m_rollback >= 0 && m_rollback < (int)m_doc.features.size();
                            m_edgeBuild = buildModelBefore(m_doc, back ? m_doc.features[m_rollback].id : -1, buildMemory());
                        }
                        const TriangleHit on = hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly());
                        m_ctxFlat = on && flatFace(on.tri);
                    }
                    if (int c = pickConstruct(7, b >= 0); c >= 0) { m_selectedFeature = c; m_selBodies.clear(); }
                } else if (m_mode == Mode::Sketch && m_tool == SketchTool::Select && m_hoverPart.shape >= 0 && m_hoverRule < 0 &&
                           !(pickedShapes().size() > 1 && pickedShapes().count(m_hoverPart.shape))) {
                    pickPart(m_hoverPart, false);
                }
                openContextMenu();
            }
        }
    }
    if (m_drawingWs && m_modal == Modal::None) drawingInput();
    // (read before draw(): the end of the frame, inside it, reads the next frame's input)
    bool leftPressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    draw();
    // A panel over the 3D view (motion study sliders, exploded view, section...) took this click:
    // it must not start a box selection or select what is behind the panel.
    if (m_mouseUsed && leftPressed) m_boxPending = m_boxSel = false;
}

// ---------------------------------------------------------------------------
// Updates: the updater works in the background; here we only tell the user what it found.
// ---------------------------------------------------------------------------
void App::updateUpdater() {
    upd::State s = m_updater.state();
    if (s == m_updateSeen) return;
    m_updateSeen = s;
    upd::Release r = m_updater.release();
    if (s == upd::State::Available)
        message("ParametricCAD " + r.tag + " is out. Click Update at the top right (or Settings > Updates).");
    else if (s == upd::State::Ready)
        message(r.tag + " is downloaded. Restart to use it: Settings > Updates > Restart now.");
    else if (s == upd::State::Failed && m_settingsOpen && m_settingsTab == 4)
        message("Update: " + m_updater.error());
}

void App::restartForUpdate() {
    if (m_updater.state() != upd::State::Ready) return;
    guardAllTabs([this] {
        if (m_updater.installAndRestart(openFiles())) m_quitRequested = true;
        else message("Update: " + m_updater.error());
    });
}
