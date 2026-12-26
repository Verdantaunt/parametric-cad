# Changing solids

![The list under MODIFY](images/modify-list.png)

|  | Tool | Key | How |
| --- | --- | --- | --- |
| <img src="icons/Fillet.png" width="32" alt=""> | Fillet | `F` | Rounds edges. Click them, or click a flat face to take all the edges round it. |
| <img src="icons/Chamfer.png" width="32" alt=""> | Chamfer | ribbon | The same, but cuts the edge off straight. |
| <img src="icons/Shell.png" width="32" alt=""> | Shell | ribbon | Hollows the part. Click the faces that should be open. |
| <img src="icons/PressPull.png" width="32" alt=""> | Press pull | `Q` | Pushes faces in or pulls them out, flat and curved ones. The quickest way to make a part longer or a hole wider. |
| <img src="icons/DeleteFace.png" width="32" alt=""> | Delete face | list | Takes a hole, a post or a rounding away and closes the part. |
| <img src="icons/Draft.png" width="32" alt=""> | Draft | list | Leans faces over by an angle. |
| <img src="icons/Thicken.png" width="32" alt=""> | Thicken | list | Puts a plate of even thickness on faces. |
| <img src="icons/Move.png" width="32" alt=""> | Move/Copy | `M` | Moves and turns bodies. See below. |
| <img src="icons/Combine.png" width="32" alt=""> | Combine | ribbon | Joins, cuts or intersects one body with another, or wraps a tight skin round both (*Hull*). |
| <img src="icons/Split.png" width="32" alt=""> | Split body | list | Cuts a body in two. Good for things that are too big for the printer. |
| <img src="icons/Scale.png" width="32" alt=""> | Scale body | list | Bigger or smaller in %. Holes and threads scale too. |
| <img src="icons/LayFlat.png" width="32" alt=""> | Lay flat on face | list | Click a face and it goes down on the print bed. |
| <img src="icons/Params.png" width="32" alt=""> | Parameters | ribbon | Named numbers. See [Parameters and variants](Parameters-and-variants.md). |

## Fillets

![Picking edges for a fillet](images/fillet.png)

Press `F` and click edges, or click a flat face to take every edge round it. It works the other way round too: click the edges or the face first, and then press `F`. Click an edge once more to take it out.

To round only the ends of one extrude, double-click it in the timeline and use **End edges** and **Start edges** under *More*.

Drag the arrow or type the radius. If a fillet won't work, try a smaller radius. It can't be bigger than the material beside the edge has room for. The panel says about how much that is when you go over.

Put fillets late in the timeline. They are the steps that break most easily when you change what is underneath.

## Working on faces

Press pull, Delete face, Draft and Thicken work the same way. Pick the faces first and then the tool, or the tool first. Click faces, click one again to take it out, and type the number. A hole, a post or a rounding counts as one face. All the faces have to be on one body.

With **Tangent chain** on, one click takes all the faces that flow into each other, like the walls and the round corners of a box. Fillet and Chamfer have it too, for edges.

You can also right-click a face of the part and choose **Sketch on this face**, **Hole here**, **Press pull this face**, **Delete this face** or **Thicken this face**.

### Press pull

![Making a hole wider with press pull](images/press-pull.png)

More than 0 adds material and less than 0 takes it away. So on a hole, -2 makes it 4 mm wider. The window shows the diameter before and after.

### Delete face

![Three holes taken away in one go](images/delete-face.png)

The faces around are carried on until they meet, so a rounded edge gets sharp again and a hole is filled. For a post or a pocket, click the walls and the end. If it says that the faces around don't meet, click the ones beside as well.

This also works on parts from an STL or STEP file, where there is no hole step to delete.

### Draft

![A post that gets wider towards its top](images/draft.png)

Click the flat face where the part should keep its size first (green), then the faces that should lean. More than 0 makes the part narrower away from the green face, less than 0 wider.

### Thicken

The plate is a new body to begin with. Choose **Join** or **Cut** under **Operation** to put it on the part or take it away. Less than 0 goes into the part.

## Move/Copy

![The move tool](images/move.png)

Arrows shift, squares slide in a plane and rings turn. X is red, Y is green, and Z is blue and points up. Click more bodies to take them along.

- **Point to point** takes a corner to another corner.
- **Create copy** leaves the original where it is.
- **Drop onto the ground** puts the lowest point at height 0, ready for printing.

A part in an assembly can also be [dragged straight in the view](Bodies-and-components.md).

## Edges and faces that disappear

Picked faces and edges are found again when you change an earlier step. When one is really gone, the step turns yellow or red in the timeline and says why. Yellow means that it is still built, with what it had left. Right-click it and choose **Pick its edges again** or **Pick its face again**. The rest of the part is still built.
