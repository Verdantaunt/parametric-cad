#pragma once
// The document: an ordered list of features (the "timeline").
// Sketches hold 2D shapes; Extrude/Revolve turn a sketch shape into solid material.
// Rebuilding the features in order gives the part. Change any number and rebuild again.

#include "Geometry.h"
#include "raylib.h"
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <algorithm>
#include <string>
#include <vector>

// A big piece of data (a mesh, a picture) that copies of a document share. Every undo step is a copy of the
// whole document, so without this an imported mesh would be in memory once per step. Reading works like the
// thing itself; to change it, assign a new one.
template <class T> class Shared {
public:
    Shared() = default;
    explicit Shared(T v) : m_p(std::make_shared<const T>(std::move(v))) {}
    Shared& operator=(T v) { m_p = std::make_shared<const T>(std::move(v)); return *this; }
    const T& get() const { static const T none{}; return m_p ? *m_p : none; }
    operator const T&() const { return get(); }
    bool   empty() const { return get().empty(); }
    size_t size() const { return get().size(); }
    void   clear() { m_p.reset(); }
    const auto& operator[](size_t i) const { return get()[i]; }
    bool   operator==(const Shared& o) const { return m_p == o.m_p || get() == o.get(); }
    bool   operator!=(const Shared& o) const { return !(*this == o); }
private:
    std::shared_ptr<const T> m_p;
};

// A flat plane in 3D. 2D sketch point (x, y) = origin + x*u + y*v. n = u x v points "up" from the sketch.
struct SketchPlane {
    Vector3 origin{0, 0, 0};
    Vector3 u{1, 0, 0};
    Vector3 v{0, 0, -1};
    Vector3 n{0, 1, 0};

    Vector3 to3D(Vector2 p, float lift = 0.0f) const;
    Vector2 to2D(Vector3 p) const;
    bool    intersect(Ray ray, Vector2& out, float* distance = nullptr) const;
};

SketchPlane topPlane();
SketchPlane frontPlane();
SketchPlane rightPlane();
SketchPlane planeFromFace(Vector3 point, Vector3 normal);
// Tip the plane by `deg` degrees about its own X axis (u), through its origin.
void        tiltPlane(SketchPlane& p, float deg);

// Ellipse: centre pos, full sizes w x h, rotation. Gear: a spur gear, centre pos, teeth in `sides`, module in `w`,
// play (backlash) in `h`, rotation.
enum class ShapeType { Polyline, Rect, Circle, Slot, Polygon, Text, Offset, Ellipse, Gear };

// A rule on one line segment of a polyline (segment i runs from point i to point i+1).
// Angle: the corner between this segment and the one before it, in degrees (value), like Perpendicular at any angle
enum class ConstraintType { Length, Horizontal, Vertical, Perpendicular, Equal, Parallel, Tangent, Angle };
struct SketchConstraint {
    ConstraintType type = ConstraintType::Length;
    int            seg = 0;
    float          value = 0;  // Length: the length
    int            seg2 = -1;  // Equal / Parallel: the other line
};

// A straight edge of the part: its ends and the outward normals of the two faces meeting there.
// A sketch dimension: point `ptB` of shape `shapeB` sits at (dx, dy) from point `ptA` of shape
// `shapeA` (shapeA 0 = the sketch origin). Shape B is moved to keep it true.
struct SketchDim {
    int   shapeA = 0, ptA = 0, shapeB = 0, ptB = 0;
    float dx = 0, dy = 0;
};

// Rules between shapes of a sketch (solved together by SketchSolver.cpp). A SketchRef names a point, a straight
// line or a circle of a shape, or the sketch origin / axes. See SketchSolver.h for the numbering.
enum class RefKind { Point, Line, Circle, Origin, AxisX, AxisY };
struct SketchRef {
    int     shape = 0;
    RefKind kind = RefKind::Point;
    int     index = 0;
    bool operator==(const SketchRef& o) const { return shape == o.shape && kind == o.kind && index == o.index; }
};
enum class RuleType { Coincident, PointOnLine, PointOnCircle, Midpoint, Horizontal, Vertical, Parallel, Perpendicular,
                      Tangent, Concentric, Equal, Symmetric, Fix, Distance, HDistance, VDistance, Angle, Diameter, Radius, Collinear,
                      Offset };  // refs[0] is a line of the new shape, the others are what it runs beside, one after the other
struct SketchRule {
    RuleType               type = RuleType::Coincident;
    std::vector<SketchRef> refs;
    float                  value = 0;   // dimensions: the distance / angle (degrees) / diameter
    int                    flag = 0;    // which way round (tangent: 1 = inside; H/V distance and angle: sign;
                                        // angle +-2: the value is the other angle of the two lines, 180 - angle)
    Vector2                at{};        // Fix: where the point is held
    std::map<std::string, std::string> exprs;  // dimensions: "value" typed as a formula
    Vector2                labelOffset{0, 0};  // where the dimension's number sits, from the middle of what it
                                               // measures (mm in the sketch). 0, 0 = the default place
    bool                   driven = false;     // a dimension that only shows its value and doesn't steer anything
    int                    rim[2] = {0, 0};    // distances: refs[i] is a circle measured at its edge, -1 the near side, 1 the far one (0 = its middle)
    bool                   across = false;     // distance to a line: shown twice as big, the diameter it gets when it is spun round that line
    std::string            name;               // what formulas call it ("" = nobody uses it, see Parameters.h)
};

// Which face of which feature (see FaceRefs.h). It stays the same when sizes change.
struct FaceName {
    int         feature = -1;  // the feature that put the face there
    int         source = -1;   // the feature that shaped it: another one for the copies of a pattern or mirror
    std::string role;          // which of its faces: an end, or the sketch line the wall stands on
    bool operator==(const FaceName& o) const { return feature == o.feature && source == o.source && role == o.role; }
    bool operator!=(const FaceName& o) const { return !(*this == o); }
    bool operator<(const FaceName& o) const { return feature != o.feature ? feature < o.feature : source != o.source ? source < o.source : role < o.role; }
};

struct EdgeRef {
    Vector3 a{}, b{}, n1{}, n2{};
    bool    concave = false;  // inside corner: rounding adds material instead of cutting it
    // The faces beside n1 and n2, by name (several when the edge runs along more than one feature; a picked face
    // uses only `first`). Filled in when the part is built. The rel values are the ends and normals measured on
    // the feature itself, to tell faces with the same name apart.
    std::vector<std::pair<FaceName, FaceName>> names{};
    Vector3 relA{}, relB{}, relN1{}, relN2{};
    bool    alone = false;  // picked without the edges that it runs smoothly into
    // Not an edge of the part but a line of an earlier sketch (SketchFollow.h): side `line` of that shape, -1 = all of it.
    // a, b = where it was, sides = how many sides the shape had, to find it again when the shape was cut.
    int     sketch = -1, shape = -1, line = -1, sides = 0;
};

struct Shape {
    int       id = 0;
    ShapeType type = ShapeType::Polyline;
    // Polyline
    std::vector<Vector2> pts;
    bool                 closed = false;
    bool                 construction = false;  // a helper line: drawn dashed, never a profile or a hole
    bool                 spline = false;        // a smooth curve through the points instead of straight lines
    std::vector<float>   bulges;
    std::vector<SketchConstraint> cons;  // rules the points are moved to satisfy  // per segment: 0 = straight line, otherwise an arc (see Geometry.h)
    // Rect: corner + size. Circle/Polygon: centre in pos. Slot: the two end centres pos, pos2.
    Vector2 pos{};
    Vector2 pos2{};
    float   w = 0, h = 0;
    float   diameter = 0;  // circle, polygon (corner to corner); slot uses it as width
    int     sides = 6;     // polygon
    float   starInner = 0; // polygon: > 0 makes a star, the inner points at this % of the outer size
    float   rotation = 0;  // polygon, degrees
    bool    centred = false;  // rect: a new size grows from its middle instead of from its corner. Circle: its lowest point stays
    // Rounded corners (rect and closed polyline)
    float radius = 0;
    // Text: the letters (height in `h`, rotation in `rotation`, baseline start in `pos`)
    std::string text;
    std::string font;  // text: a font kept in the document (Document::fonts), "" = built-in
    // Offset: an outline at distance `w` (positive = outward) around shape `sourceShape`
    int sourceShape = -1;
    // Tied to edges of the part (PartEdges.h): the shape lies where they are and can't be moved by hand. A line or circle
    // has one, a closed outline one for each side. Tied to an earlier sketch (SketchFollow.h): always one.
    std::vector<EdgeRef> link;
    std::vector<int>     arcPieces;  // tied: how many flat pieces the part has in each arc (found again in every build, not saved)
    bool section = false;   // tied: to where the sketch plane cuts through the part, instead of to edges that lie in it
    bool borrowed = false;  // made by snapping to the part: goes away when nothing in the sketch holds on to it
    // Numbers typed as formulas (key -> formula), like "w" -> "width * 2". Re-evaluated on every rebuild.
    std::map<std::string, std::string> exprs;
    std::map<std::string, std::string> numberNames;  // what formulas call its numbers (key -> name), see Parameters.h
};

