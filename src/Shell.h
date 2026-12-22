#pragma once
// The hollow inside a part for the Shell tool: the part shrunk by the wall thickness on every side,
// pushed out through the faces that are left open.

#include "Document.h"

#include <manifold/manifold.h>
#include <vector>

// The part without everything closer than `wall` to its surface. `segs` = how round the inner corners get.
manifold::Manifold shrinkPart(const manifold::Manifold& part, double wall, int segs);

// `inner`, swept a long way (`reach`) in direction n.
manifold::Manifold sweepOut(const manifold::Manifold& inner, manifold::vec3 n, double reach, double thick);
