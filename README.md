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
| **Other programs** | STEP to and from Fusion and others, STL, 3MF and OBJ (broken files are repaired), DXF, SVG | [Import and export](https://github.com/Verdantaunt/parametric-cad/wiki/Import-and-export) |
| **Paper** | Workshop drawings with sections, tolerances and parts lists, as PDF or DXF | [Drawings](https://github.com/Verdantaunt/parametric-cad/wiki/Drawings) |
| **Pictures** | Ray-traced pictures with 69 materials, decals, 11 surroundings and focus blur, up to 4K | [Rendering](https://github.com/Verdantaunt/parametric-cad/wiki/Rendering) |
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

- [ ] Version history in the cloud, to share and sync designs. The storage is already built for it, see [docs/version-history.md](docs/version-history.md) and [docs/library.md](docs/library.md).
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

## Credits

- [raylib](https://www.raylib.com/) (zlib), [Manifold](https://github.com/elalish/manifold) (Apache 2.0), [nlohmann/json](https://github.com/nlohmann/json) (MIT)
- [IBM Plex Sans Condensed](https://github.com/IBM/plex) for the interface (SIL Open Font License, see `assets/fonts/IBMPlex-LICENSE.txt`)
- [Inter](https://rsms.me/inter/) for text on parts (SIL Open Font License, see `assets/fonts/Inter-LICENSE.txt`)
- Icons are drawn in code (`src/UiIcons.cpp`).
- The full licence texts are in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt), which also comes with every release.
