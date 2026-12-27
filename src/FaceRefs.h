#pragma once
// Finding faces and edges again after the part changed.
//
// Every solid a feature adds or cuts keeps its mark through the later joins, cuts and moves (Manifold calls it the
// original ID). So a face of the finished part can tell which feature made it, and from the feature's sketch which
// line of the drawing it stands on. That is its name (FaceName in Document.h): "the side of Extrude1 on line 2 of
// rectangle 1". An edge is named by the two faces that meet there. Fillets, joints, face sketches and the like
// remember names, so they still find their face when a size changes.

#include "Document.h"
#include "Modeler.h"

#include <manifold/manifold.h>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace refs {

// A face that a step put in the place of another one: the top after a Press pull is still the top, and a side that was given
// a draft is still that side. It keeps the name, so what was made on it before or after follows it.
struct Stand {
    FaceName       name;
    manifold::vec3 normal{0, 0, 0};
    double         offset = 0;       // of its plane, along the normal
    double         lean = 0;         // more than 0: the face leans up to this many degrees from `normal`, and `offset` says nothing
};

// One feature's solid (or one copy of it) inside a body.
struct Piece {
    uint32_t         mark = 0;    // Manifold's original ID
    manifold::mat3x4 pose;        // where that original is now
    int              feature = -1;  // who put it here
    int              source = -1;   // who shaped it (differs for the copies of a pattern or mirror)
    manifold::mat3x4 back;        // from now to where the feature made it (undoes later moves)
    manifold::mat3x4 toSource;    // from there to where the source feature made the first one
    manifold::vec3   lo, hi;      // the feature's solid: positions are remembered relative to this box
    std::vector<Stand> stands;    // as the feature made it
};

struct FaceHit {
    int     body = 0;
    Vector3 centre{0, 0, 0}, normal{0, 0, 0};
    float   offset = 0;  // of its plane, along the normal
    std::vector<std::array<Vector3, 3>> tris;
    int     tri = -1;    // its biggest triangle, in Tracker::triangles
};

struct EdgeResult {
    std::vector<EdgeRef> found;   // where the edges are now
    std::vector<EdgeRef> stored;  // the picks, with names filled in (same order as they came)
    std::vector<EdgeRef> lost;    // picks with no edge any more
};

class Surface;  // one body's faces and sharp edges, worked out once

// "Feature" that the cut face of a slice belongs to (Tracker::slice)
constexpr int kCutFace = 1 << 30;

class Tracker {
public:
    explicit Tracker(const Document& doc);
    ~Tracker();
    // Everything it knows, to carry on from later (a build that starts halfway down the timeline).
    struct First { manifold::mat3x4 pose; int feature; };
    struct State {
        std::map<int, std::vector<Piece>> bodies;
        std::map<uint32_t, First>         first;  // where each original was first used
    };
    State state() const { return {m_bodies, m_first}; }
    void  restore(const State& s);
    // Keep these in step with the bodies while the model is built: call one of them after every change to a body.
    void add(int body, int feature, const manifold::Manifold& solid, const std::vector<Stand>& stands = {});
    void move(int body, const manifold::mat3x4& m);
    bool poseOf(int body, int feature, manifold::mat3x4& out) const;  // how far what `feature` put in this body has been moved since
    void copyTo(int from, int to, const manifold::mat3x4& m);  // `to` also gets the pieces of `from`, moved by m
    void drop(int body);
    // `to` is body `from` with everything on one side of a plane taken off: the same faces, and a cut one (kCutFace).
    void slice(int from, int to, const manifold::Manifold& half);

    // The feature that made each triangle of a mesh of this body (-1 = unknown).
    std::vector<int> owners(int body, const manifold::MeshGL& mesh) const;
    // Split face puts a line on a face that is the same shape on both sides: for each triangle a number that is different on
    // the two sides of it. Empty when nothing on this body is split.
    std::vector<int> splits(int body, const manifold::MeshGL& mesh) const;

    EdgeResult findEdges(const std::vector<EdgeRef>& picks, int body, const manifold::Manifold& solid) const;
    // The same edges after a face with this normal was moved this far: found by where they must have gone, not by their names.
    EdgeResult followEdges(const std::vector<EdgeRef>& edges, Vector3 normal, float distance, int body, const manifold::Manifold& solid) const;
    // Find a picked face by its name in any of these bodies; false when it is gone.
    using Bodies = std::vector<std::pair<int, const manifold::Manifold*>>;
    bool findFace(const EdgeRef& pick, const Bodies& bodies, FaceHit& hit) const;
    // Name the flat face at `point` (on its plane, facing `normal`). anywhere: when the point is beside every face
    // on that plane, take the nearest one. False if no face is there.
    bool nameFace(EdgeRef& pick, Vector3 point, Vector3 normal, const Bodies& bodies, bool anywhere) const;

