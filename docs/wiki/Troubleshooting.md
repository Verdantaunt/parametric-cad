# Troubleshooting

## Starting and updating

**Windows says it protected my PC.** Click *More info*, then *Run anyway*. The file isn't signed. See [Installing and updating](Installing-and-updating.md).

**The update can't be put in place.** The exe is probably in `C:\Program Files`. Move it to a folder you can write to.

**Everything is too small or too big.** `Ctrl +` and `Ctrl -`, or `Ctrl 0` for automatic.

## Tools

**A button is grey.** Point at it. It says why, and what to do.

**I can't find a tool.** Press `S` and type part of its name.

**OK is grey.** Point at it. Usually the size is 0 or nothing is picked.

## Sketches

**I can't extrude my shape.** Only closed areas count, and those are blue. Look for ends that don't meet, and check that the lines aren't dashed (construction).

**My lines jump to places I don't want.** Hold `Ctrl` while you draw.

**A line I typed the length of came out a bit tilted.** The mouse wasn't quite straight above or beside. Wait for the small yellow mark before you type.

**I drew a circle in the part, and it didn't become a hole.** What you add inside something that is already extruded leaves it solid. Press `E`, click the circle and pull it through the part.

**A dimension is refused.** Something else in the sketch holds that size already. Remove a constraint or a dimension that is in the way. See [Dimensions and constraints](Dimensions-and-constraints.md).

**What I drew on the part didn't follow when I changed a size.** It was drawn beside the edge, not on it. Drag it onto the edge until the yellow mark shows, or add a [constraint](Dimensions-and-constraints.md) between the two.

**`Esc` doesn't close the sketch.** It isn't meant to. Press `Enter` or the green tick.

## Solids

**The cut does nothing.** It goes the wrong way. Press *Flip direction*, or put a minus in front of the distance. Also check which body it cuts.

**A hole stayed behind when I changed the size.** Double-click the hole step and look at what it is measured from. If it isn't tied to an edge, delete it and place it again on the new size.

**A fillet fails or turns yellow.** Try a smaller radius, or take fewer edges at a time. The warning says how much room there is.

**A yellow or red step in the timeline.** Something the step was built on is gone. Yellow is still built, red is not. Point at it to read what, then right-click and pick again. See [The timeline](The-timeline.md).

**A step was stopped after 30 seconds.** Right-click it and choose *Let it run to the end*. If it is a pattern or shell of a part with threads or lots of small detail, put those details after it instead.

## Assemblies

**The part flew off when I made a joint.** *Placing* is on *Snap faces*. Choose *As built* if it is in the right place already.

**The wrong part moves.** Click the part that should move first. Or lock the one that should stand still.

**The stress study made a force where I wanted a second screw hole.** Take the force away with its **x**. Then press the button that says *1 face* on the held line, click the other hole and press *Done*.

**Nothing moves in the motion study.** A plain *Joint* is fixed. Set its *Motion* to turn, slide or hinge.

## Files

**The program crashed.** Start it again. If autosave is on, it brings back what you hadn't saved.

**`Del` does nothing.** Select something first: click a body, or a step in the timeline. In a sketch, press `Esc` to put the tool away, then click the line. While a tool window is open, finish it with OK or Cancel first.

**I deleted a model.** Look under *Deleted* on the home screen.

**I saved over something good.** `Ctrl+H`, find the version, *Open this version*.

**An STL has the wrong size.** It has no units. Set the file units when you import it.

**Printed holes are too tight.** They nearly always are. Use the [screw sizes](Holes-and-threads.md), or add 0.2 mm.

## Still stuck?

[Open an issue](https://github.com/Verdantaunt/parametric-cad/issues). Write what you did, what happened, what you expected, and the version number at the top right. A picture helps a lot, and so does the `.pcad` file. Remember that everyone can see what you post there.
