# Sheet metal

Parts bent from flat sheet: brackets, trays and covers. The program folds the part and works out the flat piece you have to cut.

![A mounting bracket](images/sheet-metal.png)

|  | Tool | What it does |
| --- | --- | --- |
| <img src="icons/Sheet.png" width="32" alt=""> | Sheet | Click a closed sketch shape. It becomes a flat plate, and holes in it are kept. |
| <img src="icons/Flange.png" width="32" alt=""> | Flange | Click an edge. A strip bends up from it. |
| <img src="icons/Bend.png" width="32" alt=""> | Bend | Folds the plate along a straight sketch line drawn right across it. |
| <img src="icons/Unfold.png" width="32" alt=""> | Unfold / Refold | Shows the part flat, the way it is cut. |
| <img src="icons/FileDxf.png" width="32" alt=""> | Flat DXF | Saves the flat pattern for a laser cutter. |

![The SHEET METAL tab](images/ribbon-sheet-metal.png)

## A bracket

1. On the **SHEET METAL** tab, draw a rectangle in a sketch and finish it.
2. **Sheet**, and click the rectangle. Set the thickness.
3. **Flange**, and click an edge. The edges you can use light up. Set length and angle.
4. Click the outer edge of that flange with a new flange to get a lip.

![Setting up a flange](images/flange.png)

## The numbers

| Setting | What |
| --- | --- |
| Thickness | Of the sheet |
| Bend radius | On the inside of the bend |
| K-factor | Where in the thickness the metal neither stretches nor is squeezed. 0.44 suits most steel and aluminium. |
| Length | The flat part of a flange, after the bend |

They are set on the sheet and count for every bend in it.

The flat length of a bend is `angle in radians x (radius + K x thickness)`. If you know the K-factor of the shop that bends for you, use theirs.

## The DXF

| Layer | What |
| --- | --- |
| `CUT` | The outline and the holes |
| `BEND` | The bend lines, with notes such as `UP 90 R1.5` |

Two examples are under **Examples** on the tab.
