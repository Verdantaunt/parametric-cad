// RENDER workspace: the part as a nice picture. Materials (plastic, metals, wood, glass...), light
// from an environment that also shows in reflections, soft shadows, a floor that catches the shadow
// and can reflect the part, and big PNG pictures.
//
// How a picture is made (all on the graphics card, raylib + GLSL 330):
//   1. a shadow map: the part seen from the key light (depth only)
//   2. a ground map: the part seen from under the floor, for the soft dark patch where it stands
//   3. the scene: backdrop, the part mirrored in the floor, the floor, the part, then glass
//   4. steps 1-3 are repeated with the light moved a little inside its area and the camera moved
//      less than a pixel, and the results averaged: soft shadows and smooth edges. In the view
//      this keeps going while nothing moves ("in-canvas render"); a PNG does all passes at once.
// The material library and the saved scene settings are in Render.h / Document.h.

#include "App.h"
#include "Desktop.h"
#include "FileDialog.h"
#include "Render.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace ui;

namespace {

constexpr float kRenderPanelW = 300;  // the settings panel docked on the right
constexpr int   kViewShadowSize = 2048, kPictureShadowSize = 4096, kGroundSize = 512;
constexpr int   kShadowSlot = 14, kGroundSlot = 15;  // texture units, clear of raylib's material maps

const char* kRenderVS = R"(
#version 330
in vec3 vertexPosition;
in vec3 vertexNormal;
uniform mat4 mvp;
uniform mat4 matModel;
out vec3 fragPos;
out vec3 fragNormal;
out vec3 objPos;
void main() {
    fragPos = vec3(matModel * vec4(vertexPosition, 1.0));
    fragNormal = mat3(matModel) * vertexNormal;   // turns, moves and the floor mirror: no scaling
    objPos = vertexPosition;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

const char* kRenderFS = R"(
#version 330
in vec3 fragPos;
in vec3 fragNormal;
in vec3 objPos;
out vec4 finalColor;

uniform int   kind;        // 0 part, 1 floor, 2 backdrop, 3 glass, 4 part mirrored in the floor
uniform vec3  viewPos;
uniform vec3  baseCol;     // linear colour
uniform float metal, rough, coat;
uniform int   pattern;     // 1 wood, 2 brushed, 3 print layers, 4 glass
uniform float highlight;   // picked bodies get a blue tint in the view

uniform int   env;
uniform vec3  keyDir;      // towards the key light (sun / main softbox)
uniform vec3  keyCol;
uniform float keyGain, keySize;
uniform vec3  zenithCol, horizonCol, groundCol;
uniform float exposure;
uniform int   plainBack, floorOn;
uniform float floorY, sceneR;
uniform float reflectAmt, mirrorFade;

uniform sampler2D shadowMap;
uniform mat4  lightVP;
uniform int   shadowOn;
uniform float shadowTexel, pcfRadius, shadowBias;
uniform sampler2D groundMap;
uniform mat4  groundVP;
uniform vec3  groundInfo;  // near, far, camera height under the floor
uniform float groundSpan;  // width of the ground map in mm
uniform float seed;

const float PI = 3.14159265;
const vec2 disk[16] = vec2[](
    vec2(-0.942, -0.399), vec2(0.946, -0.769), vec2(-0.094, -0.929), vec2(0.345, 0.294),
    vec2(-0.916, 0.458), vec2(-0.815, -0.879), vec2(-0.383, 0.277), vec2(0.975, 0.756),
    vec2(0.443, -0.975), vec2(0.537, -0.474), vec2(-0.265, -0.419), vec2(0.792, 0.191),
    vec2(-0.242, 0.997), vec2(-0.814, 0.914), vec2(0.200, 0.786), vec2(0.144, 0.141));

float hash(vec3 p) {
    p = fract(p * 0.3183099 + vec3(0.1, 0.2, 0.3));
    p *= 17.0;
    return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}
float noise(vec3 x) {
    vec3 i = floor(x), f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}

// A round soft light seen in direction d: 1 inside, fading out at the edge; rough surfaces see it
// blurred and bigger but dimmer, so the light it gives stays about the same.
float lobe(vec3 d, vec3 c, float size, float r) {
    float a = acos(clamp(dot(d, c), -1.0, 1.0));
    float blur = size * 0.3 + r * r * 1.8;
    float e = 1.0 - smoothstep(max(size - blur * 0.5, 0.0), size + blur, a);
    float w = size + blur * 0.6;
    return e * (size * size) / (w * w);
}

// The other lights of each environment, placed round the key light so turning it turns them all.
vec3 kh, ks;   // key light direction flat on the floor, and sideways from it
void lightFrame() {
    kh = normalize(vec3(keyDir.x, 0.0, keyDir.z) + vec3(1e-4, 0.0, 0.0));
    ks = cross(vec3(0.0, 1.0, 0.0), kh);
}
struct Lamp { vec3 dir; float size; vec3 col; };
int lamps(out Lamp l[3]) {
    if (env == 0) {         // studio: big light above, cool fill opposite, strip behind
        l[0] = Lamp(vec3(0.0, 1.0, 0.0), 0.55, vec3(1.3));
        l[1] = Lamp(normalize(-kh + ks * 0.4 + vec3(0.0, 0.35, 0.0)), 0.5, vec3(1.0, 1.06, 1.15));
        l[2] = Lamp(normalize(-kh * 0.4 - ks + vec3(0.0, 0.9, 0.0)), 0.22, vec3(2.5));
        return 3;
    }
    if (env == 2) {         // dark studio: a rim light behind and a faint one above
        l[0] = Lamp(normalize(-kh + ks * 0.8 + vec3(0.0, 0.5, 0.0)), 0.2, vec3(7.0));
        l[1] = Lamp(vec3(0.0, 1.0, 0.0), 0.5, vec3(0.45));
        return 2;
    }
    if (env == 3) {         // white: soft fill all round
        l[0] = Lamp(normalize(-kh + vec3(0.0, 0.6, 0.0)), 0.7, vec3(0.8));
        return 1;
    }
    return 0;               // outdoor: the sky and the sun are enough
}

// What lies under the horizon: the floor, fading into the horizon far away.
vec3 groundAt(vec3 d) {
    float fog = smoothstep(0.0, 0.3, -d.y);
    return mix(horizonCol, groundCol, fog);
}
vec3 skyAt(vec3 d, float r) {
    float soft = 0.04 + r * 0.6;
    vec3 sky = mix(horizonCol, zenithCol, smoothstep(0.0, 0.9, max(d.y, 0.0)));
    return mix(groundAt(d), sky, smoothstep(-soft, soft, d.y));
}
vec3 lampsAt(vec3 d, float r) {
    Lamp l[3];
    int n = lamps(l);
    vec3 c = vec3(0.0);
    for (int i = 0; i < n; i++) c += l[i].col * lobe(d, l[i].dir, l[i].size, r);
    return c;
}
// light falling on a surface facing n from the sky and the lamps (not the key light)
vec3 ambientAt(vec3 n) {
    Lamp l[3];
    int cnt = lamps(l);
    vec3 c = skyAt(n, 1.0) * 0.6;
    for (int i = 0; i < cnt; i++) c += l[i].col * l[i].size * l[i].size * max(dot(n, l[i].dir), 0.0);
    return c;
}
vec3 keyAt(vec3 d, float r) { return keyCol * keyGain * lobe(d, keyDir, keySize, r); }
vec3 keyLight() { return keyCol * keyGain * keySize * keySize; }   // light from the key on a surface facing it

float shadowAt(vec3 p, vec3 n) {
    if (shadowOn == 0) return 1.0;
    vec3 q = p + n * shadowBias;    // a little off the surface: no shadow speckles
    vec4 ls = lightVP * vec4(q, 1.0);
    vec3 s = ls.xyz / ls.w * 0.5 + 0.5;
    if (s.x <= 0.0 || s.x >= 1.0 || s.y <= 0.0 || s.y >= 1.0 || s.z >= 1.0) return 1.0;
    float a = hash(vec3(gl_FragCoord.xy, seed)) * 6.2831853;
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
    float a = hash(vec3(gl_FragCoord.xy, seed + 3.0)) * 6.2831853;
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
    return 1.0 - 0.85 * occ / wsum;
}

vec2 envBRDF(float r, float nv) {   // Karis' fit of the split-sum lookup table
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 rr = r * c0 + c1;
    float a004 = min(rr.x * rr.x, exp2(-9.28 * nv)) * rr.x + rr.y;
    return vec2(-1.04, 1.04) * a004 + rr.zw;
}

vec3 tonemap(vec3 c) {
    c *= exposure;
    c = (c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14);
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2));
}

