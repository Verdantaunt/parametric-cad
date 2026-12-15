#include "ImageTrace.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace {

// Douglas-Peucker on an open run of points: keep the ends, drop points closer than tol to the chord.
void simplifyRun(const Polygon2& p, size_t a, size_t b, float tol, std::vector<bool>& keep) {
    if (b <= a + 1) return;
    Vector2 A = p[a], B = p[b];
    float dx = B.x - A.x, dy = B.y - A.y, len = std::sqrt(dx * dx + dy * dy);
    float best = -1;
    size_t at = a;
    for (size_t i = a + 1; i < b; i++) {
        float d = len > 1e-9f ? std::fabs((p[i].x - A.x) * dy - (p[i].y - A.y) * dx) / len
                              : std::hypot(p[i].x - A.x, p[i].y - A.y);
        if (d > best) { best = d; at = i; }
    }
    if (best > tol) {
        keep[at] = true;
        simplifyRun(p, a, at, tol, keep);
        simplifyRun(p, at, b, tol, keep);
    }
}

Polygon2 simplifyLoop(const Polygon2& p, float tol) {
    if (p.size() < 8) return p;
    // split the loop at its first point and the point farthest from it
    size_t far = 0;
    float best = -1;
    for (size_t i = 1; i < p.size(); i++) {
        float d = std::hypot(p[i].x - p[0].x, p[i].y - p[0].y);
        if (d > best) { best = d; far = i; }
    }
    Polygon2 q = p;
    q.push_back(p[0]);
    std::vector<bool> keep(q.size(), false);
    keep[0] = keep[far] = keep[q.size() - 1] = true;
    simplifyRun(q, 0, far, tol, keep);
    simplifyRun(q, far, q.size() - 1, tol, keep);
    Polygon2 out;
    for (size_t i = 0; i + 1 < q.size(); i++)
        if (keep[i]) out.push_back(q[i]);
    return out;
}

}  // namespace

