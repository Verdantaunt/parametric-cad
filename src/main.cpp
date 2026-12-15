// ParametricCAD: a small parametric CAD program.
// Everything interesting lives in App (App.cpp, AppDraw.cpp), Document and Modeler.

#include "App.h"
#include "Check.h"

int main(int argc, char** argv) {
    int code = runCheck(argc, argv);  // --check: build test parts without opening a window
    if (code >= 0) return code;
    App app(argc, argv);
    app.run();
    return 0;
}