    // Find one edge in any of these bodies. `now` is where it is, its ends the same way round as the pick's; `curve` has the
    // pieces of the whole smooth curve it is part of. The pick gets a name if it has none. False when it is gone.
    bool findEdge(EdgeRef& pick, const Bodies& bodies, EdgeRef& now, std::vector<std::pair<Vector3, Vector3>>& curve) const;
    std::vector<std::array<Vector3, 3>> triangles(int body, const Bodies& bodies) const;
    // Which face each triangle of the body is on (numbers from 0). A curved face, like the wall of a hole or a
    // rounding, is one face here, where findFace only knows its flat pieces.
    std::vector<int> wholeFaces(int body, const manifold::Manifold& solid) const;

    // The same, but nothing is kept for later: for several bodies at the same time.
    std::vector<int> facesApart(int body, const manifold::Manifold& solid) const;

    // How big a rounding (or bevel) these edges have room for: past the far side of a flat face beside one of them, or into the
    // rounding of the edge across from it, it would eat up what isn't there. A big number when nothing is in the way.
    float roomFor(const std::vector<EdgeRef>& edges, bool bevel, int body, const manifold::Manifold& solid) const;

    // Why a pick can't be found: "Extrude2 is switched off", "it was made by a feature that is deleted"...
    std::string reason(const EdgeRef& pick) const;

private:
    friend class Surface;
    Surface&     surface(int body, const manifold::Manifold& solid) const;  // kept until the body changes
    bool         splitter(const Piece& p) const;  // is it from a Split face?
    const Piece* piece(int body, uint32_t mark, const manifold::mat3x4& pose) const;
    const Piece* pieceOf(int body, const FaceName& name) const;  // the piece that a face with this name is on
    std::string  role(const Piece& p, manifold::vec3 at, manifold::vec3 normal) const;
    std::string  sideRole(const Feature& sketch, int shapeId, Vector2 p, Vector2 n, float within = 1e30f) const;  // within: "" when no line is that near

    const Document&                   m_doc;
    std::map<int, std::vector<Piece>> m_bodies;
    mutable std::map<int, std::unique_ptr<Surface>> m_surfaces;
    std::map<uint32_t, First>         m_first;  // where each original was first used
    mutable std::map<int, std::shared_ptr<const struct Outline>> m_outlines;  // by sketch
    mutable std::mutex m_outlinesLock;
};

// Every side of every triangle: its two corners, the lowest first, and 3 * triangle + side. In order of those corners, so
// that the triangles that share an edge are next to each other.
struct EdgeUse { uint32_t low, high, side; };
std::vector<EdgeUse> edgeUses(const std::vector<uint32_t>& triVerts, size_t corners);
// The triangle across each side (-1 = none)
std::vector<std::array<int, 3>> besides(const std::vector<EdgeUse>& uses, size_t triangles);

// Which triangle speaks for each one when it comes to which way the part faces there. A sliver's own normal is mostly rounding
// noise: it lies in the plane of a real triangle beside it (maybe with other slivers in between), and that one speaks for it.
// Otherwise an edge that a sliver runs along would have a gap there. -1 = nobody. `corner(t, k)` is a corner of a triangle.
std::vector<int> speakers(const std::vector<std::array<int, 3>>& beside, const std::vector<Vector3>& normals, const std::vector<float>& areas,
                          const std::function<Vector3(int, int)>& corner);

// A name that points out one flat face (or one line of the sketch), not just "somewhere on this feature".
bool precise(const FaceName& n);

// The transform that `op` does to a solid (for operations made of several turns and shifts).
template <class Op>
manifold::mat3x4 transformOf(Op op);
manifold::mat3x4 poseOf(const manifold::Manifold& m);
manifold::mat3x4 inverse(const manifold::mat3x4& m);
manifold::mat3x4 compose(const manifold::mat3x4& a, const manifold::mat3x4& b);  // first b, then a

template <class Op>
manifold::mat3x4 transformOf(Op op) {
    manifold::Manifold probe = manifold::Manifold::Tetrahedron();
    return compose(poseOf(op(probe)), inverse(poseOf(probe)));
}

}  // namespace refs
