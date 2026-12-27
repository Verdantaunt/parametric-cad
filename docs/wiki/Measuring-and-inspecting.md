# Measuring and inspecting

![The INSPECT tab](images/ribbon-inspect.png)

|  | Tool | Where | What it does |
| --- | --- | --- | --- |
| <img src="icons/Measure.png" width="32" alt=""> | Measure | `I` | Click anything for its size, and one more thing for the distance and angle between them. |
| <img src="icons/Mass.png" width="32" alt=""> | Properties | INSPECT | Size, volume, weight, length of filament and centre of mass, for each body. |
| <img src="icons/Section.png" width="32" alt=""> | Section | INSPECT | Cuts the part open on screen across X, Y or Z. Z cuts it level. |
| <img src="icons/XRay.png" width="32" alt=""> | X-ray | INSPECT | See through the part. |
| <img src="icons/Explode.png" width="32" alt=""> | Exploded | INSPECT | Pushes the bodies apart. |
| <img src="icons/Interference.png" width="32" alt=""> | Interference | INSPECT | Finds bodies that take up the same space, and joints that run into something. |
| <img src="icons/Overhang.png" width="32" alt=""> | Overhang | INSPECT | Faces that need support when printed. |
| <img src="icons/ThinWall.png" width="32" alt=""> | Thin walls | INSPECT | Walls that are thinner than you say. |

## Measure

![The distance between two screw holes](images/measure.png)

Press `I` and click a face, an edge, a corner, a whole body, a sketch line or a construction plane.

- **One click** gives the diameter, length, area or volume.
- **Two clicks** give the shortest distance, the distance between the centres of holes, the angle, and how far it is along X, Y and Z. You see the answer before you click the second one.
- **Three corners** give the angle between them.
- Click a number in the box to copy it.
- Faces and edges that are picked before you press `I` are measured at once.

Without a tool: select something, and its length, area or volume is written at the bottom right of the view.

## Section

![A section through the gearbox](images/section.png)

The cut has an outline, and each body has its own shade. Slide it with - and +, or flip it. It is only the view: saving and exporting are not affected. **DXF** saves the outline of the cut.

## X-ray

![The gearbox in X-ray](images/x-ray.png)

## Interference

![Bodies that overlap are listed](images/interference.png)

Overlap is listed in mm³ and shown in red. It also lists bodies that are very close, since a gap that is too small prints as one lump.

## Properties

![Size, volume and weight](images/properties.png)

The weight is a guess, based on 1.2 mm walls plus infill. Your slicer knows better.
