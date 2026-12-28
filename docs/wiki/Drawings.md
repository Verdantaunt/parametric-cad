# Drawings

A drawing on paper with sizes, the way a workshop wants it. Pick **Drawing** in the workspace menu at the top left, or on the MAKE tab.

![The gearbox as a drawing](images/drawing.png)

You get front, top and side views and an isometric one, with the overall sizes and a note on every kind of hole filled in. Add views, dimensions, signs and tables from the ribbon. The drawing is saved in the design and follows the part when it changes.

![The DRAWING tab](images/ribbon-drawing.png)

The rest of a group is in the list under it. Everything on the sheet can be clicked: its settings open in a card on the right. Drag to move it, right-click for more, `Del` to take it away. Click the title block for the sheet settings.

## Views

|  | Tool | Key | What it does |
| --- | --- | --- | --- |
| <img src="icons/BaseView.png" width="32" alt=""> | Base view | `V` | Hangs a new view on the mouse. Pick what it looks at in the card (front, top, a corner ...), then click where it goes. |
| <img src="icons/ProjectedView.png" width="32" alt=""> | Projected view | `J` | Click a view, then move to a side of it. Beside, above and below you get the next side of the part, in a corner a view at an angle. Click for as many as you like, `Enter` when done. |
| <img src="icons/Section.png" width="32" alt=""> | Section view | `C` | Click two points in a flat view, then where the section goes. |
| <img src="icons/DetailView.png" width="32" alt=""> | Detail view | `M` | A small area, drawn bigger |
| <img src="icons/BreakView.png" width="32" alt=""> | Break view | `K` | Makes a long view shorter by leaving out a stretch of it |
| <img src="icons/TurnView.png" width="32" alt=""> | Rotate | `R` | Turns a view you added by a quarter |
| <img src="icons/Explode.png" width="32" alt=""> | Pull the bodies apart | list | In the isometric view |

**Style** in the card of a view: visible lines, visible and hidden lines, shaded, or shaded with hidden lines. Shaded views use the colours of the bodies.

### Broken views

![A long bar, broken in the middle](images/drawing-break.png)

A long, thin part gets tiny on the paper. Press `K`, click where the dull part begins and where it ends, and that stretch is left out. The rest gets room to be bigger. Dimensions across the break still show the real size.

Move sideways between the clicks to make the view shorter, up or down to make it lower. Views in line with it are broken in the same place, so they still match. That can be switched off in the card of the break, where the gap and the break lines (zigzag or wavy) are too. Drag a break line to leave out more or less. A view can have several breaks. Isometric views can't be broken.

## Dimensions

![The list of dimensions](images/drawing-menu.png)

|  | Tool | Key | What it does |
| --- | --- | --- | --- |
| <img src="icons/Dimension.png" width="32" alt=""> | Dimension | `D` | Finds out what you mean: two corners give a length, a circle its diameter, a round corner its radius, two edges their angle. |
| <img src="icons/DimOrdinate.png" width="32" alt=""> | Ordinate | `O` | Click a zero point, then the points to measure from it. The numbers line up. |
| <img src="icons/HoleNote.png" width="32" alt=""> | Hole note | `N` | Click a hole, or its middle line when you see it from the side, then where the note goes. It says everything about the hole. |
| <img src="icons/DimLinear.png" width="32" alt=""> | Linear | list | Always straight across or straight up |
| <img src="icons/DimAligned.png" width="32" alt=""> | Aligned | list | Along the slope between two points |
| <img src="icons/DimAngle.png" width="32" alt=""> | Angular | list | Click two edges. The mouse decides which corner. |
| <img src="icons/DimRadius.png" width="32" alt=""> | Radius | list | Of a round corner or a circle |
| <img src="icons/DimDiameter.png" width="32" alt=""> | Diameter | list | Of a circle or a round corner |
| <img src="icons/DimBaseline.png" width="32" alt=""> | Baseline | list | Several, all measured from the first point |
| <img src="icons/DimChain.png" width="32" alt=""> | Chain | list | Several, each from where the last one ended |
| <img src="icons/DimArrange.png" width="32" alt=""> | Arrange | ribbon | Puts the dimensions in tidy rows, short ones nearest the part |
| <img src="icons/DimGap.png" width="32" alt=""> | Dimension break | list | Click a dimension or a leader: its lines get a gap where other dimensions cross them. Click it again to undo that. Also on the right-click menu. |
| <img src="icons/AutoDims.png" width="32" alt=""> | Automatic dimensions | list | The ones that come by themselves, on or off |

