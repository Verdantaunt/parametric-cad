#pragma once
// Rebuilds the solid part from the document's features, in order.

#include "Bores.h"
#include "Construct.h"
#include "Document.h"
#include "MeshImport.h"
#include "Skin.h"
#include <array>
#include <manifold/manifold.h>
#include "SheetMetal.h"
#include "StepFile.h"
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

struct PickTree;    // for finding what the mouse is over (Pick.cpp)
struct BodySolids;  // the bodies as solids (Modeler.cpp), for checks like interference

struct BuildResult {
    std::vector<Triangle3>                    tris;
    std::vector<std::pair<Vector3, Vector3>> edges;   // sharp edges, for drawing outlines
    std::vector<std::pair<Vector3, Vector3>> edgeNormals; // the two face normals beside each edge (0 if odd)
    std::vector<bool>                         edgeConvex;
    std::vector<int>                          edgeBody;    // which body each edge belongs to  // outside corner (can be rounded by cutting)
    std::vector<Vector3>                      vertices; // corner points (for measuring/snapping)
    std::vector<int>                          vertexBody; // the body each of them belongs to
    std::vector<std::string>                  errors;   // one per feature, "" when fine
    std::map<int, std::string>                warned;   // feature id -> its text in `errors` when that is only a warning: the step was built, with what it had left
    // Is what `errors` says about feature i (with this id) only a warning?
    bool warning(size_t i, int id) const { auto w = warned.find(id); return w != warned.end() && i < errors.size() && errors[i] == w->second; }
    std::vector<int>                          bodyIds;  // the bodies that have material, in number order
    std::vector<std::pair<size_t, size_t>>    bodyTris; // each body's range in tris [first, end)
    std::map<int, SketchPlane>                 sketchPlanes; // sketches on faces that moved with their face
    std::set<int>                              grip;         // sketches that aren't exactly on their face (Feature::grip)
    std::map<int, std::pair<Vector3, Vector3>> jointFaces; // joint id -> where its two face centres are now
    struct Hinge { Vector3 a{0, 0, 0}, b{0, 0, 0}; bool flip = false; };
    std::map<int, Matrix>                      jointCarried; // joints whose bodies were moved on afterwards, both together: by how much
    std::map<int, Vector3>                     snapNow[2];   // where a joint takes hold on its first / second face, from the face's middle
    std::map<int, float>                       loopRest;     // joint values (dofKey) that were changed to close the loops
    std::map<int, Hinge>                       jointHinges; // hinge joints: the hinge line now (moved with its face); flip = opens from b to a
    std::map<int, Matrix>                      partPose;    // inserted designs (by the id of their step): from their own file to where they are here
    std::map<int, Matrix>                      bodyPose;    // bodies swung by opened hinges: from the closed assembly to how they are shown
    std::vector<int>                           triFeature;  // the feature that made each triangle (-1 = not known)
    std::vector<int>                           triFace;     // which face each triangle is on, curved ones too (only from buildModelBefore)
    std::map<int, std::pair<float, float>>     spans;       // extrudes with more than a distance: where they start and end, from their sketch
    // Picked faces and edges (FaceRefs.h), by feature id
    std::map<int, std::vector<EdgeRef>>        picks;      // to keep in the document: with names, joints and sketches moved along
    struct Drawn { std::vector<Shape> shapes; std::vector<SketchRule> rules; };
    std::map<int, Drawn>                       sketches;   // sketches with shapes tied to the part: as they are now
    std::map<int, std::vector<EdgeRef>>        foundEdges; // fillets and shells: where their edges / faces are now
    std::map<int, ConGeom>                     construct;  // construction planes, axes and points: where they are
    std::map<int, Vector3>                     movePivot;  // moves that turn around the middle of what they move: that point
    std::map<int, std::vector<Vector2>>        holeAt;     // holes placed from edges: the middle of each, in their sketch
    std::map<int, std::map<int, EdgeRef>>      holeRound;  // ... and the round edges some of them are in the middle of (Feature::holeRound)
    std::set<int>                              timedOut;   // steps that were stopped (TimeLimit.h): the part is built without them
    struct LookFace { EdgeRef pick; Vector3 middle{0, 0, 0}, on{0, 0, 0}, normal{0, 1, 0}; bool found = false; };
    std::vector<LookFace>                      lookFaces;  // faces with a material of their own, then those with decals (RenderScene): where they are now
    std::map<int, std::vector<EdgeRef>>        lostEdges;  // picks that are gone (where they last were)
    // Sheet metal: where the sheet with this feature id is now, and whether it lies flat. (Until something else is done to its body than cutting it.)
    struct SheetPlace { int body = 1; bool flat = false; manifold::mat3x4 pose = manifold::mat3x4(manifold::la::identity); };
    std::map<int, SheetPlace>                  sheets;
    std::map<int, std::vector<Feature::SheetEdge>> sheetEdges;  // the edges that flanges are on: to keep in the document
    std::map<int, std::shared_ptr<const sheet::Net>> nets;  // sheets made from a solid: what came of it (Feature::net)
    std::shared_ptr<const BodySolids>          solids;
    std::map<uint32_t, int>                    importMarks;  // Manifold's number for the mesh of each opened STEP body: its feature
    std::map<uint32_t, std::pair<int, std::shared_ptr<const Skin>>> skins;  // ... and for lofts, sweeps and the like: the feature, and its smooth surfaces
    mutable std::shared_ptr<const PickTree>    pickTree;  // made the first time something is picked
    std::map<int, ThreadInfo>                  threads;   // what drawings say about a step: its thread, or the insert its holes are for
    Vector3 boundsMin{0, 0, 0}, boundsMax{0, 0, 0};
    bool    empty = true;
};

