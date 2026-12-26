# Tutorial: a box with a screwed-on lid

A case for electronics: thin walls, four posts to screw into and a lid with sunk screw heads. You will use [shell](Changing-solids.md), extrude to a face, [holes](Holes-and-threads.md) in two parts, and two [bodies](Bodies-and-components.md).

![The box and its lid, pulled apart](images/box-lid-exploded.png)

You need four M3 screws, 8 to 12 mm long.

## 1. The block

1. Press `K` and choose **Top (ground)**.
2. Press `S`, type `centre rect`, press `Enter`. Click where the red and the green line cross, type `80`, `Tab`, `60`, `Enter`.
3. Press `Esc`, then click inside the rectangle. Set **Corner radius** in the panel to `6`.
4. Press `Enter` until the sketch is finished. Press `E`, type `30`, press `Enter`, then `Esc`.

## 2. Hollow it out

1. Click the top of the block. It turns blue.
2. Click <img src="icons/Shell.png" width="28" alt=""> **Shell** in MODIFY. The face you picked is open already.
3. Type `2` for the wall and press `Enter`, then `Esc`.

## 3. Four posts

1. Press `K` and click the floor **inside** the box.
2. Press `C`. Point at the middle of one of the rounded corners until the mouse catches it, and click. Type `8`, `Enter`.
3. Do the same in the other three corners.

   ![A circle in each corner, locked to the middle of the rounding](images/box-posts.png)

   The circles are locked to the corners. If you make the box bigger later, the posts go with them.
4. Press `Enter` until the sketch is finished. Press `E` and click inside all four circles.
5. Set **Extent** to **To a face** and click the rim of the box. The posts end exactly there, also if the box gets higher.

   ![The posts go up to the rim](images/box-posts-up.png)

6. Press `Enter`, then `Esc`.

## 4. Holes for the screws

1. Press `2` to look from above, then `H`.
2. Set **Placement** to **Several holes** and **Screw** to **M3**.
3. Click the middle of each post. The hole catches on the round edge and ends up in the middle.
4. Set the box beside M3 to **Tap**. The hole becomes 2.5 mm, so the screw cuts its own thread in the plastic. If you have brass inserts, choose **Heat insert** instead.

   ![Four holes, 2.5 mm](images/box-screw-holes.png)

5. The depth is 10 mm. Press `Enter`, then `Esc`, then `0`.

## 5. The lid

The lid has the same outline as the box, so use the first sketch once more.

1. Click **Sketch1** in the browser on the left and press `E`.
2. Type `3`, press `Tab`, and type `30` in **Start offset**. The lid starts where the box ends.
3. Set **Operation** to **New body**, or it melts into the box.
4. Press `Enter`, then `Esc`. The browser lists *Body1* and *Body2*.

## 6. Holes in the lid

1. Press `H`. Set **Placement** to **Several holes**, **Type** to the last picture (countersink), **Screw** to **M3**, and leave **Free fit** as it is.
2. Click the four rounded corners of the lid. Point at the curved edge until it says **Middle**. That is right above the post.
3. Set **Extent** to **Through** and press `Enter`.

   ![The screw heads go down into the lid](images/box-lid-holes.png)

**Cuts** says *Body2*, so the holes go through the lid and leave the box alone.

## 7. Check it and print it

- Click <img src="icons/Explode.png" width="28" alt=""> **Exploded view** at the bottom to pull the two apart and look inside.
- **Interference** in INSPECT says if two parts are inside each other.
- `Ctrl+E`, and choose one file for each body. Print the lid upside down compared to how it lies here if you want the outside smooth, and the box as it stands.

## Make it yours

- Change the size: double-click the first sketch and set other numbers. The walls, the posts and the lid follow. Look at the holes in the posts afterwards: in v1.28 they can stay behind, and then you delete that step and do part 4 once more. If you change the **height**, change **Start offset** of the lid too, or give both the same [parameter](Parameters-and-variants.md).
- Make an opening for a cable: `K` on one of the sides, draw a circle or a rectangle, `E`, and point it inwards.
- In a hurry? Press `S` and type `box with lid`. That makes a box with a lid you press on, in one step.
