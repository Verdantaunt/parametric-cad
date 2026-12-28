#pragma once
// The application: modes, tools, input handling and the user interface.

#include "EdgeLines.h"
#include "Construct.h"
#include "Document.h"
#include "Drawing.h"
#include "DrawTemplates.h"
#include "SheetMetal.h"
#include "Expr.h"
#include "Measure.h"
#include "Modeler.h"
#include "Motion.h"
#include "PartEdges.h"
#include "Pick.h"
#include "Printing.h"
#include "StressStudy.h"
#include "ThreeMfExport.h"
#include "OrbitCamera.h"
#include <algorithm>
#include <optional>
#include "raylib.h"
#include "Ui.h"
#include "VersionStore.h"
#include "Updater.h"
#include "SketchSolver.h"
#include "SketchAuto.h"
#include "SketchSnap.h"
#include "SketchLines.h"
#include "Components.h"
#include "Library.h"
#include "Note.h"

#include <cstdint>
#include <functional>
#include <future>
#include <deque>
#include <random>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <array>
#include <vector>

// Screen layout (pixels). Some of these depend on the theme: see applyLayout().
constexpr int kAppBarH    = 36;   // dark bar: quick-access icons + file name
constexpr int kTabH       = 28;   // SOLID / SKETCH tabs
inline int    kRibbonH    = 64;   // grouped tool icons
inline int    kToolbarH   = kAppBarH + kTabH + kRibbonH;
constexpr int kRenameField = 9805;  // the name that is typed in a row of the browser
constexpr int kStripH     = 40;   // timeline strip at the bottom
constexpr int kStatusBarH = 24;
constexpr int kStatusH    = kStripH + kStatusBarH;
constexpr int kTimelineW  = 266;  // browser width
inline int    kDataW      = 0;    // width of the data panel when it is open (it pushes everything else right)
inline int    kViewLeft   = 0;    // left edge of the 3D view (the docked browser pushes it right)
inline int    kPanelLeft  = 0;    // where small panels start: right of the browser, docked or floating
// "1 shape", "3 shapes"
inline std::string counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
constexpr int kPanelW     = 300;  // floating dialog
constexpr float kFieldW   = 150;  // every box in a dialog is this wide, so they stand in one column
constexpr float kRowH     = 28;   // from one row of a dialog to the next
constexpr int kCubeSize   = 128;  // view cube

// Switch theme (colours + layout) at runtime.
void applyLayout();
int  loadThemeSetting();
int  loadUiScaleSetting();

// Can a tool be used right now? A tool that can't always says why: the reason is shown when you point at its grey icon.
// (There is no way to make one from a plain bool, so the compiler asks for the reason.)
struct Avail {
    bool        ok = true;
    std::string why;
    Avail() = default;
    Avail(bool usable, const char* reason) : ok(usable), why(usable ? "" : reason) {}
};

const char* jointKind(int motion);  // "rigid", "hinge"... for lists
ui::Icon    jointIcon(int motion);

// One entry of a toolbar drop-down menu.
// What stands in the timeline: a step, or the head of a group (which is all there is of a folded one)
struct StripCell { int step = -1, group = -1; int from = 0, to = 0; float x = 0, w = 31; };

struct MenuItem {
    int         id;
    ui::Icon    icon;
    std::string label, shortcut;
    bool        enabled, active;
    std::string why = {};  // greyed out: the reason, shown beside the menu
    bool        line = false;  // starts a new category: a line above it
    std::string tip = {};      // shown beside the menu: "Title\nmore lines"
};

// The solid part, ready for the GPU.
struct PartMesh {
    Model model{};
    Mesh  edges{};  // its sharp edges (EdgeLines.h), only for what is drawn in the main view
    bool  loaded = false;
};
void dropPart(PartMesh& part);  // frees it on the graphics card

bool hasOperation(FeatureType t);  // does a step of this kind add or cut (AppEveryday.cpp)
inline Color quiet() { return ColorLerp(ui::col::faint, ui::col::subtle, 0.55f); }  // small print that must still be readable
std::string whenShort(int64_t time);  // "5 min ago", "yesterday", "14 Dec" (AppHome.cpp)
void uploadPart(PartMesh& part, const std::vector<Triangle3>& tris, Shader shader);
void uploadEdgesOf(PartMesh& part, const BuildResult& r, int body);

enum class Mode {
    Model,        // looking at the part, timeline on the left
    PickPlane,    // choosing where a new sketch goes
    Sketch,       // drawing in a sketch
    Parameters,   // editing named numbers
    PickProfile,  // choosing the shape for a new extrude/revolve
    EditFeature,  // changing an extrude/revolve's numbers
    Measure,
};

// Command search (AppCommands.cpp): a tool found by name, and where its button lives
constexpr int kCtxSketch = 10, kCtxDrawing = 20;  // design tabs are 0..4
struct CmdEntry {
    int         id = 0;
    ui::Icon    icon = ui::Icon::Select;
    std::string label, tip, shortcut;
    int         ctx = 0;
    bool        enabled = true;
    std::string why;  // when it is not enabled
};

// The sketch rule tools (AppRules.cpp)
enum RuleKind { RkDimension, RkCoincident, RkTangent, RkParallel, RkPerpendicular, RkHorizVert, RkEqual,
                RkConcentric, RkMidpoint, RkSymmetric, RkFix, RkCollinear, RkCount };
// Their buttons (AppRules.cpp). tip: its name, what it does, and what to click. inList: only in the group's list.
struct ConstraintInfo { int id; ui::Icon icon; const char* name; const char* tip; const char* label; bool inList; };
const ConstraintInfo& constraintInfo(int kind);

enum class SketchTool { Select, Line, Arc, Rect, Circle, Slot, Polygon, Text, Project, Fillet, Mirror, Pattern, Dimension, Spline, Trim, Extend, Honeycomb, Circle3, RectCenter, Ellipse, Paste, Gear, Rule, Rect3, Circle2, ArcCentre, Intersect,
                        Point, MidLine, SlotOverall, SlotCentre, SlotArc, TanCircle, Break, Move, Offset };

// What of a sketch is under the mouse: a point, a line or circle, or a shape as a whole (its inside).
struct SketchPart {
    enum What { None, Point, Edge, Whole };
    int       shape = -1;
    int       what = None;
    SketchRef ref{};
};

std::string fmt(float v);  // a number as it is shown: at most two decimals (AppDraw.cpp)

bool drillsForward(const BuildResult& part, const SketchPlane& p, const Shape& circle);  // AppTools.cpp

namespace pt { struct Scene; }  // RenderTrace.h

class App {
public:
    App(int argc, char** argv);
    ~App();
    void run();

private:
    // ---- frame ----
    void frame();
    void handleShortcuts();
    bool sketchToolKey();
    bool nextDimension();
    void handleViewportClick();
    void updateHover();

    // ---- document changes ----
    void beginChange();
    void addFeature(const Feature& f);  // at the timeline marker (the end, unless rolled back)
    int  m_rollback = -1;               // timeline rolled back: only features before this index are built (-1 = all)
    // While a feature's dialog is open the part is shown as it was at that feature, without what comes after it.
    int  buildLimit() const;            // features from this index on are left out (-1 = everything is built)
    int  m_builtUpTo = -1;              // the limit m_build was made with
    void          tellLost();
    bool          m_lostWaits = false;  // told when the number being typed is done
    std::set<int> m_lostSeen;           // features whose lost edge or face the user has been told about
    // Before an export: asks first when a step that took too long is missing from the part. Then `again` is called.
    bool missingSteps(std::function<void()> again);
    void runToEnd(int id);              // let a step that was stopped take the time it needs
    int  m_runToEnd = -1, m_runToEndFrame = 0;
    bool m_exportAnyway = false;
    void needWholePart();               // before exports and studies: closes a dialog that hides later features
    // ---- timeline (AppTimeline.cpp) ----
    std::vector<StripCell> stripCells(int marker) const;  // x from the start of the strip
    std::vector<int> pickedSteps() const;   // the selected step, or all of them, in the order of the timeline
    std::set<int>    m_selSteps;            // several are selected (only when m_selectedFeature is one of them)
    float m_stripScroll = 0;
    int   m_stripSeen = -1, m_stripCount = -1;  // what was selected and how many there were: a new one is scrolled into view
    void  drawStripCell(const StripCell& c, float x0, float y, bool under, int marker);
    bool  pressStripCell(const StripCell& c, Vector2 m);  // true: something else is on the screen now
    void  leaveTool();                      // finishes the dialog or sketch that is open
    void  setMarker(int to);                // rolls the timeline back to right before step `to`, or forward again
    double m_playMarker = 0;                // the marker walks through the timeline: when it takes the next step (0 = it doesn't)
    void  nextProblem();                    // select the next step that has one
    void  switchSteps(const std::vector<int>& ids, bool off);
    void  groupSteps();
    int   m_ctxGroup = -1;                  // the group (id) whose menu is open
    void  runTimelinePick(int id);          // 9850 to 9899 of the right-click menu
    void  stepMenu();                       // the menu for several steps or for a group
    std::vector<int> m_dragSteps;  // the steps that the mouse went down on
    float m_dragStepX = 0;
    bool  m_dragStepOn = false; // they are on their way to another place
    int   m_dragStepTo = -1;    // before which step they would go, and why they can't
    std::string m_dragStepWhy;
    bool m_dragMarker = false;   // call before changing m_doc (records undo)
    void takeBack();            // the change that beginChange() began didn't work out
    static ui::Icon stepIcon(const Feature& f);
    void rebuild();
    void rebuildSoon();  // the same, but the program doesn't wait for it when it takes long: see AppRebuild.cpp for when that will do
    void keepSolid();
    void undo();
    void redo();
    void newDocument();
    void openDocument();
    void openPath(const std::string& path);   // open a .pcad file (from the dialog or the recent list)
    void openExample(int n);                  // a built-in example part, as a new unsaved design
    void rememberRecent(const std::string& path);
    std::vector<std::string> m_recent;        // last opened / saved files, newest first (recent.txt next to the exe)
    const Document& forFile();
    void saveDocument(bool saveAs);           // Ctrl+S: straight to the file; a new design asks for a name first
    bool saveTo(const std::string& path);
    // The open design is about to go away: ask about unsaved work first, then do it.
    void guardUnsaved(std::function<void()> then);
    void requestOpen(const std::string& path);
    std::string designName() const;           // "Robot arm", or "Untitled"
    void exportStl();
    void exportStlPerBody(const std::string& path = "");
    void exportVariants(const std::string& path = "");   // one STL per design-table variant
    void switchVariant(int index);
    std::string askExportFile(const char* description, const char* extension, const std::string& name);
    void export3mf();
    void exportPicture();                          // asks for a file, the picture is made at the next frame
    bool renderPicture(const std::string& path);   // the part as it is in view, without the panels, as PNG
    Image renderView(int w, int h);                // the 3D view alone, rendered at 2x and shrunk to w x h
    void exportTurntable();                        // asks for a file: an animated GIF of the part spinning
    bool renderTurntable(const std::string& path);
    std::string m_turntablePending;
    void importSvg(const std::string& path);
    void tracePicture(const std::string& path);  // outlines of the dark parts of a picture, into the open sketch
    void exportDxf(const std::string& path);
    void chooseFont(int shapeId, const std::string& path = "");  // a .ttf/.otf for a text shape
    std::vector<MfBody> mfBodies() const;

    // ---- modes ----
    void enterModel();
    void startSketch(SketchTool first = SketchTool::Select);  // first: the tool to draw with
    void createSketch(const SketchPlane& plane, const std::string& planeName, int conId = -1);
    void startReplaceSketch(int id);         // pick a new plane or face for a sketch that exists
    void placeSketch(const SketchPlane& plane, const std::string& planeName, int conId = -1);  // the plane is picked: new sketch, or that one
    void dropLostPicks(Feature& f);          // forget picked edges / faces that are gone from the part
    void panelLostPicks(Feature& f);
    void editSketch(int featureId);
    void finishSketch();
    void openSketch(int id);  // editSketch, seen straight on. The view goes back when the sketch is finished
    struct ViewBack { bool on = false; Vector3 target{0, 0, 0}; float yaw = 0, pitch = 0, distance = 0; float inYaw = 0, inPitch = 0; } m_viewBack;
    void startFeature(FeatureType type);
    void startCopy(FeatureType type);  // pattern / mirror of the selected feature
    static bool copiesAlone(FeatureType t);  // can Pattern and Mirror copy just that step?
    void setStandardView(int which, bool fit = false);   // 0 iso, 1 front, 2 top, 3 right
    void createFeature(int sketchId, int shapeId);
    void editFeature(int featureId);
    void beginEdit(bool isNew);
    void showVersion(Document next);
    void finishFeature(bool keep);
    void deleteFeature(int featureId);
    void removeBodies();    // the selected ones, as a step in the timeline
    void deleteSelected();  // the Del key in the model: a feature, a component or bodies
    std::string bodyNames(const std::vector<int>& bodies) const;  // "Body1" or "3 bodies"
    void duplicateFeature(int featureId);  // a copy right after it (with its own copy of the sketch it uses)
    void moveFeature(int featureId, int dir);  // one step earlier (-1) or later (+1) in the timeline
    void moveFeatureTo(int id, int to);
    void moveStepsTo(const std::vector<int>& ids, int gap);
    void deleteSteps(const std::vector<int>& ids);
    void setSketchTool(SketchTool t);

    // ---- sketch drawing ----
    void    sketchClick();
    void    sketchCommit(bool fromEnter);
    void    sketchCancel();
    Vector2 sketchPoint();  // where the next point would go (snap + typed length)
    float   pendingBulge(Vector2 p) const;  // arc for the next segment of the line/arc chain
    Polygon2 chainPreview(Vector2 p) const; // the chain so far plus the segment to p
    int     thinArea(const Feature& sketch, Vector2 p, int under) const;
    int     pickShape(const Feature& sketch, Vector2 p, bool profilesOnly = false) const;
    int     pickLine(const Feature& sketch, Vector2 p) const;  // the open line within a few pixels, or -1
    bool           picksLoft() const;
    void    deleteSelectedShape();
    Feature* currentSketch();

    // ---- helpers ----
    bool  mouseInViewport() const;
    bool  onViewTools(Vector2 m) const;
    bool browserHit(Vector2 m) const;  // on the browser? (floating: only its header and row labels count)
    bool  panelVisible() const;
    float floatRight() const;  // where floating cards end: the edge of the view, or beside the dialog
    Rectangle cubeRect() const;  // where the view cube sits (left of the dialog when one is open)
    float pixelSize() const;
    float typed(int field, bool& has) const;
    bool    typedValue(const std::string& s, float& v, std::string& why) const;  // of what stands in one of those boxes
    void    keepFormula(SketchRule& r) const;
    void  message(const std::string& text);
    void  lookAt(const SketchPlane& plane);
    bool allInView() const;  // the whole part is on the screen
    void  fitView();
    Vector2 sidePanel(float w, bool alone);  // where a window beside the view goes: at the right under the view cube. Not `alone`: at the left while the stress or motion study is there
    float freeRight(bool dialog) const;      // where the free part of the view ends: the nearest of the windows at the right
    void  makeRoom();                        // slides the part out from under them
    void  centreFree();                      // the middle of the view goes to the middle of the free part
    bool  pickPart(Vector3& point, Vector3& normal, float& distance, int* tri = nullptr) const;  // tri: which triangle of m_build
    bool  pickProfileUnderMouse(int& sketchId, int& shapeId) const;
    void  updateTitle();