vec3 shadePart(vec3 p, vec3 n, vec3 v, float sh) {
    vec3 albedo = baseCol;
    float r = rough;
    if (pattern == 1) {         // wood: growth rings across the long way (x), fine grain along it
        vec3 q = objPos * 0.08;
        float rr = length(q.yz + vec2(noise(q * vec3(0.3, 1.0, 1.0)), noise(q * vec3(0.3, 1.0, 1.0) + 7.0)) * 1.2);
        float ring = fract(rr * 3.0 + noise(q * vec3(0.2, 4.0, 4.0)) * 0.25);
        float late = smoothstep(0.55, 0.95, ring);
        float grain = noise(objPos * vec3(0.15, 6.0, 6.0));
        albedo = mix(albedo, albedo * vec3(0.55, 0.45, 0.38), late * 0.8 + grain * 0.2);
        r += late * 0.1;
    } else if (pattern == 2) {  // brushed: fine lines along x
        float streak = noise(vec3(objPos.x * 0.05, objPos.y * 30.0, objPos.z * 30.0));
        r *= 0.75 + 0.5 * streak;
        albedo *= 0.94 + 0.1 * streak;
    } else if (pattern == 3) {  // 3D print: 0.2 mm layers up from the floor
        float phase = (p.y - floorY) / 0.2;
        float amp = 0.45 * clamp(1.0 - fwidth(phase) * 0.8, 0.0, 1.0);
        n = normalize(n + vec3(0.0, sin(phase * 6.2831853) * amp * (1.0 - abs(n.y)), 0.0));
    }
    vec3 R = reflect(-v, n);
    float nv = max(dot(n, v), 1e-3);
    float nl = max(dot(n, keyDir), 0.0);
    vec3 F0 = mix(vec3(0.04), albedo, metal);
    vec2 ab = envBRDF(r, nv);
    vec3 spec = F0 * ab.x + ab.y;
    // reflections that point into the floor see the floor; the key light's reflection is shadowed too
    vec3 reflected = skyAt(R, r) + lampsAt(R, r) + keyAt(R, r) * mix(1.0, sh, 0.9);
    vec3 diffuse = ambientAt(n) + keyLight() * nl * sh;
    vec3 c = diffuse * albedo * (1.0 - metal) * (1.0 - spec.g * 0.5) + reflected * spec;
    if (coat > 0.0) {           // clear coat: a sharp reflection on top
        float Fc = 0.04 + 0.96 * pow(1.0 - nv, 5.0);
        vec3 cl = skyAt(R, 0.04) + lampsAt(R, 0.04) + keyAt(R, 0.04) * sh;
        c = c * (1.0 - coat * Fc) + cl * Fc * coat;
    }
    return mix(c, vec3(0.2, 0.45, 1.0) * (0.3 + diffuse * 0.4), highlight * 0.3);
}

