#pragma once
// A small calculator for number fields: 40/2 + 3, width * 2, sqrt(a^2 + b^2), sin(30) (degrees).

#include <functional>
#include <string>
#include <vector>

using NameLookup = std::function<bool(const std::string& name, double& value)>;

// A number and what it is: a length (millimetres), an area, a volume... or just a number.
struct Quantity {
    double value = 0;
    float  dim = 0;  // how many lengths are multiplied in it: 1 = a length, 2 = an area, 0 = a plain number or an angle
};
using QuantityLookup = std::function<bool(const std::string& name, Quantity& value)>;

// Returns false (with a short reason in error) if the text isn't a valid expression.
constexpr double kMaxNumber = 1e7;  // bigger ones are a slip of the finger (10 km), and break the maths
bool evalExpr(const std::string& text, const NameLookup& lookup, double& out, std::string& error);
// The same for a length in another unit, `unit` mm long: "2 + 1" is then three of those, and "wall + 1" one more than the
// wall, but "wall * 2" is twice the wall. The answer is in mm.
bool evalExpr(const std::string& text, const QuantityLookup& lookup, double unit, double& out, std::string& error);

// The names a formula uses (not the functions), and a formula with one of them called something else.
std::vector<std::string> namesIn(const std::string& text);
std::string              replaceName(const std::string& text, const std::string& from, const std::string& to);

// True if the text is just a plain number like "12.5" or "-3".
bool isPlainNumber(const std::string& text);

// True if the name can be used for a parameter (letters, also those of other languages, digits, _; starts with a letter).
bool isValidName(const std::string& name);
