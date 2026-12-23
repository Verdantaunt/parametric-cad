#pragma once
// Edges of the part in a sketch. A sketch shape can be tied to edges of the part (Shape::link): it lies where they are, and
// moves when they do, so what is drawn onto it follows when an earlier size changes. Fusion calls that projected geometry.
// No screen in here, so --check can test it.

#include "Document.h"
#include "Modeler.h"

#include <vector>

struct PartEdge {
    EdgeRef ref;             // a straight edge from end to end, or one piece of a whole circle
    bool    round = false;
    Vector3 centre{0, 0, 0}; // round
    float   radius = 0;
};

// The straight edges and whole circles that lie in this plane. skip: bodies to leave out (hidden ones).
std::vector<PartEdge> edgesIn(const BuildResult& r, const SketchPlane& plane, const std::set<int>& skip = {});

// A helper line or circle in the sketch tied to that edge (no id yet). False when it would be a dot or an oval there.
bool tiedShape(const PartEdge& e, const SketchPlane& plane, Shape& out);

// The outline of a face (corners in order) as a shape tied to the edges it is made of. False when it has curves that are
// not whole circles, or edges that `edges` doesn't have.
bool tiedOutline(const std::vector<Vector3>& loop, const std::vector<PartEdge>& edges, const SketchPlane& plane, Shape& out);

// Takes away the helper lines that were made while snapping and that nothing holds on to (Shape::borrowed).
void dropUnusedEdges(Feature& sketch);