void main() {
    lightFrame();
    vec3 v = normalize(viewPos - fragPos);
    if (kind == 2) {            // backdrop, all round the camera
        vec3 d = -v;
        vec3 c;
        if (floorOn == 1 && d.y < 0.0) c = groundAt(d);
        else if (plainBack == 1) c = mix(horizonCol, mix(horizonCol, zenithCol, 0.5), smoothstep(0.0, 1.0, max(d.y, 0.0)));
        else c = skyAt(d, 0.2) + lampsAt(d, 0.2) + keyAt(d, 0.05);
        finalColor = vec4(tonemap(c), 1.0);
        return;
    }
    vec3 n = normalize(fragNormal);
    if (kind == 1) {            // floor: the colour under the horizon, darker in shadow and where the part stands
        vec3 d = -v;
        float sh = shadowAt(fragPos, vec3(0.0, 1.0, 0.0));
        float amb = dot(ambientAt(vec3(0.0, 1.0, 0.0)), vec3(0.3, 0.5, 0.2));
        float kd = dot(keyLight(), vec3(0.3, 0.5, 0.2)) * max(keyDir.y, 0.0);
        float shade = (amb + kd * sh) / max(amb + kd, 1e-4) * groundShade(fragPos);
        float fres = 0.3 + 0.7 * pow(1.0 - max(v.y, 0.0), 4.0);
        finalColor = vec4(tonemap(groundAt(d) * shade), 1.0 - reflectAmt * fres);
        return;
    }
    if (kind == 3) {            // glass: reflections on top of what is behind it
        if (!gl_FrontFacing) n = -n;
        float nv = max(dot(n, v), 1e-3);
        float F = 0.04 + 0.96 * pow(1.0 - nv, 5.0);
        vec3 R = reflect(-v, n);
        float sh = shadowAt(fragPos, n);
        vec3 refl = skyAt(R, rough) + lampsAt(R, rough) + keyAt(R, rough) * sh;
        float a = clamp(F + 0.1, 0.0, 1.0);
        finalColor = vec4(tonemap(refl * F) + baseCol * 0.04, a);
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

// Linear light from an sRGB colour
Vector3 linear(Color c) {
    auto f = [](unsigned char v) { return std::pow(v / 255.0f, 2.2f); };
    return {f(c.r), f(c.g), f(c.b)};
}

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
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}
template <class T> void hashIn(uint64_t& h, const T& v) { h = mixHash(h, &v, sizeof(T)); }

}  // namespace

// One thing to draw: a body (or the preview ball) with its material
struct RenderItem {
    Model  model{};
    Matrix xf = MatrixIdentity();
    int    material = rnd::kDefaultMaterial;
    Color  colour{200, 200, 200, 255};
    float  highlight = 0;
};

struct App::RenderGpu {
    Shader shade{}, depth{}, resolve{};
    struct {
        int kind, viewPos, baseCol, metal, rough, coat, pattern, highlight, env, keyDir, keyCol, keyGain, keySize,
            zenith, horizon, ground, exposure, plainBack, floorOn, floorY, sceneR, reflectAmt, mirrorFade, shadowMap,
            lightVP, shadowOn, shadowTexel, pcfRadius, shadowBias, groundMap, groundVP, groundInfo, groundSpan, seed;
    } loc{};
    int    invCountLoc = -1;
    Model  floor{}, sky{}, ball{};
    RenderTexture2D shadow{}, ground{};
    int    shadowSize = 0;
    Matrix lightVP = MatrixIdentity(), groundVP = MatrixIdentity();
    Vector3 groundInfo{};
    float  groundSpan = 1;
    float  shadowWorld = 1;   // mm per shadow map texel
    // what is drawn (filled by App::fillRenderItems)
    std::vector<RenderItem> items;
    Vector3 lo{-10, 0, -10}, hi{10, 10, 10};
    RenderScene scene;
    bool   useFloor = true, useShadows = true;
    // the view: passes added up in a float texture while nothing moves
    RenderTexture2D sample{}, acc{};
    int    viewW = 0, viewH = 0;
    int    passes = 0;
    uint64_t viewStamp = 0, sceneStamp = 0, shadowStamp = 0, groundStamp = 0;
    // material library balls
    RenderTexture2D previews[rnd::kMaterialCount]{};
    bool   havePreviews = false;

    Vector3 centre() const { return Vector3Scale(Vector3Add(lo, hi), 0.5f); }
    float   radius() const { return std::max(1.0f, Vector3Distance(lo, hi) / 2); }
};

void App::RenderGpuFree::operator()(RenderGpu* g) const {
    if (!g) return;
    UnloadShader(g->shade);
    UnloadShader(g->depth);
    UnloadShader(g->resolve);
    UnloadModel(g->floor);
    UnloadModel(g->sky);
    UnloadModel(g->ball);
    unloadTarget(g->shadow, true);
    unloadTarget(g->ground, true);
    unloadTarget(g->sample);
    unloadTarget(g->acc);
    for (RenderTexture2D& p : g->previews) unloadTarget(p);
    delete g;
}

