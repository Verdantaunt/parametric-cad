# Holes and threads

## Hole

<img align="right" src="images/hole-window.png" width="260" alt="The hole window">

1. Press `H` and click the face. The hole shows in red.
2. Click one or two straight edges to measure from, and type the distances. Or drag the white dot.
3. Choose the type and the size.
4. `Enter`.

The hole keeps its distance to those edges when the part changes size.

For a hole in the **middle of something round**, such as a post, point at the round edge and click when the middle lights up. The hole stays in the middle when the post moves. This works through a lid too: the hole lands right over the post or hole in the part below.

For a hole in the **side of a cylinder**, click the round face. The hole points at the middle, and you type where it sits around and along.

### Several holes in one go

Set **Placement** to **Several holes** and click the face once for each hole. They all get the same size and type.

- Click a white dot to pick that hole. Its distances from the edges show in green, and you can type over them.
- Drag a dot to move the hole. The **x** beside **Hole 2 of 4** takes the picked one away.
- All of them sit on the same face. Make a new hole for another face.

To put holes where you have drawn circles, set **Placement** to **At sketch circles** and click the circles. Click one again to take it out. **Add the other ... of the same size** takes the rest. They have to be in the same sketch.

| Type | For |
| --- | --- |
| <img src="icons/HoleSimple.png" width="28" alt=""> Simple | Same width all the way |
| <img src="icons/HoleBore.png" width="28" alt=""> Counterbore | A step, so that the head of a screw goes below the face |
| <img src="icons/HoleSink.png" width="28" alt=""> Countersink | A cone, for screws with a flat head |
| <img src="icons/HoleNut.png" width="28" alt=""> Nut pocket | A pocket with six sides, so that the nut can't turn. Its width is measured across the flats. |

A hole goes through everything or to a depth. With a depth, the bottom is flat or pointed like from a drill (118°).

You can type straight into the drawing of the hole in the panel. If the hole becomes wider than its counterbore or countersink, the step turns yellow in the timeline.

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
| M10 | 11 | 8.5 | 17 x 10.4 | 22.8 | |
| M12 | 13.5 | 10.2 | 19 x 12.4 | 27.3 | |
| M16 | 17.5 | 14 | 25 x 16.4 | 34.1 | |
| M20 | 22 | 17.5 | 31 x 20.5 | 40.9 | |

- **Free fit:** the screw slides through.
- **Tap:** the screw cuts its own thread in the plastic.
- **Heat insert:** for brass inserts you melt in with a soldering iron. Check against the ones you have, since brands differ.
- **Threaded:** the hole has a real thread, see below.

### Threaded holes

Pick a screw and choose **Threaded**. The thread is cut into the part, so a metal screw or a printed bolt turns straight in.

- **Pitch** is how far the screw goes in one turn. It is filled in with the normal one for that size.
- **Room** is how much wider the thread is all round, because printed holes come out small. Too tight? Add 0.05. Too loose? Take some away.
- The mouth of the hole is opened a little so the screw finds its way in.

M5 and up print well standing up. M3 and smaller seldom do: use a heat insert.

## Thread

<img src="icons/Thread.png" width="32" alt=""> A real, printable metric thread. Click a circle in a sketch. Its diameter is the thread size, so 8 mm is M8, and the pitch is filled in for you.

- **Outside** makes a bolt out of a rod.
- **Inside** makes a nut in solid material. **Clearance** gives it some room, and 0.2 mm suits most printers.

Threads have a lot of triangles. Put them last, and don't model a thread you could tap or buy. Small ones print badly.

*M8 bolt and nut* in the [examples](Examples.md) shows both kinds.
