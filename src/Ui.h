#pragma once
// Look and feel: fonts, colours and the hand-drawn tool icons.

#include "raylib.h"
#include <string>

namespace ui {

enum class Weight { Regular, Bold };

// ---- UI size ------------------------------------------------------------------
// All 2D drawing and mouse positions are in "UI pixels". On a big or high-DPI screen one UI pixel
// covers several screen pixels, so the toolbar, panels and text keep a sensible size.
// The 3D view always uses every screen pixel.
float scale();                 // screen pixels per UI pixel (1 = no scaling)
int   scaleSetting();          // 0 = automatic, otherwise percent (100, 125, ...)
void  setScaleSetting(int percent);
float autoScale();             // what "automatic" picks for this window and monitor
void  updateScale();           // once per frame, before input: picks the scale and scales the mouse
void  beginUiSpace();          // after BeginDrawing: 2D drawing in UI pixels from here on
float screenW();               // window size in UI pixels
float screenH();
int   screenWi();              // the same, rounded up (whole UI pixels that cover the window)
int   screenHi();
// The same for many points at once: the camera's sums are only done one time. Points behind the
// camera come out far away from everything on the screen.
class ScreenView {
public:
    explicit ScreenView(Camera c);
    Vector2 operator()(Vector3 p) const;
private:
    Matrix m_m;
    float  m_w, m_h, m_shift;
};
Vector2 toScreen(Vector3 p, Camera c);   // GetWorldToScreen, in UI pixels
Ray     toWorldRay(Vector2 p, Camera c); // GetScreenToWorldRay, from UI pixels
void    setViewShift(float px);          // the 3D view is drawn this many UI pixels to the right (beside the data panel)
void    beginShiftedView();              // after BeginMode3D: use that shift ...
void    endShiftedView();                // ... and after EndMode3D: back to the whole window
void    hideMouse(bool hide);            // while a question is open: nothing under it sees the mouse

void  loadFonts();
void  unloadFonts();
void  text(const std::string& s, float x, float y, int size, Color c, Weight w = Weight::Regular);
float textWidth(const std::string& s, int size, Weight w = Weight::Regular);
std::string fit(std::string s, float w, int size, Weight weight = Weight::Regular);  // cut short with ... when it is wider than w
const Font& font(int size, Weight w = Weight::Regular);  // the loaded font closest to this size
// Text centred in a rectangle
void  textCentered(const std::string& s, Rectangle r, int size, Color c, Weight w = Weight::Regular);

// Theme: colours and a few layout switches. applyTheme() fills these in.
struct Theme {
    const char* name        = "Light";
    bool        dark        = false;
    bool        floatingBrowser = true;   // browser as a card over the 3D view instead of a docked column
    bool        navBar      = true;       // floating view toolbar at the bottom of the 3D view
};
inline Theme theme;

int         themeCount();
const char* themeName(int index);
void        applyTheme(int index);
int         currentTheme();

namespace col {
inline Color appBar, appBarText, appBarFaint, appBarHover;
inline Color tabBar, ribbon, ribbonLine, tabActive;
inline Color panel, panelHeader, border, borderHover;
inline Color text, subtle, faint;
inline Color accent, hover;
inline Color accentSoft;     // solid fill of a chosen or hovered row / dialog button ...
inline Color onAccent;       // ... and the text on it
inline Color error, warning, ok, sketch, highlight;
inline Color bgTop, bgBottom;
inline Color dialog, dialogHeader, dialogTitle, field, fieldSelect, tooltip, strip, chip, overlay, shadow;
inline Color gridMinor, gridMajor, part, partSketch, edge, openLine, dimension, constraint;
inline Color title, tooltipText, tooltipWarn;
inline Color cubeFace, cubeHover, cubeEdge, cubeText, label, labelBorder;
}  // namespace col

// Rectangles with a small corner radius given in pixels (the look is mostly square).
void box(Rectangle r, float radius, Color c);
void boxLines(Rectangle r, float radius, float thick, Color c);
// Thin flat edge round a field, check box or list (sunken fields get the lighter line).
void bevel(Rectangle r, bool sunken);
// The box of a choice that is on or off, and the cross that closes or removes something.
void tickBox(Rectangle r, bool on, bool hover);
void    slider(Rectangle track, float t, bool held, bool usable = true);  // t = 0..1; the caller handles the mouse
void    cross(Rectangle r, float size, Color c);
// Flat title bar with a caption.
void titleBar(Rectangle r, const std::string& title);

enum class Icon {
    New, Open, Save, Export, Undo, Redo,
    Sketch, Extrude, Revolve, Pattern, Mirror, Measure, Fit, Home,
    Line, Rect, Circle, Slot, Polygon, Select, Delete, LookAt, Finish,
    MatPlastic, MatMetal, MatChrome, MatWood, MatGlass, Refine, FloorReflection, FirstAngle, ThirdAngle, AutoDims, PrintedHinge,
    Box, Cylinder, Tube, Sphere, Torus, Nut, LidBox, Hook, Pipe, Gear, Ellipse, Circle3, CenterRect,
    TurnJoint, SliderJoint, Explode, Contact, ThinWall, Gravity, Insert, Picture, Trace, Film, Export3mf, FileDxf, FilePdf, PrintBed,
    Plane, Body, Eye, EyeOff, Folder, Cut, Fillet, Chamfer, Shell, Text, Offset, Arc, Loft, Params, Hole, Sweep, Project, Section, Move, Paint, Thread, Spline, Combine, Joint, Motion, Interference, Mesh, Split, Scale, Overhang, Mass, LayFlat, PressPull, Trim, Coil, Extend, Honeycomb, Rib,
    Orbit, ZoomIn, ZoomOut, Grid, Edges, Theme, Bulb, XRay, Ortho, Settings, History,
    Drawing, Dimension, Hinge, Play,
    Sheet, Flange, Bend, Unfold,
    Coincident, Tangent, Parallel, Perpendicular, HorizVert, Equal, Concentric, Midpoint, Symmetric, Fix, AutoConstrain, Search, Stress, Render,
    Data, ProjectFolder, NewModel, NewProject, NewNote, Note, Clip, List, Sort, Star, Bin, Computer, Check, Bullets, Restore, Rename, Copy, Docs,
    AddPicture, AddModel, AddDrawing, OpenOutside,
    PartsList, Balloon, AutoBalloons, DetailView, Leader,
    Component, MakeComponent, Lock, Unlock, Collide,
    Rect3, Circle2, ArcCentre, Collinear, SketchFillet, Intersect,
    SlotOverall, SlotCentre, SlotArc, MidLine, TanCircle, SketchPoint, Break,
    InsertStep, ExportStep,
    ConOffset, ConAngle, ConTangent, ConMid, ConThree, ConCylinder, ConTwoPoints, ConEdge, ConVertex, ConCentre,
    Hem, Refold, FlatPattern, ContourFlange, ToSheet, FillInside,
    HoleSimple, HoleBore, HoleSink, TipFlat, TipAngled, MoveAlong, MoveTurn, MovePoints,
    Import,
    BaseView, ProjectedView, TurnView, CentreLine, CentreMark, MarkPattern, EdgeExtend,
    DimOrdinate, DimLinear, DimAligned, DimAngle, DimRadius, DimDiameter, DimBaseline, DimChain, DimArrange,
    SurfaceTexture, FeatureFrame, DatumSign, HoleTable, Revisions, AlignBalloons, SheetSetup, FileCsv,
    DeleteFace, Draft, Thicken, Emboss, SplitFace, ReplaceFace, Web, Bounding,
    BreakView, DimGap, MarkAll,
    CylinderJoint, PinSlot, PlanarJoint, BallJoint, AsBuiltJoint, RigidGroup,
    Decal, Focus, Gallery, Capture,
    PrintCheck, MakeRoom, PegCut, FitTest, HoleNut, RoofRound, RoofTear, RoofFlat,
    HoleNote, Weld,
    BendTable,
};

// Draw an icon inside r (square works best). c colours its white lines; col::faint makes all of it grey.
// A new icon: a name here and a drawing in scripts/icons/draw.py, then run scripts/icons/build.py.
void icon(Icon which, Rectangle r, Color c);
void hoverOutline(Rectangle r, bool usable = true);  // round the icon button under the mouse: blue, or grey when it can't be used
void unloadIcons();                                  // frees the painted icons (they come back when needed)

}  // namespace ui