bool                 shapeClosed(const Shape& s);
bool                 isProfile(const Shape& s);  // closed and not a construction shape
Polygon2             shapeOutline(const Shape& s);  // closed outline (fillets applied) or open polyline
// All loops of a shape: one for most shapes, many for text and some offsets. Needs the sketch for offsets.
std::vector<Polygon2> shapeLoops(const Shape& s, const std::vector<Shape>& all);
bool                 hasArcs(const Shape& s);
int                  segmentCount(const Shape& s);
// Move the points of a polyline until its constraints hold (point 1 stays put). False if they can't all hold.
bool                 solveConstraints(Shape& s);
// Round corner `vertex` of a line shape with an arc. Both sides must be straight. "" or why it can't.
std::string          filletCorner(Shape& s, int vertex, float radius, bool chamfer = false);  // chamfer: radius = distance along each line
// Join two open lines that share an end (end `endA` of a, `endB` of b: 0 = first point, 1 = last) into
// one; returns the index of the shared corner in the result, or -1 if they can't be joined.
int                  joinLines(const Shape& a, int endA, const Shape& b, int endB, Shape& out);
// A mirrored copy of `s` across the line through `o` along `d`. "" in error when it worked.
Shape                mirrorShape(const Shape& s, Vector2 o, Vector2 d, std::string& error);
// A copy of `s` turned by `degrees` (counter-clockwise) around `c`. "" in error when it worked.
Shape                rotateShape(const Shape& s, Vector2 c, float degrees, std::string& error);
Shape                scaleShape(const Shape& s, Vector2 c, float factor, std::string& error);  // grow or shrink about point c
SketchConstraint*    findConstraint(Shape& s, ConstraintType t, int seg);
bool                 isMultiLoop(const Shape& s);
std::vector<Vector2> shapeKeyPoints(const Shape& s);
const char*          shapeTypeName(ShapeType t);
void                 translateShape(Shape& s, Vector2 d);

// World direction of user axis 0 = X, 1 = Y, 2 = Z (up). (The 3D world is Y-up internally.)
Vector3 userAxis(int axis);
// The design is kept and built with Y up, files too, but everything the user reads, types or drags has Z up like Fusion.
// All turning between the two is here. A point or a direction of the world, as the user sees it, and back:
Vector3 toUser(Vector3 world);
Vector3 fromUser(Vector3 user);
// Which world axis lies along user axis 0..2, and the other way round. (User Y runs against world Z.)
inline int swapUpAxis(int axis) { return axis == 1 ? 2 : axis == 2 ? 1 : 0; }
inline float flipped(float v) { return 0.0f - v; }  // (never -0)

// One body of a component's file, and the body it became in this design.
struct LinkPart {
    int         source = 1;          // its body number in the component's own file
    int         body = 1;            // ... and here
    uint32_t    first = 0, end = 0;  // its part of meshTris (corner numbers, three per triangle)
    std::string name;                // what it is called in that file ("" = no name of its own)
    std::vector<std::string> path;   // the components it lies in there, the outermost first
};

// Where on a picked face a joint takes hold: its middle, or the hole, corner or edge middle nearest to `off` from it.
struct JointSnap {
    int     kind = 0;                // 0 the middle of the face, 1 the middle of a hole or round edge, 2 a corner, 3 the middle of an edge
    Vector3 off{0, 0, 0};
};

enum class FeatureType { Sketch, Extrude, Revolve, Pattern, Mirror, Loft, Hole, Sweep, EdgeFillet, BodyShell, Move, Thread, Combine, Joint, Import, Split, Scale, LayFlat, PressPull, Coil, Rib,
                         SheetMetal, Flange, Bend,  // sheet metal (src/SheetMetal.cpp)
                         Construct,                 // a construction plane, axis or point (src/Construct.cpp)
                         Remove,                    // takes bodies away from here on (Delete on a body)
                         DeleteFace, Draft, Thicken,  // on picked faces, curved ones too (src/FaceEdit.cpp)
                         Emboss, SplitFace, ReplaceFace, Web, Bounding,  // src/SolidTools.cpp
                         Unfold, Refold,            // sheet `sourceId` lies flat between these two, so cuts can go across its bends
                         FitGap };                  // room round body `sourceId` in body `body`, `clearance` mm on every side (src/Printing.cpp)

// The construction tools. The numbers are saved in files: new ones go at the end of their own kind's numbers.
enum class ConKind { OffsetPlane, AnglePlane, TangentPlane, MidPlane, PointsPlane, CylinderAxis, PointsAxis, EdgeAxis, VertexPoint, CentrePoint };
constexpr int kConKinds = 10;
// One thing a construction feature is made from. For what is on the part, Feature::edges[same place] remembers it:
// Face and Round: that face. Edge: its two ends. Corner: the edge's end `a`. Circle: one piece of the round edge.
struct ConRef {
    enum Kind { None, Origin, Feature, Face, Edge, Round, Corner, Circle, SketchLine, SketchPoint };
    Kind kind = None;
    int  id = -1;     // Feature and sketches: its id. Origin: 0..2 Top, Front and Right plane, 3..5 X, Y and Z axis, 6 the point
    int  shape = 0, index = 0;  // sketches: as in SketchRef
    int  body = 0;    // on the part: the body it was picked on
    bool onPart() const { return kind >= Face && kind <= Circle; }
    bool operator==(const ConRef& o) const { return kind == o.kind && id == o.id && shape == o.shape && index == o.index; }
};

namespace sheet { struct Net; }

