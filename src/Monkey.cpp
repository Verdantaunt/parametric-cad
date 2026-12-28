// Testing: --monkey SEED COUNT --library FOLDER clicks, drags and types at random, as fast as the app can draw.
// The same seed gives the same clicks. Along the way it checks that the design can be saved and opened
// again, and that the quick rebuild gives the same part as building everything.
// Needs its own library folder, because it saves, renames and deletes what it comes across.

#include "App.h"
#include "Demos.h"
#include "raymath.h"

#include <cmath>
#include <cstdio>

extern "C" void* glfwGetProcAddress(const char* name);  // from the GLFW inside raylib

namespace {

void play(int type, int a = 0, int b = 0) {
    AutomationEvent e{};
    e.type = type;
    e.params[0] = a;
    e.params[1] = b;
    PlayAutomationEvent(e);
}
// numbers of raylib's own event list (it is not in raylib.h)
enum { kKeyUp = 1, kKeyDown = 2, kButtonUp = 5, kButtonDown = 6, kMouse = 7, kWheel = 8 };

}  // namespace

void App::monkeyKey(int key, int with) {
    m_monkeyTodo.push_back([=] { if (with) play(kKeyDown, with); play(kKeyDown, key); });
    m_monkeyTodo.push_back([=] { play(kKeyUp, key); if (with) play(kKeyUp, with); });
}

// Nobody looks at the picture, so leave filling in the pixels out: many times as many clicks per second.
void App::monkeyStart() {
    SetTargetFPS(0);
    if (auto enable = (void (*)(unsigned))glfwGetProcAddress("glEnable")) enable(0x8C89 /* GL_RASTERIZER_DISCARD */);
}

