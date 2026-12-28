#pragma once
#include <string>
// Self-check without a window: builds the built-in example parts and any .pcad files given, and
// checks that every feature builds, every body is watertight and the volumes match tests/expected.txt.
//
//   ParametricCAD --check [--expected FILE] [--update] [--only GROUP] [part.pcad ...]
//
// Returns the exit code (0 = all fine), or -1 when the arguments don't ask for a check.
int runCheck(int argc, char** argv);

int checkSpeed();     // the shortcuts for large designs, broken files (CheckSpeed.cpp)
int sizeOf(const std::string& name, struct Document doc);  // its bodies with their volumes, to compare two versions of the program
int timeEdits(const std::string& name, struct Document doc);  // how long that design takes to build after a change
Document longTimeline(int count);  // a design with this many steps, to try how quick those are (CheckSpeed.cpp)
int checkAssembly();  // components, joints between them, collisions (CheckAssembly.cpp)
int checkJoints();    // joints that move several ways, loops, rigid groups (CheckJoints.cpp)
int checkMechanisms(); // big assemblies: many parts, long chains, many loops (CheckMechanisms.cpp)
int checkConstruct();  // construction planes, axes and points (CheckConstruct.cpp)
int checkFaceRefs();  // features follow the part (CheckRefs.cpp): how many checks failed
int checkEdits();     // finished parts survive changes anywhere in the timeline (CheckEdits.cpp)
int checkEditsOf(const std::string& name, struct Document doc);  // ... every change there is to one design, all printed
int checkSolids();    // emboss, web, split and replace face, bounding solid, two sizes, rails (CheckSolids.cpp)
int checkFaces();     // tools on picked faces, and how far an extrude goes (CheckFaces.cpp)
std::string togetherFile();  // a part with nearly every kind of thing a file can hold (CheckTogether.cpp)
int checkTogether();  // steps from different corners of the program in one part (CheckTogether.cpp)
int sweepPart(const std::string& name, struct Document doc, const std::string& what);  // pull, push, delete or round every face and edge of one design (CheckSweep.cpp)
int checkMend();     // changes to finished parts that used to go wrong (CheckMend.cpp)
int checkLoads();     // load cases, contact, screws and the drop test against textbooks (CheckLoads.cpp)
int checkStudies();   // vibration, buckling, heat and more against textbooks (CheckStudies.cpp)
int checkParams();    // names, units and formulas of dimensions (CheckParams.cpp)
int checkParts();     // a stress study of several parts at once (CheckParts.cpp)
int checkPrint();     // roofs for holes, pegs, room between parts, the print check (CheckPrint.cpp)
int checkTools();     // holes placed from edges, moves around a pivot, copies (CheckTools.cpp)
int checkSketchAuto();   // the first size, constrain the rest, what can move
int checkSketchLines();  // single lines in a sketch, and copies that follow
int checkSheet();     // sheet metal: flanges, corners, hems, flat patterns (CheckSheet.cpp)
int tryMeshFile(const std::string& path);  // opens a mesh file and tries to change every face and edge of it (CheckImport.cpp)
int checkImport();    // broken meshes are repaired, 3MF files are read (CheckImport.cpp)
int checkSkin();      // lofts, sweeps, threads... are smooth in STEP files (CheckSkin.cpp)
int checkDamagedFiles(unsigned seed = 1, int count = 150, bool tell = false);  // spoiled files don't crash or hang it (CheckFuzz.cpp)
int checkRenderScene();  // the RENDER workspace: what is saved, and the ray tracer (CheckRender.cpp)
int checkWorkshop();  // drawings: hole notes, threads, fits, title blocks (CheckDrawing.cpp)
int checkDrawn();  // drawings of several kinds of parts: turned, sheet, many holes; what follows a change (CheckDrawn.cpp)
