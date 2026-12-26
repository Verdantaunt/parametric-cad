// Saving unsaved work when the program goes down (CrashSave.h).
// The part of the program that failed may have used up its stack or left things half done, so saving happens on a
// fresh thread, with a time limit. The autosave files are written whole or not at all, and are tried out when they
// are opened, so a save that goes wrong costs nothing.

#include "CrashSave.h"

#include <atomic>
#include <cstdlib>
#include <exception>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <ctime>
#include <pthread.h>
#endif

namespace {

std::function<void()> g_save;
std::atomic<bool>     g_begun{false}, g_done{false};
constexpr int         kSeconds = 8;  // a large assembly takes about one to write

void save() {
    try { if (g_save) g_save(); } catch (...) {}
    g_done = true;
}

#ifdef _WIN32
DWORD WINAPI worker(LPVOID) { save(); return 0; }

void saveOnce() {
    if (g_begun.exchange(true)) {  // two threads failed, or saving itself did: the first one finishes
        for (int i = 0; i < kSeconds * 10 && !g_done; i++) Sleep(100);
        return;
    }
    if (HANDLE t = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr)) WaitForSingleObject(t, kSeconds * 1000);
}

LONG WINAPI failed(EXCEPTION_POINTERS*) {
    saveOnce();
    return EXCEPTION_CONTINUE_SEARCH;  // then stop as usual
}
#else
void* worker(void*) { save(); return nullptr; }

void saveOnce() {
    pthread_t t;
    if (!g_begun.exchange(true) && pthread_create(&t, nullptr, worker, nullptr) != 0) return;
    const timespec tenth{0, 100000000};
    for (int i = 0; i < kSeconds * 10 && !g_done; i++) nanosleep(&tenth, nullptr);
}

void failed(int sig) {
    saveOnce();
    signal(sig, SIG_DFL);
    raise(sig);
}
#endif

[[noreturn]] void ended() {  // an exception nobody caught
    saveOnce();
    std::abort();
}

}  // namespace

void crash::onCrash(std::function<void()> save) {
    g_save = std::move(save);
    static bool ready = false;
    if (ready) return;
    ready = true;
    std::set_terminate(ended);
#ifdef _WIN32
    SetUnhandledExceptionFilter(failed);
#elif !defined(__SANITIZE_ADDRESS__)  // (that one reports what went wrong itself)
    static char room[64 * 1024];  // when the stack is full, the handler needs another
    stack_t s{};
    s.ss_sp = room;
    s.ss_size = sizeof room;
    sigaltstack(&s, nullptr);
    struct sigaction a{};
    a.sa_handler = failed;
    a.sa_flags = SA_ONSTACK;
    for (int sig : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT}) sigaction(sig, &a, nullptr);
#endif
}
