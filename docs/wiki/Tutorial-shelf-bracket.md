# Tutorial: a shelf bracket

An L with a rib and two countersunk screw holes, and then a look at how much it holds before you waste filament on it. You will use a sketch from the side, a [rib](Creating-solids.md), [holes](Holes-and-threads.md), a [fillet](Changing-solids.md) and the [stress study](Stress-study.md). About fifteen minutes.

![The finished bracket](images/bracket-done.png)

## 1. Draw the L from the side

1. Press `K` and click **Front** in the panel. You look at the bracket from the side.
2. Press `L` for line and click where the red and the green line cross. That point is locked to the middle, so the sketch can't slide away.
3. Point to the right and type `50`, `Enter`. The line gets that length, and the next one starts where it ended.
4. Point straight **up**, wait for the small yellow mark that says the line is upright, and type `5`, `Enter`.
5. Go on the same way: left `45`, up `55`, left `5`.
6. Click the point you started at. The shape turns blue inside, which means it is closed.
7. The panel says *Fully constrained*. Press `Enter` twice, once for the line tool and once for the sketch.

## 2. Make it solid

1. Press `E`. The sketch has only one closed area, so it is picked already.
2. Set **Direction** to **Symmetric** and the distance to `20`. That is 20 mm **each way**, so the bracket gets 40 mm wide.
3. Press `Enter`, then `Esc`.

![The L, 40 mm wide](images/bracket-extrude.png)

## 3. The rib

A rib needs only one line. The program fills in the rest, down to the part.

1. Press `K` and choose **Front** again. That plane goes through the middle of the bracket.
2. Press `L`. Click on the inside of the wall, 40 mm up, and then on top of the shelf, 40 mm out. The numbers at the bottom right say where you are. The mouse catches on the edges of the part.

   ![One line from wall to shelf](images/bracket-rib-line.png)

3. Press `Enter` until the sketch is finished.
4. Press `S`, type `rib`, press `Enter`. Type the thickness, `4`, and press `Enter`.

## 4. The screw holes

1. Press `3` to look straight at the wall.
2. Press `H`. Set **Placement** to **Several holes**, **Extent** to **Through**, **Type** to the last picture (countersink) and **Screw** to **M4**. The sizes come by themselves.
3. Click twice on the upper part of the wall, one time for each hole, on each side of the rib.
4. Click the top edge of the wall and then the left edge. Each hole now has two distances you can type.
5. For the hole you placed last, type `12`, `Tab`, `32`. Click the dot of the first hole and type `12`, `Tab`, `8`.

   ![Two holes measured from two edges](images/bracket-holes.png)

6. Press `Enter`, then `0` to see the part from the side again.

## 5. Round the corners

Press `F`, click the four short edges at the outer corners, type `5` and press `Enter`. Save with `Ctrl+S`.

## 6. Will it hold?

1. Go to the **SIMULATE** tab and click **Stress**.
2. Click the cone inside one of the screw holes. That is what is **held**.
3. Click the button with **1 face** on it, then click the cone of the other hole, then click **Done**. Now both are held. (If you skip this, the next face you click becomes a force.)
4. Click the top of the shelf. It gets a force of 100 N straight into the face, roughly the weight of 10 kg.

![Red is where it breaks first](images/bracket-stress.png)

The first answer is **0.8, breaks**. The program thinks the part is printed standing, with *Layers along Z*, and then the wall is pulled apart between two layers. Set **Print** to **Layers along Y**, which is the bracket lying on its side: **1.2**. Same bracket, same plastic, 50 % stronger, just because of how it lies on the printer.

It is still too close to the limit for something above your head. **Can take** says 60 N with a proper margin. Try this:

- Double-click the first extrude and set the distance to `30`.
- Make the wall 8 mm thick: double-click the first sketch, set the line that is `45` to `42`, and the top line from `5` to `8`.
- Choose another **Material**, for example PETG.

The number is an estimate. Aim for a safety factor of 2 or more, and hang something you don't love on it first.

## If it went wrong

- **A line is tilted.** The mouse wasn't quite straight above when you typed. `Ctrl+Z`, and wait for the yellow mark before you type.
- **The rib is grey or fails.** The line has to end on the part, or go into it, in both ends.
- **OK is grey.** Point at it, and it says what is missing.

Next: [make a workshop drawing of it](Tutorial-workshop-drawing.md).