struct Feature {
    int         id = 0;
    FeatureType type = FeatureType::Sketch;
    std::string name;
    bool        hidden = false;
    bool        suppressed = false;  // switched off: kept in the timeline but skipped when building
    // Sketch
    SketchPlane        plane;
    float              planeOffset = 0;  // sketch slid this far along its normal
    float              planeTilt = 0;    // and tipped this many degrees about its X axis
    // Canvas: a picture on the sketch plane to trace over (the file's bytes, base64), its width in mm,
    // where its centre is, and how see-through it is (0..100 %)
    Shared<std::string> canvasData;
    std::string        canvasExt;
    float              canvasWidth = 100, canvasOpacity = 50;
    Vector2            canvasPos{0, 0};
    std::string        planeName;
    std::vector<Shape> shapes;
    int                nextShapeId = 1;
    int                attachFeature = -1;  // sketch sits on an end face of this extrude...
    int                attachCap = 1;       // ...0 = the low end, 1 = the high end (moves with it)
    std::vector<SketchDim> dims;            // positions of shapes relative to each other
    std::vector<SketchRule> rules;          // rules between shapes (SketchSolver.h)
    // Extrude / Revolve
    int   sketchId = -1;
    int   shapeId  = -1;
    std::vector<int> moreShapes;  // extrude, revolve: more areas of the same sketch, made in one go with the first
    std::map<std::string, std::string> exprs;  // see Shape::exprs
    std::map<std::string, std::string> numberNames;
    // Loft: the second profile. Sweep: the path.
    int   sketchId2 = -1;
    int   shapeId2  = -1;
    float pipeD = 0;     // sweep: a round pipe this wide along the path, no shape needed (0 = sweep the shape)
    float pipeWall = 0;  // pipe: wall thickness for a hollow pipe (0 = solid rod)
    std::vector<std::pair<int, int>> loftMore;  // loft: more shapes after the second (sketch id, shape id), in order
    std::vector<std::pair<int, int>> loftRails; // loft: lines that the skin follows on its way (sketch id, shape id)
    // Loft. loftCentre: the (one) line in loftRails is one that its middle follows. loftClosed: on from the last shape to the first.
    // loftStart, loftEnd: 0 free, 1 square to the shape there (at a point: rounded off), and how strongly. loftHoles: the holes in
    // the shapes go through it (false in files from before v1.30).
    bool  loftCentre = false, loftClosed = false, loftHoles = true;
    int   loftStart = 0, loftEnd = 0;
    float loftPull1 = 1, loftPull2 = 1;
    float distance = 10.0f;   // extrude
    bool  cut      = false;   // remove material instead of adding
    bool  symmetric = false;  // extrude both ways
    // Extrude: how far. 0 `distance`, 1 through everything, 2 to the face in edges[0]. For 1 and 2 only the sign of
    // `distance` counts: which way. twoSides: the other way too, `distance2` (or through everything).
    int   extent     = 0;
    bool  twoSides   = false;
    float distance2  = 10.0f;
    float startOffset = 0;    // starts this far from the sketch, along its normal
    bool  spanSet = false;    // where it starts and ends, from the sketch, while building (not saved)
    float spanStart = 0, spanEnd = 0;
    // Extrude finishing
    float taper     = 0.0f;   // draft angle in degrees (positive narrows toward the end)
    float twist     = 0.0f;   // extrude: turn the shape this many degrees from start to end, around its middle
    float endScale  = 100.0f; // extrude: size of the far end in % of the sketch (grows or shrinks around the middle)
    // extrude: bend the result around a cylinder of this radius (0 = flat). The sketch plane touches the
    // cylinder along the sketch's Y axis (wrapAxis 0) or X axis (1); the cylinder lies behind the plane.
    float wrapRadius = 0.0f;
    int   wrapAxis   = 0;
    // extrude of a round shape: grip pattern pressed into the round side, this deep (0 = smooth)
    float knurl = 0.0f;
    bool  knurlStraight = false;  // straight ribs instead of diamonds
    int   endEdge   = 0;      // 0 none, 1 round (fillet), 2 chamfer: edges at the far end
    float endSize   = 2.0f;
    int   startEdge = 0;      // same, at the sketch end
    float startSize = 2.0f;
    bool  shell     = false;  // hollow it out
    float wall      = 2.0f;   // shell wall thickness
    int   primitive = 0;      // made as a basic shape: 1 box, 2 cylinder, 3 sphere, 4 torus, 5 tube (0 = no)
    float thin      = 0.0f;   // extrude of an open line: wall thickness around it (0 = a closed shape)
    bool  shellOpenEnd = true;  // leave the far end open (a box), else closed (a hollow block)
    bool  shellOpenStart = false;  // leave the sketch end open too (a tube)
    // Hole (made from a sketch circle; depth in `distance`)
    int   holeType = 0;         // 0 simple, 1 counterbore, 2 countersink, 3 a pocket for a nut (holeD2 across its flats, holeDepth2 deep)
    bool  holeThrough = true;   // through everything instead of a set depth
    float holeD2 = 12;          // counterbore / countersink diameter
    float holeDepth2 = 4;       // counterbore depth
    float holeDia = 0;          // hole diameter; 0 = the circle's size
    int   holeScrew = -1;       // screw size preset picked (index into the preset table), -1 none
    int   holeKind = 0;         // preset kind: 0 free fit, 1 counterbore, 2 countersink, 3 heat-set insert, 4 tap,
                                // 5 a thread for that screw (pitch, clearance): holeDia is then the size of the screw
    bool  holeFlip = false;     // drill along the sketch normal instead of against it
    float holeTip = 0;          // angle of the drill's point in degrees (118 = a normal drill), 0 = a flat bottom
    float holeSink = 90;        // countersink: the angle of its cone, in degrees
    // 3D printing (src/Printing.cpp). The roof of a hole that lies on its side: 0 round, 1 a teardrop (45 degrees), 2 the same
    // with its point cut off level. Which way is up is worked out when it is built.
    int   holeRoof = 0;
    float holeSkin = 0;         // counterbore or nut pocket that opens downwards: this much is left across the hole, to print on
    // Hole placed from edges: `edges` holds up to two straight edges, and the middle lies this far from each of them,
    // into the face. (The circle in the sketch is moved there.) No edges: where the circle is.
    float holeOff1 = 10, holeOff2 = 10;
    bool  holePlaced = false;   // clicked straight onto a face: the sketch it uses was made for it and goes with it
    // More holes of the same kind, at other circles in the same sketch, each with its own distances from the edges
    struct HoleSpot { int shapeId = -1; float off1 = 10, off2 = 10; };
    std::vector<HoleSpot> holeMore;
    // Holes in the middle of something round: the circle in the sketch (its id), and the round edge that has its centre there.
    // The distances from `edges` don't count for these.
    std::map<int, EdgeRef> holeRound;
    // Edge fillet / chamfer on picked edges of the part (other features: picked faces, a + n1. A sketch on a face: that face)
    std::vector<EdgeRef> edges;
    bool  pullRound = false;    // Press pull: the roundings beside a flat face go along with it (false in files from before v1.29)
    float edgeSize = 2;         // radius (round) or distance (chamfer)
    bool  edgeChamfer = false;
    // edgeTwo: a second size. Chamfer: the distance on the other face. Fillet: the radius at the other end of the edge,
    // growing evenly from one to the other. holeFlip swaps them.
    bool  edgeTwo = false;
    float edgeSize2 = 4;
    // Move: turn the whole part by `angle` around world axis `moveAxis` (0 X, 1 Y, 2 Z) through the origin, then turn
    // it by `turn` (degrees about the axes of the world: X, then Y, then Z) around the pivot, then shift it
    Vector3 move{0, 0, 0};
    Vector3 turn{0, 0, 0};
    int     pivotKind = 0;       // 0 the origin, 1 the middle of what is moved, 2 the point `pivot`
    Vector3 pivot{0, 0, 0};
    int     copyBody = 0;  // Move: 0 = move the body itself, else put a moved copy into this body and keep the original
    // Thread: a screw thread at a sketch circle (length in `distance`, direction from holeFlip)
    float   pitch = 1.25f;
    bool    threadInside = false;  // a nut thread (cut) instead of a bolt thread
    float   clearance = 0.2f;      // extra room in nut threads so printed parts fit
    bool    threadExact = true;    // false in files from before v1.29: made with small steps along the crests (see makeThread)
    bool    threadOnFace = false;  // made by clicking a round face: a hole's face is the inside of its thread, so that is cut outwards
    bool    threadFull = false;    // as long as the round face is, whatever `distance` says
    bool    threadPlain = false;   // for drawings: this step and a threaded hole make only a smooth wall (never in a saved design)
    bool    threadRight = true;    // false in files from before v1.25: a thread going into a face then winds left
    // Coil: a spring around a sketch circle (pitch in `pitch`, direction from holeFlip)
    float   coilTurns = 5;
    float   coilWire = 2;          // thickness of the wire
    bool    coilSquare = false;    // square wire instead of round
    int     moveAxis = 1;
    // Bodies: the body this feature adds to or changes (1, 2, ...). Cuts may use 0 = every body.
    int     body = 1;
    // Joint: moves body `body` so face edges[0] (a = centre, n1 = normal) sits on face edges[1],
    // `distance` apart, turned `angle` degrees about the face normal.
    // Combine: join (0), cut (1) or intersect (2) the tool body `sourceId` into `body`
    int     combineOp = 0;
    // Joint motion: 0 fixed, 1 turns about the face normal, 2 slides along it, 3 swings on a hinge
    // line (hingeA to hingeB, an edge of the face it sits on, opened hingeAngle degrees in the model).
    // When playing, the turn (degrees) or gap (mm) runs from motionMin to motionMax and back. Only the
    // view moves. A motion link (linkJoint = another joint's id) drives this joint from that one:
    // value = motionMin + linkRatio * (other's value - other's motionMin), like meshing gears.
    // Import: a triangle mesh read from an STL/OBJ file, kept in the document (file units, Z up)
    Shared<std::vector<float>>    meshVerts;
    Shared<std::vector<uint32_t>> meshTris;
    // From a STEP file: which real surface (cylinder, ball...) each triangle was cut from (kNoFace = not known), and
    // those surfaces (step::packSurfaces). Only for saving as STEP again.
    static constexpr uint32_t kNoFace = 0xffffffffu;
    Shared<std::vector<uint32_t>> meshFaces;
    Shared<std::vector<double>>   meshSurfaces;
    std::string           meshFile;       // the file's name, for showing
    float                 scale = 1;      // multiply the file's numbers by this (25.4 for inches)
    float                 meshReduce = 0;  // leave out triangles where the surface moves at most about this far (mm); 0: keep all
    std::string           meshFixed;       // what was repaired when the file was read, for showing
    bool                  meshPlace = true;  // centre it on the origin and stand it on the ground
    // Component: an Import whose mesh is built from another design file (Components.cpp). The mesh above is the
    // last copy, so the design still opens without the file; it is built again when the file changes.
    std::string           linkPath;          // the .pcad file, as picked (absolute)
    std::string           linkRel;           // the same, relative to this design's folder ("" if not under it)
    long long             linkStamp = 0;     // the file's change time when the copy was made
    // An inserted design with several bodies keeps them apart: one entry each. (Empty: everything goes into `body`,
    // as in older files.) An Import is put in its place by `move`, `moveAxis` and `angle`, like a Move.
    std::vector<LinkPart> parts;
    // Move: these bodies move together (empty = just `body`). Remove: the bodies it takes away.
    std::vector<int>      moveBodies;
    // ... and with these filled in (as many as moveBodies) the originals stay and moved copies become these bodies
    std::vector<int>      copyBodies;
    // Split: cut body `body` with a plane square to world axis `moveAxis` (0 X, 1 Y up, 2 Z) at
    // `distance`. The side the axis points to stays; the other goes to body `sourceId` (combineOp 0)
    // or is thrown away (combineOp 1). holeFlip swaps the sides. Scale: grow body `body` by `scale`.
    // splitBy: with what. 0 that plane (or conId), 1 the plane of the flat face in edges[0] (only Split), 2 what is drawn: a closed
    // area cuts out what is in it, an open line goes on straight past its ends (sketchId, shapeId, moreShapes).
    // SplitFace: the same for the faces in `edges`, and the body stays whole.
    int     splitBy = 0;
    // Emboss: puts the areas of a sketch on the faces in `edges`, `distance` high, or that deep with `cut`.
    // ReplaceFace: brings faces to a plane: `distance` from conId, or else from the flat face in edges[0]; the faces are the rest.
    // Web: walls `distance` thick on open lines of a sketch, down to the part (holeFlip: the other way).
    // Bounding with combineOp 2 is Fill inside: what is closed in by those bodies. `edges` are flat faces with a lid in their
    // plane (`distance` further out), conId a construction plane that is one.
    // Bounding: a box (combineOp 1: a cylinder along moveAxis) round body `sourceId` (0 = all), `distance` bigger all round.
    bool    straight = false;   // emboss: straight on, also on a round face, where it is wound round it otherwise
    // Pegs across the cut (src/Printing.cpp): pegKind 0 none, 1 loose ones that become body `pegBody`, 2 fixed to the half that is
    // cut off, 3 only holes in both halves (for a piece of filament or a dowel). `clearance` mm of room all round them.
    int     pegKind = 0, pegCount = 2, pegBody = 0;
    float   pegD = 5, pegDeep = 8;  // how wide, and how deep they go into each half
    int     motion = 0;
    float   motionMin = 0, motionMax = 90;
    Vector3 hingeA{0, 0, 0}, hingeB{0, 0, 0};
    float   hingeAngle = 0;
    int     linkJoint = -1;
    float   linkRatio = 1;
    // Joint "as built": the body stays where it was modelled (no snapping face onto face); the joint
    // only says how it moves. Turn: about the second face's normal through its centre. Slide: along it.
    bool    asBuilt = false;
    // More kinds of motion, with up to three ways to move each (see dofCount in Motion.h): 4 cylinder: turns about the face
    // normal and slides along it. 5 pin in a slot: turns and slides along the X direction of the face. 6 planar: turns and
    // slides both ways along the face. 7 ball: turns every way. The first way is always the turn, from motionMin to
    // motionMax; the others run from wayMin to wayMax.
    float   tiltX = 0, tiltY = 0;       // ball: leaned over about the X and Y direction of the face, degrees
    float   axesTurn = 0;               // the X and Y direction on the second face, turned this much about its normal
    float   wayMin[2] = {0, 0}, wayMax[2] = {20, 20};
    bool    endless = false;            // the turn has no ends: it goes round and round, like a wheel
    float   screwPitch = 0;             // cylinder: slides this far for each turn, like a screw in a nut (0 = on its own)
    // This joint closes a loop: both parts are held by other joints already. It moves nothing itself, but those joints are
    // set so that its two faces meet, in the model and while something moves (solveLoops in Motion.h).
    bool    closes = false;
    // As built: the values (dofKey) of the joints under it when it was made. When those move, the part moves along; and a loop
    // that is closed as built is closed with them.
    std::vector<std::pair<int, float>> ringAt;
    // As built, and the part follows its turn and slide from there. (False in files from before v1.29: there it stays where it
    // was modelled, whatever they say.) builtAt: what the turn or slide was where it was modelled.
    bool    posed = false;
    float   builtAt = 0;
    Vector3 frameX{0, 0, 0};            // the X direction where the part is now (placedJoint fills it in, not saved)
    // Where the joint takes hold on its two faces, and how far the body is shifted along the second one.
    JointSnap snaps[2];
    float   offX = 0, offY = 0;
    bool    runToEnd = false;   // shell, pattern, mirror: may take longer than g_stepSeconds, the user said so
    bool    jointFlip = false;  // the faces look the same way instead of at each other
    bool    keepTool = false;
    int   axis     = 1;       // revolve: 0 = sketch X axis, 1 = sketch Y axis
    float angle    = 360.0f;  // revolve, circular pattern
    // Pattern / Mirror: copy another feature's material
    int   sourceId  = -1;
    bool  circular  = false;  // pattern: around an axis instead of in a line
    bool  alongPath = false;  // pattern: spread along a sketch curve (sketchId2 / shapeId2) from end to end
    bool  pathTurn  = true;   // pattern along a path: turn each copy with the curve
    int   count     = 3;
    float spacing   = 20.0f;
    int   direction = 0;      // pattern: 0 = X, 1 = Y, 2 = Z (up). Mirror: 0 = Top, 1 = Front, 2 = Right plane
    // Mirror: 0 across that origin plane (or conId), 1 across the plane beside it through the middle of the body,
    // 2 across the flat face in edges[0].
    // Pattern: 2 along the straight edge in edges[0], or round its middle when it is a round one
    int   mirrorAt  = 0;
    // Line pattern, second direction (a grid): count2 rows `spacing2` apart along direction2
    int   count2     = 1;
    float spacing2   = 20.0f;
    int   direction2 = 2;
    // Sheet metal (src/SheetMetal.cpp). SheetMetal: a plate from closed sketch shape (sketchId/shapeId),
    // sheetThickness thick on the sketch's normal side (holeFlip: the other side), with the rules every
    // bend of it uses: inside bendRadius and kFactor (where the neutral line sits, 0..1 of the thickness).
    // sheetFlat shows it unfolded. Flange: on edge (edgeOwner, edgeSeg) of sheet sourceId: edgeOwner 0 = segment
    // edgeSeg of the plate's outline, else the tip edge of that flange; length `distance` after the bend,
    // bent `angle` degrees, up (away from the sketch side the plate sits on) or down (holeFlip).
    // Bend: folds sheet sourceId along sketch line (sketchId/shapeId) by `angle`, down if holeFlip;
    // the smaller side moves, symmetric = the other side.
    float sheetThickness = 1.5f;
    float bendRadius     = 1.5f;
    float kFactor        = 0.44f;
    bool  sheetFlat      = false;
    int   edgeOwner = 0, edgeSeg = 0;
    // More edges of the same flange. An edge that a flange itself has is named (its id, key * 10 + side): side 0 the tip,
    // 1 and 2 the ends. `key` is the number the edge got when it was clicked, so that taking one away doesn't rename the rest.
    // On the plate's own outline also: how many sides that had, and where the edge was, to find it again when lines are added.
    struct SheetEdge { int owner = 0, seg = 0, key = 0, of = 0; Vector2 a{0, 0}, b{0, 0}; };
    std::vector<SheetEdge> moreEdges;
    int   edgeKey = 0, edgeOf = 0; // the same for the first edge
    Vector2 edgeA{0, 0}, edgeB{0, 0};
    // A flange with a line of a sketch (sketchId, shapeId) follows that, with a bend at every corner: a contour flange. The corners
    // give its angles and lengths. The edge at the end of side k is named with key + 100 * k.
    // Where the flange stands: 0 the bend starts at the edge, 1 its outside is in line with the edge, 2 its inside is.
    // (The plate is cut back for that.) heightFrom, what `distance` is: 0 the flat part after the bend, 1 the height
    // from the outer faces, 2 from the inner ones. The 0s are how files from before v1.29 are.
    int   bendPos = 0, heightFrom = 0;
    int   widthKind = 0;           // 0 the whole edge, 1 `sheetWidth` in the middle, 2 widthOff1 and widthOff2 in from its ends
    float sheetWidth = 20, widthOff1 = 5, widthOff2 = 5;
    float ownRadius = -1;          // flange, bend: its own inside radius (-1 = the sheet's)
    int   hem = 0;                 // a flange folded over: 1 closed, 2 open, 3 teardrop, 4 rolled, with hemGap inside it
    float hemGap = 1;
    int   bendLine = 0;            // bend: the line is 0 the middle of it, 1 where it starts, 2 where it ends
    // SheetMetal, more rules: the gap where two flanges meet (-1 = they aren't fitted to each other, as in old files),
    // the slot beside a bend that stops along an edge (0 none, 1 straight, 2 round) and the hole where two bends meet
    // (0 none, 1 round, 2 square). contour: made from an open line, `distance` wide, with a bend at every corner.
    // flatView: only shown as the flat pattern, with every later cut in it (sheetFlat is the old way: flat from there on).
    float cornerGap = -1;
    int   reliefKind = 0, cornerKind = 0;
    float reliefWidth = 1.5f, reliefDepth = 1.5f, cornerSize = 3;
    // convert: made from the body that is there (`body`): edges[0] is the face that stays, the others are corners to rip open.
    // The bends and `sheetThickness` come from that body: `net` is what the last build made of it (not saved).
    bool  contour = false, flatView = false, convert = false;
    std::shared_ptr<const sheet::Net> net;
    // Construct: which kind, and what it is made from. The offset is in `distance`, angles in `angle`, and holeFlip takes
    // the other one of two planes that are in the middle.
    ConKind             conKind = ConKind::OffsetPlane;
    std::vector<ConRef> conRefs;
    // The construction feature this one uses (-1 = none). Sketch: the plane it lies on. Mirror: the plane it mirrors in.
    // Split: the plane it cuts along, `distance` from it. Revolve: the axis (with axis = 3). Pattern: the axis it goes
    // around or along, and conId2 for the second direction.
    int   conId = -1, conId2 = -1;
    bool grip = false;       // sketch on a face that isn't exactly on it (rounding), so what is made from it has to start a hair behind (not saved)
    SketchPlane con, con2;  // where those are, while building (not saved)
};
// Features that change picked faces of a body: edges[...] holds a point and the normal of each of them. (Draft: the
// first one is the face that stays. Thicken: the faces are on body `sourceId`.)
inline bool isFaceFeature(FeatureType t) { return t == FeatureType::PressPull || t == FeatureType::DeleteFace || t == FeatureType::Draft || t == FeatureType::Thicken || t == FeatureType::Emboss || t == FeatureType::SplitFace || t == FeatureType::ReplaceFace; }
// Where the picked faces start in edges: some have the face they are measured from first.
inline size_t firstFace(const Feature& f) { return f.type == FeatureType::Draft || (f.type == FeatureType::ReplaceFace && f.conId < 0) ? 1 : 0; }
inline bool isSheetFeature(FeatureType t) { return t == FeatureType::SheetMetal || t == FeatureType::Flange || t == FeatureType::Bend || t == FeatureType::Unfold || t == FeatureType::Refold; }

