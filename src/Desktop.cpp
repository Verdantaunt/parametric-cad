// (its own file because windows.h clashes with names in raylib.h)
#include "Desktop.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#endif
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#ifdef _WIN32
#include <GLFW/glfw3native.h>
#endif

#include <algorithm>
#include <deque>
#include <set>

extern "C" void EndDrawing(void);  // raylib's

namespace desk {
namespace {

struct Event {
    enum Kind { Key, Char, Button, Move, Wheel } kind;
    int    a = 0, b = 0, c = 0, d = 0;
    double x = 0, y = 0;
};
std::deque<Event> g_waiting;
std::set<int>     g_changed;       // buttons and keys that already changed in this frame (keys as 1000 + key)
bool              g_pressed = false;  // a mouse button did: the mouse stays where that happened until the next frame

// raylib's own handlers
GLFWkeyfun         g_key = nullptr;
GLFWcharfun        g_char = nullptr;
GLFWmousebuttonfun g_button = nullptr;
GLFWcursorposfun   g_move = nullptr;
GLFWscrollfun      g_wheel = nullptr;

// Hands an event to raylib, unless it has to wait for the next frame.
bool pass(GLFWwindow* w, const Event& e) {
    switch (e.kind) {
    case Event::Key:
        if (e.a >= 0 && e.c != GLFW_REPEAT && !g_changed.insert(1000 + e.a).second) return false;
        if (g_key) g_key(w, e.a, e.b, e.c, e.d);
        return true;
    case Event::Char:
        if (g_char) g_char(w, (unsigned)e.a);
        return true;
    case Event::Button:
        if (!g_changed.insert(e.a).second) return false;
        g_pressed = true;
        if (g_button) g_button(w, e.a, e.b, e.c);
        return true;
    case Event::Move:
        if (g_pressed) return false;
        if (g_move) g_move(w, e.x, e.y);
        return true;
    case Event::Wheel:
        if (g_wheel) g_wheel(w, e.x, e.y);
        return true;
    }
    return true;
}

void take(GLFWwindow* w, const Event& e) {
    // of several moves in a row only the last one counts
    if (e.kind == Event::Move && !g_waiting.empty() && g_waiting.back().kind == Event::Move) { g_waiting.back() = e; return; }
    if (!g_waiting.empty() || !pass(w, e)) g_waiting.push_back(e);
}

}  // namespace

void watchInput() {
    GLFWwindow* w = glfwGetCurrentContext();
    if (!w) return;
    g_key    = glfwSetKeyCallback(w, [](GLFWwindow* win, int key, int code, int action, int mods) { take(win, {Event::Key, key, code, action, mods}); });
    g_char   = glfwSetCharCallback(w, [](GLFWwindow* win, unsigned c) { take(win, {Event::Char, (int)c}); });
    g_button = glfwSetMouseButtonCallback(w, [](GLFWwindow* win, int button, int action, int mods) { take(win, {Event::Button, button, action, mods}); });
    g_move   = glfwSetCursorPosCallback(w, [](GLFWwindow* win, double x, double y) { take(win, {Event::Move, 0, 0, 0, 0, x, y}); });
    g_wheel  = glfwSetScrollCallback(w, [](GLFWwindow* win, double x, double y) { take(win, {Event::Wheel, 0, 0, 0, 0, x, y}); });
}

void endFrame() {
    g_changed.clear();
    g_pressed = false;
    EndDrawing();  // starts raylib's next frame and reads the new events; they line up behind what still waits (see take)
    GLFWwindow* w = glfwGetCurrentContext();
    while (w && !g_waiting.empty() && pass(w, g_waiting.front())) g_waiting.pop_front();
}

float screenScale() {
    GLFWwindow* w = glfwGetCurrentContext();
    float x = 1, y = 1;
    if (w) glfwGetWindowContentScale(w, &x, &y);
    return x > 0 ? std::clamp(x, 1.0f, 4.0f) : 1.0f;
}

void titleBar(bool dark, Rgb bar, Rgb text) {
#ifdef _WIN32
    GLFWwindow* w = glfwGetCurrentContext();
    HWND h = w ? glfwGetWin32Window(w) : nullptr;
    if (!h) return;
    // Numbers instead of names: older headers don't have them. A Windows that doesn't know one says no, and that is fine.
    BOOL on = dark;
    if (FAILED(DwmSetWindowAttribute(h, 20, &on, sizeof on))) DwmSetWindowAttribute(h, 19, &on, sizeof on);  // dark title bar (19 before 2020)
    COLORREF b = RGB(bar.r, bar.g, bar.b), t = RGB(text.r, text.g, text.b);
    DwmSetWindowAttribute(h, 35, &b, sizeof b);  // Windows 11: the very colour
    DwmSetWindowAttribute(h, 36, &t, sizeof t);
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);  // Windows 10 repaints it only when asked
#else
    (void)dark; (void)bar; (void)text;
#endif
}

}  // namespace desk