    // ---- drawing (AppDraw.cpp) ----
    void draw();
    void drawGrid(const SketchPlane& plane, float extent, bool sketchGrid) const;
    void drawSketch(const Feature& sketch, bool active) const;
    void drawCanvas(const Feature& sketch, bool active) const;
    void setCanvas(const std::string& path);   // put a picture on the open sketch to trace over
    struct CanvasTex { std::optional<Shared<std::string>> data; Texture2D tex{}; };
    mutable std::map<int, CanvasTex> m_canvasTex;  // sketch id -> its picture, loaded once
    struct RegionFill { size_t print = 0; int shape = 0; std::vector<Vector2> tris; std::vector<Polygon2> loops; };
    struct ThinAreas { size_t print = 0; struct Area { int id = 0; float width = 0; std::vector<Polygon2> loops; }; std::vector<Area> areas; };
    mutable std::vector<ThinAreas> m_thinAreas;    // the areas of the sketches picked in lately, see thinArea
    mutable std::vector<RegionFill> m_regionFills;  // areas coloured lately, ready to draw
    void drawRegionFill(const Feature& sketch, int shapeId, Color c) const;
    mutable size_t           m_lineAreasPrint = 0;
    mutable std::vector<int> m_lineAreas;
    const std::vector<int>& areasOfLines(const Feature& sketch) const;
    void drawPart() const;
    void drawOriginPlanes() const;
    void drawLabel(Vector3 at, const std::string& text) const;
    // Editing an extrude, press pull or fillet: an arrow in the view to drag its main number. Screen points of the
    // end and the handle, the screen direction of growing, and pixels per mm along it. false when it can't be shown.
    bool dragArrow(Vector2& tip, Vector2& handle, Vector2& dir, float& pxPerMm) const;
    // ... and that number, with the name its formula is stored under
    static float& arrowValue(Feature& f, const char*& key);
    // In the view (AppCanvas.cpp): the number beside the arrow, sizes beside what is being drawn, what a feature made
    bool arrowBox(Rectangle& r) const;
    void drawArrow();
    void valueBox(Rectangle r, const std::string& value, const char* unit, bool focused, bool selected) const;
    mutable std::vector<Rectangle> m_valueBoxes;  // drawn this frame: a message keeps off them
    void drawSketchSizes();
    void drawFeatureFaces() const;
    void drawBodyGhost() const;
    void drawSelectionInfo() const;
    void drawSketchMarks(const Feature& sk) const;  // points of the shapes, numbers along the axes
    void drawSizeLine(const SketchPlane& p, Vector2 a, Vector2 b, Vector2 out, const std::string& label) const;
    std::string selectionInfo() const;
    void toggleShown();                 // V: hide or show what is selected
    int  m_stripHover = -1;             // the feature under the mouse in the timeline
    int  m_browserBody = -1;            // the body under the mouse in the browser
    int  m_browserCon  = -1;            // ... or this construction plane, axis or point
    bool  m_arrowDrag = false;
    float m_arrowStartDist = 0;
    Vector2 m_arrowStartMouse{};
    void drawInProgress();
    void drawToolbar();
    void drawTimeline();     // browser (left)
    void drawTimelineStrip();
    void drawProperties();   // floating dialog
    void drawPropertiesBody(float x);
    void drawStatus();
    void drawMeasure();
    void drawViewCube();
    void updateViewCube(const Camera3D& cam, Rectangle area);  // hover, click and drag
    void drawTooltip();
    bool iconButton(int id, Rectangle r, int icon, const char* label, const char* tip, bool active = false,
                    const Avail& on = {});
    void setTip(int id, Rectangle r, const char* title, const char* body, const std::string& why = "");
    Avail needPart() const;       // what a tool needs, and what to do when it isn't there
    Avail needTwoBodies() const;

    // ---- immediate-mode widgets (AppDraw.cpp) ----
    bool button(Rectangle r, const char* label, bool active = false, bool enabled = true);
    bool closeButton(Rectangle r, bool enabled = true);
    bool numberField(int id, Rectangle r, float& value);
    bool textField(int id, Rectangle r, std::string& value, float indent = 0);
    bool panelTextField(int id, const char* label, std::string& value);
    void offsetSelectedShape();
    void polylineConstraints(Shape& s);
    void    startEdgeFillet(bool chamfer);
    bool    editingMirror() const;
    bool    isRoundEdge(int seg) const;  // this edge of m_edgeBuild is a circle, or a part of one
    int     edgeOfRound(int tri);    // a round edge of this round face of m_edgeBuild, -1 = it isn't round
    bool    editingPattern() const;  // in a line or a circle: an edge says which way
    bool    inThinFace(int edge) const;
    int     edgeUnderMouse(float reach = 9) const;  // of m_edgeBuild, -1 = none
    EdgeRef edgeChain(int seg) const;         // the whole straight edge a picked segment belongs to
    // The edge a click picks: one straight edge, or every piece of a smooth (curved or tangent) edge.
    std::vector<EdgeRef> edgePick(int seg) const;
    std::vector<EdgeRef> faceEdges(int tri) const;  // every edge around the flat face of triangle `tri` (fillet: click a face)
    bool    editingEdges() const;
    void    startBodyShell();
    void    startMove(const std::vector<int>& copyOf = {});  // copyOf: put copies of these beside them instead
    void    startCombine();
    void    importFile(const std::string& given = "");   // any kind of file the program can read, into the open design
    static bool canImport(const std::string& path);
    void    startImport(const std::string& given = "");
    bool    insertMesh(const std::string& path, bool ownTab = false);  // STL, 3MF or OBJ, repaired on the way in (AppImport.cpp)
    void    openMesh(const std::string& path);                         // as a new design in its own tab
    void    meshPanel(Feature& f);                                     // the lines in the Import window that are about the mesh
    int     looseIn(const Feature& f);                                 // how many separate pieces its mesh has
    void    separatePieces(int featureId);                             // each of them becomes a body of its own
    // STEP files (AppStep.cpp)
    void    startStep(const std::string& given = "");  // into the open design
    void    openStep(const std::string& path);         // as a new design in its own tab
    bool    insertStep(const std::string& path, bool ownTab = false);
    bool    writeStep(const std::string& path, const std::set<int>& bodies, step::WriteReport& rep, std::string& error);
    void    exportStep(const std::string& path, const std::set<int>& bodies);
    void    startSplitScale(FeatureType type);
    // Emboss, web, split and replace face, bounding solid, and the picking of a drawing for them (AppSolids.cpp)
    struct Drawn { int sketch = -1; std::vector<int> shapes; };
    const Feature* drawnTool() const;
    bool           pickingDrawing() const;
    bool           offersDrawing(const Feature& sketch) const;
    Drawn          takeDrawing(FeatureType type) const;
    void           useDrawing(Feature& f, int sketchId, std::vector<int> shapes);
    void           webWay();
    bool           solidPicks() const;
    void           solidHover();
    void           solidClick();
    void           drawingClick();
    void           splitAnew(Feature& f);
    void           splitWith(Feature& f, int what);
    void           splitMiddle(Feature& f);
    void           drawPickedDrawing();
    void           startSolidTool(FeatureType type, int kind = 0);  // web and bounding solid (2 = fill inside)
    const Feature* fillTool() const;    // the open Fill inside
    void           fillHover();
    void           fillClick();
    void           drawFill3D();
    void           drawLoftPoints();  // sketch points that a loft can begin or end in
    void           drawFillDialog(Feature* f);
    void           panelDrawing(Feature* f, const char* label);
    void           panelSplitWith(Feature* f);
    void           panelRails(Feature* f);
    void panelLoftEnds(Feature* f);
    void           panelTwoSizes(Feature* f);
    bool           drawSolidDialog(Feature* f);
    std::string    solidHint() const;
    std::string    solidSummary(const Feature& f) const;
    bool           m_drawPick = false;  // the slot for the drawing was clicked: the next click in the view is for it
    int            m_drawHid = -1;      // the sketch that this dialog hid
    void    startLayFlat();
    bool    editingLayFlat() const;
    // Press pull, delete face, draft and thicken, and how far an extrude goes (AppFaces.cpp)
    void           startPressPull();
    void           startFaceTool(FeatureType type, const EdgeRef* face = nullptr);  // face: already picked
    const Feature* faceTool() const;    // the one whose dialog is open
    bool           pickingEnd() const;  // the face where an extrude ends
    int            faceTri(const EdgeRef& e, int body) const;
    const std::set<int>& chainOf(int tri) const;  // the whole faces that a click on this triangle picks (tangent chain)
    int            wholeFace(int tri) const;  // its number in m_edgeBuild.triFace
    bool           flatFace(int tri) const;
    void           faceClick();
    void           drawPickedFaces();
    bool           drawFaceDialog(Feature* f);
    bool           roundPick(const Feature& f, float& before, float& after);
    void           panelExtent(Feature* f);
    std::string    faceSummary(const Feature& f) const;
    std::string    faceHint() const;
    bool                 m_pickOneFace = false;  // the next click picks the face that stays (draft), where the extrude ends, or where faces go (replace)
    const Triangle3*     m_pickedOf = nullptr;   // what m_pickedFaces was worked out for
    std::vector<EdgeRef> m_pickedKey;
    std::set<int>        m_pickedFaces;
    int                  m_pickedStay = -1;
    const Triangle3*     m_roundOf = nullptr;
    Vector3              m_roundAt{0, 0, 0};
    float                m_roundDia = 0;
    int                  m_ctxTri = -1;
    bool                 m_ctxFlat = false;
    bool                 m_ctxOnFace = false;    // the right-click menu was opened on this face
    EdgeRef              m_ctxFace;
    bool    pickingFace() const { return editingFaces() || editingJoint() || editingLayFlat() || faceTool() || pickingEnd(); }
    // Construction planes, axes and points (AppConstruct.cpp)
    void           startConstruct(ConKind k);
    void           openConstruct(int id);
    bool           editingConstruct() const;
    const ConGeom* conGeom(int id) const;  // where it is now (nullptr: not built)
    static ui::Icon conIcon(ConKind k);
    std::string    sketchOn(const Feature& sk) const;
    void           dropEmptyConstruct();
    std::set<int>  m_conEmpty;  // new ones that were left before anything was picked
    bool           conFilled(const Feature& f) const;
    Avail          conAvail(ConKind k) const;
    bool           conPlaneRect(const ConGeom& g, Vector3 corners[4]) const;
    void           conAxisEnds(const ConGeom& g, Vector3& a, Vector3& b) const;
    bool           conShown(const Feature& f) const;
    int            pickConstruct(int types, bool onlyLines, float* distance = nullptr) const;
    void           conUpdateHover();
    void           conPick(const ConRef& ref, const EdgeRef& edge);
    void           conClick();
    int            conWanted() const;
    void           conUse(int id);
    bool           canSketchOn(int id) const;  // a construction plane, while a place for a sketch is picked
    void           placeSketchOn(int id);
    bool           panelCon(Feature& f, const char* label, std::vector<std::string> options, int& value, int& conId, ConGeom::Type type);
    int            panelPick(const char* label, bool filled, bool active, bool lost, const char* shown = nullptr);  // 1: clicked, 2: its cross
    std::string    conHint() const;
    bool           drawConstructDialog(Feature* f);
    std::string    conSummary(const Feature& f) const;
    void           drawConGeom(const ConGeom& g, Color line, float fill, bool strong) const;
    void           drawConstruct3D();
    struct ConHover { ConRef ref; EdgeRef edge; std::string name; };
    struct ConBody { size_t first = 0; std::vector<con::Tri> tris; std::vector<std::array<int, 3>> next; };  // a body of m_edgeBuild
    struct ConMark { std::vector<Vector3> tris; std::vector<std::pair<Vector3, Vector3>> lines; std::vector<Vector3> points; };
    const ConBody& conBody(int body);
    bool           conRound(int tri, con::Round& out);
    ConMark        conMark(const ConRef& ref, const EdgeRef& edge);
    int            m_conSlot = 0;      // the selection that takes the clicks
    int            m_hoverCon = -1;    // a construction plane or axis under the mouse
    ConHover       m_conHover, m_conHoverMarkOf;
    ConMark        m_conHoverMark;
    int            m_conHoverMarkBuild = -1, m_conMarksOf = -1;  // the build they were worked out for
    std::vector<ConMark>   m_conMarks;
    std::map<int, ConBody> m_conBodies;
    // Hole, the basic shapes and Move/Copy: their dialogs, and what is dragged in the view (AppTools.cpp)
    enum class ToolKind { None, Hole, Shape, Move };
    struct ToolHandle {
        enum Kind { Arrow, Square, Ring, Dot } kind = Arrow;
        int       field = -1;            // the number it changes, by its field in the dialog
        int       axis = 0;              // move: 0 X, 1 Y, 2 Z
        Vector3   at{0, 0, 0}, dir{0, 1, 0};
        Vector2   a{}, tip{}, way{};     // on the screen: where it starts, its end or knob, and the way that grows the number
        float     perMm = 1, gain = 1;   // pixels along `way` for one mm (ring: one degree); how fast the number grows
        std::vector<Vector2> line;       // square: its corners. Ring: points along it
        Rectangle box{};                 // where its number is shown
        bool      boxed = false, angle = false;
        Color     color{};
    };
    struct ToolDrag {
        bool       live = false, moved = false;
        int        id = -1;
        ToolHandle h;
        Vector2    mouse{}, last{1e9f, 1e9f};
        Vector3    grab{0, 0, 0}, move{0, 0, 0}, turn{0, 0, 0};
        float      start = 0, deg = 0;
    };
    ToolKind       toolKind(const Feature& f) const;
    ToolKind       toolOpen() const;                   // of the open dialog
    void           openTool(int id);
    bool toolStays();
    float*         toolNumber(int field);
    float          shownNumber(const float& v) const { return shownFlipped(m_doc, &v) ? flipped(v) : v; }  // of the document, as the user sees it
    void           toolChanged(int field, float was);
    bool           toolField(int id, const char* label);
    void           focusNumber(int id, float& value);
    void           focusTool(int field = -1);          // -1: its main number
    const char*    toolUnfinished(const Feature& f) const;
    std::string    toolHint() const;
    void           toolHover();
    void           toolClick();
    float          pixelAt(Vector3 p) const;
    Rectangle      boxBeside(Vector2 at, Vector2 dir) const;
    std::vector<ToolHandle> toolHandles() const;
    float          handleGap(const ToolHandle& h, Vector2 mouse) const;
    bool           updateToolDrag(bool inView);
    void           dragTool();
    void           drawTool3D();
    void           drawToolOverlay();
    bool           drawToolDialog(Feature* f);
    int            panelIcons(const char* label, int tipId, const std::vector<ui::Icon>& icons, const std::vector<std::pair<const char*, const char*>>& tips, int value);
    bool           panelCheck(const char* label, bool& value);
    void           startHole();
    bool           holeSpot(const Feature& f, Vector3& at, Vector3& dir, SketchPlane& p, float* circle = nullptr, int which = -1) const;  // -1: the one that is picked
    void           dropHoleSketch(Feature& f);         // f is not where it was afterwards: find it again
    void           holeOnFace(int tri, Vector3 point);
    void           holeOnCircle(int sketchId, int shapeId);
    void           holeTo(Vector2 to);
    void           addHole(Vector2 at);
    void           dropHole(int k);                    // one of several
    void           holeEdgePick(int seg);
    float          holeReach(const Feature& f, Vector3 at, Vector3 dir) const;
    const std::vector<PartMesh>& beforeParts() const;  // m_edgeBuild, ready to draw
    void           dropBefore();
    void           drawHoleSection(Feature* f, float height);
    bool           drawHoleDialog(Feature* f);
    void           shapeOn(SketchPlane plane, const std::string& name, Vector3 at, int conId = -1);
    bool           drawShapeDialog(Feature* f);
    std::vector<int> movedBodies(const Feature& f) const;
    std::vector<int> moveResult(const Feature& f) const;
    void           setMoved(Feature& f, std::vector<int> bodies, bool copy);
    void           moveClick(int body);
    Vector3        movePivotNow(const Feature& f) const;
    void           setPivot(int kind, Vector3 point);
    void           findSpots(const BuildResult& b);
    bool           drawMoveDialog(Feature* f);
    ToolDrag       m_toolDrag;
    int            m_toolSlot = -1;        // the selection that takes the clicks. Hole: 0 face, 1 and 2 edges. Shape: 0 its place. Move: 2 the pivot
    int            m_toolActive = 0;       // move: the number that is shown beside its arrow or ring
    bool           m_holeCircle = false;   // the hole goes at a circle in a sketch
    bool           m_holeMany = false;     // a click on the face adds a hole
    int            m_holeActive = 0;       // of several: the one the distances and the arrow belong to
    bool           m_moveCleared = false;  // no body is picked (the feature still has the ones from before)
    int            m_moveType = 0;         // 0 free, 1 shift, 2 turn, 3 point to point
    bool           m_moreOpen = false;     // the rest of a dialog is folded out
    int            m_moreFor = -1;         // the step it was decided for
    struct { bool set = false; Vector3 at{0, 0, 0}; } m_ptp[2];
    std::vector<FacePoint> m_toolSpots;    // corners, middles and holes of the face under the mouse
    std::vector<int> m_toolSpotTris, m_toolFace, m_holeFace;
    int            m_toolSpot = -1, m_toolSpotBuild = -1, m_toolFaceOf = -1, m_toolFaceBuild = -1, m_holeFaceBuild = -1, m_holeReachBuild = -1;
    std::vector<PartEdge> m_holeRounds;   // the circles and arcs in the plane of the face, to put a hole in the middle of
    SketchPlane    m_holeRoundsOn;
    int            m_holeRoundsBuild = -1, m_holeRound = -1;  // m_holeRound: the one under the mouse
    void           roundUnderMouse(const SketchPlane& p, const TriangleHit& hit);
    size_t         m_holeRoundsFlat = 0;  // from this one on they lie below the face
    void           roundsBelow(const SketchPlane& p);
    void           holeOnRound();
    std::vector<float> m_holeReach;       // how far each hole goes, when it goes through
    std::vector<std::pair<int, Rectangle>> m_dimBoxes;  // the green numbers of a hole
    mutable std::vector<PartMesh> m_beforeParts;
    struct NumberShown { int id; float* value; std::string count; };  // (a count has no number, only its text)
    std::vector<NumberShown> m_numbersShown;  // the numbers of the dialog in order, for Tab
    void    startJoint(int motion = 0, bool asBuilt = false);  // 0 rigid, 1 turn, 2 slide, 3 hinge
    bool    editingJoint() const;
    int     currentBody() const;
    int     workBody() const;   // for a tool that works on one body: the selected one, or else currentBody()
    // ---- everyday help (AppEveryday.cpp) ----
    struct Operation { bool cut = false; int body = 0; };
    static std::optional<Operation> operationFor(const Document& doc, int id, const std::set<int>& hidden, BuildMemory* memory);  // new extrude, revolve...: New body, Join or Cut, by how it meets the part
    std::string operationName(const Feature& f) const;  // "new body", "join" or "cut"
    void    copyBodies();
    void    pasteBodies(const std::vector<int>& bodies);
    void    renameSelected();
    void    tellUndone(const char* what, const Document& older, const Document& newer);
    void    tellDeleted(const Document& before, const std::set<int>& failedBefore, const std::string& name, const std::set<int>& asked = {});
    std::set<int> failedSteps() const;
    std::string openingIn(const Feature& sketch) const;  // why a sketch has no closed area ("" = it has one)
    bool    threadOnRound(int tri, bool sayWhy = true);  // a thread on this round face of m_edgeBuild. False when it isn't one.
    static float coarsePitch(float diameter, bool hole);  // ISO coarse pitch for the nearest size; hole: for one drilled for a thread
    bool    pickFaceToPull();   // extrude: a face of the part instead of a sketch
    void    faceUnderExtrude(); // which one the mouse is on
    float   edgeRoom(const Feature& f);  // the biggest fillet or chamfer there is room for (0 = not known)
    int              m_autoOp = -1;          // the feature whose operation still follows the part (-1 = chosen by hand)
    int              m_throughOp = -1;       // the extrude that was made a cut by "Through all": another extent lets it follow the part again
    float            m_throughWas = 0;       // its distance before that
    bool             cutsNothing(const Feature& f);  // the open step is a cut that meets no part
    int              m_idleCutBuild = -1;    // m_buildCount that was asked at, and the answer
    bool             m_idleCut = false;
    SketchTool       m_firstTool = SketchTool::Select;
    bool m_edgeChain = true;                // fillet and chamfer: an edge takes along the ones it runs smoothly into
    bool m_faceChain = false;               // the face dialogs: the same for faces
    mutable std::set<int> m_chain;          // what chainOf found last, and for what
    mutable const Triangle3* m_chainBuild = nullptr;
    mutable int  m_chainFace = -1;
    mutable bool m_chainOn = false;
    Feature m_keptSketch;                   // the open sketch as it was at the last build (id -1: not known), see keepSolid
    size_t  m_keptPrint = 0;
    int     m_changes = 0;                  // counts beginChange()
    struct AreasBefore {                    // the open sketch and the areas picked in it, as they were before the change that is going on
        int     change = -1;
        Feature sketch;
        std::map<int, std::pair<int, std::vector<int>>> of;  // by feature id: shapeId, moreShapes
    } m_areasBefore;
    bool    m_meantAsHoles = false;         // what is being added is there to cut holes (a honeycomb)
    std::vector<int> m_bodyClip;             // bodies copied with Ctrl+C
    int              m_pullBuild = -1;       // the build that m_edgeBuild was copied from, for faceUnderExtrude()
    int              m_roomBuild = -1;       // the build that m_room belongs to
    float            m_room = 0;
    int     bodyUnder(const Feature& f) const;
    int     maxBody(int exceptId) const;
    void    panelBody(Feature& f, const char* label, int& value, bool allowAll, bool allowNew);
    bool    editingFaces() const;                // picking open faces for a shell
    bool    sameFace(const EdgeRef& f, Vector3 p, Vector3 n) const;
    void beginPanel(float x, float y, float w, const char* title, const std::string& name = "");  // name: of the step, at the right
    const char* stepTypeName(const Feature& f) const;
    bool panelNumber(int id, const char* label, float& value);
    bool numberAt(int id, Rectangle r, float& value, const char* unit = "", const std::function<void(float was)>& then = {});
    void panelExtrudeMore(Feature* f);
    bool panelMore(const Feature& f, const char* what);  // the line that folds the rest of a dialog out; true while it is open
    Rectangle viewBar(float w, const char* title);       // a floating bar over the view toolbar; more of them stack
    float viewMiddle(float y, float w) const;            // left edge of something `w` wide in the middle of the free view at height y
    void endPanelScroll();
    void clipPanel(Rectangle in);                        // only draws, and only feels the mouse, inside: for a panel that scrolls
    void unclipPanel();
    int  dropAt(const char* name, Rectangle r, const std::vector<std::string>& options, int value);
    bool panelToggle(const char* label, const char* a, const char* b, int& value);
    bool panelButton(const char* label, const char* why = "");  // why: the reason it is grey
    const char* cantFinish() const;
    const char* unfinished() const;
    const std::string& stepError(int id) const;
    bool m_openedBroken = false;  // the step in the open dialog had an error before anything was changed
    // A row with the choice in a drop-down list. Returns the new choice.
    int  panelDrop(const char* label, const std::vector<std::string>& options, int value);
    std::string m_dropKey;              // the row whose list is open (menu 98, picks 8000 and up)
    int         m_dropRow = 0;          // the marked line in it
    bool dropKeys();
    std::string m_dropShut;             // ...or was closed by this click, so the same click doesn't open it again
    bool m_dialogBesideCube = false;    // a tall dialog goes up beside the view cube
    std::array<int, 3>   m_dialogWas{};               // which window the dialog was for, to keep it in its place
    bool m_snapGrid = true, m_showProfiles = true, m_showPoints = true, m_showDims = true, m_showRules = true, m_showConstruction = true;  // the sketch palette
    bool panelChoice(const char* label, const std::vector<const char*>& options, int& value);
    void panelText(const char* text, Color c);
    void    dragSteps(const std::vector<StripCell>& cells, float x0, float y, Vector2 m);
    Color problemColor(int idx) const;  // yellow when the step was built all the same, red when it wasn't

