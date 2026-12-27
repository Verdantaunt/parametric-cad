# Parameters and variants

![The Parameters window](images/parameters-window.png)

## Parameters

A parameter is a number with a name. Click **Parameters** in MODIFY, then **Add parameter**, and call it something like `wall` with the value `2`.

Now you can type `wall` in any number box in the program. A small **fx** shows that a number comes from a formula. Change the parameter and everything that uses it follows. There is a slider for each one too.

A name has letters, digits and `_`, and starts with a letter.

A parameter can have a unit (mm, cm, m, inches, feet, degrees or none) and a comment.

## Every number has a name

You don't have to make a parameter first. Each number in the design has a name already, such as `Extrude1_distance` or `Sketch2_width`, and you can use it in any other number box: `Extrude1_distance / 2`. Change the first one, and the other follows.

- Names come up while you type. `Tab` or `Enter` takes one.
- In a sketch you can click a dimension after typing `+`, `-`, `*` or `/`, and its name goes in.
- `depth = 40` in a number box gives that number a name of your own.
- The **Parameters** window lists all of them, step by step. Change the number, the formula or the name there.
- Two numbers that need each other are refused, and the message says why.
- Delete a dimension that others use, and they keep the size they had.

## Formulas

They work in all number boxes, with or without parameters.

| You can write | Example |
| --- | --- |
| `+ - * /` and brackets | `(width - 10) / 2` |
| Powers | `r^2` |
| `sqrt` `abs` `round` `floor` `ceil` | `round(width / 7)` |
| `sin` `cos` `tan` `asin` `acos` `atan`, in degrees | `40 * sin(30)` |
| `min` `max`, with `;` between | `max(wall; 2)` |
| `pi` | `pi * d` |

A number is in mm. With another unit behind it, it is worked out for you: `2 cm`, `0.5 m`, `1.5 in`, `3/4"`.

A red box means that the text can't be used. *OK* waits until it can, and the number stays as it was.

A parameter can use other parameters: `height` = `width * 1.5`. How many copies a pattern makes can be a formula too.

## Variants

The same design in several sizes, such as S, M and L.

![Parameters with variants S, M and L](images/parameters.png)

1. Set the parameters the way the first size should be.
2. Click **Save values as new variant**.
3. Change the values and save again.

**Use** switches. **Export STL of every variant** writes them all, as `part_S.stl`, `part_M.stl` and so on. If you change a value while you are on a variant, there is a button to store it in that variant.

[A box that changes size](Tutorial-box-that-changes-size.md) goes through all of this.
