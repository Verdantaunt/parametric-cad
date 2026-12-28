// Things that move: the dialog of a joint, the motion study (sliders, play, gravity, a film of it), dragging parts by the
// joints they hang on, rigid groups, and the exploded view.

#include "App.h"
#include "FileDialog.h"
#include "GifWriter.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>

using namespace ui;

std::string fmt(float v);

namespace {

constexpr double kSwing = 4;    // seconds for back and forth, and for once round
const char* unitOf(const Feature& j, int way) { return dofTurns(j, way) ? "\xC2\xB0" : " mm"; }
bool endlessWay(const Feature& j, int way) { float lo, hi; dofLimits(j, way, lo, hi); return lo <= -kEndless; }

}  // namespace

const char* jointKind(int motion) {
    static const char* names[kJointKinds] = {"rigid", "turn", "slider", "hinge", "cylinder", "pin in slot", "planar", "ball"};
    return names[std::clamp(motion, 0, kJointKinds - 1)];
}

Icon jointIcon(int motion) {
    static const Icon icons[kJointKinds] = {Icon::Joint, Icon::TurnJoint, Icon::SliderJoint, Icon::Hinge, Icon::CylinderJoint, Icon::PinSlot, Icon::PlanarJoint, Icon::BallJoint};
    return icons[std::clamp(motion, 0, kJointKinds - 1)];
}

// ---------------------------------------------------------------------------
// Values and limits
// ---------------------------------------------------------------------------
const LoopModel& App::loops() {
    if (m_loopsFor != m_buildCount) {
        m_loops = prepareLoops(m_doc, m_build);
        m_loopsFor = m_buildCount;
    }
    return m_loops;
}

void App::ensureMotionLimits() {
    if (m_limitsValid) return;
    m_studyLimits.clear();
    for (const Feature* j : movingJoints(m_doc, m_build))
        for (int way = 0; way < dofCount(*j); way++) {
            const int key = dofKey(j->id, way);
            if (dofFollows(m_doc, *j, way) || loops().follows(key)) continue;
            float lo, hi;
            freeRange(m_doc, m_build, *j, lo, hi, 48, way);
            m_studyLimits[key] = {lo, hi};
        }
    m_limitsValid = true;
}

float App::clampJoint(const Feature& j, float v, int way) {
    float lo, hi;
    dofLimits(j, way, lo, hi);
    if (m_studyContact) {
        ensureMotionLimits();
        if (auto it = m_studyLimits.find(dofKey(j.id, way)); it != m_studyLimits.end()) { lo = it->second.first; hi = it->second.second; }
    }
    return std::clamp(v, lo, std::max(lo, hi));
}

// Puts one value of the motion study there. In a loop the others follow; false when the loop can't get there.
bool App::putJoint(int key, float v) {
    JointValues next = m_jointValues;
    next[key] = v;
    if (loops().has(key)) {
        std::vector<int> hold = {key};
        if (!loops().follows(key))
            for (int k : loops().keys) if (k != key && !loops().follows(k)) hold.push_back(k);
        if (solveLoops(m_doc, loops(), next, hold) > kLoopClosed) return false;
    }
    m_jointValues = next;
    return true;
}

// The pose of the motion study, or of a drag, becomes the model's own.
void App::keepPose(const JointValues& values, const std::vector<int>& hold) {
    std::vector<std::pair<int, float>> set;
    for (const Feature* j : movingJoints(m_doc, m_build))
        for (int way = 0; way < dofCount(*j); way++) {
            if (way && dofFollows(m_doc, *j, way)) continue;  // (a screw's slide is worked out from its turn)
            float to = jointValue(m_doc, *j, values, way);
            if (endlessWay(*j, way) && !j->screwPitch && std::none_of(m_doc.features.begin(), m_doc.features.end(), [&](const Feature& o) { return o.linkJoint == j->id; }))
                to -= 360 * std::floor((to + 1e-3f) / 360);  // (which time round it is doesn't matter)
            if (std::fabs(to - jointValue(m_doc, *j, {}, way)) > 1e-4f) set.push_back({dofKey(j->id, way), to});
        }
    if (set.empty()) return;
    beginChange();
    followFromNow(m_doc, m_build);
    for (auto [key, to] : set) {
        Feature& f = *m_doc.find(dofJoint(key));
        if (dofWay(key) == 0 && f.motion == 4 && f.screwPitch) f.distance += f.screwPitch * (to - f.angle) / 360;
        setRest(f, dofWay(key), to);
    }
    m_doc.loopHold = hold;
    m_dirty = true;
    rebuild();
    updateTitle();
}

// ---------------------------------------------------------------------------
// Motion study
// ---------------------------------------------------------------------------
void App::resetMotion() {
    m_motionPlaying = m_gravityOn = false;
    m_jointValues.clear();
    m_jointSpeeds.clear();
    m_studyBack.clear();
    m_studyNote.clear();
}

void App::openMotionStudy(bool open) {
    if (open) needWholePart();
    m_studyOpen = open;
    m_motionOnly = -1;
    m_studyDrag = -1;
    m_studyScroll = 0;
    resetMotion();
    if (open) m_designTab = 2;  // the SIMULATE tab has the Play / Gravity buttons
}

void App::playMotion(bool on, int only) {
    m_motionPlaying = on;
    m_motionOnly = only;
    m_gravityOn = false;
    m_studyBack.clear();
    m_studyTime = 0;
    if (!on) return;
    // carry on from where the first joint stands now, so Play doesn't jump
    for (const Feature* j : movingJoints(m_doc, m_build)) {
        if (dofFollows(m_doc, *j, 0) || loops().follows(j->id) || endlessWay(*j, 0) || (only >= 0 && j->id != only)) continue;
        const float span = j->motionMax - j->motionMin;
        const float s = std::fabs(span) > 1e-6f ? std::clamp((jointValue(m_doc, *j, m_jointValues) - j->motionMin) / span, 0.0f, 1.0f) : 0;
        m_studyTime = std::acos(1 - 2 * s) * kSwing / (2 * PI);
        break;
    }
}