    // ---- state ----
    OrbitCamera m_orbit;
    Shader      m_shader{};
    int         m_viewPosLoc = -1;

    Document              m_doc;
    std::vector<Document> m_undo, m_redo;
    std::vector<Document> m_oldRedo, m_editRedo;  // what redo held before the last change / before the open dialog
    bool                  m_wasDirty = false, m_editDirty = false;
    int                   m_editBase = -1;         // the open dialog's Cancel goes back to m_undo[this]
    BuildResult           m_build;
    std::shared_ptr<BuildMemory> m_buildMemory = makeBuildMemory();  // so a change only rebuilds what comes after it
    std::string           m_scriptMesh;  // --mesh: import this mesh at start
    std::string           m_scriptComponent;  // --component: insert this design at start
    int                   m_scriptVariant = -1;  // --variant N: switch to variant N at start (tests)
    int                   m_lastVariant = -1;    // the variant picked last (for "Update")
    std::string           m_scriptImport;  // --import: any file, as from the Import button
    std::string           m_scriptSvg;  // --svg: import this into a new sketch at start
    std::string           m_scriptTrace;  // --trace: trace this picture into a new sketch at start
    std::string           m_scriptCanvas;  // --canvas: put this picture on a new sketch at start
    std::vector<PartMesh> m_parts;  // one mesh per body, in m_build.bodyIds order
    std::string           m_path;
    bool                  m_dirty = false;
    // Autosave: a copy of unsaved work every minute, offered back after a crash
    bool                  m_autosaveOn = false;
    double                m_lastAutosave = 0;
    void                  autosave(bool crashing = false);
    bool                  m_building = false;    // inside rebuild()
    int                   m_failedFrames = 0;    // frames in a row that ended in an error
    void                  safeFrame();
    void                  clearAutosave();       // of the open design: it was saved
    bool                  recoverAutosave();  // true when there was something

    // Document tabs (AppTabs.cpp): the design being shown is in the members above, the others wait here
    struct DocTab {
        int                   id = 0;
        int                   autosaveNo = 0;     // its autosave file (0 = none), also while it is shown ...
        std::string           autosaveText;       // ... and what is in it
        bool                  autosaveDue = false;
        int                   autosaveTries = 0;  // brought back after a crash this many times, and the program stopped again
        int                   shownAt = 0;        // higher = shown later
        // from here on: only right while the tab is waiting
        Document              doc;
        std::vector<Document> undo, redo;
        BuildResult           build;
        std::vector<PartMesh> parts;
        std::vector<Vector3>  bodyCentres;
        bool                  built = false;      // build, parts and the view are filled in
        std::string           paramError, path, suggestName, versionMsg, dataProject;
        bool                  dirty = false;
        int                   rollback = -1, sketchId = -1, selectedFeature = -1, selectedBody = 1, lastVariant = -1;
        std::set<int>         selBodies, hiddenBodies;
        Vector3               viewTarget{0, 0, 0};
        float                 viewYaw = 0, viewPitch = 0, viewDistance = 0;
        bool                  section = false, sectionFlip = false, explodeOn = false, drawingWs = false, renderWs = false;
        int                   sectionAxis = 0, designTab = 0;
        float                 sectionOffset = 0, explode = 0.5f;
    };
    std::vector<DocTab>   m_tabs;                 // never empty
    int                   m_tab = 0;              // the one being shown
    int                   m_nextTabId = 1, m_shownCount = 0;
    int                   m_tabDrag = -1;         // id of a tab being dragged along the row
    int                   tabIndex(int id) const;
    int                   tabWith(const std::string& path) const;
    std::string           tabName(int i) const;
    bool                  tabUnsaved(int i) const;
    void                  parkTab();
    void                  loadTab(int i);
    void                  showLoadedTab();
    void                  switchTab(int id);
    void                  stepTab(int dir);
    void                  freshTab();
    void                  moveTab(int id, int to);
    void                  closeTab(int id, std::function<void()> then = nullptr);  // asks about unsaved work
    void                  closeOtherTabs(int id);
    void                  dropTab(int id);                                         // doesn't ask
    void                  guardAllTabs(std::function<void()> then, std::set<int> answered = {});
    void                  dropAutosave(DocTab& t);
    std::vector<std::string> openFiles() const;
    bool                  tabKeys(bool ctrl, bool shift);
    void                  tabMenu(int id, float x);
    void                  drawTabs(float x, float right);

    Mode        m_mode = Mode::Model;
    SketchTool  m_tool = SketchTool::Select;
    int         m_sketchId = -1;        // sketch being edited
    int         m_featureId = -1;       // feature being edited
    FeatureType m_newFeatureType = FeatureType::Extrude;
    bool        m_featureIsNew = false;
    bool        beingMade(int id) const { return m_featureIsNew && m_mode == Mode::EditFeature && id == m_featureId; }  // its dialog says what is missing
    int         m_selectedFeature = -1; // in the timeline
    int         m_selectedShape = -1;   // in the active sketch
    int         m_hoverShape = -1;
    int         m_hoverSketch = -1, m_hoverProfile = -1;
    int         m_hoverPlane = -1;      // 0 top, 1 front, 2 right, 3 face
    SketchPlane m_hoverFacePlane;
    int         m_hoverFaceAttach = -1, m_hoverFaceCap = 1;
    Vector3     m_hoverFacePoint{0, 0, 0};
    Shared<std::vector<uint32_t>> m_looseOf;  // the mesh that m_loose was counted for
    int         m_loose = 1;
    std::string m_sketchImport;          // PickPlane: this SVG or DXF goes into the new sketch
    int         m_replaceSketch = -1;    // PickPlane: this sketch gets a new plane or face (no new sketch)...
    int         m_replaceRollback = -1;  // ...with the timeline rolled back to it meanwhile; where the marker was

