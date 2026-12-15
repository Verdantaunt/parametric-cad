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
embed_file(${CMAKE_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf  font_regular  ${CMAKE_BINARY_DIR}/gen/font_regular.cpp)
embed_file(${CMAKE_SOURCE_DIR}/assets/fonts/Inter-SemiBold.ttf font_semibold ${CMAKE_BINARY_DIR}/gen/font_semibold.cpp)
embed_file(${CMAKE_SOURCE_DIR}/assets/logo/logo-256.png        logo_png      ${CMAKE_BINARY_DIR}/gen/logo_png.cpp)

# --- Our program ------------------------------------------------------------
add_executable(ParametricCAD
    src/main.cpp
    src/App.cpp
    src/Demos.cpp
    src/Check.cpp
    src/MeshImport.cpp
    src/SketchEdit.cpp
    src/DxfIO.cpp
    src/Console.cpp
    src/AppDraw.cpp
    src/AppHistory.cpp
    src/Document.cpp
    src/Modeler.cpp
    src/Motion.cpp
    src/OrbitCamera.cpp
    src/Geometry.cpp
    src/StlExport.cpp
    src/ThreeMfExport.cpp
    src/SvgImport.cpp
    src/ImageTrace.cpp
    src/GifWriter.cpp
    src/FileDialog.cpp
    src/Ui.cpp
    src/TextOutline.cpp
    src/Expr.cpp
    src/VersionStore.cpp
    ${CMAKE_BINARY_DIR}/gen/font_regular.cpp
    ${CMAKE_BINARY_DIR}/gen/font_semibold.cpp
    ${CMAKE_BINARY_DIR}/gen/logo_png.cpp
)
target_link_libraries(ParametricCAD PRIVATE raylib manifold::manifold nlohmann_json::nlohmann_json)
if(WIN32)
    target_link_libraries(ParametricCAD PRIVATE comdlg32)  # Windows open/save dialogs
    enable_language(RC)
    target_sources(ParametricCAD PRIVATE src/app.rc)        # logo as the .exe icon in Explorer
endif()

if(MSVC)
    target_compile_options(ParametricCAD PRIVATE /W4)
else()
    target_compile_options(ParametricCAD PRIVATE -Wall -Wextra)
endif()
