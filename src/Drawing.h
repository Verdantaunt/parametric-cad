#pragma once
// Technical drawings: flat views of the part (front, top, side, isometric) with hidden lines,
// section and detail views, dimensions, notes, a parts list with balloons and a title block, laid out on a paper sheet. Drawn on screen and written as PDF or DXF.
//
// Sheet coordinates are millimetres on the paper, x to the right and y DOWN from the top-left corner.
// View coordinates are millimetres on the part, seen along the view direction: x to the right, y UP.

#include "Bores.h"
#include "Document.h"
#include "Geometry.h"
#include "Modeler.h"
#include "raylib.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace dwg {

// Views are numbered by slot: the four below, then the section and detail views (4 + index in DrawingSheet::views).
enum View { Front = 0, Top = 1, Side = 2, Iso = 3, FirstExtra = 4 };
const char* viewName(int view);
std::string slotName(const DrawingSheet& sheet, int slot);  // "Front", "Section A-A", "Base view (Back)"...
// How a view is drawn
enum Style { Lines = 0, WithHidden = 1, Shaded = 2, ShadedHidden = 3 };
extern const char* const kStyleNames[4];
// What a base view can look at: six flat sides, then four corners
extern const char* const kOrientNames[10];
constexpr int kFlatOrients = 6;

// Screen-right (u), screen-up (v) and looking direction of a view, in model space.
void viewAxes(int view, Vector3& u, Vector3& v, Vector3& dir);
struct Axes { Vector3 u{1, 0, 0}, v{0, 1, 0}, dir{0, 0, -1}; };
Axes orientAxes(int orient);
// Seen from the side a projected view was put on: first angle draws what you see from the left on the right.
Axes projectedAxes(const Axes& parent, Vector2 side, bool firstAngle);

// Triangles and the body each one belongs to.
struct Mesh {
    std::vector<Triangle3> tris;
    std::vector<int>       body;
    std::vector<Bore>      bores;   // holes and shafts in it (sections: in the part before it was cut)
};

struct Circle {
    Vector2 c{0, 0};
    float   r = 0;
    bool    hidden = false;  // most of it is behind the part
    bool    hole = false;    // you look into it: the middle lies deeper than the rim
};
struct Arc {
    Vector2 c{0, 0};
    float   r = 0, a0 = 0, a1 = 0;  // from a0 counterclockwise to a1, radians (view axes, a1 > a0)
};

// A view as a picture, for the shaded styles. Rows from the top.
struct Shade {
    int      w = 0, h = 0;
    std::vector<unsigned char> rgba;
    uint64_t id = 0;   // a new one for every picture made
    double   key = 0;  // size and colours it was made for
};

// A cut face in a section view: outlines and holes (even-odd) in view mm. Every body gets its own hatching.
struct CutFace {
    int body = 0, style = 0;
    std::vector<Polygon2> loops;
};

// What one view shows: lines joined into polylines where they meet.
struct BendMark {            // on a flat pattern: where it is bent, and "UP 90 R1.5"
    Vector2 a{0, 0}, b{0, 0};
    std::string note;
    float   angle = 90, radius = 0;
    bool    down = false;
};
struct ViewGeom {
    std::vector<std::vector<Vector2>> visible, hidden;
    std::vector<Circle> circles;
    std::vector<Arc>    arcs;                          // round pieces of the lines you see (fillets)
    std::vector<std::pair<Vector2, Vector2>> straight; // and the straight ones: edges the tools can pick
    Vector2 lo{0, 0}, hi{0, 0};   // bounding box of everything (view mm)
    std::vector<std::vector<Vector2>> thin;            // threads: the thin lines
    struct Axis { Vector2 a{0, 0}, b{0, 0}; bool seen = true; };
    std::vector<Axis>   axisLines;                     // the middles of holes and shafts seen from the side; seen = not of a hidden hole
    bool empty = true;
    std::vector<Vector2> points;  // line ends: where the dimension tool snaps
    Axes axes;
    std::shared_ptr<const Mesh> mesh;  // what was projected
    std::map<int, Vector2> anchors;    // body -> a point on it you can see (where a balloon can point)
    std::vector<CutFace> cut;          // section views
    std::vector<BendMark> bends;       // flat patterns
    bool    clipped = false;           // detail views: only what is inside this circle
    Vector2 clipC{0, 0};
    float   clipR = 0;
    mutable std::shared_ptr<const Shade> shade;  // kept until the size or the colours change
};
std::shared_ptr<const Shade> pictureShade(const DrawingPicture& p);  // the picture file, read (nullptr = it can't be)
std::shared_ptr<const Shade> shadeView(const ViewGeom& g, float pxPerMm, const std::map<int, Color>& colours);