namespace {

Vector3 keyDirection(const RenderScene& s) {
    float t = s.lightTurn * DEG2RAD, h = std::clamp(s.lightHeight, 3.0f, 89.0f) * DEG2RAD;
    return Vector3Normalize({std::cos(h) * std::sin(t), std::sin(h), std::cos(h) * std::cos(t)});
}

// The light of each environment (linear values; tone mapping makes them a picture)
struct EnvLight { Vector3 zenith, horizon, ground, key; float gain, size, exposure; };
EnvLight envLight(int env) {
    switch (env) {
    case 1: return {{0.20f, 0.38f, 0.80f}, {0.78f, 0.86f, 0.98f}, {0.34f, 0.32f, 0.29f}, {1.0f, 0.93f, 0.82f}, 6000, 0.02f, 0.85f};
    case 2: return {{0.025f, 0.025f, 0.03f}, {0.012f, 0.012f, 0.014f}, {0.02f, 0.02f, 0.022f}, {1.0f, 0.97f, 0.94f}, 18, 0.22f, 1.1f};
    case 3: return {{1.0f, 1.0f, 1.0f}, {0.95f, 0.95f, 0.95f}, {0.92f, 0.92f, 0.92f}, {1.0f, 0.98f, 0.95f}, 4, 0.6f, 0.75f};
    default: return {{0.55f, 0.56f, 0.58f}, {0.33f, 0.33f, 0.34f}, {0.36f, 0.36f, 0.37f}, {1.0f, 0.96f, 0.90f}, 34, 0.30f, 0.9f};
    }
}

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

// Depth of the scene seen from a camera, into a depth target
void depthPass(App::RenderGpu& g, RenderTexture2D& target, const Camera3D& cam, float nearP, float farP, Matrix& vpOut) {
    rlSetClipPlanes(nearP, farP);
    BeginTextureMode(target);
    ClearBackground(WHITE);
    BeginMode3D(cam);
    vpOut = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
    rlDisableBackfaceCulling();
    for (const RenderItem& it : g.items)
        if (rnd::material(it.material).pattern != 4) drawWith(it.model, g.depth, it.xf);  // glass lets light through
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
    float span = R * 2.0f * (g.useFloor ? std::min(3.0f, 1.0f + 0.6f / std::max(0.2f, lightDir.y)) : 1.05f);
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

// Everything in one pass, into whatever target is bound (W x H pixels)
void scenePass(App::RenderGpu& g, const Camera3D& cam, int W, int H, int pass, bool view) {
    const RenderScene& s = g.scene;
    Shader sh = g.shade;
    const auto& L = g.loc;
    EnvLight el = envLight(s.env);
    Vector3 c = g.centre();
    float R = g.radius();
    float floorY = g.lo.y - R * 0.002f;

    // shared uniforms
    setV(sh, L.viewPos, cam.position);
    setI(sh, L.env, s.env);
    setV(sh, L.keyDir, keyDirection(s));
    setV(sh, L.keyCol, el.key);
    setF(sh, L.keyGain, el.gain);
    setF(sh, L.keySize, el.size);
    setV(sh, L.zenith, el.zenith);
    setV(sh, L.horizon, el.horizon);
    setV(sh, L.ground, el.ground);
    setF(sh, L.exposure, el.exposure * s.brightness);
    setI(sh, L.plainBack, s.plainBack ? 1 : 0);
    setI(sh, L.floorOn, g.useFloor ? 1 : 0);
    setF(sh, L.floorY, floorY);
    setF(sh, L.sceneR, R);
    SetShaderValueMatrix(sh, L.lightVP, g.lightVP);
    SetShaderValueMatrix(sh, L.groundVP, g.groundVP);
    setV(sh, L.groundInfo, g.groundInfo);
    setF(sh, L.groundSpan, g.groundSpan);
    setI(sh, L.shadowOn, g.useShadows ? 1 : 0);
    setF(sh, L.shadowTexel, 1.0f / std::max(1, g.shadowSize));
    // pass 0 alone: a wide blur stands in for the soft light; later passes move the light instead
    float soft = std::clamp(s.softness, 0.0f, 1.0f);
    float pcf = pass == 0 ? std::clamp(1.5f + soft * 0.12f * R / g.shadowWorld * 0.35f, 1.5f, 14.0f) : 1.5f + soft * 2.5f;
    setF(sh, L.pcfRadius, pcf);
    setF(sh, L.shadowBias, g.shadowWorld * 1.5f);
    setF(sh, L.seed, (float)(pass % 97) + 0.5f);
    setI(sh, L.shadowMap, kShadowSlot);
    setI(sh, L.groundMap, kGroundSlot);
    rlActiveTextureSlot(kShadowSlot);
    rlEnableTexture(g.shadow.depth.id);
    rlActiveTextureSlot(kGroundSlot);
    rlEnableTexture(g.ground.depth.id);
    rlActiveTextureSlot(0);

    BeginMode3D(cam);
    if (pass > 0) {
        Vector2 j = r2(pass, 0.37f);
        jitterProjection((j.x - 0.5f) * 2.0f / W, (j.y - 0.5f) * 2.0f / H);
    }
    auto setMaterial = [&](const RenderItem& it) {
        const rnd::Material& m = rnd::material(it.material);
        setV(sh, L.baseCol, linear(it.colour));
        setF(sh, L.metal, m.metal);
        setF(sh, L.rough, m.rough);
        setF(sh, L.coat, m.coat);
        setI(sh, L.pattern, m.pattern);
        setF(sh, L.highlight, view ? it.highlight : 0.0f);
    };

    // 1. backdrop: a big box round the camera
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    setI(sh, L.kind, 2);
    drawWith(g.sky, sh, MatrixTranslate(cam.position.x, cam.position.y, cam.position.z));
    rlEnableBackfaceCulling();
    rlEnableDepthMask();
    rlEnableDepthTest();

    // 2. the part mirrored in the floor
    float reflectAmt = 0, fade = 1;
    if (g.useFloor && s.reflect > 0) {
        reflectAmt = s.reflect == 1 ? 0.3f : 0.7f;
        fade = s.reflect == 1 ? R * 0.35f : R * 2.0f;
        setF(sh, L.mirrorFade, fade);
        setI(sh, L.kind, 4);
        Matrix mirror = MatrixMultiply(MatrixMultiply(MatrixTranslate(0, -floorY, 0), MatrixScale(1, -1, 1)), MatrixTranslate(0, floorY, 0));
        rlSetCullFace(RL_CULL_FACE_FRONT);  // the mirror turns the triangles inside out
        for (const RenderItem& it : g.items) {
            if (rnd::material(it.material).pattern == 4) continue;
            setMaterial(it);
            drawWith(it.model, sh, MatrixMultiply(it.xf, mirror));
        }
        rlSetCullFace(RL_CULL_FACE_BACK);
    }

    // 3. the floor
    if (g.useFloor) {
        setI(sh, L.kind, 1);
        setF(sh, L.reflectAmt, reflectAmt);
        drawWith(g.floor, sh, MatrixMultiply(MatrixScale(R * 30, 1, R * 30), MatrixTranslate(c.x, floorY, c.z)));
    }

    // 4. the part
    setI(sh, L.kind, 0);
    for (const RenderItem& it : g.items) {
        if (rnd::material(it.material).pattern == 4) continue;
        setMaterial(it);
        drawWith(it.model, sh, it.xf);
    }

    // 5. glass last, on top of what is behind it
    bool anyGlass = false;
    for (const RenderItem& it : g.items) anyGlass |= rnd::material(it.material).pattern == 4;
    if (anyGlass) {
        rlDrawRenderBatchActive();
        rlSetBlendFactors(RL_ONE, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD);
        BeginBlendMode(BLEND_CUSTOM);
        rlDisableDepthMask();
        rlDisableBackfaceCulling();
        setI(sh, L.kind, 3);
        for (const RenderItem& it : g.items) {
            if (rnd::material(it.material).pattern != 4) continue;
            setMaterial(it);
            drawWith(it.model, sh, it.xf);
        }
        rlEnableBackfaceCulling();
        rlEnableDepthMask();
        EndBlendMode();
    }
    EndMode3D();
    rlActiveTextureSlot(kShadowSlot);
    rlDisableTexture();
    rlActiveTextureSlot(kGroundSlot);
    rlDisableTexture();
    rlActiveTextureSlot(0);
}

// The light for pass k: pass 0 straight from the light, later ones from points spread over its area
Vector3 passLight(const RenderScene& s, int pass) {
    Vector3 L = keyDirection(s);
    if (pass == 0) return L;
    float area = 0.01f + std::clamp(s.softness, 0.0f, 1.0f) * 0.22f;  // radius of the light, radians
    Vector2 u = r2(pass, 0.11f);
    float rr = std::sqrt(u.x) * area, a = u.y * 6.2831853f;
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

}  // namespace

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------
void App::ensureRenderGpu() {
    if (m_rgpu) return;
    m_rgpu.reset(new RenderGpu());
    RenderGpu& g = *m_rgpu;
    g.shade = LoadShaderFromMemory(kRenderVS, kRenderFS);
    g.depth = LoadShaderFromMemory(kDepthVS, kDepthFS);
    g.resolve = LoadShaderFromMemory(nullptr, kResolveFS);
    g.invCountLoc = GetShaderLocation(g.resolve, "invCount");
    auto L = [&](const char* n) { return GetShaderLocation(g.shade, n); };
    auto& l = g.loc;
    l.kind = L("kind"); l.viewPos = L("viewPos"); l.baseCol = L("baseCol"); l.metal = L("metal"); l.rough = L("rough");
    l.coat = L("coat"); l.pattern = L("pattern"); l.highlight = L("highlight"); l.env = L("env"); l.keyDir = L("keyDir");
    l.keyCol = L("keyCol"); l.keyGain = L("keyGain"); l.keySize = L("keySize"); l.zenith = L("zenithCol");
    l.horizon = L("horizonCol"); l.ground = L("groundCol"); l.exposure = L("exposure"); l.plainBack = L("plainBack");
    l.floorOn = L("floorOn"); l.floorY = L("floorY"); l.sceneR = L("sceneR"); l.reflectAmt = L("reflectAmt");
    l.mirrorFade = L("mirrorFade"); l.shadowMap = L("shadowMap"); l.lightVP = L("lightVP"); l.shadowOn = L("shadowOn");
    l.shadowTexel = L("shadowTexel"); l.pcfRadius = L("pcfRadius"); l.shadowBias = L("shadowBias");
    l.groundMap = L("groundMap"); l.groundVP = L("groundVP"); l.groundInfo = L("groundInfo");
    l.groundSpan = L("groundSpan"); l.seed = L("seed");
    g.floor = LoadModelFromMesh(GenMeshPlane(1, 1, 1, 1));
    g.sky = LoadModelFromMesh(GenMeshCube(20000, 20000, 20000));
    g.ball = LoadModelFromMesh(GenMeshSphere(10, 48, 64));
    g.ground = loadDepthTarget(kGroundSize);
}

// What is in the scene now: the shown bodies with their materials, where they are
void App::fillRenderItems(bool view) {
    RenderGpu& g = *m_rgpu;
    g.items.clear();
    g.scene = m_doc.render;
    g.useFloor = g.scene.floor;
    g.useShadows = true;
    bool any = false;
    for (size_t i = 0; i < m_parts.size() && i < m_build.bodyIds.size(); i++) {
        int id = m_build.bodyIds[i];
        if (!m_parts[i].loaded || m_hiddenBodies.count(id)) continue;
        RenderItem it;
        it.model = m_parts[i].model;
        it.xf = motionMatrix(id);
        auto f = m_doc.render.materials.find(id);
        it.material = f == m_doc.render.materials.end() ? rnd::kDefaultMaterial : f->second;
        it.colour = rnd::shownColour(rnd::material(it.material), m_doc.bodyColor(id), col::part);
        it.highlight = view && m_selBodies.count(id) ? 1.0f : 0.0f;
        g.items.push_back(it);
        any = true;
    }
    if (any) { g.lo = m_build.boundsMin; g.hi = m_build.boundsMax; }
}

// A stamp of everything that changes the picture apart from the camera
uint64_t App::renderSceneStamp() const {
    const RenderGpu& g = *m_rgpu;
    uint64_t h = 1469598103934665603ull;
    hashIn(h, m_buildCount);
    const RenderScene& s = m_doc.render;
    hashIn(h, s.env); hashIn(h, s.floor); hashIn(h, s.reflect); hashIn(h, s.plainBack); hashIn(h, s.lightTurn);
    hashIn(h, s.lightHeight); hashIn(h, s.softness); hashIn(h, s.brightness);
    for (const RenderItem& it : g.items) { hashIn(h, it.xf); hashIn(h, it.material); hashIn(h, it.colour); hashIn(h, it.highlight); hashIn(h, it.model.meshes); }
    hashIn(h, g.lo); hashIn(h, g.hi);
    return h;
}

// ---------------------------------------------------------------------------
// The view: refined while nothing moves
// ---------------------------------------------------------------------------
void App::renderViewPasses() {
    ensureRenderGpu();
    RenderGpu& g = *m_rgpu;
    int W = std::max(16, GetRenderWidth()), H = std::max(16, GetRenderHeight());
    if (g.viewW != W || g.viewH != H) {
        unloadTarget(g.sample);
        unloadTarget(g.acc);
        g.sample = LoadRenderTexture(W, H);
        g.acc = loadFloatTarget(W, H);
        g.viewW = W;
        g.viewH = H;
        g.passes = 0;
    }
    fillRenderItems(true);
    uint64_t scene = renderSceneStamp();
    uint64_t view = scene;
    const Camera3D& cam = m_orbit.camera();
    hashIn(view, cam);
    hashIn(view, W);
    hashIn(view, H);
    if (view != g.viewStamp) { g.viewStamp = view; g.passes = 0; }
    if (scene != g.groundStamp) { groundPass(g); g.groundStamp = scene; }
    int target = m_renderRefine ? std::min(128, rnd::samplesFor(m_doc.render.quality)) : 1;
    // a few passes a frame; pass 0 reuses its shadow map while only the camera moves
    for (int n = 0; n < 2 && g.passes < target; n++) {
        int k = g.passes;
        if (k == 0) {
            if (g.shadowStamp != scene || g.shadowSize != kViewShadowSize) { shadowPass(g, passLight(g.scene, 0), kViewShadowSize); g.shadowStamp = scene; }
        } else {
            shadowPass(g, passLight(g.scene, k), kViewShadowSize);
            g.shadowStamp = 0;  // the shadow map no longer belongs to pass 0
        }
        BeginTextureMode(g.sample);
        ClearBackground(BLACK);
        scenePass(g, cam, W, H, k, true);
        EndTextureMode();
        addPass(g.acc, g.sample, k == 0);
        g.passes++;
    }
    m_renderPasses = g.passes;
}

void App::showRenderView() {
    RenderGpu& g = *m_rgpu;
    if (!g.acc.id || g.passes == 0) return;
    // drawn in window pixels, before the UI scale is set
    BeginShaderMode(g.resolve);
    float inv = 1.0f / g.passes;
    SetShaderValue(g.resolve, g.invCountLoc, &inv, SHADER_UNIFORM_FLOAT);
    DrawTexturePro(g.acc.texture, {0, 0, (float)g.viewW, -(float)g.viewH}, {0, 0, (float)GetScreenWidth(), (float)GetScreenHeight()}, {0, 0}, 0, WHITE);
    EndShaderMode();
}

// ---------------------------------------------------------------------------
// Pictures
// ---------------------------------------------------------------------------
bool App::renderPng(const std::string& path, int W, int H, int samples) {
    if (m_build.empty) return false;
    ensureRenderGpu();
    RenderGpu& g = *m_rgpu;
    fillRenderItems(false);
    groundPass(g);
    g.groundStamp = 0;
    g.shadowStamp = 0;
    RenderTexture2D sample = LoadRenderTexture(W, H);
    RenderTexture2D acc = loadFloatTarget(W, H);
    if (!sample.id || !acc.id) { unloadTarget(sample); unloadTarget(acc); return false; }
    Camera3D cam = m_orbit.camera();
    for (int k = 0; k < samples; k++) {
        shadowPass(g, passLight(g.scene, k), kPictureShadowSize);
        BeginTextureMode(sample);
        ClearBackground(BLACK);
        scenePass(g, cam, W, H, k, false);
        EndTextureMode();
        addPass(acc, sample, k == 0);
    }
    // average into an ordinary 8-bit picture
    BeginTextureMode(sample);
    ClearBackground(BLACK);
    BeginShaderMode(g.resolve);
    float inv = 1.0f / std::max(1, samples);
    SetShaderValue(g.resolve, g.invCountLoc, &inv, SHADER_UNIFORM_FLOAT);
    DrawTextureRec(acc.texture, {0, 0, (float)W, -(float)H}, {0, 0}, WHITE);
    EndShaderMode();
    EndTextureMode();
    Image img = LoadImageFromTexture(sample.texture);
    unloadTarget(sample);
    unloadTarget(acc);
    if (!img.data) return false;
    ImageFlipVertical(&img);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
    bool ok = ExportImage(img, path.c_str());
    UnloadImage(img);
    g.passes = 0;  // the view starts again (its shadow map was used)
    return ok;
}

void App::exportRender(const std::string& given) {
    if (given.empty() && missingSteps([this] { exportRender(""); })) return;
    if (m_build.empty) { message("Nothing to render yet"); return; }
    std::string path = given.empty() ? askExportFile("PNG picture", "png", "render.png") : given;
    if (path.empty()) return;
    m_renderPending = path;
    m_renderPendingFrame = m_frame + 2;  // one frame shows "Rendering...", then the work
    int w, h;
    rnd::sizeOf(m_doc.render.size, GetScreenWidth(), GetScreenHeight(), w, h);
    message("Rendering " + std::to_string(w) + " x " + std::to_string(h) + "...");
}

void App::runPendingRender() {
    if (m_renderPending.empty() || m_frame < m_renderPendingFrame) return;
    std::string path = m_renderPending;
    m_renderPending.clear();
    int w, h;
    rnd::sizeOf(m_doc.render.size, GetScreenWidth(), GetScreenHeight(), w, h);
    int samples = m_scriptRenderSamples > 0 ? m_scriptRenderSamples : rnd::samplesFor(m_doc.render.quality);
    double t0 = GetTime();
    if (renderPng(path, w, h, samples)) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), " (%d x %d, %.1f s)", w, h, GetTime() - t0);
        message("Saved render " + path + buf);
    } else {
        message("Could not render " + path);
    }
}

