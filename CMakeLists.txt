cmake_minimum_required(VERSION 3.25)
project(ParametricCAD LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- Dependencies -----------------------------------------------------------
# raylib is downloaded and built automatically the first time CMake runs.
include(FetchContent)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)  # don't build raylib's examples
FetchContent_Declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG        6.2
    GIT_SHALLOW    TRUE
    SYSTEM         # treat raylib as a library: hide its warnings
)
FetchContent_MakeAvailable(raylib)

# --- Our program ------------------------------------------------------------
add_executable(ParametricCAD
    src/main.cpp
    src/OrbitCamera.cpp
    src/Geometry.cpp
    src/StlExport.cpp
    src/FileDialog.cpp
)
target_link_libraries(ParametricCAD PRIVATE raylib)
if(WIN32)
    target_link_libraries(ParametricCAD PRIVATE comdlg32)  # Windows "Save as" dialog
endif()

if(MSVC)
    target_compile_options(ParametricCAD PRIVATE /W4)
else()
    target_compile_options(ParametricCAD PRIVATE -Wall -Wextra)
endif()