    // drawing in progress
    std::vector<Vector2> m_linePts;
    const float*         m_fieldTarget = nullptr;   // the document number the focused field edits
    std::string          m_fieldBad;       // what is wrong with the text in the number box ("" = nothing)
    std::vector<int>     m_fieldOrder, m_fieldOrderWas;  // number boxes as they are drawn, this frame and the last (for Tab)
    int                  m_fieldNext = -1;  // Tab: the box to go to
    bool                 m_hasPendingExpr = false;  // the field's formula changed (empty = plain number)
    std::string          m_pendingExpr;
    std::string          m_pendingName;             // "width = 40" was typed: the number is called width from now on
    std::map<std::string, std::string>* m_fieldFormulas = nullptr;  // the focused field edits a count: where its formula is kept
    std::string          m_fieldKey;                // ... and under which name
    bool                 keepTyped(const float* number);     // the formula and name that were typed go with this number
    bool                 panelCount(int id, const char* label, Feature& f, const char* key, int& value, int most);
    // Names that fit what is being typed in a number box, under the box (AppParams.cpp)
    struct FormulaHelp {
        int       field = -1, sel = -1, frame = -1, took = -1;  // took: the frame that Tab took a name in
        size_t    from = 0;                         // where the word that is being typed starts
        Rectangle box{};
        std::vector<std::pair<std::string, std::string>> list;  // the name, and what it is
    } m_help;
    void                 formulaHelp(int id, Rectangle r);
    void                 takeHelp(int row);
    void                 drawFormulaHelp();
    // The Parameters window
    std::string          dimensionUnderMouse();     // the name of the sketch dimension there, when a formula could use it
    bool                 m_formulaPick = false;     // that is what the click is for
    void                 drawParameters();
    void                 openParameters(int step = -1);
    bool                 paramCell(int id, Rectangle r, const std::string& value, std::string& typed, bool bad = false);
    struct ParamCell { int id = -1; std::string was, text; } m_cell, m_cellLeft;  // the box that is being typed in, and the one before
    std::vector<int>     m_cells, m_cellsWas;       // the boxes from left to right, for Tab
    int                  m_cellNext = -1;
    Rectangle            m_paramsRect{};
    Vector2              m_paramsAt{-1, -1}, m_paramsGrab{};  // where it was dragged to
    bool                 m_paramsDrag = false, m_paramsOnlyFormulas = false;
    float                m_paramsScroll = 0, m_paramsLong = 0;
    std::string          m_paramsFind;
    std::map<int, bool>  m_paramsFolded;            // steps, by id
    std::string          m_paramError;
    int                  m_loftFirstSketch = -1, m_loftFirstShape = -1;  // loft: first profile picked
    int                  m_pickSketch = -1;   // the sketch that was selected when the tool started: offered through the part, also when it is hidden
    std::vector<float>   m_lineBulges;      // one per finished segment
    BuildResult          m_edgeBuild;          // the part before the fillet being edited (its edges are picked)
    int                  m_hoverEdge = -1;
    int                  m_trimShape = -1;   // sketch Trim: shape under the mouse
    Polygon2             m_trimPreview;      // and the piece that would go (Extend: the piece that would be added)
    int                  m_cornerShape = -1, m_cornerVertex = -1;
    int                  m_cornerShape2 = -1, m_cornerVertex2 = -1;  // a corner where two separate lines meet  // sketch Fillet: corner under the mouse
    float                m_cornerRadius = 3.0f;
    std::pair<int, int> m_cornerRule = {-1, 0};  // sketch id and rule of the last corner that was rounded
    int                  m_cornerChamfer = 0;  // sketch Fillet tool: 1 = cut the corner straight instead of rounding
    std::vector<CopyOf>  m_mirrorWhat;               // sketch Mirror: the shapes and lines to copy
    SketchRef            m_mirrorAxis{};
    bool                 m_mirrorHover = false;      // ...and the line under the mouse
    Vector2              m_mirrorA{}, m_mirrorB{};
    void                 startSketchMirror();
    int                  m_hcSource = -1;            // sketch Honeycomb: the shape to fill, and how
    float                m_hcCell = 10, m_hcWall = 2, m_hcMargin = 3;
    int                  m_hcStyle = 0, m_hcSeed = 1;  // hexagons or Voronoi cells, and which random layout
    float                m_gearTeeth = 20, m_gearModule = 1.5f, m_gearBore = 5, m_gearPlay = 0.2f;  // sketch Gear tool
    void                 applyHoneycomb();
    std::vector<CopyOf>  m_spWhat;                   // sketch Pattern: the shapes and lines to copy, and how
    Vector2              m_spCentre{};               // ...in a circle round this point
    int                  m_spCircular = 0;
    float                m_spCount = 4, m_spDx = 20, m_spDy = 0, m_spAngle = 360;
    void                 startSketchPattern();
    int                  m_dimHoverShape = -1, m_dimHoverPt = 0;   // sketch Dimension: point under the mouse
    int                  m_dimFirstShape = -1, m_dimFirstPt = 0;   // ...and the first point clicked
    std::vector<Shape>   sketchPatternCopies(std::string& error, std::vector<int>* from = nullptr) const;
    void                 applySketchPattern();
    // Edges of the part in the open sketch (PartEdges.h), and the sketch with those near `at` in it as shapes numbered from
    // kPartShape: so snapping and the rule tools work on them like on anything drawn. tie(): one of them gets used, so it
    // becomes a real shape of the sketch.
    mutable std::vector<PartEdge> m_partEdges;
    mutable size_t       m_partEdgesKey = 0;
    mutable BuildResult  m_half;                 // the part with everything above the sketch plane taken off, and...
    mutable std::vector<PartEdge> m_cutEdges;    // ...the edges it got there: where the plane cuts through the part
    void                 showEdge(const Feature& sk, const PartEdge& p);
    void                 sectionHover();         // Intersect tool
    bool    otherSketchHover(const Ray& ray);  // Project: a line or shape of an earlier sketch under the mouse
    void    projectLine();                     // ...becomes lines in this one that follow it
    void                 drawSection(const Feature& sk) const;
    const std::vector<PartEdge>& sketchEdges(const Feature& sk) const;
    Feature              withPart(const Feature& sk, Vector2 at) const;
    void                 tie(Feature& sk, SketchRef& ref) const;
    void                 tie(Feature& sk, SnapHit& hit) const;
    struct { int sketch = -1, shape = -1, line = -1; } m_projLine;  // Project tool: a line of another sketch under the mouse (line -1: the whole shape)
    int                  m_projEdge = -1;                   // Project tool: the edge under the mouse
    int                  m_projTri = -1;                    // Project tool: face under the mouse
    std::vector<std::vector<Vector3>> m_projLoops;          // ...and its outline(s)
    PickFilter           seenOnly() const;
    Vector3              zoomPoint() const;
    bool                 edgeInSight(const BuildResult& r, int k, Vector2 mouse) const;
    const std::vector<BodyStats>& stats() const;  // size and weight of the bodies, worked out once per build
    mutable std::vector<BodyStats> m_stats;
    mutable int          m_statsFor = -1;
    std::vector<PartMesh> keepMeshes(const BuildResult& next);
    void                 projectFace();
    bool                 pickingAreas() const;
    void                 panelOperation(Feature* f);
    int                  areaUnderMouse() const;
    void                 toggleConstruction();
    int                  m_hoverFace = -1;   // triangle of m_edgeBuild under the mouse
    int                  m_relShape = -1, m_relSeg = -1;     // equal/parallel: first line picked
    ConstraintType       m_relType = ConstraintType::Equal;  // rules picked up while drawing (typed lengths, flat/upright lines)
    bool                 m_arcPending = false;  // 3-point arc: end picked, waiting for the point it passes through
    Vector2              m_arcEnd{};
    bool                 m_started = false;
    std::vector<Vector2> m_c3Pts;
    // Sketch clipboard: Ctrl+C a shape, Ctrl+V places a copy where you click (in any sketch)
    std::vector<Shape>   m_clip;
    bool                 m_hasClip = false;
    Vector2              m_clipAnchor{};
    void                 copyShape();
    void                 startLithophane(const std::string& given);
    void                 exportSectionDxf(const std::string& given);
    float                m_xfAngle = 90, m_xfScale = 2;  // sketch panel: turn / scale the selected shape
    void                 transformSelected(bool scale);
    void                 addPrimitive(int kind);  // 0 box, 1 cylinder, 2 sphere, 3 torus: a sketch + a feature, ready to edit
    void                 startPaste();  // 3-point circle: points clicked so far
    Vector2              m_start{};
    std::string          m_fields[2];
    int                  m_activeField = 0;
    Vector2              m_mouse2D{};
    bool                 m_mouseOnPlane = false;
    bool                 m_snapped = false;
    Vector2              m_mouseRaw2D{};
    bool                 m_dragging = false;
    bool                 m_dragMoved = false;
    Vector2              m_dragLast{};

    // Sketching like Fusion (AppSketch.cpp): snapping, lining up, and dragging parts of shapes
    LineAim              m_aim;                             // where the next point goes, and what ties it there
    std::vector<SnapHit> m_snapHits;                        // what the points put down so far were snapped to
    std::vector<SketchRule> m_newRules;                     // rules the shape being drawn gets (its id is kNewShape until then)
    std::vector<SketchRef>  m_aimNear;                      // lines pointed at lately: the new one can be parallel or square to them
    bool                 m_newConstruction = false;         // new shapes are construction lines
    bool                 m_slice = false;                   // the part is cut open at the sketch
    bool                 m_arcHold = false;                 // line tool: pressed on the last point
    Vector2              m_arcHoldFrom{};
    SketchPart           m_hoverPart, m_dragPart, m_pressPart;
    std::vector<Shape>   m_dragWas;                         // the shapes as they were when the drag began
    std::set<int>        m_dragSkip;                        // what moves along is nothing to snap to
    Vector2              m_dragFrom{}, m_dragMouse{};
    SnapHit              m_dragHit;
    double               m_partClickTime = -1;              // for a double click on a line
    Vector2              m_partClickAt{};
    float                gridStep() const;
    bool                 sketchDraws() const;
    SnapOptions          snapOptions(const Feature& sk, Vector2 raw, float tol) const;
    void                 updateAim(const Feature& sk, Vector2 raw);
    void                 keepHit();
    void                 clearAids();
    int                  addDrawn(Shape s);
    void                 undoChainPoint();
    void                 updateArcHold();
    bool                 turnedRect(Vector2 q[4]) const;     // the rectangle by three points, as it would be now
    float                m_arcTurn = 0;                     // arc round a centre: how far round (radians)
    void                 followArc();
    bool                 centreArc(Vector2& end, float& bulge) const;
    SketchPart           pickSketchPart(const Feature& sk) const;
    void                 beginSketchDrag(const Feature& sk, const SketchPart& part);
    void                 updateSketchDrag();
    void                 endSketchDrag();
    void                 ruleMark(RuleType t, Rectangle r, Color c) const;
    void                 drawAim(const Feature& sk, Vector2 at) const;
    void                 drawSketchDrag(const Feature& sk) const;
    // ---- offset ----
    OffsetPlan           m_offset;               // what it goes beside (while it is being placed), or what a click would take
    int                  m_offsetWall = 0;       // an open line: a wall round it instead of a line beside it
    float                offsetBy() const;       // how far to the left, from the mouse and what is typed
    void                 startOffset(int shape);
    void                 offsetHover(const Feature& sk);
    void                 commitOffset();
    bool                 sectionOn() const { return m_section || (m_slice && m_mode == Mode::Sketch); }

    // measure
    std::vector<MeasureThing> m_measured;     // what was clicked: up to two things, or three points
    MeasureThing         m_measureOver;       // what is under the mouse
    MeasureResult        m_measureNow, m_measureLive;  // between the two; between the first and what is under the mouse
    std::string          m_measureRaw;        // m_measureOver was made from this
    std::vector<int>     m_measureCorners;    // places in m_build.vertices
    int                  m_measureCornersOf = -1;
    int                  m_measureBuilt = -1; // ... and from this m_buildCount
    bool                 m_measureBodies = false;  // a click takes the whole body
    void         updateMeasure();
    void         measureClick();
    void         forgetMeasure();
    void         measurePanel();
    void         drawMeasureLabels();
    MeasureThing measureEdge(int piece) const;
    MeasureThing measureFace(int tri);
    MeasureThing measureBody(int body) const;

    // widgets
    std::vector<int> m_chars;          // characters typed this frame
    int              m_focusField = -1;
    std::string      m_fieldBuf;
    bool             m_fieldFresh = false;
    bool             m_fieldUndoTaken = false;
    int              m_focusFrame = -1;   // frame the focus was set in code
    void             focusMainField(const Feature& f);
    bool             m_mouseUsed = false; // a widget took this click
    float            m_panelX = 0, m_panelY = 0, m_panelW = 0;
    double           m_lastClickTime = 0;
    int              m_lastClickFeature = -1;