void App::updateMotion(float dt) {
    if (m_scriptJoint >= 0) {  // testing: --joint ID VALUE puts one joint there and opens the study
        m_studyOpen = true;
        putJoint(m_scriptJoint, m_scriptJointValue);
        m_scriptJoint = -1;
    }
    updateExplode(dt);
    if (!m_motionPlaying && !m_studyOpen) return;
    dt = std::min(dt, 0.05f) * m_studySpeed;  // a slow frame doesn't make parts jump
    if (m_gravityOn) {
        if (m_gravityModel.empty()) {
            std::map<int, std::pair<float, float>> limits;
            if (m_studyContact) { ensureMotionLimits(); limits = m_studyLimits; }
            m_gravityModel = prepareGravity(m_doc, m_build, limits);
        }
        gravityStep(m_doc, m_build, m_gravityModel, m_jointValues, m_jointSpeeds, dt);
    } else if (m_motionPlaying) {
        // From From to To and back every 4 seconds, and what turns all the way round goes once round in that time. With
        // contact on, parts stop where they touch.
        m_studyTime += dt;
        m_studyNote.clear();
        for (const Feature* j : movingJoints(m_doc, m_build)) for (int way = 0; way < dofCount(*j); way++) {
            const int key = dofKey(j->id, way);
            if (dofFollows(m_doc, *j, way) || (m_motionOnly >= 0 && j->id != m_motionOnly)) continue;
            if (loops().follows(key) && m_motionOnly < 0) continue;
            const float now = jointValue(m_doc, *j, m_jointValues, way);
            float want;
            if (endlessWay(*j, way)) want = now + (m_studyBack.count(key) ? -1 : 1) * 360 / (float)kSwing * dt;
            else {
                float from = way ? j->wayMin[way - 1] : j->motionMin, to = way ? j->wayMax[way - 1] : j->motionMax;
                want = from + (to - from) * (0.5f - 0.5f * (float)std::cos(m_studyTime * 2 * PI * (way + 1) / kSwing));  // (each way at its own pace)
            }
            const float v = m_studyOpen ? clampJoint(*j, want, way) : want;
            const bool stopped = std::fabs(v - want) > 1e-3f, there = putJoint(key, v);
            if (!stopped && there) continue;
            m_studyNote = j->name + (there ? " stops: it touches another body" : " can't get further: the loop it is in stops it");
            if (endlessWay(*j, way)) { if (!m_studyBack.erase(key)) m_studyBack.insert(key); }  // then the other way
        }
    }
}

// A film of the study: what Play does, four seconds that repeat.
bool App::renderMotion(const std::string& path) {
    const int frames = 60, W = 640, H = std::min(480, std::max(240, (int)(640.0f * GetScreenHeight() / std::max(1, GetScreenWidth()))));
    const JointValues was = m_jointValues;
    const float speed = std::exchange(m_studySpeed, 1.0f), explode = m_explode;
    const bool playing = m_motionPlaying, apart = m_explodeOn && m_explodePlay;
    const int only = m_motionOnly;
    if (apart) m_explodeTime = 0;
    else playMotion(true, only);
    std::vector<std::vector<uint8_t>> pics;
    for (int k = 0; k < frames; k++) {
        const float step = (float)(kSwing / frames);  // (updateMotion takes no more than 0.05 s at a time)
        for (int half = 0; half < 2; half++) updateMotion(step / 2);
        Image img = renderView(W, H);
        if (!img.data) break;
        ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        const uint8_t* d = (const uint8_t*)img.data;
        pics.emplace_back(d, d + (size_t)W * H * 4);
        UnloadImage(img);
    }
    m_studySpeed = speed;
    m_motionPlaying = playing;
    m_jointValues = was;
    m_explode = explode;
    return (int)pics.size() == frames && writeGif(path, W, H, pics, 7);
}

void App::exportMotion() {
    const std::string path = askExportFile("Animated GIF", "gif", m_explodeOn && m_explodePlay ? "exploded.gif" : "motion.gif");
    if (!path.empty()) m_motionFilm = path;
}

