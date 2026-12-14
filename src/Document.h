#pragma once
// The document: an ordered list of features (the "timeline").
// Sketches hold 2D shapes; Extrude/Revolve turn a sketch shape into solid material.
// Rebuilding the features in order gives the part. Change any number and rebuild again.

#include "Geometry.h"
#include "raylib.h"
#include <string>
#include <vector>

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

enum class ShapeType { Polyline, Rect, Circle };

struct Shape {
    int       id = 0;
    ShapeType type = ShapeType::Polyline;
    // Polyline
    std::vector<Vector2> pts;
    bool                 closed = false;
    // Rect: corner + size. Circle: centre in pos.
    Vector2 pos{};
    float   w = 0, h = 0;
    float   diameter = 0;
    // Rounded corners (rect and closed polyline)
    float radius = 0;
};

bool                 shapeClosed(const Shape& s);
Polygon2             shapeOutline(const Shape& s);  // closed outline (fillets applied) or open polyline
std::vector<Vector2> shapeKeyPoints(const Shape& s);
const char*          shapeTypeName(ShapeType t);

enum class FeatureType { Sketch, Extrude, Revolve };

struct Feature {
    int         id = 0;
    FeatureType type = FeatureType::Sketch;
    std::string name;
    bool        hidden = false;
    // Sketch
    SketchPlane        plane;
    std::string        planeName;
    std::vector<Shape> shapes;
    int                nextShapeId = 1;
    int                attachFeature = -1;  // sketch sits on an end face of this extrude...
    int                attachCap = 1;       // ...0 = the low end, 1 = the high end (moves with it)
    // Extrude / Revolve
    int   sketchId = -1;
    int   shapeId  = -1;
    float distance = 10.0f;   // extrude
    bool  cut      = false;   // remove material instead of adding
    bool  symmetric = false;  // extrude both ways
    int   axis     = 1;       // revolve: 0 = sketch X axis, 1 = sketch Y axis
    float angle    = 360.0f;  // revolve
};

struct Document {
    std::vector<Feature> features;
    int                  nextId = 1;

    int            indexOf(int id) const;
    Feature*       find(int id);
    const Feature* find(int id) const;
    std::string    newName(FeatureType t) const;
};

// Move sketches that sit on an extrude's end face to where that face is now.
void updateAttachedPlanes(Document& doc);
// If (point, normal) is an end face of an extrude, return that extrude's id (and which end).
int findCapFace(const Document& doc, Vector3 point, Vector3 normal, int& cap);

// The region a shape encloses in its sketch: the shape minus closed shapes directly inside it.
bool regionFor(const Feature& sketch, int shapeId, Polygon2& outer, std::vector<Polygon2>& holes);

std::string saveDocument(const Document& doc);
bool        loadDocument(const std::string& text, Document& doc, std::string& error);
