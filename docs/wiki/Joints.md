# Joints

A joint puts one part on another, and says how it can move.

|  | Joint | Key | For |
| --- | --- | --- | --- |
| <img src="icons/Joint.png" width="32" alt=""> | Joint | `J` | Fixed. The parts sit together. |
| <img src="icons/Hinge.png" width="32" alt=""> | Hinge | ribbon | Swings about an edge: lids and doors. |
| <img src="icons/TurnJoint.png" width="32" alt=""> | Turn | ribbon | Turns on the face it sits on: knobs and wheels. |
| <img src="icons/SliderJoint.png" width="32" alt=""> | Slider | ribbon | Slides straight out from the face: drawers. |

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
| Motion | Fixed, turn, slide or hinge. You can change your mind later. |
| From, To | How far it can move |
| Driven by, Ratio | Follows another joint. See below. |

**Pick the faces again** starts over.

## Joints that drive each other

Set **Driven by** to another joint and give a ratio. It then moves that many times as far. `-1` goes the other way, `0.5` goes half as far.

For two gears, the ratio is minus the teeth on the one that drives, divided by the teeth on the one that follows. A gear with 12 teeth that drives one with 24 gives `-0.5`.

## Ready-made

*Hinge part* on the ASSEMBLE tab prints in one piece and comes with a joint, so it moves in the [motion study](Motion-study.md) too.

New to this? Try [A lid that swings](Tutorial-lid-that-swings.md).
