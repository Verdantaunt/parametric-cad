#include "GifWriter.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <unordered_map>

namespace {

// The fixed palette: 216 colours (6 levels per channel) then 40 greys.
std::array<std::array<uint8_t, 3>, 256> makePalette() {
    std::array<std::array<uint8_t, 3>, 256> p{};
    int i = 0;
    for (int r = 0; r < 6; r++)
        for (int g = 0; g < 6; g++)
            for (int b = 0; b < 6; b++) p[i++] = {(uint8_t)(r * 51), (uint8_t)(g * 51), (uint8_t)(b * 51)};
    for (int k = 0; k < 40; k++) {
        uint8_t v = (uint8_t)((k * 255 + 19) / 39);
        p[i++] = {v, v, v};
    }
    return p;
}

// Nearest palette entry for every colour with 5 bits per channel.
std::vector<uint8_t> makeLookup(const std::array<std::array<uint8_t, 3>, 256>& pal) {
    std::vector<uint8_t> lut(32 * 32 * 32);
    for (int r = 0; r < 32; r++)
        for (int g = 0; g < 32; g++)
            for (int b = 0; b < 32; b++) {
                int R = r * 255 / 31, G = g * 255 / 31, B = b * 255 / 31, best = 0, bestD = 1 << 30;
                for (int i = 0; i < 256; i++) {
                    int dr = R - pal[i][0], dg = G - pal[i][1], db = B - pal[i][2];
                    int d = 2 * dr * dr + 4 * dg * dg + db * db;  // green counts most, as for eyes
                    if (d < bestD) { bestD = d; best = i; }
                }
                lut[(r << 10) | (g << 5) | b] = (uint8_t)best;
            }
    return lut;
}

struct Bits {
    std::vector<uint8_t> out;
    uint32_t acc = 0;
    int n = 0;
    void put(int code, int size) {
        acc |= (uint32_t)code << n;
        n += size;
        while (n >= 8) { out.push_back((uint8_t)(acc & 255)); acc >>= 8; n -= 8; }
    }
    void flush() {
        if (n > 0) out.push_back((uint8_t)(acc & 255));
        acc = 0;
        n = 0;
    }
};

// LZW with 8-bit pixels: clear code 256, end code 257, codes up to 12 bits.
std::vector<uint8_t> lzw(const std::vector<uint8_t>& px) {
    const int clear = 256, eoi = 257;
    Bits bits;
    std::unordered_map<uint32_t, int> dict;
    dict.reserve(8192);
    int size = 9, maxCode = eoi;
    bits.put(clear, size);
    int prefix = px.empty() ? 0 : px[0];
    for (size_t i = 1; i < px.size(); i++) {
        uint32_t key = ((uint32_t)prefix << 8) | px[i];
        auto it = dict.find(key);
        if (it != dict.end()) { prefix = it->second; continue; }
        bits.put(prefix, size);
        dict[key] = ++maxCode;
        if (maxCode >= (1 << size)) size++;
        if (maxCode == 4095) {
            bits.put(clear, 12);
            dict.clear();
            size = 9;
            maxCode = eoi;
        }
        prefix = px[i];
    }
    bits.put(prefix, size);
    bits.put(eoi, size);
    bits.flush();
    return bits.out;
}

void u16(std::vector<uint8_t>& o, int v) { o.push_back((uint8_t)(v & 255)); o.push_back((uint8_t)((v >> 8) & 255)); }

}  // namespace

bool writeGif(const std::string& path, int w, int h, const std::vector<std::vector<uint8_t>>& frames, int delayCs) {
    if (w <= 0 || h <= 0 || frames.empty()) return false;
    static const auto pal = makePalette();
    static const auto lut = makeLookup(pal);
    std::vector<uint8_t> o;
    const char* head = "GIF89a";
    o.insert(o.end(), head, head + 6);
    u16(o, w);
    u16(o, h);
    o.push_back(0xF7);  // global colour table, 8 bits, 256 entries
    o.push_back(0);
    o.push_back(0);
    for (const auto& c : pal) o.insert(o.end(), c.begin(), c.end());
    // loop forever (NETSCAPE2.0)
    const uint8_t loop[] = {0x21, 0xFF, 0x0B, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 0x03, 0x01, 0x00, 0x00, 0x00};
    o.insert(o.end(), loop, loop + sizeof(loop));
    std::vector<uint8_t> idx((size_t)w * h);
    for (const auto& f : frames) {
        if (f.size() < (size_t)w * h * 4) return false;
        for (size_t i = 0; i < idx.size(); i++)
            idx[i] = lut[((f[i * 4] >> 3) << 10) | ((f[i * 4 + 1] >> 3) << 5) | (f[i * 4 + 2] >> 3)];
        // graphic control: delay, no transparency
        o.push_back(0x21); o.push_back(0xF9); o.push_back(4); o.push_back(0x04);
        u16(o, delayCs);
        o.push_back(0); o.push_back(0);
        // image descriptor: the whole picture, no local colours
        o.push_back(0x2C);
        u16(o, 0); u16(o, 0); u16(o, w); u16(o, h);
        o.push_back(0);
        o.push_back(8);  // smallest code size
        std::vector<uint8_t> data = lzw(idx);
        for (size_t at = 0; at < data.size(); at += 255) {
            size_t n = std::min<size_t>(255, data.size() - at);
            o.push_back((uint8_t)n);
            o.insert(o.end(), data.begin() + at, data.begin() + at + n);
        }
        o.push_back(0);
    }
    o.push_back(0x3B);
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;
    bool ok = std::fwrite(o.data(), 1, o.size(), fp) == o.size();
    std::fclose(fp);
    return ok;
}