// Motion study: a slider and a number for every way a joint can move, Play, Gravity (let go) and Contact.
void App::drawMotionStudyPanel() {
    if (!m_studyOpen) return;
    const std::vector<const Feature*> joints = movingJoints(m_doc, m_build);
    const float w = 440, rowH = 28;
    const Rectangle cube = cubeRect();
    const float x = floatRight() - w, y = cube.y + cube.height + 10;
    const Vector2 mp = GetMousePosition();
    struct Row { const Feature* joint; int way, key; bool linked, follows; };
    std::vector<Row> rows;
    for (const Feature* j : joints)
        for (int way = 0; way < dofCount(*j); way++) rows.push_back({j, way, dofKey(j->id, way), dofFollows(m_doc, *j, way), loops().follows(dofKey(j->id, way))});
    const int room = std::max(2, (int)((ui::screenH() - y - 220) / rowH)), shown = std::min((int)rows.size(), room);
    const float h = rows.empty() ? 240 : 146 + rowH * shown;
    const Rectangle r = {x, y, w, h};
    DrawRectangleRec(r, col::overlay);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    if (CheckCollisionPointRec(mp, r)) m_mouseUsed = true;
    titleBar({x + 1, y + 1, w - 2, 24}, "MOTION STUDY");
    if (closeButton({x + w - 24, y + 3, 20, 20})) { openMotionStudy(false); return; }
    if (rows.empty()) {  // Nothing moves yet: say how to get there, with buttons for each step
        const bool two = m_build.bodyIds.size() > 1;
        const char* lines[] = {
            "Nothing moves yet. A simulation needs a moving joint:",
            two ? "1. You have two or more bodies: good." : "1. Make two bodies (Extrude, Operation: New body).",
            "2. Add a Hinge, Turn or Slider joint between them",
            "    (buttons below, or the JOINTS group on the toolbar).",
            "3. Come back here: drag the sliders, Play or Gravity.",
        };
        float ty = y + 38;
        for (int k = 0; k < 5; k++) { text(lines[k], x + 10, ty, 13, k == 1 && two ? col::subtle : col::text); ty += 21; }
        ty += 8;
        const int kinds[3] = {3, 1, 2};
        const char* names[3] = {"Hinge", "Turn", "Slider"};
        for (int k = 0; k < 3; k++)
            if (button({x + 10 + 102.0f * k, ty, 96, 26}, names[k], false, two)) { openMotionStudy(false); startJoint(kinds[k]); return; }
        ty += 34;
        text("Or open a ready-made mechanism:", x + 10, ty + 6, 13, col::subtle);
        if (button({x + w - 194, ty, 184, 26}, "Robot arm example")) { openExample(33); openMotionStudy(true); return; }
        return;
    }
    float bx = x + 8, by = y + 34;
    if (button({bx, by, 70, 24}, m_motionPlaying ? "Pause" : "Play", m_motionPlaying, true)) playMotion(!m_motionPlaying);
    if (button({bx + 76, by, 76, 24}, "Gravity", m_gravityOn, true)) {
        m_gravityOn = !m_gravityOn;
        m_motionPlaying = false;
        m_jointSpeeds.clear();
        m_gravityModel.clear();
        m_studyNote = m_gravityOn ? "Let go: parts fall, swing and settle (drag a slider to lift one again)" : "";
    }
    if (button({bx + 158, by, 76, 24}, "Contact", m_studyContact, true)) {
        m_studyContact = !m_studyContact;
        m_gravityModel.clear();
    }
    if (CheckCollisionPointRec(mp, {bx + 158, by, 76, 24}))
        setTip(9103, {bx + 158, by, 76, 24}, "Contact", "On: moving parts stop where they\ntouch another body (worked out\nonce, from the bodies' shapes).");
    static const float speeds[] = {0.25f, 0.5f, 1, 2};
    static const char* speedText[] = {"1/4x", "1/2x", "1x", "2x"};
    int sp = 2;
    for (int k = 0; k < 4; k++) if (std::fabs(m_studySpeed - speeds[k]) < 1e-3f) sp = k;
    const float sx = x + w - 92;
    if (button({sx, by, 22, 24}, "-", false, sp > 0)) m_studySpeed = speeds[sp - 1];
    textCentered(speedText[sp], {sx + 22, by, 40, 24}, 13, col::text);
    if (button({sx + 62, by, 22, 24}, "+", false, sp < 3)) m_studySpeed = speeds[sp + 1];

    by += 30;
    if (button({bx, by, 70, 24}, "Reset", false, true)) resetMotion();
    const Rectangle keep = {bx + 76, by, 158, 24}, film = {bx + 240, by, 116, 24};
    if (button(keep, "Keep this pose", false, !m_jointValues.empty())) {
        const JointValues v = m_jointValues;
        resetMotion();
        keepPose(v, {});
        message("The model stands like this now. Ctrl+Z puts it back.");
        return;
    }
    if (CheckCollisionPointRec(mp, keep)) setTip(9491, keep, "Keep this pose", "The model itself stands like this from now on:\nthe joints get these values. Undo puts it back.");
    if (button(film, "Save as GIF", false, true)) later([this] { exportMotion(); });
    if (CheckCollisionPointRec(mp, film)) setTip(9492, film, "Save as GIF", "A film of what Play does, four seconds that\nrepeat, seen from where you look now.");

    if ((int)rows.size() > shown) {  // more than there is room for: the wheel moves the list
        if (CheckCollisionPointRec(mp, r)) m_studyScroll -= (int)GetMouseWheelMove();
        m_studyScroll = std::clamp(m_studyScroll, 0, (int)rows.size() - shown);
    } else m_studyScroll = 0;
    float ry = by + 32;
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_studyDrag = -1;
    auto drive = [&](const Row& row, float want) {
        m_motionPlaying = false;
        const float got = clampJoint(*row.joint, want, row.way);
        const bool there = putJoint(row.key, got);
        m_jointSpeeds.erase(row.key);
        m_studyNote = !there ? row.joint->name + " can't get there: the loop it is in stops it"
                    : std::fabs(got - want) > 1e-3f ? row.joint->name + " stops: it touches another body" : "";
    };
    for (int k = m_studyScroll; k < m_studyScroll + shown; k++, ry += rowH) {
        const Row& row = rows[k];
        const Feature* j = row.joint;
        std::string name = row.way || dofCount(*j) > 1 ? j->name + ": " + dofName(*j, row.way) : j->name;
        text(fit(name, 124, 13), x + 10, ry + 6, 13, col::text);
        if (CheckCollisionPointRec(mp, {x + 8, ry, 130, rowH}))
            setTip(9493, {x + 8, ry, 130, rowH}, j->name.c_str(), (partName(std::max(1, j->body)) + " on " + partName(j->sourceId)).c_str());
        const float v = jointValue(m_doc, *j, m_jointValues, row.way);
        float lo, hi;
        dofLimits(*j, row.way, lo, hi);
        const bool round = lo <= -kEndless;
        const float turns = round ? std::floor(v / 360) * 360 : 0;
        if (round) { lo = turns; hi = turns + 360; }
        const Rectangle bar = {x + 142, ry + 12, 184, 4};
        const float t = hi - lo > 1e-6f ? std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f) : 0;
        ui::slider(bar, t, m_studyDrag == row.key, !row.linked);
        if (auto it = m_studyLimits.find(row.key); m_studyContact && m_limitsValid && !round && it != m_studyLimits.end() && hi - lo > 1e-6f) {
            // the part of the range it can't reach (it would hit something) in red
            const float a = (it->second.first - lo) / (hi - lo), b = (it->second.second - lo) / (hi - lo);
            if (a > 0.002f) DrawRectangleRec({bar.x, bar.y, bar.width * a, bar.height}, col::error);
            if (b < 0.998f) DrawRectangleRec({bar.x + bar.width * b, bar.y, bar.width * (1 - b), bar.height}, col::error);
        }
        if (row.linked) { text("linked", bar.x + bar.width + 14, ry + 6, 13, col::subtle); continue; }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mp, {bar.x - 6, ry + 2, bar.width + 12, 24})) m_studyDrag = row.key;
        if (m_studyDrag == row.key) drive(row, round ? turns + 359.9f * std::clamp((mp.x - bar.x) / bar.width, 0.0f, 1.0f) : lo + (hi - lo) * std::clamp((mp.x - bar.x) / bar.width, 0.0f, 1.0f));
        const int id = 9445 + std::min(k, 44);
        float typed = m_focusField == id ? v : std::round(v * 100) / 100;
        const Rectangle box = {bar.x + bar.width + 12, ry + 2, 70, 22};
        if (numberField(id, box, typed)) drive(row, typed);
        m_hasPendingExpr = false;  // (no formulas here: nothing is kept)
        text(dofTurns(*j, row.way) ? "\xC2\xB0" : "mm", box.x + box.width + 4, ry + 6, 12, col::subtle);
    }
    std::string note = m_studyNote;
    if (note.empty() && (int)rows.size() > shown) note = std::to_string(rows.size()) + " values: scroll for the rest.";
    if (note.empty()) note = loops().empty() ? "Drag a slider, type a number, or drag the parts themselves." : "The joints form a loop: move one and the rest follow.";
    text(fit(note, w - 20, 12), x + 10, y + h - 22, 12, m_studyNote.find("touches") != std::string::npos || m_studyNote.find("can't") != std::string::npos ? col::tooltipWarn : col::subtle);
}