// Project the part's triangles into one view: sharp edges and outlines (silhouettes), split into the
// parts you can see and the parts hidden behind the part.
ViewGeom projectView(const std::vector<Triangle3>& tris, int view);
// For a section: the cut faces and how far along axes.dir they are. Their outlines are drawn from `cut`, not from
// the triangles that fill them.
ViewGeom projectMesh(std::shared_ptr<const Mesh> mesh, const Axes& axes, const std::vector<CutFace>& cut = {}, float cutAt = 0);
// The round piece of a view for a detail view.
ViewGeom clipView(const ViewGeom& g, Vector2 c, float radius);
// The body you see at a point of a view (0 = none).
int bodyAt(const ViewGeom& g, Vector2 p);
// Which way a section view looks: its axes, from the parent's and the cutting line.
Axes sectionAxes(const Axes& parent, const DrawingView& v);

// Size and shape of a body in numbers that do not change when it is moved or turned.
struct BodyShape {
    int    body = 0;
    double volume = 0, area = 0;
    double spread[3] = {0, 0, 0};  // how far the material is from the middle, along the body's own axes (mm)
    int    hand = 0;               // -1 / +1: tells a part from its mirror image, 0 = the same either way
};
BodyShape bodyShape(int body, const std::vector<Triangle3>& tris);
bool sameShape(const BodyShape& a, const BodyShape& b);

// Everything worked out from the part: the views of a sheet and the shapes of the bodies.
struct FlatSheet {
    std::shared_ptr<const Mesh> mesh;  // in the world, where the plate lies
    Axes axes;                         // looking down on it
    struct Bend { Vector3 a, b; std::string note; float angle = 90, radius = 0; bool down = false; };
    std::vector<Bend> bends;
};
struct Model {
    std::vector<ViewGeom>  views;   // by slot
    std::vector<BodyShape> bodies;  // the bodies that are shown
    std::map<int, FlatSheet> flats; // by sheet metal step
};
// Work out the flat patterns that views of `sheet` show and that aren't in `m` yet. Before refresh; clear m.flats when the part changed.
void readFlats(Model& m, const Document& doc, const BuildResult& b, const DrawingSheet& sheet);
void buildViews(Model& m, const BuildResult& b, const std::set<int>& hidden, bool exploded);          // slots 0..3, bodies
void buildExtraViews(Model& m, const BuildResult& b, const std::set<int>& hidden, const DrawingSheet& sheet);  // slots 4..
// The same for a sheet that is open: everything that sits on a view first moves along with the corners it was placed on,
// so a dimension still measures the same thing when the part changed. standard = work out slots 0..3 and the bodies too.
void refresh(Model& m, const BuildResult& b, const std::set<int>& hidden, DrawingSheet& sheet, bool standard);
// Note where the corners are now, for every view something sits on. Call after things were added.
void remember(DrawingSheet& sheet, const Model& m);
// Turn a view a quarter counterclockwise on the sheet, with everything on it.
void turnView(DrawingSheet& sheet, int slot);
// Take a view off the sheet, with the details and sections taken from it, and what sits on it.
void removeView(DrawingSheet& sheet, int slot);
std::string nextLetter(const DrawingSheet& sheet);
// Flat views can be measured in (not the isometric view, or details of it).
bool isFlat(const DrawingSheet& sheet, int slot);
// The circle through the middles of equal holes that `hole` is one of: at least three on it. False = there is none.
bool holeCircle(const ViewGeom& g, const Circle& hole, Vector2& middle, float& radius);
// Views a section can be cut through and others projected from
bool canProject(const DrawingSheet& sheet, int slot);
int  styleOf(const DrawingSheet& sheet, int slot);
// Where things can be placed exactly: corners, line ends, hole centres, and where edges were carried on to
std::vector<Vector2> snapPoints(const DrawingSheet& sheet, const ViewGeom& g, int slot);
bool canBreak(const DrawingSheet& sheet, int slot);  // views a stretch can be left out of
// What was drawn by hand on a view, for the tools to pick: straight pieces, circles, corners and middles
std::vector<std::pair<Vector2, Vector2>> shapeEdges(const DrawingSheet& sheet, int slot);
std::vector<Circle> shapeCircles(const DrawingSheet& sheet, int slot);
std::vector<Vector2> shapePoints(const DrawingShape& s);
bool arcThrough(Vector2 a, Vector2 b, Vector2 by, Vector2& c, float& r, float& from, float& to);  // false = they are on a line
bool lineCross(Vector2 a, Vector2 b, Vector2 c, Vector2 d, Vector2& at);  // of the endless lines; false = parallel

