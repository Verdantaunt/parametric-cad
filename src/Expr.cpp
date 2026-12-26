#include "Expr.h"
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace {

// Letters of names: a-z and the ones of other languages (two or more bytes each). Not the signs that begin with C2, like the degree sign.
bool letterAt(const std::string& s, size_t i) {
    if (i >= s.size()) return false;
    const unsigned char c = (unsigned char)s[i];
    if (c < 0x80) return std::isalpha(c) != 0;
    if (c >= 0xC0) return c != 0xC2;
    size_t k = i;  // in the middle of a letter: which one is it?
    while (k > 0 && ((unsigned char)s[k] & 0xC0) == 0x80) k--;
    return (unsigned char)s[k] >= 0xC0 && (unsigned char)s[k] != 0xC2;
}
bool wordAt(const std::string& s, size_t i) { return i < s.size() && (letterAt(s, i) || std::isdigit((unsigned char)s[i]) || s[i] == '_'); }

struct Parser {
    const std::string&    s;
    const QuantityLookup& lookup;
    double                unit = 1;  // of the lengths written without one
    size_t                i = 0;
    std::string           error;

    void skip() { while (i < s.size() && std::isspace((unsigned char)s[i])) i++; }
    bool eat(char c) {
        skip();
        if (i < s.size() && s[i] == c) { i++; return true; }
        return false;
    }
    bool fail(const std::string& e) { if (error.empty()) error = e; return false; }

    // Two numbers that are added or compared: a plain one beside a length is a length too
    void alike(Quantity& a, Quantity& b) const {
        if (a.dim == 0 && b.dim == 1) { a.value *= unit; a.dim = 1; }
        else if (b.dim == 0 && a.dim == 1) { b.value *= unit; b.dim = 1; }
    }

    bool expr(Quantity& v) {  // sum
        if (!term(v)) return false;
        while (true) {
            const bool plus = eat('+');
            if (!plus && !eat('-')) return true;
            Quantity r;
            if (!term(r)) return false;
            alike(v, r);
            v.value += plus ? r.value : -r.value;
        }
    }
    bool term(Quantity& v) {  // product
        if (!power(v)) return false;
        while (true) {
            if (eat('*')) { Quantity r; if (!power(r)) return false; v.value *= r.value; v.dim += r.dim; }
            else if (eat('/')) {
                Quantity r;
                if (!power(r)) return false;
                if (std::fabs(r.value) < 1e-12) return fail("Division by zero");
                v.value /= r.value;
                v.dim -= r.dim;
            } else return true;
        }
    }
    bool power(Quantity& v) {
        if (!unary(v)) return false;
        if (eat('^')) { Quantity r; if (!power(r)) return false; v.value = std::pow(v.value, r.value); v.dim *= (float)r.value; }
        return true;
    }
    bool unary(Quantity& v) {
        if (eat('-')) { if (!unary(v)) return false; v.value = -v.value; return true; }
        if (eat('+')) return unary(v);
        return atom(v);
    }
    bool atom(Quantity& q) {
        double& v = q.value;
        skip();
        if (i >= s.size()) return fail("Something is missing at the end");
        char c = s[i];
        if (c == '(') {
            i++;
            if (!expr(q)) return false;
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
                if (lengthUnit() == 25.4) { v *= 25.4 / n; q.dim = 1; return true; }
                i = back;
            }
            const size_t before = i;
            v *= lengthUnit();
            if (i != before || skipUnit()) q.dim = 1;
            return true;
        }
        if (letterAt(s, i) || c == '_') {
            std::string name;
            while (wordAt(s, i)) name += s[i++];
            if (eat('(')) return function(name, q);
            if (name == "pi" || name == "PI") { v = 3.14159265358979323846; return true; }
            if (lookup && lookup(name, q)) { skipUnit(); return true; }
            return fail("Unknown name: " + name);
        }
        return fail(std::string("Unexpected '") + c + "'");
    }
    bool function(const std::string& name, Quantity& q) {
        Quantity a, b;
        if (!expr(a)) return false;
        const bool two = eat(';');
        if (two && !expr(b)) return false;
        if (!eat(')')) return fail("A ')' is missing");
        if (name == "min" || name == "max") {
            if (!two) return fail("Write " + name + "(a; b), with a ; between the two");
            alike(a, b);
            q = (name == "min") == (a.value < b.value) ? a : b;
            return true;
        }
        if (two) return fail(name + " takes one number");
        const double d2r = 3.14159265358979323846 / 180.0;
        double& v = q.value;
        q.dim = 0;
        if (name == "sqrt") { if (a.value < 0) return fail("sqrt of a negative number"); v = std::sqrt(a.value); q.dim = a.dim / 2; }
        else if (name == "sin") v = std::sin(a.value * d2r);
        else if (name == "cos") v = std::cos(a.value * d2r);
        else if (name == "tan") v = std::tan(a.value * d2r);
        else if (name == "asin" || name == "acos") {
            if (std::fabs(a.value) > 1) return fail(name + " takes a number from -1 to 1");
            v = (name == "asin" ? std::asin(a.value) : std::acos(a.value)) / d2r;
        }
        else if (name == "atan") v = std::atan(a.value) / d2r;
        else if (name == "abs") { v = std::fabs(a.value); q.dim = a.dim; }
        else if (name == "round" || name == "floor" || name == "ceil") {  // to whole mm, or whole ones of the unit
            const double u = a.dim == 1 ? unit : 1;
            v = (name == "round" ? std::round(a.value / u) : name == "floor" ? std::floor(a.value / u) : std::ceil(a.value / u)) * u;
            q.dim = a.dim;
        }
        else return fail("Unknown function: " + name);
        return true;
    }
    // "2 cm", "1.5in" or 3/4" behind a number: how many mm one is (1 = no such unit there)
    double lengthUnit() {
        size_t k = i;
        while (k < s.size() && s[k] == ' ') k++;
        for (auto [u, mm] : {std::pair<const char*, double>{"cm", 10}, {"m", 1000}, {"inch", 25.4}, {"in", 25.4}, {"\"", 25.4}, {"ft", 304.8}}) {
            size_t n = std::string(u).size();
            if (s.compare(k, n, u) == 0 && !wordAt(s, k + n)) { i = k + n; return mm; }
        }
        return 1;
    }
    bool skipUnit() {  // allow "10mm" or "30deg" or "30\xC2\xB0". True when it was a length
        skip();
        for (const char* u : {"mm", "deg"}) {
            size_t n = std::string(u).size();
            if (s.compare(i, n, u) == 0 && (i + n >= s.size() || !std::isalnum((unsigned char)s[i + n]))) { i += n; return u[0] == 'm'; }
        }
        if (s.compare(i, 2, "\xC2\xB0") == 0) i += 2;
        return false;
    }
};

}  // namespace

