# Bodies and components

![The ASSEMBLE tab](images/ribbon-assemble.png)

A **body** is one lump of material. A design can have many. Set *Operation* to **New body** in an extrude, revolve, loft, sweep or ready-made shape to start one.

`Ctrl+C` and `Ctrl+V` copy the bodies you have selected. The copy lands beside them, with arrows to put it where you want. `F2` gives a body another name.

Tools that change one body, such as *Split* and *Scale*, take the one you have selected. *Combine* takes the two you have selected.

Later steps say which body they change. A cut can go through **All bodies**.

A **component** is one or more bodies that belong together and move as one.

## Putting your models together

|  | Tool | What it does |
| --- | --- | --- |
| <img src="icons/Insert.png" width="32" alt=""> | Insert | Puts one of your saved models into this design. You can also drag it in from the data panel (`Ctrl+P`). |
| <img src="icons/MakeComponent.png" width="32" alt=""> | Make component | Makes the selected bodies one component. |
| <img src="icons/Lock.png" width="32" alt=""> | Lock | Holds a component in place. In a joint, the other part comes to it. |

An inserted model is **linked**. Change and save the original, and it is updated here too. If the file is gone, the last copy stays. *Unlink* breaks the link and keeps what you have.

- **Edit in place:** right-click an inserted model. It opens where it stands, with the rest of the assembly faint around it. **Save and return** updates the assembly.
- **Work on this one only**, for a component made here: the rest is faded, and new bodies go into it.
- **Insert another, joined the same way:** the next screw goes in the next hole with one click.
- A component can lie in another component. Select them and press *Make component*.

![A design with the data panel open](images/data-panel.png)

## Dragging parts

| Do this | To |
| --- | --- |
| Drag a part | Move it along the ground |
| Hold `Shift` | Move it up and down |
| Hold `Alt` | No snapping |

Sides snap level with the parts beside it. Everything [joined](Joints.md) to it comes along, and a part on a joint only moves the way the joint lets it.

## Collision warning

Parts turn red when they run into each other while you drag. Choose **Ignore** when they are supposed to overlap, like a screw in its thread. The button on the ASSEMBLE tab switches it off.

## Exploded view

Pushes the bodies apart so that you see how they fit, straight off the face they are joined to. Dashed lines show where they belong. **Play** moves them out and in, and it can be saved as a GIF. Nothing in the design moves.

![The gearbox in exploded view](images/exploded.png)

## Useful to know

- Rename bodies and components in the browser. The names go into 3MF and STEP files and into the parts list on a drawing.
- `A` sets a colour, per body.
- `Del` deletes the selected bodies. It becomes a *Remove* step in the timeline: delete that step to get them back.
- Right-click a body and choose **Show only** to work in peace.
