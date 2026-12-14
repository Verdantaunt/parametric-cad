#pragma once
#include <string>

// Shows a "Save as" dialog for STL files. Returns "" if cancelled.
// On non-Windows systems it just returns a default file name.
std::string saveStlDialog();
