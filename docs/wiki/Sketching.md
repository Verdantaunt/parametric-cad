# Sketching

A sketch is a flat drawing. Solids are made from it.

Press `K` and click where it should lie: one of the three coloured planes, a flat face of the part, or a [construction plane](Construction-planes.md). A new sketch waits for you to pick a tool: `L`, `R` or `C`. `Enter` puts the tool away, and `Enter` once more or the green tick finishes the sketch. `Esc` only steps back.

If a coloured plane is in front of the face you want, turn the view first, or press `2` to look from above.

![The SKETCH tab](images/ribbon-sketch.png)

## Lines and curves

|  | Tool | Key | How |
| --- | --- | --- | --- |
| <img src="icons/Line.png" width="32" alt=""> | Line | `L` | Click point after point, or type the length, `Tab`, the angle, `Enter`. Click the first point to close the shape. |
| <img src="icons/MidLine.png" width="32" alt=""> | Line from the middle | list | The first click is the middle of the line. |
| <img src="icons/Arc.png" width="32" alt=""> | Arc | `A` | While drawing lines, the next piece bends on smoothly. On its own: start, end, then a point it goes through. You can also press on the last point of a line and pull. |
| <img src="icons/ArcCentre.png" width="32" alt=""> | Arc round a centre | list | Click the centre, the start and the end. |
| <img src="icons/Spline.png" width="32" alt=""> | Spline | `W` | A smooth curve through the points you click. Click the first point to close it, or `Enter` to leave it open. |

## Shapes

|  | Tool | Key | How |
| --- | --- | --- | --- |
| <img src="icons/Rect.png" width="32" alt=""> | Rectangle | `R` | Two corners, or type width, `Tab`, height. |
| <img src="icons/CenterRect.png" width="32" alt=""> | Centre rectangle | list | From the middle and out. |
| <img src="icons/Rect3.png" width="32" alt=""> | 3-point rectangle | list | One that lies at an angle. |
| <img src="icons/Circle.png" width="32" alt=""> | Circle | `C` | Centre and size, or type the diameter. |
| <img src="icons/Circle2.png" width="32" alt=""> | 2-point circle | list | Two points across from each other. |
| <img src="icons/Circle3.png" width="32" alt=""> | 3-point circle | list | Through three points. |
| <img src="icons/TanCircle.png" width="32" alt=""> | Circle that touches lines | list | Click two lines and give the size, or click three lines. |
| <img src="icons/Ellipse.png" width="32" alt=""> | Ellipse | list | Centre, then size. |
| <img src="icons/Slot.png" width="32" alt=""> | Slot | `Shift+O` | The two ends, then the width. Also tip to tip, from the middle, and curved. |
| <img src="icons/Polygon.png" width="32" alt=""> | Polygon | `Shift+P` | Centre and size. `Tab` for the number of sides. The size can be across the flats, and the panel can make it a star. |
| <img src="icons/SketchPoint.png" width="32" alt=""> | Point | list | One point, to measure and snap to. |
| <img src="icons/Gear.png" width="32" alt=""> | Gear | list | A real gear: teeth, module, bore and play. Two gears fit when they have the same module. |
| <img src="icons/Text.png" width="32" alt=""> | Text | `Shift+T` | Click where it starts, then type. Any font file works, and text can follow a curve. |

*list* means the tool is in the list you get by clicking the group's name.

**How far apart do two gears go?** `(teeth 1 + teeth 2) x module / 2`, measured between the centres. A module of 1 mm or more prints well.

## Changing a sketch

