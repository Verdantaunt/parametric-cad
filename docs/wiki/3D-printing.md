# 3D printing

There is no slicer in the program yet, so you export a file and open it in the one you use.

## Print check

<img src="icons/PrintCheck.png" width="32" alt=""> **Print check** in the MAKE tab goes over the whole part and lists what will go wrong. The numbers in the list are on the part too. Click a line and the view goes there.

![The print check](images/print-check.png)

| It finds | What the button does |
| --- | --- |
| A part that is too big for your printer | Cuts it in two, with pegs |
| Something that sticks out over nothing, or a bridge over 10 mm | Puts a 45° bevel under it, or turns the part |
| A big round hole that lies on its side | Gives it a teardrop roof |
| A counterbore or nut pocket that opens downwards | Leaves a 0.2 mm layer across the hole to print on. Push the screw through it afterwards. |
| A rounded edge on the print bed | Makes it a bevel |
| Walls that are too thin | Opens the step that made them |
| A tall part on a small foot | Turns it, if it lies better another way |
| Two parts without room between them | Makes room |

Type in the size of your printer at the top, once. The thinnest wall and how far a face may lean are there too. `Ctrl+Z` takes a fix back.

It looks at the shape only. It doesn't know your filament, your temperature or how your slicer is set.

## Other checks

| Check | What to look for |
| --- | --- |
| **Overhang** | Orange faces need support. The limit is 45° unless you change it. |
| **Best way up** (in MAKE) | Turns the part so that it needs the least support |
| **Thin walls** | Red is thinner than your limit, yellow is under twice that. Walls thinner than two lines of your nozzle, about 0.8 mm, are weak. |
| **Interference** | Bodies that overlap, or are too close and will stick together |
| [Stress study](Stress-study.md) | Whether it holds, with the layers counted |

![Thin walls in red](images/thin-walls.png)

**Lay flat on face** (in MODIFY) puts a face down on the bed.

## Export

`Ctrl+E` for STL. Tick the bodies you want.

![The export window](images/export.png)

- **One STL file with all ticked bodies**
- **One STL file per body**
- **One file, laid out side by side for printing**

|  | Format | Good to know |
| --- | --- | --- |
| <img src="icons/Export.png" width="32" alt=""> | STL | Works everywhere. No colours and no units. Slicers read it as mm. |
| <img src="icons/Export3mf.png" width="32" alt=""> | 3MF | Keeps mm and colours, and each body is its own object. Choose this one if your slicer reads it: PrusaSlicer, Bambu Studio, Cura and Orca do. |
| <img src="icons/PrintBed.png" width="32" alt=""> | Print layout | Every body on the ground, side by side, in one STL. |

## Too big for the printer

<img src="icons/PegCut.png" width="32" alt=""> **Cut with pegs** cuts the body across its longest side. Drag or type where. Pegs line the halves up, so they only need glue.

| Pegs | Good for |
| --- | --- |
| Loose | Most parts. The pegs are a body of their own, with a flat side to print on. |
| Fixed to one half | Fewer pieces, if that half prints with the cut facing up |
| Holes only | A dowel or a bit of 1.75 mm filament |

## Parts that fit together

<img src="icons/MakeRoom.png" width="32" alt=""> **Make room** cuts one body away round another, with the same gap all round. The gap follows when you change either of them.

Every printer is a bit different. <img src="icons/FitTest.png" width="24" alt=""> **Fit test** makes a pin and a plate with four holes. The tightest hole that the pin goes into is the gap you need. Until then, these are starting points:

| Fit | Gap on each side |
| --- | --- |
| Has to move freely | 0.3 to 0.4 mm |
| Goes on by hand, like a lid | 0.2 mm |
| Has to be pressed on | 0.1 mm |

Make the gap a [parameter](Parameters-and-variants.md). Then you only change one number when you know what your printer likes.

Holes usually come out a little too small. The [screw sizes](Holes-and-threads.md) in the Hole tool have room for that.

## Holes

The [Hole tool](Holes-and-threads.md) has room for heat inserts and nuts. A hole that lies on its side can have a teardrop or flat roof, which prints without support.

## Made for printing

- **Hinge** that prints as one piece
- **Snap-fit hook** and **Box with lid**
- **Honeycomb** and **Voronoi** fill in sketches, for light and stiff panels
- **Lithophane** from a picture, in the list under INSERT. Print it standing, in white, with 100% infill, and put a light behind it.
