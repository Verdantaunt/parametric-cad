#include "DrawTemplates.h"
#include "Library.h"

#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace dwg {

Templates readTemplates(const std::string& path) {
    Templates t;
    std::string text;
    if (!lib::readFile(path, text)) return t;
    try {
        const json j = json::parse(text);
        if (j.contains("templates"))
            for (const auto& [name, look] : j.at("templates").items()) t.all[name] = look.dump();
        t.start = j.value("start", "");
        if (!t.all.count(t.start)) t.start.clear();
    } catch (const std::exception&) { return {}; }
    return t;
}

bool writeTemplates(const std::string& path, const Templates& t) {
    json j = {{"start", t.start}, {"templates", json::object()}};
    for (const auto& [name, look] : t.all) {
        try { j["templates"][name] = json::parse(look); } catch (const std::exception&) {}
    }
    return lib::writeFile(path, j.dump(1, ' ', false, json::error_handler_t::replace));
}

}  // namespace dwg