Dimensions, signs and balloons hold on to the part. Make the plate wider and the number follows. When what a dimension measured is gone, it turns **red** on the screen: drag or delete it.

Adding or removing a hole is fine too: what kept its place, or its distance to a side, is found again.

### Turned parts

A shaft, a bushing or a flange gets its sizes by itself on the view from the side: every diameter once, a thread by its name, and a chain of lengths with the overall length under it. The length in brackets follows from the others, so nobody has to add them up. Switch it off with *Sizes of turned parts* in the sheet settings.

### Holes and threads

![Notes on every hole](images/drawing-holes.png)

The notes on holes come by themselves: how many are alike, the diameter or the thread, and how deep. *THRU* means all the way through. The small signs are those every workshop knows: an arrow down is the depth, a square cup a counterbore, a V a countersink. Drag a note to move it. To have only the diameter, click it and choose that under *Says*.

A thread is drawn with a thin line, and round things seen from the side have a middle line. All three can be switched off in the sheet settings. Drawings made before this look as they did: switch it on there.

### Tolerances

Click a dimension, also an automatic one, and choose ±, upper and lower, limits, or a fit. **Fit** takes a class such as *H7* for a hole, *g6* for a shaft, or *H7/g6* for the two together, and the card says what that is in millimetres. *Common ones* is a short list with what they are for. A thread has classes of its own, such as 6H.

 *General tolerance* under *Title block* in the sheet settings (ISO 2768) puts a general tolerance in the title block (f fine, m medium, c coarse, v very coarse) that counts for every size without one of its own.

## Centre lines, text and signs

|  | Tool | Key | What it does |
| --- | --- | --- | --- |
| <img src="icons/CentreLine.png" width="32" alt=""> | Centre line | ribbon | Click two edges for a line midway between them, or two points |
| <img src="icons/CentreMark.png" width="32" alt=""> | Centre mark | ribbon | A cross in one circle. *Centre marks on every circle* is in the list. |
| <img src="icons/MarkPattern.png" width="32" alt=""> | Centre mark pattern | list | Click a hole in a ring of holes: a circle goes through them all. |
| <img src="icons/EdgeExtend.png" width="32" alt=""> | Edge extension | list | Click two edges that would meet, and measure from the corner the rounding took away. |
| <img src="icons/Text.png" width="32" alt=""> | Text | ribbon | Text anywhere on the sheet |
| <img src="icons/Leader.png" width="32" alt=""> | Leader | `T` | Text with an arrow. A `\|` in the text starts a new line. |
| <img src="icons/SurfaceTexture.png" width="32" alt=""> | Surface texture | ribbon | How smooth a face must be, such as Ra 3.2 |
| <img src="icons/FeatureFrame.png" width="32" alt=""> | Feature control frame | ribbon | Geometric tolerances: 14 kinds, with zone, condition and datums, and a second line if you need it |
| <img src="icons/DatumSign.png" width="32" alt=""> | Datum | ribbon | The letter the frames refer to |
| <img src="icons/Weld.png" width="32" alt=""> | Weld | list | Click the joint, then where the sign goes. The card has the kind, the size, the length, the side, and whether it goes all round. A length of `3×50 (100)` is three pieces of 50 mm with 100 mm between them. |

The card of a text has *Ready-made* notes, such as *Break sharp edges*.

## Lines and pictures of your own

|  | Tool | Key | What it does |
| --- | --- | --- | --- |
| <img src="icons/Line.png" width="32" alt=""> | Line | `L` | Click point after point. `Enter` when done, or click the first point to close it. |
| <img src="icons/Rect.png" width="32" alt=""> | Rectangle | list | Two corners |
| <img src="icons/Circle.png" width="32" alt=""> | Circle | list | The middle, then the edge |
| <img src="icons/Arc.png" width="32" alt=""> | Arc | list | Where it starts, where it ends, then a point it goes through |
| <img src="icons/Picture.png" width="32" alt=""> | Picture | ribbon | A logo or a photo: PNG, JPG or BMP. You can also drop the file on the sheet. |

