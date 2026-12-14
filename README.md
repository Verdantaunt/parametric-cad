# ParametricCAD

A small parametric CAD program (think a very, very tiny Fusion 360), written in C++ as a learning project.

![Step 1 screenshot](docs/step1.png)

## Roadmap

1. **Setup and a 3D window** ✅ — a window with a grid, axes and a cube you can orbit, pan and zoom.
2. **2D sketcher** — draw lines, rectangles and circles on a plane, give them dimensions, save and load.
3. **Extrude to a solid + STL export** — turn a closed sketch into a 3D body (using OpenCASCADE) and export it for printing.
4. **Parametric history** — a feature list (sketch → extrude → ...) that rebuilds when you change a dimension.
5. *Later:* a slicer.

## Getting it running on Windows (first time)

### 1. Install Visual Studio Community (free)

1. Download **Visual Studio Community** from <https://visualstudio.microsoft.com/vs/community/>.
   (This is *Visual Studio*, the purple one. Not *VS Code*, the blue one.)
2. In the installer, tick the workload **"Desktop development with C++"**.
   It includes the compiler, CMake and Git, which is everything this project needs.
3. Install, and sign in or skip when it asks.

### 2. Get the code

1. Open Visual Studio. On the start screen click **Clone a repository**.
2. Paste `https://github.com/Verdantaunt/parametric-cad` and pick a folder, e.g. `C:\dev\parametric-cad`.
3. Sign in to GitHub if it asks (the repo is private).

Visual Studio opens the folder and sees `CMakeLists.txt` on its own. The **first** time, CMake downloads and builds raylib,
so the Output window will be busy for a minute or two. Wait until it says something like *"CMake generation finished"*.

### 3. Run it

1. At the top, in the green ▶ button's dropdown ("Select Startup Item"), choose **ParametricCAD.exe**.
2. Press **F5** (run with the debugger) or **Ctrl+F5** (run without).
3. A window with a blue cube should appear. Controls:
   - **Right mouse drag**: orbit
   - **Middle mouse drag** (press the wheel): pan
   - **Mouse wheel**: zoom

If something goes wrong, copy the red text from the **Output** or **Error List** window and paste it to Claude.

## How the code is organised

| File | What it does |
| --- | --- |
| `CMakeLists.txt` | The build recipe: which files to compile and which libraries to use (it downloads raylib). |
| `src/main.cpp` | Opens the window and runs the main loop: *read input → update → draw*, 60 times a second. Same idea as Arduino's `loop()`. |
| `src/OrbitCamera.h` | Declares the `OrbitCamera` class: what it has and what it can do. |
| `src/OrbitCamera.cpp` | The actual code for the camera: turns mouse movement into yaw/pitch/distance, then into an x/y/z position. |

**New compared to Arduino:**
- **Classes** (`class OrbitCamera`): bundles data (`m_distance`, `m_yaw`...) with the functions that use it.
- **Header + source files** (`.h` / `.cpp`): the header says *what exists*, the `.cpp` says *how it works*.
- **Libraries via CMake**: instead of the Arduino library manager, `CMakeLists.txt` fetches raylib for you.

## Things to try (to learn your way around)

1. Change the cube's colour and size in `main.cpp`.
2. Add a second shape: look up `DrawSphere` or `DrawCylinder` in the [raylib cheatsheet](https://www.raylib.com/cheatsheet/cheatsheet.html).
3. Press **F** to reset the camera: add a `reset()` function to `OrbitCamera` and call it when `IsKeyPressed(KEY_F)`.
4. Make the orbit speed (`sensitivity`) a member variable and change it with the `+` / `-` keys.

## Just want to run it?

Grab `ParametricCAD.exe` from the [latest release](https://github.com/Verdantaunt/parametric-cad/releases/latest). No install needed.
To make a new release: **Actions** tab → **Release** → **Run workflow** → type a version like `v0.2.0`. GitHub builds the exe and publishes it.
