# ParametricCAD

A small CAD program for designing 3D-printable parts: sketch on the ground, extrude into solids, export STL.
Learning project, written in C++ with [raylib](https://www.raylib.com/).

![Screenshot](docs/screenshot.png)

## Download

Grab `ParametricCAD.exe` from the [latest release](https://github.com/Verdantaunt/parametric-cad/releases/latest) and double-click it.
No install needed. If Windows SmartScreen complains, click **More info → Run anyway** (the exe isn't signed).

## How to use it

Everything is in millimetres. You sketch on the ground grid, then pull shapes up into solids.

| Tool | Key | How |
| --- | --- | --- |
| Select | `S` / `Esc` | Click a shape or a body. `Del` deletes it. |
| Line | `L` | Click point after point. Type a number + `Enter` for an exact length. Click the start point to close the shape. |
| Rectangle | `R` | Click a corner, then the opposite corner. Or type width, `Tab`, height, `Enter`. |
| Circle | `C` | Click the centre, then click for the size. Or type a diameter + `Enter`. |
| Extrude | `E` | Select a closed shape (or click one), move the mouse up/down or type a height + `Enter`. Shapes drawn **inside** it become holes. Negative heights go down. |
| Undo | `Ctrl+Z` | |
| Export STL | `Ctrl+S` | Saves every body into one STL, ready for your slicer. |

**Camera:** right drag = orbit, middle drag = pan, wheel = zoom.
**Snapping:** points snap to a 1 mm grid and to existing corners/circle centres. Hold `Alt` to turn snapping off. Lines lock to horizontal/vertical when close.

Example: a plate with two holes. Press `R`, click, type `80` `Tab` `50` `Enter`. Press `C`, click inside the rectangle, type `10` `Enter`, do it again somewhere else. Press `S`, click the rectangle, press `E`, type `5` `Enter`. Then `Ctrl+S`.

## Roadmap

- [x] v0.1: 3D window and camera
- [x] v0.2: sketching (line, rectangle, circle), extrude with holes, STL export
- [ ] Save/load projects
- [ ] Sketch on the faces of bodies, cut-extrude
- [ ] Parametric history: change a dimension and everything rebuilds
- [ ] Slicer

## Making a new release

**Actions** tab → **Release** → **Run workflow** → type a version like `v0.3.0`. GitHub builds the exe and publishes it.

## Building it yourself (optional)

Install Visual Studio Community with the **Desktop development with C++** workload, clone this repo from its start screen,
wait for CMake to finish (it downloads raylib on its own), pick `ParametricCAD.exe` as startup item and press F5.

| File | What it does |
| --- | --- |
| `src/main.cpp` | The app: tools, input, drawing, undo. |
| `src/Geometry.*` | Polygon maths: triangulation (with holes) and extrusion into triangles. |
| `src/StlExport.*` | Writes binary STL (converted to Z-up for slicers). |
| `src/OrbitCamera.*` | The CAD-style camera. |
| `src/FileDialog.*` | The Windows "Save as" dialog. |
