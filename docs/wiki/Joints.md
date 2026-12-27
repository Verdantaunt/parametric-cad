# Joints

A joint puts one part on another, and says how it can move.

|  | Joint | Key | For |
| --- | --- | --- | --- |
| <img src="icons/Joint.png" width="32" alt=""> | Joint | `J` | Fixed. The parts sit together. |
| <img src="icons/Hinge.png" width="32" alt=""> | Hinge | ribbon | Swings about an edge: lids and doors. |
| <img src="icons/TurnJoint.png" width="32" alt=""> | Turn | ribbon | Turns on the face it sits on: knobs and wheels. |
| <img src="icons/SliderJoint.png" width="32" alt=""> | Slider | ribbon | Slides straight out from the face: drawers. |
| <img src="icons/CylinderJoint.png" width="32" alt=""> | Cylinder | list | Turns and slides: a piston, or a screw with so many mm for each turn. |
| <img src="icons/PinSlot.png" width="32" alt=""> | Pin in slot | list | Slides one way and turns: a bolt in a long hole. |
| <img src="icons/PlanarJoint.png" width="32" alt=""> | Planar | list | Slides around on a face and turns. |
| <img src="icons/BallJoint.png" width="32" alt=""> | Ball | list | Turns every way: a ball head. |
| <img src="icons/AsBuiltJoint.png" width="32" alt=""> | As-built joint | `Shift+J` | For parts that are modelled where they should be. They stay there, and the joint only says how they move. |
| <img src="icons/RigidGroup.png" width="32" alt=""> | Rigid group | list | Parts that keep their places to each other, without a joint between each pair. |

## How

1. Click a face of the part that should **move**. Near a dot it holds on to that spot: the middle of a hole, a corner or the middle of an edge. Point at the edge of a hole or a round opening to get its middle.
2. Point at the face it should sit on. The part shows where it will end up. Click.
3. For a hinge, click the edge it swings about.
4. `Enter`.

![A hinge on a cabinet door](images/hinge-joint.png)

## Settings

| Setting | What it does |
| --- | --- |
| Placing | *Snap faces* moves the part into place. *As built* leaves it where it is, and the joint only says how it moves. |
| Gap | Lifts it off the face |
| Turn | Turns it on the face |
| Faces | Touching, or flipped round |
| Offset X, Y | Shifts it along the face |
| Motion | Which kind of joint it is. You can change your mind later. |
| From, To | How far it can move. A turn can also go **all the way round**. |
| Driven by, Ratio | Follows another joint. See below. |

**Pick the faces again** starts over.

## Joints that drive each other

Set **Driven by** to another joint and give a ratio. It then moves that many times as far. `-1` goes the other way, `0.5` goes half as far.

For two gears, the ratio is minus the teeth on the one that drives, divided by the teeth on the one that follows. A gear with 12 teeth that drives one with 24 gives `-0.5`.

## Joints in a ring

A crank, a rod and a piston hang together in a loop, and so do four bars. Make the joints one after the other. When both parts of the last one are held already, it **closes the loop**, and the other joints follow when you move one of them. If the sizes make that impossible, the step says so. *Crank, rod and piston* under **Examples** shows one.

## Rigid groups

Select the bodies, right-click and choose **Rigid group**. They move as one from then on. The group stands under *Joints* in the browser. Right-click it there to rename or delete it.

## Ready-made

*Hinge part* on the ASSEMBLE tab prints in one piece and comes with a joint, so it moves in the [motion study](Motion-study.md) too.

New to this? Try [A lid that swings](Tutorial-lid-that-swings.md).