// A named number the user can use in any field, like "wall = 2" or "width = 40 + wall * 2".
struct Param {
    std::string name;
    std::string expr;
    double      value = 0;  // in mm, whatever the unit is
    std::string error;
    std::string unit = {};  // "" = mm, see kUnits (Parameters.h)
    std::string comment = {};
};

// Technical drawing (DRAWING workspace): one sheet with front / top / side / iso views of the part.
// Saved in the design. Views are worked out from the part each time; only choices and dimensions are kept.
struct DrawingDim {
    int   view = 0;          // 0 front, 1 top, 2 side
    // 0 horizontal, 1 vertical, 2 aligned, 3 diameter, 4 radius, 5 angle, 6 / 7 ordinate: how far right of / above an origin,
    // 8 a note on a hole seen from the side: a = the middle of its mouth, b as for a diameter
    int   kind = 0;
    // Measured points in the view (mm, view axes). Diameter and radius: a = centre, b.x = radius, b.y = leader length (sheet mm).
    // Angle: a = the corner, b and c = a point on each leg. Ordinate: a = the point, b = the origin.
    Vector2 a{0, 0}, b{0, 0}, c{0, 0};
    // Sheet mm from point a to the dimension line. Diameter and radius: leader angle, degrees. Angle: radius of the arc.
    float offset = 10;
    std::string prefix, suffix;  // around the number, e.g. "2x " or " H7"
    // Tolerance: 0 none, 1 plus/minus (tolUp), 2 deviations (tolUp over tolLo, signed), 3 limits (biggest over smallest size),
    // 4 a fit (ISO 286): the class, 5 the class with its deviations, 6 ... with its limits
    int   tol = 0;
    float tolUp = 0.1f, tolLo = -0.1f;
    std::string fit;         // "H7", "g6" or "H7/g6"
    std::string note;        // small text under the dimension line
    int   hole = -1;         // a diameter of a hole says all about it: depth, thread, counterbore. 0 no, 1 yes, -1 automatic ones: DrawingSheet::holeNotes, others: no
    std::string holeSize, holeMore;  // ... that text: "M8", and what comes after it ("\n" = a new line). Filled in by dwg::makeScene, not saved
    float holeDia = 0;
    // In DrawingSheet::autoEdits: which automatic dimension this changes, and whether it is dragged or taken away
    std::string key;
    bool  moved = false, hide = false;
    bool  gaps = false;      // its lines break where other dimensions and leaders cross them
};
// A view added by hand. Slots number the views of a sheet: 0..3 front, top, side, isometric, then 4 + index in `views`.
struct DrawingView {
    int     kind = 0;        // 0 section, 1 detail, 2 base view, 3 projected view
    int     parent = 0;      // slot of the view it is taken from (always before this one), -1 for a base view
    // Section: two points on the cutting line. Detail: centre, and radius in b.x (view mm).
    // Projected: b = which side of the parent it was put on (-1, 0 or 1 to the right and up; both = seen from the corner)
    Vector2 a{0, 0}, b{0, 0};
    int     orient = 0;      // base view: dwg::kOrientNames
    int     sheet = 0;       // base view: the flat pattern of the sheet metal step with this id instead, 0 = the part
    float   turn = 0;        // turned on the sheet, degrees counterclockwise (not details)
    int     style = -1;      // dwg::Style, -1 = like the sheet
    bool    flip = false;    // section: look the other way
    float   scale = 0;       // 0 = automatic (section: like its parent, detail: at least twice its parent)
    Vector2 pos{0, 0};       // sheet mm from the middle of the parent view to the middle of this one (base view: from the sheet's corner)
    std::string letter;      // "A" gives A-A for a section, A for a detail
};
struct DrawingBalloon {      // an item number placed by hand (it replaces the automatic one of that part)
    int     body = 1, view = 3;
    Vector2 at{0, 0};        // where it points (view mm); moves to a visible spot if the part is not there any more
    Vector2 pos{0, 0};       // sheet mm from the middle of the view to the balloon
    bool    hide = false;    // the part gets no balloon
};
struct DrawingNote {
    std::string text;        // "|" starts a new line
    int     view = -1;       // -1 = lies on the sheet, no leader
    Vector2 at{0, 0};        // where the leader points (view mm)
    Vector2 pos{0, 0};       // start of the text, sheet mm (from the middle of the view when it has one)
    bool    gaps = false;    // the leader breaks where others cross it
};
// Lines and signs drawn onto a view: they belong to its geometry.
struct DrawingMark {
    int     kind = 0;        // 0 centre line a-b, 1 centre mark on a circle, 2 centre marks on a circle of holes, 3 two edges carried on to where they meet
    int     view = 0;
    Vector2 a{0, 0}, b{0, 0};  // view mm. Mark: centre, radius in b.x. Pattern: middle, radius of the circle through the holes in b.x, of one hole in b.y
    Vector2 c{0, 0};         // edge extension: the corner the lines from a and b run to
};
struct DrawingSymbol {
    int     kind = 0;        // 0 surface texture, 1 feature control frame, 2 datum, 3 weld
    int     view = 0;
    Vector2 at{0, 0};        // what it points at (view mm)
    Vector2 pos{0, 0};       // sheet mm from there to the symbol
    int     type = 0;        // surface: 0 any way, 1 machined, 2 left as it is. Frame: dwg::kGeoNames. Weld: dwg::kWeldNames
    std::string text;        // surface: "Ra 3.2". Frame: the tolerance. Datum: its letter. Weld: its size, "a4"
    bool    dia = false;     // frame: a round tolerance zone
    int     material = 0;    // frame: 0 none, 1 maximum material (M), 2 least material (L)
    std::string datums;      // frame: letters, "A B C". Weld: what stands at the end of it, "111"
    // Frame: a second line under the first one
    bool        two = false, dia2 = false;
    int         type2 = 0;
    std::string text2{}, datums2{};  // (weld: text2 = the size on the other side)
    bool        around = false;  // counts all the way round
    int         side = 0;        // weld: 0 the side the arrow is on, 1 the other side, 2 both
    std::string run{}, run2{};   // weld: how long, on this and on the other side: "50", or "3x50 (100)" for three pieces with 100 between
    bool        site = false;    // weld: made where it is put up, not in the workshop
};
// A long view made shorter: a stretch of it is left out, and the rest moves together.
struct DrawingBreak {
    int     view = 0;
    bool    level = false;   // the break lines lie level, so height is taken away; else width
    Vector2 a{0, 0}, b{0, 0};  // from and to (view mm): only x counts, or only y when level
    float   gap = 4;         // sheet mm between the two halves
    int     style = 0;       // break lines: 0 zigzag, 1 wavy
    bool    along = true;    // the views lined up with this one leave out the same stretch
};
// Lines drawn by hand, on a view (they follow the part) or loose on the sheet.
struct DrawingShape {
    int     kind = 0;        // 0 line through the points, 1 rectangle (two corners), 2 circle (middle, a point on it), 3 arc (start, end, a point between)
    int     view = -1;       // -1 = loose on the sheet
    std::vector<Vector2> pts;  // view mm, or sheet mm when loose
    int     line = 0;        // 0 thick, 1 thin, 2 dashed, 3 centre line
    bool    closed = false;  // kind 0: back to the first point
};
struct DrawingPicture {
    Shared<std::string> data;  // the picture file, base64
    std::string ext;         // ".png"
    Vector2 pos{0, 0};       // top left corner, sheet mm
    float   width = 60, ratio = 1;  // sheet mm; height / width
    bool    frame = false;   // a thin line round it
};
struct DrawingRevision { std::string rev, text, date, by; };
// The sizes a view had when things were last placed on it. When the part changes, dimensions move along with them.
struct DrawingFollow {
    std::vector<float>   x, y;    // every different place a corner is at, sorted
    std::vector<Vector3> round;   // circles and arcs: centre, radius
};
struct DrawingSheet {
    int   paper = 0;          // dwg::paperName
    bool  portrait = false;   // upright
    bool  zones = true;       // numbers and letters along the edge
    std::string name;         // "" = Sheet1, Sheet2, ...
    int   projection = 0;     // 0 first angle (ISO, Europe), 1 third angle (US)
    int   scaleIndex = -1;    // into dwg::kScales, -1 = biggest that fits
    bool  hidden = true;      // dashed hidden lines
    bool  iso = true;         // an isometric view in the free corner
    bool  autoDims = true;    // overall sizes and hole diameters, worked out from the part
    bool  centreLines = true; // centre marks on circles
    Vector2 move[4] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};  // sheet mm each view was dragged from its place
    std::string title, partNo, material, drawnBy, date;
    int   titleStyle = 0;       // title block: 0 small, 1 big, with the ones below in it too
    std::string company, checkedBy, approvedBy, surface;
    std::string weight;         // "" = worked out, when the material is one we know
    std::vector<std::pair<std::string, std::string>> fields;  // boxes of one's own: name, text
    DrawingPicture logo;        // (only the picture itself counts)
    std::vector<DrawingDim> dims;  // dimensions added by hand
    std::vector<DrawingDim> autoEdits;  // changes to automatic dimensions (tolerance, text, place), found by key
    std::vector<DrawingView> views;     // section and detail views
    std::vector<DrawingBalloon> balloons;
    std::vector<DrawingNote> notes;
    std::vector<DrawingMark> marks;
    std::vector<DrawingSymbol> symbols;
    std::vector<DrawingRevision> revisions;  // table in the top right corner
    std::vector<DrawingBreak> breaks;
    std::vector<DrawingShape> shapes;
    std::vector<DrawingPicture> pictures;    // under everything else
    int   units = 0;          // 0 mm, 1 inches, 2 mm with inches in brackets, 3 inches with mm in brackets
    int   decimals = -1;      // -1 = as usual for the unit
    std::map<int, DrawingFollow> follow;     // by view slot
    bool  off[4] = {false, false, false, false};  // standard views taken off the sheet
    int   style[4] = {-1, -1, -1, -1};            // dwg::Style of the standard views, -1 = like the sheet
    int   holeView = -1;        // the view the hole table counts, -1 = no table
    Vector2 holeMove{0, 0};     // sheet mm it was dragged
    bool  holeGroup = false;    // one line for equal holes, without their places
    bool  partsList = false;    // table over the title block
    bool  autoBalloons = false; // a numbered balloon on every item
    bool  exploded = false;     // isometric view with the bodies pulled apart
    Vector2 partsMove{0, 0};    // sheet mm the parts list was dragged
    bool  holeNotes = true;     // automatic hole diameters say all about the hole. (Off in sheets from before this was there, as are the next two)
    bool  axes = true;          // centre lines along holes and round parts seen from the side
    int   threads = 0;          // 0 the way drawings show them, with thin lines; 1 every turn
    bool  turned = true;        // sizes on the steps of a turned part. (Off in sheets from before this was there, as is `fill`)
    bool  fill = true;          // the views use all the room there is, also beside the title block, and keep off the tables
    int   bendView = -1;        // the flat pattern whose bends stand in a table, -1 = no table
    Vector2 bendMove{0, 0};     // sheet mm it was dragged
    int   generalTol = 0;       // 0 none, 1..4 = ISO 2768 f, m, c, v (title block)
    std::map<int, std::string> partMaterials;  // body -> material typed in the parts list
    bool  made = false;       // asked for from the project page: listed there even with nothing changed on it
    bool used() const { return made || portrait || !zones || !name.empty() || !marks.empty() || !symbols.empty() || !revisions.empty() || !breaks.empty() || !shapes.empty() || !pictures.empty() || units || decimals >= 0 || holeView >= 0 ||
                               off[0] || off[1] || off[2] || off[3] || style[0] >= 0 || style[1] >= 0 || style[2] >= 0 || style[3] >= 0 || !dims.empty() || !title.empty() || !partNo.empty() || !material.empty() || !drawnBy.empty() ||
                               !date.empty() || paper || projection || scaleIndex >= 0 || !hidden || !iso || !autoDims || !centreLines ||
                               move[0].x || move[0].y || move[1].x || move[1].y || move[2].x || move[2].y || move[3].x || move[3].y ||
                               !autoEdits.empty() || !views.empty() || !balloons.empty() || !notes.empty() || partsList || autoBalloons ||
                               exploded || holeGroup || !turned || !fill || bendView >= 0 || titleStyle || !company.empty() || !checkedBy.empty() || !approvedBy.empty() || !surface.empty() || !weight.empty() || !fields.empty() || !logo.data.empty() || !holeNotes || !axes || threads || generalTol || !partMaterials.empty(); }
};

