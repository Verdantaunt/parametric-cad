#pragma once
#include <string>

// Native Windows file dialogs. They return "" when cancelled.
// On other systems they return a fixed default file name (handy for testing).
std::string saveFileDialog(const char* description, const char* extension, const std::string& defaultName);
std::string openFileDialog(const char* description, const char* extension);

// "Bring back unsaved work from last time?" Returns true for yes.
bool askRecover();

// A mark for this running program, and whether the program that made a mark is still running (not this one).
std::string runningMark();
bool markRuns(const std::string& mark);

// The user's Documents folder (wherever Windows has it, OneDrive included), as UTF-8.
std::string documentsFolder();
// Where programs keep their own files (%LOCALAPPDATA%), and the folder this program is in. Both UTF-8, "" if unknown.
std::string localDataFolder();
std::string programFolder();

// Open a file or folder in the program Windows uses for it.
void openInSystem(const std::string& path);
