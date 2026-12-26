#pragma once
// When the program stops with an error, unsaved work is written to the autosave files first, instead of losing
// what was done since the last autosave.
#include <functional>

namespace crash {
// From now on `save` is called once if the program goes down (nullptr = no longer). It runs on another thread while
// the rest stands still, and gets a few seconds: only copy and write files in it.
void onCrash(std::function<void()> save);
}