// RENDER workspace: materials and the scene around the part. Saved in the design.
struct RenderTweak {            // a material changed by hand
    Color colour{0, 0, 0, 0};   // alpha 0 = its own (or the body's)
    float rough = -1;           // below 0 = its own
    float scale = 1;            // size of its pattern, times
    bool  used() const { return colour.a || rough >= 0 || scale != 1; }
    bool  operator==(const RenderTweak& o) const { return colour.r == o.colour.r && colour.g == o.colour.g && colour.b == o.colour.b && colour.a == o.colour.a && rough == o.rough && scale == o.scale; }
};
struct RenderFace {             // a face with a material of its own
    EdgeRef     face;           // a: a point on it, n1: the way it looks there, and its name (FaceRefs.h)
    int         body = 0;
    int         material = 0;   // rnd::kMaterials index
    RenderTweak tweak;
};
struct RenderDecal {            // a picture on a face
    std::string         name;   // of the file it came from
    Shared<std::string> data;   // the file, base64
    std::string         ext;    // ".png"
    EdgeRef     face;
    int         body = 0;
    Vector2     move{0, 0};     // mm from the middle of the face, right and up
    float       width = 30;     // mm
    float       turn = 0;       // degrees
    float       opacity = 100;  // %
    bool        mirrored = false;
};
struct RenderScene {
    int   env = 0;              // rnd::kEnvNames
    bool  floor = true;         // a floor under the part that catches its shadow
    int   reflect = 1;          // floor reflection: 0 off, 1 soft, 2 mirror
    int   back = 0;             // rnd::Back: what is behind the part
    Color backColour{236, 238, 240, 255};
    float lightTurn = 80;       // degrees round the part
    float lightHeight = 50;     // degrees above the floor
    float softness = 0.45f;     // 0 hard shadows .. 1 very soft
    float brightness = 1.0f;    // exposure
    float contrast = 0, warmth = 0, saturation = 1;
    float edge = 0.2f;          // sharp corners look rounded by this radius, mm
    float lens = 29;            // focal length, mm on full frame. 29 = like the DESIGN workspace
    float blur = 0;             // 0..100: how much is out of focus
    bool  focusSet = false;
    Vector3 focus{0, 0, 0};     // the point that is sharp (otherwise what the camera turns round)
    int   size = 2;             // rnd::kSizeNames
    int   ownW = 1920, ownH = 1080;
    int   quality = 1;          // rnd::kQualityNames
    std::string         ownName;  // the user's own surroundings: the name of the .hdr file ...
    Shared<std::string> ownData;  // ... and a small copy of it (base64)
    std::map<int, int>         materials;  // body -> rnd::kMaterials index (missing = glossy plastic)
    std::map<int, RenderTweak> tweaks;     // by body
    std::vector<RenderFace>    faces;
    std::vector<RenderDecal>   decals;
    bool used() const { return env || !floor || reflect != 1 || back || lightTurn != 80 || lightHeight != 50 ||
                               softness != 0.45f || brightness != 1.0f || contrast != 0 || warmth != 0 || saturation != 1 || edge != 0.2f || lens != 29 || blur != 0 ||
                               size != 2 || quality != 1 || !ownData.empty() || !materials.empty() || !tweaks.empty() || !faces.empty() || !decals.empty(); }
};

