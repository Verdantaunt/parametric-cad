#pragma once
// Edges of the part in a sketch. A sketch shape can be tied to edges of the part (Shape::link): it lies where they are, and
// moves when they do, so what is drawn onto it follows when an earlier size changes. Fusion calls that projected geometry.
// No screen in here, so --check can test it.

#include "Document.h"
#include "Modeler.h"

#include <vector>

struct PartEdge {
    EdgeRef ref;             // a straight edge from end to end, or one piece of a curved one
    bool    round = false;   // a whole circle
    bool    arc = false;     // a part of one, like a rounded corner
    Vector3 centre{0, 0, 0}; // round, arc
    float   radius = 0;
    Vector3 from{0, 0, 0}, to{0, 0, 0};  // arc: its ends, anticlockwise seen along -n
    Vector3 n{0, 1, 0};      // arc: the normal it was measured with
    float   turn = 0;        // arc: how far it goes, in radians
    bool    section = false; // where the plane cuts through the part
    int     pieces = 0;      // arc: the number of equal flat pieces the part has there, 0 when they aren't equal
};

// The arc that `picked` is one of the pieces of, going anticlockwise round n. False when it is straight or goes all the way round.
bool arcOf(const std::vector<std::pair<Vector3, Vector3>>& pieces, std::pair<Vector3, Vector3> picked, Vector3 n, PartEdge& out);

// The circle that `picked` is one of the pieces of, whole or partly there.
bool circleIn(const std::vector<std::pair<Vector3, Vector3>>& pieces, std::pair<Vector3, Vector3> picked, Vector3 n, Vector3& centre, float& radius);

// The straight edges, circles and arcs that lie in this plane. skip: bodies to leave out (hidden ones).
std::vector<PartEdge> edgesIn(const BuildResult& r, const SketchPlane& plane, const std::set<int>& skip = {});

// Where the plane cuts through the part, the same way. half: the part with everything above the plane taken off (halfModel).
std::vector<PartEdge> sectionEdges(const BuildResult& half, const SketchPlane& plane);
// Adds the ones that aren't edges of the part already.
void addSection(std::vector<PartEdge>& edges, const std::vector<PartEdge>& section);

// A helper line, circle or arc in the sketch tied to that edge (no id yet). False when it would be a dot or an oval there.
bool tiedShape(const PartEdge& e, const SketchPlane& plane, Shape& out);

// The outline of a face (corners in order) as a shape tied to the edges it is made of. False when it has curves that are
// not round, or edges that `edges` doesn't have.
bool tiedOutline(const std::vector<Vector3>& loop, const std::vector<PartEdge>& edges, const SketchPlane& plane, Shape& out);

// Takes away the helper lines that were made while snapping and that nothing holds on to (Shape::borrowed).
void dropUnusedEdges(Feature& sketch);
