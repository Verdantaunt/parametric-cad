# Tutorial: a lid that swings

Two bodies and a hinge between them, so the lid opens when you drag a slider. You will use [bodies](Bodies-and-components.md), [joints](Joints.md) and the [motion study](Motion-study.md).

![The lid, open](images/hinge-open.png)

## 1. The bottom

1. New model (`Ctrl+N`). Press `S`, type `box`, press `Enter`.
2. Type `60`, `Tab`, `40`, `Tab`, `20`, and press `Enter`.
3. Press `Esc` to let go of it, and `F6` to fit it in the view.

## 2. The lid

1. Press `S`, type `thicken`, press `Enter`. Thicken puts a plate on a face.
2. Click the top of the box, type `3` and press `Enter`, then `Esc`.

The plate has exactly the size of the box and follows it if you change it. It is a **New body** of its own: the browser on the left lists *Body1* and *Body2*.

## 3. The hinge

1. Click <img src="icons/Hinge.png" width="28" alt=""> **Hinge** in JOINTS.
2. Set **Placing** to **As built**. The lid lies where it should already, so the joint only has to say how it moves.
3. Click the narrow right side of the **lid**. The part that moves comes first.
4. Click the right side of the **bottom**, just below.
5. Click the top edge of that side. It turns green. This is the line the lid swings about.

   ![The hinge line is marked](images/hinge-edge.png)

6. Press `Enter`, then `Esc`.

## 4. Open it

1. Go to the **SIMULATE** tab and click <img src="icons/Motion.png" width="28" alt=""> **Motion study**.
2. Drag the slider. The lid opens.
3. **Play** swings it back and forth. **Gravity** lets go of it, so it falls shut.

The joint goes from 0° to 110°. Double-click it in the browser to change that.

## If it went wrong

- **The lid flew out to the side.** *Placing* is on *Snap faces*. Set it to *As built*.
- **There is only one body.** The lid was joined to the bottom. Double-click *Thicken1* in the timeline and set *Operation* to *New body*.
- **OK is grey.** Point at it, and it says what is missing.
