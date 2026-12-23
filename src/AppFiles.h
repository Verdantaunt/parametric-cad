#pragma once
// The program's own files: settings, autosave copies, the recent list. They live in a folder of their own,
// %LOCALAPPDATA%\ParametricCAD, and never next to the exe: that is often in Downloads.
// (Saved models are somewhere else: Documents\ParametricCAD, see Library.h.) All paths are UTF-8.
#include <string>

namespace files {

// The folder, made the first time. Where that isn't possible: the folder the program is in.
const std::string& folder();
std::string path(const std::string& name);  // of a file in it

// Up to v1.23 these files were next to the exe. Moves the ones that are still there; call before reading settings.
void moveFromProgramFolder();

// The same for any two folders. Takes only files with the program's names AND what it writes in them, so somebody
// else's settings.txt stays. A file that is in `to` already wins, except autosaves: those are all kept.
// Returns how many files were moved or tidied away.
int moveOwnFiles(const std::string& from, const std::string& to);

// Where to suggest saving `name`: `folder` + a file name that Windows accepts.
std::string suggest(const std::string& folder, std::string name);

}  // namespace files
