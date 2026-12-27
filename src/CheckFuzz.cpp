// Self-check for damaged files: takes the built-in examples, spoils their saved text in random places and opens,
// builds, saves and opens them again. Nothing may crash or hang; an error message is fine.
//   --check --only damaged        a short round (also part of a full --check)
//   --check --fuzz SEED COUNT     as long a round as you like; the number of each case is printed when it takes long

#include "Check.h"
#include "Demos.h"
#include "Document.h"
#include "Modeler.h"
#include "Parameters.h"
#include "TimeLimit.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace {

using json = nlohmann::json;

void everyValue(json& j, std::vector<json*>& out) {
    if (!j.is_structured()) return;
    for (json& e : j) { out.push_back(&e); everyValue(e, out); }
}

// Pictures, fonts and meshes are kept as text that is mostly longer than everything else together.
std::string spoil(const std::string& good, std::mt19937& dice, std::string& how) {
    auto roll = [&](size_t n) { return (size_t)dice() % std::max<size_t>(1, n); };
    if (roll(12) == 0) { how = "cut short"; return good.substr(0, roll(good.size())); }
    if (roll(12) == 0) {
        std::string s = good;
        for (int k = 0; k < 3; k++) s[roll(s.size())] = (char)roll(256);
        how = "wrong bytes";
        return s;
    }
    json root = json::parse(good);
    how.clear();
    for (size_t n = 1 + roll(3); n > 0; n--) {
        std::vector<json*> all;
        everyValue(root, all);
        if (all.empty()) break;
        json& j = *all[roll(all.size())];
        static const json odd[] = {nullptr, 0, -1, 1, 1000000, 2147483647, -2147483648LL, 1e300, -1e30, 1e-30, 0.5, true, "", "abc", "1/0", json::array(), json::object(), json::array({1, 2}), 9999999999LL};
        const std::string was = j.dump(-1, ' ', false, json::error_handler_t::replace).substr(0, 60);
        if (j.is_array() && !j.empty() && roll(2)) {
            if (roll(2)) j.erase(j.begin() + (long)roll(j.size()));
            else j.push_back(json(j[roll(j.size())]));
            how += "[" + was + " longer or shorter] ";
        } else if (j.is_object() && !j.empty() && roll(2)) {
            auto it = j.begin();
            std::advance(it, (long)roll(j.size()));
            how += "[without " + it.key() + "] ";
            j.erase(it);
        } else if (j.is_number() && roll(2)) {
            j = j.get<double>() * (roll(2) ? -1 : 1000);
            how += "[" + was + " -> " + j.dump() + "] ";
        } else {
            j = odd[roll(std::size(odd))];
            how += "[" + was + " -> " + j.dump() + "] ";
        }
    }
    return root.dump(1);
}

}  // namespace

int checkDamagedFiles(unsigned seed, int count, bool tell) {
    using clock = std::chrono::steady_clock;
    const double limitWas = g_stepSeconds;
    g_stepSeconds = 1;
    std::vector<std::string> good;
    for (int d : {1, 2, 3, 5, 6, 8, 10, 12, 14, 15, 17, 18, 20, 23, 24, 25, 28, 32, 33, 36, 37, 38, 39})
        if (d <= kDemoCount) good.push_back(saveDocument(makeDemo(d)));
    for (int k = 0; k < 6; k++) good.push_back(togetherFile());  // (more often: it holds the most)
    int opened = 0, bad = 0;
    for (int n = 0; n < count; n++) {
        std::mt19937 dice(seed + (unsigned)n);
        std::string how, error;
        const size_t which = dice() % good.size();
        const std::string text = spoil(good[which], dice, how);
        if (tell) { std::fprintf(stderr, "case %u: part %zu %s\n", seed + (unsigned)n, which, how.c_str()); }
        const auto t0 = clock::now();
        Document doc;
        if (!loadDocument(text, doc, error)) {
            if (error.empty()) { bad++; std::printf("       - case %u: refused without a reason\n", seed + (unsigned)n); }
            continue;
        }
        opened++;
        applyParameters(doc);
        updateAttachedPlanes(doc);
        const BuildResult r = buildModel(doc);
        rememberPicks(doc, r);
        const std::string saved = saveDocument(doc);
        Document again;
        if (!loadDocument(saved, again, error)) { bad++; std::printf("       - case %u: opens, but not once it is saved: %s   %s\n", seed + (unsigned)n, error.c_str(), how.c_str()); }
        const double took = std::chrono::duration<double>(clock::now() - t0).count();
        if (took > 8) { bad++; std::printf("       - case %u: took %.1f s   %s\n", seed + (unsigned)n, took, how.c_str()); }
        std::fflush(stdout);
    }
    g_stepSeconds = limitWas;
    std::printf("%-26s %s (%d spoiled files, %d could still be opened)\n", "damaged-files", bad ? "FAILED" : "ok", count, opened);
    return bad ? 1 : 0;
}