// ---------------------------------------------------------------------------
// Exploded view
// ---------------------------------------------------------------------------
// A part that is joined to another one goes straight off the face it sits on, and further than what it sits on. The rest go
// away from the middle of the design (those right in the middle spread out upwards).
Vector3 App::explodeOffset(int body) const {
    if (!m_explodeOn || m_explode <= 0 || m_build.bodyIds.size() < 2 || m_mode != Mode::Model) return {0, 0, 0};
    if (m_explodeFor != m_buildCount) {
        m_explodeFor = m_buildCount;
        m_explodeBy.clear();
        const Vector3 mid = Vector3Scale(Vector3Add(m_build.boundsMin, m_build.boundsMax), 0.5f);
        const float size = Vector3Distance(m_build.boundsMin, m_build.boundsMax);
        std::function<Vector3(int, int)> offset = [&](int b, int depth) {
            if (auto it = m_explodeBy.find(b); it != m_explodeBy.end()) return it->second;
            Vector3 out{0, 0, 0};
            const Feature* j = depth < kLongestChain ? placingJoint(m_doc, m_build, b) : nullptr;
            if (j && j->sourceId >= 1 && !m_doc.sameUnit(j->sourceId, b) && m_build.jointFaces.count(j->id)) {
                Vector3 n = Vector3Normalize(placedJoint(*j, m_build).edges[1].n1);
                if (auto pose = m_build.bodyPose.find(j->sourceId); pose != m_build.bodyPose.end())
                    n = Vector3Subtract(Vector3Transform(n, pose->second), Vector3Transform({0, 0, 0}, pose->second));
                out = Vector3Add(offset(j->sourceId, depth + 1), Vector3Scale(n, size * 0.45f));
            } else {
                const std::vector<int> unit = m_doc.mates(b);  // a component stays in one piece
                Vector3 centre{0, 0, 0};
                int n = 0, first = 0;
                for (size_t k = m_build.bodyIds.size(); k-- > 0;)
                    if (k < m_bodyCentres.size() && std::find(unit.begin(), unit.end(), m_build.bodyIds[k]) != unit.end()) { centre = Vector3Add(centre, m_bodyCentres[k]); n++; first = (int)k; }
                bool holds = false;  // the one that others sit on stays in the middle
                for (int o : m_build.bodyIds) if (const Feature* k = placingJoint(m_doc, m_build, o)) holds = holds || m_doc.sameComponent(k->sourceId, b);
                if (n && !holds) {
                    out = Vector3Subtract(Vector3Scale(centre, 1.0f / n), mid);
                    if (Vector3Length(out) < size * 0.02f) out = {0, ((float)first - (m_build.bodyIds.size() - 1) / 2.0f) * size * 0.3f, 0};
                    out = Vector3Scale(out, 1.5f);
                }
            }
            return m_explodeBy[b] = out;
        };
        for (int b : m_build.bodyIds) offset(b, 0);
    }
    const auto it = m_explodeBy.find(body);
    return it == m_explodeBy.end() ? Vector3{0, 0, 0} : Vector3Scale(it->second, m_explode);
}

void App::updateExplode(float dt) {
    if (!m_explodeOn || !m_explodePlay || m_explodeDrag) return;
    // out, a short stop, back again, a short stop: as long as the film is
    m_explodeTime = std::fmod(m_explodeTime + std::min(dt, 0.05f), (float)kSwing);
    const float t = m_explodeTime / (float)kSwing * 2, s = std::clamp((t < 1 ? t : 2 - t) * 1.3f - 0.15f, 0.0f, 1.0f);
    m_explode = s * s * (3 - 2 * s);
}

// Lines from where the parts belong to where they are now
void App::drawExplodeTrails() const {
    if (!m_explodeOn || m_explode < 0.02f || m_mode != Mode::Model) return;
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    for (size_t i = 0; i < m_build.bodyIds.size() && i < m_bodyCentres.size(); i++) {
        if (m_hiddenBodies.count(m_build.bodyIds[i])) continue;
        const Vector3 by = explodeOffset(m_build.bodyIds[i]);
        const float len = Vector3Length(by);
        if (len < 1e-3f) continue;
        const float dash = std::max(len / 40, pixelSize() * 5);
        for (float at = 0; at < len; at += 2 * dash)
            DrawLine3D(Vector3Add(m_bodyCentres[i], Vector3Scale(by, at / len)), Vector3Add(m_bodyCentres[i], Vector3Scale(by, std::min(len, at + dash) / len)), col::accent);
    }
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}

void App::drawExplodePanel() {
    if (!m_explodeOn) return;
    const bool some = m_build.bodyIds.size() > 1;
    const auto [x, y, w, h] = viewBar(some ? 500 : 620, "Exploded view");
    const Rectangle bar = {x + 118, y + 17, 200, 4};
    ui::slider(bar, m_explode, m_explodeDrag);
    const Vector2 mp = GetMousePosition();
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mp, {bar.x - 6, y + 7, bar.width + 12, 24})) { m_explodeDrag = true; m_explodePlay = false; }
    if (m_explodeDrag) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_explode = std::clamp((mp.x - bar.x) / bar.width, 0.0f, 1.0f);
        else m_explodeDrag = false;
    }
    float bx = bar.x + bar.width + 14;
    if (button({bx, y + 7, 60, 24}, m_explodePlay ? "Pause" : "Play", m_explodePlay, some)) { m_explodePlay = !m_explodePlay; m_explodeTime = 0.2f; }
    const Rectangle film = {bx + 66, y + 7, 44, 24};
    if (button(film, "GIF", false, some)) { m_explodePlay = true; later([this] { exportMotion(); }); }
    if (CheckCollisionPointRec(mp, film)) setTip(9494, film, "Save as GIF", "A film of the parts going apart and\ntogether again, from where you look now.");
    if (!some) text("needs 2 or more bodies", bx + 120, y + 12, 12, col::subtle);
    if (closeButton({x + w - 27, y + 9, 20, 20})) m_explodeOn = m_explodePlay = false;
}

// ---------------------------------------------------------------------------
// Joints: making one, and its dialog
// ---------------------------------------------------------------------------
void App::startJoint(int motion, bool asBuilt) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.bodyIds.size() < 2) { message("A joint needs two bodies. Extrude with Operation set to New body first"); return; }
    enterModel();
    beginChange();
    Feature f;
    f.id       = m_doc.nextId++;
    f.type     = FeatureType::Joint;
    f.name     = m_doc.newName(f.type);
    f.distance = 0;
    f.angle    = 0;
    f.asBuilt  = asBuilt;
    f.posed    = true;
    setMotion(f, motion);
    if (motion == 1) f.endless = true;  // a wheel or a knob, until it is told where to stop
    // a name that says what kind of joint it is: Hinge1, Turn2...
    static const char* kinds[kJointKinds] = {"Joint", "Turn", "Slider", "Hinge", "Cylinder", "Pin", "Planar", "Ball"};
    if (motion > 0) {
        int n = 1;
        auto taken = [&](const std::string& name) { return std::any_of(m_doc.features.begin(), m_doc.features.end(), [&](const Feature& o) { return o.name == name; }); };
        while (taken(kinds[motion] + std::to_string(n))) n++;
        f.name = kinds[motion] + std::to_string(n);
    }
    addFeature(f);
    m_edgeBuild = buildModelBefore(m_doc, f.id, m_buildMemory.get());
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
}

