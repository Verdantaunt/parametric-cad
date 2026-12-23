#include "Expr.h"
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace {

struct Parser {
    const std::string& s;
    const NameLookup&  lookup;
    size_t             i = 0;
    std::string        error;

    void skip() { while (i < s.size() && std::isspace((unsigned char)s[i])) i++; }
    bool eat(char c) {
        skip();
        if (i < s.size() && s[i] == c) { i++; return true; }
        return false;
    }
    bool fail(const std::string& e) { if (error.empty()) error = e; return false; }

    bool expr(double& v) {  // sum
        if (!term(v)) return false;
        while (true) {
            if (eat('+')) { double r; if (!term(r)) return false; v += r; }
            else if (eat('-')) { double r; if (!term(r)) return false; v -= r; }
            else return true;
        }
    }
    bool term(double& v) {  // product
        if (!power(v)) return false;
        while (true) {
            if (eat('*')) { double r; if (!power(r)) return false; v *= r; }
            else if (eat('/')) {
                double r;
                if (!power(r)) return false;
                if (std::fabs(r) < 1e-12) return fail("Division by zero");
                v /= r;
            } else return true;
        }
    }
    bool power(double& v) {
        if (!unary(v)) return false;
        if (eat('^')) { double r; if (!power(r)) return false; v = std::pow(v, r); }
        return true;
    }
    bool unary(double& v) {
        if (eat('-')) { if (!unary(v)) return false; v = -v; return true; }
        if (eat('+')) return unary(v);
        return atom(v);
    }
    bool atom(double& v) {
        skip();
        if (i >= s.size()) return fail("Something is missing at the end");
        char c = s[i];
        if (c == '(') {
            i++;
            if (!expr(v)) return false;
            if (!eat(')')) return fail("A ')' is missing");
            return true;
        }
        if (std::isdigit((unsigned char)c) || c == '.' || c == ',') {
            std::string num;
            while (i < s.size() && (std::isdigit((unsigned char)s[i]) || s[i] == '.' || s[i] == ',')) {
                num += s[i] == ',' ? '.' : s[i];
                i++;
            }
            v = std::atof(num.c_str());
            // 3/4" is a part of an inch, not 3 shared by 4 inches
            size_t k = i;
            std::string under;
            if (k < s.size() && s[k] == '/')
                for (k++; k < s.size() && std::isdigit((unsigned char)s[k]); k++) under += s[k];
            if (const double n = std::atof(under.c_str()); n > 0) {
                const size_t back = i;
                i = k;
                if (lengthUnit() == 25.4) { v *= 25.4 / n; return true; }
                i = back;
            }
            v *= lengthUnit();
            skipUnit();
            return true;
        }
        if (std::isalpha((unsigned char)c) || c == '_') {
            std::string name;
            while (i < s.size() && (std::isalnum((unsigned char)s[i]) || s[i] == '_')) name += s[i++];
            if (eat('(')) {
                double a;
                if (!expr(a)) return false;
                if (!eat(')')) return fail("A ')' is missing");
                const double d2r = 3.14159265358979323846 / 180.0;
                if (name == "sqrt") { if (a < 0) return fail("sqrt of a negative number"); v = std::sqrt(a); }
                else if (name == "sin") v = std::sin(a * d2r);
                else if (name == "cos") v = std::cos(a * d2r);
                else if (name == "tan") v = std::tan(a * d2r);
                else if (name == "abs") v = std::fabs(a);
                else if (name == "round") v = std::round(a);
                else if (name == "floor") v = std::floor(a);
                else if (name == "ceil") v = std::ceil(a);
                else return fail("Unknown function: " + name);
                return true;
            }
            if (name == "pi" || name == "PI") { v = 3.14159265358979323846; return true; }
            if (lookup && lookup(name, v)) { skipUnit(); return true; }
            return fail("Unknown name: " + name);
        }
        return fail(std::string("Unexpected '") + c + "'");
    }
    // "2 cm", "1.5in" or 3/4" behind a number: how many mm one is (1 = no such unit there)
    double lengthUnit() {
        size_t k = i;
        while (k < s.size() && s[k] == ' ') k++;
        for (auto [u, mm] : {std::pair<const char*, double>{"cm", 10}, {"m", 1000}, {"inch", 25.4}, {"in", 25.4}, {"\"", 25.4}}) {
            size_t n = std::string(u).size();
            if (s.compare(k, n, u) == 0 && (k + n >= s.size() || (!std::isalnum((unsigned char)s[k + n]) && s[k + n] != '_'))) { i = k + n; return mm; }
        }
        return 1;
    }
    void skipUnit() {
        // allow "10mm" or "30deg" or "30°"
        skip();
        for (const char* u : {"mm", "deg"}) {
            size_t n = std::string(u).size();
            if (s.compare(i, n, u) == 0 && (i + n >= s.size() || !std::isalnum((unsigned char)s[i + n]))) { i += n; return; }
        }
        if (s.compare(i, 2, "\xC2\xB0") == 0) i += 2;
    }
};

}  // namespace

bool evalExpr(const std::string& text, const NameLookup& lookup, double& out, std::string& error) {
    Parser p{text, lookup, 0, {}};
    double v = 0;
    if (!p.expr(v)) { error = p.error; return false; }
    p.skip();
    if (p.i != text.size()) { error = "Unexpected '" + text.substr(p.i, 1) + "'"; return false; }
    if (!std::isfinite(v)) { error = "Not a number"; return false; }
    if (std::fabs(v) > kMaxNumber) { error = "That number is too big"; return false; }
    out = v;
    return true;
}

bool isPlainNumber(const std::string& text) {
    size_t i = 0;
    while (i < text.size() && text[i] == ' ') i++;
    if (i < text.size() && (text[i] == '-' || text[i] == '+')) i++;
    bool digit = false;
    for (; i < text.size(); i++) {
        char c = text[i];
        if (std::isdigit((unsigned char)c)) digit = true;
        else if (c != '.' && c != ',' && c != ' ') return false;
    }
    return digit;
}

bool isValidName(const std::string& name) {
    if (name.empty() || !std::isalpha((unsigned char)name[0])) return false;
    for (char c : name)
        if (!std::isalnum((unsigned char)c) && c != '_') return false;
    if (name == "pi" || name == "mm" || name == "deg") return false;
    return true;
}