    Rectangle       m_dialogRect{};
    float           m_dialogH = 200;
    float           m_dialogScroll = 0;      // a dialog too tall for the window: its rows scroll, title and OK stay
    float           m_dialogOver = 0;        // how much too tall it is
    float           m_dialogNeeds = 0;       // its height down to the buttons, if nothing scrolled
    float           m_cancelY = -1;          // where Cancel stands beside OK
    int             m_scrollField = -1;      // the number box it last scrolled to
    bool            m_panelClipped = false, m_panelMouseOff = false;
    float           m_viewBarTop = 0;        // top of the floating bars drawn so far this frame
    RenderTexture2D m_cube{};
    Texture2D m_logo{};  // the logo, drawn at the left of the app bar
    Vector3         m_cubeHover{};             // the part of the cube under the mouse: (0,1,0) = top, (1,1,0) = that edge, (1,1,1) = that corner
    Vector2         m_cubeLetters[3]{};    // where X, Y and Z stand beside the cube (-999: hidden behind it)
    bool            m_cubeHeld = false, m_cubeDragged = false;  // the left button went down on the cube / and then the mouse moved
    Vector2         m_cubeFrom{};              // where that was
    struct CubeTurn { double start = -1; float yaw0 = 0, pitch0 = 0, yaw1 = 0, pitch1 = 0, yaw = 0, pitch = 0; } m_cubeTurn;  // a click turns the view softly
    int             m_tipId = -1, m_tipIdLast = -1;
    double          m_tipStart = 0;
    Rectangle       m_tipRect{};
    std::string     m_tipTitle, m_tipBody, m_tipWhy;
    std::set<int>   m_hiddenBodies;
    int             m_selectedBody = 1;  // the body the Colour tool paints
    bool            m_bodyPanel = false; // the panel for m_selectedBody (name, hide, isolate)
    bool            m_showGrid = true;
    bool            m_showEdges = true;
    bool            m_massPanel = false;      // the Properties panel: size, volume, weight
    bool            m_keysPanel = false;      // F1: list of keyboard shortcuts
    // Settings window (gear button, Ctrl+,): saved in settings.txt next to the program
    bool            m_settingsOpen = false;
    Rectangle       m_settingsRect{};
    int             m_settingsTab = 0;
    bool            m_autosaveAllowed = false; // a normal start (not a test run)
    int             m_autosaveMinutes = 1;     // 0 = off
    bool            m_showStart = true;        // start on the home screen (otherwise: an empty design)
    // Updates from GitHub releases (Settings > Updates, and a button in the app bar when one is out)
    upd::Updater    m_updater;
    bool            m_updateCheckOnStart = true;  // look for a new version on a normal start
    upd::State      m_updateSeen = upd::State::Idle;  // to tell the user once when the state changes
    bool            m_quitRequested = false;   // restarting into a new version
    void            updateUpdater();           // every frame: report what the updater found
    void            restartForUpdate();
    void            drawUpdatesPage(float x, float cx, float cy, float cw, float rowH, float bottom);
    std::string     m_notesFor;               // the version these lines are about
    std::vector<std::string> m_notesLines;    // its release notes, wrapped to the window
    float           m_notesScroll = 0;
    void            drawSettingsPanel();
    void            loadSettings();
    void            saveSettings() const;
    void            resetSettings();
    void            clearRecent();
    // Version history (clock button, Ctrl+H): git-style versions and branches in <design>.pcad-history
    bool            m_historyOpen = false;
    Rectangle       m_historyRect{};
    bool            m_versionOnSave = true;    // every Ctrl+S also saves a version (Settings > Files)
    std::string     m_versionMsg;              // "describe this version" field
    std::string     m_branchName;              // "new branch" field
    bool            m_branchNaming = false;    // the new-branch field is showing
    std::string     m_branchFrom;              // ...and the version it starts from
    std::string     m_historySel;              // id of the picked version
    float           m_historyScroll = 0;
    std::string     m_historyFor;              // the design path the cached history below belongs to
    std::string     m_historyBranch;
    std::vector<std::string> m_historyBranches;
    std::vector<vc::Commit>  m_historyLog;
    void            drawHistoryPanel();
    void            refreshHistory();
    void            toggleHistory();
    bool            saveVersion(const std::string& message, bool quiet);  // the open design as a version
    void            restoreVersion(std::string id);
    void            switchBranch(std::string name);       // by value: callers pass names from lists this clears
    void            createBranch(std::string name, std::string from);
    bool            m_newPipe = false;        // the sweep being started is a round pipe (one pick: the path)
    bool            m_loftAdding = false;     // editing a loft: the next click picks one more shape
    void            exportPrintLayout(const std::string& given = "");  // all bodies on the ground, side by side, one STL
    void            drawKeysPanel();
    int             m_material = 0;           // PLA, PETG, ABS, TPU
    float           m_infill = 20;            // % for the weight estimate
    void            drawMassPanel();
    bool            m_overhang = false;       // colour faces that need support when printed
    float           m_overhangAngle = 45;     // degrees from upright a face may lean before it needs support
    bool            m_thin = false;           // colour walls thinner than m_thinLimit
    float           m_thinLimit = 1.0f;
    mutable std::vector<float> m_thinValues;  // wall thickness per triangle of m_build (worked out when shown)
    mutable int     m_thinFor = -1;           // the build m_thinValues belong to
    // A build, in steps (AppRebuild.cpp)
    struct BuildAsk { int upTo = -1, previewShell = -1, chooseFor = -1; std::set<int> hidden; bool faces = false; };
    struct Built { BuildResult part, faces; std::optional<Operation> operation; double seconds = 0; Document doc; };
    struct BuildJob;
    BuildAsk        startBuild();
    Built           work(Document doc, const BuildAsk& ask, BuildMemory* memory);
    void            finishBuild(Built built);
    void            tendBuild();
    void            landBuild();
    void            dropBuild();
    void            waitForBuild() const;
    BuildMemory*    buildMemory() const;      // for a build of its own; waits until nobody else is using it
    std::shared_ptr<BuildJob> m_job;          // the part that is being worked out now
    std::vector<int> m_builtSteps;            // the steps that m_build is made of
    bool            m_carryOn = false;        // this rebuild belongs to the same drag as the last one, whatever goesOn says
    int             m_closing = -1;           // OK or Enter closed a dialog in this frame
    double          m_buildSeconds = 0;       // how long the last rebuild took
    FirmPicks       m_firmPicks;              // picks as they were before the typing or dragging that goes on
    int             m_firmField = -1, m_firmPress = -1, m_presses = 0;  // ... which field, or which press of the left button
    bool            goesOn();                 // is this rebuild part of the same typing or dragging as the last one?
    int             m_typedFrame = -1;        // a number was typed in this frame
    bool            m_typedLate = false;      // this rebuild is for what was typed a moment ago
    double          m_rebuildAt = 0;          // slow designs: rebuild at this time, when the typing has stopped (0 = nothing waits)
    int             m_buildCount = 0;         // goes up on every rebuild
    void            drawThinPanel();
    void            drawExplodePanel();
    void            bestWayUp(int body = 0);  // 0 = the selected one: adds a Lay flat that turns the body the way needing least support
    bool            m_explodeOn = false;     // exploded view: bodies pushed apart from the middle (view only)
    float           m_explode = 0.5f;        // how far, 0..1
    bool            m_explodeDrag = false;
    bool            m_explodePlay = false;   // out and in again
    float           m_explodeTime = 0;
    mutable std::map<int, Vector3> m_explodeBy;  // body -> how far at 1, for the build with this number
    mutable int     m_explodeFor = -1;
    void            updateExplode(float dt);
    void            drawExplodeTrails() const;
    Vector3         explodeOffset(int body) const;
    std::vector<Vector3> m_bodyCentres;      // middle of each body's bounding box, in m_build.bodyIds order
    void            drawOverhangPanel();
    // Parts for a 3D printer (AppPrint.cpp): the print check, room between parts, pegs across a cut, holes that print well
    void            openPrintCheck(bool open);
    void            runPrintCheck();          // again when the part has changed
    void            drawPrintPanel();
    void            drawPrintSpots() const;
    void            showPrintIssue(int k);
    void            fixPrintIssue(int k);
    void            bevelUnder(const print::Issue& i);
    void            startFitGap(int in = 0, int part = 0);
    void            panelRoom(int id, const char* label, Feature& f);
    bool            drawFitGapDialog(Feature* f);
    void            startPegCut(int body = 0);
    void            panelPegs(Feature* f);
    int             holePrintRows(const Feature& f) const;  // 1 = it can have a roof, 2 = a layer to print on
    void            panelHolePrint(Feature* f);
    float           m_sideLeft = 1e9f;        // left edge of the windows at the right this frame, and what makeRoom saw last
    float           m_sideWas = 1e9f;
    bool            m_roomAsk = false;        // the view was fitted: make room for the dialog as well
    bool            m_printOpen = false;
    std::vector<print::Issue> m_printIssues;
    int             m_printFor = -1;          // the build they belong to
    int             m_printPick = -1;         // the one that is shown
    float           m_printScroll = 0;
    double          m_printSeconds = 0;       // how long the last look took
    std::set<int>   m_printHidden;
    Vector3         m_bed{220, 220, 250};     // what the printer can make: X, Y and Z (kept in the settings, as are these)
    float           m_printWall = 0.8f;       // the thinnest wall
    float           m_fitRoom = 0.2f;         // room between parts that go together
    bool            m_interference = false;   // the interference panel is open
    std::vector<Gap>     m_gaps;  // interference panel: clearances under 5 mm
    std::vector<Overlap>   m_overlaps;        // found by runInterference, shown in red
    std::vector<MotionHit> m_motionHits;
    void            runInterference();
    void            drawInterferencePanel();
    bool            m_motionPlaying = false;  // joints with motion swing back and forth on screen
    int             m_motionOnly = -1;        // play just this joint (its dialog), -1 = all moving joints
    const Matrix&   bodyPose(int body, const JointValues& values) const;  // bodyMotion, worked out once for all bodies
    mutable std::map<int, Matrix> m_poses;
    mutable JointValues           m_posesOf;
    mutable int                   m_posesFor = -1;
    Matrix          motionMatrix(int body) const;  // where a body is drawn while motion plays
    // Motion study panel: drive joints with sliders, play them, or let go and watch gravity swing them.
    bool            m_studyOpen = false;
    bool            m_gravityOn = false;
    bool            m_studyContact = true;     // moving parts stop where they touch another body
    float           m_studySpeed = 1;
    double          m_studyTime = 0;           // play: seconds into the back-and-forth swing
    int             m_studyDrag = -1;          // the joint whose slider is being dragged
    JointValues     m_jointValues, m_jointSpeeds;
    std::map<int, std::pair<float, float>> m_studyLimits;  // dofKey -> free range (contact)
    std::set<int>   m_studyBack;               // turns without limits that ran into something: they go the other way
    int             m_studyScroll = 0;
    LoopModel       m_loops;                   // of the build with this number: use loops()
    int             m_loopsFor = -1;
    const LoopModel& loops();
    bool            putJoint(int key, float v);
    void            keepPose(const JointValues& values, const std::vector<int>& hold);
    void            resetMotion();
    void            playMotion(bool on, int only = -1);
    std::string     m_motionFilm;              // a GIF of the motion to write in the next frame
    void            exportMotion();
    bool            renderMotion(const std::string& path);
    bool            drawJointDialog(Feature* f);  // true: the dialog was closed or starts over
    std::string     jointSummary(const Feature& f) const;
    const Feature*  jointToRepeat(int id) const;
    void            insertJoined(int id);
    bool            canClose(const Feature& f) const;
    void            markBuilt(Feature& f) const;
    // Working on one part of an assembly (AppMotion.cpp). A component made here is active: the rest is faded and new bodies
    // go into it. An inserted design is opened in a tab of its own, with the assembly standing round it.
    struct Around { int home = 0; std::string what, where; std::vector<PartMesh> parts; };
    std::map<int, Around> m_around;                  // by the id of the tab
    std::map<int, int> m_active;                     // tab id -> component
    std::set<int>   m_bodiesBefore;                  // when the last change began
    int             activeComponent() const;         // -1 = none
    std::set<int>   activeBodies() const;
    void            activate(int id);
    void            editInPlace(int id);
    void            drawAround() const;
    void            drawInPlaceBar();
    void            keepNewBodies();
    int             m_ctxRigid = -1, m_ctxNext = -1;  // the rigid group the right-click menu is about, and the next one
    Avail           needGroup() const;
    void            makeRigidGroup();
    void            groupPick(int id);
    void            holdFromNow(int& after, std::vector<std::pair<int, float>>& then, const std::vector<int>& bodies) const;
    bool            m_limitsValid = false;
    std::vector<GravityJoint> m_gravityModel;
    std::string     m_studyNote;
    void            openMotionStudy(bool open);
    void            updateMotion(float dt);
    void            ensureMotionLimits();
    float           clampJoint(const Feature& j, float v, int way = 0);  // inside From..To, and inside the free range with contact on
    void            drawMotionStudyPanel();
    bool            pickingHinge() const;
    int             m_scriptJoint = -1;        // testing: --joint ID VALUE
    float           m_scriptJointValue = 0;      // the joint dialog waits for a click on the hinge edge
    bool            m_xray = false;         // see-through part, hidden edges shown
    bool            m_section = false;      // section view: cut the part open on screen (export is untouched)
    struct CutShown { size_t build = 0; Vector4 plane{0, 0, 0, 0}; CutFace face; };
    mutable std::map<int, CutShown> m_cutShown;  // the cut face of each body, for the section view
    int             m_sectionAxis = 0;      // of the world: 0 X, 1 up (user Z), 2 against user Y. Set it with sectionAcross()
    bool            m_sectionFlip = false;
    float           m_sectionOffset = 0;
    EdgeLines       m_edgeLines;
    int             m_clipPlaneLoc = -1, m_clipOnLoc = -1, m_cutColorLoc = -1;
    Vector4         sectionPlane() const;   // normal xyz, offset w
    void            sectionAcross(int axis, float at);  // the user's axis: 0 X, 1 Y, 2 Z
    void            drawSectionPanel();
    bool            m_colorPicker = false;   // the swatch popup under the Colour tool
    Rectangle       m_colorAnchor{};
    void            drawColorPicker();
    bool            m_browserOpen = true;
    float           m_browserH = 400;
    Vector2         m_cmdPos{-1, -1};   // where the command search opens (-1 = top middle)
    float           m_browserScroll = 0, m_browserContentH = 0;
    // A name that is being typed in its row: "step 12", "body 3", "view 0" ("" = none), what it was and what it is now
    std::string m_renameKey, m_renameWas, m_renameText;
    std::set<std::string> m_browserKeys;  // the rows that can be seen
    bool startRename(const std::string& key, const std::string& name);  // false: that row isn't on the screen
    void finishRename();
    void saveView();
    void viewMenu(int index);
    int  m_ctxView = -1;                  // the saved view whose menu is open
    std::map<std::string, bool> m_browserFolded;  // folder rows folded away (by label)
    Rectangle       m_browserRect{};   // floating browser card, kept out of the 3D view's clicks
    std::vector<Rectangle> m_browserRows;  // floating browser: the row labels drawn last, in screen order
    Rectangle       m_navRect{};       // floating view toolbar
    std::string     m_ribbonOf;        // the tab m_ribbonGroups was counted on
    std::vector<std::pair<int, float>> m_ribbonGroups;  // buttons and width of the title of every group on the ribbon
    void            drawNavBar();
    void            drawMenu();
    std::vector<float> menuRows() const;  // top of every row in the open menu (from the menu's own top), and its height last
    float           menuRowH() const;     // lower rows when the list would run out of a small window
    bool            toolMenuOpen() const { return m_menuOpen > 0 && m_menuOpen < 90; }  // a tool group's list (0 = workspaces, 90+ = other menus)
    int             m_menuOpen = -1;   // 0 = workspace, 1.. = toolbar group, 90.. app bar menus, 93 right-click menu
    int             m_designTab = 0;   // DESIGN tabs: 0 SOLID, 1 ASSEMBLE, 2 SIMULATE, 3 INSPECT, 4 MAKE
    // Stress study (src/AppStress.cpp): hold some faces still, push on others, see the stress.
    // What is held and what pushes is m_doc.stress; this is the panel and the answer.
    struct StressJob;                        // the solve running in the background
    bool            m_stressOpen = false;
    int             m_stressPick = 0;        // clicking faces adds to: 1 a held item, 2 a load, 3 a point to read, 4 a warm face, 5 which bodies are tested, 6 where it lands
    int             m_stressItem = 0;        // ... number this one; one past the end = a new one
    int             m_stressNewKind = 0;     // the kind of that new load
    int             m_stressView = 1;        // 0 setup, 1 stress, 2 safety factor, 3 movement, 4 between the layers, 5 temperature, 6 the lighter shape
    bool            m_stressDeform = false;  // show the bent shape (exaggerated)
    bool            m_stressPlay = false;    // ... and bend it back and forth
    Vector3         m_stressHoverAt{0, 0, 0};  // where on the triangle the mouse is
    const char*     m_stressSnap = "";       // ... and what it jumped to: "corner", "middle"
    bool            m_stressSpot = false;    // picking a point, not a whole face
    float           m_stressSpotWide = 5;    // ... this wide, mm
    int             m_stressMostOf = 0;      // "Can take": of which load, and the text worked out for it
    std::string     m_stressMost, m_stressMostKey;
    float           m_stressShift = 0;       // how far the whole panel is scrolled in a low window
    int             m_stressScroll = 0;      // first row of the list shown
    std::vector<fea::Tried> m_stressCases;   // how the part does in each load case
    std::string     m_stressCasesKey;        // ... for these sizes
    Rectangle       m_stressRect{};          // the panel, kept out of the 3D view's clicks
    int             m_stressHover = -1;      // triangle of m_build under the mouse while picking
    std::vector<int> m_stressHoverFace;      // ... and the whole face around it
    study::Found    m_stressFound;           // the picked faces' triangles
    std::string     m_stressFoundKey;        // ... for this part and these faces
    std::shared_ptr<StressJob> m_stressJob;
    fea::Result     m_stressResult;
    std::vector<Triangle3> m_stressTris;     // the body's triangles the result belongs to
    std::string     m_stressKey, m_stressResultKey;  // the setup as it is now, and the one solved ("" = none)
    std::vector<float> m_stressAmounts;      // the load sizes the result is worked out for
    std::string     m_stressNote;            // what went wrong
    bool            m_stressAutoPending = false;
    bool            m_stressPaper = false;   // drawing a picture for the report
    std::string     m_stressReportPending;   // write the report here at the next frame
    int             m_scriptKind = 0;        // testing: --stress-kind
    std::string     m_scriptStress;          // testing: --stress-report f
    void            openStress(bool open);
    void            stressClick();
    void            stressPick(int which, int item, int kind = 0);
    void            stressPicked();
    bool            stressBody(size_t& first, size_t& end) const;
    study::Bodies   stressBodies() const;    // every body that is tested
    bool            stressTests(int body) const;
    void            stressToggleBody(StressStudy& st, int body) const;  // into the study, or out of it
    std::vector<int> m_stressIds;            // the body that each part of the result is
    const fea::PartAnswer* stressPartOf(int body) const;
    int             stressPartNumber(int body) const {  // in the result; -1 = not in it. body -1: the first
        const auto it = body < 0 ? m_stressIds.begin() : std::find(m_stressIds.begin(), m_stressIds.end(), body);
        return it == m_stressIds.end() ? -1 : (int)(it - m_stressIds.begin());
    }
    void            stressFindFaces();
    void            runStress(bool wait = false);
    struct StressTrustJob;                   // the same study with smaller cubes, in the background
    std::shared_ptr<StressTrustJob> m_trustJob;
    std::string     m_trustKey;              // the setup m_trust belongs to
    fea::Trust      m_trust;
    fea::Modes      m_modes;                 // the answers beside stress (StressStudy::kind 1 to 4)
    fea::Buckles    m_buckles;
    fea::Heat       m_heat;
    fea::Lighter    m_lighter;
    fea::Drop       m_drop;
    std::vector<Triangle3> m_lighterTris;
    int             m_stressKind = -1;       // the kind of study shown last
    int             m_stressShape = 0;       // which way of shaking or buckling is shown
    void            stressShowShape(int k);
    void            stressCheckTrust(bool wait = false);
    void            lighterToBody();
    bool            stressSolved() const { return m_stressResult.ok && !m_stressKey.empty() && m_stressResultKey == m_stressKey; }
    bool            stressShown() const { return m_stressOpen && stressSolved() && m_stressView > 0 && (!m_stressPick || m_stressPaper); }
    bool            stressHidesBody(int id) const;
    float           stressBend() const;      // how many times bigger the movement is drawn
    bool            stressSees(Vector3 spot, Vector3 toCamera) const;
    void            stressShowSpot(int spot);
    void            drawStressPanel();
    void            drawStudyAnswer(float x, float y, float w);
    void            drawStressLabels();
    mutable fea::Skin m_stressCut;           // the part cut open (section view), painted
    mutable std::string m_stressCutKey;
    const fea::Skin& stressCutSkin() const;
    void            drawStressOverlay() const;
    void            drawStressLoads() const;
    void            drawStressFloor() const;
    void            stressAuto();            // --stress: picks the two ends of the first body and solves (tests)
    void            exportStressReport();
    std::string     writeStressReport(const std::string& path);
    struct StressShot {                      // a picture for the report
        int     view = 1;                    // like m_stressView
        float   yaw = 0, pitch = 0;
        bool    bent = false, marks = false; // marks: number the weakest spots
        int     cut = -1;                    // cut open across X, Y or Z ...
        float   cutAt = 0;
        bool    cutFlip = false;
        float   close = 0;                   // above 0: this close to `at`, not the whole part
        Vector3 at{0, 0, 0};
    };
    study::Picture  stressPicture(int w, int h, const StressShot& shot);
    // Selection in the 3D view: bodies picked by clicking or by dragging a box (Shift/Ctrl add)
    std::set<int>   m_selBodies;
    int             m_hoverBody = -1;
    // Faces and edges picked before a tool is started (AppPicks.cpp). Their bodies are in m_selBodies as well.
    struct PartPick {
        int                  body = -1, key = -1;  // key: number of the face, or of the edge's first piece, in m_edgeBuild
        std::vector<EdgeRef> edges;                // the pieces of an edge; none = it is a face
        int                  tri = -1;             // face: the triangle that was clicked, and where
        Vector3              at{0, 0, 0};
        bool                 flat = false;
        float                size = 0, radius = 0; // length or area; radius 0 = not round
        bool same(const PartPick& o) const { return body == o.body && key == o.key && edges.empty() == o.edges.empty(); }
    };
    std::vector<PartPick> m_picks;
    std::set<int>         m_picksBodies;      // m_selBodies as the picks left it: something else in there = they are gone
    int                   m_picksBuilt = -1;  // the m_buildCount they belong to
    int                   m_pickBuilt = -1;   // ... and the one m_edgeBuild was made for
    const Triangle3*      m_pickMesh = nullptr;
    int                   m_overFace = -1, m_overEdge = -1;  // under the mouse: triangle, edge piece of m_edgeBuild
    int                   m_overSketch = -1, m_overArea = -1;  // ... or an area of a sketch
    int                   m_overEdgeOf = -1, m_overEdgeBuilt = -1;
    std::vector<EdgeRef>  m_overPieces;
    bool     facesReady();
    bool     makeFaces();
    void     dropPicks();
    void     checkPicks();
    int  bodyHere();   // pickBody, a few pixels wider
    void     updateOver();
    bool     pickUnderMouse(PartPick& p);
    bool     pickedAlready(const PartPick& p) const;
    void     pick(const PartPick& p, bool add);
    void     partClick(int body, bool add);
    std::vector<PartPick> takePicks(bool edges, bool faces);
    const PartPick* flatPick() const;
    const Feature* pickOwner() const;  // the step that made the one picked face         // the one flat face that is picked, or null
    EdgeRef  faceRef(const PartPick& p) const;
    void     deletePicked();
    std::string picksInfo() const;
    void     drawPicks();
    // Closed areas of a visible sketch, picked the same way: then E or Shift+V uses them
    std::vector<int> m_areas;                 // shapes of the sketch m_selectedFeature
    int      m_areasBuilt = -1, m_areasSketch = -1;
    std::vector<int> pickedAreas() const;     // empty when something else was selected since
    void     areaClick(int sketch, int shape, bool add);
    bool     sketchWaits(const Feature& sketch);  // hidden, but drawn while a tool asks for a shape
    std::set<int> m_waiting;                     // those that nothing is made from yet, or else the last one
    int      m_waitingBuilt = -1, m_waitingFor = -1;
    bool     offersHidden() const;            // Extrude and Revolve: hidden sketches can be picked, because no other is there
    // The tools used last, newest first: Repeat in the right-click menu, and the top of the S list
    std::vector<int> m_lastTools;
    void     toolUsed(int id);
    const CmdEntry* toolToRepeat() const;
    int      m_measureSketch = -1;            // Measure was started in this sketch and goes back to it
    void     startMeasure();
    bool     m_escape = false;                // Cancel was picked in the right-click menu
    double   m_middleTime = -1;               // the last click of the wheel: two are Fit
    Vector2  m_middleAt{};
    double   m_boxClickTime = -1;            // the last click in a number or text box: two quick ones select all of it
    int      m_boxClickOf = -1;
    int      m_justAdded = -1;               // the step that was added since the last rebuild
    int      m_caretBack = 0, m_caretOf = -1; // the cursor in the box being typed in: how many letters from the end, and which box
    bool     typeText(int id, std::string& buf, float textX, float size, bool any);  // any: other letters than a-z too
    float    caretX(const std::string& buf, float size) const;
    // Offset, Mirror and Pattern without a selection wait for a click on the shape
    enum class SketchWait { None, Mirror, Pattern, Move };
    SketchWait m_sketchWait = SketchWait::None;
    void     waitForShape(SketchWait what);
    void     shapeArrived();
    std::set<int> pickedShapes() const;       // every shape that is selected in the sketch
    // More drawing tools (AppDrawTools.cpp)
    bool     slotTool() const;
    bool     aimsLikeLine() const;
    bool     drawnNow(Shape& s, bool& half) const;
    void     drawNewShape(const Feature& sk) const;
    void     commitNewShape(bool fromEnter);
    void     newShapeSizes(const std::function<void(int, Vector2, float, const char*, const char*)>& box) const;
    float    m_polySides = 6;
    int      m_polyFlats = 0;                 // Polygon: its size is 1 = from side to side, 0 = from corner to corner
    bool     tangentCircle(Shape& s) const;
    void     tangentClick(bool fromEnter);
    std::vector<SketchRef> m_tanLines;        // the lines the circle should touch, and where they were clicked
    std::vector<Vector2>   m_tanAt;
    SketchRef m_tanHover{};
    bool     m_tanHoverOk = false;
    void     lineToolHover(const Feature& sk);
    void     drawLineTools(const Feature& sk) const;
    int      m_breakShape = -1, m_breakLine = 0;
    Vector2  m_breakAt{};
    void     breakClick();
    bool     m_trimHold = false;              // Trim: the button is down, every piece the mouse meets goes
    Vector2  m_trimFrom{}, m_trimWas{};
    void     updateTrimHold();
    int      m_filletFirst = -1, m_filletOver = -1;  // Fillet: a line that was clicked, the one under the mouse
    Vector2  m_filletAt{}, m_cornerAt{};
    float    m_cornerSet = 0;                 // the size in the panel when the last corner was rounded
    void     filletClick();
    void     startSketchMove();
    std::vector<Shape> movedShapes(std::string& error) const;
    void     moveClick();
    void     applySketchMove();
    void     drawSketchMove(const Feature& sk) const;
    std::set<int> m_mvShapes;
    float    m_mvX = 0, m_mvY = 0, m_mvTurn = 0, m_mvSize = 100;
    int      m_mvCopy = 0;
    bool     m_mvFrom = false;                // a point on it was clicked: the next click says where that goes
    Vector2  m_mvAt{}, m_mvPivot{};
    std::vector<SketchRule> m_clipRules;      // Ctrl+C: the constraints between what was copied
    // Single lines and points (AppLines.cpp). A shape with some of its lines in m_selParts is not picked as a whole.
    std::vector<SketchRef> m_selParts;        // in the order they were clicked
    bool     m_pickLater = false;             // one of several was clicked: only that one, unless a drag follows
    void     clearPicked();
    void     pickPart(const SketchPart& part, bool add);
    std::set<int> pickedLines(int shape) const;
    bool     onlyPoints(int shape) const;
    bool     pickedRefs(std::vector<SketchRef>& out) const;
    std::vector<CopyOf> pickedToCopy() const;
    void     drawPickedParts(const Feature& sk) const;
    std::string pickedPartsInfo(const Feature& sk) const;
    bool            m_boxPending = false;  // left button down on empty space: a drag becomes a box
    bool            m_boxSel = false;
    Vector2         m_boxStart{};
    std::set<int>   m_selShapes;           // sketch: shapes picked by a box (with m_selectedShape)