// Material library: each material on a ball, rendered once
void App::makeMaterialPreviews() {
    RenderGpu& g = *m_rgpu;
    if (g.havePreviews) return;
    g.havePreviews = true;
    std::vector<RenderItem> keepItems = g.items;
    Vector3 keepLo = g.lo, keepHi = g.hi;
    RenderScene keepScene = g.scene;
    bool keepFloor = g.useFloor, keepShadows = g.useShadows;
    g.scene = RenderScene{};
    g.useFloor = false;
    g.useShadows = false;
    g.scene.plainBack = true;
    g.lo = {-10, -10, -10};
    g.hi = {10, 10, 10};
    Camera3D cam{};
    cam.position = {18, 14, 40};
    cam.target = {0, 0, 0};
    cam.up = {0, 1, 0};
    cam.fovy = 30;
    cam.projection = CAMERA_PERSPECTIVE;
    const int S = 96;
    RenderTexture2D sample = LoadRenderTexture(S, S);
    for (int m = 0; m < rnd::kMaterialCount; m++) {
        RenderItem it;
        it.model = g.ball;
        it.material = m;
        it.colour = rnd::kMaterials[m].base;
        g.items = {it};
        g.previews[m] = loadFloatTarget(S, S);
        for (int k = 0; k < 8; k++) {
            BeginTextureMode(sample);
            ClearBackground(BLACK);
            scenePass(g, cam, S, S, k, false);
            EndTextureMode();
            addPass(g.previews[m], sample, k == 0);
        }
    }
    unloadTarget(sample);
    g.items = keepItems;
    g.lo = keepLo;
    g.hi = keepHi;
    g.scene = keepScene;
    g.useFloor = keepFloor;
    g.useShadows = keepShadows;
    g.groundStamp = g.shadowStamp = 0;
    g.passes = 0;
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
        if (m_build.empty) message("Render: there is no part yet. Make one in DESIGN, then come back.");
    } else {
        m_renderWs = false;
        m_renderSlider = -1;
    }
}

