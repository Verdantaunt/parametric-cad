// RENDER workspace: the part as a nice picture. The panel with its settings is in AppRenderPanel.cpp.
//
// There are two ways a picture is made:
//   - While the view moves: on the graphics card, quick and roughly right. A shadow map from the key light, a dark patch where
//     the part stands, blurred surroundings for reflections.
//   - When it stands still, and for pictures that are saved: the ray tracer (RenderTrace.cpp), in the background. It takes over
//     in the view as soon as it has something to show, and gets smoother from there.
// Both use the same materials (Render.cpp), patterns (RenderPatterns.h) and surroundings (rnd::Around).

#include "RenderView.h"

#include "AppFiles.h"
#include "Desktop.h"
#include "FileDialog.h"
#include "Library.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>

using namespace ui;

namespace {

constexpr int kViewShadowSize = 2048, kGroundSize = 512;
constexpr int kDecalSlot = 8, kEnvSlot = 12, kBlurSlot = 13, kShadowSlot = 14, kGroundSlot = 15;  // texture units, clear of raylib's material maps
constexpr int kBlurs = 7, kBlurW = 128;

const char* kRenderVS = R"(
#version 330
in vec3 vertexPosition;
in vec3 vertexNormal;
uniform mat4 mvp;
uniform mat4 matModel;
out vec3 fragPos;
out vec3 fragNormal;
out vec3 objPos;
out vec3 objNormal;
void main() {
    fragPos = vec3(matModel * vec4(vertexPosition, 1.0));
    fragNormal = mat3(matModel) * vertexNormal;   // turns, moves and the floor mirror: no scaling
    objPos = vertexPosition;
    objNormal = vertexNormal;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

// (in two pieces with the patterns of RenderPatterns.h between them)
const char* kRenderFS1 = R"(#version 330
in vec3 fragPos;
in vec3 fragNormal;
in vec3 objPos;
in vec3 objNormal;
out vec4 finalColor;

uniform mat4  matModel;
uniform int   kind;        // 0 part, 1 floor, 2 backdrop, 3 glass, 4 part mirrored in the floor
uniform vec3  viewPos;
uniform vec3  viewDir;     // no perspective: the way the eye looks; else 0
uniform vec3  baseCol, secondCol;     // linear colours
uniform float metal, rough, coat, patScale, patBump, glow;
uniform int   pattern;

uniform sampler2D envSharp, envBlur;  // the surroundings without the key light: sharp, and blurred for duller surfaces
uniform float envTurn, envLevels;
uniform vec3  keyDir, keyCol;         // towards the key light; what it gives a surface facing it, divided by pi
uniform float keySize;
uniform vec3  zenithCol, horizonCol, groundCol, backCol;
uniform int   back, seen, floorOn;
uniform float exposure, contrast, warmth, saturation;
uniform float floorY, sceneR;
uniform float reflectAmt, mirrorFade;

uniform sampler2D shadowMap;
uniform mat4  lightVP;
uniform float shadowTexel, pcfRadius, shadowBias;
uniform sampler2D groundMap;
uniform mat4  groundVP;
uniform vec3  groundInfo;  // near, far, camera height under the floor
uniform float groundSpan;  // width of the ground map in mm
uniform float seed;

uniform int   decalCount;
uniform vec4  decalAt[4];     // middle, depth
uniform vec4  decalRight[4];  // way to the right / width, opacity
uniform vec4  decalUp[4];     // way up / height
uniform vec3  decalOut[4];
uniform sampler2D decal0, decal1, decal2, decal3;

const float PI = 3.14159265;
const vec2 disk[16] = vec2[](
    vec2(-0.942, -0.399), vec2(0.946, -0.769), vec2(-0.094, -0.929), vec2(0.345, 0.294),
    vec2(-0.916, 0.458), vec2(-0.815, -0.879), vec2(-0.383, 0.277), vec2(0.975, 0.756),
    vec2(0.443, -0.975), vec2(0.537, -0.474), vec2(-0.265, -0.419), vec2(0.792, 0.191),
    vec2(-0.242, 0.997), vec2(-0.814, 0.914), vec2(0.200, 0.786), vec2(0.144, 0.141));
)";
const char* kRenderFS2 = R"(
vec2 envUV(vec3 d) { return vec2((atan(d.x, d.z) - envTurn) / (2.0 * PI) + 0.5, acos(clamp(d.y, -1.0, 1.0)) / PI); }
vec3 envLevel(vec2 uv, float l) {
    return textureLod(envBlur, vec2(uv.x, (l * 64.0 + clamp(uv.y * 64.0, 0.5, 63.5)) / (64.0 * envLevels)), 0.0).rgb;
}
vec3 envAt(vec3 d, float r) {
    vec2 uv = envUV(d);
    float l = clamp(r, 0.0, 1.0) * (envLevels - 2.0), a = min(floor(l), envLevels - 3.0);
    vec3 A = a < 0.5 ? textureLod(envSharp, uv, 0.0).rgb : envLevel(uv, a);
    return mix(A, envLevel(uv, a + 1.0), l - a);
}
vec3 groundAt(vec3 d) { return back == 2 ? backCol : mix(horizonCol, groundCol, smoothstep(0.0, 0.3, -d.y)); }

float shadowAt(vec3 p, vec3 n) {
    vec3 q = p + n * shadowBias;    // a little off the surface: no shadow speckles
    vec4 ls = lightVP * vec4(q, 1.0);
    vec3 s = ls.xyz / ls.w * 0.5 + 0.5;
    if (s.x <= 0.0 || s.x >= 1.0 || s.y <= 0.0 || s.y >= 1.0 || s.z >= 1.0) return 1.0;
    float a = patHash(vec3(gl_FragCoord.xy, seed)) * 6.2831853;
    mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));
    float lit = 0.0;
    for (int i = 0; i < 16; i++) {
        float d = texture(shadowMap, s.xy + rot * disk[i] * pcfRadius * shadowTexel).r;
        lit += s.z - 0.0005 > d ? 0.0 : 1.0;
    }
    return lit / 16.0;
}

// Dark patch on the floor where the part stands close to it
float groundShade(vec3 p) {
    vec4 gs = groundVP * vec4(p, 1.0);
    vec2 uv = gs.xy / gs.w * 0.5 + 0.5;
    float R = sceneR * 0.22;
    float a = patHash(vec3(gl_FragCoord.xy, seed + 3.0)) * 6.2831853;
    mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));
    float occ = 0.0, wsum = 0.0;
    for (int i = 0; i < 16; i++) {
        vec2 o = rot * disk[i];
        float w = 1.0 - 0.5 * length(o);
        float d = texture(groundMap, uv + o * R / groundSpan).r;
        float h = groundInfo.x + d * (groundInfo.y - groundInfo.x) - groundInfo.z;   // height above the floor
        occ += w * (1.0 - smoothstep(0.0, R, h));
        wsum += w;
    }
    return 1.0 - 0.8 * occ / wsum;
}

vec2 envBRDF(float r, float nv) {   // Karis' fit of the split-sum lookup table
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 rr = r * c0 + c1;
    float a004 = min(rr.x * rr.x, exp2(-9.28 * nv)) * rr.x + rr.y;
    return vec2(-1.04, 1.04) * a004 + rr.zw;
}
// how bright the key light shows in a surface
float keyShine(vec3 n, vec3 v, vec3 R, float r) {
    float a = max(r * r, 0.0016), wide = clamp(a + keySize * 0.5, 0.0, 1.0);
    // the point of the round light nearest to the reflection
    vec3 off = R - keyDir * dot(R, keyDir);
    float s = sin(keySize), l = length(off);
    vec3 L = normalize(dot(R, keyDir) > 0.0 ? keyDir * cos(keySize) + off * min(1.0, s / max(l, 1e-5)) : keyDir);
    if (l < s && dot(R, keyDir) > 0.0) L = R;
    float nl = dot(n, L);
    if (nl <= 0.0) return 0.0;
    vec3 h = normalize(L + v);
    float nh = max(dot(n, h), 0.0), q = nh * nh * (a * a - 1.0) + 1.0;
    float spread = a / wide;
    return min(a * a / (q * q) * spread * spread / 4.0 * nl / max(nl * max(dot(n, v), 0.05), 0.05), 4000.0);
}

vec3 tonemap(vec3 c) {
    c *= exposure;
    c *= vec3(1.0 + 0.35 * warmth, 1.0 + 0.04 * warmth, 1.0 - 0.35 * warmth);
    if (contrast != 0.0) c = 0.18 * pow(max(c, 0.0) / 0.18, vec3(1.0 + 0.6 * contrast));
    c = max(mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, saturation), 0.0);
    c = (c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14);
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2));
}
vec3 checker() { vec2 q = floor(gl_FragCoord.xy / 14.0); return vec3(mod(q.x + q.y, 2.0) < 0.5 ? 0.62 : 0.72); }

vec3 shadePart(vec3 p, vec3 n, vec3 v, float sh) {
    float px = length(fwidth(objPos)) * 0.7;
    bool up = pattern == 3;
    vec3 q = up ? vec3(p.x, p.y - floorY, p.z) : objPos, qn = up ? n : normalize(objNormal);
    PatLook o = patLook(pattern, q, qn, baseCol, secondCol, rough, metal, patScale);
    vec3 bn = patNormal(pattern, q, qn, patScale, patBump, px);
    vec3 bumpy = pattern == 0 ? n : up ? bn : normalize(mat3(matModel) * bn);
    if (dot(bumpy, v) < 0.02) bumpy = normalize(bumpy + v * (0.02 - dot(bumpy, v)));
    vec3 albedo = o.base;
    float r = clamp(o.rough, 0.0, 1.0), m = o.metal, shine = glow;
    for (int i = 0; i < decalCount; i++) {
        vec3 off = objPos - decalAt[i].xyz;
        if (abs(dot(off, decalOut[i])) > decalAt[i].w || dot(objNormal, decalOut[i]) < 0.17) continue;
        vec2 uv = vec2(dot(off, decalRight[i].xyz) + 0.5, 0.5 - dot(off, decalUp[i].xyz));
        if (uv.x < 0.0 || uv.x >= 1.0 || uv.y < 0.0 || uv.y >= 1.0) continue;
        vec4 c = i == 0 ? textureLod(decal0, uv, 0.0) : i == 1 ? textureLod(decal1, uv, 0.0) : i == 2 ? textureLod(decal2, uv, 0.0) : textureLod(decal3, uv, 0.0);
        float k = c.a * decalRight[i].w;
        albedo = mix(albedo, pow(c.rgb, vec3(2.2)), k);
        m *= 1.0 - k;
        shine *= 1.0 - k;
        r = mix(r, 0.35, k * 0.7);
        bumpy = normalize(mix(bumpy, n, k * 0.7));
    }
    if (shine > 0.0) return albedo * shine / exposure;
    n = bumpy;
    vec3 smoothN = normalize(fragNormal);
    if (dot(smoothN, v) < 0.0) smoothN = -smoothN;
    vec3 R = reflect(-v, n);
    float nv = max(dot(n, v), 1e-3), nl = max(dot(n, keyDir), 0.0);
    vec3 F0 = mix(vec3(0.04), albedo, m);
    vec2 ab = envBRDF(r, nv);
    vec3 spec = F0 * ab.x + ab.y;
    // reflections that point into the floor see the floor
    vec3 around = envAt(R, r);
    if (floorOn == 1) around = mix(around, groundAt(vec3(0.0, -0.5, 0.0)) * 0.75, smoothstep(0.0, 0.25 + r, -R.y));
    vec3 diffuse = envLevel(envUV(n), envLevels - 1.0) + keyCol * nl * sh;
    vec3 c = diffuse * albedo * (1.0 - m) * (1.0 - spec.g * 0.5) + around * spec + F0 * keyCol * keyShine(n, v, R, r) * sh;
    if (coat > 0.0) {           // clear coat: a sharp reflection on top
        float Fc = coat * (0.04 + 0.96 * pow(1.0 - max(dot(smoothN, v), 0.0), 5.0));
        vec3 Rc = reflect(-v, smoothN);
        c = c * (1.0 - Fc) + (envAt(Rc, 0.03) + keyCol * keyShine(smoothN, v, Rc, 0.03) * sh) * Fc;
    }
    return c;
}