|  | Tool | Key | How |
| --- | --- | --- | --- |
| <img src="icons/Select.png" width="32" alt=""> | Select | `Esc` | Drag a point, a line or the edge of a circle. What is joined to it follows. |
| <img src="icons/SketchFillet.png" width="32" alt=""> | Fillet or chamfer | `F` | Click corners to round them or cut them off, or two lines that don't meet. The next corners get the same size. |
| <img src="icons/Offset.png" width="32" alt=""> | Offset | `O` | Click a line or a shape, move to one side, and click or type how far. You get real lines with sharp corners, and a dimension that keeps the distance. For a wall round an open line, set **Open lines** to **Wall** in the panel. |
| <img src="icons/Trim.png" width="32" alt=""> | Trim | `T` | Click a piece to cut it back to where it crosses something. Hold the button down and run over several. |
| <img src="icons/Extend.png" width="32" alt=""> | Extend | `U` | Click near the end of a line to make it reach the next shape. |
| <img src="icons/Mirror.png" width="32" alt=""> | Mirror | `Shift+I` | Select lines or shapes, then click a straight line or an axis. The copy follows the original. |
| <img src="icons/Pattern.png" width="32" alt=""> | Pattern | ribbon | Copies in a row, or in a circle round a point you click. They get the size of the original. |
| <img src="icons/Move.png" width="32" alt=""> | Move / Copy | `M` | Type distances, an angle or a scale, or click a point and then where it should go. |
| <img src="icons/Break.png" width="32" alt=""> | Break in two | list | Click a line where it should be split. |
| <img src="icons/Honeycomb.png" width="32" alt=""> | Honeycomb fill | list | Fills a closed shape with hexagons or Voronoi cells. |
| <img src="icons/Project.png" width="32" alt=""> | Project | `P` | Click a face or an edge of the part, or a line of an earlier sketch that is visible, to put it in the sketch. Click inside a shape of another sketch to get all of it. It follows what it came from. |
| <img src="icons/Intersect.png" width="32" alt=""> | Intersect | list | Click a face or an edge that goes through the sketch plane to put the line where they meet in the sketch. It stays tied to the part. |

`Ctrl+C`, `Ctrl+V` and `Ctrl+D` copy, paste and duplicate shapes.

They keep the dimensions and constraints between what you copied.

## Picking lines

- **Click** one side of a rectangle or a chain of lines, and you have that side. `Del` removes only it, and `X` makes only it a helper line. Its length shows at the bottom right.
- **Double-click** takes the whole shape.
- **`Ctrl` + click** takes several, and shows the angle or distance between them.
- Pick first and then click a constraint, such as **Equal** or **Parallel**, to put it on all of them.

## Snapping

While you draw, the mouse holds on to ends, middles, centres, quarter points, crossings, and anywhere along a line or circle. Dashed lines show when you are level with another point. A small yellow mark shows which [constraint](Dimensions-and-constraints.md) the line will get.

Hold `Ctrl` or `Alt` to draw freely.

### Drawing on the part

The mouse holds on to the edges and corners of the part too, when they lie in the sketch plane. What you draw onto them stays there: make the plate deeper, and the wall you drew along its back edge moves with it. In the list of constraints they are called *Edge 1*, *Edge 2* and so on.

- Give the other sizes a dimension (`D`). What is not held can stretch when the part changes.
- Straight edges, circles and rounded corners all work. A rounded corner also has a middle, so you can put a screw post right in it.
- **Project** on the rim of a hollow box takes the outside and the inside in one click. Right on an edge you get only that edge.
- **The sketch lies through the middle of the part?** The blue outline shows where it cuts the part. It holds on to the mouse like an edge does, and **Intersect** puts it in the sketch.
- Is the edge gone, because you took away the step that made it? The sketch gets a red sign, and what you drew stays where it was.

## Helper lines

Press `X` with a shape selected and it becomes a dashed **construction** line. It is there to measure and mirror from, and never turns into solid.

## What can be extruded?

Closed areas. They are blue. A shape inside another one becomes a hole. Add one later, inside something you have extruded already, and the part stays solid: press `E` and click it to make the hole. Separate lines count too, as long as together they close an area. Shapes that overlap or share a side are divided: two circles across each other are three areas.

An open line can be extruded as well. It becomes a **wall** along it, and along the lines it is joined to.

Not blue? Then there is a gap somewhere. Look for two ends that don't meet.

## Drawing over a picture

**Canvas**, in the list under INSERT, puts a picture on the sketch plane. Set its width in mm and draw on top. **Trace a picture** makes outlines from a picture for you, and works best on simple pictures with strong contrast.

## The sketch panel

**Show what can move** wiggles what isn't held yet, one thing at a time. **Constrain the rest** adds constraints and dimensions until nothing can move.

Switches for the grid, snapping, points, dimensions and constraints. **Slice** cuts the part open at the sketch so that you can see inside. **Plane offset** lifts the sketch off its plane, and **Plane tilt** leans it.