Start on a view, and what you draw belongs to it: it is measured at the size of the part, follows the part, and can have dimensions. Start beside the views, and it lies loose on the sheet. Lines snap to corners and go straight across or up when they nearly do. Hold `Alt` to turn that off. `Ctrl+Z` takes back one point at a time.

The card sets the kind of line: thick, thin, dashed or centre line. Drag the shape to move it, or one of its squares to change it. Pictures lie under everything else, and a corner makes them bigger or smaller.

## Tables

|  | Tool | Key | What it does |
| --- | --- | --- | --- |
| <img src="icons/PartsList.png" width="32" alt=""> | Parts list | `P` | The bodies, with a numbered balloon on each |
| <img src="icons/HoleTable.png" width="32" alt=""> | Hole table | `H` | Every hole in the picked view gets a name, a place and what it is. Measured from the lower left corner of the view. The card can turn it into one line for each kind. A long table goes on beside itself. |
| <img src="icons/BendTable.png" width="32" alt=""> | Bend table | list | The bends of a flat pattern, numbered: which way, how far and how round. It is there when the part is made of sheet metal. |
| <img src="icons/Revisions.png" width="32" alt=""> | Revision history | list | What changed, when and by whom |
| <img src="icons/Balloon.png" width="32" alt=""> | Balloon | `B` | Puts a number where you want it |
| <img src="icons/AutoBalloons.png" width="32" alt=""> | Balloons on every part | list | On or off |
| <img src="icons/AlignBalloons.png" width="32" alt=""> | Align balloons | list | Puts them in straight rows |

Drag the hole table where you want it.

## Sheets

![A second sheet with projected views, a hole table and signs](images/drawing-sheet.png)

The sheets are along the bottom. **+** makes a new, blank one: press `V` to put a view on it. Right-click a sheet to delete it. They all become pages of the same PDF.

**Sheet settings** is at the top of the browser, on the ribbon, and opens when you click the title block:

| Setting | Choices |
| --- | --- |
| Paper | A4, A3, A2, A1 or A0, or the American ANSI A, B, C or D, landscape or portrait |
| Scale | Automatic, or from 10:1 to 1:100. A view can have its own. |
| Projection | 1st angle (ISO, used in Europe) or 3rd angle (US) |
| Units | mm, inches, or both: `25 [.984]`. Only what is written changes. The part and the paper stay the same. |
| Decimals | How many the dimensions get. Automatic writes mm as they are, and inches with three. |
| Hidden lines | Dashed, for edges behind the part |
| Sizes of turned parts | The diameters and lengths of shafts and flanges come by themselves |
| Views fill the sheet | The views are as big as the paper allows, round the title block and the tables |
| Full hole notes | The automatic notes say depth, thread and counterbore, not only the diameter |
| Centre lines | Through holes and round parts seen from the side |
| Threads | Thin lines, or every turn |
| Zones on the edge | The numbers and letters round the frame |

1st and 3rd angle decide where the views stand. Get it wrong and somebody makes your part mirrored, so ask if you are sending the drawing to others.

### Title block and templates

![The big title block](images/drawing-title.png)

**Title block** is the second page of the sheet settings. *Big* has room for the company and its logo, the weight, the surface finish, who checked and approved it, and up to eight boxes of your own. The weight is worked out when the material is one the program knows, such as steel, aluminium 6082 or PETG. Type over it if you know better.

Fill it in once, write a name under *Save as*, and save it as a **template**. *Use a template* puts that look on the open sheet, and *New drawings* makes every new drawing begin with it. A template keeps the paper, units, title block and logo. The title, the material and what is on the sheet stay out of it.

## Export

|  | Tool | Key | What it does |
| --- | --- | --- | --- |
| <img src="icons/FilePdf.png" width="32" alt=""> | Export PDF | ribbon | Every sheet, at the right size. Choose *Actual size* in the print window, not *Fit to page*. |
| <img src="icons/FileDxf.png" width="32" alt=""> | Export DXF | ribbon | The sheet you see, in mm, with layers for visible, hidden and centre lines, dimensions and text. Shaded views are drawn with lines only, and pictures as an empty frame. AutoCAD and most other programs that open DWG open this too. |
| <img src="icons/FileCsv.png" width="32" alt=""> | Export CSV | list | The tables on the sheet, for a spreadsheet |

`F` shows the whole sheet, `S` goes back to Select.
