# <img src="assets/logo/logo-256.png" alt="" width="56" align="absmiddle"> ParametricCAD

A CAD program for Windows, made for designing parts you can 3D print. Draw a sketch, pull it into a solid, and go back and change any number later: everything built on it follows. If you know Fusion you will find your way around, with the same keys, the same names and Z pointing up.

It is one exe file, free to download, with nothing to install and no account. Written in C++ with [raylib](https://www.raylib.com/) as a learning project that got a bit out of hand.

![A gearbox designed in ParametricCAD: base plate, meshing gears, knurled knob, threaded stud and nut](docs/wiki/images/window.png)

**[Download](https://github.com/Verdantaunt/parametric-cad/releases/latest)** · **[Your first part, in ten minutes](https://github.com/Verdantaunt/parametric-cad/wiki/Your-first-part)** · **[The wiki](https://github.com/Verdantaunt/parametric-cad/wiki)** · **[What is new](CHANGELOG.md)**

![Twelve example parts: gearbox, rocket, gears, bolt and nut, twisted vase, knurled wheel, coin, hinge, Voronoi panel, swept horn, lofted bottle, spring](docs/wiki/images/gallery.png)

Every part above was made in the program. The bigger ones are under **Examples** on the home screen, together with mechanisms like a robot arm, a cabinet and a crane. Open one, change a number and watch it rebuild.

| Sketch with dimensions and constraints | Section view, with real cut faces |
| --- | --- |
| ![A sketch where every size is decided](docs/wiki/images/sketch-constraints.png) | ![Section through the gearbox](docs/wiki/images/section.png) |
| **Exploded view** of a part made of several bodies | **Spinning GIF** saved straight from the app |
| ![Exploded view of the gearbox](docs/wiki/images/exploded.png) | ![The gearbox turning round](docs/wiki/images/gearbox-spin.gif) |

## What it can do

| Area | In short | Read more |
| --- | --- | --- |
| **Sketching** | Lines, arcs, splines, slots, gears, text and more, with snapping, dimensions and constraints that are kept while you drag. Mirrored and patterned copies follow the original. Trace a picture, or bring in SVG and DXF. | [Sketching](https://github.com/Verdantaunt/parametric-cad/wiki/Sketching), [Dimensions and constraints](https://github.com/Verdantaunt/parametric-cad/wiki/Dimensions-and-constraints) |
| **Solids** | Extrude, revolve, loft, sweep, ribs, webs, embossed text, springs, patterns, ready-made shapes | [Creating solids](https://github.com/Verdantaunt/parametric-cad/wiki/Creating-solids) |
| **Changing them** | Fillet, chamfer, shell, press pull, delete, split and replace face, draft, thicken, split, combine | [Changing solids](https://github.com/Verdantaunt/parametric-cad/wiki/Changing-solids) |
| **Holes** | Several at once, counterbore, countersink, sizes for screws and heat inserts, threads you can print | [Holes and threads](https://github.com/Verdantaunt/parametric-cad/wiki/Holes-and-threads) |
| **Parametric** | A timeline you can edit, drag and roll back, named numbers, formulas and variants (S, M, L) | [The timeline](https://github.com/Verdantaunt/parametric-cad/wiki/The-timeline), [Parameters](https://github.com/Verdantaunt/parametric-cad/wiki/Parameters-and-variants) |
| **Assemblies** | Bodies, models inside models, eight kinds of joints, also in a ring (crank, rod and piston), rigid groups, and a motion study with gravity and collisions | [Bodies and components](https://github.com/Verdantaunt/parametric-cad/wiki/Bodies-and-components), [Joints](https://github.com/Verdantaunt/parametric-cad/wiki/Joints), [Motion study](https://github.com/Verdantaunt/parametric-cad/wiki/Motion-study) |
| **Will it hold?** | Stress, buckling, vibration, heat and lighter shapes, with print layers and infill counted in | [Stress study](https://github.com/Verdantaunt/parametric-cad/wiki/Stress-study) |
| **Sheet metal** | Flanges, hems, bends, holes across a bend, and a flat pattern to cut or put on a drawing | [Sheet metal](https://github.com/Verdantaunt/parametric-cad/wiki/Sheet-metal) |
| **3D printing** | STL and 3MF, best way up, overhangs, thin walls, weight and filament | [3D printing](https://github.com/Verdantaunt/parametric-cad/wiki/3D-printing) |
| **Other programs** | STEP to and from Fusion and others, STL, OBJ, DXF, SVG | [Import and export](https://github.com/Verdantaunt/parametric-cad/wiki/Import-and-export) |
| **Paper** | Workshop drawings with sections, tolerances and parts lists, as PDF or DXF | [Drawings](https://github.com/Verdantaunt/parametric-cad/wiki/Drawings) |
| **Pictures** | Rendering with 16 materials, up to 4K | [Rendering](https://github.com/Verdantaunt/parametric-cad/wiki/Rendering) |
| **Keeping order** | Projects with notes, every save is a version, branches | [Projects and notes](https://github.com/Verdantaunt/parametric-cad/wiki/Home-projects-and-notes), [Version history](https://github.com/Verdantaunt/parametric-cad/wiki/Version-history) |

## Download

Get `ParametricCAD.exe` from the [latest release](https://github.com/Verdantaunt/parametric-cad/releases/latest), put it in a folder you can write to (Documents or the Desktop, not `C:\Program Files`) and double-click it. If Windows SmartScreen complains, click **More info**, then **Run anyway**. The exe isn't signed.

It updates itself. When there is a newer version, a blue **Update** button shows at the top right. Your designs and settings are not touched. [More about updates](https://github.com/Verdantaunt/parametric-cad/wiki/Installing-and-updating).

| What | Where it is kept |
| --- | --- |
| Your models and projects | `Documents\ParametricCAD` ([how the folder works](docs/library.md)) |
| Files you export | You choose. It suggests the folder the model is in. |
| Settings, autosave copies, the recent list | `%LOCALAPPDATA%\ParametricCAD` |

## Five minutes: a plate with a collar

Everything is in millimetres. `Ctrl+Z` takes back a step, `Esc` stops what you are doing, and `S` finds any tool by name.

1. **Sketch.** `K`, click the blue **Top** plane. `S`, type `centre rect`, `Enter`. Click where the red and the green line cross, type `90` `Tab` `60` `Enter`.
2. **Two holes.** `C`, click on the red line near the left side, type `6` `Enter`. The same on the right. `Enter` twice, and the sketch is finished.
3. **Solid.** `E`, click the plate between the circles, `6` `Enter`.
4. **Collar.** `K`, click the top of the plate. `C`, click the middle, `30` `Enter`, click the middle again, `16` `Enter`. `Enter` twice, `E`, click between the two circles, `14` `Enter`.
5. **Round it.** `F`, click the top of the plate, `Enter`.
6. **Change your mind.** Double-click the first extrude in the timeline at the bottom, type `10` `Enter`. The collar moves up with it.
7. **Print it.** `Ctrl+E`.

The same with pictures: [Your first part](https://github.com/Verdantaunt/parametric-cad/wiki/Your-first-part). After that:

- [A shelf bracket](https://github.com/Verdantaunt/parametric-cad/wiki/Tutorial-shelf-bracket): a rib, screw holes, and how much it holds
- [A box with a screwed-on lid](https://github.com/Verdantaunt/parametric-cad/wiki/Tutorial-box-with-screwed-lid): a case for electronics
- [A knob](https://github.com/Verdantaunt/parametric-cad/wiki/Tutorial-knob): grip all the way round and a D-shaped hole
- [A box that changes size](https://github.com/Verdantaunt/parametric-cad/wiki/Tutorial-box-that-changes-size): parameters and variants
- [A lid that swings](https://github.com/Verdantaunt/parametric-cad/wiki/Tutorial-lid-that-swings): a hinge and the motion study
- [A workshop drawing](https://github.com/Verdantaunt/parametric-cad/wiki/Tutorial-workshop-drawing): views, sizes, a section and a PDF

## Good to know

- **Pick first or tool first, both work.** Click a face or an edge and then press `F`, or press `F` and then click. A double-click takes the whole body.
- **Type instead of aiming.** While you draw, type the size. `Tab` goes to the next number. Number boxes take sums, units and names: `40/2 + wall`, `2 in`.
- **Blue lines in a sketch can still move, white ones are decided.** (Dark ones in the light theme.) `D` gives them a size, and the red icons are the constraints.
- **New body, Join or Cut** is picked for you from where the shape ends up. You can choose another one.
- **Grey button?** Point at it, and it says why.
- **Every save is a version.** `Ctrl+H` shows them all.

| | |
| --- | --- |
| Turn, move, zoom | Drag with the right button, drag with the middle button, wheel |
| Sketch, line, rectangle, circle, dimension | `K`, `L`, `R`, `C`, `D` |
| Extrude, press pull, hole, fillet | `E`, `Q`, `H`, `F` |
| Move, joint, hide or show, measure | `M`, `J`, `V`, `I` |
| Home view, front, top, right, fit | `0`, `1`, `2`, `3`, `F6` |
| Every key in the program | `F1`, or [Keyboard shortcuts](https://github.com/Verdantaunt/parametric-cad/wiki/Keyboard-shortcuts) |

## Some of the rest

| A stress study with the weakest spot | An arm lifted in the motion study |
| --- | --- |
| ![A shelf bracket in the stress study](docs/wiki/images/bracket-stress.png) | ![A robot arm with a slider for each joint](docs/wiki/images/motion-study.png) |
| **Workshop drawing**, follows the part | **Rendered** in the program |
| ![The gearbox as a technical drawing](docs/wiki/images/drawing.png) | ![The gearbox rendered: brushed aluminium, gold, PLA and chrome](docs/render.png) |
| **Sheet metal** | **Projects**, with every model you have saved |
| ![A sheet metal bracket](docs/wiki/images/sheet-metal.png) | ![The home screen](docs/wiki/images/home.png) |

The stress study is an estimate with typical numbers for the materials. Keep a safety factor of 2 or more, and don't stand under it.

## What comes next

<<<<<<< ours
- [ ] Version history in the cloud, to share and sync designs. The storage is already built for it, see [docs/version-history.md](docs/version-history.md) and [docs/library.md](docs/library.md).
||||||| base
| Tool | Key | How |
| --- | --- | --- |
| Line | `L` | Click point after point, or type a length + `Enter`. Click the start point to close the shape. |
| Arc | `A` | While drawing lines, press `A`: the next segment curves on smoothly from the last one (`L` goes back to straight). On its own: click the start, the end, then a point the arc passes through. |
| Spline | `W` | Click points: a smooth curve goes through all of them. Click the first point to close it into a profile you can extrude, or press `Enter` to keep it open (for sweep paths). |
| Rectangle | `R` | Click a corner, then the opposite corner. Or type width, `Tab`, height, `Enter`. |
| Circle | `C` | Click the centre, then the size. Or type a diameter + `Enter`. |
| Slot | `Shift+O` | Click one end, then the other. Or type length, `Tab`, width, `Enter`. |
| Polygon | `Shift+P` | Click the centre, then the size (6 sides; change sides and rotation in the panel). |
| Text | `Shift+T` | Click where the text starts, then type it in the panel (height, rotation too). Extrude it to emboss, or put it inside another shape to engrave it. |
| Offset | `O` | Select a closed shape, press `O`, type a distance (negative = inward). It follows the original when that changes. The ring between them is its own profile: handy for rims and walls. |
| Import | Ctrl+I, or INSERT on the ribbon | One button for STL, OBJ, STEP, SVG, DXF and other designs (.pcad). An SVG or DXF drawing lands in the open sketch, or in a new one on the plane or face you click. Real sizes (mm, cm, in) are kept; unitless icons are scaled to 50 mm. Convert text to paths first. |
| Construction | `X` | Select a shape and press X: it becomes a dashed helper that never turns into solid (no profile, no hole). X again to undo. |
| Sketch mirror | `Shift+I` (in a sketch) | Select a shape, press Shift+I, click a straight line or an axis: a mirrored copy appears on the other side. |
| Sketch pattern | ribbon | Select a shape, press Pattern, set count and step (row) or count and angle (circle around the origin), then Apply. |
| Dimension | `D` | Click a point, then a point on another shape: that shape stays at the typed X/Y distance from the first (or from the origin). |
| Move/Copy | `M` | Shift and turn bodies with arrows and rings, from one point to another, or as a copy. **Drop onto the ground** puts its lowest point at height 0 for printing. |
| Colour | ribbon, INSPECT | Pick a colour for the part (saved in the file, and in 3MF exports). |
| Bodies | panel: Body | An extrude, revolve, loft or sweep can start a **New body** instead of joining. Later features pick which body they change; cuts can hit **All bodies**. Hide bodies with the eye in the browser, click one to pick it for Colour. |
| Combine | ribbon, MODIFY | Join, cut or intersect one body with another, and keep or use up the tool body. |
| Insert / Make component / Lock | ASSEMBLE tab, COMPONENTS | Put one of your models into this design, or drag it in from the data panel. Drag a part to move it, `Shift` for up and down. A locked part stays where it is. |
| Joint / Hinge / Turn / Slider | SOLID tab, JOINTS (all four on the ASSEMBLE tab) | Click a flat face of one body, then a face of another: the first body snaps onto it, centred, faces touching (or pick **As built** to leave it where it is). Set a gap and a turn. Hinge: then click an edge for the hinge line. **Driven by** links it to another joint with a ratio. |
| Motion study | SIMULATE tab | A slider per moving joint, **Play** (back and forth), **Gravity** (let go: lids fall shut and bounce), **Contact** (parts stop where they touch another body). Parts jointed onto a moving part ride along. Examples: *Robot arm*, *Gear train with crank*, *Cabinet*, *Tower crane*. |
| Select | click / drag in the 3D view | Click a body to select it (`Shift`/`Ctrl` adds). Drag a box over empty space: left to right picks what is inside, right to left also what it touches. Right-click for a menu. |
| 3MF export | ribbon, MAKE | Like STL but keeps millimetres and the colour. |
| STEP files | `Ctrl+I`, `Ctrl+O`, MAKE > OTHER CAD | Move parts to and from Fusion and other CAD programs. Flat faces, holes, cylinders, cones, balls and rounded rims are real surfaces in the file. Threads and twists are saved as small flat pieces, and the program says so. |
| Thread | ribbon, CREATE | Click a sketch circle: an M-size thread (8 = M8, pitch filled in). Outside on a rod (bolt) or Inside in solid material (nut, with clearance). |
| Section view | ribbon, INSPECT | Cuts the part open on screen along X, Y or Z (slide it with - / +). View only. |
| Sketch fillet | `F` | Set a radius in the panel, then click corners of line shapes to round them. |
| Project | `P` | In a sketch, hover the part and click a flat face: its outline (and holes) are copied into the sketch as lines. **Intersect** (in the CREATE list) does the same where a face or edge goes through the sketch plane. |
| Select | `Esc` | Click a shape to edit its numbers in the right panel (position, size, **corner radius**), or **drag it** to move it. `Del` deletes it. |
| Constraints | in the dialog | Select a line shape: type a length to lock it, or click **H** (flat), **V** (upright) or **90°** (square to the previous line). **=** and **//** make two lines equal or parallel: click it on one line, then on the other. **T** makes an arc flow smoothly from the segment before it. Typed lengths and flat/upright lines become constraints automatically while you draw. |

| Dimension | `D` | Click a line, a circle or two things, move to where the number should be, click, type. Above or beside two points gives the width or the height. Drag a number to move it, click it to change it, right-click it for more. |

**While you draw** the mouse snaps to ends, middles, centres, crossings and curves (hold `Ctrl` to draw freely). Dashed lines show
what a point lines up with, and a small yellow mark shows the constraint the line gets: flat, upright, square, parallel, tangent or joined.
Press on the last point of a line and pull to go on with an arc. `Ctrl+Z` takes back one point.
**To change a sketch**, drag a point, a line or the edge of a circle: everything joined to it follows, and dimensions hold.
Blue lines can still move, white (dark in the light theme) ones are fully decided.

`Enter` or the green tick finishes the sketch. `Esc` only steps back: it stops the tool, then clears what is selected.

**2. Make it solid**

| Feature | Key | How |
| --- | --- | --- |
| Extrude | `E` | Click a closed shape, type a distance, `Enter`. Shapes drawn inside it become holes. Choose **Join** or **Cut**, one side or both. |
| Revolve | `Shift+V` | Click a closed shape; it spins around the sketch's X or Y axis (the red/green line). Great for round things. |
| Fillet / Chamfer / Shell | ribbon, MODIFY | Fillet/Chamfer lets you click edges of the part, straight or curved, inside or outside, and type a radius. Shell hollows the whole part (click faces to leave them open). An extrude can also round or bevel its own end/start edges, or be hollow, from its dialog. The extrude dialog also has **Taper** (draft angle). |
| Loft | ribbon, CREATE | Click one shape, then a shape in another sketch: makes a smooth skin between them (square base to round top, and so on). To get a sketch above another one, set **Plane offset** in the sketch dialog. |
| Sweep | ribbon, CREATE | Click a closed shape, then a path (line, arcs, outline) in another sketch: the shape slides along it. Pipes, handles, rails. |
| Hole | `H` | Click the face, then one or two edges to measure from, and type the distances. Several holes in one go: click the face once for each. Or click circles in a sketch. Through or to a depth; simple, counterbore or countersink; sizes for common screws; printable threads (M2 to M20). |
| Pattern | `Shift+A` | Copies the whole part, or only the feature selected in the timeline, in a line (count + spacing) or in a circle around X/Y/Z. Works for cuts too: a ring of holes is one hole + a pattern. |
| Mirror | `Shift+I` | Mirrors the whole part (or the feature selected in the timeline) across the Top, Front or Right plane, or across a construction plane. |
| Construction planes, axes, points | ribbon, CONSTRUCT | Click what the plane or axis should come from (a face, an edge, a hole, corners), type a distance or angle, OK. It follows the part when that changes. Sketch on a plane, mirror or split the part there, or turn a revolve or pattern round an axis. |
| Parameters | ribbon, MODIFY | Make named numbers (like `wall = 2`). Type a name or a formula (`wall * 2`, `40/2 + 3`) in any number box; a small **fx** shows it comes from a formula. Change the parameter and everything follows. |

**3. Change things:** double-click anything in the timeline (bottom) to edit it. The browser (left) lists planes, sketches and bodies; click a plane to sketch on it, click the eye to hide things. Click a side, an edge or a corner of the view cube (top right) to look from there, or drag the cube to turn the view. Sketches drawn on a face move along when that face moves.

| Other | Key |
| --- | --- |
| Measure two points | `I` |
| Move / joint / colour | `M` / `J` / `A` |
| Hide or show what is selected | `V` |
| Search for a tool, at the mouse | `S` |
| Fit view | `F6` |
| Standard views: iso / front / top / right | `0` / `1` / `2` / `3` |
| Undo / Redo | `Ctrl+Z` / `Ctrl+Y` |
| New / Open / Save / Save a copy | `Ctrl+N` / `Ctrl+O` / `Ctrl+S` / `Ctrl+Shift+S` (a new model asks for a name and a project the first time) |
| Next tab / previous tab / close the tab | `Ctrl+Tab` / `Ctrl+Shift+Tab` / `Ctrl+W` (every open model has its own tab) |
| Data panel: your models beside the 3D view | `Ctrl+P` |
| Export STL for your slicer (pick the bodies first) | `Ctrl+E` |
| Select all bodies (or all shapes in a sketch) | `Ctrl+A` |
| Version history: old versions and branches | `Ctrl+H` (every save is a version) |

**Camera:** right drag = orbit, middle drag = pan, Shift + middle drag = orbit, wheel = zoom to the mouse.
**Snapping:** to a grid, corners, circle centres and the part's corners. Hold `Alt` to turn it off.

### Example: a bracket with a boss

1. `K`, click the blue Top plane. `R`, click, type `90` `Tab` `60` `Enter`. `C`, click inside, `6` `Enter` (twice, for two holes). `Enter` twice to finish.
2. `E`, click the rectangle, `6` `Enter`.
3. `K`, click the top face. `C`, click the middle, `30` `Enter`. `Enter`. `E`, click the circle, `14` `Enter`.
4. `K`, click the top of the boss. `C`, `16` `Enter`, `Enter`. `E`, click it, type `-12`, click **Cut**, `Enter`.
5. Double-click `Extrude1` and change it to `10`. Watch everything follow. `Ctrl+E` to export.

### Home, projects and notes

The **house tab** shows everything you have saved. `Ctrl+S` saves the open model (and a version of it) straight away; only
a new model asks for a name and a project. A **project** holds models that belong together and their **documentation**:
notes with check lists, pictures and other files, and the technical drawings. In a note you can put a model or a drawing
that always shows the newest version. Right-click anything to rename, move, copy or delete it; what you delete waits
under **Deleted**. The **data panel** (four squares top left, `Ctrl+P`) shows a project beside the 3D view.

It is all ordinary files in `Documents\ParametricCAD` (see [docs/library.md](docs/library.md)), so a backup is a copy of that folder.

### Technical drawings

Pick **DRAWING** in the workspace menu (top left). The part is laid out on a paper sheet (A4 to A0) the way a
workshop drawing should be: front, top and side views lined up (1st angle ISO like in Europe, or 3rd angle US),
an isometric view in the free corner, dashed **hidden lines**, centre marks on holes and a **title block**
(title, part number, material, drawn by, date, scale). The scale is picked to fit (1:1, 1:2, 2:1 ...) or set by hand.
The ribbon, the browser with the views, and the sheets along the bottom work like in Fusion.

- **More views:** `V` puts a new view of any side on the sheet, `J` makes the views beside it, `R` turns it. A view can be **shaded**.
- **Several sheets:** **+** at the bottom. They become pages of the same PDF.
- **Automatic dimensions:** overall width, height and depth, and the diameter of every round hole (`4× Ø6`).
- **Your own dimensions:** `D`, click two corners or line ends in a view, then where the line goes
  (move up/down for a horizontal one, sideways for a vertical one, to a corner for one along the slope). Click a circle for its diameter.
  Click a round corner for its radius, two edges for their angle. There are also ordinate, baseline and chain dimensions, and
  **Arrange** puts them in tidy rows. They follow the part, and turn red when what they measured is gone.
  Select one to add text before/after the number (`2×`, ` H7`, ` ±0.1`), drag it to move it, `Del` deletes it.
- **Tolerances and text:** click any dimension, also an automatic one, and pick `±`, upper / lower or limits in the panel,
  or put a line of text under it. *ISO 2768* puts a general tolerance in the title block.
- **Section views:** `C`, click two points in the front, top or side view, then where the section goes. The part is cut open
  along the line and hatched, each body its own way. Drag the line with the arrows to cut somewhere else.
- **Detail views:** `M`, click the middle of an area, how big the circle is, and where the bigger copy goes. Works on sections too.
- **Parts list:** `P` puts a table of the bodies over the title block (item, quantity, name, material) and a numbered **balloon** on
  each. Equal bodies are counted on one line. Click a line to change the name or material. `B` places a balloon by hand,
  and *Exploded* pulls the bodies apart in the isometric view.
- **Notes:** `T`, click what the arrow points at, then where the text goes. `|` starts a new line.
- **Signs and tables:** centre lines, surface texture, feature control frames, datums, a hole table (`H`) and a revision history.
- **Broken views:** `K`, click where the dull part of a long view begins and ends, and it is left out. Dimensions still show the real size.
- **Your own lines and pictures:** line (`L`), rectangle, circle, arc, and a logo or photo on the sheet.
- **mm, inches or both**, on A4 to A0 or ANSI A to D.
- **Drag views** to tidy up; the top and side views stay lined up with the front view.
- **Export PDF** (vector, ready to print at the paper size) or **DXF** (mm, layers for visible, hidden and centre lines,
  dimensions and text) from the ribbon, and the tables as **CSV**.

The drawing is saved in the `.pcad` file and follows every change to the part.

![The gearbox as a technical drawing](docs/drawing.png)

![An assembly drawing: parts list, balloons, a section and a detail](docs/drawing-assembly.png)

### Rendering

Pick **RENDER** in the workspace menu (or **Render** on the MAKE tab) for pictures that look like the real thing:

- **Materials:** click a body, then a ball in the material library: glossy or matte plastic, PLA print with
  layer lines, rubber, car paint, ceramic, brushed / polished / anodised aluminium, steel, chrome, gold, copper,
  brass, oak and glass. Plastics and paint keep the body's own colour. No body picked = every body.
- **Light:** Studio, Outdoor (sky and sun), Dark studio or White. The light also shows up in reflections.
  Turn it, raise or lower it, and make the shadows harder or softer with the sliders.
- **Floor:** catches the shadow, darkens softly where the part stands on it, and can reflect the part (soft or mirror).
- **In-canvas render:** while nothing moves, the view keeps getting smoother (soft shadows, clean edges).
- **Render PNG** (`R`): up to 3840 x 2160, Draft / Good / Best quality.

Materials and the scene are saved in the `.pcad` file.

![The gearbox rendered: brushed aluminium, gold, PLA and chrome](docs/render.png)

### Stress study: will it hold?

**SIMULATE > Stress.** Click a face that is held (screwed or glued down, blue), then a face a force pushes on
(orange). The part is filled with small cubes and worked out as a linear elastic solid (finite elements) in the
background, usually in a second or two.

- **Held faces**, as many as you need: *Fixed* cannot move at all, *Slides* is held square to the face but free to
  slide along it. On a round hole that is a pin or bearing.
- **Loads**, as many as you need: **force** (N, in any direction), **pressure** (MPa, square to the face), **twist**
  (Nm, round the middle of a round or flat face) and the part's **own weight**.
- **Whole face or point:** a load or a hold can sit on a whole face, or on a small round place you click. Points catch corners and
  the middle of a face, and you can type X, Y, Z and how wide the place is.
- **Safety factor:** how many times stronger the part is than it needs to be. Green above 2, orange between 1 and 2,
  red below 1 (it breaks).
- **Weakest spot:** labelled in the view, with the load that causes most of it. The buttons **1 2 3** turn the view to
  the weakest spots.
- **Layers and infill:** say which way the layers are stacked, how much infill there is and how thick the walls are. The study
  counts that layers come apart more easily than the plastic itself breaks, and that the inside is mostly air.
- **Can take:** how big each load may get before the safety factor is down to 2, and when the part gives way.
- Five views: **Setup**, **Stress** (blue relaxed, red working hardest), **Safety** (red breaks, yellow is 2 times stronger than
  needed), **Movement** and **Layers** (what pulls them apart). **Bent shape** and **Play** show how it bends, **Cut open** shows the
  inside, and **Read a point** reads the answer where you click.
- **Lasts** says how many times the load can come and go, and **Trust it?** checks the answer with smaller cubes.
- The list at the top changes to other studies of the same part: **Vibration** (which speeds make it shake), **Buckling** (thin parts
  that jump out to the side), **Heat** (how warm it gets, and what that does to it) and **Lighter shape** (takes away the material
  that does no work).
- **Report...** writes a PDF of several pages: the answer first, then the loads, the part from all sides and cut open, the weakest
  spots close up, and how other print directions and materials would do.
- Materials: **PLA, PETG, ABS, ASA, PC, nylon, PLA and nylon with carbon fibre, resin, steel and aluminium**. Change the size of a
  load and the numbers update at once.
- The setup is **saved in the design** and follows the part when it changes. If a face is gone, the study says which one.

It is an estimate: the material numbers are typical ones, and your printer and settings can be well off them. Keep a safety factor
of 2 or more. TPU and other rubber are not in the list, because they bend far more than this way of working it out can handle.

![Stress study on the L bracket](docs/stress.png)

### Sheet metal

The **SHEET METAL** tab (next to MAKE) makes bent parts from flat sheet: brackets, trays, covers.

- **Sheet:** click a closed sketch shape. It becomes a flat plate (holes in it are kept). The sheet has its
  **thickness**, inside **bend radius** and **K-factor** (where the neutral layer sits; 0.44 suits most steel and aluminium).
- **Flange:** click an edge of the sheet (they light up), set length, angle and up or down. A flange's tip edge
  can get a flange of its own, so lips and channels are easy.
- **Bend:** draw a line across the plate in a sketch and click it. The sheet folds along it (the smaller side moves).
- **Unfold** shows the flat pattern; **Flat DXF** saves it with the cut outline on layer `CUT` and the bend lines
  with `UP 90 R1.5` notes on layer `BEND`, ready for a laser cutter and a press brake.

Bends take exactly the flat length the radius and K-factor say, so the unfolded part is the right size to cut.
Two examples are under **Examples** on the tab.

![A sheet metal bracket](docs/sheet-metal.png)

## Roadmap

- [x] v0.1: 3D window and camera
- [x] v0.2: sketching, extrude with holes, STL export
- [x] v0.3: parametric timeline, edit anything, sketch on faces, cut, revolve, rounded corners, measure, save/open, redo
- [x] v0.4: slots, polygons, drag shapes, pattern (line/circle), mirror, standard views
- [x] v0.5: new interface: ribbon toolbar with icons and tooltips, browser, timeline strip, view cube, dialogs, Inter font
- [x] v0.6: fillet/chamfer on extrude edges, shell (hollow), taper
- [x] v0.7: text (emboss/engrave), sketch offsets
- [x] v0.7.1: arcs (tangent and 3-point)
- [x] v0.7.2: loft, sketch plane offset
- [x] v0.8: engineer-style dark interface: workspace menu, tool groups with drop-down lists, tree browser, property-grid dialogs, axis triad, coordinate read-out, view toolbar; light theme via the button top right
- [x] v0.9: named parameters and formulas in every number box
- [x] v0.10: sketch constraints (locked lengths, horizontal, vertical, perpendicular)
- [x] v0.11: hole tool (through/depth, counterbore, countersink)
- [x] v0.12: sweep, equal and parallel constraints
- [x] v0.13: fillet and chamfer on any straight edge
- [x] v0.14: pattern/mirror of the whole part, tangent constraints
- [x] v0.15: shell any part, with open faces
- [x] v0.16: fillets and chamfers on inside edges
- [x] v0.17: project a face outline into a sketch
- [x] v0.18: sketch fillet (round corners of line shapes)
- [x] v0.19: construction shapes
- [x] v0.20: sketch mirror
- [x] v0.21: sketch pattern (row or circle)
- [x] v0.22: dimensions between shapes
- [x] v0.23: section view
- [x] v0.24: move and turn the part, drop onto the ground
- [x] v0.25: part colour, 3MF export
- [x] v0.26: metric screw threads (bolt and nut)
- [x] v0.27: spline curves in sketches
- [x] v0.28: more than one body, combine bodies
- [x] v0.29: SVG import
- [x] v0.30: joints (snap a body onto another's face)
- [x] v0.31: self-check of example parts on every push (`--check`)
- [x] v0.32: joints follow their faces when bodies change size
- [x] v0.33: moving joints (turn, slide) with motion playback; sketches on any flat face follow the face
- [x] v0.34: interference check (overlapping bodies, collisions during joint motion)
- [x] v0.35: insert STL/OBJ meshes as bodies
- [x] v0.36: split a body with a plane, scale bodies
- [x] v0.37: overhang view for 3D printing
- [x] v0.38: properties panel: size, volume, printed weight
- [x] v0.39: fillets and chamfers on curved edges
- [x] v0.40: lay a body flat on a face
- [x] v0.41: press pull a face
- [x] v0.42: sketch trim, closed areas from separate lines
- [x] v0.43: coils and springs
- [x] v0.44: DXF import and export
- [x] v0.45: sketch extend, snap to crossings and curves
- [x] v0.46: honeycomb fill
- [x] v0.47: ribs
- [x] v0.48: screw hole presets (clearance, counterbore, countersink, heat-set inserts)
- [x] v0.49: fillet between separate lines, F1 shortcut list
- [x] v0.50: canvas pictures to trace over
- [x] v0.51: drag sketch points, connected ends follow
- [x] v0.52: sketch chamfers, midpoint and quadrant snapping
- [x] v0.53: tilted sketch planes
- [x] v0.54: any font for text
- [x] v0.55: suppress features in the timeline
- [x] v0.56: roll back the timeline, insert features in the middle
- [x] v0.57: fillet all edges at once, STL per body
- [x] v0.58: measure angles and face areas
- [x] v0.59: 3-point circle, centre rectangle
- [x] v0.60: autosave and crash recovery
- [x] v0.61: thin extrude (walls from open lines)
- [x] v0.62: ellipses
- [x] v0.63: copy / paste sketch shapes
- [x] v0.64: box, cylinder, sphere, torus
- [x] v0.65: rename and reorder features
- [x] v0.66: pattern along a path
- [x] v0.67: turn and scale sketch shapes
- [x] v0.68: section cut to DXF
- [x] v0.69: body names, show only one body
- [x] v0.70: clearance between bodies
- [x] v0.71: fillet all edges of a face
- [x] v0.72: lithophanes from pictures
- [x] v0.73: gears
- [x] v0.74: x-ray and orthographic views
- [x] v0.75: bolt and nut
- [x] v0.76: centre of mass
- [x] v0.77: text along a curve
- [x] v0.78: grid pattern (rows)
- [x] v0.79: box with lid (parametric enclosure)
- [x] v0.80: save a picture (PNG) of the part
- [x] v0.81: recent files
- [x] v0.82: twisted extrude, smooth shading
- [x] v0.83: angle rule for sketch corners
- [x] v0.84: extrude end size (cones, frustums, flared vases)
- [x] v0.85: wrap extrudes round a cylinder (text on round parts)
- [x] v0.86: star shapes
- [x] v0.87: parameter sliders
- [x] v0.88: spinning picture (animated GIF)
- [x] v0.89: revolve around a drawn line
- [x] v0.90: examples menu
- [x] v0.91: editable gears
- [x] v0.92: move as a copy (new body)
- [x] v0.93: print-in-place hinge
- [x] v0.94: thin wall check
- [x] v0.95: Voronoi fill
- [x] v0.96: duplicate features
- [x] v0.97: tubes (hollow, both ends open)
- [x] v0.98: sweep with twist and end size
- [x] v0.99: knurled grip pattern on round extrudes
- [x] v1.0: start panel with examples and recent files
- [x] v1.1: loft through any number of shapes
- [x] v1.2: pipe along a path
- [x] v1.3: snap-fit hook
- [x] v1.4: STL laid out for printing
- [x] v1.5: hull of two bodies
- [x] v1.6: drag arrow for extrude distance
- [x] v1.7: trace a picture into sketch outlines
- [x] v1.8: exploded view
- [x] v1.9: best way up for printing
- [x] v1.10: wall round an open line (Offset on lines)
- [x] v1.11: drag arrow for press pull
- [x] v1.12: UI scales with screen size and Windows DPI (UI size menu, Ctrl +/-, F11 fullscreen)
- [x] v1.13: Settings window (gear button, Ctrl+,): theme, UI size, view, mouse, autosave, print defaults
- [x] v1.14: version history like git (clock button, Ctrl+H): every save is a version, branches, open old versions
- [x] v1.15: motion study: hinge joints, parts ride along, motion links, contact stops, gravity
- [x] v1.16: updates itself from GitHub releases
- [x] v1.17: technical drawings: views with hidden lines, dimensions, title block, PDF and DXF
- [x] v1.18: ASSEMBLE / SIMULATE / INSPECT / MAKE tabs, select in the 3D view, box select, right-click menu, export picks bodies, joints in the browser, mechanism examples
- [x] v1.19: sheet metal
- [x] v1.20: sketch solver: constraints between shapes, driving dimensions, fully constrained colour; search commands (Ctrl+K), undo list; linked components (insert another design, updates when it changes); variants / design table (S/M/L of one part, export them all)
- [x] Stress study: fixed faces, force, PLA/PETG/ABS/steel, colour map and safety factor
- [x] Render workspace: materials, environment light, soft shadows, floor reflections, PNG up to 4K
- [x] Flat interface: icon-only buttons, a filled icon for every tool, floating browser
- [x] v1.21: home screen, projects with documentation, data panel, saving with one key; several models in tabs; drawings of assemblies (parts list with balloons, section and detail views, tolerances and notes); stress study with several loads and a PDF report; features that follow the part; Fusion's look and shortcut keys
- [x] v1.22: easier assemblies: insert models from the data panel, components in the browser, drag parts, lock in place, joints with a preview that hold on to holes and corners, collision warning; sketching like Fusion: snapping, constraints and dimensions while you draw; STEP files, open and save, with real round surfaces; sorted tool lists; a time limit on heavy steps
- [x] v1.23: Hole, Box and Move/Copy windows like in Fusion, with arrows on the part and a red preview of the hole; construction planes, axes and points that follow the part; follows the size set in Windows, and no lost clicks
- [x] v1.24: stress study for 3D prints (layers, infill, more materials) with a report of several pages; new icons; one Import button for every file type; a view cube with clickable edges and corners; the program's own files in their own folder
- [x] v1.25: sketches tied to the edges of the part, extrude and revolve of several areas, threaded holes and several holes in one step, stress study with vibration, buckling, heat, lighter shapes and loads on a point
- [x] v1.26: drawings like in Fusion (more views and dimensions, several sheets, centre lines, tolerances, hole table); delete face, press pull on curved faces, draft, thicken, extrude to a face; New body, Join or Cut picked by itself; units in number boxes; stress study of several parts together, with a report for every study
- [x] v1.27: `D` for a dimension at any time, red constraint icons with explanations, Intersect, tangent chain; holes in the middle of round edges, mirror and patterns from a clicked face or edge; drawings with broken views, inches, lines and pictures; fixes from building real parts by hand
- [x] v1.28: Z is up everywhere, as in Fusion; a click picks faces, edges and sketch areas, then the tool; quick rebuilds of big designs; later steps follow when an early one changes, and steps can be dragged in the timeline; tidier dialogs that fit small windows; real cut faces in the section view
- [ ] Version history in the cloud (share and sync designs; the storage is already built for it, see docs/version-history.md and docs/library.md)
=======
| Tool | Key | How |
| --- | --- | --- |
| Line | `L` | Click point after point, or type a length + `Enter`. Click the start point to close the shape. |
| Arc | `A` | While drawing lines, press `A`: the next segment curves on smoothly from the last one (`L` goes back to straight). On its own: click the start, the end, then a point the arc passes through. |
| Spline | `W` | Click points: a smooth curve goes through all of them. Click the first point to close it into a profile you can extrude, or press `Enter` to keep it open (for sweep paths). |
| Rectangle | `R` | Click a corner, then the opposite corner. Or type width, `Tab`, height, `Enter`. |
| Circle | `C` | Click the centre, then the size. Or type a diameter + `Enter`. |
| Slot | `Shift+O` | Click one end, then the other. Or type length, `Tab`, width, `Enter`. |
| Polygon | `Shift+P` | Click the centre, then the size (6 sides; change sides and rotation in the panel). |
| Text | `Shift+T` | Click where the text starts, then type it in the panel (height, rotation too). Extrude it to emboss, or put it inside another shape to engrave it. |
| Offset | `O` | Select a closed shape, press `O`, type a distance (negative = inward). It follows the original when that changes. The ring between them is its own profile: handy for rims and walls. |
| Import | Ctrl+I, or INSERT on the ribbon | One button for STL, 3MF, OBJ, STEP, SVG, DXF and other designs (.pcad). An SVG or DXF drawing lands in the open sketch, or in a new one on the plane or face you click. Real sizes (mm, cm, in) are kept; unitless icons are scaled to 50 mm. Convert text to paths first. |
| Construction | `X` | Select a shape and press X: it becomes a dashed helper that never turns into solid (no profile, no hole). X again to undo. |
| Sketch mirror | `Shift+I` (in a sketch) | Select a shape, press Shift+I, click a straight line or an axis: a mirrored copy appears on the other side. |
| Sketch pattern | ribbon | Select a shape, press Pattern, set count and step (row) or count and angle (circle around the origin), then Apply. |
| Dimension | `D` | Click a point, then a point on another shape: that shape stays at the typed X/Y distance from the first (or from the origin). |
| Move/Copy | `M` | Shift and turn bodies with arrows and rings, from one point to another, or as a copy. **Drop onto the ground** puts its lowest point at height 0 for printing. |
| Colour | ribbon, INSPECT | Pick a colour for the part (saved in the file, and in 3MF exports). |
| Bodies | panel: Body | An extrude, revolve, loft or sweep can start a **New body** instead of joining. Later features pick which body they change; cuts can hit **All bodies**. Hide bodies with the eye in the browser, click one to pick it for Colour. |
| Combine | ribbon, MODIFY | Join, cut or intersect one body with another, and keep or use up the tool body. |
| Insert / Make component / Lock | ASSEMBLE tab, COMPONENTS | Put one of your models into this design, or drag it in from the data panel. Drag a part to move it, `Shift` for up and down. A locked part stays where it is. |
| Joint / Hinge / Turn / Slider | SOLID tab, JOINTS (all four on the ASSEMBLE tab) | Click a flat face of one body, then a face of another: the first body snaps onto it, centred, faces touching (or pick **As built** to leave it where it is). Set a gap and a turn. Hinge: then click an edge for the hinge line. **Driven by** links it to another joint with a ratio. |
| Motion study | SIMULATE tab | A slider per moving joint, **Play** (back and forth), **Gravity** (let go: lids fall shut and bounce), **Contact** (parts stop where they touch another body). Parts jointed onto a moving part ride along. Examples: *Robot arm*, *Gear train with crank*, *Cabinet*, *Tower crane*. |
| Select | click / drag in the 3D view | Click a body to select it (`Shift`/`Ctrl` adds). Drag a box over empty space: left to right picks what is inside, right to left also what it touches. Right-click for a menu. |
| 3MF export | ribbon, MAKE | Like STL but keeps millimetres and the colour. |
| STEP files | `Ctrl+I`, `Ctrl+O`, MAKE > OTHER CAD | Move parts to and from Fusion and other CAD programs. Flat faces, holes, cylinders, cones, balls and rounded rims are real surfaces in the file. Threads and twists are saved as small flat pieces, and the program says so. |
| Thread | ribbon, CREATE | Click a sketch circle: an M-size thread (8 = M8, pitch filled in). Outside on a rod (bolt) or Inside in solid material (nut, with clearance). |
| Section view | ribbon, INSPECT | Cuts the part open on screen along X, Y or Z (slide it with - / +). View only. |
| Sketch fillet | `F` | Set a radius in the panel, then click corners of line shapes to round them. |
| Project | `P` | In a sketch, hover the part and click a flat face: its outline (and holes) are copied into the sketch as lines. **Intersect** (in the CREATE list) does the same where a face or edge goes through the sketch plane. |
| Select | `Esc` | Click a shape to edit its numbers in the right panel (position, size, **corner radius**), or **drag it** to move it. `Del` deletes it. |
| Constraints | in the dialog | Select a line shape: type a length to lock it, or click **H** (flat), **V** (upright) or **90°** (square to the previous line). **=** and **//** make two lines equal or parallel: click it on one line, then on the other. **T** makes an arc flow smoothly from the segment before it. Typed lengths and flat/upright lines become constraints automatically while you draw. |

| Dimension | `D` | Click a line, a circle or two things, move to where the number should be, click, type. Above or beside two points gives the width or the height. Drag a number to move it, click it to change it, right-click it for more. |

**While you draw** the mouse snaps to ends, middles, centres, crossings and curves (hold `Ctrl` to draw freely). Dashed lines show
what a point lines up with, and a small yellow mark shows the constraint the line gets: flat, upright, square, parallel, tangent or joined.
Press on the last point of a line and pull to go on with an arc. `Ctrl+Z` takes back one point.
**To change a sketch**, drag a point, a line or the edge of a circle: everything joined to it follows, and dimensions hold.
Blue lines can still move, white (dark in the light theme) ones are fully decided.

`Enter` or the green tick finishes the sketch. `Esc` only steps back: it stops the tool, then clears what is selected.

**2. Make it solid**

| Feature | Key | How |
| --- | --- | --- |
| Extrude | `E` | Click a closed shape, type a distance, `Enter`. Shapes drawn inside it become holes. Choose **Join** or **Cut**, one side or both. |
| Revolve | `Shift+V` | Click a closed shape; it spins around the sketch's X or Y axis (the red/green line). Great for round things. |
| Fillet / Chamfer / Shell | ribbon, MODIFY | Fillet/Chamfer lets you click edges of the part, straight or curved, inside or outside, and type a radius. Shell hollows the whole part (click faces to leave them open). An extrude can also round or bevel its own end/start edges, or be hollow, from its dialog. The extrude dialog also has **Taper** (draft angle). |
| Loft | ribbon, CREATE | Click one shape, then a shape in another sketch: makes a smooth skin between them (square base to round top, and so on). To get a sketch above another one, set **Plane offset** in the sketch dialog. |
| Sweep | ribbon, CREATE | Click a closed shape, then a path (line, arcs, outline) in another sketch: the shape slides along it. Pipes, handles, rails. |
| Hole | `H` | Click the face, then one or two edges to measure from, and type the distances. Several holes in one go: click the face once for each. Or click circles in a sketch. Through or to a depth; simple, counterbore or countersink; sizes for common screws; printable threads (M2 to M20). |
| Pattern | `Shift+A` | Copies the whole part, or only the feature selected in the timeline, in a line (count + spacing) or in a circle around X/Y/Z. Works for cuts too: a ring of holes is one hole + a pattern. |
| Mirror | `Shift+I` | Mirrors the whole part (or the feature selected in the timeline) across the Top, Front or Right plane, or across a construction plane. |
| Construction planes, axes, points | ribbon, CONSTRUCT | Click what the plane or axis should come from (a face, an edge, a hole, corners), type a distance or angle, OK. It follows the part when that changes. Sketch on a plane, mirror or split the part there, or turn a revolve or pattern round an axis. |
| Parameters | ribbon, MODIFY | Make named numbers (like `wall = 2`). Type a name or a formula (`wall * 2`, `40/2 + 3`) in any number box; a small **fx** shows it comes from a formula. Change the parameter and everything follows. |

**3. Change things:** double-click anything in the timeline (bottom) to edit it. The browser (left) lists planes, sketches and bodies; click a plane to sketch on it, click the eye to hide things. Click a side, an edge or a corner of the view cube (top right) to look from there, or drag the cube to turn the view. Sketches drawn on a face move along when that face moves.

| Other | Key |
| --- | --- |
| Measure two points | `I` |
| Move / joint / colour | `M` / `J` / `A` |
| Hide or show what is selected | `V` |
| Search for a tool, at the mouse | `S` |
| Fit view | `F6` |
| Standard views: iso / front / top / right | `0` / `1` / `2` / `3` |
| Undo / Redo | `Ctrl+Z` / `Ctrl+Y` |
| New / Open / Save / Save a copy | `Ctrl+N` / `Ctrl+O` / `Ctrl+S` / `Ctrl+Shift+S` (a new model asks for a name and a project the first time) |
| Next tab / previous tab / close the tab | `Ctrl+Tab` / `Ctrl+Shift+Tab` / `Ctrl+W` (every open model has its own tab) |
| Data panel: your models beside the 3D view | `Ctrl+P` |
| Export STL for your slicer (pick the bodies first) | `Ctrl+E` |
| Select all bodies (or all shapes in a sketch) | `Ctrl+A` |
| Version history: old versions and branches | `Ctrl+H` (every save is a version) |

**Camera:** right drag = orbit, middle drag = pan, Shift + middle drag = orbit, wheel = zoom to the mouse.
**Snapping:** to a grid, corners, circle centres and the part's corners. Hold `Alt` to turn it off.

### Example: a bracket with a boss

1. `K`, click the blue Top plane. `R`, click, type `90` `Tab` `60` `Enter`. `C`, click inside, `6` `Enter` (twice, for two holes). `Enter` twice to finish.
2. `E`, click the rectangle, `6` `Enter`.
3. `K`, click the top face. `C`, click the middle, `30` `Enter`. `Enter`. `E`, click the circle, `14` `Enter`.
4. `K`, click the top of the boss. `C`, `16` `Enter`, `Enter`. `E`, click it, type `-12`, click **Cut**, `Enter`.
5. Double-click `Extrude1` and change it to `10`. Watch everything follow. `Ctrl+E` to export.

### Home, projects and notes

The **house tab** shows everything you have saved. `Ctrl+S` saves the open model (and a version of it) straight away; only
a new model asks for a name and a project. A **project** holds models that belong together and their **documentation**:
notes with check lists, pictures and other files, and the technical drawings. In a note you can put a model or a drawing
that always shows the newest version. Right-click anything to rename, move, copy or delete it; what you delete waits
under **Deleted**. The **data panel** (four squares top left, `Ctrl+P`) shows a project beside the 3D view.

It is all ordinary files in `Documents\ParametricCAD` (see [docs/library.md](docs/library.md)), so a backup is a copy of that folder.

### Technical drawings

Pick **DRAWING** in the workspace menu (top left). The part is laid out on a paper sheet (A4 to A0) the way a
workshop drawing should be: front, top and side views lined up (1st angle ISO like in Europe, or 3rd angle US),
an isometric view in the free corner, dashed **hidden lines**, centre marks on holes and a **title block**
(title, part number, material, drawn by, date, scale). The scale is picked to fit (1:1, 1:2, 2:1 ...) or set by hand.
The ribbon, the browser with the views, and the sheets along the bottom work like in Fusion.

- **More views:** `V` puts a new view of any side on the sheet, `J` makes the views beside it, `R` turns it. A view can be **shaded**.
- **Several sheets:** **+** at the bottom. They become pages of the same PDF.
- **Automatic dimensions:** overall width, height and depth, and the diameter of every round hole (`4× Ø6`).
- **Your own dimensions:** `D`, click two corners or line ends in a view, then where the line goes
  (move up/down for a horizontal one, sideways for a vertical one, to a corner for one along the slope). Click a circle for its diameter.
  Click a round corner for its radius, two edges for their angle. There are also ordinate, baseline and chain dimensions, and
  **Arrange** puts them in tidy rows. They follow the part, and turn red when what they measured is gone.
  Select one to add text before/after the number (`2×`, ` H7`, ` ±0.1`), drag it to move it, `Del` deletes it.
- **Tolerances and text:** click any dimension, also an automatic one, and pick `±`, upper / lower or limits in the panel,
  or put a line of text under it. *ISO 2768* puts a general tolerance in the title block.
- **Section views:** `C`, click two points in the front, top or side view, then where the section goes. The part is cut open
  along the line and hatched, each body its own way. Drag the line with the arrows to cut somewhere else.
- **Detail views:** `M`, click the middle of an area, how big the circle is, and where the bigger copy goes. Works on sections too.
- **Parts list:** `P` puts a table of the bodies over the title block (item, quantity, name, material) and a numbered **balloon** on
  each. Equal bodies are counted on one line. Click a line to change the name or material. `B` places a balloon by hand,
  and *Exploded* pulls the bodies apart in the isometric view.
- **Notes:** `T`, click what the arrow points at, then where the text goes. `|` starts a new line.
- **Signs and tables:** centre lines, surface texture, feature control frames, datums, a hole table (`H`) and a revision history.
- **Broken views:** `K`, click where the dull part of a long view begins and ends, and it is left out. Dimensions still show the real size.
- **Your own lines and pictures:** line (`L`), rectangle, circle, arc, and a logo or photo on the sheet.
- **mm, inches or both**, on A4 to A0 or ANSI A to D.
- **Drag views** to tidy up; the top and side views stay lined up with the front view.
- **Export PDF** (vector, ready to print at the paper size) or **DXF** (mm, layers for visible, hidden and centre lines,
  dimensions and text) from the ribbon, and the tables as **CSV**.

The drawing is saved in the `.pcad` file and follows every change to the part.

![The gearbox as a technical drawing](docs/drawing.png)

![An assembly drawing: parts list, balloons, a section and a detail](docs/drawing-assembly.png)

### Rendering

Pick **RENDER** in the workspace menu (or **Render** on the MAKE tab) for pictures that look like the real thing:

- **Materials:** click a body, then a ball in the material library: glossy or matte plastic, PLA print with
  layer lines, rubber, car paint, ceramic, brushed / polished / anodised aluminium, steel, chrome, gold, copper,
  brass, oak and glass. Plastics and paint keep the body's own colour. No body picked = every body.
- **Light:** Studio, Outdoor (sky and sun), Dark studio or White. The light also shows up in reflections.
  Turn it, raise or lower it, and make the shadows harder or softer with the sliders.
- **Floor:** catches the shadow, darkens softly where the part stands on it, and can reflect the part (soft or mirror).
- **In-canvas render:** while nothing moves, the view keeps getting smoother (soft shadows, clean edges).
- **Render PNG** (`R`): up to 3840 x 2160, Draft / Good / Best quality.

Materials and the scene are saved in the `.pcad` file.

![The gearbox rendered: brushed aluminium, gold, PLA and chrome](docs/render.png)

### Stress study: will it hold?

**SIMULATE > Stress.** Click a face that is held (screwed or glued down, blue), then a face a force pushes on
(orange). The part is filled with small cubes and worked out as a linear elastic solid (finite elements) in the
background, usually in a second or two.

- **Held faces**, as many as you need: *Fixed* cannot move at all, *Slides* is held square to the face but free to
  slide along it. On a round hole that is a pin or bearing.
- **Loads**, as many as you need: **force** (N, in any direction), **pressure** (MPa, square to the face), **twist**
  (Nm, round the middle of a round or flat face) and the part's **own weight**.
- **Whole face or point:** a load or a hold can sit on a whole face, or on a small round place you click. Points catch corners and
  the middle of a face, and you can type X, Y, Z and how wide the place is.
- **Safety factor:** how many times stronger the part is than it needs to be. Green above 2, orange between 1 and 2,
  red below 1 (it breaks).
- **Weakest spot:** labelled in the view, with the load that causes most of it. The buttons **1 2 3** turn the view to
  the weakest spots.
- **Layers and infill:** say which way the layers are stacked, how much infill there is and how thick the walls are. The study
  counts that layers come apart more easily than the plastic itself breaks, and that the inside is mostly air.
- **Can take:** how big each load may get before the safety factor is down to 2, and when the part gives way.
- Five views: **Setup**, **Stress** (blue relaxed, red working hardest), **Safety** (red breaks, yellow is 2 times stronger than
  needed), **Movement** and **Layers** (what pulls them apart). **Bent shape** and **Play** show how it bends, **Cut open** shows the
  inside, and **Read a point** reads the answer where you click.
- **Lasts** says how many times the load can come and go, and **Trust it?** checks the answer with smaller cubes.
- The list at the top changes to other studies of the same part: **Vibration** (which speeds make it shake), **Buckling** (thin parts
  that jump out to the side), **Heat** (how warm it gets, and what that does to it) and **Lighter shape** (takes away the material
  that does no work).
- **Report...** writes a PDF of several pages: the answer first, then the loads, the part from all sides and cut open, the weakest
  spots close up, and how other print directions and materials would do.
- Materials: **PLA, PETG, ABS, ASA, PC, nylon, PLA and nylon with carbon fibre, resin, steel and aluminium**. Change the size of a
  load and the numbers update at once.
- The setup is **saved in the design** and follows the part when it changes. If a face is gone, the study says which one.

It is an estimate: the material numbers are typical ones, and your printer and settings can be well off them. Keep a safety factor
of 2 or more. TPU and other rubber are not in the list, because they bend far more than this way of working it out can handle.

![Stress study on the L bracket](docs/stress.png)

### Sheet metal

The **SHEET METAL** tab (next to MAKE) makes bent parts from flat sheet: brackets, trays, covers.

- **Sheet:** click a closed sketch shape. It becomes a flat plate (holes in it are kept). The sheet has its
  **thickness**, inside **bend radius** and **K-factor** (where the neutral layer sits; 0.44 suits most steel and aluminium).
- **Flange:** click an edge of the sheet (they light up), set length, angle and up or down. A flange's tip edge
  can get a flange of its own, so lips and channels are easy.
- **Bend:** draw a line across the plate in a sketch and click it. The sheet folds along it (the smaller side moves).
- **Unfold** shows the flat pattern; **Flat DXF** saves it with the cut outline on layer `CUT` and the bend lines
  with `UP 90 R1.5` notes on layer `BEND`, ready for a laser cutter and a press brake.

Bends take exactly the flat length the radius and K-factor say, so the unfolded part is the right size to cut.
Two examples are under **Examples** on the tab.

![A sheet metal bracket](docs/sheet-metal.png)

## Roadmap

- [x] v0.1: 3D window and camera
- [x] v0.2: sketching, extrude with holes, STL export
- [x] v0.3: parametric timeline, edit anything, sketch on faces, cut, revolve, rounded corners, measure, save/open, redo
- [x] v0.4: slots, polygons, drag shapes, pattern (line/circle), mirror, standard views
- [x] v0.5: new interface: ribbon toolbar with icons and tooltips, browser, timeline strip, view cube, dialogs, Inter font
- [x] v0.6: fillet/chamfer on extrude edges, shell (hollow), taper
- [x] v0.7: text (emboss/engrave), sketch offsets
- [x] v0.7.1: arcs (tangent and 3-point)
- [x] v0.7.2: loft, sketch plane offset
- [x] v0.8: engineer-style dark interface: workspace menu, tool groups with drop-down lists, tree browser, property-grid dialogs, axis triad, coordinate read-out, view toolbar; light theme via the button top right
- [x] v0.9: named parameters and formulas in every number box
- [x] v0.10: sketch constraints (locked lengths, horizontal, vertical, perpendicular)
- [x] v0.11: hole tool (through/depth, counterbore, countersink)
- [x] v0.12: sweep, equal and parallel constraints
- [x] v0.13: fillet and chamfer on any straight edge
- [x] v0.14: pattern/mirror of the whole part, tangent constraints
- [x] v0.15: shell any part, with open faces
- [x] v0.16: fillets and chamfers on inside edges
- [x] v0.17: project a face outline into a sketch
- [x] v0.18: sketch fillet (round corners of line shapes)
- [x] v0.19: construction shapes
- [x] v0.20: sketch mirror
- [x] v0.21: sketch pattern (row or circle)
- [x] v0.22: dimensions between shapes
- [x] v0.23: section view
- [x] v0.24: move and turn the part, drop onto the ground
- [x] v0.25: part colour, 3MF export
- [x] v0.26: metric screw threads (bolt and nut)
- [x] v0.27: spline curves in sketches
- [x] v0.28: more than one body, combine bodies
- [x] v0.29: SVG import
- [x] v0.30: joints (snap a body onto another's face)
- [x] v0.31: self-check of example parts on every push (`--check`)
- [x] v0.32: joints follow their faces when bodies change size
- [x] v0.33: moving joints (turn, slide) with motion playback; sketches on any flat face follow the face
- [x] v0.34: interference check (overlapping bodies, collisions during joint motion)
- [x] v0.35: insert STL/OBJ meshes as bodies
- [x] v0.36: split a body with a plane, scale bodies
- [x] v0.37: overhang view for 3D printing
- [x] v0.38: properties panel: size, volume, printed weight
- [x] v0.39: fillets and chamfers on curved edges
- [x] v0.40: lay a body flat on a face
- [x] v0.41: press pull a face
- [x] v0.42: sketch trim, closed areas from separate lines
- [x] v0.43: coils and springs
- [x] v0.44: DXF import and export
- [x] v0.45: sketch extend, snap to crossings and curves
- [x] v0.46: honeycomb fill
- [x] v0.47: ribs
- [x] v0.48: screw hole presets (clearance, counterbore, countersink, heat-set inserts)
- [x] v0.49: fillet between separate lines, F1 shortcut list
- [x] v0.50: canvas pictures to trace over
- [x] v0.51: drag sketch points, connected ends follow
- [x] v0.52: sketch chamfers, midpoint and quadrant snapping
- [x] v0.53: tilted sketch planes
- [x] v0.54: any font for text
- [x] v0.55: suppress features in the timeline
- [x] v0.56: roll back the timeline, insert features in the middle
- [x] v0.57: fillet all edges at once, STL per body
- [x] v0.58: measure angles and face areas
- [x] v0.59: 3-point circle, centre rectangle
- [x] v0.60: autosave and crash recovery
- [x] v0.61: thin extrude (walls from open lines)
- [x] v0.62: ellipses
- [x] v0.63: copy / paste sketch shapes
- [x] v0.64: box, cylinder, sphere, torus
- [x] v0.65: rename and reorder features
- [x] v0.66: pattern along a path
- [x] v0.67: turn and scale sketch shapes
- [x] v0.68: section cut to DXF
- [x] v0.69: body names, show only one body
- [x] v0.70: clearance between bodies
- [x] v0.71: fillet all edges of a face
- [x] v0.72: lithophanes from pictures
- [x] v0.73: gears
- [x] v0.74: x-ray and orthographic views
- [x] v0.75: bolt and nut
- [x] v0.76: centre of mass
- [x] v0.77: text along a curve
- [x] v0.78: grid pattern (rows)
- [x] v0.79: box with lid (parametric enclosure)
- [x] v0.80: save a picture (PNG) of the part
- [x] v0.81: recent files
- [x] v0.82: twisted extrude, smooth shading
- [x] v0.83: angle rule for sketch corners
- [x] v0.84: extrude end size (cones, frustums, flared vases)
- [x] v0.85: wrap extrudes round a cylinder (text on round parts)
- [x] v0.86: star shapes
- [x] v0.87: parameter sliders
- [x] v0.88: spinning picture (animated GIF)
- [x] v0.89: revolve around a drawn line
- [x] v0.90: examples menu
- [x] v0.91: editable gears
- [x] v0.92: move as a copy (new body)
- [x] v0.93: print-in-place hinge
- [x] v0.94: thin wall check
- [x] v0.95: Voronoi fill
- [x] v0.96: duplicate features
- [x] v0.97: tubes (hollow, both ends open)
- [x] v0.98: sweep with twist and end size
- [x] v0.99: knurled grip pattern on round extrudes
- [x] v1.0: start panel with examples and recent files
- [x] v1.1: loft through any number of shapes
- [x] v1.2: pipe along a path
- [x] v1.3: snap-fit hook
- [x] v1.4: STL laid out for printing
- [x] v1.5: hull of two bodies
- [x] v1.6: drag arrow for extrude distance
- [x] v1.7: trace a picture into sketch outlines
- [x] v1.8: exploded view
- [x] v1.9: best way up for printing
- [x] v1.10: wall round an open line (Offset on lines)
- [x] v1.11: drag arrow for press pull
- [x] v1.12: UI scales with screen size and Windows DPI (UI size menu, Ctrl +/-, F11 fullscreen)
- [x] v1.13: Settings window (gear button, Ctrl+,): theme, UI size, view, mouse, autosave, print defaults
- [x] v1.14: version history like git (clock button, Ctrl+H): every save is a version, branches, open old versions
- [x] v1.15: motion study: hinge joints, parts ride along, motion links, contact stops, gravity
- [x] v1.16: updates itself from GitHub releases
- [x] v1.17: technical drawings: views with hidden lines, dimensions, title block, PDF and DXF
- [x] v1.18: ASSEMBLE / SIMULATE / INSPECT / MAKE tabs, select in the 3D view, box select, right-click menu, export picks bodies, joints in the browser, mechanism examples
- [x] v1.19: sheet metal
- [x] v1.20: sketch solver: constraints between shapes, driving dimensions, fully constrained colour; search commands (Ctrl+K), undo list; linked components (insert another design, updates when it changes); variants / design table (S/M/L of one part, export them all)
- [x] Stress study: fixed faces, force, PLA/PETG/ABS/steel, colour map and safety factor
- [x] Render workspace: materials, environment light, soft shadows, floor reflections, PNG up to 4K
- [x] Flat interface: icon-only buttons, a filled icon for every tool, floating browser
- [x] v1.21: home screen, projects with documentation, data panel, saving with one key; several models in tabs; drawings of assemblies (parts list with balloons, section and detail views, tolerances and notes); stress study with several loads and a PDF report; features that follow the part; Fusion's look and shortcut keys
- [x] v1.22: easier assemblies: insert models from the data panel, components in the browser, drag parts, lock in place, joints with a preview that hold on to holes and corners, collision warning; sketching like Fusion: snapping, constraints and dimensions while you draw; STEP files, open and save, with real round surfaces; sorted tool lists; a time limit on heavy steps
- [x] v1.23: Hole, Box and Move/Copy windows like in Fusion, with arrows on the part and a red preview of the hole; construction planes, axes and points that follow the part; follows the size set in Windows, and no lost clicks
- [x] v1.24: stress study for 3D prints (layers, infill, more materials) with a report of several pages; new icons; one Import button for every file type; a view cube with clickable edges and corners; the program's own files in their own folder
- [x] v1.25: sketches tied to the edges of the part, extrude and revolve of several areas, threaded holes and several holes in one step, stress study with vibration, buckling, heat, lighter shapes and loads on a point
- [x] v1.26: drawings like in Fusion (more views and dimensions, several sheets, centre lines, tolerances, hole table); delete face, press pull on curved faces, draft, thicken, extrude to a face; New body, Join or Cut picked by itself; units in number boxes; stress study of several parts together, with a report for every study
- [x] v1.27: `D` for a dimension at any time, red constraint icons with explanations, Intersect, tangent chain; holes in the middle of round edges, mirror and patterns from a clicked face or edge; drawings with broken views, inches, lines and pictures; fixes from building real parts by hand
- [x] v1.28: Z is up everywhere, as in Fusion; a click picks faces, edges and sketch areas, then the tool; quick rebuilds of big designs; later steps follow when an early one changes, and steps can be dragged in the timeline; tidier dialogs that fit small windows; real cut faces in the section view
- [ ] Version history in the cloud (share and sync designs; the storage is already built for it, see docs/version-history.md and docs/library.md)
>>>>>>> theirs
- [ ] Slicer

What came when is in [CHANGELOG.md](CHANGELOG.md), all the way back to v0.1, which was a cube you could spin.

Something wrong? Look at [Troubleshooting](https://github.com/Verdantaunt/parametric-cad/wiki/Troubleshooting), or [open an issue](https://github.com/Verdantaunt/parametric-cad/issues).

## Building it yourself

You don't need this to use the program.

Install Visual Studio Community with the **Desktop development with C++** workload, clone this repo from its start screen, wait for CMake to finish (it downloads raylib, Manifold and nlohmann/json on its own), pick `ParametricCAD.exe` as startup item and press F5. Linux, and how the exe is made: [Building from source](https://github.com/Verdantaunt/parametric-cad/wiki/Building-from-source). How it all hangs together: [How the code works](https://github.com/Verdantaunt/parametric-cad/wiki/How-the-code-works).

## Making a new release

1. Add a `## vX.Y.Z` section to [CHANGELOG.md](CHANGELOG.md) saying what changed. It becomes the text of the release page, and the release stops if it's missing.
2. **Actions** tab → **Release** → **Run workflow** → type the version. GitHub builds the exe and publishes it.

The [wiki](https://github.com/Verdantaunt/parametric-cad/wiki) is written in `docs/wiki`. The **Wiki** workflow copies it over when it changes on main.

To fix the text of releases already out: edit CHANGELOG.md, then run the workflow with **notes_only** ticked.

<<<<<<< ours
||||||| base
## Building it yourself (optional)

Install Visual Studio Community with the **Desktop development with C++** workload, clone this repo from its start screen,
wait for CMake to finish (it downloads raylib, Manifold and nlohmann/json on its own), pick `ParametricCAD.exe` as startup item and press F5.

| File | What it does |
| --- | --- |
| `src/App.cpp` | Modes, tools, input, undo/redo, saving. |
| `src/AppDraw.cpp` | Drawing the 3D view and the panels, plus the small UI widgets. |
| `src/Drawing.*` | Technical drawings: views with hidden lines, layout, dimensions, title block, PDF and DXF writers. |
| `src/AppDrawing.cpp` | The DRAWING workspace on screen: the sheet, its panel and the dimension tool. |
| `src/SheetMetal.*` | Sheet metal: flanges and bends worked out on the flat pattern, folding, the flat-pattern DXF. |
| `src/AppSheet.cpp` | The SHEET METAL tab on screen: tools, edge picking and dialogs. |
| `src/AppSelect.cpp` | Selecting in the 3D view: clicking bodies, box select, the right-click menu, the export window. |
| `src/Document.*` | The timeline: sketches, shapes, features, and the `.pcad` file format. |
| `src/Modeler.*` | Rebuilds the solid from the timeline using [Manifold](https://github.com/elalish/manifold). |
| `src/Geometry.*` | Polygon maths: inside tests, triangulation, rounded corners. |
| `src/StepWrite.cpp`, `src/StepRead.cpp` | STEP files: finds the round surfaces behind the triangles and writes them, reads files from other programs (no library). `src/AppStep.cpp` is the screen side. |
| `src/StlExport.*` | Writes binary STL (converted to Z-up for slicers). |
| `src/OrbitCamera.*` | The CAD-style camera. |
| `src/FaceRefs.*` | Finds picked faces and edges again after the part changed: which feature and sketch line made them. |
| `src/Library.*` | The library folder: models, projects, documents, deleted things, and links that follow when files move. |
| `src/AppHome.cpp` | The home screen, project pages, data panel, preview pictures and the save box. |
| `src/Note.*` | Notes: Markdown in and out, and the text editing. |
| `src/AppNotes.cpp` | The DOCUMENTATION tab: the list and the note editor on screen. |
| `src/FileDialog.*` | Windows file dialogs and folders. |

=======
## Building it yourself (optional)

Install Visual Studio Community with the **Desktop development with C++** workload, clone this repo from its start screen,
wait for CMake to finish (it downloads raylib, Manifold and nlohmann/json on its own), pick `ParametricCAD.exe` as startup item and press F5.

| File | What it does |
| --- | --- |
| `src/App.cpp` | Modes, tools, input, undo/redo, saving. |
| `src/AppDraw.cpp` | Drawing the 3D view and the panels, plus the small UI widgets. |
| `src/Drawing.*` | Technical drawings: views with hidden lines, layout, dimensions, title block, PDF and DXF writers. |
| `src/AppDrawing.cpp` | The DRAWING workspace on screen: the sheet, its panel and the dimension tool. |
| `src/SheetMetal.*` | Sheet metal: flanges and bends worked out on the flat pattern, folding, the flat-pattern DXF. |
| `src/AppSheet.cpp` | The SHEET METAL tab on screen: tools, edge picking and dialogs. |
| `src/AppSelect.cpp` | Selecting in the 3D view: clicking bodies, box select, the right-click menu, the export window. |
| `src/Document.*` | The timeline: sketches, shapes, features, and the `.pcad` file format. |
| `src/Modeler.*` | Rebuilds the solid from the timeline using [Manifold](https://github.com/elalish/manifold). |
| `src/Geometry.*` | Polygon maths: inside tests, triangulation, rounded corners. |
| `src/StepWrite.cpp`, `src/StepRead.cpp` | STEP files: finds the round surfaces behind the triangles and writes them, reads files from other programs (no library). `src/AppStep.cpp` is the screen side. |
| `src/MeshRepair.*`, `src/MeshReduce.cpp` | Repairs broken meshes, makes flat sides flat, leaves out triangles. |
| `src/ThreeMfImport.*` | Reads 3MF files. |
| `src/StlExport.*` | Writes binary STL (converted to Z-up for slicers). |
| `src/OrbitCamera.*` | The CAD-style camera. |
| `src/FaceRefs.*` | Finds picked faces and edges again after the part changed: which feature and sketch line made them. |
| `src/Library.*` | The library folder: models, projects, documents, deleted things, and links that follow when files move. |
| `src/AppHome.cpp` | The home screen, project pages, data panel, preview pictures and the save box. |
| `src/Note.*` | Notes: Markdown in and out, and the text editing. |
| `src/AppNotes.cpp` | The DOCUMENTATION tab: the list and the note editor on screen. |
| `src/FileDialog.*` | Windows file dialogs and folders. |

>>>>>>> theirs
## Credits

- [raylib](https://www.raylib.com/) (zlib), [Manifold](https://github.com/elalish/manifold) (Apache 2.0), [nlohmann/json](https://github.com/nlohmann/json) (MIT)
- [IBM Plex Sans Condensed](https://github.com/IBM/plex) for the interface (SIL Open Font License, see `assets/fonts/IBMPlex-LICENSE.txt`)
- [Inter](https://rsms.me/inter/) for text on parts (SIL Open Font License, see `assets/fonts/Inter-LICENSE.txt`)
- Icons are drawn in code (`src/UiIcons.cpp`).
- The full licence texts are in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt), which also comes with every release.
