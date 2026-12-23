#pragma once
// Self-check without a window: builds the built-in example parts and any .pcad files given, and
// checks that every feature builds, every body is watertight and the volumes match tests/expected.txt.
//
//   ParametricCAD --check [--expected FILE] [--update] [--only GROUP] [part.pcad ...]
//
// Returns the exit code (0 = all fine), or -1 when the arguments don't ask for a check.
int runCheck(int argc, char** argv);

int checkSpeed();     // the shortcuts for large designs, broken files (CheckSpeed.cpp)
int checkAssembly();  // components, joints between them, collisions (CheckAssembly.cpp)
int checkConstruct();  // construction planes, axes and points (CheckConstruct.cpp)
int checkFaceRefs();  // features follow the part (CheckRefs.cpp): how many checks failed
int checkFaces();     // tools on picked faces, and how far an extrude goes (CheckFaces.cpp)
int checkStudies();   // vibration, buckling, heat and more against textbooks (CheckStudies.cpp)
int checkParts();     // a stress study of several parts at once (CheckParts.cpp)
int checkTools();     // holes placed from edges, moves around a pivot, copies (CheckTools.cpp)