// Remembers how the last few builds got on, so a changed document is only built again from the first
// feature that is different (Modeler.cpp). Give the same one to every build of a design being edited.
struct BuildMemory;
std::shared_ptr<BuildMemory> makeBuildMemory();
std::shared_ptr<BuildMemory> copyBuildMemory(const BuildMemory& m);
BuildResult buildModel(const Document& doc, BuildMemory* memory = nullptr);
bool hasThreads(const Document& doc);
// The same with every thread as a smooth wall: a drawing shows threads with thin lines, not with their turns.
BuildResult buildPlainThreads(const Document& doc, const BuildResult& real, BuildMemory* memory = nullptr);

// The flat pattern of a sheet as the part is now, with the holes that later steps made in it. `note`: what isn't in it ("" = all is).
bool flatPattern(const Document& doc, const BuildResult& r, int sheetId, sheet::Layout& out, std::string& error, std::string& note);

// Square millimetres of the areas a feature uses. What two areas share counts once.
float featureArea(const Feature& f, const Feature& sketch);
// The sketch of an extrude or revolve was changed. A shape drawn inside what is already solid would become a hole
// in it: it is taken in as one more area instead (`kept`), so the part stays as it was. An area between lines that
// was split is followed too. True: f was changed.
bool keepAreas(Feature& f, const Feature& before, const Feature& now, std::vector<int>& kept);
// After building: put what the build learned about picked faces and edges back into the document it was built from.
void rememberPicks(Document& doc, const BuildResult& r);
// While a number is typed, "110" is 1 and 11 on the way, and while something is dragged it passes through every size.
// On a part that small, a pick can end up on the wrong edge, and what is drawn on faces in the wrong place. So each
// build in one go starts from what was picked before the first of them. Use it in place of rememberPicks:
class FirmPicks {
public:
    void beforeBuild(Document& doc, bool goesOn);  // goesOn: still the same typing or dragging as at the last build
    void remember(Document& doc, const BuildResult& r);
private:
    struct Kept { Feature was; std::string became; };
    std::map<int, Kept> m_kept;  // by feature id
    std::vector<EdgeRef> m_looks, m_looksBecame;  // the faces with a material or a decal of their own
};
// The bodies as solids for a STEP file, with what is known about their surfaces. which: only these (empty = all).
std::vector<step::Solid> stepBodies(const Document& doc, const BuildResult& r, const std::set<int>& which = {});
// The other way: a body from a STEP file as an Import feature (id, name and body are for the caller to fill in).
Feature stepFeature(const step::Solid& s, const std::string& file);
// The same for a part from a mesh file: repaired, its flat sides made straight, and in mm. False when it can't be closed.
bool meshFeature(MeshBody part, const std::string& file, Feature& f);
// The line of an edge on the plane of a hole that is measured from it: a point on it, and the way into the face.
bool holeEdge(const EdgeRef& e, const SketchPlane& p, Vector2& on, Vector2& in);
// How many separate edges the picked pieces make (a curved edge is many pieces but one edge).
int edgeCount(const std::vector<EdgeRef>& edges);
// Size and weight of each body, for the Properties panel.
struct BodyStats {
    int     body = 0;
    double  volume = 0;  // mm^3
    double  area = 0;    // mm^2
    Vector3 lo{0, 0, 0}, hi{0, 0, 0};
    Vector3 centre{0, 0, 0};  // centre of mass (solid of even density)
};
std::vector<BodyStats> bodyStats(const BuildResult& r);
// Every body set down on the ground (height 0) and spread out in rows with `gap` between them,
// rows no wider than bedWidth (when the bodies fit): one set of triangles ready for a print plate.
std::vector<Triangle3> layoutForPrint(const BuildResult& r, float gap = 5, float bedWidth = 220);
// 3D printing: does triangle t point down more steeply than `angle` degrees past upright (and
// isn't lying on the bed, the lowest level of the part)? overhangArea adds up those triangles.
bool   isOverhang(const Triangle3& t, float angle, float bedY);
double overhangArea(const BuildResult& r, float angle);
// The way up that needs the least support for one body: tries each big flat face (and the six sides)
// face down, scores support area minus half the area resting on the bed. Returns the direction that
// should point down (0, -1, 0 = as it is now), and the support area as it is and that way down.
Vector3 bestWayDown(const BuildResult& r, int body, float angle, double& supportNow, double& supportBest);
// Wall thickness for 3D printing: for every triangle, how far it is straight through the material to the
// next surface (from the triangle's middle, against its normal). Values over maxDist come back as maxDist.
// across: the triangle on that far side (-1 = none that close).
std::vector<float> wallThickness(const BuildResult& r, float maxDist, std::vector<int>* across = nullptr);
// Interference: where two bodies take up the same space.
struct Overlap {
    int                    bodyA = 0, bodyB = 0;
    double                 volume = 0;   // mm^3
    std::vector<Triangle3> tris;         // the shared lump, to show it
};
std::vector<Overlap> findOverlaps(const BuildResult& r);
// How the body `tool` meets the others: the one it shares the most space with, or else one it touches (body 0 = none).
struct Meeting { int body = 0; double shared = 0, own = 0; };  // mm^3: what they share, and the whole tool
Meeting meets(const BuildResult& r, int tool, const std::set<int>& skip);
// The bodies that `movers` would run into when they are all moved by `by`.
std::vector<int> bodiesHit(const BuildResult& r, const std::vector<int>& movers, Matrix by);
std::vector<int> bodiesHit(const BuildResult& r, const std::map<int, Matrix>& movers);  // each moved its own way; what moves isn't looked for
// Places on a flat face where a joint can take hold (kinds as in JointSnap): the middles of holes and round edges,
// the corners and the middles of straight edges. radius: of the hole.
struct FacePoint { int kind = 0; Vector3 at{0, 0, 0}; float radius = 0; };
std::vector<FacePoint> facePoints(const std::vector<std::array<Vector3, 3>>& face, Vector3 normal);
// How a joint moves its body. Give it the joint with its two faces as they are now, `a` where it takes hold.
Matrix jointPlacing(const Feature& joint);
// The two directions its offsets (offX, offY) go in, along the face with this normal
void jointAxes(Vector3 normal, Vector3& x, Vector3& y);
// ... and with the joint's own turn of them, and where its parts went. n: the normal of the second face.
void jointFrame(const Feature& joint, Vector3& n, Vector3& x, Vector3& y);
// Clearance: the smallest gap between each pair of bodies that don't touch, when under `searchLength`.
struct Gap {
    int    bodyA = 0, bodyB = 0;
    double gap = 0;  // mm
};
std::vector<Gap> findGaps(const BuildResult& r, double searchLength = 5.0);
// The outline where a plane cuts all bodies, in that plane's 2D coordinates.
// axis 0/1/2 = X/Y/Z (plane at `offset` along it, seen like the Right / Top / Front origin plane).
std::vector<Polygon2> sectionLoops(const BuildResult& r, int axis, float offset);
// The cut face of one body where the plane dot(n, p) = at goes through it, and the lines round it.
struct CutFace {
    std::vector<Vector3>                     tris;  // three corners each, both ways round
    std::vector<std::pair<Vector3, Vector3>> lines;
};
CutFace cutFace(const BuildResult& r, int body, Vector3 n, float at);
// The part cut by any plane through `point`, for section drawings: what lies on the far side along `dir`, closed
// where it was cut, and the cut faces themselves in (u, v) coordinates. u, v, dir are unit vectors with
// dir = v x u (dir points away from the viewer). Bodies in `skip` are left out.
struct SectionCut {
    std::vector<Triangle3> tris;
    std::vector<int>       triBody;                               // the body of each triangle
    std::vector<std::pair<int, std::vector<Polygon2>>> faces;     // body, outlines (holes too: fill them even-odd)
};
SectionCut sectionCut(const BuildResult& r, const std::set<int>& skip, Vector3 point, Vector3 u, Vector3 v, Vector3 dir);
// The bodies with everything above the plane taken off, so that where it cuts through them are edges (PartEdges.h).
// Only its triangles and edges are filled in.
BuildResult halfModel(const BuildResult& r, const SketchPlane& plane, const std::set<int>& skip = {});
// Collisions during joint motion: each moving joint is stepped from its From to its To value and
// its body tested against the others. One entry per joint that hits something.
struct MotionHit {
    int    jointId = 0, otherBody = 0;
    int    way = 0;      // which of its ways to move
    float  value = 0;    // first turn (deg) or gap (mm) where they touch
    double volume = 0;
};
std::vector<MotionHit> findMotionHits(const Document& doc, const BuildResult& r, int steps = 72);
// For a joint with motion: how its body moves from where the model puts it to turn (or gap) `value`.
// Give it placedJoint(joint, r): the joint with its faces and hinge line where the model has them now.
// The other two are for joints that move more than one way (dofCount in Motion.h).
Matrix jointMotion(const Feature& joint, float value, float second = 0, float third = 0);
Feature placedJoint(const Feature& joint, const BuildResult& r);
// The joint that places `body` last (nullptr if none, or if that joint has an error).
// Of those before step `end`, with components and groups as they are at step `at`.
const Feature* placingJoint(const Document& doc, const BuildResult& r, int body, int end = 1 << 30, int at = 1 << 30);
// While one of these is alive, the document and the build it was made with aren't changed: placingJoint looks things up instead
// of going through all steps for each body, which takes long with hundreds of parts. Making one inside another costs nothing.
class StillAssembly {
public:
    StillAssembly(const Document& doc, const BuildResult& r);
    ~StillAssembly();
    StillAssembly(const StillAssembly&) = delete;
    StillAssembly& operator=(const StillAssembly&) = delete;
    struct Map;
private:
    std::unique_ptr<Map> m_map;
    const Map*           m_before = nullptr;
};
// Bodies that ride along when `body` moves: those jointed onto it, and onto them, and so on.
std::vector<int> carriedBodies(const Document& doc, const BuildResult& r, int body);
// How far a moving joint can go from where it rests before its body (with the bodies it carries)
// runs into another body, inside motionMin..motionMax. Two bodies that overlap where they rest already are not
// looked at (a shaft pressed into its bearing); false says that there were some.
// way: which of its ways to move (dofCount). An endless turn that meets nothing gets the range kEndless.
bool freeRange(const Document& doc, const BuildResult& r, const Feature& joint, float& lo, float& hi, int steps = 48, int way = 0);
// The shell feature being edited: it is built rougher so typing stays quick. -1 = none.
extern thread_local int g_previewShell;
// The part as it was just before feature `beforeId` (for picking its edges and faces).
// Which whole faces (triFace) run smoothly into each other, like a wall and the rounding beside it. At least one of
// the two is curved: flat faces that hardly bend are still faces of their own.
using FaceNeighbours = std::map<int, std::vector<int>>;
FaceNeighbours smoothNeighbours(const BuildResult& r);
BuildResult buildModelBefore(const Document& doc, int beforeId, BuildMemory* memory = nullptr);
