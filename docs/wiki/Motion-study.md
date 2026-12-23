# Motion study

Moves the parts of a design the way their [joints](Joints.md) let them. Nothing in the design is changed, only the view.

![The robot arm with one joint turned](images/motion-study.png)

![The SIMULATE tab](images/ribbon-simulate.png)

Open it from the **SIMULATE** tab. There is a slider for each joint that moves.

| Button | What it does |
| --- | --- |
| Play | Every joint swings from its *From* to its *To* and back |
| Gravity | Lets go. Lids fall shut, pendulums swing and settle. |
| Reset | Everything back to where it was |
| Contact | On: parts stop when they touch another body |
| - and + | Slower and faster |

Drag a slider while gravity is on to lift something up again.

You can also drag a part in the view. It only goes the way the joint lets it, and what sits on it rides along.

![A cabinet with the drawer and doors open](images/cabinet-moving.png)

## Does it collide?

**Collisions** on the same tab goes through the whole movement and says where each joint hits something, for example *hits Body1 at 74*. It also tells you how close bodies are to each other, and warns when the gap is too small to print.

## Nothing moves?

You need two bodies and a hinge, turn or slider between them. The panel says what is missing and has buttons for it. [A lid that swings](Tutorial-lid-that-swings.md) shows the whole thing.

## Look at the examples

*Robot arm*, *Gear train with crank*, *Cabinet* and *Tower crane* are under **Examples** on the SIMULATE tab.
