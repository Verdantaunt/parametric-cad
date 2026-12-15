#pragma once
#include <string>

// Native Windows file dialogs. They return "" when cancelled.
// On other systems they return a fixed default file name (handy for testing).
std::string saveFileDialog(const char* description, const char* extension, const std::string& defaultName);
std::string openFileDialog(const char* description, const char* extension);

// "Save changes before closing?" Returns true for yes.
bool askSaveChanges();

// "Bring back unsaved work from last time?" Returns true for yes.
bool askRecover();