    // Sketch rules and dimensions between shapes (AppRules.cpp, solver in SketchSolver.cpp)
    int                    m_ruleKind = RkDimension;
    std::vector<SketchRef> m_rulePicks;            // what has been clicked for the rule being made
    SketchRef              m_ruleHover{};          // under the mouse
    bool                   m_ruleHoverOk = false;
    int                    m_hoverRule = -1;       // rule mark / dimension number under the mouse
    int                    m_selRule = -1;         // picked rule (Del removes it)
    mutable std::vector<std::pair<int, Rectangle>> m_ruleRects;  // where each rule's mark was drawn
    mutable SketchFreedom  m_freedom;              // degrees of freedom of the open sketch
    mutable size_t         m_freedomKey = 0;
    mutable int            m_freedomSketch = -1;
    void                   startRuleTool(int kind);
    void                   updateRuleHover();
    void                   ruleClick(bool fromEnter);
    bool                   ruleMarkClick();        // a click on a rule mark selects it (true = click used)
    void                   deleteRule(int index);
    void                   drawRuleOverlay(const Feature& sk) const;
    void                   rulePanel(Feature* sk);
    const SketchFreedom&   freedom(const Feature& sk) const;
    int                    m_labelDrag = -1;       // the dimension number that is pressed (a drag moves it, a click edits it)
    bool                   m_labelMoved = false;
    Vector2                m_labelMouse{};
    int                    m_editRule = -1;        // the dimension being typed in, and what it was before
    SketchRule             m_editRuleWas;
    std::vector<Shape>     m_editShapesWas;
    // The first dimension of a sketch sets the size of all of it: what it was before, and how it was looked at
    int                    m_firstSize = -1;       // the dimension, while its number is being typed
    Feature                m_firstWas;
    Vector3                m_firstTarget{};
    float                  m_firstDistance = 0;
    bool                   firstSizeFits() const;  // nothing else has a size yet
    void                   startFirstSize(int index);
    void                   scaleToFirst(Feature& sk, float value);
    void                   autoConstrainSketch();
    int                    m_showFree = -1;        // which of the things that can still move is shown moving (-1 = none)
    double                 m_showFreeFrom = 0;
    mutable std::vector<std::vector<Shape>> m_freePoses;  // the sketch on its way from the one end to the other
    mutable size_t         m_freePosesKey = 0;
    void                   drawFree(const Feature& sk) const;
    static bool            roundAt(const Feature& sk, const SketchRef& r);
    bool                   m_firstScales = true;   // (a setting)
    std::string            freeWords(const Feature& sk) const;
    void                   updateLabelDrag();
    void                   updateRuleEdit();
    void                   focusRule(int index);
    bool                 typeDimension();
    void                   placeRule(SketchRule r, Vector2 mouse, bool atMouse);
    void                   applyRule(SketchRule r);
    void                   applyRules(std::vector<SketchRule> rules);  // one step to undo
    std::vector<SketchRule> rulesFor(int kind, std::vector<SketchRef> refs) const;  // several things picked first, then the constraint
    float*                 sizeRule(Shape& s, RuleType t, SketchRef ref);  // the dimension that decides this size of a shape
    void                   ruleMenuPick(int id);
    const char*            ruleHint() const;
    void                   ruleTip();

    // Command search and the undo list (AppCommands.cpp)
    std::map<int, CmdEntry> m_cmdIndex;          // every ribbon tool seen so far, by id
    bool                   m_cmdOpen = false, m_cmdIndexing = false, m_cmdIndexedAll = false;
    std::string            m_cmdQuery;
    int                    m_cmdSel = 0;
    void                   recordCommand(int id, ui::Icon ic, const char* label, const char* tip, const std::string& shortcut, const Avail& on, bool sketching);
    void                   openCommandSearch(bool open, bool atMouse = false);
    void                   indexCommands();
    std::vector<CmdEntry>  commandMatches() const;
    void                   runCommand(const CmdEntry& e);
    bool                   commandKeys();
    void                   drawCommandSearch();
    std::string            describeChange(const Document& before, const Document& after) const;
    void                   openUndoList(float x);
    void                   undoSteps(int steps);

    // Components: other design files inserted as linked bodies (Components.cpp, App side in AppCommands.cpp)
    double                 m_lastLinkCheck = 0;
    void                   insertComponent(const std::string& given, std::optional<Vector3> at = {});  // at: the middle of its underside
    void                   checkComponents(bool force);   // rebuild the copies of changed component files

