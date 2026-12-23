# Construction planes, axes and points

Help to build on when there is no face where you need one. They are in the **CONSTRUCT** group on the SOLID tab, and follow the part when it changes.

![The list under CONSTRUCT](images/construct-list.png)

## Planes

|  | Tool | Where |
| --- | --- | --- |
| <img src="icons/ConOffset.png" width="32" alt=""> | Offset plane | At a distance from a face or another plane |
| <img src="icons/ConAngle.png" width="32" alt=""> | Plane at angle | Through an edge, leaning as much as you say |
| <img src="icons/ConTangent.png" width="32" alt=""> | Tangent plane | Touching a round face |
| <img src="icons/ConMid.png" width="32" alt=""> | Midplane | Halfway between two faces |
| <img src="icons/ConThree.png" width="32" alt=""> | Plane through three points | Through three corners |

![Picking what an offset plane should start from](images/offset-plane.png)

## Axes

|  | Tool | Where |
| --- | --- | --- |
| <img src="icons/ConCylinder.png" width="32" alt=""> | Axis through cylinder | The middle of a hole or a post |
| <img src="icons/ConTwoPoints.png" width="32" alt=""> | Axis through two points | From one corner to another |
| <img src="icons/ConEdge.png" width="32" alt=""> | Axis through edge | Along an edge |

## Points

|  | Tool | Where |
| --- | --- | --- |
| <img src="icons/ConVertex.png" width="32" alt=""> | Point at vertex | On a corner |
| <img src="icons/ConCentre.png" width="32" alt=""> | Point at centre of circle | In the middle of a round edge |

## Using them

- **Sketch on a plane:** select it and press `K`.
- **Mirror** across it, or **split** a body along it.
- Turn a **revolve** or a **pattern** round an axis.

They are steps in the timeline, so double-click to change the distance. The *Construction* folder in the browser has an eye for each one.

**Example: a loft from square to round.** Draw a square on the ground. Make an offset plane 40 mm up. Draw a circle on that plane. Choose Loft and click both shapes.