// Stress study (SIMULATE > Stress): what is held and what pushes. Saved in the design; the answer is
// worked out again each time. A face is remembered as a point on it and which way it looks.
struct StressFace {
    Vector3 p{0, 0, 0}, n{0, 1, 0};
    float   spot = 0;               // 0: the whole face; else only a round place this wide (mm) round the point
    int     body = -1;              // the body it is on; -1 = StressStudy::body
};
struct StressHold {
    int kind = 0;                   // 0 fixed, 1 slides along the face (on a round hole: a pin), 2 leans on something, 3 a screw through each hole
    std::vector<StressFace> faces;
    float tight = 0;                // screws: tightened with, N
    bool  turned = false;           // ... with the head at the other end than the program thinks
};
struct StressLoad {
    int   kind = 0;                 // 0 force (N), 1 pressure (MPa), 2 twist (N m)
    std::vector<StressFace> faces;
    float amount = 100;
    int   dir = 0;                  // force: 0 push in, 1 pull out, 2 down, 3 up, 4 +X, 5 -X, 6 +Z, 7 -Z, 8 along `way`
                                    // pressure: 0 push, 1 suck. twist: 0 clockwise seen from outside, 1 the other way
    Vector3 way{0, -1, 0};          // force with dir 8: which way it points (any length)
    std::vector<float> sizes{};     // its amount in each of StressStudy::cases (0 = not there); that of the open case is `amount`
};
// One situation the part has to stand: the same loads, each with a size of its own.
struct StressCase {
    std::string name;
    bool        weight = false;     // the body's own weight counts (that of the open case is StressStudy::weight)
};
// Heat study: a face kept at a temperature, or one that heat flows into.
struct StressHeat {
    bool  fixed = true;             // amount is degrees C; else W
    std::vector<StressFace> faces;
    float amount = 60;
};
// Another body tested together with the first one.
struct StressPart {
    int body = 0;
    int material = 0;               // index into fea::materials() (saved by name)
};
// How two of the bodies meet, when it is another way than StressStudy::touch.
struct StressTouch {
    int a = 0, b = 0;               // bodies
    int how = 0;                    // 0 glued, 1 leans (friction), 2 slides
};
struct StressStudy {
    int  kind = 0;                  // what is worked out: 0 stress, 1 vibration, 2 buckling, 3 heat, 4 a lighter shape, 5 a drop
    int  body = -1;                 // the body studied (from the first face picked)
    std::vector<StressPart> more;   // ... and the bodies that are tested together with it
    float join = 0.05f;             // bodies closer than this are glued to each other, mm
    int   touch = 0;                // how bodies that touch meet: 0 glued, 1 lean on each other, 2 slide along each other
    std::vector<StressTouch> touches;  // ... but these
    float grip = 0.3f;              // friction
    std::vector<StressHold> holds;
    std::vector<StressLoad> loads;
    bool weight = false;            // the body's own weight pulls too
    std::vector<StressCase> cases;  // load cases; empty = only one
    int  caseAt = 0;                // the open one. study::openCase() changes it
    int  material = 0;              // index into fea::materials() (saved by name)
    int  detail = 1;                // 0 coarse, 1 normal, 2 fine
    int  layers = 1;                // how it is printed: 0 don't count the layers, 1 stacked up along Y, 2 along X, 3 along Z
    float infill = 100;             // % plastic inside the walls
    float walls = 1.2f;             // thickness of walls, floors and roofs, mm
    std::vector<StressFace> probes; // points on the surface where the answer is written out
    bool bothWays = false;          // repeated loads: pushed as hard the other way each time, not only on and off
    std::vector<StressHeat> warm;   // heat study
    float air = 20, cooling = 10;   // degrees C round the part, W/m2K it takes away
    float keep = 50;                // lighter shape: % of the material to keep
    float dropHigh = 1000;          // drop test: from how high, mm
    int   dropOn = 0;               // ... what it lands on: 0 bottom, 1 top, 2 front, 3 back, 4 left, 5 right, 6 dropSpot
    StressFace dropSpot;            // a place on the part
    bool used() const { return dropHigh != 1000 || dropOn || kind || !more.empty() || join != 0.05f || touch || !touches.empty() || grip != 0.3f || bothWays || !warm.empty() || air != 20 || cooling != 10 || keep != 50 || !holds.empty() || !loads.empty() || !cases.empty() || weight || material || detail != 1 || layers != 1 || infill != 100 || walls != 1.2f || !probes.empty(); }
};