    // ---- assemblies (AppAssembly.cpp): components, dragging parts, joints with a preview, collision warnings ----
    struct PartDrag {
        int              body = -1;        // the body the mouse took hold of (-1 = none)
        bool             live = false;     // being dragged: the bodies are drawn moved, the design changes on release
        Vector3          grab{0, 0, 0};    // where on it
        std::vector<int> bodies;           // what goes along
        int              driver = -1;      // a joint that moves instead: the part turns or slides on it
        std::vector<int> keys;             // ... or everything it hangs on: dofKeys, the nearest joint first
        JointValues      values, hitValues;
        std::map<int, std::pair<float, float>> limits;
        Vector3          by{0, 0, 0}, base{0, 0, 0};
        bool             up = false;       // Shift: up and down
        Vector3          from{0, 0, 0};    // where the mouse was on the plane or line when this direction began
        Vector3          lo{0, 0, 0}, hi{0, 0, 0};             // the box round what is dragged
        std::vector<std::pair<Vector3, Vector3>> others;       // ... and round the other bodies: sides snap flush
        int              flush = 0;        // axes that did (bits)
        std::vector<int> hits;             // the bodies it runs into
        double           hitAt = 0, hitCost = 0;
        Vector3          hitBy{1e30f, 0, 0};
    };
    PartDrag               m_partDrag;
    bool                   canDrag(int body) const;
    void                   startPartDrag();
    void                   updatePartDrag();
    void                   endPartDrag(bool keep);
    void                   startJointDrag();
    void                   updateJointDrag(const Ray& ray, bool fine, bool shift);
    std::string            jointDragText() const;
    Matrix                 dragMatrix(int body) const;
    void                   drawPartDrag() const;
    std::string            lockedPart(const std::vector<int>& bodies) const;  // the name of one that is locked in place, or ""
    std::string            partName(int body) const;     // its component's name, or its own
    int                    selectedComponent() const;    // when exactly that is selected, else -1
    void                   selectPart(int body, bool add);
    void                   insertMenu();
    void                   insertAgain(int id);
    void                   makeComponent();
    void                   takeApart(int id);
    void                   renameComponent(int id);
    void                   removeComponent(int id);
    void                   lockComponent(int id);
    Avail                  needComponent() const;
    // Joints: the place on the face under the mouse, and the part shown where it would go
    std::vector<FacePoint> m_facePoints;
    std::vector<int>       m_facePointTris;
    int                    m_facePointBuild = -1, m_facePointSel = -1;
    Vector3                m_facePointCentre{0, 0, 0};
    void                   updateFacePoints();
    bool                   roundWall(Vector3& on);
    bool                   roundEnd(Vector3& on);
    void                   repickJoint(Feature& f);
    bool                   jointPick(EdgeRef& face, JointSnap& snap, int& body) const;
    std::string            addJointFace(Feature& f, EdgeRef face, JointSnap snap, int body, bool* swapped = nullptr) const;
    void                   jointClick();
    void                   drawJointHelp() const;
    // Collision warning
    bool                   m_warnCollisions = true;
    std::vector<Overlap>   m_clashes;
    int                    m_clashBuild = -1;
    double                 m_clashAt = 0, m_clashCost = 0;
    bool                   m_clashHover = false;
    Rectangle              m_clashBar{};             // where the warning is, kept out of the 3D view's clicks
    void                   updateClashes();
    void                   drawClashes() const;
    void                   drawClashBar();
    // A model dragged from the data panel into the view
    PartMesh               m_dropMesh;
    std::string            m_dropPath;
    Vector3                m_dropLo{0, 0, 0}, m_dropHi{0, 0, 0};
    bool                   dropSpot(Vector3& at) const;
    void                   dragFromPanel();
    void                   drawDropGhost();
    void                   componentPlace(Feature& f);   // the numbers in an inserted design's dialog
    std::set<int>          m_browserGroup;               // bodies of the component under the mouse in the browser
    bool                   inBrowser(int body) const { return body == m_browserBody || m_browserGroup.count(body) > 0; }
    int             pickBody(Vector3* point = nullptr) const;  // (point: where on it, as if nothing had moved) the body under the mouse, -1 = none
    void            updateBoxSelect();
    void            finishBoxSelect(Vector2 end);
    void            drawBoxSelect() const;
    // Right-click menu
    Vector2         m_rightDown{};
    bool            m_rightMoved = false;
    bool            m_rightArmed = false;   // right button went down in the 3D view: a click (not a drag) opens the menu
    Vector2         m_ctxPos{};
    void            openContextMenu(int group = -1);
    void            runContextPick(int id);
    // Export dialog: which bodies go into the STL / 3MF, and how
    bool            m_exportOpen = false;
    int             m_exportFormat = 0;    // 0 STL, 1 3MF, 2 STEP
    int             m_exportSplit = 0;     // STL: 0 one file, 1 one file per body, 2 laid out for printing
    std::set<int>   m_exportBodies;
    void            openExportDialog(int format);
    void            drawExportDialog();
    void            runExport();
    int             m_menuPick = -1;   // tool id picked from a menu, run on the next frame
    Rectangle       m_menuRect{};
    bool            m_menuClickTaken = false;
    std::vector<MenuItem> m_menuItems;
    void            setTheme(int index);
    void            cycleTheme();
    void            pickTheme(int index);  // switch and remember
    void            setUiScale(int percent);  // 0 = automatic
    void            stepUiScale(int dir);

    // DRAWING workspace (AppDrawing.cpp): a paper sheet with views of the part, dimensions, title block
    bool            m_drawingWs = false;
    // The part the way a sheet shows it: with smooth threads, or as it is
    const BuildResult& dwgBuild(const DrawingSheet& sheet);
    BuildResult     m_dwgPlain;             // with smooth threads, of build m_dwgPlainAt
    int             m_dwgPlainAt = -1;
    std::shared_ptr<BuildMemory> m_dwgMemory;
    dwg::Model      m_dwgModel;             // the views and what is in them
    int             m_dwgBuild = -1;        // m_buildCount the views were checked at
    double          m_dwgSum = 0;           // ...and a checksum of the triangles they came from
    bool            m_dwgHave = false, m_dwgExploded = false;
    std::vector<DrawingView> m_dwgExtra;    // the section and detail views as they were worked out last
    float           m_dwgZoom = 0;          // pixels per sheet mm, 0 = fit at the next frame
    Vector2         m_dwgOrigin{};          // where the sheet's top-left corner is on screen
    bool            m_dwgPanning = false;
    enum DwgTool { kDwgSelect, kDwgDim, kDwgSection, kDwgDetail, kDwgBalloon, kDwgNote, kDwgText, kDwgBase, kDwgProjected,
                   kDwgLinear, kDwgAligned, kDwgAngle, kDwgRadius, kDwgDiameter, kDwgOrdinate, kDwgBaseline, kDwgChain,  // (with kDwgDim: dwgMeasures)
                   kDwgCentreLine, kDwgCentreMark, kDwgPattern, kDwgExtend, kDwgSurface, kDwgFrame, kDwgDatum,
                   kDwgBreak, kDwgLine, kDwgRect, kDwgCircle, kDwgArc, kDwgGap, kDwgPicture, kDwgHoleNote, kDwgWeld };
    bool            dwgMeasures() const { return m_dwgTool == kDwgDim || m_dwgTool == kDwgHoleNote || (m_dwgTool >= kDwgLinear && m_dwgTool <= kDwgChain); }
    bool            dwgDraws() const { return m_dwgTool >= kDwgLine && m_dwgTool <= kDwgArc; }  // lines by hand
    bool            dwgSigns() const { return m_dwgTool == kDwgWeld || (m_dwgTool >= kDwgSurface && m_dwgTool <= kDwgDatum); }
    int             m_dwgTool = kDwgSelect;
    dwg::Pick       m_dwgSel, m_dwgHover;
    dwg::Pick       m_dwgDrag;              // being dragged with the button down
    bool            m_dwgDragMoved = false;
    Vector2         m_dwgDragStart{}, m_dwgDragFrom{}, m_dwgDragFrom2{};
    int             m_dwgStep = 0;          // tools: 0 first pick, 1 second point, 2 placing
    int             m_dwgDimView = 0, m_dwgSnapView = 0;
    int             m_dwgBeside = -1;  // the hole under the mouse, seen from the side (into the bores of the view)
    bool            m_dwgSnapOk = false, m_dwgCircleOk = false, m_dwgArcOk = false, m_dwgEdgeOk = false;  // what the tool would take now
    Vector2         m_dwgSnap{}, m_dwgP1{}, m_dwgP2{};
    dwg::Circle     m_dwgCircle;
    dwg::Arc        m_dwgArc;
    using DwgEdge = std::pair<Vector2, Vector2>;
    DwgEdge         m_dwgEdge{}, m_dwgEdge1{};  // under the mouse, and picked first
    bool            m_dwgHasEdge = false;       // the first pick was an edge
    int             m_dwgMore = 0;              // baseline and chain: placed so far, the next point adds one; ordinate: the origin is picked
    void            dwgAngleTo(const dwg::Layout& l, Vector2 ms);  // the angle between the two edges, on the side of the mouse
    void            dwgMeasureClick(const dwg::Scene& sc);
    void            dwgAddDim(DrawingDim d);
    void            dwgMarkClick(const dwg::Scene& sc);
    void            dwgAlignBalloons(const dwg::Scene& sc);
    DrawingShape    m_dwgDraw;                  // being drawn: the points clicked so far
    std::vector<Vector2> m_dwgDragPts;          // a shape's points when the drag began
    float           m_dwgDragK = 1;             // ...and the scale of its view
    int             m_dwgHandle = -1;           // the corner of the picked shape or picture, or side of a break, under the mouse
    std::vector<Vector2> dwgHandles(const dwg::Layout& l) const;  // of what is picked, sheet mm
    void            dwgDrawPoint(const dwg::Scene& sc, Vector2 ms);  // where the next point would go
    void            dwgDrawClick();
    void            dwgDrawDone();
    float           dwgStepSize(const dwg::Layout& l, int view) const;  // points are rounded to this
    void            dwgBreakClick(const dwg::Scene& sc);
    void            dwgToggleGaps(const dwg::Pick& p);
    bool            dwgCanGap(const dwg::Pick& p) const;
    void            dwgAddPicture(const std::string& given = "");
    void            dwgHoleTable();
    void            dwgBendTable();
    void            dwgAddRevision();
    void            dwgTurn();
    void            dwgOpenSheet(int i);
    void            dwgContextMenu(const dwg::Scene& sc);
    Avail           dwgNeedsTurnable() const;
    int             m_dwgSheet = 0;             // the sheet m_dwgModel was worked out for
    int             m_dwgProjection = 0;        // ...and its projection
    bool            m_dwgCard = false;          // the card on the right is open: about what is picked...
    bool            m_dwgSheetCard = false;         // ...or, when nothing is, the settings of the sheet
    float           m_dwgCardH = 0;             // height of the card on the right, from the last frame
    float           m_dwgTreeH = 0;
    bool            m_dwgTreeOpen = true;
    float           m_dwgSheetScroll = 0;
    Vector2         m_dwgRightDown{};
    dwg::Pick       m_dwgRightOn;             // what the right button went down on
    Rectangle       dwgCardRect() const;        // empty when it is closed
    Rectangle       dwgTreeRect() const;
    Rectangle       dwgBarRect() const;         // the sheets at the bottom
    std::vector<Texture2D> m_dwgThumbs;         // a small picture of every sheet
    std::map<uint64_t, Texture2D> m_dwgPictures;  // shaded views on the graphics card
    std::vector<Texture2D> m_dwgOldPictures;      // ...not used any more: freed before the next frame
    size_t          m_dwgThumbUndo = 0;
    void            drawDwgSheetSettings(const dwg::Scene& sc);
    void            drawDwgTitleSettings(const dwg::Scene& sc);
    bool            m_dwgTitleTab = false;      // the sheet settings show the title block
    float           m_dwgCardScroll = 0;
    std::vector<std::pair<int, std::string>> m_dwgTexts;  // the text boxes in the card, for Tab
    dwg::Templates  m_dwgTemplates;
    bool            m_dwgTemplatesRead = false;
    std::string     m_dwgTemplateName;          // typed or used last
    dwg::Templates& dwgTemplates();
    void            dwgStartFromTemplate();
    bool            dwgReadPicture(const std::string& given, DrawingPicture& p);
    void            dwgAddLogo(const std::string& given = "");
    int             m_dwgThumbAt = 0;           // the frame to redo the open one's
    void            dwgUpdateThumbs();
    void            dwgForgetThumbs();
    void            drawDwgTree(const dwg::Scene& sc);
    void            drawDwgSheets();
    static Image    sheetPicture(const dwg::Scene& sc, int w);
    int             m_dwgHoverBody = 0;     // balloon tool: the body under the mouse
    DrawingDim      m_dwgPending;
    DrawingSheet    m_dwgBefore;            // the sheet before a view, balloon or note was added, for Esc
    void            setDwgTool(int tool);
    void            dwgCancel();            // Esc, or another tool, halfway through placing something
    void            dwgPlace(const dwg::Scene& sc, Vector2 at);  // the new view, balloon or note follows the mouse
    void            dwgDragTo(const dwg::Scene& sc, Vector2 at);
    void            dwgDelete();
    DrawingDim*     dwgSelectedDim();       // the picked dimension; an automatic one gets its own settings the first time
    DrawingDim&     dwgAutoEdit(const std::string& key);
    void            dwgFocus(int id, const std::string& text);
    bool            dwgText(int id, const char* label, std::string& value, const std::string& ghost = "");
    void            drawDwgSelection(const dwg::Scene& sc);
    std::string     m_scriptDrawing;        // testing: --drawing-export f (.pdf / .dxf)
    void            enterDrawing(bool on);
    void            updateDrawingViews();
    enum DwgFile { kDwgPdf, kDwgDxf, kDwgCsv };
    void            exportDrawing(DwgFile kind, const std::string& given = "");
    std::string     drawingFileTitle() const;
    std::string     drawingHint() const;
    Rectangle       drawingArea() const;
    void            drawingKeys();
    void            drawingInput();
    void            drawDrawingSheet();
    void            drawDrawingPanel();

