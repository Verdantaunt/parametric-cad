#include "Fits.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace fits {

namespace {

// Sizes over ... up to and including (mm). Most letters go by the 13 main steps, the ones far from the size by finer ones.
const float kMain[13] = {3, 6, 10, 18, 30, 50, 80, 120, 180, 250, 315, 400, 500};
const float kFine[25] = {3, 6, 10, 14, 18, 24, 30, 40, 50, 65, 80, 100, 120, 140, 160, 180, 200, 225, 250, 280, 315, 355, 400, 450, 500};

// The width of a tolerance, thousandths of a mm, grades 4 to 14
const int kGrade[11][13] = {
    {3, 4, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20},
    {4, 5, 6, 8, 9, 11, 13, 15, 18, 20, 23, 25, 27},
    {6, 8, 9, 11, 13, 16, 19, 22, 25, 29, 32, 36, 40},
    {10, 12, 15, 18, 21, 25, 30, 35, 40, 46, 52, 57, 63},
    {14, 18, 22, 27, 33, 39, 46, 54, 63, 72, 81, 89, 97},
    {25, 30, 36, 43, 52, 62, 74, 87, 100, 115, 130, 140, 155},
    {40, 48, 58, 70, 84, 100, 120, 140, 160, 185, 210, 230, 250},
    {60, 75, 90, 110, 130, 160, 190, 220, 250, 290, 320, 360, 400},
    {100, 120, 150, 180, 210, 250, 300, 350, 400, 460, 520, 570, 630},
    {140, 180, 220, 270, 330, 390, 460, 540, 630, 720, 810, 890, 970},
    {250, 300, 360, 430, 520, 620, 740, 870, 1000, 1150, 1300, 1400, 1550}};

// How far a shaft's tolerance is from the size: below it for c to h, above it for k to u
struct Row { char letter; int main[13]; };
const Row kBelow[] = {{'d', {20, 30, 40, 50, 65, 80, 100, 120, 145, 170, 190, 210, 230}},
                      {'e', {14, 20, 25, 32, 40, 50, 60, 72, 85, 100, 110, 125, 135}},
                      {'f', {6, 10, 13, 16, 20, 25, 30, 36, 43, 50, 56, 62, 68}},
                      {'g', {2, 4, 5, 6, 7, 9, 10, 12, 14, 15, 17, 18, 20}},
                      {'h', {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}}};
const Row kAbove[] = {{'k', {0, 1, 1, 1, 2, 2, 2, 3, 3, 4, 4, 4, 5}},
                      {'m', {2, 4, 6, 7, 8, 9, 11, 13, 15, 17, 20, 21, 23}},
                      {'n', {4, 8, 10, 12, 15, 17, 20, 23, 27, 31, 34, 37, 40}},
                      {'p', {6, 12, 15, 18, 22, 26, 32, 37, 43, 50, 56, 62, 68}}};
const int kC[25] = {60, 70, 80, 95, 95, 110, 110, 120, 130, 140, 150, 170, 180, 200, 210, 230, 240, 260, 280, 300, 330, 360, 400, 440, 480};
const int kR[25] = {10, 15, 19, 23, 23, 28, 28, 34, 34, 41, 43, 51, 54, 63, 65, 68, 77, 80, 84, 94, 98, 108, 114, 126, 132};
const int kS[25] = {14, 19, 23, 28, 28, 35, 35, 43, 43, 53, 59, 71, 79, 92, 100, 108, 122, 130, 140, 158, 170, 190, 208, 232, 252};
const int kU[25] = {18, 23, 28, 33, 33, 41, 48, 60, 70, 87, 102, 124, 144, 170, 190, 210, 236, 258, 284, 315, 350, 390, 435, 490, 540};

int stepOf(const float* steps, int n, float size) {
    for (int i = 0; i < n; i++) if (size <= steps[i] + 1e-4f) return i;
    return -1;
}

bool split(const std::string& cls, std::string& letter, int& grade) {
    size_t i = 0;
    while (i < cls.size() && std::isalpha((unsigned char)cls[i])) i++;
    letter = cls.substr(0, i);
    const std::string digits = cls.substr(i);
    if (letter.empty() || letter.size() > 2 || digits.empty() || digits.size() > 2) return false;
    for (char c : digits) if (!std::isdigit((unsigned char)c)) return false;
    grade = std::atoi(digits.c_str());
    const bool hole = std::isupper((unsigned char)letter[0]);
    for (char& c : letter) {
        if ((std::isupper((unsigned char)c) != 0) != hole) return false;
        c = (char)std::tolower((unsigned char)c);
    }
    static const std::string letters = "cdefghkmnprsu";
    return grade >= 4 && grade <= 14 && (letter == "js" || (letter.size() == 1 && letters.find(letter) != std::string::npos));
}

}  // namespace

