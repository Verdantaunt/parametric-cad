# Sheet metal

Parts bent from flat sheet: brackets, trays and covers. The program folds the part and works out the flat piece you have to cut.

![A mounting bracket](images/sheet-metal.png)

|  | Tool | What it does |
| --- | --- | --- |
| <img src="icons/Sheet.png" width="32" alt=""> | Sheet | Click a closed sketch shape for a flat plate, or an open line for a bent profile with a bend at every corner. |
| <img src="icons/ToSheet.png" width="32" alt=""> | Convert to sheet metal | Makes a sheet of a solid that is as thick all over. See [below](#from-a-solid). |
| <img src="icons/Flange.png" width="32" alt=""> | Flange | Click one or more edges. A wall bends up from each of them. |
| <img src="icons/ContourFlange.png" width="32" alt=""> | Contour flange | A wall shaped like a line you draw, with a bend at every corner of it. |
| <img src="icons/Hem.png" width="32" alt=""> | Hem | Folds an edge back over itself: closed, open, teardrop or rolled. |
| <img src="icons/Bend.png" width="32" alt=""> | Bend | Folds the plate along a straight sketch line drawn right across it. |
| <img src="icons/Unfold.png" width="32" alt=""> | Unfold | Lays the part flat in the timeline, so you can cut across its bends. |
| <img src="icons/Refold.png" width="32" alt=""> | Refold | Bends it again, with the cuts in it. |
| <img src="icons/FlatPattern.png" width="32" alt=""> | Flat pattern | Looks at the part flat, the way it is cut. Click again to fold it. |
| <img src="icons/FileDxf.png" width="32" alt=""> | Flat DXF | Saves the flat pattern for a laser cutter. |

![The SHEET METAL tab](images/ribbon-sheet-metal.png)

## A box

1. On the **SHEET METAL** tab, draw a rectangle in a sketch and finish it.
2. **Sheet**, and click the rectangle. Set the thickness.
3. **Flange**, and click all four edges. The edges you can use are orange. Click one again to take it out.
4. Type the height, or drag the arrow. The corners are fitted to each other.
5. **Hem** on the top edges makes them safe to touch.

![Setting up a flange](images/flange.png)

## The sheet

| Setting | What |
| --- | --- |
| Bends like | A material. It fills in the K factor and a bend radius that suits the thickness. |
| Thickness | Of the sheet |
| Bend radius | On the inside of the bend |
| K factor | Where in the thickness the metal neither stretches nor is squeezed. 0.44 suits most steel. |
| Fit flanges to each other | Under *More*. Walls that meet are cut so they fit, with the gap you set. |
| Slot beside bends | A small cut where a bend stops in the middle of an edge, so the metal doesn't tear. |
| Hole in corners | A hole where two bends meet. |

They count for every bend in the sheet. A flange can have its own bend radius.

The flat length of a bend is `angle in radians x (radius + K x thickness)`. If you know the K factor of the shop that bends for you, use theirs.

## The flange

| Setting | What |
| --- | --- |
| Height from | The outer faces, the inner faces, or the end of the bend |
| Bend position | *Inside the edge*: the part stays as big as the plate was. *Outside the edge*: the wall stands beside the plate. *From the edge on*: the bend starts at the edge. |
| Width | The whole edge, a width in the middle (*Centred*), or a distance in from each end (*Two offsets*) |

## The contour flange

Draw an open line with straight sides on a plane that stands square to the edge, starting at the edge. Click **Contour flange** and then the
line. Click more edges to give them the same wall. Change the line and the flange follows.

## From a solid

![A box made into sheet, with one corner ripped](images/convert-sheet.png)

1. Make a solid that is as thick all over, for example a box with **Shell**, or open a STEP file.
2. **Convert to sheet metal**, and click the flat face that should stay where it is.
3. The orange lines are corners that became bends. Click one to rip it open instead, and again to bend it.

The thickness is measured. Sharp corners get the bend radius you type, corners that are round already keep theirs. Walls that are thinner or
thicker, or that stand in the middle of the plate, are left out, and the program says how much that was.

## Cutting

Holes and cuts made on the bent part come along to the flat pattern. To cut straight across a bend, click **Unfold**, sketch on the flat part
and cut (the bend lines are shown), then **Refold**.

![Cut across a bend, and folded again](images/sheet-unfold.png)

A tab you add with other tools is in the flat pattern when it lies in line with the sheet and is as thick. Anything else, such as a boss, is not, and the program says so.

## On a drawing

In **DRAWING**, the **Flat pattern** button puts the flat sheet on the paper with its bend lines. Dimensions can go to a bend line. If there is
more than one sheet, choose which one under *Looks at*.

## The DXF

| Layer | What |
| --- | --- |
| `CUT` | The outline and the holes |
| `BEND` | The bend lines, with notes such as `UP 90 R1.5` |

Two examples are under **Examples** on the tab.
