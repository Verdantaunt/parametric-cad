#pragma once
// A small animated GIF writer: RGBA frames in, one .gif file out.
#include <cstdint>
#include <string>
#include <vector>

// Every frame is w * h * 4 bytes (RGBA, top row first). delayCs = time per frame in 1/100 s.
// Colours go through a fixed palette (a 6x6x6 colour cube plus 40 greys), which suits CAD pictures:
// mostly grey shading with a few colours. Loops forever. False if the file can't be written.
bool writeGif(const std::string& path, int w, int h, const std::vector<std::vector<uint8_t>>& frames, int delayCs);
