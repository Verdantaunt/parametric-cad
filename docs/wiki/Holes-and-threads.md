# Holes and threads

## Hole

<img align="right" src="images/hole-window.png" width="260" alt="The hole window">

1. Press `H` and click the face. The hole shows in red.
2. Click one or two straight edges to measure from, and type the distances. Or drag the white dot.
3. Choose the type and the size.
4. `Enter`.

The hole keeps its distance to those edges when the part changes size.

To put a hole where you have drawn a circle, set **Placement** to **At a sketch circle**.

| Type | For |
| --- | --- |
| <img src="icons/HoleSimple.png" width="28" alt=""> Simple | Same width all the way |
| <img src="icons/HoleBore.png" width="28" alt=""> Counterbore | A step, so that the head of a screw goes below the face |
| <img src="icons/HoleSink.png" width="28" alt=""> Countersink | A cone, for screws with a flat head |

A hole goes through everything or to a depth. With a depth, the bottom is flat or pointed like from a drill (118°).

You can type straight into the drawing of the hole in the panel.

## Screw sizes

Pick a screw and the sizes are filled in. They are a little looser than in a machinist's table, because printed holes come out small. All in mm.

| Screw | Free fit | Tap | Counterbore (width x depth) | Countersink | Heat insert (width x depth) |
| --- | --- | --- | --- | --- | --- |
| M2 | 2.4 | 1.7 | 4.4 x 2.3 | 4.7 | 3.2 x 4.5 |
| M2.5 | 2.9 | 2.1 | 5.1 x 2.8 | 5.8 | 3.6 x 5.1 |
| M3 | 3.4 | 2.5 | 6.2 x 3.3 | 7 | 4 x 6.2 |
| M4 | 4.5 | 3.3 | 7.8 x 4.3 | 9.3 | 5.6 x 8.6 |
| M5 | 5.5 | 4.2 | 9.4 x 5.3 | 11.5 | 6.4 x 10 |
| M6 | 6.6 | 5 | 11 x 6.3 | 13.7 | 8 x 13.2 |
| M8 | 9 | 6.8 | 14 x 8.3 | 18.2 | 9.7 x 13.2 |

- **Free fit:** the screw slides through.
- **Tap:** the screw cuts its own thread in the plastic.
- **Heat insert:** for brass inserts you melt in with a soldering iron. Check against the ones you have, since brands differ.

## Thread

<img src="icons/Thread.png" width="32" alt=""> A real, printable metric thread. Click a circle in a sketch. Its diameter is the thread size, so 8 mm is M8, and the pitch is filled in for you.

- **Outside** makes a bolt out of a rod.
- **Inside** makes a nut in solid material. **Clearance** gives it some room, and 0.2 mm suits most printers.

Threads have a lot of triangles. Put them last, and don't model a thread you could tap or buy. Small ones print badly.

*M8 bolt and nut* in the [examples](Examples.md) shows both kinds.
