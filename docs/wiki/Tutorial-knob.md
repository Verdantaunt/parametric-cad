# Tutorial: a knob

A knob with grip and a D-shaped hole for the shaft of a potentiometer or a motor. You will use a cut, a [pattern](Changing-solids.md) round a circle, a fillet and an area made of several lines.

![The knob from above](images/knob-done.png)

## 1. The body

1. Press `K` and choose **Top (ground)**.
2. Press `C`, click where the red and the green line cross, type `40`, `Enter`.
3. Press `Enter` until the sketch is finished. Press `E`, type `15`, `Enter`, then `Esc`.

## 2. One groove

1. Press `2` to look from above, then `K`, and click the top of the knob.
2. Press `C` and click where the **red** line meets the edge of the knob. Type `6`, `Enter`.
3. Press `Enter` until the sketch is finished, then `E`.
4. Set **Extent** to **Through all**. It becomes a cut by itself. Press `Enter`.

## 3. Eleven more

1. The groove, *Extrude2*, is still picked in the timeline. If not, click it. Press `0` to see what happens.
2. Click <img src="icons/Pattern.png" width="28" alt=""> **Pattern** in CREATE. **Copies** says *Extrude2*, so only the groove is copied and not the whole knob.
3. Type `12` for **Count** and set **Type** to **Circle**.

   ![Twelve grooves round the middle](images/knob-pattern.png)

4. Press `Enter`, then `Esc`.

## 4. Soft on the fingers

Press `F`, click the flat top, type `1`. All 24 edges round it are picked at once. Press `Enter`, then `Esc`.

![A fillet on every edge of the top](images/knob-fillet.png)

## 5. The hole for the shaft

Many shafts are 6 mm with a flat side, 4.5 mm across. Measure yours.

1. Press `K` and choose **Top (ground)** in the panel. That is the **underside** of the knob, so you don't have to turn it over.
2. Press `C`, click the middle, type `6`, `Enter`.
3. Press `L` and draw a level line right across the circle, a bit above the middle. Start and end it outside. Press `Esc`.
4. Press `D`. Click one end of the line, then the middle of the circle. Click to the right to place the number, type `1.5`, `Enter`.

   ![A circle with a line across](images/knob-shaft-sketch.png)

5. Press `Esc`, then `Enter` to finish the sketch, and `E`.
6. Click inside the circle, in the **big** part below the line. The line splits the circle in two areas, and you choose what you want.
7. Type `12`, `Enter`. The hole goes up into the knob and stops 3 mm from the top.

Drag with the right mouse button to look at it from below:

![The D-shaped hole from below](images/knob-below.png)

## 6. Make it fit

Printed holes come out a bit tight. Double-click the last sketch and set the circle to `6.2` and the line to `1.6`. Print, try, change, print again. That is what the numbers are for.

More things to try:

- A small line on top that shows where the knob points: `K` on the top, a narrow rectangle, `E`, and `-0.6`.
- Double-click the pattern in the timeline and try `20` grooves, or `6`.
- Press `A` to give the knob a colour.
