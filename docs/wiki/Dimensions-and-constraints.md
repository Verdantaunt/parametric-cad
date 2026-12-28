# Dimensions and constraints

You can draw roughly first and make it exact afterwards. A **dimension** gives a size. A **constraint** says how things belong together, such as *these two lines are parallel*. (They were called rules before v1.27.)

![A plate held by dimensions and constraints](images/sketch-constraints.png)

## Colours

| Colour | Means |
| --- | --- |
| Blue | Can still move |
| White (dark in the light theme) | Decided. It can't move by accident. |

The panel says how many things can still change. You don't have to get to zero, but a sketch that is fully decided behaves better when you change it later.

## Dimensions

`D` works at any time in a sketch, also halfway through a line. Press it, click what you want to measure, move to where the number should stand, click, and type.

| Click | You get |
| --- | --- |
| A line | Its length |
| A circle | Its diameter |
| Two points | The distance. Put the number above or below for the width, beside for the height. |
| A point and a line | The distance between them |
| Two lines | The angle, or the distance when they are parallel |

- Click a number to change it, drag it to move it, right-click it for more. There you can switch between radius and diameter.
- The first dimension in a sketch scales the whole sketch to that size. The next ones change only what they measure. You can turn this off in Settings (**First sketch size**).
- Right-click a distance to a circle to measure to its near edge, its middle or its far edge.
- Click a line, then an axis, and put the number on the other side of the axis: it shows the diameter, for shapes that are going to be revolved.
- Select a line or a circle first and press `D`: then you only have to click where the number goes.
- Several in a row: type the number and press `D` for the next one.
- Numbers take formulas and [parameters](Parameters-and-variants.md).
- One dimension too many doesn't break anything. It goes in brackets and only shows its size.

## Constraints

They are the red icons. Rest the mouse on one in the program to read what it does and what to click.

|  | Constraint | What it does | Click |
| --- | --- | --- | --- |
| <img src="icons/Coincident.png" width="32" alt=""> | Coincident | Puts a point on another point, a line or a circle, and keeps it there. | The point, then what it should sit on |
| <img src="icons/HorizVert.png" width="32" alt=""> | Horizontal / vertical | A line lies flat or stands up, or two points are level. | The line, or the two points |
| <img src="icons/Tangent.png" width="32" alt=""> | Tangent | A line or circle just touches a circle or arc, so that one flows into the other. | The one, then the other |
| <img src="icons/Equal.png" width="32" alt=""> | Equal | Two lines get the same length, or two circles the same size. | The one, then the other |
| <img src="icons/Parallel.png" width="32" alt=""> | Parallel | Two lines point the same way. | The one, then the other |
| <img src="icons/Perpendicular.png" width="32" alt=""> | Perpendicular | Two lines are square to each other. | The one, then the other |
| <img src="icons/Concentric.png" width="32" alt=""> | Concentric | Two circles share a centre. | The one, then the other |
| <img src="icons/Midpoint.png" width="32" alt=""> | Midpoint | A point sits in the middle of a line. | The point, then the line |
| <img src="icons/Collinear.png" width="32" alt=""> | Collinear | Two lines lie on one and the same line. | The one, then the other |
| <img src="icons/Symmetric.png" width="32" alt=""> | Symmetric | Two points mirror each other. | The two points, then the line between them |
| <img src="icons/Fix.png" width="32" alt=""> | Fix | A point is held where it is. | The point |

You can also click the origin and the red and green axes.

Many constraints come by themselves. Draw a line that is nearly flat and it becomes flat and stays flat. Hold `Ctrl` while you draw to avoid it.

## Seeing and removing constraints

Each constraint has a small red mark in the sketch. Point at one to see its name and what it holds together. Click it and press `Del` to remove it. The panel lists them all.

## When it says no

A constraint that fights with the ones you have isn't added, and a size the sketch can't have is taken back. You get a message in both cases. Remove a constraint that is in the way, or change that one instead.

**Try it:** open *L plate held by sketch constraints* from the [examples](Examples.md) and change `length`, `arm` or `hole`.
