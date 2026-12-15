#pragma once
// Technical drawings: flat views of the part (front, top, side, isometric) with hidden lines,
// dimensions and a title block, laid out on a paper sheet. Drawn on screen and written as PDF or DXF.
//
// Sheet coordinates are millimetres on the paper, x to the right and y DOWN from the top-left corner.
// View coordinates are millimetres on the part, seen along the view direction: x to the right, y UP.

#include "Document.h"
#include "Geometry.h"
#include "raylib.h"

#include <functional>
#include <string>
#include <vector>

namespace dwg {

enum View { Front = 0, Top = 1, Side = 2, Iso = 3 };
const char* viewName(int view);

// Screen-right (u), screen-up (v) and looking direction of a view, in model space.
void viewAxes(int view, Vector3& u, Vector3& v, Vector3& dir);

struct Circle {
    Vector2 c{0, 0};
    float   r = 0;
    bool    hidden = false;  // most of it is behind the part
};

// What one view shows: lines joined into polylines where they meet.
struct ViewGeom {
    std::vector<std::vector<Vector2>> visible, hidden;
    std::vector<Circle> circles;
    Vector2 lo{0, 0}, hi{0, 0};   // bounding box of everything (view mm)
    bool empty = true;
    std::vector<Vector2> points;  // line ends: where the dimension tool snaps
};

// Project the part's triangles into one view: sharp edges and outlines (silhouettes), split into the
// parts you can see and the parts hidden behind the part.
ViewGeom projectView(const std::vector<Triangle3>& tris, int view);

// Standard scales, biggest first: 10:1 ... 1:100
extern const float kScales[];
extern const int   kScaleCount;
std::string scaleText(float scale);
const char* paperName(int paper);
Vector2 paperSize(int paper);  // landscape, mm

// Where everything goes on the sheet.
struct Layout {
    Vector2 paper{297, 210};
    float   scale = 1;        // front, top and side views
    float   isoScale = 1;     // the isometric view may be smaller to fit its corner
    Rectangle frame{}, titleBlock{};
    bool    shown[4] = {false, false, false, false};
    Vector2 centre[4] = {};   // sheet position of the middle of each view
    Vector2 mid[4] = {};      // ...and the view point that sits there
    Rectangle box[4] = {};    // each view's outline on the sheet
    float   viewScale(int view) const { return view == 3 ? isoScale : scale; }
    Vector2 toSheet(int view, Vector2 p) const { float k = viewScale(view); return {centre[view].x + (p.x - mid[view].x) * k, centre[view].y - (p.y - mid[view].y) * k}; }
    Vector2 toView(int view, Vector2 s) const { float k = viewScale(view); return {mid[view].x + (s.x - centre[view].x) / k, mid[view].y - (s.y - centre[view].y) / k}; }
};
Layout layoutSheet(const DrawingSheet& sheet, const ViewGeom g[4]);

// Overall sizes and hole diameters for the three flat views.
std::vector<DrawingDim> autoDimensions(const DrawingSheet& sheet, const ViewGeom g[4]);

// The value a dimension shows, as text (prefix, number, suffix).
std::string dimText(const DrawingDim& d);
std::string fmtMm(float v);

// A dimension's lines on the sheet (for drawing and for clicking on it).
struct DimShape {
    std::vector<std::pair<Vector2, Vector2>> lines;  // thin lines: extension lines, dimension line, leader
    std::vector<std::vector<Vector2>> arrows;        // filled arrow heads
    Vector2 textAt{0, 0};                            // text baseline, centred / left
    float   textAngle = 0;                           // degrees, sheet (y down)
    int     textAlign = 1;                           // 0 left, 1 centre
    std::string text;
};
DimShape dimShape(const DrawingDim& d, const Layout& l, float textW);

// Something that can draw lines and text in sheet mm (the screen, a PDF, a DXF).
class Painter {
public:
    virtual ~Painter() = default;
    // style: 0 solid, 1 hidden (dashed), 2 centre line (long dash, dot)
    virtual void  polyline(const std::vector<Vector2>& pts, float width, int style, Color c) = 0;
    virtual void  fill(const std::vector<Vector2>& pts, Color c) = 0;  // a small convex shape (arrow head)
    virtual void  text(const std::string& s, Vector2 at, float h, float angleDeg, int align, Color c) = 0;  // at = baseline
    virtual float textWidth(const std::string& s, float h) = 0;
    // which layer what is drawn next belongs to (DXF), 0 visible 1 hidden 2 centre 3 dims 4 frame 5 text
    virtual void  layer(int) {}
};
// Cut a line into dashes for painters that have no dashed lines of their own.
void dashes(const std::vector<Vector2>& pts, int style, const std::function<void(Vector2, Vector2)>& out);

struct Highlight {
    int selectedDim = -1, hoverDim = -1;   // index into the dims list painted
    int hoverView = -1;
    Color select{20, 110, 230, 255}, hover{230, 120, 20, 255};
};
// The whole sheet: frame, views, centre marks, dimensions (auto first, then the hand-made ones), title block.
void paintSheet(Painter& p, const DrawingSheet& sheet, const Layout& l, const ViewGeom g[4], const std::vector<DrawingDim>& dims,
                const std::string& fileTitle, const Highlight& hl = {});

// Files. Return "" when fine, or what went wrong.
std::string writePdf(const std::string& path, const DrawingSheet& sheet, const Layout& l, const ViewGeom g[4],
                     const std::vector<DrawingDim>& dims, const std::string& fileTitle);
std::string writeDxf(const std::string& path, const DrawingSheet& sheet, const Layout& l, const ViewGeom g[4],
                     const std::vector<DrawingDim>& dims, const std::string& fileTitle);

// Helvetica letter widths (PDF): width of s at height h.
float helveticaWidth(const std::string& s, float h);

}  // namespace dwg
