#include "TextOutline.h"
#include <cmath>
#include <cstddef>
#include <map>
#include "raylib.h"

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "external/stb_truetype.h"  // ships with raylib

extern const unsigned char font_semibold[];

static std::map<std::string, std::string>& fontFiles() {
    static std::map<std::string, std::string> files;  // name -> the font file's bytes (stb_truetype reads them in place)
    return files;
}

bool registerFont(const std::string& name, const std::string& bytes) {
    stbtt_fontinfo test;
    const unsigned char* data = (const unsigned char*)bytes.data();
    int offset = stbtt_GetFontOffsetForIndex(data, 0);
    if (bytes.size() < 12 || offset < 0 || !stbtt_InitFont(&test, data, offset)) return false;
    fontFiles()[name] = bytes;
    return true;
}

std::vector<Polygon2> textOutline(const std::string& text, float height, const std::string& fontName,
                                  std::vector<GlyphSpan>* spans) {
    std::vector<Polygon2> loops;
    stbtt_fontinfo font;
    bool custom = false;
    if (!fontName.empty()) {
        auto it = fontFiles().find(fontName);
        if (it != fontFiles().end()) {
            const unsigned char* data = (const unsigned char*)it->second.data();
            custom = stbtt_InitFont(&font, data, stbtt_GetFontOffsetForIndex(data, 0)) != 0;
        }
    }
    if (!custom && !stbtt_InitFont(&font, font_semibold, stbtt_GetFontOffsetForIndex(font_semibold, 0))) return loops;
    float scale = stbtt_ScaleForPixelHeight(&font, height);
    float x = 0;
    int prev = 0;
    const char* s = text.c_str();
    while (*s) {
        int bytes = 1;
        int ch = GetCodepointNext(s, &bytes);  // UTF-8 -> codepoint
        s += bytes;
        int glyph = stbtt_FindGlyphIndex(&font, ch);
        if (prev) x += stbtt_GetGlyphKernAdvance(&font, prev, glyph) * scale;
        stbtt_vertex* verts = nullptr;
        int n = stbtt_GetGlyphShape(&font, glyph, &verts);
        int firstLoop = (int)loops.size();
        float startX = x;
        Polygon2 cur;
        float px = 0, py = 0;
        auto flush = [&]() {
            if (cur.size() >= 3) {
                // drop a repeated closing point
                if (std::fabs(cur.front().x - cur.back().x) < 1e-6f && std::fabs(cur.front().y - cur.back().y) < 1e-6f)
                    cur.pop_back();
                if (cur.size() >= 3) loops.push_back(cur);
            }
            cur.clear();
        };
        for (int i = 0; i < n; i++) {
            const stbtt_vertex& v = verts[i];
            float vx = x + v.x * scale, vy = v.y * scale;
            switch (v.type) {
            case STBTT_vmove:
                flush();
                cur.push_back({vx, vy});
                break;
            case STBTT_vline:
                cur.push_back({vx, vy});
                break;
            case STBTT_vcurve: {
                float cx = x + v.cx * scale, cy = v.cy * scale;
                for (int k = 1; k <= 8; k++) {
                    float t = k / 8.0f, a = (1 - t) * (1 - t), b = 2 * (1 - t) * t, c = t * t;
                    cur.push_back({a * px + b * cx + c * vx, a * py + b * cy + c * vy});
                }
                break;
            }
            case STBTT_vcubic: {
                float c1x = x + v.cx * scale, c1y = v.cy * scale, c2x = x + v.cx1 * scale, c2y = v.cy1 * scale;
                for (int k = 1; k <= 10; k++) {
                    float t = k / 10.0f, u = 1 - t;
                    float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
                    cur.push_back({a * px + b * c1x + c * c2x + d * vx, a * py + b * c1y + c * c2y + d * vy});
                }
                break;
            }
            }
            px = vx;
            py = vy;
        }
        flush();
        stbtt_FreeShape(&font, verts);
        int advance, lsb;
        stbtt_GetGlyphHMetrics(&font, glyph, &advance, &lsb);
        x += advance * scale;
        if (spans) spans->push_back({firstLoop, startX, x});
        prev = glyph;
    }
    return loops;
}
