# Drawings

A drawing on paper with sizes, the way a workshop wants it. Pick **Drawing** in the workspace menu at the top left, or on the MAKE tab.

![The gearbox as a drawing](images/drawing.png)

You get front, top and side views and an isometric one, with the overall sizes and hole diameters filled in. The drawing is saved in the design and follows the part when it changes.

![The DRAWING tab](images/ribbon-drawing.png)

## Tools

|  | Tool | Key | What it does |
| --- | --- | --- | --- |
| <img src="icons/Select.png" width="32" alt=""> | Select | `S` | Click anything to change it in the panel. Drag to move it. |
| <img src="icons/Dimension.png" width="32" alt=""> | Dimension | `D` | Click two corners, then where the number goes. Or click a circle. |
| <img src="icons/AutoDims.png" width="32" alt=""> | Auto dimensions | ribbon | The automatic ones, on or off |
| <img src="icons/Leader.png" width="32" alt=""> | Note | `T` | Text with an arrow. A `|` in the text starts a new line. |
| <img src="icons/Section.png" width="32" alt=""> | Section view | `C` | Click two points in a view, then where the section goes. |
| <img src="icons/DetailView.png" width="32" alt=""> | Detail view | `M` | A small area, drawn bigger |
| <img src="icons/PartsList.png" width="32" alt=""> | Parts list | `P` | A table of the bodies, with a numbered balloon on each |
| <img src="icons/Balloon.png" width="32" alt=""> | Balloon | `B` | Puts a number where you want it |
| <img src="icons/Explode.png" width="32" alt=""> | Exploded | ribbon | Pulls the bodies apart in the isometric view |
| <img src="icons/Fit.png" width="32" alt=""> | Fit | `F` | The whole sheet |

`Del` removes what is selected.

## The sheet

| Setting | Choices |
| --- | --- |
| Paper | A4, A3 or A2 |
| Scale | Automatic, or from 10:1 to 1:100 |
| Projection | 1st angle (ISO, used in Europe) or 3rd angle (US) |
| Hidden lines | Dashed, for edges behind the part |

1st and 3rd angle decide where the views stand. Get it wrong and somebody makes your part mirrored, so ask if you are sending the drawing to others.

## Tolerances

Click a dimension, also an automatic one, and choose ±, upper and lower, or limits. *ISO 2768* puts a general tolerance in the title block (f fine, m medium, c coarse, v very coarse) that counts for every size without one of its own.

## Export

**PDF** prints at the right size. Choose *Actual size* in the print window, not *Fit to page*. **DXF** is in mm, with layers for visible, hidden and centre lines, dimensions and text.
