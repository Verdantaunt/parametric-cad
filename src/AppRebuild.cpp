// Working out the part beside the drawing of the window: while an arrow is pulled, a number is typed or a dialog closes, the
// view goes on with the part as it was, and the new one takes its place when it is ready. Anything that needs the part as it is
// now (a click, a key) waits for it first (tendBuild).
//
// rebuild()      the part is as the design says when it returns
// rebuildSoon()  the same if that is quick; otherwise it is worked out on another thread. Only where nothing after the call
//                looks at the part, and only for changes that leave the list of steps as it is: m_build has one entry for each.

#include "App.h"
#include "raymath.h"

#include <algorithm>
#include <chrono>

struct App::BuildJob {
    std::future<Built> work;
    bool               again = false;  // the design has changed since it started
};

static std::vector<int> stepsOf(const Document& doc) {
    std::vector<int> ids;
    for (const Feature& f : doc.features) ids.push_back(f.id);
    return ids;
}

// Works out what `doc` makes. Only looks at what it is given: it also runs beside the rest of the program.
App::Built App::work(Document doc, const BuildAsk& ask, BuildMemory* memory) {
    const auto started = std::chrono::steady_clock::now();
    Built out;
    g_previewShell = ask.previewShell;
    if (ask.chooseFor >= 0) out.operation = operationFor(doc, ask.chooseFor, ask.hidden, memory);
    if (out.operation)
        if (Feature* f = doc.find(ask.chooseFor)) { f->cut = out.operation->cut; f->body = out.operation->body; }
    if (ask.upTo >= 0)  // rolled back: build as if the later features weren't there yet
        for (size_t i = ask.upTo; i < doc.features.size(); i++) doc.features[i].suppressed = true;
    out.part = buildModel(doc, memory);
    if (ask.faces) out.faces = buildModelBefore(doc, -1, memory);
    out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    if (m_monkeyCount > 0) out.doc = std::move(doc);
    return out;
}

void App::rebuildSoon() {
    if (m_job) { m_job->again = true; return; }
    if (m_builtSteps != stepsOf(m_doc)) { rebuild(); return; }
    if (m_buildSeconds > 0.25 && m_typedFrame == m_frame) { m_rebuildAt = GetTime() + 0.45; return; }
    BuildAsk ask = startBuild();
    ask.faces = m_mode == Mode::Model && ask.upTo < 0;  // (the mouse over the part asks for them right away)
    auto job = std::make_shared<BuildJob>();
    job->work = std::async(std::launch::async, [this, doc = m_doc, ask, memory = m_buildMemory] { return work(doc, ask, memory.get()); });
    m_job = job;
    m_jobStarted = GetTime();
    // Most are done before the next picture is due. (The random clicks always go on without it, so that this gets tried.)
    if (m_monkeyCount == 0 && job->work.wait_for(std::chrono::milliseconds(25)) == std::future_status::ready) landBuild();
}

void App::waitForBuild() const {
    if (m_job) m_job->work.wait();
}

BuildMemory* App::buildMemory() const {
    waitForBuild();
    return m_buildMemory.get();
}

// Lets go of a part that is being worked out: there will be another one. What it made is in the memory, so it wasn't for nothing.
void App::dropBuild() {
    if (!m_job) return;
    waitForBuild();
    m_job.reset();
}

// The part that was being worked out takes its place.
void App::landBuild() {
    if (!m_job) return;
    const std::shared_ptr<BuildJob> job = std::exchange(m_job, nullptr);
    Built built = job->work.get();
    if (m_builtSteps != stepsOf(m_doc)) { rebuild(); return; }  // it was for another list of steps
    finishBuild(std::move(built));
    if (!job->again) return;
    m_carryOn = true;  // (the same drag as before, also when the button was let go just now)
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) rebuildSoon();
    else rebuild();
    m_carryOn = false;
}

// Each frame, before anything else.
void App::tendBuild() {
    if (!m_job) return;
    bool now = m_monkeyCount > 0 || !m_screenshot.empty() || m_job->work.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    // turning the view and holding the button down can go on; everything else is about the part as it is now
    now = now || IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonReleased(MOUSE_BUTTON_LEFT) || IsFileDropped();
    now = now || (IsMouseButtonReleased(MOUSE_BUTTON_RIGHT) && !m_rightMoved);
    for (int key = KEY_SPACE; key <= KEY_KB_MENU && !now; key++) {
        if (key >= KEY_LEFT_SHIFT && key <= KEY_RIGHT_SUPER) continue;
        const bool ends = key == KEY_ENTER || key == KEY_KP_ENTER || key == KEY_TAB || key == KEY_ESCAPE || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
        now = (m_focusField < 0 || ends) && IsKeyPressed(key);  // (a number that is being typed waits for the last digit anyway)
    }
    if (now) landBuild();
}