std::vector<Polygon2> traceImage(const Image& src, float threshold, float widthMm, float* usedThreshold) {
    std::vector<Polygon2> loops;
    if (!src.data || src.width < 2 || src.height < 2) return loops;
    Image img = ImageCopy(src);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    int maxSide = 600;  // plenty for a logo, and quick
    if (img.width > maxSide || img.height > maxSide) {
        float k = (float)maxSide / std::max(img.width, img.height);
        ImageResize(&img, std::max(2, (int)(img.width * k)), std::max(2, (int)(img.height * k)));
    }
    int W = img.width, H = img.height;
    const unsigned char* px = (const unsigned char*)img.data;
    // brightness, with transparent pixels as white; a white border all round so every outline closes
    int GW = W + 2, GH = H + 2;
    std::vector<float> v(GW * GH, 1.0f);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const unsigned char* c = px + 4 * (y * W + x);
            float a = c[3] / 255.0f;
            float l = (0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]) / 255.0f;
            v[(y + 1) * GW + (x + 1)] = l * a + (1 - a);
        }
    UnloadImage(img);
    if (threshold < 0) {  // Otsu: the split that best separates dark from light
        int hist[256] = {};
        for (float f : v) hist[std::clamp((int)(f * 255), 0, 255)]++;
        double total = (double)v.size(), sumAll = 0;
        for (int i = 0; i < 256; i++) sumAll += i * (double)hist[i];
        double sumB = 0, wB = 0, best = -1;
        int t = 128, tEnd = 128;  // a clean two-tone picture scores the same for a whole range: take its middle
        for (int i = 0; i < 256; i++) {
            wB += hist[i];
            if (wB == 0) continue;
            double wF = total - wB;
            if (wF == 0) break;
            sumB += i * (double)hist[i];
            double mB = sumB / wB, mF = (sumAll - sumB) / wF;
            double between = wB * wF * (mB - mF) * (mB - mF);
            if (between > best * (1 + 1e-9)) { best = between; t = tEnd = i; }
            else if (between >= best * (1 - 1e-9)) tEnd = i;
        }
        threshold = ((t + tEnd) / 2.0f + 0.5f) / 255.0f;
    }
    if (usedThreshold) *usedThreshold = threshold;
    // Marching squares over cells between pixel centres. Edge points are numbered: the top edge of
    // cell (x, y) is H(x, y), its left edge V(x, y).
    auto Hid = [&](int x, int y) { return (long long)(y * GW + x) * 2; };
    auto Vid = [&](int x, int y) { return (long long)(y * GW + x) * 2 + 1; };
    std::unordered_map<long long, Vector2> pos;
    std::unordered_map<long long, std::vector<long long>> nb;
    auto at = [&](int x, int y) { return v[y * GW + x]; };
    auto cut = [&](float a, float b) { float d = b - a; return std::fabs(d) < 1e-6f ? 0.5f : std::clamp((threshold - a) / d, 0.0f, 1.0f); };
    auto point = [&](int edge, int x, int y) -> long long {  // 0 top, 1 right, 2 bottom, 3 left
        long long id;
        Vector2 p;
        if (edge == 0) { id = Hid(x, y); p = {x + cut(at(x, y), at(x + 1, y)), (float)y}; }
        else if (edge == 2) { id = Hid(x, y + 1); p = {x + cut(at(x, y + 1), at(x + 1, y + 1)), (float)(y + 1)}; }
        else if (edge == 3) { id = Vid(x, y); p = {(float)x, y + cut(at(x, y), at(x, y + 1))}; }
        else { id = Vid(x + 1, y); p = {(float)(x + 1), y + cut(at(x + 1, y), at(x + 1, y + 1))}; }
        pos[id] = p;
        return id;
    };
    auto link = [&](long long a, long long b) { nb[a].push_back(b); nb[b].push_back(a); };
    static const int table[16][4] = {{-1, -1, -1, -1}, {3, 2, -1, -1}, {2, 1, -1, -1}, {3, 1, -1, -1},
                                     {0, 1, -1, -1},   {0, 1, 3, 2},   {0, 2, -1, -1}, {3, 0, -1, -1},
                                     {3, 0, -1, -1},   {0, 2, -1, -1}, {3, 0, 2, 1},   {0, 1, -1, -1},
                                     {3, 1, -1, -1},   {2, 1, -1, -1}, {3, 2, -1, -1}, {-1, -1, -1, -1}};
    for (int y = 0; y + 1 < GH; y++)
        for (int x = 0; x + 1 < GW; x++) {
            int c = (at(x, y) < threshold ? 8 : 0) | (at(x + 1, y) < threshold ? 4 : 0) |
                    (at(x + 1, y + 1) < threshold ? 2 : 0) | (at(x, y + 1) < threshold ? 1 : 0);
            for (int k = 0; k < 4 && table[c][k] >= 0; k += 2) link(point(table[c][k], x, y), point(table[c][k + 1], x, y));
        }
    // Walk the loops
    std::unordered_map<long long, bool> done;
    float k = 1, ox = 0, oy = 0;
    std::vector<Polygon2> raw;
    for (auto& [start, list] : nb) {
        if (done[start] || list.size() != 2) continue;
        Polygon2 loop;
        long long prev = -1, cur = start;
        while (true) {
            done[cur] = true;
            loop.push_back(pos[cur]);
            const std::vector<long long>& n = nb[cur];
            long long next = n[0] != prev ? n[0] : (n.size() > 1 ? n[1] : -1);
            if (next < 0 || next == start || done[next]) break;
            prev = cur;
            cur = next;
        }
        if (loop.size() < 3 || std::fabs(signedArea(loop)) < 4.0f) continue;  // specks
        raw.push_back(simplifyLoop(loop, 0.2f));
    }
    if (raw.empty()) return loops;
    float lo = 1e30f, hi = -1e30f, loY = 1e30f, hiY = -1e30f;
    for (const Polygon2& l : raw)
        for (Vector2 p : l) { lo = std::min(lo, p.x); hi = std::max(hi, p.x); loY = std::min(loY, p.y); hiY = std::max(hiY, p.y); }
    k = hi > lo ? widthMm / (hi - lo) : 1;
    ox = (lo + hi) / 2;
    oy = (loY + hiY) / 2;
    for (Polygon2& l : raw) {
        Polygon2 out;
        for (Vector2 p : l) out.push_back({(p.x - ox) * k, -(p.y - oy) * k});
        if (out.size() >= 3) loops.push_back(out);
    }
    return loops;
}