bool App::renderPanelHit() const {
    Vector2 m = GetMousePosition();
    return m_renderWs && m.x > ui::screenW() - kRenderPanelW && m.y > kToolbarH;
}

std::string App::renderHint() const {
    if (m_build.empty) return "Make a part in DESIGN first.";
    std::string s = m_selBodies.empty() ? "Click a body, then a material in the library (no body picked = every body)."
                                        : "Pick a material for the selected bodies. Shift+click adds bodies, Esc clears.";
    return s;
}

void App::renderClick() {
    int b = pickBody();
    bool add = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    if (b < 0) { if (!add) m_selBodies.clear(); return; }
    if (add) { if (!m_selBodies.erase(b)) m_selBodies.insert(b); }
    else m_selBodies = {b};
    m_selectedBody = b;
}

void App::renderKeys() {
    if (IsKeyPressed(KEY_ESCAPE)) m_selBodies.clear();
    if (IsKeyPressed(KEY_F)) fitView();
    if (IsKeyPressed(KEY_F1)) m_keysPanel = !m_keysPanel;
    if (IsKeyPressed(KEY_ZERO) || IsKeyPressed(KEY_KP_0)) setStandardView(0, true);
    if (IsKeyPressed(KEY_ONE) || IsKeyPressed(KEY_KP_1)) setStandardView(1);
    if (IsKeyPressed(KEY_TWO) || IsKeyPressed(KEY_KP_2)) setStandardView(2);
    if (IsKeyPressed(KEY_THREE) || IsKeyPressed(KEY_KP_3)) setStandardView(3);
    if (IsKeyPressed(KEY_R)) exportRender();
}