void App::monkeyStep() {
    if (!m_monkeyTodo.empty()) {
        auto next = std::move(m_monkeyTodo.front());
        m_monkeyTodo.pop_front();
        next();
        return;
    }
    if (double took = GetTime() - m_monkeyTime; m_monkeyTime > 0 && took > 1.5) std::fprintf(stderr, "  SLOW: %.1f s\n", took);
    m_monkeyTime = GetTime();
    if (m_monkeyDone++ >= m_monkeyCount) {
        std::printf("monkey: %d actions, %d problems\n", m_monkeyCount, m_monkeyBad);
        m_quitRequested = true;
        return;
    }
    auto dice = [&](int n) { return (int)(m_monkeyDice() % (unsigned)n); };
    int w = GetScreenWidth(), h = GetScreenHeight();
    auto place = [&]() -> std::pair<int, int> {
        switch (dice(10)) {
        case 0: if (dice(4) == 0) return {dice(w), dice(60)};  // app bar and tabs, not too often: it leaves the design
                return {60 + 30 * dice((int)m_doc.features.size() + 3) + 30, h - 45};  // a feature in the timeline
        case 1: case 2: return {dice(w), 65 + dice(60)};  // tools
        case 3: return {w - 300 + dice(300), 130 + dice(h - 200)};  // the dialog on the right
        case 4: return {dice(260), 130 + dice(h - 200)};  // the browser
        case 5: return {dice(w), h - 100 + dice(100)};    // the timeline
        default: return {250 + dice(w - 550), 130 + dice(h - 230)};
        }
    };
    if (m_monkeyDone % 150 == 0) {  // something else to play with
        int demo = 1 + dice(kDemoCount);
        std::fprintf(stderr, "%d: example %d\n", m_monkeyDone, demo);
        openExample(demo);
        if (m_tabs.size() > 4) m_monkeyTodo.push_back([this] { for (DocTab& t : m_tabs) t.dirty = false; });
        return;
    }
    if (m_monkeyDone % 150 == 50) enterDrawing(true);  // a while with the drawing, which a random click seldom opens
    if (m_monkeyDone % 450 == 250) enterRender(true);
    auto [x, y] = place();
    m_monkeyTodo.push_back([=] { play(kMouse, x, y); });
    int what = dice(100);
    std::string did;
    if (what < 55) {
        int button = dice(8) ? 0 : 1, times = dice(8) ? 1 : 2;
        for (int i = 0; i < times; i++) {
            m_monkeyTodo.push_back([=] { play(kButtonDown, button); });
            m_monkeyTodo.push_back([=] { play(kButtonUp, button); });
        }
        did = (times == 2 ? "double click " : button ? "right click " : "click ") + std::to_string(x) + " " + std::to_string(y);
    } else if (what < 65) {
        auto [x2, y2] = place();
        int button = dice(5) ? 0 : 1 + dice(2), tx = x2, ty = y2;
        m_monkeyTodo.push_back([=] { play(kButtonDown, button); });
        for (int i = 1; i <= 3; i++) m_monkeyTodo.push_back([=] { play(kMouse, x + (tx - x) * i / 3, y + (ty - y) * i / 3); });
        m_monkeyTodo.push_back([=] { play(kButtonUp, button); });
        did = "drag " + std::to_string(x) + " " + std::to_string(y) + " to " + std::to_string(tx) + " " + std::to_string(ty);
    } else if (what < 68) {
        int turn = dice(2) ? 1 : -1;
        m_monkeyTodo.push_back([=] { play(kWheel, 0, turn); });
        did = "wheel";
    } else if (what < 80) {
        static const char* words[] = {"5", "12.5", "0", "-3", "1e9", "width*2", "1/0", "((", "abc", "0.001", "360", "=", "a b", "\xC3\xB8", "20", "3"};
        std::string text = words[dice(16)];
        bool enter = dice(3) > 0;
        m_monkeyTodo.push_back([this, text] {
            for (size_t i = 0; i < text.size();) {
                int n = 1;
                m_monkeyChars.push_back(GetCodepointNext(text.c_str() + i, &n));
                i += n;
            }
        });
        if (enter) monkeyKey(KEY_ENTER);
        did = "type " + text;
    } else if (what < 90) {
        static const int keys[] = {KEY_ESCAPE, KEY_ESCAPE, KEY_ENTER, KEY_DELETE, KEY_TAB, KEY_BACKSPACE, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END, KEY_F1, KEY_SPACE};
        int key = keys[dice(14)];
        monkeyKey(key);
        did = "key " + std::to_string(key);
    } else if (what >= 94) {  // most tools have a small button and a list: random clicks rarely get that far
        const int kind = dice(4);
        if (kind == 0) {  // a line of a right-click menu
            const int pick = dice(3) == 0 ? 9850 + dice(20) : dice(3) == 0 ? 9410 + dice(20) : 5000 + dice(110);
            m_monkeyTodo.push_back([this, pick] { m_menuPick = pick; });
            did = "menu line " + std::to_string(pick);
        } else {  // any tool there is, then a few clicks for what it works on, and often OK
            indexCommands();
            std::vector<const CmdEntry*> tools;
            for (const auto& [id, e] : m_cmdIndex) if (e.enabled && (e.ctx == kCtxDrawing) == m_drawingWs && (e.ctx == kCtxSketch) == (m_mode == Mode::Sketch)) tools.push_back(&e);
            if (tools.empty()) return;
            const CmdEntry tool = *tools[dice((int)tools.size())];
            m_monkeyTodo.push_back([this, tool] { runCommand(tool); });
            did = "tool " + std::to_string(tool.id) + " " + tool.label;
            for (int k = dice(4); k > 0; k--) {
                const int px = w / 2 - 150 + dice(300), py = h / 2 - 120 + dice(240);
                for (int e : {(int)kMouse, (int)kButtonDown, (int)kButtonUp}) m_monkeyTodo.push_back([=] { play(e, e == kMouse ? px : 0, e == kMouse ? py : 0); });
                did += ", click " + std::to_string(px) + " " + std::to_string(py);
            }
            if (dice(3)) { monkeyKey(KEY_ENTER); did += ", Enter"; }
        }
    } else {
        static const int keys[] = {KEY_Z, KEY_Z, KEY_Z, KEY_Y, KEY_C, KEY_V, KEY_D, KEY_A, KEY_S, KEY_T, KEY_K, KEY_N, KEY_W, KEY_E, KEY_TAB, KEY_H, KEY_X};
        bool ctrl = dice(2);
        int key = ctrl ? keys[dice(17)] : KEY_A + dice(26);
        monkeyKey(key, ctrl ? KEY_LEFT_CONTROL : 0);
        did = std::string(ctrl ? "ctrl+" : "") + (char)key;
    }
    std::fprintf(stderr, "%d: %s\n", m_monkeyDone, did.c_str());
    if (m_monkeyDone % 200 == 0)
        std::fprintf(stderr, "  now: %zu tabs, %zu features, %zu bodies, %d rebuilds, %zu undo steps, mode %d%s%s%s\n", m_tabs.size(), m_doc.features.size(), m_build.bodyIds.size(), m_buildCount,
                     m_undo.size(), (int)m_mode, m_home ? ", home" : "", m_drawingWs ? ", drawing" : "", m_renderWs ? ", render" : "");
    if (m_monkeyDone % 20) return;
    // a few steps back and forward again end up where they started
    if (m_mode == Mode::Model && !m_drawingWs && !m_renderWs && !m_home && !m_undo.empty()) {
        const std::string was = ::saveDocument(m_doc);
        const std::vector<BodyStats> before = bodyStats(m_build);
        const std::vector<std::string> errors = m_build.errors;
        const int n = std::min((int)m_undo.size(), 1 + dice(4)), marker = m_rollback;
        for (int k = 0; k < n; k++) undo();
        for (int k = 0; k < n; k++) redo();
        const std::vector<BodyStats> after = bodyStats(m_build);
        bool same = before.size() == after.size() && errors == m_build.errors;
        for (size_t k = 0; same && k < after.size(); k++) same = std::fabs(before[k].volume - after[k].volume) <= 1e-3 * std::max(1.0, std::fabs(before[k].volume));
        const std::string now = ::saveDocument(m_doc);
        size_t at = 0;
        while (at < was.size() && at < now.size() && was[at] == now[at]) at++;
        const size_t from = at > 120 ? at - 120 : 0;
        if (!same && m_rollback == marker)  // (the last decimals of a pick may differ)
            monkeyProblem(std::to_string(n) + " undo and redo change the part: ..." + was.substr(from, 200) + "\n  became ..." + now.substr(from, 200));
    }
    // the design, saved and opened again, is the same design
    std::string text = ::saveDocument(m_doc), error;
    Document back;
    if (!loadDocument(text, back, error)) monkeyProblem("can't open what was saved: " + error);
    else if (std::string again = ::saveDocument(back); again != text) {
        size_t at = 0;
        while (at < text.size() && at < again.size() && text[at] == again[at]) at++;
        size_t from = at > 80 ? at - 80 : 0;
        monkeyProblem("changed by saving: ..." + text.substr(from, 160) + "\n  became ..." + again.substr(from, 160));
    }
}

