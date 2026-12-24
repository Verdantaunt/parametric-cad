#pragma once
// The edges of a part as lines with a width in pixels, drawn by the graphics card. A detailed part has a hundred thousand
// of them: working out where each one goes for every picture took longer than drawing the part itself.
// They look the same as what LinePen (AppDraw.cpp) draws.

#include "raylib.h"

#include <cstddef>
#include <utility>
#include <vector>

class OrbitCamera;

// `count` edges from `first` on, ready to be drawn. Free it with UnloadMesh.
Mesh uploadEdges(const std::pair<Vector3, Vector3>* first, size_t count);

class EdgeLines {
public:
    void load();    // needs the window
    void unload();
    // How the lines are drawn from here on: `px` wide, a `part` of the way nearer to the eye (OrbitCamera::nearer), and with
    // `cut` nothing on the + side of that plane.
    void look(const OrbitCamera& from, float px, float part, const Vector4* cut) const;
    void draw(const Mesh& edges, const Matrix& where, Color c) const;
private:
    Material m_material{};
    int      m_eye = -1, m_look = -1, m_ortho = -1, m_half = -1, m_nearer = -1, m_clipOn = -1, m_clipPlane = -1;
};