// A variant (design table row): a named set of parameter values, like S / M / L of the same part.
struct Variant {
    std::string                        name;
    std::map<std::string, std::string> values;  // parameter name -> its value or formula in this variant
};

// A component: bodies that belong together and move as one. An inserted design is one (its id is that of the Import
// feature); others are made from bodies of this design.
struct Component {
    int              id = 0;
    std::string      name;
    std::vector<int> bodies;
    bool             fixed = false;     // locked in place: it can't be dragged, and in a joint the other part moves
    bool             inserted = false;  // from a file: goes away with its Import feature
    // From where in the timeline it holds: after the step `after` (0 = all of it), when the joints had the values in `then`.
    // What was put in place before that stays where it was put.
    int                                after = 0;
    std::vector<std::pair<int, float>> then;
    int                                parent = -1;  // the component it lies in: they move as one, and it still has its own name and place in the browser
};

// Parts that keep their places to each other, without joints between them. What moves one moves them all. Joints between
// parts of the group only say where they were put.
struct RigidGroup {
    int              id = 0;
    std::string      name;
    std::vector<int> bodies;
    bool             off = false;  // switched off: kept, but it holds nothing
    // From where in the timeline it holds: after the step `after` (0 = all of it), when the joints had the values in `then`.
    // What was put in place before that stays where it was put.
    int                                after = 0;
    std::vector<std::pair<int, float>> then;
};

// Steps next to each other in the timeline that are folded up into one
struct StepGroup {
    int              id = 0;
    std::string      name;
    std::vector<int> steps;  // their ids
    bool             folded = false;
    bool             has(int step) const { return std::find(steps.begin(), steps.end(), step) != steps.end(); }
};

// A way to look at the part that was given a name
struct SavedView { std::string name; Vector3 target{0, 0, 0}; float yaw = 0, pitch = 0, distance = 100; };

struct Document {
    std::vector<Feature> features;
    std::vector<Component> components;
    std::vector<SavedView> views;
    std::vector<StepGroup> groups;     // in the timeline (kept tidy by tidyGroups)
    std::vector<RigidGroup> rigidGroups;
    std::vector<int>     loopHold;   // joint values (dofKey) that stay when a loop is closed again: what was typed or dragged just now (not saved)
    std::vector<std::pair<int, int>> okTouch;  // bodies that may overlap: no collision warning
    std::vector<Param>   params;
    std::vector<Variant> variants;   // the design table (Parameters panel)
    int                  nextId = 1;
    Color                color{0, 0, 0, 0};  // the part's colour; alpha 0 = the theme's grey
    std::map<int, std::string> bodyNames;    // names given to bodies ("" / missing = BodyN)
    std::set<int> hiddenBodies;              // bodies that were hidden when the design was saved (the app keeps its own while it is open)
    std::string bodyName(int body) const {
        auto it = bodyNames.find(body);
        return it == bodyNames.end() || it->second.empty() ? "Body" + std::to_string(body) : it->second;
    }
    std::map<int, Color> bodyColors;         // colours of bodies 2, 3, ... (body 1 uses `color`)
    DrawingSheet         drawing;            // the technical drawing (DRAWING workspace): the sheet that is open
    std::vector<DrawingSheet> otherSheets;   // the sheets that are not open, in order
    int                  sheetAt = 0;        // where the open one comes among them
    int  sheetCount() const { return (int)otherSheets.size() + 1; }
    const DrawingSheet& sheet(int i) const { return i == sheetAt ? drawing : otherSheets[i < sheetAt ? i : i - 1]; }
    DrawingSheet& sheet(int i) { return const_cast<DrawingSheet&>(static_cast<const Document*>(this)->sheet(i)); }
    void openSheet(int i);                   // put sheet i in `drawing`
    int  addSheet();                         // a blank one after the last, with the same paper and title block; opens it
    void removeSheet(int i);                 // not the only one
    bool hasDrawing() const { return drawing.used() || !otherSheets.empty(); }
    RenderScene          render;             // materials and scene (RENDER workspace)
    StressStudy          stress;             // the stress study (SIMULATE tab)
    std::map<std::string, std::string> fonts;  // fonts used by text shapes: name -> font file, base64
    Color bodyColor(int body) const {
        if (body <= 1) return color;
        auto it = bodyColors.find(body);
        return it == bodyColors.end() ? Color{0, 0, 0, 0} : it->second;
    }