bool evalExpr(const std::string& text, const QuantityLookup& lookup, double unit, double& out, std::string& error) {
    Parser p{text, lookup, unit, 0, {}};
    Quantity v;
    if (!p.expr(v)) { error = p.error; return false; }
    p.skip();
    if (p.i != text.size()) { error = "Unexpected '" + text.substr(p.i, 1) + "'"; return false; }
    if (v.dim == 0) v.value *= unit;
    if (!std::isfinite(v.value)) { error = "Not a number"; return false; }
    if (std::fabs(v.value) > kMaxNumber) { error = "That number is too big"; return false; }
    out = v.value;
    return true;
}

bool evalExpr(const std::string& text, const NameLookup& lookup, double& out, std::string& error) {
    QuantityLookup plain;
    if (lookup) plain = [&](const std::string& name, Quantity& q) { q.dim = 0; return lookup(name, q.value); };
    return evalExpr(text, plain, 1, out, error);
}

std::vector<std::string> namesIn(const std::string& text) {
    std::vector<std::string> out;
    for (size_t i = 0; i < text.size();) {
        if (std::isdigit((unsigned char)text[i]) || text[i] == '.' || text[i] == ',') {  // a number, with its unit
            while (i < text.size() && (std::isdigit((unsigned char)text[i]) || text[i] == '.' || text[i] == ',')) i++;
            size_t k = i;
            while (k < text.size() && text[k] == ' ') k++;
            size_t e = k;
            while (wordAt(text, e)) e++;
            const std::string unit = text.substr(k, e - k);
            if (unit == "mm" || unit == "cm" || unit == "m" || unit == "in" || unit == "inch" || unit == "ft" || unit == "deg") i = e;
            continue;
        }
        if (!letterAt(text, i) && text[i] != '_') { i++; continue; }
        const size_t from = i;
        while (wordAt(text, i)) i++;
        size_t k = i;
        while (k < text.size() && text[k] == ' ') k++;
        if (k < text.size() && text[k] == '(') continue;  // a function
        const std::string name = text.substr(from, i - from);
        if (name != "pi" && name != "PI") out.push_back(name);
    }
    return out;
}

std::string replaceName(const std::string& text, const std::string& from, const std::string& to) {
    std::string out;
    auto function = [&](size_t at) { while (at < text.size() && text[at] == ' ') at++; return at < text.size() && text[at] == '('; };
    for (size_t i = 0; i < text.size();) {
        if (!from.empty() && text.compare(i, from.size(), from) == 0 && (i == 0 || !wordAt(text, i - 1)) && !wordAt(text, i + from.size()) && !function(i + from.size())) {
            out += to;
            i += from.size();
        } else out += text[i++];
    }
    return out;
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
    if (!letterAt(name, 0)) return false;
    for (size_t i = 0; i < name.size(); i++)
        if (!wordAt(name, i)) return false;
    if (name == "pi" || name == "mm" || name == "deg") return false;
    return true;
}