// The joint that placed an inserted design, when it was picked on that design
const Feature* App::jointToRepeat(int id) const {
    const Component* c = m_doc.component(id);
    if (!c || !c->inserted || !m_doc.find(id)) return nullptr;
    const Feature* out = nullptr;
    for (int b : c->bodies)
        if (const Feature* j = placingJoint(m_doc, m_build, b); j && !j->asBuilt && std::find(c->bodies.begin(), c->bodies.end(), std::max(1, j->body)) != c->bodies.end()) out = j;
    return out;
}

// One more of an inserted design with the same joint (a screw in the next hole): only the place it goes is left to click.
void App::insertJoined(int id) {
    const Feature* found = jointToRepeat(id);
    if (!found) { insertAgain(id); return; }
    Feature j = *found;
    const Feature from = *m_doc.find(id);
    const int next = m_doc.nextId;
    insertAgain(id);
    Feature* made = m_doc.find(next);
    if (!made || made->type != FeatureType::Import) return;
    made->move = from.move;  // where the first one was before its joint: the picked face is there on this one too
    made->angle = from.angle;
    made->moveAxis = from.moveAxis;
    made->scale = from.scale;
    int source = 0;
    for (const LinkPart& p : from.parts) if (p.body == std::max(1, j.body)) source = p.source;
    for (const LinkPart& p : made->parts) if (p.source == source) j.body = p.body;
    rebuild();
    beginChange();
    j.id = m_doc.nextId++;
    j.name = m_doc.newName(FeatureType::Joint);
    j.sourceId = -1;
    j.closes = false;
    j.linkJoint = -1;
    j.edges.resize(1);
    for (auto& [a, b] : j.edges[0].names)
        for (FaceName* n : {&a, &b}) {
            if (n->feature == id) n->feature = next;
            if (n->source == id) n->source = next;
        }
    j.snaps[1] = {};
    j.hingeA = j.hingeB = {0, 0, 0};
    j.offX = j.offY = 0;
    for (const char* k : {"offX", "offY"}) j.exprs.erase(k);
    addFeature(j);
    m_edgeBuild = buildModelBefore(m_doc, j.id, m_buildMemory.get());
    rebuild();
    beginEdit(true);
    m_featureId = m_selectedFeature = j.id;
    m_fieldUndoTaken = true;
    message("Click where this one goes");
}

// Are the two parts of this joint held to each other already, by joints that can move? Then a new one closes a ring.
bool App::canClose(const Feature& f) const {
    if (f.edges.size() < 2) return false;
    const int end = m_doc.indexOf(f.id);
    auto down = [&](int body) {
        std::vector<const Feature*> path;
        for (int depth = 0; depth < kLongestChain; depth++) {
            const Feature* j = placingJoint(m_doc, m_edgeBuild, body, end);
            if (!j) break;
            path.push_back(j);
            if (j->sourceId < 1 || j->sourceId == body) break;
            body = j->sourceId;
        }
        return std::make_pair(path, body);
    };
    auto [a, rootA] = down(std::max(1, f.body));
    auto [b, rootB] = down(f.sourceId);
    if (!m_doc.sameUnit(rootA, rootB, end)) return false;
    while (!a.empty() && !b.empty() && a.back() == b.back()) { a.pop_back(); b.pop_back(); }
    a.insert(a.end(), b.begin(), b.end());
    return a.size() > 1 && std::any_of(a.begin(), a.end(), [](const Feature* j) { return j->motion != 0; });
}

// As built: the parts are where they should be now, with the joints under them as they stand
void App::markBuilt(Feature& f) const {
    if (!f.asBuilt || f.edges.size() < 2) return;
    f.posed = true;
    f.builtAt = jointRest(f);
    f.ringAt = valuesUnder(m_doc, m_edgeBuild, f.closes ? std::vector<int>{std::max(1, f.body), f.sourceId} : std::vector<int>{f.sourceId});
}

