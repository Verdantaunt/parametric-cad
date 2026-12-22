#pragma once
// A small calculator for number fields: 40/2 + 3, width * 2, sqrt(a^2 + b^2), sin(30) (degrees).

#include <functional>
#include <string>

using NameLookup = std::function<bool(const std::string& name, double& value)>;

// Returns false (with a short reason in error) if the text isn't a valid expression.
constexpr double kMaxNumber = 1e7;  // bigger ones are a slip of the finger (10 km), and break the maths
bool evalExpr(const std::string& text, const NameLookup& lookup, double& out, std::string& error);

// True if the text is just a plain number like "12.5" or "-3".
bool isPlainNumber(const std::string& text);

// True if the name can be used for a parameter (letters, digits, _; starts with a letter).
bool isValidName(const std::string& name);
