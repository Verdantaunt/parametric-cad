# 3D printing

There is no slicer in the program yet, so you export a file and open it in the one you use.

## Check it first

| Check | What to look for |
| --- | --- |
| **Overhang** | Orange faces need support. The limit is 45° unless you change it. |
| **Best way up** (in the Overhang bar) | Turns the part so that it needs the least support |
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

## Parts that fit together

Every printer is a bit different. These are starting points, so print a small test:

| Fit | Gap on each side |
| --- | --- |
| Has to move freely | 0.3 to 0.4 mm |
| Goes on by hand, like a lid | 0.2 mm |
| Has to be pressed on | 0.1 mm |

Make the gap a [parameter](Parameters-and-variants.md). Then you only change one number when you know what your printer likes.

Holes usually come out a little too small. The [screw sizes](Holes-and-threads.md) in the Hole tool have room for that.

## Made for printing

- **Hinge** that prints as one piece
- **Snap-fit hook** and **Box with lid**
- **Honeycomb** and **Voronoi** fill in sketches, for light and stiff panels
- **Lithophane** from a picture, in the list under INSERT. Print it standing, in white, with 100% infill, and put a light behind it.
