cmake_minimum_required(VERSION 3.25)
project(ParametricCAD LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- Dependencies (downloaded and built automatically) ----------------------
include(FetchContent)

# raylib: window, input, drawing
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG        6.2
    GIT_SHALLOW    TRUE
    SYSTEM)

# Manifold: solid modelling (extrude, revolve, join, cut)
set(MANIFOLD_PAR OFF CACHE STRING "" FORCE)
set(MANIFOLD_TEST OFF CACHE BOOL "" FORCE)
set(MANIFOLD_PYBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_JSBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_CBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_CROSS_SECTION ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(manifold
    GIT_REPOSITORY https://github.com/elalish/manifold.git
    GIT_TAG        v3.5.5
    GIT_SHALLOW    TRUE
    SYSTEM)

# nlohmann/json: project files
FetchContent_Declare(json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    SYSTEM)

FetchContent_MakeAvailable(raylib manifold json)

# --- Embedded assets (fonts) --------------------------------------------------
include(cmake/embed.cmake)
embed_file(${CMAKE_SOURCE_DIR}/assets/fonts/IBMPlexSansCondensed-Medium.ttf font_ui      ${CMAKE_BINARY_DIR}/gen/font_ui.cpp)
embed_file(${CMAKE_SOURCE_DIR}/assets/fonts/IBMPlexSansCondensed-Bold.ttf   font_ui_bold ${CMAKE_BINARY_DIR}/gen/font_ui_bold.cpp)
embed_file(${CMAKE_SOURCE_DIR}/assets/fonts/Inter-SemiBold.ttf font_semibold ${CMAKE_BINARY_DIR}/gen/font_semibold.cpp)
embed_file(${CMAKE_SOURCE_DIR}/assets/logo/logo-256.png        logo_png      ${CMAKE_BINARY_DIR}/gen/logo_png.cpp)

# --- Our program ------------------------------------------------------------
add_executable(ParametricCAD
    src/main.cpp
    src/Desktop.cpp
    src/CrashSave.cpp
    src/App.cpp
    src/AppRebuild.cpp
    src/AppConstruct.cpp
    src/AppTools.cpp
    src/AppFaces.cpp
    src/Demos.cpp
    src/Check.cpp
    src/CheckConstruct.cpp
    src/CheckRefs.cpp
    src/CheckEdits.cpp
    src/CheckFaces.cpp
    src/CheckSolids.cpp
    src/CheckSheet.cpp
    src/CheckImport.cpp
    src/CheckSkin.cpp
    src/CheckMend.cpp
    src/CheckSweep.cpp
    src/CheckTogether.cpp
    src/CheckSpeed.cpp
    src/CheckFuzz.cpp
    src/CheckAssembly.cpp
    src/CheckJoints.cpp
    src/CheckMechanisms.cpp
    src/CheckTools.cpp
    src/CheckRender.cpp
    src/CheckSketch.cpp
    src/CheckParams.cpp
    src/MeshImport.cpp src/ThreeMfImport.cpp src/MeshRepair.cpp src/MeshReduce.cpp src/Skin.cpp
    src/StepRead.cpp src/StepWrite.cpp src/AppStep.cpp src/AppImport.cpp
    src/SketchEdit.cpp
    src/SketchLines.cpp src/SketchAuto.cpp src/SketchFollow.cpp
    src/AppLines.cpp
    src/AppDrawTools.cpp
    src/SketchSolver.cpp
    src/DxfIO.cpp
    src/SheetMetal.cpp
    src/SheetConvert.cpp
    src/Console.cpp
    src/AppDraw.cpp
    src/AppHistory.cpp
    src/AppPicks.cpp
    src/AppSelect.cpp
    src/AppEveryday.cpp
    src/AppRules.cpp
    src/AppParams.cpp
    src/AppMeasure.cpp
    src/Measure.cpp
    src/AppTimeline.cpp
    src/AppCommands.cpp
    src/AppHome.cpp
    src/AppTabs.cpp
    src/AppAssembly.cpp
    src/AppCanvas.cpp
    src/AppSketch.cpp
    src/SketchSnap.cpp
    src/AppNotes.cpp
    src/Library.cpp
    src/Note.cpp
    src/Components.cpp
    src/Document.cpp
    src/Parameters.cpp
    src/Modeler.cpp
    src/BuildCache.cpp
    src/EdgeLines.cpp
    src/Monkey.cpp
    src/Shell.cpp
    src/Printing.cpp src/PrintCheck.cpp src/AppPrint.cpp src/CheckPrint.cpp
    src/TimeLimit.cpp
    src/Pick.cpp
    src/PartEdges.cpp
    src/Construct.cpp
    src/FaceRefs.cpp
    src/FaceEdit.cpp
    src/SolidTools.cpp
    src/AppSolids.cpp
    src/Motion.cpp
    src/Stress.cpp
    src/Grid.cpp
    src/Studies.cpp
    src/Drop.cpp
    src/LighterShape.cpp
    src/CheckStudies.cpp
    src/CheckParts.cpp
    src/CheckLoads.cpp
    src/Contact.cpp
    src/StressStudy.cpp
    src/StressReport.cpp
    src/AppStress.cpp
    src/AppMotion.cpp
    src/OrbitCamera.cpp
    src/Geometry.cpp
    src/StlExport.cpp
    src/ThreeMfExport.cpp
    src/SvgImport.cpp
    src/ImageTrace.cpp
    src/GifWriter.cpp
    src/FileDialog.cpp
    src/AppFiles.cpp
    src/Ui.cpp
    src/UiIcons.cpp
    src/IconData.cpp
    src/TextOutline.cpp
    src/Expr.cpp
    src/VersionStore.cpp
    src/Updater.cpp
    src/Drawing.cpp
    src/Bores.cpp src/DrawTurned.cpp
    src/Fits.cpp
    src/DrawTemplates.cpp
    src/AppDrawSheet.cpp
    src/CheckDrawing.cpp
    src/CheckDrawn.cpp
    src/AppDrawing.cpp
    src/Render.cpp
    src/RenderTrace.cpp
    src/AppRender.cpp
    src/AppRenderPanel.cpp
    src/AppSheet.cpp
    ${CMAKE_BINARY_DIR}/gen/font_ui.cpp
    ${CMAKE_BINARY_DIR}/gen/font_ui_bold.cpp
    ${CMAKE_BINARY_DIR}/gen/font_semibold.cpp
    ${CMAKE_BINARY_DIR}/gen/logo_png.cpp
)
# photos in a project's documentation are usually .jpg (raylib leaves that out unless asked)
target_compile_definitions(raylib PRIVATE SUPPORT_FILEFORMAT_JPG=1)
target_include_directories(ParametricCAD SYSTEM PRIVATE ${raylib_SOURCE_DIR}/src/external/glfw/include)  # Desktop.cpp talks to GLFW itself
target_link_libraries(ParametricCAD PRIVATE raylib manifold::manifold nlohmann_json::nlohmann_json)
# The release workflow passes the version (-DPCAD_VERSION=v1.2.3) so the updater knows what it is.
set(PCAD_VERSION "dev" CACHE STRING "Version this build is released as")
target_compile_definitions(ParametricCAD PRIVATE PCAD_VERSION="${PCAD_VERSION}")
if(WIN32)
    target_link_libraries(ParametricCAD PRIVATE comdlg32 winhttp shell32 ole32 uuid dwmapi)  # open/save dialogs, update downloads, the Documents folder, the title bar
    enable_language(RC)
    target_sources(ParametricCAD PRIVATE src/app.rc)        # logo as the .exe icon in Explorer
    if(MSVC)
        target_sources(ParametricCAD PRIVATE src/app.manifest)  # Visual Studio merges it with its own
    else()
        set_source_files_properties(src/app.rc PROPERTIES COMPILE_DEFINITIONS PCAD_MANIFEST)
    endif()
endif()

if(MSVC)
    target_compile_options(ParametricCAD PRIVATE /W4)
else()
    target_compile_options(ParametricCAD PRIVATE -Wall -Wextra)
endif()
