# Dimensions and rules

You can draw roughly first and make it exact afterwards. A **dimension** gives a size. A **rule** says how things belong together, such as *these two lines are parallel*.

![A plate held by dimensions and rules](images/sketch-rules.png)

## Colours

| Colour | Means |
| --- | --- |
| Blue | Can still move |
| White (dark in the light theme) | Decided. It can't move by accident. |

The panel says how many things can still change. You don't have to get to zero, but a sketch that is fully decided behaves better when you change it later.

## Dimensions

Press `D`, click what you want to measure, move to where the number should stand, click, and type.

| Click | You get |
| --- | --- |
| A line | Its length |
| A circle | Its diameter |
| Two points | The distance. Put the number above or below for the width, beside for the height. |
| A point and a line | The distance between them |
| Two lines | The angle, or the distance when they are parallel |

- Click a number to change it, drag it to move it, right-click it for more. There you can switch between radius and diameter.
- Numbers take formulas and [parameters](Parameters-and-variants.md).
- One dimension too many doesn't break anything. It goes in brackets and only shows its size.

## Rules

|  | Rule | What it does |
| --- | --- | --- |
| <img src="icons/Coincident.png" width="32" alt=""> | Coincident | A point stays on another point, a line or a circle. |
| <img src="icons/HorizVert.png" width="32" alt=""> | Horizontal / vertical | A line lies flat or stands up, or two points are level. |
| <img src="icons/Tangent.png" width="32" alt=""> | Tangent | A line or circle flows smoothly into a circle or arc. |
| <img src="icons/Equal.png" width="32" alt=""> | Equal | Two lines get the same length, or two circles the same size. |
| <img src="icons/Parallel.png" width="32" alt=""> | Parallel | Two lines point the same way. |
| <img src="icons/Perpendicular.png" width="32" alt=""> | Perpendicular | Two lines are square to each other. |
| <img src="icons/Concentric.png" width="32" alt=""> | Concentric | Two circles share a centre. |
| <img src="icons/Midpoint.png" width="32" alt=""> | Midpoint | A point sits in the middle of a line. |
| <img src="icons/Collinear.png" width="32" alt=""> | Collinear | Two lines lie on one line. |
| <img src="icons/Symmetric.png" width="32" alt=""> | Symmetric | Two points mirror each other. |
| <img src="icons/Fix.png" width="32" alt=""> | Fix | A point is held where it is. |

Pick the rule first, then click the shapes. You can also click the origin and the red and green axes.

Many rules come by themselves. Draw a line that is nearly flat and it becomes flat and stays flat. Hold `Ctrl` while you draw to avoid it.

## Seeing and removing rules

Each rule has a small mark in the sketch. Point at one to see what it holds together. Click it and press `Del` to remove it. The panel lists them all.

## When it says no

A rule that fights with the ones you have isn't added, and a size the sketch can't have is taken back. You get a message in both cases. Remove a rule that is in the way, or change that one instead.

**Try it:** open *L plate held by sketch rules* from the [examples](Examples.md) and change `length`, `arm` or `hole`.
