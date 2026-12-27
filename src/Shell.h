#pragma once
// The hollow inside a part for the Shell tool: the part shrunk by the wall thickness on every side,
// running out through the faces that are left open.

#include "Document.h"

#include "TimeLimit.h"

#include <manifold/manifold.h>
#include <utility>
#include <vector>

// The part without everything closer than `wall` to its surface. `segs` = how round the inner corners get.
// (Empty when `limit` runs out.)
manifold::Manifold shrinkPart(const manifold::Manifold& part, double wall, int segs, const TimeLimit& limit);

// The part with everything within `room` of it.
manifold::Manifold growPart(const manifold::Manifold& part, double room, int segs, const TimeLimit& limit);

// Leaving faces of a part open: with the lids put on them, the part goes on past those faces the way its sides were going, so what is
// left after shrinkPart runs out through them.
struct OpenFaces {
    manifold::Manifold lids;
    manifold::Manifold zone;            // the lids and what lies less than a wall under them
    bool               beside = false;  // something stands on the edge of an open face: its own walls must stay, so only the zone may be opened
};
OpenFaces openFaces(const manifold::Manifold& part, const std::vector<std::pair<manifold::vec3, manifold::vec3>>& faces, double wall);  // faces: a point and the way it looks
