// ParametricCAD: a small parametric CAD program.
// Everything interesting lives in App (App.cpp, AppDraw.cpp), Document and Modeler.

#include "App.h"

int main(int argc, char** argv) {
    App app(argc, argv);
    app.run();
    return 0;
}