void App::applyMaterial(int m) {
    beginChange();
    std::vector<int> bodies(m_selBodies.begin(), m_selBodies.end());
    if (bodies.empty()) bodies = m_build.bodyIds;
    for (int b : bodies) {
        if (m == rnd::kDefaultMaterial) m_doc.render.materials.erase(b);
        else m_doc.render.materials[b] = m;
    }
    m_dirty = true;
    std::string who = m_selBodies.empty() ? "every body" : bodies.size() == 1 ? m_doc.bodyName(bodies[0]) : std::to_string(bodies.size()) + " bodies";
    message(std::string(rnd::material(m).name) + " on " + who);
}

// The whole frame of the RENDER workspace (instead of draw()'s 3D view)
void App::drawRenderWorkspace() {
    runPendingRender();
    if (!m_build.empty) renderViewPasses();
    else ensureRenderGpu();
    if (!m_rgpu->havePreviews) makeMaterialPreviews();
    BeginDrawing();
    ClearBackground(col::bgTop);
    if (!m_build.empty) showRenderView();
    ui::beginUiSpace();
    if (m_build.empty) DrawRectangleGradientV(0, kToolbarH, ui::screenWi(), ui::screenHi() - kToolbarH - kStatusH, col::bgTop, col::bgBottom);
    // the shape of the picture "Render PNG" makes: outside it slightly dimmed
    {
        int pw, ph;
        rnd::sizeOf(m_doc.render.size, GetScreenWidth(), GetScreenHeight(), pw, ph);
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

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------
void App::drawRenderPanel() {
    Rectangle r = {ui::screenW() - kRenderPanelW, (float)kToolbarH, kRenderPanelW, ui::screenH() - kToolbarH - kStatusBarH};
    DrawRectangleRec(r, col::panel);
    DrawLine((int)r.x, (int)r.y, (int)r.x, (int)(r.y + r.height), col::border);
    titleBar({r.x + 1, r.y + 1, r.width - 2, 24}, "RENDER");
    if (!m_build.empty) {
        int target = m_renderRefine ? std::min(128, rnd::samplesFor(m_doc.render.quality)) : 1;
        std::string p = std::to_string(std::min(m_renderPasses, target)) + " / " + std::to_string(target) + " passes";
        text(p, r.x + r.width - 12 - textWidth(p, 12), r.y + 6, 12, col::subtle);
    }
    // in a low window the settings scroll under the title
    const Rectangle in = {r.x + 1, r.y + 26, r.width - 1, r.height - 26};
    const float over = std::max(0.0f, m_renderTall - in.height);
    if (CheckCollisionPointRec(GetMousePosition(), in)) m_renderShift -= GetMouseWheelMove() * 44;
    m_renderShift = std::clamp(m_renderShift, 0.0f, over);
    if (over > 0) {
        const float h = in.height * in.height / m_renderTall;
        DrawRectangleRec({r.x + r.width - 4, in.y + (in.height - h) * m_renderShift / over, 3, h}, col::faint);
        clipPanel({in.x, in.y, in.width - 5, in.height});
    }
    const float top = in.y + 8 - m_renderShift;
    float x = r.x + 12, w = r.width - 24, y = top;
    RenderScene& s = m_doc.render;
    Vector2 mouse = GetMousePosition();
    auto line = [&]() { DrawLine((int)r.x + 1, (int)y - 4, (int)(r.x + r.width - 1), (int)y - 4, col::ribbonLine); };
    auto section = [&](const char* t) {
        text(t, x, y + 2, 12, col::subtle, Weight::Bold);
        y += 20;
    };
    auto choice = [&](const char* label, const std::vector<const char*>& opts, int& v, float labelW = 92) {
        text(label, x, y + 4, 14, col::subtle);
        float total = w - labelW, gap = 3, bw = (total - gap * (opts.size() - 1)) / opts.size();
        float bx = x + labelW;
        bool changed = false;
        for (size_t i = 0; i < opts.size(); i++) {
            if (button({bx, y, bw, 24}, opts[i], v == (int)i) && v != (int)i) { beginChange(); v = (int)i; m_dirty = true; changed = true; }
            bx += bw + gap;
        }
        y += 29;
        return changed;
    };
    auto slider = [&](int id, const char* label, float& v, float lo, float hi, const char* fmt) {
        text(label, x, y + 4, 14, col::subtle);
        char buf[32];
        std::snprintf(buf, sizeof(buf), fmt, v);
        float tw = textWidth(buf, 14);
        text(buf, x + w - tw, y + 4, 14, col::text);
        Rectangle track = {x + 92, y + 10, w - 92 - 52, 4};
        float t = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
        Rectangle hit = {track.x - 6, y, track.width + 12, 24};
        bool hover = CheckCollisionPointRec(mouse, hit);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) { m_renderSlider = id; beginChange(); m_mouseUsed = true; }
        if (m_renderSlider == id) {
            if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_renderSlider = -1;
            else {
                float nt = std::clamp((mouse.x - track.x) / track.width, 0.0f, 1.0f);
                float nv = lo + nt * (hi - lo);
                if (nv != v) { v = nv; m_dirty = true; }
            }
        }
        ui::slider(track, t, m_renderSlider == id);
        y += 28;
    };

    section("SCENE");
    choice("Light", {"Studio", "Outdoor", "Dark", "White"}, s.env);
    int back = s.plainBack ? 1 : 0;
    if (choice("Backdrop", {"Environment", "Plain"}, back)) s.plainBack = back == 1;
    int fl = s.floor ? 0 : 1;
    if (choice("Floor", {"On", "Off"}, fl)) s.floor = fl == 0;
    if (s.floor) choice("Reflection", {"Off", "Soft", "Mirror"}, s.reflect);
    slider(1, "Light turn", s.lightTurn, 0, 360, "%.0f deg");
    slider(2, "Light height", s.lightHeight, 5, 89, "%.0f deg");
    slider(3, "Softness", s.softness, 0, 1, "%.2f");
    slider(4, "Brightness", s.brightness, 0.3f, 2.5f, "%.2f");
    y += 6;

    line();
    section("MATERIALS");
    {
        const int cols = 4;
        float cell = (w - (cols - 1) * 6) / cols;
        m_renderMatHover = -1;
        for (int m = 0; m < rnd::kMaterialCount; m++) {
            Rectangle c = {x + (m % cols) * (cell + 6), y + (m / cols) * (cell + 6), cell, cell};
            bool hover = CheckCollisionPointRec(mouse, c);
            DrawRectangleRec(c, col::field);
            if (m_rgpu && m_rgpu->previews[m].id) {
                BeginShaderMode(m_rgpu->resolve);
                float inv = 1.0f / 8;
                SetShaderValue(m_rgpu->resolve, m_rgpu->invCountLoc, &inv, SHADER_UNIFORM_FLOAT);
                const Texture2D& t = m_rgpu->previews[m].texture;
                DrawTexturePro(t, {0, 0, (float)t.width, -(float)t.height}, c, {0, 0}, 0, WHITE);
                EndShaderMode();
            }
            // which material the selection (or every body) has now
            bool used = false;
            for (int b : m_build.bodyIds) {
                if (!m_selBodies.empty() && !m_selBodies.count(b)) continue;
                auto f = s.materials.find(b);
                if ((f == s.materials.end() ? rnd::kDefaultMaterial : f->second) == m) used = true;
            }
            DrawRectangleLinesEx(c, used ? 2.0f : 1.0f, used ? col::accent : hover ? col::text : col::border);
            if (hover) {
                m_renderMatHover = m;
                setTip(1010 + m, c, rnd::kMaterials[m].name, m_selBodies.empty() ? "Click: put it on every body" : "Click: put it on the selected bodies");
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) { m_mouseUsed = true; applyMaterial(m); }
            }
        }
        y += ((rnd::kMaterialCount + cols - 1) / cols) * (cell + 6);
        const char* shown = m_renderMatHover >= 0 ? rnd::kMaterials[m_renderMatHover].name : nullptr;
        std::string label;
        if (shown) label = shown;
        else if (m_selBodies.size() == 1) {
            int b = *m_selBodies.begin();
            auto f = s.materials.find(b);
            label = m_doc.bodyName(b) + ": " + rnd::material(f == s.materials.end() ? rnd::kDefaultMaterial : f->second).name;
        } else if (m_selBodies.size() > 1) label = std::to_string(m_selBodies.size()) + " bodies selected";
        else label = "No body picked: every body";
        text(label, x, y + 2, 14, col::text);
        y += 28;
    }

    line();
    section("PICTURE");
    {
        text("Size", x, y + 4, 14, col::subtle);
        float bx = x + 92;
        if (button({bx, y, 26, 24}, "<", false, s.size > 0)) { beginChange(); s.size--; m_dirty = true; }
        int pw, ph;
        rnd::sizeOf(s.size, GetScreenWidth(), GetScreenHeight(), pw, ph);
        std::string sz = std::to_string(pw) + " x " + std::to_string(ph);
        textCentered(sz.c_str(), {bx + 28, y, w - 92 - 56, 24}, 14, col::text, Weight::Bold);
        if (button({x + w - 26, y, 26, 24}, ">", false, s.size < rnd::kSizeCount - 1)) { beginChange(); s.size++; m_dirty = true; }
        y += 29;
    }
    choice("Quality", {"Draft", "Good", "Best"}, s.quality);
    if (button({x, y, w, 30}, "Render PNG...  (R)", false, !m_build.empty)) exportRender();
    y += 38;
    m_renderTall = y - top + 8;
    unclipPanel();
    if (CheckCollisionPointRec(mouse, r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_mouseUsed = true;
}