// The parts list: equal bodies share a line.
struct PartItem {
    int number = 0;
    std::vector<int> bodies;
    std::string name, material;
};
std::vector<PartItem> partItems(const Document& doc, const std::vector<BodyShape>& bodies);

// Standard scales, biggest first: 10:1 ... 1:100
extern const float kScales[];
extern const int   kScaleCount;
std::string scaleText(float scale);
const char* paperName(int paper);
constexpr int kPaperCount = 9;  // A4 to A0, then the American A to D
Vector2 paperSize(int paper, bool portrait = false);  // mm
float fitScale(float most);    // the biggest standard scale that is no bigger than this

// How lengths are written
struct Units {
    int unit = 0, decimals = -1;  // DrawingSheet::units, ::decimals
    bool  inch() const { return unit == 1 || unit == 3; }
    float per() const { return inch() ? 25.4f : 1.0f; }  // mm in one of them
};
std::string lengthText(float mm, const Units& u, bool both = true);  // "25", ".984", "25 [.984]"

// A stretch left out of a view, as it is drawn (from < to, view mm)
struct Cutout {
    int   index = 0;      // in sheet.breaks
    bool  level = false;
    float from = 0, to = 0, gap = 4;
    int   style = 0;
};

// Where everything goes on the sheet.
struct Layout {
    Units units;
    Vector2 paper{297, 210};
    float   scale = 1;        // front, top and side views
    float   isoScale = 1;     // the isometric view may be smaller to fit its corner
    Rectangle frame{}, titleBlock{};
    // by slot
    std::vector<char>      shown;
    std::vector<Vector2>   centre;  // sheet position of the middle of each view
    std::vector<Vector2>   mid;     // ...and the view point that sits there
    std::vector<Rectangle> box;     // each view's outline on the sheet
    std::vector<float>     scales;
    std::vector<std::vector<Cutout>> cuts;  // sorted, never over each other
    std::vector<Vector2>   midRun;          // views with cuts: run() of the point in the middle
    // Parts list: blocks of partsRows lines side by side (header at the bottom, item 1 just above it)
    Rectangle parts{};
    int       partsRows = 0, partsCount = 0;
    float     partsRowH = 6;
    Rectangle partsRow(int i) const;     // -1 = the header of the first block
    bool    has(int view) const { return view >= 0 && view < (int)shown.size() && shown[view]; }
    float   viewScale(int view) const { return scales[view]; }
    bool    broken(int view) const { return view >= 0 && view < (int)cuts.size() && !cuts[view].empty(); }
    float   run(int view, bool level, float t) const;    // how far along the sheet a place in the view is (mm), the cuts taken off
    float   place(int view, bool level, float r) const;  // ...and back
    bool    gone(int view, Vector2 p) const;             // in a stretch that is left out
    // A line of a view on the sheet: in pieces when a stretch of it is left out
    std::vector<std::vector<Vector2>> trim(int view, const std::vector<Vector2>& line) const;
    // The pieces of a view, view mm (one when nothing is left out)
    std::vector<std::pair<Vector2, Vector2>> pieces(int view, Vector2 lo, Vector2 hi) const;
    Vector2 toSheet(int view, Vector2 p) const { if (broken(view)) return {centre[view].x + run(view, false, p.x) - midRun[view].x, centre[view].y - (run(view, true, p.y) - midRun[view].y)};
                                                 float k = viewScale(view); return {centre[view].x + (p.x - mid[view].x) * k, centre[view].y - (p.y - mid[view].y) * k}; }
    Vector2 toView(int view, Vector2 s) const { if (broken(view)) return {place(view, false, s.x - centre[view].x + midRun[view].x), place(view, true, centre[view].y - s.y + midRun[view].y)};
                                                float k = viewScale(view); return {mid[view].x + (s.x - centre[view].x) / k, mid[view].y - (s.y - centre[view].y) / k}; }
};
Layout layoutSheet(const DrawingSheet& sheet, const std::vector<ViewGeom>& g, int items = 0);

