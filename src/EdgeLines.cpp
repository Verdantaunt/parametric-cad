#include "EdgeLines.h"

#include "OrbitCamera.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

// Each edge is two triangles. All six corners know both ends of the edge, and which of the four corners they are.
static const char* kEdgeVS = R"(
#version 330
in vec3 vertexPosition;   // one end
in vec3 vertexNormal;     // the other end
in vec2 vertexTexCoord;   // x: which end this corner is at (0, 1), y: which side of the line (-1, 1)
uniform mat4 matModel;
uniform mat4 matView;
uniform mat4 matProjection;
uniform vec3 eye;
uniform vec3 look;
uniform int   ortho;
uniform float halfWidth;  // at a distance of 1 (ortho: everywhere)
uniform float nearer;     // how far towards the eye (ortho: mm)
out vec3 fragPos;
vec3 nudge(vec3 p) {
    vec3 to = eye - p;
    return p + to * (ortho == 1 ? nearer / max(length(to), 1e-6) : nearer);
}
float half_(vec3 p) { return ortho == 1 ? halfWidth : halfWidth * max(0.01, dot(p - eye, look)); }
void main() {
    vec3 a = vec3(matModel * vec4(vertexPosition, 1.0)), b = vec3(matModel * vec4(vertexNormal, 1.0));
    bool first = vertexTexCoord.x < 0.5;
    fragPos = first ? a : b;
    a = nudge(a);
    b = nudge(b);
    vec3 along = b - a;
    float len = length(along);
    vec3 back = ortho == 1 ? -look : eye - (a + b) * 0.5;
    vec3 side = cross(back, along / max(len, 1e-12));
    float sl = length(side);
    if (len < 1e-7 || sl < 1e-7) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }  // seen exactly from its end
    vec3 p = first ? a : b;
    float w = half_(p);
    p += along / len * w * (first ? -0.7 : 0.7);  // a little longer, so it overlaps the next piece
    p += side / sl * w * vertexTexCoord.y;
    gl_Position = matProjection * matView * vec4(p, 1.0);
}
)";

static const char* kEdgeFS = R"(
#version 330
in vec3 fragPos;
uniform vec4 colDiffuse;
uniform vec4 clipPlane;
uniform int  clipOn;
out vec4 finalColor;
void main() {
    if (clipOn == 1 && dot(fragPos, clipPlane.xyz) > clipPlane.w + 1e-4) discard;
    finalColor = colDiffuse;
}
)";

Mesh uploadEdges(const std::pair<Vector3, Vector3>* first, size_t count) {
    Mesh mesh{};
    if (!count) return mesh;
    mesh.triangleCount = (int)count * 2;
    mesh.vertexCount   = (int)count * 6;
    std::vector<Vector3> a, b;
    std::vector<Vector2> corner;
    a.reserve(count * 6);
    b.reserve(count * 6);
    corner.reserve(count * 6);
    const Vector2 four[4] = {{0, -1}, {1, -1}, {1, 1}, {0, 1}};
    for (size_t k = 0; k < count; k++)
        for (int c : {0, 1, 2, 0, 2, 3}) {
            a.push_back(first[k].first);
            b.push_back(first[k].second);
            corner.push_back(four[c]);
        }
    mesh.vertices  = &a[0].x;
    mesh.normals   = &b[0].x;
    mesh.texcoords = &corner[0].x;
    UploadMesh(&mesh, false);
    mesh.vertices = mesh.normals = mesh.texcoords = nullptr;  // the graphics card has them now
    return mesh;
}

void EdgeLines::load() {
    m_material = LoadMaterialDefault();
    Shader s = LoadShaderFromMemory(kEdgeVS, kEdgeFS);
    m_material.shader = s;
    m_eye       = GetShaderLocation(s, "eye");
    m_look      = GetShaderLocation(s, "look");
    m_ortho     = GetShaderLocation(s, "ortho");
    m_half      = GetShaderLocation(s, "halfWidth");
    m_nearer    = GetShaderLocation(s, "nearer");
    m_clipOn    = GetShaderLocation(s, "clipOn");
    m_clipPlane = GetShaderLocation(s, "clipPlane");
}

void EdgeLines::unload() { UnloadMaterial(m_material); }

void EdgeLines::look(const OrbitCamera& from, float px, float part, const Vector4* cut) const {
    const Camera& c = from.camera();
    const Vector3 look = Vector3Normalize(Vector3Subtract(c.target, c.position));
    const int ortho = c.projection == CAMERA_ORTHOGRAPHIC, on = cut ? 1 : 0;
    const float h = (float)std::max(1, GetScreenHeight());
    const float half = px / 2 * (ortho ? c.fovy / h : 2 * std::tan(c.fovy * DEG2RAD / 2) / h);
    const float nearer = from.ortho() ? part * from.distance() : part;
    const Shader& s = m_material.shader;
    SetShaderValue(s, m_eye, &c.position, SHADER_UNIFORM_VEC3);
    SetShaderValue(s, m_look, &look, SHADER_UNIFORM_VEC3);
    SetShaderValue(s, m_ortho, &ortho, SHADER_UNIFORM_INT);
    SetShaderValue(s, m_half, &half, SHADER_UNIFORM_FLOAT);
    SetShaderValue(s, m_nearer, &nearer, SHADER_UNIFORM_FLOAT);
    SetShaderValue(s, m_clipOn, &on, SHADER_UNIFORM_INT);
    if (cut) SetShaderValue(s, m_clipPlane, cut, SHADER_UNIFORM_VEC4);
}

void EdgeLines::draw(const Mesh& edges, const Matrix& where, Color c) const {
    if (!edges.vaoId) return;
    m_material.maps[MATERIAL_MAP_DIFFUSE].color = c;
    DrawMesh(edges, m_material, where);
}
