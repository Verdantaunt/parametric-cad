// Lets text printed by --check show up in the command prompt it was started from.
// The Windows exe is a GUI program (no console of its own), so it borrows its parent's.
// Kept in its own file because windows.h clashes with raylib's names.

#ifdef _WIN32
#include <windows.h>
#include <cstdio>

void attachParentConsole() {
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        std::freopen("CONOUT$", "w", stdout);
        std::freopen("CONOUT$", "w", stderr);
        std::printf("\n");
    }
}
#else
void attachParentConsole() {}
#endif
