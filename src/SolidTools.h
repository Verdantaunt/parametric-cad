#pragma once
// The shapes behind Emboss, Web, Split face, Split body along a drawing, Bounding solid and the rails of a Loft.
// What they need from the timeline (which faces, which sketch) is sorted out in Modeler.cpp.

#include "Document.h"
#include "FaceEdit.h"

#include <manifold/cross_section.h>
#include <manifold/manifold.h>

#include <string>
#include <vector>

namespace solids {

// What is drawn (`area`, in sketch coordinates) raised out of the faces or sunk into them by `depth` mm. On a round face
// (a cylinder that the sketch lies along) it is wound round it like a label, on others it goes straight on.
// It goes on the side that `facing` looks out of. sink: the solid is to be cut away.
manifold::Manifold emboss(const faces::Mesh& m, const std::vector<char>& picked, const manifold::CrossSection& area, const SketchPlane& plane,
                          Vector3 facing, double depth, bool sink, bool straight, std::string& error);

// Walls that stand on a drawing and go down until they meet the part. `lines`: each line as a wall as it is drawn, and
// one that carries on past its ends; that one is used where it runs into the part.
struct WebLine { manifold::CrossSection drawn, longer; };
manifold::Manifold web(const manifold::Manifold& part, const std::vector<WebLine>& lines, const SketchPlane& plane, bool flip, std::string& error);

// The side of an open line that is on its left, or the inside of a closed area. The line goes on straight at its ends.
manifold::CrossSection sideOf(const Polygon2& line, double reach);

// Cuts faces in two along a drawing, without changing the shape. What lies inside `area` gets the mark `mark`.
// plane: seen along its normal. Nothing but error text when the drawing doesn't cross any of the faces.
manifold::Manifold splitFaces(const manifold::Manifold& part, const faces::Mesh& m, const std::vector<char>& picked,
                              const manifold::CrossSection& area, const SketchPlane& plane, uint32_t mark, std::string& error);

// The smallest box (or cylinder along world axis `axis`) round these, `gap` bigger on every side.
manifold::Manifold bounding(const std::vector<const manifold::Manifold*>& of, bool cylinder, int axis, double gap, std::string& error);

// What these close in between them: hollows, and what is left open up to the lids. A lid is a plane (its normal, and how far
// along that it is): it closes what it lies across.
struct Lid { manifold::vec3 n; double d; };
manifold::Manifold inside(const std::vector<const manifold::Manifold*>& of, const std::vector<Lid>& lids, std::string& error);

}  // namespace solids
