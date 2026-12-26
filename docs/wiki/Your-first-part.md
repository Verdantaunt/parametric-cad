# Your first part

A plate with two screw holes and a round collar in the middle. You will use a sketch, an extrude, a sketch on a face, a fillet, and then change your mind about the thickness.

![The finished bracket](images/first-done.png)

Everything is in millimetres. If you get lost, `Ctrl+Z` takes back one step and `Esc` stops what you are doing.

## 1. Draw the plate

1. Press `K` for a new sketch. Click the blue **Top** plane, or **Top (ground)** in the panel. You now look straight down at the ground.
2. Press `S`, type `centre rect` and press `Enter`. `S` finds any tool by name.
3. Click where the red and the green line cross. Type `90`, press `Tab`, type `60`, press `Enter`. The plate has its middle exactly in the middle of the world, which helps in step 3.
4. Press `C` for circle. Click on the red line near the left side, at X -35 (the numbers are at the bottom right). Type `6`, press `Enter`.
5. Do the same at X 35.
6. Press `Enter` twice: once to put the circle tool away, once to finish the sketch. The view turns back by itself.

## 2. Make it solid

1. Press `E` for extrude.
2. Click inside the rectangle, outside the circles. The area that lights up is what you get.

   ![The plate lights up when you point at it](images/first-extrude.png)

3. Type `6` and press `Enter`.

The circles became holes on their own. A shape drawn inside another one always does.

## 3. Put a collar on it

1. Press `2` to look from above.
2. Press `K` and click the top of the plate. You are drawing on that face now.
3. Press `C`, click the middle (the mouse snaps to it), type `30`, press `Enter`. Click the middle again, type `16`, press `Enter`.

   ![Two circles on the face of the plate](images/first-ring.png)

   The circles are white and the panel says *Fully constrained*. Nothing in this sketch can move by accident.
4. Press `Enter` twice to finish, then `E`. Click **between** the two circles, type `14`, press `Enter`.
5. Press `0` to see it from the side again.

## 4. Round the edges

1. Press `F` and click the flat top of the plate. All the edges round that face are picked at once.

   ![Every edge round the face is picked](images/first-fillet.png)

2. The radius is 2 mm, which is fine. Press `Enter`.

## 5. Change your mind

This is what parametric means. The strip at the bottom is the **timeline**, with one icon for each step.

1. Double-click the second icon, **Extrude1**. The part goes back to how it was at that step.

   ![Editing the first extrude](images/first-edit.png)

2. Type `10` and press `Enter`.

The plate is thicker, the collar moved up with it and the rounded edges are still there.

## 6. Save and print

- `Ctrl+S` asks for a name and a project the first time. After that it just saves.
- `Ctrl+E` opens the export window. Click **Export 1 body...** and you have an STL file for your slicer.

## What next

- [A box that changes size](Tutorial-box-that-changes-size.md)
- [A lid that swings](Tutorial-lid-that-swings.md)
- [A shelf bracket](Tutorial-shelf-bracket.md)
- [A box with a screwed-on lid](Tutorial-box-with-screwed-lid.md)
- Open one of the [examples](Examples.md) and double-click the steps in its timeline to see how it was made.