    const Component* componentOf(int body) const;       // nullptr when it is a loose body
    Component*       component(int id);
    // at: as it is while step number `at` of the timeline is built (default: at the end)
    int              heldFrom(int after) const;         // the first step at which a component or group with this `after` holds
    const Component* component(int id) const { return const_cast<Document*>(this)->component(id); }
    std::vector<int> inside(const Component& c) const;  // its bodies, and those of the components in it
    const Component* outermost(int body) const;         // the component it moves with, which may hold the one it is in
    std::vector<int> mates(int body, int at = 1 << 30) const;     // the bodies of its (outermost) component, or just the body
    std::vector<int> together(int body, int at = 1 << 30) const;  // everything that always moves with it: its component and rigid groups
    bool             sameComponent(int a, int b) const; // one body, or two of the same component
    bool             sameUnit(int a, int b, int at = 1 << 30) const;  // ... or held together by a rigid group
    RigidGroup*      group(int id);
    int              maxBody(int exceptId = -1) const;  // the highest body number any feature uses

    int            indexOf(int id) const;
    Feature*       find(int id);
    const Feature* find(int id) const;
    std::string    newName(FeatureType t) const;
    std::string    newName(ConKind k) const;  // "Plane1", "Axis2"... the first that is free
};

// Keep the list of components in step with the features: inserted designs are on it, deleted ones are not.
void syncComponents(Document& doc);
// Move sketches that sit on an extrude's end face to where that face is now.
// (Those that know their face by name are moved while the part is built, see buildModel.)
void updateAttachedPlanes(Document& doc);
void attachPlane(const Document& doc, Feature& sketch);
// If (point, normal) is an end face of an extrude, return that extrude's id (and which end).
// owner: the feature known to have made that face (-1 = not known): only that one will do.
int findCapFace(const Document& doc, Vector3 point, Vector3 normal, int& cap, int owner = -1);

// The region a shape encloses in its sketch: the shape minus closed shapes directly inside it.
// Move shapes so the sketch's dimensions hold (in order: a shape can follow one that follows another).
void applySketchDims(Feature& sketch);
bool dimPoint(const Feature& sketch, int shapeId, int pt, Vector2& out);
// Ready-made solids: a sketch plus an extrude or revolve (0 box, 1 cylinder, 2 sphere, 3 torus). Appends to doc, returns the solid's feature id.
int addPrimitiveFeatures(Document& doc, int kind, int body, int insertAt = -1);
// A number that changes when anything about the shapes changes: tells if something worked out from a
// sketch is still right. (Not the sketch's plane or rules.)
size_t shapesPrint(const Feature& sketch);
// The area regionFor gives, as triangles to draw it with (3 points each).
std::vector<Vector2> fillTriangles(const Polygon2& outer, const std::vector<Polygon2>& holes);
bool regionFor(const Feature& sketch, int shapeId, Polygon2& outer, std::vector<Polygon2>& holes);
// An open line thickened into a wall `thickness` wide (centred on the line). False for anything else.
bool thinRegion(const Feature& sketch, int shapeId, float thickness, Polygon2& outer, std::vector<Polygon2>& holes);
bool isOpenCurve(const Feature& sketch, int shapeId);
// An open line and all the others that touch it, by an end or from the side: what a wall along it goes on into. The line itself is first.
std::vector<int> linesJoined(const Feature& sketch, int shapeId);
// The area a feature uses: its closed shape, or the wall around an open line (f.thin)
bool featureRegion(const Feature& sketch, const Feature& f, Polygon2& outer, std::vector<Polygon2>& holes);
std::string toBase64(const std::string& bytes);
std::string fromBase64(const std::string& text);
// Screw hole presets (sizes for 3D printing): set a Hole's size, type and depth for a screw.
// The one shape of a basic shape made with the Box, Cylinder, Sphere, Torus or Tube tool. nullptr when its sketch or
// feature was changed into something else: then it is an ordinary extrude or revolve.
Shape* primitiveShape(Document& doc, const Feature& f);
void   sizeSphere(Shape& s, float diameter);   // the half circle a sphere is spun from; it stays on its lowest point
// Every number of a feature or a shape that can be typed, with its name in `exprs`.
using NumberVisitor = std::function<void(const std::string& key, float& v)>;
void   visitNumbers(Feature& f, const NumberVisitor& fn);
void   visitNumbers(Shape& s, const NumberVisitor& fn);
void   sizeChanged(Shape& s, float w, float h, float diameter);  // these were its sizes: keep what `centred` says
// A vector turned like a Move does it (degrees about X, then Y, then Z), and such angles turned `deg` more about a world axis
Vector3 turnedBy(Vector3 v, Vector3 turn);
Vector3 turnMore(Vector3 turn, int axis, float deg);
// Which sketch goes with this feature when it is deleted: made for it, hidden, and nothing else uses it (-1 = none).
int ownSketch(const Document& doc, const Feature& f);
// A hole in a round face: its sketch lies on a hidden tangent plane that was made with it. That plane goes with the sketch (-1 = none).
constexpr const char* kRoundPlane = "Round face";
int ownPlane(const Document& doc, int sketchId);
// Take a step out of the timeline, with what can't be without it: its own sketch, or what was made from a sketch.
void deleteStep(Document& doc, int id);
// Is the later step made from the earlier one (its sketch, a face or edge it makes, a plane, the step it copies)?
bool builtFrom(const Feature& late, const Feature& early);
// Put a step at another place in the timeline, with its own sketch. "" when done, otherwise why it can't go there.
std::string moveStep(Document& doc, int id, int to);
// The same for several at once: they go in before step number `gap` (the number of steps = last), in the order they have.
// A step that lands between two of a group is part of it, one that is taken out of it isn't.
std::string moveSteps(Document& doc, const std::vector<int>& ids, int gap);
// Steps that are gone leave their group, and what was put in between joins it. A group is always one row of steps.
void        tidyGroups(Document& doc);
int         groupOf(const Document& doc, int step);  // place in Document::groups, -1 = none
int         makeGroup(Document& doc, const std::vector<int>& ids);  // with everything between them. Returns its place
constexpr int kScrewCount = 11;
extern const char* const kScrewNames[kScrewCount];
void applyHolePreset(Feature& f, int screw, int kind);
void applyHoleHead(Feature& f, int type);    // room for that screw's head: 0 none, 1 counterbore, 2 countersink, 3 a pocket for its nut
bool screwHasInsert(int screw);              // is there a heat-set insert this size?
constexpr int kHoleThread = 5;               // Feature::holeKind
inline bool holeThreaded(const Feature& f) { return f.type == FeatureType::Hole && f.holeKind == kHoleThread; }
double threadDepth(double pitch);            // how deep a metric thread is cut, on one side
// The holes of one Hole step: 0 is its own circle, 1... are holeMore.
inline int holeCount(const Feature& f) { return 1 + (int)f.holeMore.size(); }
inline int holeShape(const Feature& f, int k) { return k > 0 && k <= (int)f.holeMore.size() ? f.holeMore[k - 1].shapeId : f.shapeId; }
float&      holeOff(Feature& f, int k, int edge);         // how far hole k is from edge 0 or 1
std::string holeOffKey(const Feature& f, int k, int edge);  // ... and the name of its formula
// Takes a body out of the stress study, with what is held and pushed on it. The next one takes its place when it was the first.
void        dropFromStudy(StressStudy& st, int body);
// These bodies are gone for good, and the next new body can get one of their numbers: forgets how they looked and what they were part of.
void        forgetBodies(Document& doc, const std::set<int>& gone);
void        forgetUnusedBodies(const Document& before, Document& now);  // the same for the numbers that no step uses any more
void        ownCopies(const Document& doc, Feature& f);      // a second Move that copies makes copies of its own, not more of the first one's
void        removeHole(Document& doc, Feature& f, int k);   // one of several; its circle goes too when it was made for the hole

// (Parameters and formulas are in Parameters.h.)
// Variants: the current parameter values as a new variant; switch to one (sets the parameters, run
// applyParameters after); which variant the parameters match right now (-1 = none).
Variant captureVariant(const Document& doc, const std::string& name);
void    useVariant(Document& doc, int index);
int     currentVariant(const Document& doc);
// Find which formula slot a number field edits (owner's formula map + key), by the number's address.
std::map<std::string, std::string>* exprSlot(Document& doc, const float* p, std::string& key);
// Numbers measured along world Z are shown as user Y, with the sign turned over (see toUser). Is this one of them?
// `key` as in visitNumbers.
bool        shownFlipped(const Feature& f, const std::string& key);
bool        shownFlipped(const Document& doc, const float* p);
std::string flippedFormula(const std::string& expr);  // "width / 2" <-> "-(width / 2)"
void        flipNumber(Feature& f, const std::string& key, float& value);  // the number and its formula
// Move, inserted design, Split: another user axis (0 X, 1 Y, 2 Z). The number shown stays the same.
void        setUserAxis(Feature& f, int axis);

std::string saveDocument(const Document& doc);
bool        sameDocument(const Document& a, const Document& b);  // would they be saved as the same file?
bool        loadDocument(const std::string& text, Document& doc, std::string& error);

// What a drawing looks like, without what is on it: paper, projection, units, title block, logo. For templates.
std::string sheetLook(const DrawingSheet& sheet);
bool applyLook(DrawingSheet& sheet, const std::string& look);  // false = not one of those
