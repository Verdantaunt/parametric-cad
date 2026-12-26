#pragma once
// Working on single lines of a shape that has several: a rectangle, a polygon or a chain of lines is one shape in the
// file, but on the screen every side can be picked, deleted, made a helper line, rounded or mirrored on its own.
// Also: copies that stay tied to what they were copied from. No screen and no mouse in here, so --check can test it.

#include "Document.h"

#include <set>
#include <string>
#include <vector>

// Several lines or arcs that can go one by one (not a circle, a slot, a spline, a single line).
bool manyLines(const Shape& s);
// Can side `line` of the shape be picked as a line of its own? How many there are: segmentCount for a chain, 4 for a rectangle...
int  lineCount(const Shape& s);

// A rectangle or polygon becomes a chain of lines that keeps its constraints: the sides of a rectangle stay flat and
// upright, what held its middle still does, and rounded corners become arcs. False when there was nothing to do.
bool loosen(Feature& sk, int id);

// Takes the lines out of the shape. keep: each becomes a shape of its own (ends joined to what is left), and their ids are
// returned. Otherwise they are gone. The first piece that is left keeps the id, so what uses the shape still finds it.
std::vector<int> takeOut(Feature& sk, int id, const std::set<int>& lines, bool keep);

// A new point on line `line` at p (put right on it). "" or why it can't.
std::string breakLine(Feature& sk, int id, int line, Vector2 p);

// Before corner `vertex` is rounded: a length on one of its two lines becomes the distance between the lines on either
// side of it where those run square to it, so that a 50 mm wide plate is still 50 mm wide. away: see pictureOf.
void keepWidths(Feature& sk, int id, int vertex, float away);

// What to copy: a shape, or some of its lines (none = all of it).
struct CopyOf {
    int           shape = -1;
    std::set<int> lines;
};
// Mirrored copies that follow the originals: move one, and the other moves too. axis: a line of the sketch, or an axis.
// The ids of the copies. error: why nothing was made.
std::vector<int> mirrorTied(Feature& sk, const std::vector<CopyOf>& what, const SketchRef& axis, std::string& error);
// The copy gets the sizes of the original (circles, slots, rectangles, polygons): change one and all follow.
void tieSizes(Feature& sk, int original, int copy);
// The shapes to copy as they are: a shape with only some lines picked gives those, as open chains.
std::vector<Shape> copiesOf(const Feature& sk, const std::vector<CopyOf>& what);
// The shapes as copies with ids of their own, together with the constraints between them (`rules`, with the old ids) that
// still hold for the copies. grown: how much bigger they got, for their dimensions. The new ids.
std::vector<int> addCopies(Feature& sk, const std::vector<Shape>& shapes, std::vector<SketchRule> rules, float grown = 1);
// The shapes were moved, turned or scaled: they take the place of the ones with their ids. Constraints that no longer hold
// go (the number of them is returned), and dimensions between moved things follow `grown`.
int replaceMoved(Feature& sk, const std::vector<Shape>& moved, float grown = 1);