// Overall sizes, the steps of a turned part and hole diameters for the flat views, with the changes in sheet.autoEdits.
// Without a layout the sizes are right, but not how far out they stand.
std::vector<DrawingDim> autoDimensions(const DrawingSheet& sheet, const std::vector<ViewGeom>& g, const Layout* l = nullptr);

// The hole that a circle in a view is part of (index in g.mesh->bores), -1 = none. A counterbore belongs to its hole.
int boreAt(const ViewGeom& g, Vector2 c, float r);
inline bool endsWith(const std::string& s, const std::string& end) { return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0; }
// The hole a note (kind 3 or 8) is about, -1 = none
int boreOf(const DrawingDim& d, const ViewGeom& g);
// Fill in what a diameter says about its hole. false = there is no hole there (any more).
bool describeHole(DrawingDim& d, const ViewGeom& g, const Units& u);
// How often the same hole is in this view
int sameHoles(const ViewGeom& g, int bore);
// Seen from the side: the hole whose middle line is at p (within `near`, view mm), -1 = none. `mouth` = where it opens.
int boreBeside(const ViewGeom& g, Vector2 p, float near, Vector2& mouth);
// Is the size between two points straight across a round hole or shaft, so that it is a diameter?
bool acrossRound(const ViewGeom& g, Vector2 a, Vector2 b);
// Texts can have the signs for depth, counterbore and countersink in them. No font has those, so they are drawn as lines.
#define SIGN_DEPTH "\xE2\x86\xA7"
#define SIGN_BORE  "\xE2\x8C\xB4"
#define SIGN_SINK  "\xE2\x8C\xB5"
std::string plainSigns(const std::string& s);  // the same in words, for places that only have letters

// The value a dimension shows, as text (prefix, number, suffix, tolerance).
std::string dimText(const DrawingDim& d, const Units& u = {});
std::string fmtMm(float v);
extern const char* const kGeneralTol[5];  // "", "ISO 2768-f", ...
using Measure = std::function<float(const std::string&, float)>;  // width of a text at a height, sheet mm
struct SheetText {
    std::string s;
    Vector2 at{0, 0};   // baseline, left / centre
    float   h = 3.5f, angle = 0, w = 0;  // height, degrees (sheet, y down), width
    int     align = 0;  // 0 left, 1 centre
};
bool hitText(const SheetText& t, Vector2 p);