void main() {
    vec3 v = dot(viewDir, viewDir) > 0.5 ? -viewDir : normalize(viewPos - fragPos);
    if (kind == 2) {            // backdrop, all round the eye
        vec3 d = -v;
        if (back == 3) { finalColor = vec4(checker(), 1.0); return; }
        vec3 c;
        if (back == 2) c = backCol;
        else if (d.y < 0.0 && (floorOn == 1 || back == 1 || seen == 0)) c = groundAt(d);
        else if (back == 0 && seen == 1) c = textureLod(envSharp, envUV(d), 0.0).rgb + keyCol / max(keySize * keySize, 1e-4) * (1.0 - smoothstep(keySize * 0.85, keySize * 1.1 + 0.004, acos(clamp(dot(d, keyDir), -1.0, 1.0))));
        else c = mix(horizonCol, zenithCol, (back == 1 ? 0.5 : 1.0) * smoothstep(0.0, back == 1 ? 1.0 : 0.9, max(d.y, 0.0)));
        finalColor = vec4(tonemap(c), 1.0);
        return;
    }
    vec3 n = normalize(fragNormal);
    if (kind == 1) {            // floor: the colour under the horizon, darker in shadow and where the part stands
        vec3 d = -v;
        float sh = shadowAt(fragPos, vec3(0.0, 1.0, 0.0));
        float amb = dot(envLevel(vec2(0.5, 0.0), envLevels - 1.0), vec3(0.3, 0.5, 0.2));
        float kd = dot(keyCol, vec3(0.3, 0.5, 0.2)) * max(keyDir.y, 0.0);
        float shade = (amb + kd * sh) / max(amb + kd, 1e-4) * groundShade(fragPos);
        float fres = 0.3 + 0.7 * pow(1.0 - max(v.y, 0.0), 4.0);
        finalColor = vec4(back == 3 ? checker() * shade : tonemap(groundAt(d) * shade), 1.0 - reflectAmt * fres);
        return;
    }
    if (kind == 3) {            // glass: reflections on top of what is behind it
        if (!gl_FrontFacing) n = -n;
        float nv = max(dot(n, v), 1e-3);
        float F = 0.04 + 0.96 * pow(1.0 - nv, 5.0);
        vec3 R = reflect(-v, n);
        vec3 refl = envAt(R, rough) + keyCol * keyShine(n, v, R, rough) * shadowAt(fragPos, n);
        float dark = 1.0 - sqrt(dot(baseCol, vec3(0.3333)));
        float a = clamp(F + 0.06 + dark * 0.6 + rough * 0.5, 0.0, 1.0);
        vec3 body = baseCol * envLevel(envUV(-v), envLevels - 1.0) * (dark * 0.6 + rough * 0.5);
        finalColor = vec4(tonemap(refl * F + body), a);
        return;
    }
    if (!gl_FrontFacing) n = -n;
    float sh = kind == 4 ? 1.0 : shadowAt(fragPos, n);
    vec3 c = shadePart(fragPos, n, v, sh);
    float a = kind == 4 ? exp(-max(floorY - fragPos.y, 0.0) / mirrorFade) : 1.0;
    finalColor = vec4(tonemap(c), a);
}
)";

const char* kDepthVS = R"(
#version 330
in vec3 vertexPosition;
uniform mat4 mvp;
void main() { gl_Position = mvp * vec4(vertexPosition, 1.0); }
)";
const char* kDepthFS = R"(
#version 330
out vec4 finalColor;
void main() { finalColor = vec4(1.0); }
)";
// Averaged passes -> picture: the sum divided by the number of passes
const char* kResolveFS = R"(
#version 330
in vec2 fragTexCoord;
uniform sampler2D texture0;
uniform float invCount;
out vec4 finalColor;
void main() { finalColor = vec4(texture(texture0, fragTexCoord).rgb * invCount, 1.0); }
)";

