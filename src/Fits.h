#pragma once
// Limits and fits (ISO 286): what H7 or g6 means for a size.

#include <string>
#include <vector>

namespace fits {

// "H7" on 20 mm: lower = 0, upper = 0.021 (mm). A capital letter is a hole, a small one a shaft.
// false = there is no such class for this size (up to 500 mm, grades 4 to 14).
bool limits(const std::string& cls, float size, float& lower, float& upper);
// "H7/g6": the hole and the shaft. false = not two classes.
bool pair(const std::string& text, std::string& hole, std::string& shaft);
// Written like one class or a pair of them?
bool known(const std::string& text);

struct Common { const char* cls; const char* what; };
extern const std::vector<Common> kHoles, kShafts, kPairs;  // what the lists offer, most used first

}  // namespace fits