    // RENDER workspace (AppRender.cpp): materials, environment light, soft shadows, floor, big PNGs
public:
    struct RenderGpu;
    struct RenderGpuFree { void operator()(RenderGpu* g) const; };
private:
    std::unique_ptr<RenderGpu, RenderGpuFree> m_rgpu;  // shaders, pictures and the ray tracer's work, made on first use (RenderView.h)
    bool            m_renderWs = false;
    bool            m_renderRefine = true;   // trace the view while nothing moves
    int             m_renderPasses = 0;      // passes in the traced view so far
    std::string     m_scriptRender;          // tests: --render-export f
    int             m_scriptRenderSamples = 0;
    void            enterRender(bool on);
    void            ensureRenderGpu();
    void            fillRenderItems();
    std::function<std::shared_ptr<const pt::Scene>()> traceScene(const Camera3D& cam);
    uint64_t        renderSceneStamp() const;
    void            renderViewPasses();
    void            showRenderView();
    bool            renderPng(const std::string& path, int W, int H, int samples);
    void            waitForRender();
    void            makeMaterialPreviews();
    void            drawRenderWorkspace();
    bool            renderPanelHit() const;
    std::string     renderHint() const;
    void            renderKeys();
    // what a click in the view does, and what is picked: bodies (m_selBodies) or faces
    struct RenderPick { int body = -1, face = -1; Vector3 at{}; EdgeRef ref; };
    enum class RenderPlace { None, Focus, Decal };
    RenderPlace     m_renderPlace = RenderPlace::None;
    bool            m_renderPickFaces = false;
    std::vector<RenderPick> m_renderFaces;
    int             m_renderBuilt = -1;      // m_buildCount they belong to
    bool            renderFacesReady();
    int             renderFaceAt(int body, Vector3 p, Vector3 n) const;
    bool            renderPick(RenderPick& p);
    RenderFace*     renderFaceOf(const RenderPick& p);
    void            renderFacesChanged();
    void            renderClick();
    void            drawRenderPicks();
    // materials
    int             m_renderDragMat = -1;    // the ball being dragged out of the library
    bool            m_renderDragged = false; // ... and it has moved
    Vector2         m_renderDragFrom{};
    void            applyMaterial(int m);
    void            applyMaterialTo(int m, const std::vector<RenderPick>& faces, const std::vector<int>& bodies);
    bool            ownRenderFaces(const std::vector<RenderPick>& faces);
    void            dropRenderFaces(const std::vector<RenderPick>& faces);  // back to the material of the body
    void            dropMaterial(int m);
    // decals
    int             m_decal = -1;            // the chosen one
    bool            m_decalDrag = false, m_decalMoved = false;
    Vector3         m_decalGrab{};
    RenderDecal     m_decalNew;              // waits for a click on a face
    static void     decalFrame(Vector3 out, float turn, Vector3& right, Vector3& up);
    void            addDecal(const std::string& given = "");
    void            placeDecal(const RenderPick& p);
    void            removeDecal(int i);
    int             decalAt(int body, Vector3 p) const;
    void            dragDecal();
    // surroundings
    void            renderAround();
    void            loadSurroundings(const std::string& given = "");
    // finished pictures
    void            startRender();
    void            stopRender();
    void            watchRender();
    void            keepRender();
    void            readShots();
    void            loadShots();
    void            openShot(int i);
    void            openGallery();
    bool            renderWindowOpen() const;
    void            saveShotAs();
    void            deleteShot(int i);
    void            captureView();
    // the panel and the window with a finished picture (AppRenderPanel.cpp)
    int             m_renderTab = 0;         // 0 materials, 1 decals, 2 scene, 3 camera, 4 picture
    int             m_renderSlider = -1;     // the slider being dragged
    int             m_renderColour = 0;      // the colour picker that is open: 1 material, 2 backdrop
    Vector3         m_renderHsv{};
    std::string     m_renderSearch, m_renderHex;
    int             m_renderGroup = 0;       // 0 = all
    float           m_renderShift = 0, m_renderTall = 0;  // how far it is scrolled, and how high it is
    float           m_shotShift = 0;
    void            showRenderTab(int tab);
    void            drawRenderPanel();
    void            drawRenderWindow();
    bool            renderColour(Color& c, float x, float& y, float w);

    // SHEET METAL tab (AppSheet.cpp): sheet from a sketch, flanges, bends, unfold, flat DXF
    struct SheetPickEdge { int owner = 0, seg = 0; Vector3 a{}, b{}; };
    std::vector<SheetPickEdge> m_sheetPickEdges;  // edges the flange being edited can go on
    int             m_sheetPickBuild = -1;        // m_buildCount they were worked out at
    int             m_sheetHoverEdge = -1;
    std::string     m_scriptSheetDxf;             // testing: --sheet-dxf f
    int             currentSheet() const;
    bool            editingFlange() const;
    void            startSheet();
    void            startFlange(int hem = 0);
    void            startBend();
    bool            sheetPickOk(int sketchId, int shapeId);
    void            setupSheetFeature(Feature& f);
    void            focusSheetField(const Feature& f);
    std::string     sheetSummary(const Feature& f) const;
    void            toggleUnfold();
    void            exportFlatDxf(const std::string& given = "");
    float           m_sheetPickThick = 1;
    void            toggleSheetEdge(Feature& f, const SheetPickEdge& e);
    bool            inFlange(const Feature& f, const SheetPickEdge& e) const;
    void            drawBendLines();
    void            dwgAddFlat();  // a flat pattern on the drawing: a base view that looks at the unfolded sheet
    void            refreshSheetPick();
    void            sheetHover();
    void            sheetClick();
    void            drawSheetEdges3D();
    void            drawSheetPickPanel(float x);
    bool            drawSheetDialog(Feature* f);
    void            drawFlangeDialog(Feature* f);
    void            drawSheetRules(Feature* f);
    sheet::Layout   m_sheetNow;                   // the flat pattern of sheet m_sheetNowId, worked out at build m_sheetNowBuild
    std::string     m_sheetNowError, m_sheetNote;  // ... or why there is none, and what isn't in it
    int             m_sheetNowId = -1, m_sheetNowBuild = -1;
    const sheet::Layout* sheetNow(int id);
    Document        docNow() const;               // the design up to the marker in the timeline
    Vector3         sheetPosed(int id, Vector3 p, bool direction = false) const;  // from where the sheet was made to where it is now
    bool            sheetIsFlat(int id) const;    // unfolded by a step in the timeline
    void            startHem();
    void            startContourFlange();
    const Feature*  convertTool() const;          // the open dialog, when it makes a sheet of a solid
    void            startConvert();
    void            convertHover();
    void            convertClick();
    void            convertFace(Feature& f, int tri);
    void            drawConvert3D();
    void            drawConvertDialog(Feature* f);
    void            edgeAtLine(Feature& f);
    void            addUnfold(bool flat);         // the steps Unfold and Refold
    void            foldAgain();                  // stop showing flat patterns: something is going to be done to the part
    void            drawFlatBar();
    bool            flangeArrow(const Feature& f, Vector3& tip, Vector3& out) const;
    int             sheetEdgeAt(const EdgeRef& e) const;  // in m_sheetPickEdges, -1 = none

    // ---- library: home screen, data panel, projects (AppHome.cpp) ----
    enum class Page { Home, Models, Examples, Project, Trash };
    enum class Modal { None, Save, Unsaved, Name, Confirm, Note };
    lib::Library    m_lib;
    double          m_libScanned = -100;       // when the folders were read last
    bool            m_home = false;            // the home screen is showing (the design stays open behind it)
    bool            m_dataOpen = false;        // the data panel beside the 3D view
    Page            m_page = Page::Home;
    std::string     m_project;                 // the project on the home screen ...
    bool            m_projectDocs = false;     // ... and its DOCUMENTATION tab
    std::string     m_dataProject;             // the project in the data panel ("" = models without one)
    std::string     m_libSel;                  // path of the picked model
    std::string     m_libQuery, m_dataQuery;   // search boxes
    bool            m_libList = false;         // rows instead of pictures
    bool            m_libByName = false;       // sorted by name instead of newest first
    float           m_libScroll = 0, m_libContentH = 0, m_navScroll = 0, m_navContentH = 0;
    float           m_dataScroll = 0, m_dataContentH = 0, m_detailScroll = 0, m_detailContentH = 0;
    std::string     m_dragModel;               // a model being dragged to a project
    Vector2         m_dragStart{};
    bool            m_dragLive = false;
    std::string     m_lastClickPath;           // double click on a model
    double          m_lastClickAt = -10;
    std::vector<Rectangle> m_clips;            // nested scrolling areas: only what shows can be clicked
    std::vector<std::function<void()>> m_later;        // done at the start of the next frame, not while drawing lists
    std::vector<std::function<void()>> m_menuActions;  // what the rows of menu 96 do (picks 7000+)
    float           m_menuY = 0;               // menu 96: where it opens
    void            later(std::function<void()> f) { m_later.push_back(std::move(f)); }
    void            runLater();
    void            initLibrary(const std::string& root);
    void            scanLibrary(bool now = false);
    void            focusSearch();
    std::string     noteText(const std::string& path, int64_t time);  // cached, for searching
    std::map<std::string, std::pair<int64_t, std::string>> m_noteTexts;
    std::vector<lib::Doc> docsAbout(const lib::Model& m);  // the notes that show or name it
    void            openModel(const std::string& path);  // also "demo:33", an example
    void            newModelIn(const std::string& project);
    void            newProject(std::function<void(const std::string&)> then = nullptr);
    void            moveMenu(const lib::Model& m, float x, float y);
    void            renameModel(const lib::Model& m);
    void            deleteModel(const lib::Model& m);
    void            goHome(Page page = Page::Home, const std::string& project = "", bool docs = false);
    void            leaveHome();
    void            toggleDataPanel();
    std::string     openProject() const;       // the project the open design is in
    // Rename, move, delete...: runs it, then lets the open design, its links and the lists follow
    bool            changeLibrary(const std::function<bool(lib::Moved&, std::string&)>& op);
    void            insertFromLibrary(const std::string& path);
    void            takeDroppedFiles();
    void            homeKeys(bool ctrl, bool shift);
    void            drawHome();
    void            drawNav(Rectangle r);
    void            drawModelPages(Rectangle r);
    void            drawModelDetails(Rectangle r, const lib::Model& m);
    void            drawDataPanel();
    void            drawMessage();
    void            modelMenu(const lib::Model& m);
    void            docMenu(const lib::Doc& d);
    void            projectMenu(const std::string& name);
    void            addAction(ui::Icon icon, const std::string& label, std::function<void()> f, bool enabled = true, const std::string& shortcut = "", bool active = false, const char* why = "");
    void            openActions(float x, float y);  // show the rows added with addAction (after clearing m_menuItems)
    void            clearActions();
    bool            hot(Rectangle r) const;    // the mouse is on it and nothing lies over it
    bool            clicked(Rectangle r);
    void            pushClip(Rectangle r);
    void            popClip();
    bool            homeButton(int id, Rectangle r, ui::Icon icon, const char* tip, bool active = false, bool enabled = true);
    void            searchField(int id, Rectangle r, std::string& value, const char* hint);
    float           scrollArea(Rectangle r, float& scroll, float contentH);  // wheel + scroll bar; returns the offset
    bool            modelCard(const lib::Model& m, Rectangle r, const std::string& sub);
    void            modelRow(const lib::Model& m, Rectangle r, bool wide);
    void            modelInput(const lib::Model& m, Rectangle r);
    std::vector<lib::Model> sortedModels(std::vector<lib::Model> v) const;
    int             versionCount(const std::string& path) { return (int)versionsOf(path).size(); }
    struct Versions { std::string head; std::vector<vc::Commit> log; double checked = -200; };
    std::map<std::string, Versions> m_versionCache;  // by path
    const std::vector<vc::Commit>& versionsOf(const std::string& path);

    // Preview pictures of models and drawings
    struct Preview { Texture2D model{}, drawing{}; lib::Info info; int64_t time = 0; bool ready = false, asked = false; };
    std::map<std::string, Preview> m_previews;  // by path ("demo:33" for an example)
    std::vector<std::string> m_previewJobs;     // to be made, one per frame, before the window is drawn
    int             m_previewLoads = 0;         // read from disk this frame (a few at a time)
    const Preview&  preview(const std::string& path, int64_t time);
    void            runPreviewJob();
    void            forgetPreview(const std::string& path);
    void            drawPreview(const std::string& path, int64_t time, Rectangle r);
    static void     drawCover(Texture2D t, Rectangle r);  // fitted into r
    Image           renderModel(const Document& doc, const BuildResult& b, int w, int h);
    Image           renderDrawing(const Document& doc, const BuildResult& b, const std::string& title, int w);

    // Questions in the middle of the window; nothing else works until they are answered
    Modal           m_modal = Modal::None;
    std::string     m_suggestName;             // for the save box: the name of the example this came from
    std::string     m_saveName, m_saveProject, m_saveNewProject, m_modalError;
    bool            m_saveNaming = false, m_saveList = false, m_saveCopy = false;
    float           m_saveScroll = 0;
    std::function<void()> m_afterSave;
    Texture2D       m_savePicture{};           // the design as it looks now, in the save box
    std::string     m_modalTitle, m_modalText, m_modalButton, m_modalValue;
    std::vector<std::string> m_modalLines;     // Note: the paragraphs in it
    void            showNote(const std::string& title, const std::vector<std::string>& lines);
    std::function<std::string(const std::string&)> m_modalName;  // gives back what is wrong, or ""
    std::function<void()> m_modalDo;
    void            openSaveBox(bool copy);
    void            askName(const std::string& title, const std::string& value, std::function<std::string(const std::string&)> f);
    void            askConfirm(const std::string& title, const std::string& text, const std::string& button, std::function<void()> f);
    void            closeModal();
    void            confirmModal();            // Enter, or the blue button
    void            drawModal();
    void            focusField(int id, const std::string& value);

    // ---- documentation of a project (AppNotes.cpp) ----
    std::string     m_docSel;                  // path of the note or file being shown, or "drawing:<model path>"
    std::string     m_notePath;                // the note in the editor
    std::string     m_noteSaved;               // what is in its file
    note::Editor    m_note;
    bool            m_noteFocus = false, m_noteDragging = false, m_noteFollow = false;
    double          m_noteChanged = -1;        // unsaved typing since then (-1 = none)
    void            reloadNote();              // the file was changed by something else
    void            addFiles(const std::string& project, const std::vector<std::string>& files);
    void            drawFileView(Rectangle r, const lib::Doc& d);
    void            drawDrawingView(Rectangle r, const lib::Model& m);
    std::string     sheetText(const std::string& modelPath, int64_t time);  // "A4, 1:5"
    std::map<std::string, std::pair<int64_t, std::string>> m_sheetTexts;
    float           m_noteScroll = 0, m_noteH = 0, m_noteGoalX = -1, m_docScroll = 0, m_docContentH = 0;
    struct NoteRow { int line = 0, from = 0, to = 0; float x = 0, y = 0, h = 0; int size = 16; bool bold = false; };
    std::vector<NoteRow> m_noteRows;           // the wrapped lines as laid out last
    std::map<int, Rectangle> m_noteEmbeds;     // line -> where its card is
    struct Picture { Texture2D tex{}; int64_t time = 0; bool failed = false; };
    std::map<std::string, Picture> m_pictures;
    void            openDoc(const std::string& path);
    void            flushNote();               // write the note if it changed
    void            noteEdited();
    void            newNote(const std::string& project);
    void            noteKeys(bool ctrl, bool shift);
    void            drawDocsPage(Rectangle r);
    void            drawNoteEditor(Rectangle r, const lib::Project& p);
    void            layoutNote(float x, float w);
    note::Pos       noteHit(Vector2 m) const;
    float           noteCharX(const NoteRow& row, int ch) const;
    const Texture2D* picture(const std::string& path, int64_t time);
    void            openDrawingOf(const std::string& modelPath);

    std::string m_message;
    double      m_messageTime = -100;
    bool        m_messageDone = false;  // with a green tick: something was saved
    void        messageDone(const std::string& text) { message(text); m_messageDone = true; }
    std::string m_startPage;            // screenshots: --home and friends
    std::string m_startDoc;
    int         m_frame = 0;
    std::string m_screenshot;
    std::string m_picturePending;  // a picture to render at the start of the next frame
    int   m_sliderParam = -1;      // parameter whose slider is being dragged
    float m_sliderLo = 0, m_sliderHi = 0;
    std::string m_scriptExport;
    // --monkey: random clicks and keys for testing (Monkey.cpp)
    void monkeyStart();
    void monkeyStep();
    void monkeyKey(int key, int with = 0);
    void monkeyProblem(const std::string& what);
    double monkeyCompare(const Document& doc, const BuildResult& quick);
    int  m_monkeyCount = 0, m_monkeyDone = 0, m_monkeyBad = 0;
    std::mt19937 m_monkeyDice;
    double m_monkeyTime = 0;
    std::deque<std::function<void()>> m_monkeyTodo;
    std::vector<int> m_monkeyChars;
    bool        m_bench = false;        // --bench: time the slow parts on the open design, print them and quit
    void        runBench();
};