// A framebuffer with a depth TEXTURE (to read in the shader) and a small colour texture
// (some drivers do not like a framebuffer without colour).
RenderTexture2D loadDepthTarget(int size) {
    RenderTexture2D t{};
    t.id = rlLoadFramebuffer();
    if (!t.id) return t;
    rlEnableFramebuffer(t.id);
    t.texture.id = rlLoadTexture(nullptr, size, size, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    t.texture.width = t.texture.height = size;
    t.texture.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    t.texture.mipmaps = 1;
    t.depth.id = rlLoadTextureDepth(size, size, false);
    t.depth.width = t.depth.height = size;
    t.depth.format = 19;  // DEPTH_COMPONENT_24BIT
    t.depth.mipmaps = 1;
    rlFramebufferAttach(t.id, t.texture.id, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferAttach(t.id, t.depth.id, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferComplete(t.id);
    rlDisableFramebuffer();
    return t;
}

// A framebuffer with a 32-bit float colour texture: passes are added up in it
RenderTexture2D loadFloatTarget(int w, int h) {
    RenderTexture2D t{};
    t.id = rlLoadFramebuffer();
    if (!t.id) return t;
    rlEnableFramebuffer(t.id);
    t.texture.id = rlLoadTexture(nullptr, w, h, PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
    t.texture.width = w;
    t.texture.height = h;
    t.texture.format = PIXELFORMAT_UNCOMPRESSED_R32G32B32A32;
    t.texture.mipmaps = 1;
    rlFramebufferAttach(t.id, t.texture.id, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferComplete(t.id);
    rlDisableFramebuffer();
    return t;
}

// depthTexture: made by loadDepthTarget (a depth texture, which rlUnloadFramebuffer leaves behind);
// LoadRenderTexture's depth is a renderbuffer, deleted with the framebuffer
void unloadTarget(RenderTexture2D& t, bool depthTexture = false) {
    if (t.id) {
        if (t.texture.id) rlUnloadTexture(t.texture.id);
        if (depthTexture && t.depth.id) rlUnloadTexture(t.depth.id);
        rlUnloadFramebuffer(t.id);
    }
    t = RenderTexture2D{};
}

// Low-discrepancy numbers in 0..1 for pass k (R2 sequence): even coverage of the light and pixel
Vector2 r2(int k, float shift) {
    return {std::fmod(shift + k * 0.7548776662f, 1.0f), std::fmod(shift * 1.7f + k * 0.5698402910f, 1.0f)};
}

uint64_t mixHash(uint64_t h, const void* p, size_t n) {
    const unsigned char* b = (const unsigned char*)p;
    for (; n >= 8; n -= 8, b += 8) { uint64_t v; std::memcpy(&v, b, 8); h ^= v; h *= 1099511628211ull; h ^= h >> 32; }
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}
template <class T> void hashIn(uint64_t& h, const T& v) { h = mixHash(h, &v, sizeof(T)); }
constexpr uint64_t kHashStart = 1469598103934665603ull;

void setF(Shader s, int loc, float v) { SetShaderValue(s, loc, &v, SHADER_UNIFORM_FLOAT); }
void setI(Shader s, int loc, int v) { SetShaderValue(s, loc, &v, SHADER_UNIFORM_INT); }
void setV(Shader s, int loc, Vector3 v) { SetShaderValue(s, loc, &v, SHADER_UNIFORM_VEC3); }

void drawWith(Model m, Shader s, Matrix xf) {
    Shader old = m.materials[0].shader;
    m.materials[0].shader = s;
    m.transform = xf;
    DrawModel(m, {0, 0, 0}, 1.0f, WHITE);
    m.materials[0].shader = old;
}

bool isGlass(const App::RenderGpu& g, const RenderItem& it) { return rnd::material(g.looks[it.look].material).pattern == rnd::kGlass; }

float floorHeight(const App::RenderGpu& g) { return g.lo.y - g.radius() * 0.0005f; }

pt::Tone toneOf(const RenderScene& s, const rnd::Around& a) { return {a.exposure * s.brightness, s.contrast, s.warmth, s.saturation}; }

void freeTexture(Texture2D& t) { if (t.id) UnloadTexture(t); t = {}; }

// Put a picture in a texture, which is made anew when the size is another one
void showPixels(Texture2D& t, const std::vector<Color>& px, int w, int h) {
    if (px.size() != (size_t)w * h) return;
    if (t.width != w || t.height != h) {
        freeTexture(t);
        Image img = {(void*)px.data(), w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        t = LoadTextureFromImage(img);
        SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
        SetTextureWrap(t, TEXTURE_WRAP_CLAMP);
    } else UpdateTexture(t, px.data());
}

Texture2D lightTexture(const std::vector<const rnd::Picture*>& stack) {  // pictures on top of each other
    const int w = stack[0]->w;
    std::vector<Vector3> all;
    for (const rnd::Picture* p : stack) all.insert(all.end(), p->px.begin(), p->px.end());
    // (half as precise would do, but every card that has GLSL 330 takes these)
    Image img = {all.data(), w, (int)(all.size() / w), 1, PIXELFORMAT_UNCOMPRESSED_R32G32B32};
    Texture2D t = LoadTextureFromImage(img);
    SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
    return t;
}

// Depth of the scene seen from a camera, into a depth target
void depthPass(App::RenderGpu& g, RenderTexture2D& target, const Camera3D& cam, float nearP, float farP, Matrix& vpOut) {
    rlSetClipPlanes(nearP, farP);
    BeginTextureMode(target);
    ClearBackground(WHITE);
    BeginMode3D(cam);
    vpOut = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
    rlDisableBackfaceCulling();
    for (const RenderItem& it : g.items)
        if (!isGlass(g, it)) drawWith(it.model, g.depth, it.xf);  // glass lets light through
    rlEnableBackfaceCulling();
    EndMode3D();
    EndTextureMode();
    rlSetClipPlanes(0.5, 50000.0);
}

void shadowPass(App::RenderGpu& g, Vector3 lightDir, int size) {
    if (g.shadowSize != size) {
        unloadTarget(g.shadow, true);
        g.shadow = loadDepthTarget(size);
        g.shadowSize = size;
    }
    Vector3 c = g.centre();
    float R = g.radius();
    // the floor shadow can reach far when the light is low: cover the part plus some floor
    float span = R * 2.0f * (g.scene.floor ? std::min(3.0f, 1.0f + 0.6f / std::max(0.2f, lightDir.y)) : 1.05f);
    Camera3D cam{};
    cam.position = Vector3Add(c, Vector3Scale(lightDir, R * 3.0f));
    cam.target = c;
    cam.up = std::fabs(lightDir.y) > 0.98f ? Vector3{0, 0, 1} : Vector3{0, 1, 0};
    cam.fovy = span;
    cam.projection = CAMERA_ORTHOGRAPHIC;
    depthPass(g, g.shadow, cam, R * 0.5f, R * 6.0f, g.lightVP);
    g.shadowWorld = span / size;
}

void groundPass(App::RenderGpu& g) {
    if (!g.ground.id) g.ground = loadDepthTarget(kGroundSize);
    Vector3 c = g.centre();
    float R = g.radius();
    float below = R * 0.05f + 1.0f;
    Camera3D cam{};
    cam.position = {c.x, g.lo.y - below, c.z};
    cam.target = {c.x, g.lo.y + R, c.z};
    cam.up = {0, 0, 1};
    cam.fovy = R * 3.0f;
    cam.projection = CAMERA_ORTHOGRAPHIC;
    float nearP = below * 0.5f, farP = below + R * 0.6f;  // only what is close to the floor matters
    depthPass(g, g.ground, cam, nearP, farP, g.groundVP);
    g.groundInfo = {nearP, farP, below};
    g.groundSpan = R * 3.0f;
}

// Camera moved less than a pixel (for smooth edges when passes are averaged)
void jitterProjection(float dx, float dy) {
    Matrix p = rlGetMatrixProjection();
    // clip.xy += (dx, dy) * clip.w
    p.m0 += dx * p.m3;  p.m4 += dx * p.m7;  p.m8 += dx * p.m11;  p.m12 += dx * p.m15;
    p.m1 += dy * p.m3;  p.m5 += dy * p.m7;  p.m9 += dy * p.m11;  p.m13 += dy * p.m15;
    rlSetMatrixProjection(p);
}


// Everything in one quick pass, into whatever target is bound (W x H pixels)
void scenePass(App::RenderGpu& g, const Camera3D& cam, int W, int H, int pass) {
    const RenderScene& s = g.scene;
    const rnd::Around& ar = *g.around;
    Shader sh = g.shade;
    auto F = [&](const char* n, float v) { setF(sh, g.at(n), v); };
    auto I = [&](const char* n, int v) { setI(sh, g.at(n), v); };
    auto V = [&](const char* n, Vector3 v) { setV(sh, g.at(n), v); };
    const Vector3 c = g.centre();
    const float R = g.radius(), floorY = floorHeight(g);
    const pt::Tone tone = toneOf(s, ar);

    V("viewPos", cam.position);
    V("viewDir", cam.projection == CAMERA_ORTHOGRAPHIC ? Vector3Normalize(Vector3Subtract(cam.target, cam.position)) : Vector3{0, 0, 0});
    F("envTurn", s.lightTurn * DEG2RAD); F("envLevels", (float)kBlurs);
    V("keyDir", rnd::keyDirection(ar, s.lightTurn)); V("keyCol", ar.keyLight); F("keySize", ar.keySize);
    V("zenithCol", ar.zenith); V("horizonCol", ar.horizon); V("groundCol", ar.ground);
    V("backCol", pt::lightFor(s.backColour, tone.exposure));
    I("back", s.back); I("seen", ar.seen ? 1 : 0); I("floorOn", s.floor ? 1 : 0);
    F("exposure", tone.exposure); F("contrast", tone.contrast); F("warmth", tone.warmth); F("saturation", tone.saturation);
    F("floorY", floorY); F("sceneR", R);
    SetShaderValueMatrix(sh, g.at("lightVP"), g.lightVP);
    SetShaderValueMatrix(sh, g.at("groundVP"), g.groundVP);
    V("groundInfo", g.groundInfo);
    F("groundSpan", g.groundSpan);
    F("shadowTexel", 1.0f / std::max(1, g.shadowSize));
    // pass 0 alone: a wide blur stands in for the soft light; later passes move the light instead
    F("pcfRadius", pass == 0 ? std::clamp(1.5f + ar.keySize * 0.25f * R / g.shadowWorld * 0.35f, 1.5f, 14.0f) : 2.0f);
    F("shadowBias", g.shadowWorld * 1.5f);
    F("seed", (float)(pass % 97) + 0.5f);
    I("envSharp", kEnvSlot); I("envBlur", kBlurSlot); I("shadowMap", kShadowSlot); I("groundMap", kGroundSlot);
    I("decal0", kDecalSlot); I("decal1", kDecalSlot + 1); I("decal2", kDecalSlot + 2); I("decal3", kDecalSlot + 3);
    const std::pair<int, unsigned> maps[] = {{kEnvSlot, g.envSharp.id}, {kBlurSlot, g.envBlur.id}, {kShadowSlot, g.shadow.depth.id}, {kGroundSlot, g.ground.depth.id}};
    for (auto [slot, id] : maps) { rlActiveTextureSlot(slot); rlEnableTexture(id); }
    rlActiveTextureSlot(0);

    BeginMode3D(cam);
    if (pass > 0) {
        Vector2 j = r2(pass, 0.37f);
        jitterProjection((j.x - 0.5f) * 2.0f / W, (j.y - 0.5f) * 2.0f / H);
    }
    auto setMaterial = [&](const RenderItem& it) {
        const RenderLook& lk = g.looks[it.look];
        const rnd::Material& m = rnd::material(lk.material);
        V("baseCol", rnd::linear(lk.colour)); V("secondCol", rnd::linear(m.second));
        F("metal", m.metal); F("rough", lk.rough); F("coat", m.coat); F("glow", m.glow);
        F("patScale", m.scale * lk.scale); F("patBump", m.bump);
        I("pattern", m.pattern);
        int n = 0;
        Vector4 at[kMaxDecals], right[kMaxDecals], up[kMaxDecals];
        Vector3 out[kMaxDecals];
        for (const DecalSpot& d : g.decals) {
            if (d.body != it.body || n == kMaxDecals || !g.pics[d.index].tex.id) continue;
            at[n] = {d.at.x, d.at.y, d.at.z, d.depth};
            right[n] = {d.right.x / d.w, d.right.y / d.w, d.right.z / d.w, s.decals[d.index].opacity / 100};
            up[n] = {d.up.x / d.h, d.up.y / d.h, d.up.z / d.h, 0};
            out[n] = d.out;
            rlActiveTextureSlot(kDecalSlot + n);
            rlEnableTexture(g.pics[d.index].tex.id);
            n++;
        }
        rlActiveTextureSlot(0);
        I("decalCount", n);
        if (!n) return;
        SetShaderValueV(sh, g.at("decalAt"), at, SHADER_UNIFORM_VEC4, n);
        SetShaderValueV(sh, g.at("decalRight"), right, SHADER_UNIFORM_VEC4, n);
        SetShaderValueV(sh, g.at("decalUp"), up, SHADER_UNIFORM_VEC4, n);
        SetShaderValueV(sh, g.at("decalOut"), out, SHADER_UNIFORM_VEC3, n);
    };

    // 1. backdrop: a big box round the eye
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    I("kind", 2);
    drawWith(g.sky, sh, MatrixTranslate(cam.position.x, cam.position.y, cam.position.z));
    rlEnableBackfaceCulling();
    rlEnableDepthMask();
    rlEnableDepthTest();

    // 2. the part mirrored in the floor
    float reflectAmt = 0;
    if (s.floor && s.reflect > 0) {
        reflectAmt = s.reflect == 1 ? 0.3f : 0.7f;
        F("mirrorFade", s.reflect == 1 ? R * 0.35f : R * 2.0f);
        I("kind", 4);
        Matrix mirror = MatrixMultiply(MatrixMultiply(MatrixTranslate(0, -floorY, 0), MatrixScale(1, -1, 1)), MatrixTranslate(0, floorY, 0));
        rlSetCullFace(RL_CULL_FACE_FRONT);  // the mirror turns the triangles inside out
        for (const RenderItem& it : g.items) {
            if (isGlass(g, it)) continue;
            setMaterial(it);
            drawWith(it.model, sh, MatrixMultiply(it.xf, mirror));
        }
        rlSetCullFace(RL_CULL_FACE_BACK);
    }

    // 3. the floor
    if (s.floor) {
        I("kind", 1);
        F("reflectAmt", reflectAmt);
        drawWith(g.floor, sh, MatrixMultiply(MatrixScale(R * 60, 1, R * 60), MatrixTranslate(c.x, floorY, c.z)));
    }

    // 4. the part
    I("kind", 0);
    bool anyGlass = false;
    for (const RenderItem& it : g.items) {
        if (isGlass(g, it)) { anyGlass = true; continue; }
        setMaterial(it);
        drawWith(it.model, sh, it.xf);
    }

    // 5. glass last, on top of what is behind it
    if (anyGlass) {
        rlDrawRenderBatchActive();
        rlSetBlendFactors(RL_ONE, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD);
        BeginBlendMode(BLEND_CUSTOM);
        rlDisableDepthMask();
        rlDisableBackfaceCulling();
        I("kind", 3);
        for (const RenderItem& it : g.items) {
            if (!isGlass(g, it)) continue;
            setMaterial(it);
            drawWith(it.model, sh, it.xf);
        }
        rlEnableBackfaceCulling();
        rlEnableDepthMask();
        EndBlendMode();
    }
    EndMode3D();
    for (int slot = kDecalSlot; slot <= kGroundSlot; slot++) { rlActiveTextureSlot(slot); rlDisableTexture(); }
    rlActiveTextureSlot(0);
}

// The light for pass k: pass 0 straight from the light, later ones from points spread over its area
Vector3 passLight(const App::RenderGpu& g, int pass) {
    const Vector3 L = rnd::keyDirection(*g.around, g.scene.lightTurn);
    if (pass == 0) return L;
    Vector2 u = r2(pass, 0.11f);
    float rr = std::sqrt(u.x) * g.around->keySize, a = u.y * 6.2831853f;
    Vector3 side = Vector3Normalize(Vector3CrossProduct(L, std::fabs(L.y) > 0.98f ? Vector3{1, 0, 0} : Vector3{0, 1, 0}));
    Vector3 up = Vector3CrossProduct(side, L);
    return Vector3Normalize(Vector3Add(L, Vector3Add(Vector3Scale(side, rr * std::cos(a)), Vector3Scale(up, rr * std::sin(a)))));
}

// Add a pass (sample) onto the running sum (acc)
void addPass(RenderTexture2D& acc, const RenderTexture2D& sample, bool clear) {
    BeginTextureMode(acc);
    if (clear) ClearBackground(BLANK);
    rlSetBlendFactors(RL_ONE, RL_ONE, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM);
    DrawTextureRec(sample.texture, {0, 0, (float)sample.texture.width, -(float)sample.texture.height}, {0, 0}, WHITE);
    EndBlendMode();
    EndTextureMode();
}

// What the eye of the program's camera sees, for the ray tracer
pt::Eye eyeOf(const Camera3D& cam, const RenderScene& s, Vector3 target) {
    pt::Eye e;
    e.pos = cam.position;
    e.forward = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    e.up = cam.up;
    e.flat = cam.projection == CAMERA_ORTHOGRAPHIC;
    e.height = e.flat ? cam.fovy : 2 * std::tan(cam.fovy / 2 * DEG2RAD);
    const Vector3 sharp = s.focusSet ? s.focus : target;
    e.focus = std::max(1.0f, Vector3DotProduct(Vector3Subtract(sharp, cam.position), e.forward));
    // the blur goes by how much of the scene the picture shows, so it looks the same close up and far away
    const float seen = e.flat ? cam.fovy : e.height * e.focus, k = s.blur / 100;
    e.blur = seen * 0.22f * k * k;
    if (!e.flat) e.blur = std::min(e.blur, e.focus * 0.3f);
    return e;
}

}  // namespace

float App::RenderGpu::radius() const { return std::max(1.0f, Vector3Distance(lo, hi) / 2); }

void App::RenderGpuFree::operator()(RenderGpu* g) const {
    if (!g) return;
    g->view.stop();
    g->big.stop();
    g->ballsQuit = true;
    if (g->ballThread.joinable()) g->ballThread.join();
    UnloadShader(g->shade);
    UnloadShader(g->depth);
    UnloadShader(g->resolve);
    UnloadModel(g->floor);
    UnloadModel(g->sky);
    for (Model& m : g->split) UnloadModel(m);
    for (DecalPic& p : g->pics) freeTexture(p.tex);
    for (RenderShot& s : g->shots) freeTexture(s.small);
    for (Texture2D* t : {&g->envSharp, &g->envBlur, &g->traced, &g->bigTex, &g->shownTex, &g->balls}) freeTexture(*t);
    unloadTarget(g->shadow, true);
    unloadTarget(g->ground, true);
    unloadTarget(g->sample);
    unloadTarget(g->acc);
    delete g;
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------
void App::ensureRenderGpu() {
    if (m_rgpu) return;
    m_rgpu.reset(new RenderGpu());
    RenderGpu& g = *m_rgpu;
    const std::string fs = std::string(kRenderFS1) + pt::patternSource() + kRenderFS2;
    g.shade = LoadShaderFromMemory(kRenderVS, fs.c_str());
    g.depth = LoadShaderFromMemory(kDepthVS, kDepthFS);
    g.resolve = LoadShaderFromMemory(nullptr, kResolveFS);
    g.invCountLoc = GetShaderLocation(g.resolve, "invCount");
    g.floor = LoadModelFromMesh(GenMeshPlane(1, 1, 1, 1));
    g.sky = LoadModelFromMesh(GenMeshCube(20000, 20000, 20000));
    g.ground = loadDepthTarget(kGroundSize);
}

// The surroundings, made again when the choice, the height of the light or its softness changes
void App::renderAround() {
    RenderGpu& g = *m_rgpu;
    const RenderScene& s = m_doc.render;
    if (s.env == rnd::kEnvFile && (!g.ownData || *g.ownData != s.ownData)) {
        g.ownData = s.ownData;
        g.own.reset();
        g.aroundStamp = 0;
        const std::string bytes = fromBase64(s.ownData);
        auto pic = std::make_shared<rnd::Picture>();
        int size = 0;
        unsigned char* open = bytes.empty() ? nullptr : DecompressData((const unsigned char*)bytes.data(), (int)bytes.size(), &size);
        std::string error;
        if (open && rnd::readHdr(std::string((const char*)open, size), *pic, error)) g.own = pic;
        if (open) MemFree(open);
    }
    uint64_t h = kHashStart;
    hashIn(h, s.env);
    if (s.env != rnd::kEnvFile) { hashIn(h, s.lightHeight); hashIn(h, s.softness); }
    if (h == g.aroundStamp && g.around) return;
    g.aroundStamp = h;
    g.around = rnd::makeAround(s.env, s.lightHeight, s.softness, g.own.get());
    const std::vector<rnd::Picture> blurs = rnd::blurred(g.around->rest, kBlurs, kBlurW);
    std::vector<const rnd::Picture*> stack;
    for (const rnd::Picture& p : blurs) stack.push_back(&p);
    freeTexture(g.envSharp);
    freeTexture(g.envBlur);
    g.envSharp = lightTexture({&g.around->rest});
    g.envBlur = lightTexture(stack);
}

// Which face each triangle of the part is on. (m_edgeBuild has the numbers; it is made again after a change.)
bool App::renderFacesReady() {
    if (m_build.empty || !makeFaces() || m_edgeBuild.tris.size() != m_build.tris.size()) return false;
    RenderGpu& g = *m_rgpu;
    if (g.triFaceBuild != m_buildCount) {
        g.triFaceBuild = m_buildCount;
        g.triFace = m_edgeBuild.triFace;
        g.lookFace.assign(m_doc.render.faces.size(), -1);
        for (size_t k = 0; k < g.lookFace.size() && k < m_build.lookFaces.size(); k++) {
            const BuildResult::LookFace& at = m_build.lookFaces[k];
            if (at.found) g.lookFace[k] = renderFaceAt(m_doc.render.faces[k].body, at.on, at.normal);
        }
    }
    return true;
}

// The number of the face that has this point on it, -1 = none
int App::renderFaceAt(int body, Vector3 p, Vector3 n) const {
    const std::vector<int>& faces = m_rgpu->triFace;
    float best = 0.05f;
    int face = -1;
    for (size_t b = 0; b < m_build.bodyIds.size(); b++) {
        if (m_build.bodyIds[b] != body) continue;
        for (size_t k = m_build.bodyTris[b].first; k < m_build.bodyTris[b].second && k < faces.size(); k++) {
            const Triangle3& t = m_build.tris[k];
            if (Vector3DotProduct(t.normal, n) < 0.99f) continue;
            // how far p is outside the triangle
            float off = std::fabs(Vector3DotProduct(Vector3Subtract(p, t.a), t.normal));
            const Vector3 c[3] = {t.a, t.b, t.c};
            for (int i = 0; i < 3; i++) {
                const Vector3 side = Vector3Subtract(c[(i + 1) % 3], c[i]);
                const float l = Vector3Length(side);
                if (l > 1e-6f) off = std::max(off, -Vector3DotProduct(Vector3CrossProduct(side, Vector3Subtract(p, c[i])), t.normal) / l);
            }
            if (off < best) { best = off; face = faces[k]; }
        }
    }
    return face;
}

// How a decal lies on its face: turned the right way up, seen from outside
void App::decalFrame(Vector3 out, float turn, Vector3& right, Vector3& up) {
    up = std::fabs(out.y) > 0.9f ? Vector3{0, 0, -1} : Vector3{0, 1, 0};
    right = Vector3Normalize(Vector3CrossProduct(up, out));
    up = Vector3CrossProduct(out, right);
    const float c = std::cos(turn * DEG2RAD), s = std::sin(turn * DEG2RAD);
    const Vector3 r = right;
    right = Vector3Add(Vector3Scale(r, c), Vector3Scale(up, s));
    up = Vector3Subtract(Vector3Scale(up, c), Vector3Scale(r, s));
}

// What is in the scene now: the shown bodies with their materials, where they are
void App::fillRenderItems() {
    RenderGpu& g = *m_rgpu;
    g.items.clear();
    g.looks.clear();
    g.scene = m_doc.render;
    const RenderScene& s = g.scene;
    renderAround();

    auto lookFor = [&](int material, const RenderTweak& t, int body) {
        const rnd::Material& m = rnd::material(material);
        RenderLook l;
        l.material = material;
        l.colour = t.colour.a ? t.colour : rnd::shownColour(m, m_doc.bodyColor(body), col::part);
        l.rough = t.rough >= 0 ? t.rough : m.rough;
        l.scale = t.scale;
        for (size_t i = 0; i < g.looks.size(); i++) if (g.looks[i] == l) return (int)i;
        g.looks.push_back(l);
        return (int)g.looks.size() - 1;
    };
    // which look every triangle has
    g.triLook.assign(m_build.tris.size(), 0);
    static const RenderTweak none;
    for (size_t i = 0; i < m_build.bodyIds.size(); i++) {
        const int id = m_build.bodyIds[i];
        auto m = s.materials.find(id);
        auto t = s.tweaks.find(id);
        const int look = lookFor(m == s.materials.end() ? rnd::kDefaultMaterial : m->second, t == s.tweaks.end() ? none : t->second, id);
        std::fill(g.triLook.begin() + m_build.bodyTris[i].first, g.triLook.begin() + m_build.bodyTris[i].second, look);
    }
    std::set<int> mixed;  // bodies with more than one look
    if (!s.faces.empty() && renderFacesReady() && g.lookFace.size() == s.faces.size()) {
        std::map<int, int> lookOf;  // by face number
        for (size_t k = 0; k < s.faces.size(); k++) {
            const int face = g.lookFace[k];
            if (face < 0) continue;
            lookOf[face] = lookFor(s.faces[k].material, s.faces[k].tweak, s.faces[k].body);
            mixed.insert(s.faces[k].body);
        }
        for (size_t k = 0; k < g.triLook.size(); k++)
            if (auto f = lookOf.find(g.triFace[k]); f != lookOf.end()) g.triLook[k] = f->second;
    }
    // bodies with more than one look are cut up for the graphics card
    uint64_t h = kHashStart;
    hashIn(h, m_buildCount);
    for (int b : mixed) hashIn(h, b);
    if (!mixed.empty()) h = mixHash(h, g.triLook.data(), g.triLook.size() * sizeof(int));
    if (h != g.splitStamp) {
        g.splitStamp = h;
        for (Model& m : g.split) UnloadModel(m);
        g.split.clear();
        g.splitAt.clear();
        for (size_t i = 0; i < m_parts.size() && i < m_build.bodyIds.size(); i++) {
            if (!mixed.count(m_build.bodyIds[i]) || !m_parts[i].loaded) continue;
            const Mesh& all = m_parts[i].model.meshes[0];
            const size_t first = m_build.bodyTris[i].first;
            std::map<int, std::vector<int>> byLook;
            for (int k = 0; k < all.triangleCount; k++) byLook[g.triLook[first + k]].push_back(k);
            for (auto& [look, tris] : byLook) {
                Mesh mesh{};
                mesh.triangleCount = (int)tris.size();
                mesh.vertexCount = mesh.triangleCount * 3;
                mesh.vertices = (float*)MemAlloc(mesh.vertexCount * 3 * sizeof(float));
                mesh.normals = (float*)MemAlloc(mesh.vertexCount * 3 * sizeof(float));
                for (size_t k = 0; k < tris.size(); k++) {
                    std::memcpy(mesh.vertices + k * 9, all.vertices + (size_t)tris[k] * 9, 36);
                    std::memcpy(mesh.normals + k * 9, all.normals + (size_t)tris[k] * 9, 36);
                }
                UploadMesh(&mesh, false);
                g.splitAt[{m_build.bodyIds[i], look}] = (int)g.split.size();
                g.split.push_back(LoadModelFromMesh(mesh));
            }
        }
    }
    bool any = false;
    Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < m_parts.size() && i < m_build.bodyIds.size(); i++) {
        const int id = m_build.bodyIds[i];
        if (!m_parts[i].loaded || m_hiddenBodies.count(id)) continue;
        RenderItem it;
        it.body = id;
        it.xf = motionMatrix(id);
        if (mixed.count(id)) {
            for (auto it2 = g.splitAt.lower_bound({id, -1}); it2 != g.splitAt.end() && it2->first.first == id; ++it2) {
                it.model = g.split[it2->second];
                it.look = it2->first.second;
                g.items.push_back(it);
            }
        } else {
            it.model = m_parts[i].model;
            it.look = g.triLook[m_build.bodyTris[i].first];
            g.items.push_back(it);
        }
        any = true;
        for (size_t k = m_build.bodyTris[i].first; k < m_build.bodyTris[i].second; k++)  // only what is shown stands on the floor
            for (Vector3 v : {m_build.tris[k].a, m_build.tris[k].b, m_build.tris[k].c}) { v = Vector3Transform(v, it.xf); lo = Vector3Min(lo, v); hi = Vector3Max(hi, v); }
    }
    if (any) { g.lo = lo; g.hi = hi; }

    // decals
    if (g.pics.size() > s.decals.size()) {
        for (size_t k = s.decals.size(); k < g.pics.size(); k++) freeTexture(g.pics[k].tex);
    }
    g.pics.resize(s.decals.size());
    g.decals.clear();
    for (size_t k = 0; k < s.decals.size(); k++) {
        const RenderDecal& d = s.decals[k];
        DecalPic& p = g.pics[k];
        if (p.data != d.data || !p.px) {
            freeTexture(p.tex);
            p.data = d.data;
            p.w = p.h = 1;
            p.px = std::make_shared<const std::vector<Color>>(1, Color{255, 0, 255, 255});
            const std::string bytes = fromBase64(d.data);
            Image img = LoadImageFromMemory(d.ext.c_str(), (const unsigned char*)bytes.data(), (int)bytes.size());
            if (img.data) {
                ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                if (std::max(img.width, img.height) > 2048) {
                    const float f = 2048.0f / std::max(img.width, img.height);
                    ImageResize(&img, std::max(1, (int)(img.width * f)), std::max(1, (int)(img.height * f)));
                }
                p.w = img.width; p.h = img.height;
                p.px = std::make_shared<const std::vector<Color>>((Color*)img.data, (Color*)img.data + (size_t)img.width * img.height);
                p.tex = LoadTextureFromImage(img);
                SetTextureFilter(p.tex, TEXTURE_FILTER_BILINEAR);
                SetTextureWrap(p.tex, TEXTURE_WRAP_CLAMP);
                UnloadImage(img);
            }
        }
        const size_t at = s.faces.size() + k;
        if (at >= m_build.lookFaces.size() || !m_build.lookFaces[at].found) continue;
        const BuildResult::LookFace& f = m_build.lookFaces[at];
        DecalSpot o;
        o.index = (int)k;
        o.body = d.body;
        o.out = f.normal;
        Vector3 r0, u0;
        decalFrame(f.normal, 0, r0, u0);
        decalFrame(f.normal, d.turn, o.right, o.up);
        o.at = Vector3Add(f.middle, Vector3Add(Vector3Scale(r0, d.move.x), Vector3Scale(u0, d.move.y)));
        o.w = d.width;
        o.h = d.width * p.h / p.w;
        o.depth = std::max(1.0f, 0.3f * std::max(o.w, o.h));
        if (d.mirrored) o.right = Vector3Negate(o.right);
        g.decals.push_back(o);
    }
}

// The same for the ray tracer. What is big is copied here and worked on in the background.
std::function<std::shared_ptr<const pt::Scene>()> App::traceScene(const Camera3D& cam) {
    RenderGpu& g = *m_rgpu;
    // the shapes are kept while only the camera, the light or a colour changes
    uint64_t h = kHashStart;
    hashIn(h, m_buildCount);
    h = mixHash(h, g.triLook.data(), g.triLook.size() * sizeof(int));
    for (const RenderItem& it : g.items) { hashIn(h, it.body); hashIn(h, it.xf); }
    if (h != g.shapesStamp || !g.shapes) {
        g.shapesStamp = h;
        g.shapes = std::make_shared<ShapeBox>();
        ShapeBox& b = *g.shapes;
        std::map<int, Matrix> where;
        for (const RenderItem& it : g.items) where[it.body] = it.xf;
        auto turn = [](Vector3 n, const Matrix& m) { return Vector3Subtract(Vector3Transform(n, m), Vector3{m.m12, m.m13, m.m14}); };
        for (size_t i = 0; i < m_parts.size() && i < m_build.bodyIds.size(); i++) {
            const auto xf = where.find(m_build.bodyIds[i]);
            if (xf == where.end()) continue;
            const Matrix m = xf->second;
            const Mesh& mesh = m_parts[i].model.meshes[0];
            const size_t first = m_build.bodyTris[i].first;
            for (int k = 0; k < mesh.triangleCount; k++) {
                pt::Triangle t;
                const float *v = mesh.vertices + (size_t)k * 9, *n = mesh.normals + (size_t)k * 9;
                t.a = Vector3Transform({v[0], v[1], v[2]}, m); t.b = Vector3Transform({v[3], v[4], v[5]}, m); t.c = Vector3Transform({v[6], v[7], v[8]}, m);
                t.na = turn({n[0], n[1], n[2]}, m); t.nb = turn({n[3], n[4], n[5]}, m); t.nc = turn({n[6], n[7], n[8]}, m);
                t.body = (int)b.bodies.size();
                t.look = g.triLook[first + k];
                b.tris.push_back(t);
            }
            pt::Body body;
            body.id = m_build.bodyIds[i];
            body.toPart = MatrixInvert(m);
            b.bodies.push_back(body);
        }
        for (size_t k = 0; k < m_build.edges.size() && k < m_build.edgeNormals.size(); k++) {
            const auto xf = where.find(m_build.edgeBody[k]);
            const auto& [n1, n2] = m_build.edgeNormals[k];
            if (xf == where.end() || !m_build.edgeConvex[k] || Vector3Length(n1) < 0.5f || Vector3Length(n2) < 0.5f) continue;
            const Matrix& m = xf->second;
            b.edges.push_back({Vector3Transform(m_build.edges[k].first, m), Vector3Transform(m_build.edges[k].second, m), turn(n1, m), turn(n2, m)});
        }
    }
    auto sc = std::make_shared<pt::Scene>();
    const RenderScene& s = g.scene;
    for (const RenderLook& l : g.looks) {
        pt::Look o;
        o.material = rnd::material(l.material);
        o.material.rough = l.rough;
        o.material.scale *= l.scale;
        o.base = rnd::linear(l.colour);
        o.second = rnd::linear(o.material.second);
        sc->looks.push_back(o);
    }
    std::map<int, std::pair<int, Matrix>> bodies;  // number -> place in the list
    for (const RenderItem& it : g.items) bodies.insert({it.body, {0, it.xf}});
    {
        int n = 0;
        for (size_t i = 0; i < m_build.bodyIds.size(); i++)
            if (auto b = bodies.find(m_build.bodyIds[i]); b != bodies.end()) b->second.first = n++;
    }
    for (const DecalSpot& d : g.decals) {
        auto b = bodies.find(d.body);
        if (b == bodies.end()) continue;
        const Matrix& m = b->second.second;
        const Vector3 shift = {m.m12, m.m13, m.m14};
        pt::Decal o;
        o.body = b->second.first;
        o.at = Vector3Transform(d.at, m);
        o.right = Vector3Subtract(Vector3Transform(d.right, m), shift);
        o.up = Vector3Subtract(Vector3Transform(d.up, m), shift);
        o.out = Vector3Subtract(Vector3Transform(d.out, m), shift);
        o.w = d.w; o.h = d.h; o.depth = d.depth;
        o.opacity = s.decals[d.index].opacity / 100;
        o.picW = g.pics[d.index].w; o.picH = g.pics[d.index].h;
        o.pic = g.pics[d.index].px;
        sc->decals.push_back(o);
    }
    sc->around = g.around;
    sc->turn = s.lightTurn;
    sc->back = s.back;
    sc->backColour = pt::lightFor(s.backColour, toneOf(s, *g.around).exposure);
    sc->floor = s.floor;
    sc->floorY = floorHeight(g);
    sc->mirror = s.reflect == 0 ? 0.0f : s.reflect == 1 ? 0.35f : 0.8f;
    sc->mirrorRough = s.reflect == 2 ? 0.02f : 0.32f;
    sc->edge = s.edge;
    sc->eye = eyeOf(cam, s, m_orbit.target());
    return [sc, box = g.shapes]() -> std::shared_ptr<const pt::Scene> {
        sc->shapes = box->get();
        return sc;
    };
}

// A stamp of everything that changes the picture apart from the camera
uint64_t App::renderSceneStamp() const {
    const RenderGpu& g = *m_rgpu;
    uint64_t h = kHashStart;
    hashIn(h, m_buildCount);
    const RenderScene& s = m_doc.render;
    hashIn(h, g.aroundStamp); hashIn(h, s.floor); hashIn(h, s.reflect); hashIn(h, s.back); hashIn(h, s.lightTurn);
    hashIn(h, s.edge);
    if (s.back == rnd::kBackColour) { hashIn(h, s.backColour); hashIn(h, s.brightness); }
    for (const RenderItem& it : g.items) { hashIn(h, it.xf); hashIn(h, it.body); hashIn(h, it.look); hashIn(h, it.model.meshes); }
    for (const RenderLook& l : g.looks) { hashIn(h, l.material); hashIn(h, l.colour); hashIn(h, l.rough); hashIn(h, l.scale); }
    h = mixHash(h, g.triLook.data(), g.triLook.size() * sizeof(int));
    for (const DecalSpot& d : g.decals) {
        hashIn(h, d.body); hashIn(h, d.at); hashIn(h, d.right); hashIn(h, d.up); hashIn(h, d.w); hashIn(h, d.h);
        hashIn(h, s.decals[d.index].opacity); hashIn(h, g.pics[d.index].tex.id);
    }
    return h;
}

// ---------------------------------------------------------------------------
// The view
// ---------------------------------------------------------------------------
void App::renderViewPasses() {
    ensureRenderGpu();
    RenderGpu& g = *m_rgpu;
    const int W = std::max(16, GetRenderWidth()), H = std::max(16, GetRenderHeight());
    if (g.viewW != W || g.viewH != H) {
        unloadTarget(g.sample);
        unloadTarget(g.acc);
        g.sample = LoadRenderTexture(W, H);
        g.acc = loadFloatTarget(W, H);
        g.viewW = W;
        g.viewH = H;
        g.passes = 0;
    }
    m_orbit.setLens(2 * std::atan(12 / std::max(5.0f, m_doc.render.lens)) * RAD2DEG);
    fillRenderItems();
    const RenderScene& s = m_doc.render;
    const uint64_t scene = renderSceneStamp();
    uint64_t view = scene;
    const Camera3D& cam = m_orbit.camera();
    hashIn(view, cam.position); hashIn(view, cam.target); hashIn(view, cam.up); hashIn(view, cam.fovy); hashIn(view, cam.projection);
    hashIn(view, W); hashIn(view, H);
    uint64_t look = view;  // ... and what only the quick picture has to be made again for
    hashIn(look, s.brightness); hashIn(look, s.contrast); hashIn(look, s.warmth); hashIn(look, s.saturation);
    hashIn(view, s.blur); hashIn(view, s.focusSet); hashIn(view, s.focus);
    if (look != g.sceneStamp) { g.sceneStamp = look; g.passes = 0; if (g.viewStarted) g.view.setTone(toneOf(s, *g.around)); }
    if (view != g.viewStamp) {
        g.viewStamp = view;
        g.view.stop();
        g.viewStarted = g.tracedShown = false;
        g.stillSince = GetTime();
    }
    const bool busy = g.big.active() && !g.big.done();  // all cores for the render that is saved
    if (!m_renderRefine && g.viewStarted) { g.view.stop(); g.viewStarted = g.tracedShown = false; g.passes = 0; }
    if (busy && g.viewStarted && !g.view.done()) { g.view.stop(); g.viewStarted = false; }
    if (m_renderRefine && !g.viewStarted && !busy && GetTime() - g.stillSince > (m_screenshot.empty() ? 0.12 : 0.0)) {
        // very fine screens: no more points than the processor can keep up with
        const double most = 400000.0 * pt::cores() + 600000, size = (double)W * H;
        const double f = size > most ? std::sqrt(most / size) : 1;
        const int w = std::max(16, (int)(W * f)), h = std::max(16, (int)(H * f));
        g.view.start(traceScene(cam), w, h, m_scriptRenderSamples > 0 ? m_scriptRenderSamples : 512, 0.01f, toneOf(s, *g.around), 0.4);
        g.viewStarted = true;
    }
    if (g.viewStarted) {
        std::vector<Color> px;
        if (g.view.take(px)) { showPixels(g.traced, px, g.view.width(), g.view.height()); g.tracedShown = true; }
    }
    m_renderPasses = g.viewStarted ? g.view.passes() : 0;
    if (g.tracedShown) return;

    // the quick picture; pass 0 reuses its shadow map while only the camera moves
    if (scene != g.groundStamp) { groundPass(g); g.groundStamp = scene; }
    const int target = 12;
    for (int n = 0; n < 2 && g.passes < target; n++) {
        const int k = g.passes;
        if (k == 0) {
            if (g.shadowStamp != scene || g.shadowSize != kViewShadowSize) { shadowPass(g, passLight(g, 0), kViewShadowSize); g.shadowStamp = scene; }
        } else {
            shadowPass(g, passLight(g, k), kViewShadowSize);
            g.shadowStamp = 0;  // the shadow map no longer belongs to pass 0
        }
        BeginTextureMode(g.sample);
        ClearBackground(BLACK);
        scenePass(g, cam, W, H, k);
        EndTextureMode();
        addPass(g.acc, g.sample, k == 0);
        g.passes++;
    }
}

void App::showRenderView() {
    RenderGpu& g = *m_rgpu;
    // in window pixels: the scale of the UI is set later in the frame (and is still there from the frame before)
    const Rectangle all = {0, 0, (float)GetScreenWidth(), (float)GetScreenHeight()};
    rlDrawRenderBatchActive();
    rlMatrixMode(RL_PROJECTION);
    rlLoadIdentity();
    rlOrtho(0, all.width, all.height, 0, 0.0, 1.0);
    rlMatrixMode(RL_MODELVIEW);
    if (g.tracedShown) {
        if (m_doc.render.back == rnd::kBackNone)  // nothing behind it: the checks that stand for that
            for (int y = 0; y * 14 < all.height; y++)
                for (int x = 0; x * 14 < all.width; x++) DrawRectangle(x * 14, y * 14, 14, 14, (x + y) % 2 ? Color{184, 184, 184, 255} : Color{158, 158, 158, 255});
        DrawTexturePro(g.traced, {0, 0, (float)g.traced.width, (float)g.traced.height}, all, {0, 0}, 0, WHITE);
    } else if (g.acc.id && g.passes > 0) {
        BeginShaderMode(g.resolve);
        float inv = 1.0f / g.passes;
        SetShaderValue(g.resolve, g.invCountLoc, &inv, SHADER_UNIFORM_FLOAT);
        DrawTexturePro(g.acc.texture, {0, 0, (float)g.viewW, -(float)g.viewH}, all, {0, 0}, 0, WHITE);
        EndShaderMode();
    }
    drawRenderPicks();
}

// What is picked is shown over the picture, in blue: bodies, or faces
void App::drawRenderPicks() {
    RenderGpu& g = *m_rgpu;
    const bool faces = m_renderPickFaces && !m_renderFaces.empty();
    if ((m_selBodies.empty() && !faces) || g.bigOpen || !m_screenshot.empty()) return;
    BeginMode3D(m_orbit.camera());
    // how far away everything is, without drawing it: what is behind something else stays hidden
    rlDrawRenderBatchActive();
    rlColorMask(false, false, false, false);
    for (const RenderItem& it : g.items) drawWith(it.model, g.depth, it.xf);
    rlDrawRenderBatchActive();
    rlColorMask(true, true, true, true);
    rlDisableDepthMask();
    std::map<int, Matrix> where;
    for (const RenderItem& it : g.items) where[it.body] = it.xf;
    const Color blue = Fade(col::accent, 0.22f), line = Fade(col::accent, 0.95f);
    if (faces) {
        rlBegin(RL_TRIANGLES);
        rlColor4ub(blue.r, blue.g, blue.b, blue.a);
        for (size_t b = 0; b < m_build.bodyIds.size(); b++) {
            auto xf = where.find(m_build.bodyIds[b]);
            if (xf == where.end()) continue;
            for (size_t k = m_build.bodyTris[b].first; k < m_build.bodyTris[b].second && k < g.triFace.size(); k++) {
                bool on = false;
                for (const RenderPick& p : m_renderFaces) on = on || (p.body == m_build.bodyIds[b] && p.face == g.triFace[k]);
                if (!on) continue;
                rlCheckRenderBatchLimit(3);
                for (Vector3 v : {m_build.tris[k].a, m_build.tris[k].b, m_build.tris[k].c}) {
                    v = m_orbit.nearer(Vector3Transform(v, xf->second), 0.0015f);
                    rlVertex3f(v.x, v.y, v.z);
                }
            }
        }
        rlEnd();
    } else {
        for (size_t k = 0; k < m_build.edges.size(); k++) {
            auto xf = where.find(m_build.edgeBody[k]);
            if (xf == where.end() || !m_selBodies.count(m_build.edgeBody[k])) continue;
            DrawLine3D(m_orbit.nearer(Vector3Transform(m_build.edges[k].first, xf->second), 0.0015f), m_orbit.nearer(Vector3Transform(m_build.edges[k].second, xf->second), 0.0015f), line);
        }
    }
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
    EndMode3D();
}

// ---------------------------------------------------------------------------
// Pictures that are saved
// ---------------------------------------------------------------------------
namespace {
std::string shotsFolder() { return files::path("renders"); }

bool writePicture(const std::string& path, const std::vector<Color>& px, int w, int h) {
    if (px.size() != (size_t)w * h) return false;
    Image img = {MemAlloc((unsigned)(px.size() * 4)), w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    if (!img.data) return false;
    std::memcpy(img.data, px.data(), px.size() * 4);
    bool clear = false;
    for (const Color& c : px) clear = clear || c.a < 255;
    if (!clear) ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
    int size = 0;
    unsigned char* bytes = ExportImageToMemory(img, ".png", &size);
    UnloadImage(img);
    if (!bytes) return false;
    const bool ok = lib::writeFile(path, std::string((const char*)bytes, size));  // (any name, also with letters beyond English)
    MemFree(bytes);
    return ok;
}

Texture2D loadPicture(const std::string& path, int most, int* w = nullptr, int* h = nullptr) {
    std::string bytes;
    if (!lib::readFile(path, bytes)) return {};
    Image img = LoadImageFromMemory(".png", (const unsigned char*)bytes.data(), (int)bytes.size());
    if (!img.data) return {};
    if (w) *w = img.width;
    if (h) *h = img.height;
    const int big = std::max(img.width, img.height);
    if (big > most) ImageResize(&img, std::max(1, img.width * most / big), std::max(1, img.height * most / big));
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    return t;
}
}  // namespace

// R: the picture is made in the background, in a window of its own, and goes into the gallery when it is done.
void App::startRender() {
    if (missingSteps([this] { startRender(); })) return;
    if (m_build.empty) { message("Nothing to render yet"); return; }
    ensureRenderGpu();
    RenderGpu& g = *m_rgpu;
    g.view.stop();
    g.viewStarted = false;
    fillRenderItems();
    if (g.items.empty()) { message("Every body is hidden"); return; }
    rnd::sizeOf(m_doc.render.size, GetScreenWidth(), GetScreenHeight(), g.bigW, g.bigH, m_doc.render.ownW, m_doc.render.ownH);
    g.bigTone = toneOf(m_doc.render, *g.around);
    g.bigExposure = g.around->exposure;
    g.big.start(traceScene(m_orbit.camera()), g.bigW, g.bigH, m_scriptRenderSamples > 0 ? m_scriptRenderSamples : rnd::samplesFor(m_doc.render.quality),
                rnd::cleanFor(m_doc.render.quality), g.bigTone, 0.5);
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof(when), "%Y-%m-%d %H.%M.%S", std::localtime(&now));
    std::string name = m_path.empty() ? (m_suggestName.empty() ? "Untitled" : m_suggestName) : lib::stem(m_path);
    for (char& c : name) if (std::strchr("<>:\"/\\|?*", c)) c = '_';
    g.bigName = name + " " + when;
    freeTexture(g.bigTex);
    g.bigPx.clear();
    g.bigOpen = true;
    g.bigSaved = g.bigFresh = false;
    g.shown = -1;
    m_renderPlace = RenderPlace::None;
}

void App::stopRender() {
    if (!m_rgpu) return;
    RenderGpu& g = *m_rgpu;
    if (!g.big.active()) return;
    g.big.stop();
    if (!g.bigSaved) { g.bigOpen = false; freeTexture(g.bigTex); }
}

// Once a frame: is there a newer picture, is it done?
void App::watchRender() {
    RenderGpu& g = *m_rgpu;
    if (!g.big.active()) return;
    if (g.bigOpen && g.shown < 0) {  // brightness and colours can still be changed, without tracing it again
        const RenderScene& s = m_doc.render;
        const pt::Tone t = {g.bigExposure * s.brightness, s.contrast, s.warmth, s.saturation}, &o = g.bigTone;
        if (t.exposure != o.exposure || t.contrast != o.contrast || t.warmth != o.warmth || t.saturation != o.saturation) { g.bigTone = t; g.big.setTone(t); }
    }
    std::vector<Color> px;
    if (g.big.take(px)) {
        showPixels(g.bigTex, px, g.bigW, g.bigH);
        g.bigPx.swap(px);
        g.bigFresh = true;
    }
    if (g.bigFresh && g.big.done() && !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) keepRender();
}

// Into the gallery (again, when its colours were changed afterwards)
void App::keepRender() {
    RenderGpu& g = *m_rgpu;
    g.bigFresh = false;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(shotsFolder()), ec);
    readShots();
    const std::string path = shotsFolder() + "/" + g.bigName + ".png";
    if (!writePicture(path, g.bigPx, g.bigW, g.bigH)) { message("Could not keep the render in " + shotsFolder()); return; }
    if (g.bigSaved) {
        for (RenderShot& s : g.shots) if (s.path == path) { freeTexture(s.small); s.small = loadPicture(path, 256); }
        return;
    }
    RenderShot s;
    s.path = path;
    s.name = g.bigName;
    s.w = g.bigW; s.h = g.bigH;
    s.small = loadPicture(path, 256);
    g.shots.insert(g.shots.begin(), s);
    g.bigSaved = true;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "Render done in %.0f s. It is in the gallery", std::max(1.0, g.big.seconds()));
    message(buf);
}

void App::readShots() {
    RenderGpu& g = *m_rgpu;
    if (g.shotsRead) return;
    g.shotsRead = true;
    std::error_code ec;
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> found;
    for (const auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(shotsFolder()), ec))
        if (e.path().extension() == ".png") found.push_back({e.last_write_time(ec), e.path()});
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    if (found.size() > 24) found.resize(24);  // the older ones stay in the folder
    for (const auto& [t, p] : found) {
        RenderShot s;
        s.path = p.u8string();
        s.name = p.stem().u8string();
        g.shots.push_back(s);  // (its picture is read when it is shown)
    }
}

// One small picture a frame, so that opening the gallery doesn't stop the program
void App::loadShots() {
    for (RenderShot& s : m_rgpu->shots)
        if (!s.small.id && s.w >= 0) {
            s.small = loadPicture(s.path, 256, &s.w, &s.h);
            if (!s.small.id) s.w = -1;
            return;
        }
}

void App::openShot(int i) {
    RenderGpu& g = *m_rgpu;
    if (i < 0 || i >= (int)g.shots.size()) return;
    freeTexture(g.shownTex);
    g.shownTex = loadPicture(g.shots[i].path, 4096);
    if (!g.shownTex.id) { message("That picture is gone"); return; }
    g.shown = i;
    g.bigOpen = true;
}

// The window with pictures: the render of now, or the last one
void App::openGallery() {
    ensureRenderGpu();
    RenderGpu& g = *m_rgpu;
    readShots();
    if (g.bigOpen) { g.bigOpen = false; return; }
    m_shotShift = 0;
    if (g.big.active() && g.bigTex.id) { g.shown = -1; g.bigOpen = true; }
    else if (!g.shots.empty()) openShot(0);
    else message("No renders yet. Press R to make one");
}

void App::saveShotAs() {
    RenderGpu& g = *m_rgpu;
    std::string from, name;
    if (g.shown >= 0 && g.shown < (int)g.shots.size()) { from = g.shots[g.shown].path; name = g.shots[g.shown].name; }
    else if (g.bigSaved && !g.shots.empty()) { from = shotsFolder() + "/" + g.bigName + ".png"; name = g.bigName; }
    else return;
    const std::string path = askExportFile("PNG picture", "png", name + ".png");
    std::string bytes;
    if (path.empty()) return;
    if (lib::readFile(from, bytes) && lib::writeFile(path, bytes)) message("Saved " + path);
    else message("Could not write " + path);
}

void App::deleteShot(int i) {
    RenderGpu& g = *m_rgpu;
    if (i < 0 || i >= (int)g.shots.size()) return;
    std::error_code ec;
    std::filesystem::remove(std::filesystem::u8path(g.shots[i].path), ec);
    if (ec) { message("Could not delete that picture"); return; }
    if (g.shots[i].name == g.bigName) { g.big.stop(); g.bigSaved = g.bigFresh = false; freeTexture(g.bigTex); }
    freeTexture(g.shots[i].small);
    g.shots.erase(g.shots.begin() + i);
    g.shown = -1;
    if (g.shots.empty()) g.bigOpen = false;
    else openShot(std::min(i, (int)g.shots.size() - 1));  // the next one
}

// The view as it is now, without waiting for a render
void App::captureView() {
    RenderGpu& g = *m_rgpu;
    const std::string path = askExportFile("PNG picture", "png", "view.png");
    if (path.empty()) return;
    const Image img = LoadImageFromTexture(g.tracedShown ? g.traced : g.acc.texture);
    if (!img.data) return;
    std::vector<Color> px((size_t)img.width * img.height);
    if (g.tracedShown) std::memcpy(px.data(), img.data, px.size() * 4);
    else {
        const Vector4* q = (const Vector4*)img.data;  // sums, upside down
        for (int y = 0; y < img.height; y++)
            for (int x = 0; x < img.width; x++) {
                const Vector4 c = q[(size_t)(img.height - 1 - y) * img.width + x];
                auto b = [&](float v) { return (unsigned char)std::clamp(v / g.passes * 255 + 0.5f, 0.0f, 255.0f); };
                px[(size_t)y * img.width + x] = {b(c.x), b(c.y), b(c.z), 255};
            }
    }
    // Only what is seen: not what is behind the ribbon and the panel
    const float kx = img.width / ui::screenW(), ky = img.height / ui::screenH();
    const int y0 = std::clamp((int)std::round(kToolbarH * ky), 0, img.height - 1);
    const int w = std::clamp((int)std::round((ui::screenW() - kRenderPanelW) * kx), 1, img.width);
    const int h = std::clamp((int)std::round((ui::screenH() - kToolbarH - kStatusBarH) * ky), 1, img.height - y0);
    std::vector<Color> seen;
    seen.reserve((size_t)w * h);
    for (int y = 0; y < h; y++) {
        const Color* row = px.data() + (size_t)(y0 + y) * img.width;
        seen.insert(seen.end(), row, row + w);
    }
    const bool ok = writePicture(path, seen, w, h);
    UnloadImage(img);
    message(ok ? "Saved " + path : "Could not write " + path);
}

// Straight to a file, waiting for it (--render-export)
bool App::renderPng(const std::string& path, int W, int H, int samples) {
    if (m_build.empty) return false;
    ensureRenderGpu();
    RenderGpu& g = *m_rgpu;
    g.view.stop();
    g.viewStarted = false;
    m_orbit.setLens(2 * std::atan(12 / std::max(5.0f, m_doc.render.lens)) * RAD2DEG);
    fillRenderItems();
    pt::Tracer t;
    t.start(traceScene(m_orbit.camera())(), W, H, samples, 0, pt::cores() + 1);
    while (!t.done()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    t.stop();
    return writePicture(path, t.picture(toneOf(g.scene, *g.around), true), W, H);
}

// Screenshots of the workspace: wait until there is something to see
void App::waitForRender() {
    RenderGpu& g = *m_rgpu;
    while (g.ballsMade < rnd::kMaterialCount) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (!g.viewStarted) return;
    while (!g.view.done()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    std::vector<Color> px;
    if (g.view.take(px)) { showPixels(g.traced, px, g.view.width(), g.view.height()); g.tracedShown = true; }
}

// ---------------------------------------------------------------------------
// Material library: a ball of each material. Made once in the background and kept in a file.
// ---------------------------------------------------------------------------
void App::makeMaterialPreviews() {
    RenderGpu& g = *m_rgpu;
    if (g.ballsShown < 0) {
        g.ballsShown = 0;
        const int rows = (rnd::kMaterialCount + kBallCols - 1) / kBallCols, W = kBall * kBallCols, H = kBall * rows;
        g.ballPx.assign((size_t)W * H, Color{0, 0, 0, 0});
        uint64_t h = kHashStart;
        hashIn(h, 4);  // count up when the balls themselves change
        for (int i = 0; i < rnd::kMaterialCount; i++) {
            const rnd::Material& m = rnd::material(i);
            h = mixHash(h, m.name, std::strlen(m.name));
            hashIn(h, m.base); hashIn(h, m.second); hashIn(h, m.pattern);
            for (float v : {m.metal, m.rough, m.coat, m.scale, m.bump, m.ior, m.glow, m.along}) hashIn(h, v);
        }
        char name[48];
        std::snprintf(name, sizeof(name), "materials-%08x.png", (unsigned)(h ^ h >> 32));
        const std::string path = files::path(name);
        std::string bytes;
        if (lib::readFile(path, bytes)) {
            Image img = LoadImageFromMemory(".png", (const unsigned char*)bytes.data(), (int)bytes.size());
            if (img.data) ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            if (img.data && img.width == W && img.height == H) {
                std::memcpy(g.ballPx.data(), img.data, g.ballPx.size() * 4);
                g.ballsMade = rnd::kMaterialCount;
            }
            if (img.data) UnloadImage(img);
        }
        if (g.ballsMade < rnd::kMaterialCount) g.ballThread = std::thread([&g, W, H, path] {
            // a ball on a floor
            constexpr int N = 40, M = 80;
            std::vector<pt::Triangle> tris;
            auto at = [&](int i, int j) { const float a = PI * i / N, b = 2 * PI * j / M; return Vector3{std::sin(a) * std::cos(b), std::cos(a), std::sin(a) * std::sin(b)}; };
            auto add = [&](Vector3 a, Vector3 b, Vector3 c) {
                pt::Triangle t;
                t.na = a; t.nb = b; t.nc = c;
                t.a = Vector3Scale(a, 10); t.b = Vector3Scale(b, 10); t.c = Vector3Scale(c, 10);
                tris.push_back(t);
            };
            for (int i = 0; i < N; i++)
                for (int j = 0; j < M; j++) {
                    if (i > 0) add(at(i, j), at(i, j + 1), at(i + 1, j));
                    if (i < N - 1) add(at(i, j + 1), at(i + 1, j + 1), at(i + 1, j));
                }
            auto shapes = std::make_shared<const pt::Shapes>(tris, std::vector<pt::Body>(1), std::vector<pt::SharpEdge>());
            auto around = rnd::makeAround(0, 52, 0.5f);
            for (int i = 0; i < rnd::kMaterialCount && !g.ballsQuit; i++) {
                auto sc = std::make_shared<pt::Scene>();
                sc->shapes = shapes;
                pt::Look l;
                l.material = rnd::material(i);
                l.base = rnd::linear(l.material.base);
                l.second = rnd::linear(l.material.second);
                sc->looks = {l};
                sc->around = around;
                sc->turn = 62;
                sc->floorY = -10.02f;
                sc->eye.pos = {0, 16, 52};
                sc->eye.forward = Vector3Normalize(Vector3Subtract({0, -0.6f, 0}, sc->eye.pos));
                sc->eye.height = 2 * std::tan(12.4f * DEG2RAD);
                pt::Tracer t;
                t.start(sc, kBall, kBall, 40, 0.015f);
                while (!t.done() && !g.ballsQuit) std::this_thread::sleep_for(std::chrono::milliseconds(2));
                t.stop();
                if (g.ballsQuit) return;
                const std::vector<Color> px = t.picture({around->exposure}, true);
                {
                    std::lock_guard<std::mutex> lock(g.ballLock);
                    for (int y = 0; y < kBall; y++) std::memcpy(&g.ballPx[(size_t)(i / kBallCols * kBall + y) * W + i % kBallCols * kBall], &px[(size_t)y * kBall], kBall * 4);
                }
                g.ballsMade++;
            }
            if (!g.ballsQuit) writePicture(path, g.ballPx, W, H);
        });
    }
    if (g.ballsShown < g.ballsMade) {
        g.ballsShown = g.ballsMade;
        std::lock_guard<std::mutex> lock(g.ballLock);
        showPixels(g.balls, g.ballPx, kBall * kBallCols, (int)(g.ballPx.size() / (kBall * kBallCols)));
    }
}

// ---------------------------------------------------------------------------
// Workspace
// ---------------------------------------------------------------------------
void App::enterRender(bool on) {
    if (on == m_renderWs) return;
    if (on) {
        if (m_drawingWs) enterDrawing(false);
        if (m_mode != Mode::Model) enterModel();
        m_renderWs = true;
        m_selectedFeature = -1;
        m_bodyPanel = false;
        m_renderPasses = 0;
        m_renderFaces.clear();
        m_renderBuilt = m_buildCount;
        if (m_build.empty) message("Render: there is no part yet. Make one in DESIGN, then come back.");
    } else {
        m_renderWs = false;
        m_renderSlider = -1;
        m_renderPlace = RenderPlace::None;
        m_orbit.setLens(45);
        if (m_rgpu) {  // a render that is saved goes on; the view has no more use for the processor
            m_rgpu->view.stop();
            m_rgpu->viewStarted = m_rgpu->tracedShown = false;
            m_rgpu->viewStamp = 0;
            m_rgpu->bigOpen = false;
        }
    }
}

// The face of the part under the mouse
bool App::renderPick(RenderPick& p) {
    if (!renderFacesReady()) return false;
    const TriangleHit hit = hitPart(m_build, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly());
    if (!hit) return false;
    const Triangle3& t = m_build.tris[hit.tri];
    p.body = bodyOfTri(m_build, hit.tri);
    p.face = m_rgpu->triFace[hit.tri];
    p.at = hit.point;
    p.ref = EdgeRef{};
    p.ref.a = Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3);
    p.ref.n1 = t.normal;
    return true;
}

void App::renderClick() {
    RenderPick p;
    if (m_renderPlace == RenderPlace::Focus) {
        const TriangleHit hit = hitPart(m_build, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly());
        if (!hit) { message("Click the part where it should be sharp"); return; }
        beginChange();
        m_doc.render.focus = Vector3Transform(hit.point, motionMatrix(hit.body));
        m_doc.render.focusSet = true;
        if (m_doc.render.blur <= 0) m_doc.render.blur = 40;
        m_renderPlace = RenderPlace::None;
        return;
    }
    if (m_renderPlace == RenderPlace::Decal) {
        if (!renderPick(p)) { message("Click the face the picture goes on"); return; }
        placeDecal(p);
        return;
    }
    if (m_renderTab == 1 && renderPick(p)) {  // the decal that was clicked, or one to drag
        const int d = decalAt(p.body, p.at);
        if (d >= 0) { m_decal = d; m_decalDrag = true; m_decalMoved = false; m_decalGrab = p.at; return; }
        m_decal = -1;
        return;
    }
    const bool add = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    if (m_renderPickFaces) {
        const bool any = renderPick(p);
        if (!add) m_renderFaces.clear();
        if (!any) return;
        auto same = std::find_if(m_renderFaces.begin(), m_renderFaces.end(), [&](const RenderPick& o) { return o.body == p.body && o.face == p.face; });
        if (same != m_renderFaces.end()) m_renderFaces.erase(same);
        else m_renderFaces.push_back(p);
        return;
    }
    const int b = pickBody();
    if (b < 0) { if (!add) m_selBodies.clear(); return; }
    if (add) { if (!m_selBodies.erase(b)) m_selBodies.insert(b); }
    else m_selBodies = {b};
    m_selectedBody = b;
}

void App::renderKeys() {
    if (IsKeyPressed(KEY_ESCAPE)) {
        if (m_rgpu && m_rgpu->bigOpen) m_rgpu->bigOpen = false;
        else if (m_renderPlace != RenderPlace::None) { m_renderPlace = RenderPlace::None; m_decalNew = {}; }
        else { m_selBodies.clear(); m_renderFaces.clear(); m_decal = -1; }
    }
    if (IsKeyPressed(KEY_F)) fitView();
    if (IsKeyPressed(KEY_F1)) m_keysPanel = !m_keysPanel;
    if (IsKeyPressed(KEY_ZERO) || IsKeyPressed(KEY_KP_0)) setStandardView(0, true);
    if (IsKeyPressed(KEY_ONE) || IsKeyPressed(KEY_KP_1)) setStandardView(1);
    if (IsKeyPressed(KEY_TWO) || IsKeyPressed(KEY_KP_2)) setStandardView(2);
    if (IsKeyPressed(KEY_THREE) || IsKeyPressed(KEY_KP_3)) setStandardView(3);
    if (IsKeyPressed(KEY_DELETE) && m_renderTab == 1 && m_decal >= 0) removeDecal(m_decal);
    if (IsKeyPressed(KEY_A)) showRenderTab(0);
    if (IsKeyPressed(KEY_R)) startRender();
}

// The material of a face or body, as it is saved. nullptr when a face has none of its own.
RenderFace* App::renderFaceOf(const RenderPick& p) {
    if (!renderFacesReady()) return nullptr;
    const std::vector<int>& now = m_rgpu->lookFace;
    for (size_t k = 0; k < m_doc.render.faces.size() && k < now.size(); k++)
        if (m_doc.render.faces[k].body == p.body && now[k] == p.face) return &m_doc.render.faces[k];
    return nullptr;
}

// Faces and decals are found by the build, so a new one needs that again (nothing in the part changes: it takes no time)
void App::renderFacesChanged() {
    rebuild();
    m_renderBuilt = m_buildCount;
    m_dirty = true;
}

void App::applyMaterial(int m) {
    if (m_renderPickFaces && !m_renderFaces.empty()) {
        applyMaterialTo(m, m_renderFaces, {});
        message(std::string(rnd::material(m).name) + " on " + (m_renderFaces.size() == 1 ? "the face" : std::to_string(m_renderFaces.size()) + " faces"));
        return;
    }
    if (m_renderPickFaces) { message("Pick a face first, or set Apply to back to Bodies"); return; }
    std::vector<int> bodies(m_selBodies.begin(), m_selBodies.end());
    if (bodies.empty()) bodies = m_build.bodyIds;
    applyMaterialTo(m, {}, bodies);
    std::string who = m_selBodies.empty() ? "every body" : bodies.size() == 1 ? m_doc.bodyName(bodies[0]) : std::to_string(bodies.size()) + " bodies";
    message(std::string(rnd::material(m).name) + " on " + who);
}

void App::applyMaterialTo(int m, const std::vector<RenderPick>& faces, const std::vector<int>& bodies) {
    beginChange();
    for (int b : bodies) {
        if (m == rnd::kDefaultMaterial) m_doc.render.materials.erase(b);
        else m_doc.render.materials[b] = m;
        m_doc.render.tweaks.erase(b);
    }
    ownRenderFaces(faces);
    for (const RenderPick& p : faces)
        if (RenderFace* f = renderFaceOf(p)) { f->material = m; f->tweak = {}; }
    m_dirty = true;
}

// Faces get a material of their own: at first the one their body has. True when that is new for one of them.
bool App::ownRenderFaces(const std::vector<RenderPick>& faces) {
    std::vector<RenderFace> fresh;
    RenderScene& s = m_doc.render;
    for (const RenderPick& p : faces) {
        if (renderFaceOf(p)) continue;
        RenderFace f;
        f.face = p.ref;
        f.body = p.body;
        if (auto m = s.materials.find(p.body); m != s.materials.end()) f.material = m->second;
        if (auto t = s.tweaks.find(p.body); t != s.tweaks.end()) f.tweak = t->second;
        fresh.push_back(f);
    }
    if (fresh.empty()) return false;
    s.faces.insert(s.faces.end(), fresh.begin(), fresh.end());
    renderFacesChanged();
    return true;
}

void App::dropRenderFaces(const std::vector<RenderPick>& faces) {
    std::set<const RenderFace*> gone;
    for (const RenderPick& p : faces) if (const RenderFace* f = renderFaceOf(p)) gone.insert(f);
    std::vector<RenderFace> left;
    for (const RenderFace& f : m_doc.render.faces) if (!gone.count(&f)) left.push_back(f);
    m_doc.render.faces.swap(left);
    renderFacesChanged();
}

// A ball dragged out of the library and let go over the part
void App::dropMaterial(int m) {
    RenderPick p;
    if (!renderPick(p)) return;
    if (m_renderPickFaces) applyMaterialTo(m, {p}, {});
    else applyMaterialTo(m, {}, {p.body});
    message(std::string(rnd::material(m).name) + " on " + (m_renderPickFaces ? "a face of " : "") + m_doc.bodyName(p.body));
}

// ---- decals ----
void App::addDecal(const std::string& given) {
    if (m_build.empty) { message("Make a part first"); return; }
    const std::string path = given.empty() ? openFileDialog("Pictures", "png;*.jpg;*.jpeg;*.bmp") : given;
    if (path.empty()) return;
    std::string bytes;
    if (!lib::readFile(path, bytes)) { message("Could not open " + path); return; }
    std::string ext = std::filesystem::u8path(path).extension().u8string();
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    Image img = LoadImageFromMemory(ext.c_str(), (const unsigned char*)bytes.data(), (int)bytes.size());
    if (!img.data) { message("That picture can't be read. PNG, JPG and BMP work"); return; }
    UnloadImage(img);
    m_decalNew = {};
    m_decalNew.name = lib::stem(path);
    m_decalNew.ext = ext;
    m_decalNew.data = toBase64(bytes);
    m_renderPlace = RenderPlace::Decal;
    showRenderTab(1);
}

void App::placeDecal(const RenderPick& p) {
    beginChange();
    m_renderPlace = RenderPlace::None;
    RenderDecal d = m_decalNew;
    m_decalNew = {};
    d.face = p.ref;
    d.body = p.body;
    // as big as fits on the face: half of its smaller side
    Vector3 r, u;
    decalFrame(p.ref.n1, 0, r, u);
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (size_t k = 0; k < m_build.tris.size() && k < m_rgpu->triFace.size(); k++) {
        if (m_rgpu->triFace[k] != p.face) continue;
        for (Vector3 v : {m_build.tris[k].a, m_build.tris[k].b, m_build.tris[k].c}) {
            const float q[2] = {Vector3DotProduct(v, r), Vector3DotProduct(v, u)};
            for (int i = 0; i < 2; i++) { lo[i] = std::min(lo[i], q[i]); hi[i] = std::max(hi[i], q[i]); }
        }
    }
    d.width = std::max(1.0f, std::round(std::min(hi[0] - lo[0], hi[1] - lo[1]) * 0.5f));
    m_doc.render.decals.push_back(d);
    m_decal = (int)m_doc.render.decals.size() - 1;
    renderFacesChanged();
    const BuildResult::LookFace& at = m_build.lookFaces.back();
    if (!at.found) { message("That face can't hold a picture"); removeDecal(m_decal); return; }
    const Vector3 off = Vector3Subtract(p.at, at.middle);
    decalFrame(at.normal, 0, r, u);
    m_doc.render.decals.back().move = {std::round(Vector3DotProduct(off, r) * 10) / 10, std::round(Vector3DotProduct(off, u) * 10) / 10};
}

void App::removeDecal(int i) {
    if (i < 0 || i >= (int)m_doc.render.decals.size()) return;
    beginChange();
    m_doc.render.decals.erase(m_doc.render.decals.begin() + i);
    m_decal = -1;
    renderFacesChanged();
}

int App::decalAt(int body, Vector3 p) const {
    for (size_t k = m_rgpu->decals.size(); k-- > 0;) {  // the one put on last is on top
        const DecalSpot& d = m_rgpu->decals[k];
        const Vector3 off = Vector3Subtract(p, d.at);
        if (d.body == body && std::fabs(Vector3DotProduct(off, d.right)) < d.w / 2 && std::fabs(Vector3DotProduct(off, d.up)) < d.h / 2 && std::fabs(Vector3DotProduct(off, d.out)) < d.depth) return d.index;
    }
    return -1;
}

// The picked decal follows the mouse over its face
void App::dragDecal() {
    if (!m_decalDrag) return;
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) || m_decal < 0) { m_decalDrag = false; return; }
    for (const DecalSpot& d : m_rgpu->decals) {
        if (d.index != m_decal) continue;
        const Matrix back = MatrixInvert(motionMatrix(d.body));
        Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
        const Vector3 o = Vector3Transform(ray.position, back), to = Vector3Subtract(Vector3Transform(Vector3Add(ray.position, ray.direction), back), o);
        const float across = Vector3DotProduct(to, d.out);
        if (std::fabs(across) < 0.05f) return;
        const Vector3 p = Vector3Add(o, Vector3Scale(to, Vector3DotProduct(Vector3Subtract(m_decalGrab, o), d.out) / across));
        const Vector3 by = Vector3Subtract(p, m_decalGrab);
        Vector3 r, u;
        decalFrame(d.out, 0, r, u);
        if (!m_decalMoved && Vector3Length(by) < 0.4f) return;
        if (!m_decalMoved) { beginChange(); m_decalMoved = true; }
        Vector2& m = m_doc.render.decals[m_decal].move;
        m.x += Vector3DotProduct(by, r);
        m.y += Vector3DotProduct(by, u);
        m_decalGrab = p;
        return;
    }
}

// ---- own surroundings ----
void App::loadSurroundings(const std::string& given) {
    const std::string path = given.empty() ? openFileDialog("HDR picture", "hdr") : given;
    if (path.empty()) return;
    std::string bytes, error;
    rnd::Picture p;
    if (!lib::readFile(path, bytes)) { message("Could not open " + path); return; }
    if (!rnd::readHdr(bytes, p, error)) { message(error); return; }
    // the design keeps a small copy, so it looks the same on another computer
    while (p.w > 1100) {
        rnd::Picture half;
        half.w = p.w / 2; half.h = p.h / 2;
        half.px.resize((size_t)half.w * half.h);
        for (int y = 0; y < half.h; y++)
            for (int x = 0; x < half.w; x++) {
                const Vector3* a = &p.px[(size_t)y * 2 * p.w + x * 2];
                half.px[(size_t)y * half.w + x] = Vector3Scale(Vector3Add(Vector3Add(a[0], a[1]), Vector3Add(a[p.w], a[p.w + 1])), 0.25f);
            }
        p = std::move(half);
    }
    const std::string small = rnd::writeHdr(p);
    int size = 0;
    unsigned char* packed = CompressData((const unsigned char*)small.data(), (int)small.size(), &size);
    if (!packed) { message("Could not keep that picture"); return; }
    beginChange();
    m_doc.render.ownName = lib::stem(path);
    m_doc.render.ownData = toBase64(std::string((const char*)packed, size));
    m_doc.render.env = rnd::kEnvFile;
    MemFree(packed);
    message("Light from " + m_doc.render.ownName);
}

// The whole frame of the RENDER workspace (instead of draw()'s 3D view)
void App::drawRenderWorkspace() {
    ensureRenderGpu();
    if (m_renderBuilt != m_buildCount) {  // undo, or another design: the numbers of the faces are others
        m_renderBuilt = m_buildCount;
        m_renderFaces.clear();
        m_decalDrag = false;
        if (m_rgpu->shown >= 0 || !m_rgpu->big.active() || m_rgpu->big.done()) m_rgpu->bigOpen = false;
    }
    if (m_decal >= (int)m_doc.render.decals.size()) m_decal = -1;
    makeMaterialPreviews();
    watchRender();
    if (!m_build.empty) {
        dragDecal();
        renderViewPasses();
    }
    if (!m_screenshot.empty()) { waitForRender(); makeMaterialPreviews(); }
    BeginDrawing();
    ClearBackground(col::bgTop);
    if (!m_build.empty) showRenderView();
    ui::beginUiSpace();
    if (m_build.empty) DrawRectangleGradientV(0, kToolbarH, ui::screenWi(), ui::screenHi() - kToolbarH - kStatusH, col::bgTop, col::bgBottom);
    // the shape of the picture that Render makes: outside it slightly dimmed
    if (!m_rgpu->bigOpen) {
        int pw, ph;
        rnd::sizeOf(m_doc.render.size, GetScreenWidth(), GetScreenHeight(), pw, ph, m_doc.render.ownW, m_doc.render.ownH);
        float W = ui::screenW(), H = ui::screenH();
        float a = (float)pw / ph, va = W / H;
        Color dim = {0, 0, 0, 90};
        // (the camera keeps its height: a wider picture just shows more at the sides, a narrower one less)
        if (a < va - 0.01f) {
            float w = H * a, x = (W - w) / 2;
            DrawRectangle(0, 0, (int)x, (int)H, dim);
            DrawRectangle((int)(x + w), 0, (int)(W - x - w + 1), (int)H, dim);
            DrawRectangleLinesEx({x, 0, w, H}, 1, Fade(WHITE, 0.35f));
        }
    }
    drawRenderWindow();
    drawRenderPanel();
    drawToolbar();
    drawStatus();
    drawKeysPanel();
    drawSettingsPanel();
    drawHistoryPanel();
    drawMenu();
    drawTooltip();
    drawModal();
    desk::endFrame();
}
