#pragma once
// DXF (the 2D drawing format laser cutters, CNC software and most CAD programs read and write).

#include "Document.h"

#include <string>
#include <vector>

// Reads lines, arcs, circles, polylines (with arcs), splines and ellipses from the ENTITIES section,
// in millimetres (inch, cm and m drawings are converted). Loose lines and arcs whose ends meet are
// joined into one shape, closed when they come back to the start. Shape ids are left at 0.
bool readDxf(const std::string& text, std::vector<Shape>& shapes, std::string& error);

// Writes the sketch's shapes (construction lines left out) as a DXF in millimetres: circles as
// circles, lines and arcs as polylines with arcs, everything else as fine polylines.
std::string writeDxf(const Feature& sketch);