bool App::drawJointDialog(Feature* f) {
    auto changed = [&] { m_dirty = true; rebuild(); };
    const bool hingeSet = Vector3Distance(f->hingeA, f->hingeB) > 1e-4f, both = f->edges.size() >= 2;
    const std::string mover = partName(std::max(1, f->body)), base = both ? partName(f->sourceId) : "";
    const std::string step = f->edges.empty() ? (f->asBuilt ? "1. Click a flat face, a hole or a shaft of the part that moves. Nothing is moved now." : "1. Click a flat face of the part to move, or its hole or shaft. Near a dot it holds on to that spot.")
                           : !both ? (f->asBuilt ? "2. Click the face, hole or shaft it moves on." : "2. Point at the face it should sit on: the part shows where it goes. Click to put it there.")
                           : f->motion == 3 && !hingeSet ? "3. Click an edge of " + base + " for the hinge line (it swings about it)."
                           : f->closes ? mover + " and " + base + " are held by other joints too. Those follow, so that these two faces meet."
                           : f->motion == 3 ? mover + " swings on an edge of " + base + ". Click another edge to move the hinge."
                                            : mover + (f->asBuilt ? " stays where you modelled it, and moves on " : " sits on ") + base + ".";
    panelText(step.c_str(), !both || (f->motion == 3 && !hingeSet) ? col::text : col::subtle);
    if (both && panelButton("Pick the faces again")) { repickJoint(*f); return true; }

    if (const int motion = panelDrop("Motion", {"Fixed", "Turn", "Slide", "Hinge", "Cylinder", "Pin in slot", "Planar", "Ball"}, f->motion); motion != f->motion) {
        setMotion(*f, motion);
        if (motion == 1) f->endless = true;
        if (motion > 3) f->tiltX = f->tiltY = 0;
        markBuilt(*f);
        changed();
    }
    if (both && (f->closes || canClose(*f)))
        if (int ring = f->closes ? 1 : 0; panelToggle("In the loop", "Moves the part", "Closes it", ring)) {
            f->closes = ring == 1;
            markBuilt(*f);
            changed();
        }
    if (int built = f->asBuilt ? 1 : 0; panelToggle("Placing", "Snap faces", "As built", built)) {
        f->asBuilt = built == 1;
        if (f->asBuilt) {
            for (float* v : {&f->distance, &f->angle, &f->offX, &f->offY, &f->tiltX, &f->tiltY}) *v = 0;
            for (const char* k : {"distance", "angle", "offX", "offY", "tiltX", "tiltY"}) f->exprs.erase(k);
        }
        markBuilt(*f);
        changed();
    }
    const int ways = dofCount(*f);
    if (f->asBuilt) {  // where it stands now, counted from where it was modelled
        static const char* names[3][2] = {{"Slide (mm)", "Turn (deg)"}, {"Slide X (mm)", "Tilt X (deg)"}, {"Slide Y (mm)", "Tilt Y (deg)"}};
        for (int k = 0; k < ways && f->posed && !f->closes && f->motion != 3; k++)
            if (!dofFollows(m_doc, *f, k)) panelNumber(9438 + k, names[f->motion == 6 || f->motion == 7 ? k : 0][dofTurns(*f, k)], dofRest(*f, k));
    } else {
        panelNumber(1, "Gap (mm)", f->distance);
        if (!f->closes || f->motion == 0 || f->motion == 2) {
            panelNumber(2, "Turn (deg)", f->angle);
            if (panelButton("Turn 90\xC2\xB0")) { f->angle = std::fmod(f->angle + 90, 360.0f); f->exprs.erase("angle"); changed(); }
        }
        if (both) {
            if (int flip = f->jointFlip ? 1 : 0; panelToggle("Faces", "Touching", "Flipped", flip)) { f->jointFlip = flip == 1; changed(); }
            if (!f->closes) {
                panelNumber(2100, f->motion == 5 || f->motion == 6 ? "Slide X (mm)" : "Offset X (mm)", f->offX);
                panelNumber(2101, f->motion == 6 ? "Slide Y (mm)" : "Offset Y (mm)", f->offY);
                if (f->motion == 7) {
                    panelNumber(9430, "Tilt X (deg)", f->tiltX);
                    panelNumber(9431, "Tilt Y (deg)", f->tiltY);
                }
            }
        }
    }
    if (both && (f->motion == 5 || f->motion == 6)) panelNumber(9432, f->motion == 5 ? "Slot turned (deg)" : "Axes turned (deg)", f->axesTurn);
    if (f->motion) {
        if (f->motion == 3) panelNumber(5, "Open (deg)", f->hingeAngle);
        if (f->motion == 4) {
            panelNumber(9433, "Slides per turn (mm)", f->screwPitch);
            if (f->screwPitch) panelText("Like a screw in a nut: turning it moves it along.", col::subtle);
        }
        if (f->motion != 2 && f->motion != 3)
            if (int stops = f->endless ? 0 : 1; panelToggle("Turns", "All the way round", "From, to", stops)) {
                f->endless = stops == 0;
                if (!f->endless && f->motionMax - f->motionMin < 1e-3f) f->motionMax = f->motionMin + 90;
                changed();
            }
        for (int k = 0; k < ways; k++) {
            if (k == 0 && f->endless && f->motion != 2 && f->motion != 3) continue;
            if (k && dofFollows(m_doc, *f, k)) continue;
            const char* unit = dofTurns(*f, k) ? " (deg)" : " (mm)";
            const std::string of = ways > 1 ? std::string(dofName(*f, k)) + " from" : "From", till = ways > 1 ? std::string(dofName(*f, k)) + " to" : "To";
            panelNumber(k ? 9432 + 2 * k : 3, (of + unit).c_str(), k ? f->wayMin[k - 1] : f->motionMin);
            panelNumber(k ? 9433 + 2 * k : 4, (till + unit).c_str(), k ? f->wayMax[k - 1] : f->motionMax);
        }
        // Motion link: this joint follows another one (gears, linked doors)
        std::vector<const Feature*> others;
        for (const Feature& o : m_doc.features) {
            if (o.type != FeatureType::Joint || !o.motion || o.closes || o.id == f->id) continue;
            bool back = false;  // it hangs on this one already
            const Feature* d = &o;
            for (int depth = 0; depth < kLongestChain && d && !back; depth++) { back = d->id == f->id; d = d->linkJoint >= 0 ? m_doc.find(d->linkJoint) : nullptr; }
            if (!back) others.push_back(&o);
        }
        if (!others.empty() && !f->closes) {
            std::vector<std::string> names = {"Nothing"};
            int now = 0;
            for (const Feature* o : others) { names.push_back(o->name); if (o->id == f->linkJoint) now = (int)names.size() - 1; }
            if (const int pick = panelDrop("Driven by", names, now); pick != now) {
                f->linkJoint = pick ? others[pick - 1]->id : -1;
                changed();
            }
            if (f->linkJoint >= 0) {
                panelNumber(6, "Ratio", f->linkRatio);
                panelText("Moves Ratio times as far as the joint driving it (-1 = the other way, 0.5 = half as far).", col::subtle);
            }
        }
        const bool playing = m_motionPlaying && m_motionOnly == f->id;
        if (both && !f->closes && panelButton(playing ? "Stop" : "Play")) {
            m_jointValues.clear();
            playMotion(!playing, f->id);
        }
        static const char* what[kJointKinds] = {"", "Turns about the face it sits on, like a knob or a wheel.", "Slides along the face normal, like a drawer or a piston.",
            "Swings about an edge, like a box lid or a door. Open = how far it stands open in the model.", "Turns and slides along the same line, like a rod in a pipe.",
            "Turns, and slides along X on the face, like a pin in a slot.", "Slides both ways on the face and turns on it, like a plate on a table.", "Turns every way about one point, like a ball in a socket."};
        panelText(what[std::clamp(f->motion, 0, kJointKinds - 1)], col::subtle);
    }
    static const char* holds[4] = {"the middle of the face", "a round edge", "a corner", "the middle of an edge"};
    if (both && !f->asBuilt)
        panelText((std::string("It holds on to ") + holds[std::clamp(f->snaps[0].kind, 0, 3)] + ", and sits on " + holds[std::clamp(f->snaps[1].kind, 0, 3)] + ". Gap lifts it off, offset shifts it along the face.").c_str(), col::subtle);
    const int idx = m_doc.indexOf(f->id);
    if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty() && both) panelText(m_build.errors[idx].c_str(), problemColor(idx));
    m_panelY += 8;
    if (panelButton("OK", cantFinish())) { finishFeature(true); return true; }
    if (panelButton("Cancel")) { finishFeature(false); return true; }
    return false;
}

