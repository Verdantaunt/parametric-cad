# Changing solids

![The list under MODIFY](images/modify-list.png)

|  | Tool | Key | How |
| --- | --- | --- | --- |
| <img src="icons/Fillet.png" width="32" alt=""> | Fillet | `F` | Rounds edges. Click them, or click a flat face to take all the edges round it. |
| <img src="icons/Chamfer.png" width="32" alt=""> | Chamfer | ribbon | The same, but cuts the edge off straight. |
| <img src="icons/Shell.png" width="32" alt=""> | Shell | ribbon | Hollows the part. Click the faces that should be open. |
| <img src="icons/PressPull.png" width="32" alt=""> | Press pull | `Q` | Pushes a face in or pulls it out. The quickest way to make something a bit longer. |
| <img src="icons/Move.png" width="32" alt=""> | Move/Copy | `M` | Moves and turns bodies. See below. |
| <img src="icons/Combine.png" width="32" alt=""> | Combine | ribbon | Joins, cuts or intersects one body with another, or wraps a tight skin round both (*Hull*). |
| <img src="icons/Split.png" width="32" alt=""> | Split body | list | Cuts a body in two. Good for things that are too big for the printer. |
| <img src="icons/Scale.png" width="32" alt=""> | Scale body | list | Bigger or smaller in %. Holes and threads scale too. |
| <img src="icons/LayFlat.png" width="32" alt=""> | Lay flat on face | list | Click a face and it goes down on the print bed. |
| <img src="icons/Params.png" width="32" alt=""> | Parameters | ribbon | Named numbers. See [Parameters and variants](Parameters-and-variants.md). |

## Fillets

![Picking edges for a fillet](images/fillet.png)

- **An extrude is selected:** `F` rounds the ends of that extrude.
- **Nothing is selected:** `F` lets you click any edge. Press `Esc` first if you want this.

Drag the arrow or type the radius. If a fillet won't work, try a smaller radius. It can't be bigger than the material beside the edge has room for. The panel says about how much that is when you go over.

Put fillets late in the timeline. They are the steps that break most easily when you change what is underneath.

## Move/Copy

![The move tool](images/move.png)

Arrows shift, squares slide in a plane and rings turn. Click more bodies to take them along.

- **Point to point** takes a corner to another corner.
- **Create copy** leaves the original where it is.
- **Drop onto the ground** puts the lowest point at height 0, ready for printing.

A part in an assembly can also be [dragged straight in the view](Bodies-and-components.md).

## Edges and faces that disappear

Picked faces and edges are found again when you change an earlier step. When one is really gone, the step gets a red warning sign in the timeline and says why. Right-click it and choose **Pick its edges again** or **Pick its face again**. The rest of the part is still built.
