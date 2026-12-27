# Stress study

Will the part hold? You say what is held and what pushes, and the program works out where the part is weakest and how much it can take.

![Stress study of a bracket](images/stress.png)

## How

1. **SIMULATE > Stress**.
2. Click the faces that are screwed or glued down. They turn blue. Click as many as you like, then press **Done**.
3. Click the face something pushes on. It gets a force. Type how many newtons. 10 N is about the weight of 1 kg.
4. Choose the material, and which way the layers go.
5. Read the answer. **+ Held** and **+ Force** add more.

The list at the top of the panel chooses **what** is worked out. It starts at **Stress**, which this page is mostly about. The others are under [More than stress](#more-than-stress).

It is worked out in the background, usually in a second or two. Change the size of a load and the numbers follow at once.

## The answer

| Line | Means |
| --- | --- |
| **Safety factor** | How many times stronger the part is than it has to be. Green is above 2, orange is 1 to 2, and red is below 1, where it breaks. |
| **Weakest spot** | Where it gives way first. The buttons 1, 2 and 3 turn the view there. |
| **Movement** | How far it bends |
| **Can take** | How big the load can get before the safety factor is down to 2, and when it gives way |
| **Lasts** | How many times the load can come and go before the part cracks. Press **On and off** to change to **Both ways**, for a load that also pulls just as hard the other way. That wears much more. |
| **Trust it?** | Press **Check**, and it is worked out once more with smaller cubes. If the answer hardly changes, the cubes were small enough. If it does, you are told to choose finer ones, or that a sharp corner is to blame. |

The bracket in the picture gets less than 1, so it would snap. A thicker rib or a bigger fillet in the corner helps, and you see the difference as soon as you have changed it.

## What can hold and push

| Held | |
| --- | --- |
| Fixed | Can't move at all |
| Slides | Held square to the face, but free along it. On a round hole that is a pin or a bearing. |
| Leans | Only rests on something hard, like a floor or a wall. It can lift off, and it slides when the push is stronger than the friction. |
| Screw | A screw through each round hole you click. See [Screws](#screws). |

| Load | |
| --- | --- |
| Force | Newtons, in any direction |
| Pressure | MPa, square to the face. 1 MPa is 10 bar. |
| Twist | Newton metres, like a key on a nut |
| Weight | The part's own weight |

You can have up to 6 things that hold and 8 loads.

### Load cases

A shelf has books on it one day and somebody who leans on it the next. Press **+ Case** beside LOADS and the study gets one tab for each. Every case has its own sizes for the same loads, and its own weight on or off. Type 0 for a load that isn't there in that case.

![A bracket held by two screws, with three load cases](images/stress-cases.png)

Each tab shows its safety factor, and **Worst case** opens the one that is hardest on the part. The report has a table with all of them. 6 cases is the most.

### Screws

Choose **Screw** for something that is held, and click the round holes. The program finds out what the screw goes into: the part behind the hole, or a wall if there is nothing there. **Turn** puts the head at the other end.

The number beside it is how hard the screw is tightened, in newtons. By hand an M3 is about 180 N and an M5 about 500 N. The rest of the part only leans on what is behind it, so it can lift off, just like in real life.

Under the answer you see how hard each screw is pulled and pushed sideways. For a screw that goes into a plastic part the report also has a rough guess of when the thread is torn out. The strength of the screw itself is not checked.

### A whole face or a point

When you add a hold or a load, choose **Whole face** or **Point** at the bottom of the panel before you click.

- **Point** puts it on a small round place where you click. **Wide** is how big the place is, 5 mm to begin with.
- The point catches corners and the middle of a face when the mouse is close.
- Afterwards you can type X, Y and Z to move it exactly.
- To add more places to the same load, press the button that says *1 point*. Click a point again to take it away. **Done** ends it.

A very small place gives very high stress right under it. Make it about as wide as the thing that really pushes.

## Printed parts are special

A print comes apart between the layers before the plastic itself breaks. It isn't solid either. So the study asks:

- **Layers along X, Y or Z.** Z is up. *Ignore* treats the part as one solid block.
- **Infill** in %, the same number as in your slicer.
- **Wall** thickness. Three walls with a 0.4 mm nozzle is about 1.2 mm.

## Ways to look at it

![The safety view, with the bent shape](images/stress-safety.png)

| View | Shows |
| --- | --- |
| Setup | What is held and what pushes |
| Stress | Blue is relaxed, red works hardest |
| Safety | Red breaks, yellow is 2 times stronger than needed, green and blue have plenty |
| Movement | How far each place moves |
| Layers | What pulls the layers apart |

**Bent shape** shows the bend, much bigger than it is. **Play** moves it. **Cut open** shows the inside. **Read a point** reads the answer where you click.

## Several parts together

![A wall plate, an arm and a brace tested as one](images/stress-parts.png)

A bracket screwed to a wall plate, or a printed arm with a steel rod in it, can be tested as one thing.

1. Press **+ Part** at the top of the panel, click the bodies you want, and press **Done**. **All** takes every body you can see.
2. Give each part its own material in the list.
3. Read the answer. Every part gets its own safety factor, and the part that gives way first decides the big one.

You can also just click a face on another body when you add a hold or a load. That body then comes along by itself.

**Joined within** decides what hangs together. Parts that are closer than this, 0.05 mm to begin with, are counted as glued. A part that touches nothing is left out, and the panel says how big the gap is. Make the number bigger if your parts have a printing gap, but are glued or screwed in real life.

At the bottom you see what each **joint** has to carry: the whole force through it, and how hard it is pulled apart. Compare that with what your screws or your glue can take. The report has a page about the parts and their joints.

Good to know:

- **Parts that touch** says what they do to each other. **Are glued**: they never let go. **Lean, with friction**: they press on each other, but come apart when something pulls. **Slide freely**: the same without friction. Each joint can also have its own, in the list under the answer.
- **Friction** is about 0.3 for plastic on plastic, 0.4 on wood and 0.8 for rubber.
- When parts lean or hang in screws, the program tries until it has found out what presses where. That takes longer, and a new size of a load has to be worked out again. If something can slide or tip away, it says so.
- A gap between two parts that is wider than about one cube is not seen: they go through each other there.
- Along the edge of a joint between two different materials the stress gets higher the finer the cubes are. Don't trust the very highest number just there.
- It works for **Stress**, **Vibration**, **Buckling** and **Heat**. **Lighter shape** takes one part at a time.

## More than stress

Choose in the list at the top of the panel. What is held and what pushes stays the same when you change.

### Vibration

![The ways a thin leg shakes](images/stress-vibration.png)

Everything has some speeds where it starts to shake by itself, like a glass that sings. The list shows the six slowest, as Hz and as turns per minute (rpm). Click one to see how the part moves.

Keep motors and fans at least 20% away from these speeds. Only what is held counts here, not the loads, and not the weight of things that are screwed on. Those make the real speeds lower.

### Buckling

![A thin leg that gives way sideways](images/stress-buckling.png)

A thin leg or plate that is pressed together can jump out to the side long before the plastic breaks. Press a ruler between your hands and you see it.

**Buckles at 3 x** means that it takes three times the load. Below 1 it buckles now. Aim for 3 or more, because real parts are never quite straight. The leg in the picture could take 21 times the load if you only looked at the stress, but it buckles at 0.9.

### Heat

![A bracket with one warm end](images/stress-heat.png)

- **+ Temperature** keeps a face at a number of degrees, like the plate under a hot end.
- **+ Heater** puts a number of watts into a face, like a chip or a lamp.
- **Air** is how warm it is around the part. **Cooling** is how well the air takes the heat away: about 10 in still air, 25 to 50 with a fan.

You see how warm each place gets, and get a warning if the plastic goes soft. Things that get warm grow, and if something holds them back they are strained. That is counted together with the loads.

It shows how it ends up after a long time, not how fast it gets there.

### Lighter shape

![A plate where the material that does no work is gone](images/stress-lighter.png)

Type how much to **Keep**, and the program takes away the material that does the least work. What is left often looks like bone or a bridge. It takes from a few seconds to about half a minute.

**Use this shape** gives the part that shape and tests it again as an ordinary study. Look at that answer: the first numbers are only a guess, and the finished part is usually a bit weaker. The shape is a step in the timeline, so undo or suppress it to get the whole part back. If you change the size of the part later, delete the step and make a new one.

Places where something pushes are kept. Holes for screws in other places are not known to the program, so add a hold or a load there.

### Drop

![A bracket that is dropped on its corner](images/stress-drop.png)

Does it survive a fall? Type how high it falls **From**, and choose what it **Lands on**: one of its sides, or **A place you pick**, such as a corner. Nothing has to be held or pushed. The floor is as hard as concrete.

The program follows the fall in thousands of tiny steps, from when the part touches the floor until it is off again. That takes from a few seconds to a minute or so. The colours show the highest stress each place was under at any time.

- **Breaks from** is about how high a fall it takes.
- **Brakes with** 1800 g means that everything on the part gets 1800 times as heavy for a moment. Think of that if a battery or a circuit board sits in it.
- A sharp corner is squeezed flat where it lands. The panel says about how much, and that place doesn't count in the safety factor.
- Things hardly ever land quite flat. Try a corner and an edge as well, they are often worse.
- What you add under Stress, held faces and loads, isn't used here. Parts together are always glued.

## The report

**Report...** writes a PDF about the study that is open, with the answer first.

| Study | In the report |
| --- | --- |
| Stress | The loads, pictures from all sides and cut open, the weakest spots close up, and how other materials and print directions would do |
| Vibration | The speeds to stay away from, a picture of every way it shakes, and the slowest vibration in other materials |
| Buckling | How it gives way, how big the loads may get, and whether it buckles before the material breaks, also in other materials |
| Heat | How warm it gets outside and inside, the stress from the heat, and which materials stay hard |
| Drop | Whether it survives, how hard it is hit, pictures from all sides and cut open, and how other materials and print directions would do |

**Lighter shape** has no report. Press **Use this shape** first, then make a report about the finished part.

## Materials

| Material | Gives way at (MPa) | Stiffness (MPa) | Between the layers |
| --- | --- | --- | --- |
| PLA | 45 | 3500 | 70% |
| PETG | 40 | 2100 | 60% |
| ABS | 35 | 2000 | 45% |
| ASA | 35 | 2200 | 60% |
| PC | 55 | 2200 | 60% |
| Nylon | 45 | 1800 | 45% |
| PLA with carbon fibre | 36 | 3900 | 50% |
| Nylon with carbon fibre | 75 | 3800 | 60% |
| Resin | 45 | 2500 | 90% |
| Steel | 235 | 210000 | not printed in layers |
| Aluminium | 240 | 69000 | not printed in layers |

TPU and other rubber are left out on purpose. They bend far more than this way of working it out can handle.

## How much can you trust it?

**It is an estimate.** The material numbers are typical ones, and your printer, filament and settings can be well off them.

- Keep a safety factor of 2 or more.
- Sharp inside corners show very high stress in a tiny spot. A fillet there helps both in the program and in real life.
- Round parts that are twisted can show a bit too much stress, 5 to 20% in our tests. The part is built from small cubes, and a circle made of cubes has steps.
- Finer cubes are more exact but slower.
- How many times it lasts is the roughest number of all. Read it as thousands or millions, not as a count.
- Buckling, vibration, heat and drops are not looked at in the ordinary stress study. Choose them in the list.
- It doesn't look at plastic that slowly sags under a load for months. In a drop, plastic is also more brittle than the numbers here say.

**Don't use it for anything that can hurt somebody if it breaks.**
