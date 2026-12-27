# How the code works

Everything is in [`src/`](https://github.com/Verdantaunt/parametric-cad/tree/main/src).

## The idea

A design is a **list of steps**, not a shape. The shape is worked out from the list each time something changes.

```mermaid
flowchart LR
    U[Mouse and keyboard] --> A[App]
    A -->|changes a step| D[Document<br>the list of steps]
    D --> M[Modeler<br>goes through the list]
    S[SketchSolver<br>dimensions and constraints] --> M
    M --> R[BuildResult<br>triangles, edges, bodies]
    R --> V[The 3D view]
    R --> E[STL, 3MF, STEP, drawings, stress]
    D --> F[.pcad file]
```

This gives a lot for free. Undo is a copy of an older list. Saving is writing the list down. Changing a number is running it again.

## The main parts

| File | Does |
| --- | --- |
| `Document.*` | The steps, sketches, parameters and everything else that is saved |
| `Modeler.*` | Builds the solids from the steps, with Manifold |
| `App.*` | Tools, input, undo and the main loop |
| `AppDraw.cpp` | The 3D view, ribbon, browser, timeline and panels |
| `Ui.*`, `UiIcons.cpp` | Text, colours, buttons and icons |

`App` is split over many files, one per area: `AppSketch`, `AppStress`, `AppDrawing`, `AppHome` and so on. The maths behind each one is in a file without *App* in its name, which knows nothing about the screen. That is why it can be tested without a window.

| Area | Maths | Screen |
| --- | --- | --- |
| Sketch constraints (`SketchRule` in the code) | `SketchSolver` | `AppRules` |
| Single lines in a sketch, trimming, breaking | `SketchLines`, `SketchEdit` | `AppLines`, `AppDrawTools` |
| Parameters and named numbers | `Parameters` | `AppParams` |
| Timeline and groups | `Document` | `AppTimeline` |
| Measure | `Measure` | `AppMeasure` |
| Emboss, web, split face and others | `SolidTools`, `FaceEdit` | `AppSolids`, `AppFaces` |
| Mesh files: repair, simplify, 3MF | `MeshRepair`, `MeshReduce`, `ThreeMfImport` | `AppImport` |
| 3D printing | `Printing`, `PrintCheck` | `AppPrint` |
| Saving the work when the program crashes | `CrashSave` | `App` |
| Snapping | `SketchSnap` | `AppSketch` |
| Clicking faces and edges, then the tool | `FaceRefs` | `AppPicks` |
| Shell | `Shell` | `AppDraw` |
| Edges of the part in a sketch | `PartEdges` | `AppSketch` |
| Motion | `Motion` | `AppAssembly`, `AppMotion` |
| Stress | `Stress`, `Contact`, `Drop`, `StressStudy` | `AppStress` |
| Sheet metal | `SheetMetal` | `AppSheet` |
| Drawings | `Drawing` | `AppDrawing` |
| Render | `Render`, `RenderTrace` (the ray tracer), `RenderPatterns` | `AppRender`, `AppRenderPanel` |
| Construction | `Construct` | `AppConstruct` |
| STEP | `StepRead`, `StepWrite` | `AppStep` |
| Library | `Library`, `Note` | `AppHome`, `AppNotes` |
| Versions | `VersionStore` | `AppHistory` |

## Some of the harder problems

### Finding the same edge again

You round an edge, then make the box longer. The edge has moved, so which one was it?

`FaceRefs` gives each face a name that doesn't depend on size: which step made it, and which sketch line it stands on. An edge is the place where two named faces meet. After a rebuild the name is looked up, not the position.

### Being fast enough

`Modeler` keeps the stages from last time and starts at the first step that changed. A plate with 256 holes went from almost a minute to about half a second.

`BuildCache` marks every solid with what it was made of. A body that comes out with the same mark as last time is taken as it was, so a change to one part of an engine leaves the other parts alone. What is left is worked out on several cores at once. `EdgeLines` lets the graphics card draw the edges.

### Constraints in sketches

`SketchSolver` turns each constraint into an equation and moves the points until they all hold, with the Levenberg-Marquardt method. It also counts how much freedom is left, which is what decides whether a line is blue or white.

### Stress

The part is filled with small cubes. Each cube is stiff like the material, and each corner can move. That gives a big set of equations for how far every corner moves, and from that comes the stress. This is called the finite element method. The answer for a beam is checked against the textbook in the self-check.

### Round surfaces in STEP

The program works with triangles, but a STEP file should say *cylinder*. `StepWrite` finds the round surfaces behind the triangles and writes those. Lofts, sweeps, springs and threads write down their own smooth surfaces while they are made (`Skin`).

## Good to know before you change something

- The world is **Y up** inside the program and in `.pcad` files. Everything the user sees has **Z up**. `toUser()` and `fromUser()` turn a point from one to the other, and `shownFlipped()` says which numbers are shown with the other sign. STL, 3MF and STEP files have Z up.
- Sizes are in millimetres.
- What affects the part has to be saved in the `.pcad` file. The quick rebuild compares saved text to see what has changed.
- Write in *UI pixels*: use `ui::screenW()`, not `GetScreenWidth()`. Otherwise it goes wrong when the UI is scaled.
- A grey button has to say why it is grey.
- After a change, run `ParametricCAD --check`.