void App::monkeyProblem(const std::string& what) {
    m_monkeyBad++;
    std::fprintf(stderr, "MONKEY PROBLEM after action %d: %s\n", m_monkeyDone, what.c_str());
}

// Building everything must give what the quick rebuild gave. Returns the seconds it took.
double App::monkeyCompare(const Document& doc, const BuildResult& quick) {
    double started = GetTime();
    BuildResult full = buildModel(doc);
    std::vector<BodyStats> a = bodyStats(quick), b = bodyStats(full);
    bool same = quick.errors == full.errors && quick.bodyIds == full.bodyIds && quick.lostEdges.size() == full.lostEdges.size() && a.size() == b.size();
    for (size_t k = 0; same && k < a.size(); k++) same = std::fabs(a[k].volume - b[k].volume) <= 1e-3 * std::max(1.0, std::fabs((double)b[k].volume));
    if (!same) for (size_t k = 0; k < std::min(quick.errors.size(), full.errors.size()); k++)
        if (quick.errors[k] != full.errors[k]) std::fprintf(stderr, "  %s: '%s' / '%s'\n", doc.features[k].name.c_str(), quick.errors[k].c_str(), full.errors[k].c_str());
    if (!same) for (size_t k = 0; k < std::min(a.size(), b.size()); k++) std::fprintf(stderr, "  body %zu: volume %g / %g\n", k + 1, a[k].volume, b[k].volume);
    if (!same) monkeyProblem("the quick rebuild differs: " + std::to_string(quick.bodyIds.size()) + " / " + std::to_string(full.bodyIds.size()) + " bodies, " +
                             std::to_string(quick.tris.size()) + " / " + std::to_string(full.tris.size()) + " triangles");
    return GetTime() - started;
}
