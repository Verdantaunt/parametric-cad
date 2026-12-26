#pragma once
// Parameters and formulas. Every number of a design has a name, so that one dimension can use another: type
// "Extrude1_distance / 2", or click the number in the Parameters window. A name is made from its step until somebody uses
// it. From then on it is kept in the file and stays the same, also when the step gets another name.

#include "Document.h"
#include <string>
#include <vector>

enum class NumberKind { Length, Angle, Plain };

// One number of the design that a formula can use
struct NumberInfo {
    int         feature = 0;         // where it is: place in Document::features ...
    int         shape = -1;          // ... in its shapes (-1 = it belongs to the step itself)
    int         rule = -1;           // ... in its rules (a sketch dimension)
    std::string key;                 // its name in `exprs`
    std::string name;                // "Extrude1_distance", or what the user called it
    bool        named = false;       // ... and that is in the file
    std::string label;               // "Distance"
    NumberKind  kind = NumberKind::Length;
    bool        measured = false;    // a dimension that only shows its value
    float       value = 0;           // as the user sees it (see shownFlipped)
    std::string expr;                // ... also this, "" = a plain number
    bool        whole = false;       // a count
};
// The numbers that are in use, in the order of the timeline. (Not the taper of a step without one.)
std::vector<NumberInfo> documentNumbers(const Document& doc);
float*      numberAt(Document& doc, const NumberInfo& n);  // nullptr: it isn't there, or it is a count
// Change one, as if it was typed: a number or a formula, "" when done, otherwise what is wrong with it.
std::string setNumber(Document& doc, const NumberInfo& n, const std::string& text);
// Call one something else. The formulas that use it follow. "" when done, otherwise why it can't be called that.
std::string nameNumber(Document& doc, const NumberInfo& n, const std::string& name);
std::string  numberName(const Document& doc, const float* p);                       // "" = nobody gave it one
void         setNumberName(Document& doc, const float* p, const std::string& name);  // ... the formulas follow
bool         nameTaken(const Document& doc, const std::string& name);  // by a parameter or a number
void         renameInFormulas(Document& doc, const std::string& from, const std::string& to);
int          usesOf(const Document& doc, const std::string& name);     // how many formulas use it

// The units a parameter can have: "" = mm. Its value is always kept in mm (degrees for "deg").
struct UnitInfo { const char* id; const char* label; double mm; };
extern const std::vector<UnitInfo> kUnits;
double      unitSize(const std::string& unit);       // mm in one of them (1 for degrees and plain numbers)
const char* unitLabel(const std::string& unit);
bool        unitIsLength(const std::string& unit);

// Evaluate the parameters, then put every formula's result into its number. The order they stand in doesn't matter.
// Returns the first problem found (empty if all fine).
std::string applyParameters(Document& doc);
// What a formula gives now. self: the number it is for, so that it can't use itself.
bool        evalWithParams(const Document& doc, const std::string& text, double& out, std::string& error, const float* self = nullptr);
// What was taken out of `now` since `before` had a name that formulas use: they become plain numbers, with the value they had.
void        dropGoneNumbers(const Document& before, Document& now);