std::string App::jointSummary(const Feature& f) const {
    std::string t = partName(std::max(1, f.body)) + (f.closes ? " closes a loop with " : f.asBuilt ? " where it was modelled, on " : " onto ") + partName(f.sourceId);
    if (!f.asBuilt) t += ", gap " + fmt(f.distance) + " mm, turn " + fmt(f.angle) + "\xC2\xB0";
    for (int k = 0; k < dofCount(f); k++) {
        float lo, hi;
        dofLimits(f, k, lo, hi);
        std::string name = dofName(f, k);
        name[0] = (char)std::tolower(name[0]);
        t += ", " + name + (lo <= -kEndless ? std::string(" all the way round") : " " + fmt(lo) + " to " + fmt(hi) + unitOf(f, k));
    }
    return t;
}

// ---------------------------------------------------------------------------
// Dragging a part by its joints
// ---------------------------------------------------------------------------
void App::startJointDrag() {
    PartDrag& d = m_partDrag;
    d.keys = keysOf(m_doc, m_build, d.body);
    if (d.keys.empty()) return;
    d.values = m_studyOpen ? m_jointValues : JointValues{};
    d.driver = dofJoint(d.keys[0]);
    std::vector<int> moving = d.keys;
    if (std::any_of(d.keys.begin(), d.keys.end(), [&](int k) { return loops().has(k); })) moving.insert(moving.end(), loops().keys.begin(), loops().keys.end());
    for (int b : m_build.bodyIds) {
        const std::vector<int> own = keysOf(m_doc, m_build, b);
        if (std::any_of(own.begin(), own.end(), [&](int k) { return std::find(moving.begin(), moving.end(), k) != moving.end(); })) d.bodies.push_back(b);
    }
    d.limits.clear();
    if (m_studyOpen && m_studyContact) { ensureMotionLimits(); d.limits = m_studyLimits; }
}

void App::updateJointDrag(const Ray& ray, bool fine, bool shift) {
    PartDrag& d = m_partDrag;
    std::vector<int> keys = d.keys;
    if (shift) {  // only the joint it hangs on itself
        const int nearest = dofJoint(keys[0]);
        keys.erase(std::remove_if(keys.begin(), keys.end(), [&](int k) { return dofJoint(k) != nearest; }), keys.end());
    }
    JointValues next = d.values;
    pullTo(m_doc, m_build, loops(), next, keys, d.body, d.grab, ray.position, ray.direction, d.limits);
    std::vector<int> free;
    for (int k : keys) if (!loops().follows(k)) free.push_back(k);
    if (!fine) {  // whole degrees and mm for one joint; with more of them the part would jump about
        const float grid = free.size() == 1 ? 1.0f : 0.1f;
        for (int k : free) {
            const Feature* j = m_doc.find(dofJoint(k));
            float lo, hi;
            dofLimits(*j, dofWay(k), lo, hi);
            if (auto it = d.limits.find(k); it != d.limits.end()) { lo = std::max(lo, it->second.first); hi = std::min(hi, it->second.second); }
            next[k] = std::clamp(std::round(jointValue(m_doc, *j, next, dofWay(k)) / grid) * grid, lo, std::max(lo, hi));
        }
        if (std::any_of(free.begin(), free.end(), [&](int k) { return loops().has(k); })) {
            std::vector<int> hold;
            for (int k : loops().keys) if (!loops().follows(k)) hold.push_back(k);
            if (solveLoops(m_doc, loops(), next, hold) > kLoopClosed) next = d.values;
        }
    }
    d.values = next;
    if (m_studyOpen) { m_jointValues = next; m_motionPlaying = false; }
}

std::string App::jointDragText() const {
    const PartDrag& d = m_partDrag;
    std::string s;
    int shown = 0;
    for (int k : d.keys) {
        const Feature* j = m_doc.find(dofJoint(k));
        if (!j) continue;
        const float v = jointValue(m_doc, *j, d.values, dofWay(k));
        if (shown && std::fabs(v - jointValue(m_doc, *j, {}, dofWay(k))) < 0.05f) continue;
        if (shown++ == 3) { s += "  ..."; break; }
        float lo, hi;
        dofLimits(*j, dofWay(k), lo, hi);
        s += (s.empty() ? "" : "   ") + j->name + "  " + fmt(std::round(v * 100) / 100) + unitOf(*j, dofWay(k));
        if (v <= lo + 1e-3f || v >= hi - 1e-3f) s += " (its limit)";
    }
    return s;
}

// ---------------------------------------------------------------------------
// Rigid groups
// ---------------------------------------------------------------------------
Avail App::needGroup() const {
    if (m_selBodies.size() < 2) return Avail(false, "Select two or more parts first. Shift+click adds one.");
    const int first = *m_selBodies.begin();
    return Avail(std::any_of(m_selBodies.begin(), m_selBodies.end(), [&](int b) { return !m_doc.sameUnit(first, b); }), "These are held together already.");
}

void App::holdFromNow(int& after, std::vector<std::pair<int, float>>& then, const std::vector<int>& bodies) const {
    if (std::none_of(bodies.begin(), bodies.end(), [&](int b) { return placingJoint(m_doc, m_build, b) != nullptr; })) return;
    after = m_doc.features.empty() ? 0 : m_doc.features.back().id;
    then = valuesUnder(m_doc, m_build, bodies);
}

void App::makeRigidGroup() {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (const Avail can = needGroup(); !can.ok) { message(can.why); return; }
    needWholePart();
    RigidGroup g;
    for (int b : m_selBodies) for (int k : m_doc.mates(b))
        if (std::find(g.bodies.begin(), g.bodies.end(), k) == g.bodies.end() && std::find(m_build.bodyIds.begin(), m_build.bodyIds.end(), k) != m_build.bodyIds.end()) g.bodies.push_back(k);
    holdFromNow(g.after, g.then, g.bodies);
    beginChange();
    g.id = m_doc.nextId++;
    auto taken = [&](const std::string& name) { return std::any_of(m_doc.rigidGroups.begin(), m_doc.rigidGroups.end(), [&](const RigidGroup& o) { return o.name == name; }); };
    int n = 1;
    while (taken("Rigid group " + std::to_string(n))) n++;
    g.name = "Rigid group " + std::to_string(n);
    m_doc.rigidGroups.push_back(g);
    rebuild();
    message(g.name + ": these parts keep their places to each other now. It is under Joints in the browser.");
}