// A dimension's lines on the sheet (for drawing and for clicking on it).
struct DimShape {
    std::vector<std::pair<Vector2, Vector2>> lines;  // thin lines: extension lines, dimension line, leader
    std::vector<std::vector<Vector2>> arrows;        // filled arrow heads
    std::vector<SheetText> texts;                    // the number first
    std::vector<std::vector<Vector2>> chain;         // centre lines: long dash, dot
    std::vector<std::vector<Vector2>> curves;        // more thin lines, in one piece each
};
DimShape dimShape(const DrawingDim& d, const Layout& l, const Measure& width);
// A note: its lines of text, and the leader when it points at something.
DimShape noteShape(const DrawingNote& n, const Layout& l, const Measure& width);
DimShape markShape(const DrawingMark& m, const Layout& l, const ViewGeom& g);
extern const char* const kWeldNames[6];
extern const char* const kGeoNames[14];  // straightness, flatness, ... for feature control frames
std::vector<std::vector<Vector2>> shapeLines(const DrawingShape& s, const Layout& l);  // on the sheet
// The two break lines, the one at `from` first
std::vector<std::vector<Vector2>> breakLines(const Layout& l, int slot, const Cutout& c);
// Take pieces out of the lines of a dimension or leader where the others cross it
void giveWay(DimShape& s, const std::vector<const DimShape*>& others);
DimShape symbolShape(const DrawingSymbol& s, const Layout& l, const Measure& width);

// Where a section is cut (line with arrows) or the circle a detail shows, on the parent view.
struct CutMark {
    std::vector<Vector2> line;                       // chain line, or the circle
    std::vector<std::pair<Vector2, Vector2>> thick;  // section: the ends
    std::vector<std::pair<Vector2, Vector2>> shafts;
    std::vector<std::vector<Vector2>> arrows;
    std::vector<SheetText> letters;
};
CutMark cutMark(const DrawingView& v, const Layout& l);

struct Balloon {
    int     item = 0, body = 0, view = 0;  // item: index into the parts list
    Vector2 tip{0, 0}, centre{0, 0};       // sheet mm
    int     hand = -1;                     // index in sheet.balloons, -1 = placed by itself
};
constexpr float kBalloonR = 4;
std::vector<Balloon> placeBalloons(const DrawingSheet& sheet, const Layout& l, const std::vector<ViewGeom>& g, const std::vector<PartItem>& items);

// Hole table: one line per hole, named by size (A1, A2, B1), measured from the lower left corner of the view.
struct HoleRow { std::string tag; Vector2 at{0, 0}; float x = 0, y = 0, d = 0; std::string what; };  // what = depth, thread, counterbore
std::vector<HoleRow> holeRows(const ViewGeom& g, bool what = false, const Units& u = {});
// What the shown bodies weigh, "1.24 kg", when all their materials are ones we know. Else "".
std::string weightText(const DrawingSheet& sheet, const std::vector<PartItem>& items, const std::vector<BodyShape>& bodies);
struct Table {
    Rectangle box{};
    float     rowH = 6;
    int       rows = 0;  // under the header, which is at the top
    int       tall = 0;  // rows before it goes on beside itself, with a header of its own. 0 = it never does
    int       blocks() const { return tall > 0 ? std::max(1, (rows + tall - 1) / tall) : 1; }
    Rectangle row(int i) const {  // -1 = the header, -2 = the one of the second block...
        const int n = blocks(), at = i < 0 ? -1 - i : tall > 0 ? i / tall : 0, line = i < 0 ? 0 : (tall > 0 ? i % tall : i) + 1;
        return {box.x + at * box.width / n, box.y + line * rowH, box.width / n, rowH};
    }
};
// The bends of a flat pattern: number, way, angle, radius. The number stands on the bend.
std::vector<std::vector<std::string>> bendCells(const DrawingSheet& sheet, const std::vector<ViewGeom>& g);

