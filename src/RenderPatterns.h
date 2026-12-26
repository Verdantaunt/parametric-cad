#pragma once
// The surfaces of the RENDER workspace that are more than one colour: wood rings, carbon weave, grain, hammer marks...
//
// The same lines are compiled twice: as C++ for the ray tracer (RenderTrace.cpp) and as GLSL for the quick picture on the
// graphics card while the view moves (AppRender.cpp). So they keep to what both languages understand: no swizzles, no
// `const&`, an f behind every number, and only the functions in the little GLSL below. That way both pictures look alike.
// Include it in RenderTrace.cpp only (pt::patternSource() gives the GLSL).
#include <algorithm>
#include <cmath>

namespace pat {
namespace {

struct vec3 {
    float x = 0, y = 0, z = 0;
    vec3() = default;
    explicit vec3(float v) : x(v), y(v), z(v) {}
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
};
inline vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline vec3 operator-(vec3 a, vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline vec3 operator*(vec3 a, vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline vec3 operator/(vec3 a, vec3 b) { return {a.x / b.x, a.y / b.y, a.z / b.z}; }
inline vec3 operator*(vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline vec3 operator*(float s, vec3 a) { return a * s; }
inline vec3 operator/(vec3 a, float s) { return a * (1.0f / s); }
inline vec3 operator-(vec3 a) { return {-a.x, -a.y, -a.z}; }
inline vec3& operator+=(vec3& a, vec3 b) { a = a + b; return a; }
inline vec3& operator*=(vec3& a, vec3 b) { a = a * b; return a; }
inline vec3& operator*=(vec3& a, float s) { a = a * s; return a; }

inline float floor(float v) { return std::floor(v); }
inline float fract(float v) { return v - std::floor(v); }
inline float abs(float v) { return std::fabs(v); }
inline float sin(float v) { return std::sin(v); }
inline float sqrt(float v) { return std::sqrt(v); }
inline float min(float a, float b) { return a < b ? a : b; }
inline float max(float a, float b) { return a > b ? a : b; }
inline float mod(float a, float b) { return a - b * std::floor(a / b); }
inline float clamp(float v, float lo, float hi) { return min(max(v, lo), hi); }
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline float smoothstep(float a, float b, float v) { float t = clamp((v - a) / (b - a), 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline vec3  cross(vec3 a, vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(vec3 a) { return std::sqrt(dot(a, a)); }
inline vec3  normalize(vec3 a) { return a / length(a); }
inline vec3  mix(vec3 a, vec3 b, float t) { return a + (b - a) * t; }

// clang-format off
#define PCAD_PATTERNS(...) __VA_ARGS__ \
    const char* patSource() { return #__VA_ARGS__; }

PCAD_PATTERNS(

float patHash(vec3 p) {
    vec3 q = vec3(fract(p.x * 0.1031f), fract(p.y * 0.1031f), fract(p.z * 0.1031f));
    q += vec3(dot(q, vec3(q.z, q.y, q.x) + vec3(31.32f)));
    return fract((q.x + q.y) * q.z);
}
float patNoise(vec3 x) {
    vec3 i = vec3(floor(x.x), floor(x.y), floor(x.z));
    vec3 f = x - i;
    f = vec3(f.x * f.x * (3.0f - 2.0f * f.x), f.y * f.y * (3.0f - 2.0f * f.y), f.z * f.z * (3.0f - 2.0f * f.z));
    return mix(mix(mix(patHash(i), patHash(i + vec3(1.0f, 0.0f, 0.0f)), f.x), mix(patHash(i + vec3(0.0f, 1.0f, 0.0f)), patHash(i + vec3(1.0f, 1.0f, 0.0f)), f.x), f.y),
               mix(mix(patHash(i + vec3(0.0f, 0.0f, 1.0f)), patHash(i + vec3(1.0f, 0.0f, 1.0f)), f.x), mix(patHash(i + vec3(0.0f, 1.0f, 1.0f)), patHash(i + vec3(1.0f, 1.0f, 1.0f)), f.x), f.y), f.z);
}
/* turned askew: value noise cut along its own grid looks like a maze */
vec3 patAskew(vec3 p) {
    return vec3(0.36f * p.x + 0.48f * p.y - 0.80f * p.z, -0.80f * p.x + 0.60f * p.y, 0.48f * p.x + 0.64f * p.y + 0.60f * p.z);
}
float patFbm(vec3 p) {
    return patNoise(p) * 0.5f + patNoise(p * 2.03f + vec3(5.2f)) * 0.25f + patNoise(p * 4.1f + vec3(1.7f)) * 0.125f + patNoise(p * 8.3f + vec3(9.1f)) * 0.0625f;
}
/* the two directions along the face that patterns with threads run in */
vec3 patAlong(vec3 n) {
    vec3 a = abs(n.x) > abs(n.y) && abs(n.x) > abs(n.z) ? vec3(0.0f, 0.0f, 1.0f) : vec3(1.0f, 0.0f, 0.0f);
    return normalize(a - n * dot(a, n));
}
vec3 patAcross(vec3 n) {
    vec3 a = abs(n.y) > abs(n.x) && abs(n.y) > abs(n.z) ? vec3(0.0f, 0.0f, 1.0f) : vec3(0.0f, 1.0f, 0.0f);
    return normalize(a - n * dot(a, n));
}
vec3 patFlat(vec3 p, vec3 n) {
    if (abs(n.x) > abs(n.y) && abs(n.x) > abs(n.z)) return vec3(p.z, p.y, 0.0f);
    if (abs(n.y) > abs(n.z)) return vec3(p.x, p.z, 0.0f);
    return vec3(p.x, p.y, 0.0f);
}
/* how high the grain stands at p: 7 powder coat, 8 concrete, 14 cast metal */
float patHeight(int pattern, vec3 at) {
    vec3 p = patAskew(at);
    if (pattern == 8) return patNoise(p * 3.0f) * 0.3f + smoothstep(0.72f, 0.80f, patNoise(p * 1.3f + vec3(4.0f))) * -1.0f;
    if (pattern == 14) return patNoise(p) + 0.6f * patNoise(p * 2.3f + vec3(3.0f));
    return patNoise(p);
}
/* the nearest hammer mark's middle, seen from p */
vec3 patNearest(vec3 p) {
    vec3 i = vec3(floor(p.x), floor(p.y), floor(p.z));
    vec3 best = vec3(9.0f);
    for (int k = 0; k < 27; k++) {
        vec3 c = i + vec3(float(k % 3 - 1), float(k / 3 % 3 - 1), float(k / 9 - 1));
        vec3 d = c + vec3(patHash(c), patHash(c + vec3(31.0f)), patHash(c + vec3(57.0f))) - p;
        if (dot(d, d) < dot(best, best)) best = d;
    }
    return best;
}

struct PatLook { vec3 base; float rough; float metal; };

/* Colour and gloss at p (mm on the part) of a face looking n. `scale` is the size of the pattern in mm. */
PatLook patLook(int pattern, vec3 p, vec3 n, vec3 base, vec3 second, float rough, float metal, float scale) {
    PatLook o;
    o.base = base;
    o.rough = rough;
    o.metal = metal;
    if (pattern == 1) {          /* wood: growth rings round the long way (x), fine grain along it */
        vec3 q = p * (0.08f / scale);
        float wx = patNoise(vec3(q.x * 0.3f, q.y, q.z));
        float wy = patNoise(vec3(q.x * 0.3f + 7.0f, q.y + 7.0f, q.z + 7.0f));
        float rr = length(vec3(0.0f, q.y + wx * 1.2f, q.z + wy * 1.2f + 2.2f));
        float ring = fract(rr * 3.0f + patNoise(vec3(q.x * 0.2f, q.y * 4.0f, q.z * 4.0f)) * 0.25f);
        float late = smoothstep(0.35f, 0.92f, ring) * (1.0f - smoothstep(0.94f, 1.0f, ring));
        float grain = patNoise(vec3(p.x * 0.15f, p.y * 5.0f, p.z * 5.0f) / scale);
        float pores = smoothstep(0.70f, 0.85f, patNoise(vec3(p.x * 0.22f, p.y * 3.1f, p.z * 3.1f) / scale + vec3(11.0f)));
        o.base = mix(base, second, clamp(late * 0.75f + grain * 0.22f + pores * 0.35f, 0.0f, 1.0f));
        o.rough = rough + late * 0.08f + pores * 0.1f;
    } else if (pattern == 2) {   /* brushed: fine lines along x */
        float streak = patNoise(vec3(p.x * 0.05f, p.y * 30.0f, p.z * 30.0f) / scale);
        o.rough = rough * (0.80f + 0.4f * streak);
        o.base = base * (0.94f + 0.08f * streak);
    } else if (pattern == 5) {   /* carbon fibre: 2 x 2 twill */
        vec3 uv = patFlat(p, n) / scale;
        float over = mod(floor(uv.x) - floor(uv.y), 4.0f);
        float across = fract(over < 1.5f ? uv.x : uv.y) - 0.5f;
        float strand = patNoise(over < 1.5f ? vec3(uv.x * 14.0f, uv.y * 0.5f, 1.0f) : vec3(uv.y * 14.0f, uv.x * 0.5f, 2.0f));
        o.base = base * (over < 1.5f ? 1.25f : 0.75f) * (0.7f + 0.6f * strand) * (1.0f - 1.6f * across * across);
    } else if (pattern == 8) {   /* concrete: clouds and pits */
        float cloud = patFbm(p / (scale * 14.0f));
        float pit = smoothstep(0.72f, 0.80f, patNoise(patAskew(p / scale) * 1.3f + vec3(4.0f)));
        o.base = mix(base, second, clamp(cloud * 0.9f + (patNoise(patAskew(p / scale) * 5.0f) - 0.5f) * 0.25f + pit * 0.5f, 0.0f, 1.0f));
    } else if (pattern == 9) {   /* marble: veins where a bent wave crosses zero */
        vec3 q = p / scale;
        float bend = patFbm(q * 0.6f) * 5.0f;
        float vein = 1.0f - abs(sin((q.x + q.y * 0.6f + q.z * 0.8f) * 0.8f + bend * 1.6f));
        float thin = 1.0f - abs(sin((q.x * 0.7f - q.z) * 1.7f + bend * 2.6f + 1.0f));
        float v = vein * vein; v = v * v;
        float t = thin * thin; t = t * t * t;
        o.base = mix(base, second, clamp(v * v * 0.9f + t * 0.35f + (patFbm(q * 0.35f + vec3(8.0f)) - 0.45f) * 0.35f, 0.0f, 1.0f));
    } else if (pattern == 12) {  /* woven fabric */
        vec3 uv = patFlat(p, n) / scale;
        float over = mod(floor(uv.x) + floor(uv.y), 2.0f);
        float across = fract(over < 0.5f ? uv.x : uv.y) - 0.5f;
        o.base = mix(base, second, over * 0.35f + patNoise(p / scale * 3.0f) * 0.3f) * (1.0f - 2.2f * across * across);
    } else if (pattern == 13) {  /* granite, terrazzo, cork: grains of two colours */
        vec3 q = p / scale;
        vec3 d = patNearest(q);
        vec3 cell = q + d;
        float g = patHash(vec3(floor(cell.x * 16.0f), floor(cell.y * 16.0f), floor(cell.z * 16.0f)));
        o.base = mix(base, second, g * g) * (0.82f + 0.3f * patNoise(q * 3.0f));
        o.rough = rough * (0.85f + 0.3f * g);
    }
    return o;
}

/* Which way the surface looks at p when its bumps are counted in. px: mm in one pixel, bumps smaller than that fade away. */
vec3 patNormal(int pattern, vec3 p, vec3 n, float scale, float bump, float px) {
    if (pattern == 3) {          /* 3D print: layers `scale` mm high, p.y is the height over the floor */
        float seen = clamp(1.6f - px * 2.2f / scale, 0.0f, 1.0f);
        float t = fract(p.y / scale) * 2.0f - 1.0f;
        return normalize(n + vec3(0.0f, t * abs(t) * 0.9f * seen * bump * (1.0f - abs(n.y)), 0.0f));
    }
    float seen = clamp(1.4f - px * 1.5f / scale, 0.0f, 1.0f) * bump;
    if (seen <= 0.0f) return n;
    if (pattern == 5 || pattern == 12) {
        vec3 uv = patFlat(p, n) / scale;
        float over = pattern == 5 ? (mod(floor(uv.x) - floor(uv.y), 4.0f) < 1.5f ? 0.0f : 1.0f) : mod(floor(uv.x) + floor(uv.y), 2.0f);
        float across = fract(over < 0.5f ? uv.x : uv.y) - 0.5f;
        float run = pattern == 5 ? (over < 0.5f ? mod(uv.y - floor(uv.x), 4.0f) - 3.0f : mod(uv.x - floor(uv.y), 4.0f) - 1.0f) : fract(over < 0.5f ? uv.y : uv.x) * 2.0f - 1.0f;
        run = clamp(run, -1.0f, 1.0f);
        vec3 a = patAlong(n);
        vec3 b = patAcross(n);
        if (over < 0.5f) return normalize(n + (a * across * 1.2f + b * run * 0.3f) * seen);
        return normalize(n + (b * across * 1.2f + a * run * 0.3f) * seen);
    }
    if (pattern == 10) {         /* metal flakes in paint: every cell is a little mirror of its own */
        vec3 q = vec3(floor(p.x / scale), floor(p.y / scale), floor(p.z / scale));
        return normalize(n + (vec3(patHash(q), patHash(q + vec3(19.0f)), patHash(q + vec3(43.0f))) - vec3(0.5f)) * seen);
    }
    if (pattern == 11) {         /* hammered: round dents */
        vec3 d = patNearest(p / scale);
        d = d - n * dot(d, n);
        return normalize(n + d * seen);
    }
    if (pattern == 6) {          /* grained, leather: little pillows with creases between them */
        vec3 q = patAskew(p) / scale;
        vec3 d = patNearest(q + vec3(patNoise(q * 1.7f), patNoise(q * 1.7f + vec3(5.0f)), 0.0f) * 0.5f);
        float l = max(length(d), 0.001f);
        d = d * (smoothstep(0.15f, 0.75f, l) / l);
        d = vec3(0.36f * d.x - 0.80f * d.y + 0.48f * d.z, 0.48f * d.x + 0.60f * d.y + 0.64f * d.z, -0.80f * d.x + 0.60f * d.z);
        d = d - n * dot(d, n);
        return normalize(n - d * (0.55f * seen));
    }
    if (pattern == 7 || pattern == 8 || pattern == 14) {
        vec3 q = p / scale;
        float e = 0.08f;
        float h = patHeight(pattern, q);
        vec3 g = vec3(patHeight(pattern, q + vec3(e, 0.0f, 0.0f)) - h, patHeight(pattern, q + vec3(0.0f, e, 0.0f)) - h, patHeight(pattern, q + vec3(0.0f, 0.0f, e)) - h) / e;
        g = g - n * dot(g, n);
        return normalize(n - g * (0.35f * seen));
    }
    return n;
}

)
// clang-format on
#undef PCAD_PATTERNS

}  // namespace
}  // namespace pat
