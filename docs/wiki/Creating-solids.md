# Creating solids

## From a sketch

|  | Tool | Key | How |
| --- | --- | --- | --- |
| <img src="icons/Extrude.png" width="32" alt=""> | Extrude | `E` | Pulls a closed shape straight up. Or down with a minus. |
| <img src="icons/Revolve.png" width="32" alt=""> | Revolve | `Shift+V` | Spins a shape round an axis: wheels, knobs, bottles. |
| <img src="icons/Loft.png" width="32" alt=""> | Loft | ribbon | A smooth skin between shapes on different planes, such as from square to round. It can go through as many shapes as you like, follow [rails](#a-loft-that-follows-rails), and end in a point. |
| <img src="icons/Sweep.png" width="32" alt=""> | Sweep | ribbon | Pushes a shape along a path. Click the shape, then the path in another sketch. |
| <img src="icons/Pipe.png" width="32" alt=""> | Pipe | list | A round pipe along a path, without drawing the circle. Wall 0 makes a solid rod. |
| <img src="icons/Rib.png" width="32" alt=""> | Rib | list | Fills in between an open line and the part, to stiffen a corner. |
| <img src="icons/Web.png" width="32" alt=""> | Web | list | Thin walls under lines, down to the part. See [below](#web). |
| <img src="icons/Emboss.png" width="32" alt=""> | Emboss | list | Puts a text or a shape on a face, round ones too. See [below](#emboss). |
| <img src="icons/Coil.png" width="32" alt=""> | Coil / spring | list | Winds round a sketch circle. |

## Join, Cut or New body

Most of these have an **Operation**:

- **Join** adds to a body.
- **Cut** takes away. This is how you engrave text and make odd-shaped pockets.
- With several bodies, **Join** and **Cut** work on the one you drew on. A hidden body is never chosen for you.
- **New body** starts a separate part. See [Bodies and components](Bodies-and-components.md).

The program picks one for you while you work: what stands free becomes a **New body**, what touches the part **joins** it, and what goes into the part **cuts**. So a circle on top of a box with `-8` as the distance is a pocket straight away. Choose another one, and it stays the way you said.

You can also press `E` and click a **flat face** of the part instead of a sketch. That pulls the face out, the same as *Press pull*.

If a cut seems to do nothing, press **Flip direction**.

## What an extrude can do

| Setting | Does |
| --- | --- |
| Extent | How far: a distance, to a face you click, or through the whole part |
| Direction | One side, two sides with a distance each, or **Symmetric**: the same both ways. The distance is for each way, so 20 makes it 40 thick. |
| Start offset | Starts this far from the sketch |
| Taper | Leans the sides, in degrees |
| Twist | Turns the shape on its way up |
| End size | Makes the far end bigger or smaller, in % |
| Wrap round radius | Bends it round a cylinder. Good for text on a cup. |
| Grip pattern | Presses diamonds or ribs into a round part |
| End edges, start edges | Round or bevel the ends |
| Shell | Hollow, with the wall you choose |

Twist, end size, wrap, grip, edges and shell are folded away under **More**.

You can extrude an **open line** too. It becomes a thin wall.

### Up to a face, or through everything

![A post that goes as high as the ring beside it](images/extrude-to-face.png)

Set **Extent** to **To a face** and click where it should end. When that face moves later, the extrude follows. The face can lean, and when you join it can be curved too. A cut can only go to a flat face.

**Through all** goes through the whole part, however thick it gets. If a cut doesn't meet the part, the dialog says so.

### More than one area

The sketch shows through the part while you pick. An area that is very thin on the screen, like the ring of a tube, can be clicked a little beside it too.

Click more closed areas of the same sketch while the window is open, and they are made in one go. Click one again to take it out. Areas that touch become one piece. This is how you make a lid: draw the outside and the inside of the box, extrude both areas up as a **New body**, then extrude only the inner one a little down.

Revolve can do the same.

## Emboss

![Text wrapped round a knob](images/emboss.png)

Draw a text or closed shapes on a plane beside the part, start Emboss, click the drawing and then the face. **Kind** makes it raised or sunk.

On a round face the drawing is wrapped like a label, so a text of 30 mm is 30 mm round the part. Turn **Wrap round curves** off to push it straight on instead.

## Web

![Walls in a tray from three short lines](images/web.png)

Draw open lines on a plane as high up as the walls should reach, start Web and click them. The walls go down to the part and carry on sideways until they meet a wall, so the lines can be short.

If there is nothing under a part of a line, it says so. Then move the line, or use **Flip direction**.

## Holes, points and rings in a loft

- **Holes** in the shapes go right through, when every shape has the same number of them.
- A **point** in a sketch can be the first or the last shape: *Pointed* or *Rounded*.
- **Square to it** makes the skin leave a shape straight out, and *How strongly* says how far it keeps that way.
- **Centre line** under *Follow* takes the loft along a line through the middle, such as a bent pipe that gets narrower.
- **Closed** goes back to the first shape. It needs at least three.

## A loft that follows rails

![A loft with two rails](images/loft-rails.png)

Press **Add a rail to follow** in the loft window and click a line or an arc. A rail has to touch both shapes. One rail pulls the loft to one side, two on opposite sides shape it like a vase.

## Ready-made shapes

|  | Shape | What |
| --- | --- | --- |
| <img src="icons/Box.png" width="32" alt=""> | Box | Middle or corner, with taper, rounded edges and shell under *More* |
| <img src="icons/Cylinder.png" width="32" alt=""> | Cylinder | Diameter and height |
| <img src="icons/Tube.png" width="32" alt=""> | Tube | Diameter, wall and height |
| <img src="icons/Sphere.png" width="32" alt=""> | Sphere | Diameter |
| <img src="icons/Torus.png" width="32" alt=""> | Torus | A ring |
| <img src="icons/Thread.png" width="32" alt=""> | Bolt (M5) | A bolt with a real thread |
| <img src="icons/Nut.png" width="32" alt=""> | Nut (M5) | The nut that fits it |
| <img src="icons/LidBox.png" width="32" alt=""> | Box with lid | Sized by [parameters](Tutorial-box-that-changes-size.md) |
| <img src="icons/PrintedHinge.png" width="32" alt=""> | Hinge | Prints as one piece and turns straight off the printer |
| <img src="icons/Hook.png" width="32" alt=""> | Snap-fit hook | A springy hook that clicks into a slot |

The box, cylinder, tube, sphere and torus stand on the ground, on a face or on a construction plane. Click the face first and then the shape, or use **Placed on** in its window. Drag the arrows or type.

The others start on the ground. Use [Move/Copy](Changing-solids.md#movecopy) to put them in place.

![The box tool](images/box-tool.png)

**Fill inside** makes a body of the room in a jar or a box. Click the flat rim where a lid would lie. The window says how many ml fit in it. Type a number below 0 to fill it to under the rim. A hollow that is closed all round needs no lid.

**Bounding solid** in the same list makes a box or a cylinder that just fits round a body. Type how much room it should have. It is a new body and follows when the part changes.

## Copies

|  | Tool | Key | How |
| --- | --- | --- | --- |
| <img src="icons/Pattern.png" width="32" alt=""> | Pattern | `Shift+A` | In a line, in rows, in a circle or along a curve. |
| <img src="icons/Mirror.png" width="32" alt=""> | Mirror | `Shift+I` | Across an origin plane, a construction plane, the middle of the body, or a flat face you click. |

Choose at the top of the window what to copy: the whole part, or one step of it. A step that is selected in the timeline is filled in for you. Cuts can be copied too: a ring of holes is one hole and a circular pattern. In a circle, click **Round edge** and then the edge it should go around. In a line, click **Edge** and then a straight edge to follow.