void App::groupPick(int id) {
    const int at = m_ctxRigid;
    if (!m_doc.group(at)) return;
    if (id == 9411) {
        askName("Rename rigid group", m_doc.group(at)->name, [this, at](const std::string& to) -> std::string {
            if (to.empty()) return "Type a name";
            beginChange();
            if (RigidGroup* g = m_doc.group(at)) g->name = to;
            updateTitle();
            return "";
        });
        return;
    }
    beginChange();
    if (id == 9410) { RigidGroup* g = m_doc.group(at); g->off = !g->off; }
    if (id == 9412) m_doc.rigidGroups.erase(std::remove_if(m_doc.rigidGroups.begin(), m_doc.rigidGroups.end(), [&](const RigidGroup& g) { return g.id == at; }), m_doc.rigidGroups.end());
    rebuild();
}

// ---------------------------------------------------------------------------
// Working on one part of an assembly
// ---------------------------------------------------------------------------
int App::activeComponent() const {
    const auto it = m_tab < (int)m_tabs.size() ? m_active.find(m_tabs[m_tab].id) : m_active.end();
    return it != m_active.end() && m_doc.component(it->second) ? it->second : -1;
}

std::set<int> App::activeBodies() const {
    const Component* c = m_doc.component(activeComponent());
    if (!c) return {};
    const std::vector<int> all = m_doc.inside(*c);
    return {all.begin(), all.end()};
}

void App::activate(int id) {
    const int tab = m_tabs[m_tab].id;
    const Component* c = m_doc.component(id);
    if (!c) { m_active.erase(tab); return; }
    m_active[tab] = id;
    m_selBodies.clear();
    message("Working on " + c->name + ". New bodies go into it.");
}

// A step that was just made: its new bodies belong to the component that is worked on.
void App::keepNewBodies() {
    Component* c = m_doc.component(activeComponent());
    if (!c) return;
    bool some = false;
    for (int b : m_build.bodyIds)
        if (!m_bodiesBefore.count(b) && !m_doc.componentOf(b)) { c->bodies.push_back(b); some = true; }
    if (some) rebuild();
}

// An inserted design in its own tab, where it stands in the assembly: what is round it is shown faded.
void App::editInPlace(int id) {
    const Component* c = m_doc.component(id);
    const Feature* f = m_doc.find(id);
    if (!c || !f || !c->inserted) return;
    needWholePart();
    const std::string file = componentFile(*f, m_path);
    if (!fileStamp(file)) { message("Its file is gone or moved: " + file); return; }
    Around a;
    a.home = m_tabs[m_tab].id;
    a.what = c->name;
    a.where = tabName(m_tab);
    Matrix back = MatrixIdentity();
    if (auto it = m_build.partPose.find(id); it != m_build.partPose.end()) back = MatrixInvert(it->second);
    std::vector<std::pair<std::vector<Triangle3>, std::vector<std::pair<Vector3, Vector3>>>> rest;
    for (size_t i = 0; i < m_build.bodyIds.size(); i++) {
        const int b = m_build.bodyIds[i];
        if (m_hiddenBodies.count(b) || std::find(c->bodies.begin(), c->bodies.end(), b) != c->bodies.end()) continue;
        std::vector<Triangle3> tris(m_build.tris.begin() + m_build.bodyTris[i].first, m_build.tris.begin() + m_build.bodyTris[i].second);
        const Vector3 zero = Vector3Transform({0, 0, 0}, back);
        for (Triangle3& t : tris) {
            for (Vector3* v : {&t.a, &t.b, &t.c}) *v = Vector3Transform(*v, back);
            t.normal = Vector3Normalize(Vector3Subtract(Vector3Transform(t.normal, back), zero));
        }
        PartMesh mesh;
        uploadPart(mesh, tris, m_shader);
        a.parts.push_back(mesh);
    }
    const Vector3 eye = Vector3Transform(m_orbit.target(), back);
    const float yaw = m_orbit.yaw(), pitch = m_orbit.pitch(), far = m_orbit.distance();
    const int before = m_tabs[m_tab].id;
    requestOpen(file);
    const int tab = m_tabs[m_tab].id;
    if (tab == before) { for (PartMesh& p : a.parts) dropPart(p); return; }
    if (auto old = m_around.find(tab); old != m_around.end()) for (PartMesh& p : old->second.parts) dropPart(p);
    m_around[tab] = a;
    if (std::any_of(m_doc.features.begin(), m_doc.features.end(), [](const Feature& g) { return g.flatView; })) { foldAgain(); rebuild(); }  // it stands there folded
    m_orbit.setView(eye, yaw, pitch, far);
    message("This is " + a.what + " where it stands in " + a.where + ". Save, and it changes there too.");
}

void App::drawAround() const {
    const auto it = m_around.find(m_tabs[m_tab].id);
    if (it == m_around.end()) return;
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    for (const PartMesh& p : it->second.parts) if (p.loaded) DrawModel(p.model, {0, 0, 0}, 1.0f, Fade(col::part, 0.2f));
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}

void App::drawInPlaceBar() {
    for (auto it = m_around.begin(); it != m_around.end();) {  // tabs that were closed
        if (tabIndex(it->first) >= 0) { ++it; continue; }
        for (PartMesh& p : it->second.parts) dropPart(p);
        it = m_around.erase(it);
    }
    const int tab = m_tabs[m_tab].id;
    if (const Component* c = m_doc.component(activeComponent()); c && m_mode == Mode::Model) {
        const std::string title = "Working on " + c->name;
        const auto [x, y, w, h] = viewBar(textWidth(title, 13, Weight::Bold) + 110, title.c_str());
        if (button({x + w - 78, y + 7, 66, 24}, "Done", false, true)) activate(-1);
    }
    const auto it = m_around.find(tab);
    if (it == m_around.end() || m_mode != Mode::Model) return;
    const std::string title = it->second.what + " in " + it->second.where;
    const auto [x, y, w, h] = viewBar(textWidth(title, 13, Weight::Bold) + 280, title.c_str());
    if (button({x + w - 238, y + 7, 100, 24}, "Hide the rest", false, true)) {
        for (PartMesh& p : it->second.parts) dropPart(p);
        m_around.erase(it);
        return;
    }
    if (button({x + w - 132, y + 7, 120, 24}, "Save and return", false, true)) {
        const int home = it->second.home;
        later([this, home] {
            if (m_dirty) saveDocument(false);
            if (m_dirty || tabIndex(home) < 0) return;  // (it says why)
            switchTab(home);
            m_lastLinkCheck = 0;
            checkComponents(false);
        });
    }
}
