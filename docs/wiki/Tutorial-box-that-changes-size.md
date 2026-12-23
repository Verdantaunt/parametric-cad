# Tutorial: a box that changes size

A box with a lid where you change one number and both parts follow. It takes five minutes and shows [parameters and variants](Parameters-and-variants.md).

## 1. Get the box

1. Start a new model (`Ctrl+N`).
2. Press `S`, type `lid` and choose **Box with lid**. It is also in the list under **CREATE**.
3. Press `Enter` to accept it.

You get two bodies, *Box* and *Lid*, side by side and ready to print.

## 2. Look at the numbers

Click <img src="icons/Params.png" width="28" alt=""> **Parameters** in MODIFY.

![The box and its parameters](images/box-parameters.png)

| Name | What it is |
| --- | --- |
| `box_w`, `box_d`, `box_h` | Width, depth and height |
| `box_wall` | How thick the walls are |
| `box_play` | The gap between the lid and the box, so that the lid goes on |

## 3. Change one

Click the number beside `box_w`, type `100` and press `Enter`. You can also drag the slider.

![The same box, 100 mm long](images/box-longer.png)

The box got longer, and so did the lid. No other step was needed, because both are drawn with `box_w` in their number boxes.

## 4. Keep several sizes

1. Click **Save values as new variant**. The sizes you have now are saved as *S*. Click the name to call it something else.
2. Change `box_w` and `box_h` to something bigger and save again.
3. Click **Use** beside a variant to switch to it.
4. **Export STL of every variant** writes one file for each size.

## 5. Use a formula

Type `box_w / 2` as the value of `box_d`. The box is now always half as deep as it is wide.

If the lid is too tight when you have printed it, make `box_play` bigger, for example `0.3`. Printers differ, so print a small one first.