// One finished sheet, ready to paint.
struct Scene {
    const DrawingSheet* sheet = nullptr;
    const Model*        model = nullptr;
    Layout              l;
    std::vector<PartItem>   items;
    std::vector<DrawingDim> dims;      // the automatic ones first
    int                     autoCount = 0;
    std::vector<Balloon>    balloons;
    std::string             title;     // used when the title block has none
    std::vector<char>       loose;     // by dimension: what it measured is not there any more
    std::vector<HoleRow>    holes;
    Table                   holeTable, revTable, bendTable;
    std::vector<std::vector<std::string>> bendCells;
    std::vector<std::vector<std::string>> allHoles;  // of the hole table, also what there is no room for (CSV)
    std::vector<std::vector<std::string>> holeCells;  // the hole table as it is written, the header first
    std::vector<float>      holeCols;                 // how wide its columns are
    std::map<int, Color>    colours;   // by body, for shaded views
    int                     sheetNo = 1, sheetCount = 1;
};
Scene makeScene(const Document& doc, const Model& m, const std::string& title);  // the sheet that is open
Scene makeScene(const Document& doc, const DrawingSheet& sheet, int index, const Model& m, const std::string& title);
// Any sheet of a design with all that is worked out for it. `like` = views 0..3 of another sheet, so they need not be made again.
struct SheetWork { DrawingSheet sheet; Model model; Scene scene; };
std::unique_ptr<SheetWork> workOut(const Document& doc, int index, const BuildResult& b, const std::set<int>& hidden, const std::string& title, const Model* like = nullptr);
// Line the dimensions of a view up in rows outside it (-1 = every view), the longest furthest out.
void arrangeDims(DrawingSheet& sheet, const Scene& s, int slot);

// Something that can draw lines and text in sheet mm (the screen, a PDF, a DXF).
class Painter {
public:
    virtual ~Painter() = default;
    // style: 0 solid, 1 hidden (dashed), 2 centre line (long dash, dot)
    virtual void  polyline(const std::vector<Vector2>& pts, float width, int style, Color c) = 0;
    virtual void  fill(const std::vector<Vector2>& pts, Color c) = 0;  // a small convex shape (arrow head)
    virtual void  text(const std::string& s, Vector2 at, float h, float angleDeg, int align, Color c) = 0;  // at = baseline
    virtual float textWidth(const std::string& s, float h) = 0;
    // part: which piece of the picture goes there, as fractions of it
    virtual void  image(const Shade&, Rectangle, Rectangle part = {0, 0, 1, 1}) { (void)part; }
    virtual bool  hasImages() const { return true; }
    // which layer what is drawn next belongs to (DXF), 0 visible 1 hidden 2 centre 3 dims 4 frame 5 text 6 hatching 7 balloons 8 drawn by hand
    virtual void  layer(int) {}
};
// Cut a line into dashes for painters that have no dashed lines of their own.
void dashes(const std::vector<Vector2>& pts, int style, const std::function<void(Vector2, Vector2)>& out);

// Something on the sheet that can be picked. index: Dim in sheet.dims, AutoDim in the scene's dims (key says which),
// View and Cut the slot, Break in breaks, Shape in shapes, Picture in pictures, Balloon and Row the first body of the item, Note in sheet.notes, Mark in marks, Symbol in symbols.
struct Pick {
    enum Kind { None, Dim, AutoDim, View, Cut, Balloon, Note, Table, Row, Mark, Symbol, Holes, Revs, Title, Break, Shape, Picture, Bends } kind = None;
    int index = -1;
    std::string key;
    bool operator==(const Pick& o) const { return kind == o.kind && (kind == AutoDim ? key == o.key : index == o.index); }
};
struct Highlight {
    Pick  selected, hover;
    Color select{20, 110, 230, 255}, hot{230, 120, 20, 255};
    bool  marksLoose = false;  // show dimensions that lost what they measured in red (on screen)
};
// The whole sheet: frame, views, centre marks, hatching, dimensions, notes, balloons, parts list, title block.
void writeText(Painter& p, const std::string& s, Vector2 at, float h, float angle, int align, Color c);  // with the drawn signs in it
void paintSheet(Painter& p, const Scene& s, const Highlight& hl = {});

// Files. Return "" when fine, or what went wrong.
std::string writePdf(const std::string& path, const std::vector<Scene>& sheets);  // a page for each
std::string writeCsv(const std::string& path, const Scene& s);  // the tables of a sheet
std::string writeDxf(const std::string& path, const Scene& s);

// Helvetica letter widths (PDF): width of s at height h.
float helveticaWidth(const std::string& s, float h);
std::string deflated(const std::vector<unsigned char>& raw);  // packed the way PDF wants it (FlateDecode)

}  // namespace dwg