const std::vector<Common> kHoles = {{"H7", "the usual hole"}, {"H8", "a wider hole"}, {"H11", "coarse"}, {"G7", "loose"}, {"F8", "runs freely"}, {"JS7", "in the middle"}, {"K7", "snug"}, {"N7", "tight"}, {"P7", "pressed in"}};
const std::vector<Common> kShafts = {{"h6", "slides"}, {"g6", "turns closely"}, {"f7", "runs freely"}, {"e8", "loose"}, {"h9", "keys, spacers"}, {"js6", "in the middle"}, {"k6", "snug"}, {"n6", "tight"}, {"p6", "pressed in"}, {"s6", "shrunk on"}};
const std::vector<Common> kPairs = {{"H7/g6", "turns closely"}, {"H7/h6", "slides"}, {"H8/f7", "runs freely"}, {"H7/k6", "snug"}, {"H7/n6", "tight"}, {"H7/p6", "pressed in"}, {"H7/s6", "shrunk on"}};

bool limits(const std::string& cls, float size, float& lower, float& upper) {
    std::string letter;
    int grade = 0;
    if (!split(cls, letter, grade) || size <= 0) return false;
    const int m = stepOf(kMain, 13, size), f = stepOf(kFine, 25, size);
    if (m < 0 || f < 0) return false;
    const bool hole = std::isupper((unsigned char)cls[0]);
    const int width = kGrade[grade - 4][m];
    float lo = 0, up = 0;
    if (letter == "js") {
        lo = -width / 2.0f;
        up = width / 2.0f;
    } else {
        const char c = letter[0];
        int below = -1, above = -1;
        for (const Row& r : kBelow) if (r.letter == c) below = r.main[m];
        for (const Row& r : kAbove) if (r.letter == c) above = r.main[m];
        if (c == 'c') below = kC[f];
        if (c == 'r') above = kR[f];
        if (c == 's') above = kS[f];
        if (c == 'u') above = kU[f];
        if (below >= 0) {  // the same distance for a hole, on the other side
            if (hole) { lo = (float)below; up = lo + width; }
            else { up = (float)-below; lo = up - width; }
        } else if (!hole) {
            lo = c == 'k' && grade > 7 ? 0.0f : (float)above;
            if (c == 'k' && size <= 3) lo = 0;
            up = lo + width;
        } else {
            // Tight holes: moved up a little, so that H7/p6 and P7/h6 are equally tight
            const int bend = c == 'k' || c == 'm' || c == 'n' ? 8 : 7;
            const float more = size > 3 && grade <= bend && grade > 4 ? (float)(width - kGrade[grade - 5][m]) : 0.0f;
            if (c == 'k' && grade > 8 && size > 3) return false;
            up = -(float)above + more;
            if (c == 'k' && size <= 3) up = 0;
            if (c == 'n' && grade > 8 && size > 3) up = 0;
            if (c == 'm' && grade == 6 && size > 250 && size <= 315) up = -9;
            lo = up - width;
        }
    }
    lower = lo / 1000;
    upper = up / 1000;
    return true;
}

bool pair(const std::string& text, std::string& hole, std::string& shaft) {
    const size_t cut = text.find('/');
    if (cut == std::string::npos) return false;
    hole = text.substr(0, cut);
    shaft = text.substr(cut + 1);
    std::string l;
    int g = 0;
    return split(hole, l, g) && split(shaft, l, g) && std::isupper((unsigned char)hole[0]) && std::islower((unsigned char)shaft[0]);
}

bool known(const std::string& text) {
    std::string a, b;
    int g = 0;
    return split(text, a, g) || pair(text, a, b);
}

}  // namespace fits
