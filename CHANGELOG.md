# Changelog

What changed in each release, written for people using the program.
The release workflow copies the section for a version into its GitHub release page,
so **add a section here before releasing a new version**.

## Unreleased: tidier new windows

- **The stress study, the motion study, the print check and Properties no longer lie on top of the part.** They all open at the right, under
  the view cube, and the part slides out from under them. *Fit* (`F6`) leaves room for them too, and for an open dialog.
- **Joint icons in the timeline** show which kind of joint it is, like in the browser.
- **Labels on the stress picture** no longer lie on each other.
- **Sheet settings** in a drawing has tick boxes instead of lists with *On* and *Off*.
- **Right-click menus are split into groups** by thin lines, and the long ones take less room.
- **A drawing sheet leaves room for the card at the right**, so opening *Sheet settings* no longer covers the sheet.
- Small things: the Parameters window is tall enough for its rows, a fixed joint is called *fixed* everywhere, only the tool in use is lit up in
  a sketch, and Move says what to click.

## Unreleased: big models answer faster

- **The view no longer freezes while a big part is worked out.** Pull an arrow, drag in a sketch, type a number or press OK: you can turn and
  zoom the part meanwhile, and the new one takes its place when it is ready. A click waits until it is.
- **Shell is quicker**, about twice as quick on a box and a third quicker on a mug with a handle. The shape is the same.
- Designs with hundreds of steps are a little quicker to change.

## Unreleased: a bearing block

Built with real clicks in v1.29.0, then given new sizes early in the timeline.

- **A new number no longer makes half the part disappear.** While you typed 60, the program first built with 6. An area between lines that was
  gone for that moment was left out of the extrude for good, without a word. Now the areas are worked out from how they were before the change.
  If one really is gone, the step gets a red sign and says so.
- An area that is split in two, or grows together with its neighbour, stays in the extrude, also when sizes change in the same go.
- **A tangent line closes the area at the circle it touches.** Before, it stopped a hair outside, and there was nothing to extrude.
- Areas closed by separate lines are blue in the sketch too, not only closed shapes.
- Mirror a tangent across the middle of its circle, and the copy is held on the circle as well. The circle no longer slides sideways.
- A dimension between two points right above each other, or side by side, measures straight up or across.
- A tangent is exactly right at once after the circle gets a new size. Before, it could be a third of a degree off until the next change.
- No more stray thin line on a face where two areas meet, and a rounding along that seam keeps its edge.
- Mirror a mirrored hole, and the other direction is suggested: one hole becomes four with two clicks on OK.
- The sketch no longer shows X -0.00.

## Unreleased: changing a finished part, once more

- **Press pull** leaves no stray lines when you pull the flange around a loft, push the bottom out through a cup, move a slanted wall with round
  corners, or pull the side of a part that has holes running out through it.
- **Delete face** closes a whole window or pocket when you pick two opposite sides of it. It used to refuse that. (Not when that would fill more than a quarter
  of the part: the inside of a box stays.) It also leaves no thin lines where the closing meets the part.
- **Fillets and bevels round the foot of a square post** run on and meet in a mitre at the corners, instead of stopping there with ragged ends.

## Unreleased: sheet metal from solids, and better lofts

### Sheet metal

- **Convert to sheet metal:** click a flat face of a solid that is as thick all over, like a shelled box or a bracket from a STEP file, and it
  becomes a real sheet with bends and a flat pattern. Click a corner to rip it open instead. Rounded corners keep the radius they have.
  If a part of the solid can't be sheet, the program says how much is left out.
- **Contour flange:** a wall shaped like a line you draw, with a bend at every corner of it. On one or more edges.
- A tab you add with Extrude, in line with the sheet and as thick, is in the flat pattern now.
- Flanges stay on their edge when the outline of the plate gets more or fewer corners.

### Solids

- **Loft:** holes in the shapes go right through, a loft can begin or end in a point (sharp or rounded), leave a shape square to it, follow a
  centre line, or go round in a ring.
- Corners in a loft are sharp all the way out. They were cut off by up to half a millimetre before, so old lofts with corners get a tiny bit bigger.
- **Fill inside** (in the CREATE list): click the rim of a jar or a box, and the room in it becomes a body, with how many ml fit in it.

## Unreleased: drawings of more kinds of parts

**Worth knowing:** drawings you have already made look as they did. The new layout and the sizes of turned parts are for new drawings;
switch them on under *Sheet settings* with *Views fill the sheet* and *Sizes of turned parts*.

- **Turned parts** (shafts, bushings, flanges, pulleys) get every diameter and a chain of lengths by themselves, on the view from the side.
  A thread says M20. The length in brackets is the one that follows from the others.
- **The views use the paper.** They get as big as they can, round the title block and the tables, and the isometric view goes where there is room for it.
- **Hole note from the side:** press `N` and click the middle line of a hole.
- **Long hole tables** go on beside themselves. Before, the rows below the edge of the sheet were gone without a word. The CSV always has them all.
- **Flat patterns** show how big a piece to cut, and the size of the holes. *Bend table* (under TABLES) numbers the bends: which way, how far and how round.
- **Welds** have a length: `3×50 (100)` is three pieces of 50 mm with 100 mm between them.
- A size straight across a hole or a shaft gets its Ø by itself, and a grip pattern is drawn with a few thin lines and called KNURLED.
- Dimensions hold on to the part also when it gets more or fewer holes than it had. What can't be found again still turns red.
- **Fixed:** a hole across a shaft was not known as a hole. The overall size no longer runs through the letters of a section line.
  Threads were drawn with every turn when a sketch was tied to an edge of them.

## Unreleased: the last sketching gaps

- **The first dimension sets the size of the whole sketch.** Draw roughly, type one size, and everything grows or shrinks with it instead of only that line.
  Settings has a switch for it (**First sketch size**).
- **Show what can move:** a button in the sketch panel wiggles what isn't held yet, one thing at a time, and says what it is.
- **Constrain the rest** adds what is missing until nothing can move: flat lines stay flat, and the rest gets dimensions with the size it has now.
- **Offset makes real lines.** Click a line or a shape, move to a side, and click or type how far. The corners are sharp, the lines can be picked, trimmed and
  measured, and the distance is a dimension that you can change later. The old wall round an open line is still there: set **Open lines** to **Wall**.
- **Project takes lines from other sketches.** Click a line, or inside a shape to get all of it. It follows when the other sketch changes.
  A circle seen from an angle becomes an ellipse.
- **Dimensions to the edge of a circle:** right-click a distance and choose the near edge, the middle or the far edge.
- **Diameter round an axis:** measure from a line to an axis and put the number on the other side of the axis. Good for what is going to be revolved.

## Unreleased: big assemblies

Tried with an engine with nine cylinders, a chain of 40 links, and 300 bodies on one slide.

- **Everything hangs together, however many parts there are.** Before, a chain of more than 16 joints fell apart when you moved it, and a part
  took no more than 64 others along.
- **Dragging and playing is quick.** Working out where 300 bodies go took 134 ms for every picture, and takes under 1 ms now. Pulling on a piston
  in the nine-cylinder engine went from 17 ms to 1 ms, and the piston ends up right under the mouse.
- **Contact in the motion study** is worked out more than ten times quicker for engines like that. A shaft pressed into its bearing no longer
  switches contact off for the whole joint, and parts of a loop (a crank, a rod, a piston) stop when they run into each other too.
- The check for parts that run into each other skips parts that only lie against each other, so it hardly takes any time with hundreds of them.
- A damaged file with motion links that go round in circles opens without trouble.

## Unreleased: bugs where features meet

- **Deleted things stay deleted.** After you deleted a body's step or a component, the next new body could take over its hidden state, name, colour, material,
  picture, stress loads, or place in a component or rigid group. Now it starts fresh.
- Deleting a component no longer mixes up or removes the other copies made by a **Move** with "Create copy".
- Formulas and variants that used a number from something you deleted keep the value they had.
- Taking the first body out of a **stress study** also takes away its drop spot and how it touched the others.
- `Ctrl+D` on a **Move** with "Create copy" gives a new copy with a number of its own, not more of the first copy.
- A step that has lost its body now also says so when a Move with "Create copy" should have made it, and absurdly large sizes are refused in sheet metal, peg and rounding fields too.

## v1.29.0

The biggest update so far. Sheet metal makes real boxes, mechanisms move like the real thing, every dimension has a name you can use in a formula,
renders are ray traced, and drawings are ready for a workshop. If the program crashes, it tries to save your work on the way down.
Tested automatically on Windows before it was published. Not tried by hand on a real PC yet, and no new STEP file has been opened in Fusion.

**Worth knowing:**

- Your old designs open as they were, but pictures from RENDER look different, and a stress study can show slightly other numbers.
- A click on a rectangle or a polygon in a sketch now takes one side. Double-click for the whole shape.
- The buttons at the left of the timeline move the marker now, like in Fusion. Before, they selected steps.

### Sketching

#### Every line is its own

- **Click one side** of a rectangle, a polygon or a chain of lines and you have that side. `Del` removes only it, `X` makes only it a helper line,
  and the length shows at the bottom right. Double-click takes the whole shape. `Ctrl` + click takes several and shows the angle or distance between them.
- **Pick first, then the constraint:** select any number of lines and points, then click Equal, Parallel, Fix and so on. Fix and Symmetric work on lines and circles too.

#### Copies that follow

- **Mirror** keeps the copy tied to the original: change one side and the other changes too.
- **Pattern** copies get the size of the original, and a circular pattern goes around any point you click.
- **Move / Copy** (`M`): type distances, an angle or a scale, or click a point and then where it should go.
- **Copy and paste** keeps the constraints and dimensions inside what you copied.

#### Drawing

- **Fillet** rounds the corners of rectangles and polygons, and two lines that don't meet: click one, then the other. The next corners follow the first size.
- **Trim** cuts everything you run over while you hold the button down. A trimmed rectangle stays straight.
- **Slots** get their width from the mouse. New: tip to tip, from the middle, and curved.
- **Polygon:** `Tab` for the number of sides while you draw, and a size across the flats.
- **New:** a line from the middle, a point, a circle that touches two or three lines, and Break in two.

### The solid tools that were missing

Five new tools from Fusion's CREATE and MODIFY menus, and more ways to use Fillet, Chamfer, Split body and Loft.

- **Emboss** (CREATE): puts a text or a shape on a face, raised or sunk. On a round face it is wrapped like a label and keeps its lengths.
- **Web** (CREATE): thin walls under one or more lines, down to the part. They carry on until they meet a wall, so the lines can be short.
- **Bounding solid** (CREATE): a box or a cylinder that just fits round a body, with as much room as you like. It follows when the part changes.
- **Split face** (MODIFY): a line across a face, so that each side can be pulled, leaned or rounded on its own. Split with a drawing, a plane or an axis.
- **Replace face** (MODIFY): moves faces until they lie in the plane of another face or a construction plane.
- **Fillet** can have one radius at the start of an edge and another at the end. **Chamfer** can have two distances. *Swap* turns them round.
- **Split body** can follow a line or a shape in a sketch, or a flat face, as well as a plane.
- **Loft** can follow rails: lines that touch the shapes at both ends.

Right-click a face for **Split this face** and **Move this face to another**.

A box, cylinder, tube, sphere or torus now stands on the face or construction plane that was picked before the tool was started.

### Sheet metal like Fusion

The SHEET METAL tab makes real boxes now: walls that meet are fitted to each other, and everything you cut later is in the flat pattern.
Designs with sheet metal from before open exactly as they were.

- **Flange takes several edges in one go.** Click the edges, or pick them first. Walls that meet get mitred corners with a gap you choose.
  Drag the arrow for the height, and choose where the bend stands (inside the edge, outside, or beside it), what the height is measured from,
  and whether the flange is as wide as the edge, centred, or a distance in from each side.
- **Hem** folds an edge back over itself: closed, open, teardrop or rolled.
- **A bent profile from an open line.** Click a line with corners, and Sheet makes a bend at every corner.
- **Unfold and Refold** lie in the timeline. Unfold, cut straight across a bend, and Refold bends the part again with the cut in it.
- **Holes and cuts made on the bent part are in the flat pattern**, also when they go through a bend or were made after the flanges.
- **Sheet rules:** ready-made numbers for steel, stainless, aluminium and more, slots beside bends (straight or round) and holes in the corners.
- **Flat pattern** shows the bend lines with angle and radius. The DXF has real arcs and circles.
- **Flat pattern on a drawing:** a view of its own with the bend lines on it. You can measure to them, and it follows the part.
- **Extrude and Hole** are on the tab too, so you don't have to leave it to cut.
- **Fixed:** a lip could say that it *runs into the sheet* for some lengths of the flange it sits on, when nothing was in the way.
- **Fixed:** a long box seen from above could get the diameter of a circle that isn't there in a drawing.

### Timeline, parameters and measuring

#### Every dimension has a name

- **Use one dimension in another.** Type `Extrude1_distance / 2` in any number box. Names come up while you type, `Tab` or `Enter` takes one.
  When the first one changes, the other follows. In a sketch you can also click a dimension after typing `+` or `*`.
- **The Parameters window shows every number in the design**, step by step: change it, write a formula, or give it a name of your own.
  `name = 40` in a number box gives it a name straight away.
- **Units and comments** on your own parameters: mm, cm, m, inches, feet, degrees or just a number. The order they stand in doesn't matter.
- **How many copies** a pattern makes can be a formula too. New functions: `min(a; b)`, `max(a; b)`, `asin`, `acos`, `atan`.
- **Two that need each other** are refused, with the reason. When you delete a dimension that others use, they keep the size they had.

#### Timeline

- **Groups.** Shift+click several steps and press `Ctrl+G`. A group folds up to one box with a name, and is moved, switched off or deleted as one.
- **The buttons at the left move the marker**, like in Fusion, and *Play* shows how the part was made, one step at a time.
  Before, they only selected steps.
- **It scrolls** when there are more steps than there is room for: turn the wheel over it or click the arrows.
- **"2 problems" at the right end** lists what is wrong. A click takes you to the next one.
- Drag, switch off or delete several steps at once. Right-click has *Rename* and *Its numbers in Parameters*.

#### Measure

- **Between any two things:** faces, edges, corners, whole bodies, sketch lines, construction planes and axes. You see the answer before the second click.
- It gives the shortest distance, the distance between centres of holes, the angle, and how far it is along X, Y and Z.
- One click gives diameter, length, area or volume. Click a number in the box to copy it. Three corners still give an angle.
- Faces and edges that are picked when you press `I` are measured at once.

#### Browser

- **`F2` renames right in the list.** Sketches have a right-click menu there now.
- **An eye on each folder** hides or shows all of its sketches, bodies or construction.
- **Save a view:** right-click beside the part, *Save this view*. It gets its own line in the browser.

### Assemblies that move like the real thing

**Joints**
- Four new kinds next to fixed, turn, slide and hinge: **cylinder** (turns and slides, or a screw with so many mm per turn), **pin in slot**, **planar** and **ball**.
- A turn can go **all the way round** without a From and To. New turn joints start like that.
- **Loops.** Joints in a ring work now: a crank, a rod and a piston, or four bars. When both parts are held already, the new joint closes the loop and the others follow. New example: *Crank, rod and piston*.
- **As-built joint** (Shift+J) for parts that are modelled in place. The part follows its turn or slide from there.
- **Rigid group**: parts that keep their places to each other without a joint between each pair. In the browser under Joints, and on the right-click menu.
- **Insert another, joined the same way** (right-click an inserted design): a screw in the next hole is one click.
- "Driven by" lists every joint, not just the first three.

**Moving things**
- Drag any part of a mechanism and everything it hangs on moves: pull the hand of a robot arm, or the piston to turn the crank. Hold Shift to move only the nearest joint.
- Motion study: type exact values, **Keep this pose** in the model, and **Save as GIF**. Wheels go round and round, loops stay closed, and gravity works on loops too.
- Exploded view: parts go straight off the face they are joined to, with dashed lines back to where they belong. It has a Play button and saves as GIF.

**Components**
- **Edit in place** (right-click an inserted design): it opens where it stands, with the rest of the assembly faint round it. *Save and return* updates the assembly.
- **Work on this one only** for a component made here: the rest is faded, and new bodies go into it.
- Components can lie in other components. Select them and press Make component.

### Smooth STEP files

- **Lofts, twisted and curved sweeps, twisted extrudes, springs, threads and grip patterns are smooth in STEP files.** Before, they were thousands
  of small flat pieces that made Fusion slow. A bottle made with Loft went from 18,243 faces to 4, and a twisted horn from 12,029 to 26.
- **A grip pattern with crossing grooves is still many faces** (each little diamond has four sides), but about a third of what it was.
- **New threads follow their crests exactly** and have fewer triangles. Threads in designs you already have stay as they are; make the thread again to get the new kind.

### Broken files repaired, 3MF opened

- **Broken STL and OBJ files are repaired when they come in.** Holes are covered, small gaps closed, triangles that are the wrong way round are
  turned, and parts pushed into each other become one solid. Before, such a file was refused. The Import window says what was repaired.
- **3MF files can be opened,** with names, colours and the right size. Files from Bambu Studio and OrcaSlicer work too; supports and modifiers are left out.
  Every part becomes a body of its own.
- **Flat sides are made properly flat.** Files round their numbers, so a side could be some thousandths of a mm off.
- **Simplify** in the Import window leaves out triangles, for scans that make everything slow. You say how many mm the surface may move.
- **Make each a body** in the Import window splits a file with several loose pieces.
- **`Ctrl+O` and dropping on the home screen** open STL, 3MF and OBJ as a new design.

### Changing a finished part

- **Press pull takes the rounded and bevelled edges along.** Pull the top of a rounded box 5 mm up and you get the same part as a box that was 5 mm
  taller from the start. Untick *Edges follow* for the old way. Press pulls in designs you already have stay as they were.
- **Press pull works on curved faces that other faces cut into**, and says so when the face is a thread: change the size in the thread instead.
- **No thin lines left inside holes** after a plate is pushed thinner, and far fewer after a draft.
- **One rounding out of a ring** can be deleted with Delete face. Doing it on a hollow part no longer fills in its holes.
- **A rounding gets its edge back** when the part has been too small for it and is made bigger again.
- **OK is grey while a step can't be made**, and says why. A step that was already broken when you opened it can still be closed.
- **Holes at sketch circles always go into the part**, also from a plane in the middle of it or under a roof.
- **Extrude, Revolve and the others show only the sketches nothing is made from yet**, plus the one under the mouse. The rest can still be clicked.
- **Inside a shelled part a whole face lights up**, not one small triangle.
- **A warning when a radius is bigger than the rounded corner it goes around**, with the biggest one that fits.
- **A pulled or pushed face right after a rounding gets that rounding made again.** A tapered knob with grips and a rounded top is exactly the same
  part as one drawn that tall, without stray lines.
- **Countersunk holes get wider when the face around them is pulled out**, also when they run into each other or past the side.
- **Pushing a face exactly as far as a wall is thick opens the part there**, without lines left on the other side.
- **Bevels and roundings as big as an inside corner is round** come out clean, and so does a shell in a part that is already hollow.
- **No line across a flat face** where a groove and a slanted side meet.

Not solved: pulling the plate around a loft with rounded corners (an air duct on its flange) by more than a millimetre or so can still leave short lines beside the loft.

### Fewer crashes, no lost work

- **If the program crashes, your unsaved work is saved on the way down** and offered back at the next start. Before, you could lose the last minute.
  If a design makes the program stop every time it is opened, the last step is switched off, so you get in and can fix it.
- **A step that can't be worked out gets an error** instead of taking the program with it: numbers that are far too large, or not enough memory.
- **A full disk no longer ruins the file you save over.** The old one stays as it was. A power cut in the middle of saving doesn't either.
- **A design from a newer version of the program is refused**, with a message. Before, steps it didn't know were opened as something else.
- **Damaged files** give a message instead of a crash, and an autosave that can't be read is put aside, not deleted.
- **Holes stay on their posts while you type a new size.** Typing 110 goes by way of 1 and 11, and on a part that small they could jump to another edge
  and stay there. The same goes for everything else that is placed on faces and edges, and while you drag.
- **Very long timelines** (hundreds of steps) rebuild up to twice as fast after a change.
- **The motion study opens faster.** Finding out where the parts of the robot arm stop took 6 seconds, now 1. *Interference* is more than twice as fast too.
- The Construct tools could read a step that was already gone. Fixed.
- **Delete face** on a part with more than 32 faces around the hole could mix some of them up. Fixed.
- `Space` plays and pauses the motion study, as the tip always claimed.

### An Arduino box, a phone stand and a clamp

Three ordinary parts made with real clicks from the first sketch to the 3D print file, and then changed from the first dimension on.
Everything that broke or annoyed on the way is fixed.

#### Threads the way you expect

- **Thread: click the rod or the hole.** The size, the pitch and the length come from the face you click, inside or outside. When the rod gets
  thicker or longer later, the thread follows. Untick *Full length* to type your own. Circles in sketches still work.
- **The end of a screw** is a face of its own, so you can click it and sketch a knob on it, and the knob sits exactly in the middle.
- **3D print files of threaded parts** no longer have tiny triangles without area, which some slicers call broken edges.

#### Sketches

- **Shapes that overlap or share a side** are divided into separate areas, like in Fusion. Draw a small rectangle against the side of a big one
  and pick the C that is left.
- **Walls along lines:** click one line, and the lines joined to it come along. Click more of them to add or remove. Corners get round joints.
- **Dimensions:** start typing while the dimension follows the mouse and it is placed with that number. Points that are almost in line give the
  horizontal or vertical distance. `Del` works on a dimension you just made.
- **A point on the round edge of a part** is tied to it, also straight above, below or beside the middle. It used to be left behind when the part
  was moved.
- **Extrude with a sketch selected** lets you click its areas right through the part.

#### Easier to click

- **Thin rims:** a click in the middle of a narrow face picks the face, not the edge beside it. At a corner the short edge wins over the long ones.
- **`F6`** fits the sketch you are working in too, makes room for the dialog, and works while you type. So does `F1`.
- **Dialogs stay where they are** when they get taller.
- **Hole on a pin** starts at half the width of the pin, so the pin is still there. `Tab` goes through the fields in the order they stand.
- **Making a fillet smaller** no longer warns that an edge is gone when it isn't.

### A bracket, a lever and somebody else's box

A sheet metal bracket run by two parameters, an assembly that uses it, and an STL file changed like a part of your own. What got in
the way is fixed.

- **Type formulas while you draw.** The size boxes at the mouse take your own names: draw a rectangle and type `width`, `Tab`, `width/2+10`.
  The dimension keeps the formula. (`=` or `(` starts one that doesn't begin with a name.)
- **Holes in a sheet go right through** by themselves, and they can be measured from an edge that runs on into a bend.
- **A hole or a sketch on a sheet stays where it was** when you fold a hem or a flange later, change one or delete it. Before, the hole said that
  its edge was gone.
- **Inserting a bracket that was saved as a flat pattern** puts in the folded part, and Edit in place shows it folded.
- **A joint holds on to the hole you clicked.** On some inserted parts it jumped to the hole beside it.
- **Press pull, Delete face, Draft and Thicken take the ring you clicked.** With several screw posts of one height, another one could grow.
  Shell can open two faces at the same height, and lights up only the one under the mouse.
- **Delete face doesn't eat the part.** One side of a window taken away could take most of the box with it. Now two or more sides close the
  window, and one alone says why it can't be done. No outline is left behind on an imported part either.
- **The collision warning colours only what overlaps**, not the sides that just touch.
- **Open an STL, OBJ or 3MF file with the program** (Open with, in Windows) and it opens. It showed an empty design.
- No more ghost of a slot around a rectangle while you draw it.

### Renders that look real

The RENDER workspace has a new ray tracer, four times as many materials, decals, more light and focus blur.
Your old designs open as they were, with the same materials. Their pictures look different: light and colours are truer now.

- **Ray traced pictures.** Metal and mirror floors reflect the part, glass bends the light, and shadows are soft where they should be. The view does it too, as soon as you stop moving it.
- **69 materials:** more plastics, paints and metals, carbon fibre, wood, stone, leather, fabric, clear and frosted glass, and things that glow. Search for them, pick a kind,
  and change the colour, the gloss and the size of the pattern.
- **On single faces too.** Choose *Apply to: Faces* and click them, or drag a material from the library onto the part.
- **Decals:** a logo or a label on a face, from a PNG, JPG or BMP. Drag it into place, turn it, mirror it or make it see-through.
- **11 surroundings** to light the part, or your own `.hdr` picture. Lamps can be turned, raised and made softer.
- **Focus blur:** click the point that should be sharp, and the rest goes out of focus like in a photo. The length of the lens can be set too.
- **Round edges:** sharp corners catch the light like on a real part. The part itself does not change.
- **Rendering in the background.** A big picture is made in its own window, and you can stop early and keep what is there. The gallery keeps the pictures you have made.
- **See-through background**, one colour, or the surroundings. Pictures can be square or upright, or any size you type.

### Load cases, screws and a drop test in the stress study

- **Load cases.** *+ Case* beside LOADS: the same part with other sizes of the loads, each with its own safety factor. *Worst case* opens the
  hardest one, and the report has a table of them all.
- **Screws.** Choose *Screw* for a held hole. The rest of the part can lift off the wall, and you see how hard each screw is pulled and pushed.
  You can tighten it, and it can also go into another part.
- **Parts that only lean on or slide against each other**, with friction, for all of them or one joint at a time. A held face can lean too,
  like something that stands on a floor.
- **Drop test.** Choose *Drop* in the list at the top: how high it falls from and what it lands on. You get the safety factor, how high it takes,
  and how hard it is hit. It has a report as well.
- **Round and slanted parts are more exact.** A twisted rod used to show 20 to 90 % too much stress, now it is 5 to 20 %. So a study you had from
  before can show slightly other numbers.
- **Fixed:** the click after the first held face became a force. Now it is another held face, until you press Done.

### Parts that print the first time

The MAKE tab now helps you before you open the slicer. All of it is about the shape of the part, so it works with any printer.

- **Print check.** One list with everything that will go wrong: parts that stick out over nothing, long bridges, roofs of holes that sag, thin
  walls, parts that are too big or fall over, and parts that are drawn so tight that they don't go together. Each line has a number that you also
  see on the part. Click it and the view goes there. Most have a button that fixes it. Type in how big your printer is, once.
- **Cut in two with pegs.** For parts that are too big. The pegs line the halves up. They can be loose, fixed to one half, or only holes for a
  dowel or a piece of filament. It picks the longest side and the widest pegs that fit. The same settings are in *Split body*.
- **Make room for a part.** Cuts a body away round another one, with the same gap all round. Change either part later and the gap follows.
- **Fit test piece.** A pin and a plate with four holes, with 0.1 to 0.4 mm of room. Print it once to see which one your printer needs.
- **Holes:** a *nut pocket* with the sizes for M2 to M20, a *teardrop* or *flat* roof for holes that lie on their side, and a thin *layer to print
  on* for a counterbore or nut pocket that opens downwards.
- **Best way up** has its own button in MAKE.

Also:

- **Two splits in one design:** the half from the second one landed in the same body as the half from the first. It gets a body of its own now.

### Drawings a workshop can use

- **Holes say all about themselves.** Instead of only *Ø5.5*, a drawing now writes *4× Ø5.5 THRU* with the counterbore and its depth under it, *M8* with how
  deep, and countersinks with their angle. The program places the notes where there is room. **Hole note** (`N`) puts one on the hole you click.
- **Threads** are drawn the way drawings do it, with thin lines, and not as every single turn. **Middle lines** run through holes and round parts seen from the side.
- **Fits.** Choose *Fit* as the tolerance of a dimension, H7 or g6 or H7/g6, and the card says what it means in millimetres (ISO 286). Write the class alone,
  with its deviations, or with its limits.
- **A big title block** with company, logo, weight (worked out from the material), surface finish, checked by, approved by, revision, and up to eight boxes of your own.
- **Templates.** Save the look of a sheet under a name, use it on another one, or let every new drawing begin with it.
- **The hole table** says what each hole is, and can have one line for each kind instead of one for each hole.
- **Weld signs**, a second line in feature control frames, *all round* on signs, and ready-made notes such as *Break sharp edges*.
- `Tab` goes to the next box in the card, and a card that is taller than the window scrolls.
- **Fixed:** a round part with something against it could be written as Ø29.99 when it was Ø30.
- **Old drawings look exactly as before.** Turn the new things on in the sheet settings: *All about the holes*, *Middle lines* and *Threads*.

## v1.28.0

Z is up everywhere, a click picks the face or edge you point at, big designs rebuild much faster, and you can go back and change an early
step without the rest falling apart.
Tested automatically on Windows before it was published. Not tried by hand on a real PC yet.

**Worth knowing:** a click on the part now picks a face or an edge. Double-click for the whole body. What a Move called *Z distance* is now
*Y distance* with the other sign. Your old designs open exactly as they were.

### Z is up everywhere

Z points up in the whole program now, like in Fusion. Before, some tools called up Y and others called it Z.

- **Move, placing an inserted design, Split, Section and dragging parts** use the same X, Y and Z as patterns, construction axes and exported files.
- **Colours:** X is red, Y is green and Z is blue, on the ground, on the arrows and on the view cube. The cube has the letters too.
- **The stress study and its report** give places, directions and layers with Z up.
- **Your old designs open exactly as they were.** Only the names change: what a Move called *Z distance* is now *Y distance* with the other sign, and
  formulas follow along. A new design can still be opened in an older version.

Also:

- **Lists in dialogs** work from the keyboard: arrow keys, `Home` and `End` move, `Enter` picks.
- **`S` finds the sketch tools** when no sketch is open. Pick *Line* there, click a plane or a face, and draw.
- **Drawings saved as DXF** have real circles and arcs. Before, a hole was a ring of short lines.

### Built a mug, a pulley and a duct

Four new parts and an assembly, made with real clicks from the first sketch to the exported drawing. Everything that broke or annoyed on the
way is fixed.

#### Solids

- **Fillet and chamfer where round faces meet**, such as a handle on a mug.
- **Hole in a round face.** Click the side of a cylinder with `H`. You set where it sits around and along.
- **Shell** opens faces properly on parts that get narrower, such as a duct, and the walls of slanted faces have the right thickness.
- **Delete the cone of a countersunk hole** and a plain hole is left. Before, a film with no thickness stayed inside the part.
- **Counterbore and countersink** start out wider than the hole. If the hole outgrows them, the step turns yellow and says so.
- **Patterns** have **Flip direction**, and a cut pattern that misses the part turns yellow.

#### Section view

- The cut is a real face with an outline, and each body has its own shade. No more stripes where two bodies touch.

#### Joints

- **Click the edge of a hole or a duct** and the joint takes its middle.

#### Drawings

- **Hidden lines are cleaned up.** Thin walls gave bundles of dashes on top of each other. Now it is one line.
- **Every hole gets its centre mark**, also in a pattern and behind another part. Small dashed circles look round, on paper too.
- **Turning on the parts list** no longer shrinks the views when there is room for both.
- A component is called "plate" in the parts list, not "plate:1".

#### Small things

- Type the **radius** when you round a corner in a sketch, and click the outline of a face to use its edges.
- No perspective while you look straight at a side or a sketch.
- Double-click a number box to select all of it.
- A message never covers the number you are typing.

### Big designs are quicker

Tried on a radial engine, a watch and a turbofan with up to half a million triangles, one change at a time.

- **A change only works out what it touches.** The other parts of the design are taken as they were. A change that took half a second in the
  engine and the watch, and almost two seconds in the turbofan, takes about a tenth of that on average. The sizes and the messages come out the same.
- **Several cores work at the same time** on a design with many parts, so a big one is ready sooner after opening it too.
- **No hitch when the mouse comes back over the part** after a change: the faces to point at are kept as well.
- **Turning the view is lighter.** The graphics card draws the edges of the part now. They look the same.
- **Weight and volume of small parts far from the middle** had a small error, a few thousandths of a percent. That is gone.
- **A fillet beside a draft you delete or make smaller** kept the shape it had for the leaning side, until the file was opened again. It fits the
  straight side at once now.

### Change your mind

Go back and change an early sketch, a number or a parameter in a finished part, and the rest follows. This was tested by changing five
realistic parts 600 times at random and comparing each one with the same part made at that size from the start.

#### What used to go wrong

- **Fillets and chamfers jumped or vanished** after a press pull or a draft further up, or when an edge got longer. They stay on their edges.
- **A boss or a hole on a face that moved** could be left floating a hair above the part, or leave a thin film over the hole.
- **A sketch on top of an extrude lagged behind** when that extrude changed. It moves in the same rebuild.
- **Rounded corners could be taken away** without a complaint about the bevel that ran around them.
- **A fillet that is too big** could eat the whole part without a word. Now it says how much room there is.

#### When something really is gone

- **Yellow** in the timeline is a warning: the step is still built. **Red** is a problem: it is not. Point at the step to read what is wrong
  and what to do.
- Holes, mirrors, joints and extrudes to a face **stay where they last were** when their edge or face goes away, instead of dropping out.
- The texts say which step is the cause, such as "Body2 isn't there: Extrude3, which makes it, is switched off".
- You are told as soon as a change breaks a later step, whatever the reason.

#### The timeline

- **Drag a step** to another place. A line shows where it goes in, and if it can't go there you read why. A hole takes its sketch along.
- Moving a step that would break something else puts everything back, also what `Ctrl+Y` had.

Parts with gears and many picked edges rebuild faster. Models saved with v1.24 and v1.27 open the same as before.

### Your hands already know this

Things a Fusion user does without thinking, and that didn't work here.

`Del` on a picked face removes that face only. With the whole body picked it removes the body.

#### Pick first, then the tool

- **Click a face or an edge**, `Shift` adds more, and then `F`, `Q`, `E`, `H`, `K`, `Del`, Shell, Thicken and the construction planes use what you
  picked. The bottom line shows the area, length or radius.
- **Click a closed area of a sketch** in the model and press `E`. `Shift` adds more areas, and double-click opens the sketch.
- **The timeline lights up the step that made the face**, and a right-click on the face has "Edit" for that step and for its sketch.

#### Right-click

- **Repeat** the last tool is the first line, and the tools you used last are on top in `S`.
- While a dialog is open the menu has **OK** and **Cancel**. While you draw lines it has OK and Undo the last point.

#### In a sketch

- A new sketch starts with no tool on, so the first click doesn't draw a rectangle you never asked for.
- `Enter` puts the tool away. `Enter` once more finishes the sketch.
- **Offset, Mirror and Pattern without a selection** wait for you to click a shape. Mirror, Pattern and `X` take several shapes at once.
- `I` measures, and `Esc` brings you back to the sketch.

#### Keys, mouse and number boxes

- **Double-click the wheel** fits everything in the view.
- `Ctrl+B` builds everything again, `Ctrl+Alt+B` hides the browser, `Ctrl+Alt+P` opens the data panel.
- **Number and text boxes have a real cursor**: arrows, `Home`, `End`, `Del`, `Ctrl+X` and a click between two letters.
- `AltGr` on a Norwegian keyboard no longer sets off `Ctrl` shortcuts.

#### Fixed

- **Delete face** on a flat face that runs into a rounding tilted the face a little and said it was done. Now it says that it can't.
- In the orthographic view the ends of hidden lines no longer poke through the corners of the part.
- Hidden sketches no longer show up while you pick an area for Extrude, as long as there is one you can see.

### A tidier program

Every screen, window, menu and message gone through in the dark and the light theme, at 100 % and 150 % size. Same look, less mess.

**Windows for the tools**

- All boxes in a tool's window are equally wide and stand in one column. The lines between the rows are gone.
- The title says what the tool is, with the name of the step at the right: *EXTRUDE* and *Box*, not just *Box*.
- **Extrude** shows what you use every time. Twist, end size, grip, edges and shell are folded away under **More**, which opens by itself
  when one of them is in use.
- Fillet no longer greets you with a red error before you have clicked anything.
- `OK` or `Save` always stands left of `Cancel`, also in the questions the program asks.

**Small windows and big text**

- A tool's window that is taller than the screen now scrolls, and `OK` and `Cancel` stay in reach. Stress and Render scroll too.
- The toolbar always fits. When there is no room for every button, the last ones in the biggest groups are only in the group's list.
  Before, whole groups fell off the right edge.
- Long menus and the list of shortcuts (`F1`) fit the window instead of running out of it.

**Everything else**

- The section, overhang, thin wall and exploded view bars stand over the view buttons, not over in a corner.
- The status bar shows the shortcuts with the keys standing out, and never runs into the numbers at the right.
- Messages stand in the free part of the view and take two lines when they are long. They used to lie across the view cube.
- The marks for weak spots no longer lie on top of the stress window.
- Warnings in red and orange are easier to read in the dark theme. Small text has more air between the words.
- The numbers along the axes of a sketch no longer pile up in the distance.
- Version history is a small window when there are no versions to show.

## v1.27.0

`D` always starts a dimension, holes go in the middle of round edges by themselves, long parts fit on a drawing, and a pile of faults
found by building real parts is gone.
Tested automatically on Windows before it was published. Not tried by hand on a real PC yet.

**Worth knowing:** a circle drawn inside something you have already extruded no longer becomes a hole by itself. Press `E` and drag it
through. A design that uses the new hole, mirror or drawing options needs this version or newer to open correctly.

### Fixed by building real parts

A wall bracket, a box with a screwed-on lid, a knob with a thread, and an assembly of them, built from start to finish with real mouse
clicks. This is what got in the way.

**It was broken**

- **Rounding or bevelling an edge that is only a part of a circle** never worked: it always said that the radius was too big. Think of
  a grip cut into a knob, or half a round hole in the side of a plate.
- **Press pull on a flat top with rounded edges** took the roundings and the sides along, and failed. The flat face is a face of its own
  now.
- **"Lid and knob run into each other"** showed up for parts that only stood on each other. Faces that touch are no collision, however
  big they are.
- **A part with a leaning side and roundings became a black smear in a drawing.** The stray lines are gone.
- **A round hole measured in the middle of an arc** could land half a millimetre off when a flat side cut the arc short.
- **Draft and Press pull next to a countersunk hole** work.
- The grid no longer flickers on faces and on the bottom of the part.

**It did the wrong thing**

- **`F` and the Fillet, Chamfer and Shell buttons always let you click edges or faces**, also when a step is selected in the timeline.
- **Extrude: from Through all to To a face** kept cutting, into thin air. The operation follows the part again. A cut that doesn't meet the
  part says so.
- **The wheel zooms to the mouse**, a pan follows it exactly, and `Shift` + middle drag orbits.
- **Click a sketch that you can see**, and you get that one, not a hidden one in front of it.
- **Hidden bodies are still hidden** when you open the design again.

**It was missing**

- **Holes in the middle of something round.** Point at a round edge, and the hole goes in its middle and stays there when the round part moves.
  It works for posts under a lid too: that is how the screw holes in a lid end up over the holes in the box.
- **Mirror across the middle of the body, or across a face you click.** It follows when the size changes.
- **Patterns round a round edge you click, or along a straight one.**
- **Offset of an offset**, for the lip of a lid.
- **Right-click a flat face: Sketch on this face, Hole here.**
- Shapes that follow the part say so in the sketch, with **Break link** to let go, instead of a long list of numbers you can't use.

### More for drawings

The last things Fusion's drawings had and these didn't.

- **Break view** (`K`). A long, thin part no longer has to be tiny on the paper: click where the dull part begins and ends, and it is
  left out. The rest gets bigger, views in line break in the same place, and dimensions across it still show the real size.
- **Inches.** Sheet settings has mm, inches or both at once, `25 [.984]`, and how many decimals. The American papers ANSI A to D too.
- **Draw on the sheet.** Line (`L`), rectangle, circle and arc. Drawn on a view they follow the part and can have dimensions, beside the
  views they lie loose on the sheet.
- **Pictures.** Put a logo or a photo on the sheet, or drop the file on it. They come along in the PDF. A DXF gets an empty frame.
- **Dimension break.** Lines that cross get a gap, so it is clear which number belongs where.
- **Numbers that don't fit** between the arrows stand beside them, not on top of the lines.

No DWG files yet: the free libraries that write them don't fit in this program. Use DXF, which AutoCAD opens just as well.

### Sketch and extrude without the last gaps

What was still easier in Fusion when drawing and extruding.

**Constraints**

- **Rules are called constraints now**, as in Fusion: in the menus, the panel, the messages and the search. Searching for *rule* still finds
  them, and old files open as before.
- **All constraint icons are red**, and so are their marks in the sketch. Rest the mouse on an icon to read what it does and what to click.
  Rest it on a mark to see which constraint it is and what it holds together.
- **Pick first, then the tool** also works with one line: select it and choose Horizontal / vertical.

**Dimension with `D`, at any time**

- `D` did nothing in the middle of a line, and while a number box was open. Now it always starts a dimension. The lines drawn so far
  stay. The other tool letters work halfway through too.
- With a line or circle selected, `D` measures that one: just click where the number goes.
- After typing a number, `D` accepts it and starts the next dimension.
- A number placed close to an axis measured the angle to the axis. It doesn't any more.

**Sketching inside a part**

- **A sketch through the middle of a part has edges to hold on to.** The outline of the cut shows in blue, the mouse snaps to it, and what you
  draw there stays tied to the part. **Intersect** (in the CREATE list) puts it in the sketch.
- **A rectangle keeps its hold when you type only one side.** Snap the width to an edge, type the height, and the width still follows
  the part.

**Extrude**

- **Something new inside an extruded shape no longer cuts a hole in silence.** The part stays solid, and a message says how to make
  the hole. A copy of a hole that is there already still becomes a hole.
- **A line drawn across an extruded area** no longer breaks the extrude. Both halves are still in it.
- **Thin rings can be clicked without zooming in**, and the area under the mouse gets a bright outline.
- **The sketch shows through the part** the whole time you pick areas, not only when the mouse is right over one.
- **Hovering a round face lights up all of it**, not one flat strip.

**Tangent chain**

- Draft, Thicken, Press pull and Delete face can take all the faces that flow into each other in one click. It is on for Draft and
  Thicken, and a tick away in the other two. In Fillet and Chamfer it can be switched off, to take just one edge.

## v1.26.0

Drawings look and work like the ones in Fusion, five new tools work straight on faces, everyday modelling has fewer traps, and the
stress study takes several parts at once.
Tested automatically on Windows before it was published. Not tried by hand on a real PC yet.

### Less annoying every day

Found by building small parts with the mouse and keyboard the way you do it in Fusion, and writing down every time the program was
silent, did something else than expected, or needed one step too many.

**It did the wrong thing**

- **`2 cm` is 20 mm.** The box went red, but Enter used the 2 that was typed first, and the part became 2 mm. Now `cm`, `m`, `in` and
  `3/4"` work in every number box, and text that can't be used is refused with the reason.
- **Two blocks that don't touch are two bodies.** They became one body with a hole of air in between. A new extrude, revolve, loft,
  sweep or ready-made shape now picks its own operation, like in Fusion: free is **New body**, touching is **Join**, into the part is
  **Cut**. A circle on a face with -8 is a pocket straight away. Pick one yourself, and it stays.
- **Tools work on the body you selected.** Split, Scale, Shell, Pattern, Mirror, Press pull and Best way up took the last one you had
  worked on. Combine takes the two that are selected, and starts on **Join** instead of Cut.
- **Click a face, then type.** In Press pull, the numbers you typed after the click went nowhere. A click beside the part no longer takes the
  number box away in any tool.

**It was silent**

- **Ctrl+C, Ctrl+V and Ctrl+D on bodies** put a copy beside them, with arrows to move it. In a sketch they take all the shapes you
  have selected, not just one.
- **Undo and redo say what they did**, and **Delete** says what went along with it and which steps have a problem now. The sketch
  of a deleted extrude shows again.
- **Extrude tells you when the sketch isn't closed**, and how big the opening is.
- **Fillet and chamfer say how much there is room for** when the number is too big.
- **V with nothing selected** shows all hidden bodies again.

**It took too many steps**

- **Extrude takes a face of the part.** Press E, click the face, type.
- **L, R and C** start a sketch with that tool, also when no sketch is open.
- **Tab** goes to the next number box, Shift+Tab to the one before.
- **F2** renames the body or step you have selected. **Backspace** deletes, like Del.
- **Pattern** starts with room between the copies, instead of on top of each other.
- **Esc** closes the colours.

### Tools that work on faces

Five things Fusion has for everyday parts that were missing here. All of them are steps in the timeline and follow when an earlier size changes.

- **Delete face** takes holes, posts, pockets, roundings and bevels away and closes the part again. Click their faces, or right-click one
  and choose **Delete this face**. It works on parts from STL and STEP files too.
- **Press pull** (Q) takes curved faces and several faces at once. Pull the wall of a hole to change its size: the window shows the
  diameter before and after. A click on another face now adds it. Before, it replaced the one you had.
- **Draft** leans faces over by an angle, from a flat face where the part keeps its size.
- **Thicken** puts a plate of even thickness on faces, curved ones too: a new body, joined or cut.
- **Extrude** can go **to a face** you click, **through all**, or a different distance on each of **two sides**, and it can start at an
  **offset** from the sketch.
- **A cut from a sketch on a face goes into the part** by itself when you choose Cut. Before, it went out in the air until you flipped it.

Delete face, Draft and Thicken are under MODIFY. Limits: all faces of one step are on one body, a cut can only go to a flat face, and
faces that never meet when they are carried on can't be closed. The window says so.

A design that uses these needs this version or newer to open correctly.

### Drawings like in Fusion

The DRAWING workspace is built up again to look and work like the one in Fusion, with a lot more to put on the sheet.

- **The ribbon has the same groups as Fusion**: CREATE, MODIFY, GEOMETRY, DIMENSIONS, TEXT, SYMBOLS, TABLES, SHEET, EXPORT. The views are in a
  browser on the left, the sheets along the bottom, and what you click opens in a card on the right.
- **Base view** (V) puts any side of the part on the sheet, **Projected view** (J) makes the ones beside it, also at an angle. **Rotate** (R)
  turns a view.
- **Shaded views**, with or without hidden lines, in the colours of the bodies.
- **Several sheets** in one drawing. The PDF gets a page for each.
- **New dimensions:** ordinate (O), linear, aligned, angular, radius, baseline and chain. **Arrange** puts them in tidy rows.
- **Dimensions follow the part.** Before, one you had placed stayed behind when the part got a new size. When what it measured is gone, it
  turns red.
- **Centre lines, centre marks, a circle through a ring of holes, and edge extensions.**
- **Surface texture, feature control frames and datums.**
- **Hole table** (H), **revision history**, and **Align balloons**. The tables can be saved as CSV.
- **Paper up to A0**, landscape or portrait, with zone letters and numbers round the frame.

Missing from Fusion's drawings: a broken view, sketching on the sheet, a gap in a dimension line, pictures on the sheet, inches and DWG files.

### Stress testing several parts together

- **Several parts in one study.** Press **+ Part** in the stress panel and click the bodies, or **All**. Each part has its own material
  and gets its own safety factor. It works for stress, vibration, buckling and heat.
- **What the joints must carry.** You see the force through each joint, and how hard it is pulled apart, so you can compare it with your
  screws or glue. The report has a page about it.
- **Joined within** says how close parts must be to count as glued. A part that touches nothing is left out, and you are told how big the
  gap is.

Joined parts count as glued over the whole contact. Parts that only lean on or slide against each other are not worked out.

### Reports for every study, and colours in STEP files

- **Report** works for **Vibration**, **Buckling** and **Heat** too, not only Stress. Vibration shows the speeds to keep motors and fans
  away from, and a picture of every way the part shakes. Buckling says how big the load may get, and whether the part buckles before
  the plastic breaks. Heat shows how warm it gets outside and inside, the stress from it, and which materials stay hard.
- **STEP files with overriding colours no longer crash the program.** Many CAD programs write a face or a copy of a part with a
  colour of its own that way.
- **The right colours from STEP files.** A body gets the colour that covers most of it. Before, one small red face could turn the whole
  body red. Copies of the same part in an assembly keep a colour each.

Colours in saved STEP files read back correctly in OpenCASCADE, another CAD library. That Fusion shows them is not confirmed yet.

## v1.25.1

Delete works on whole bodies.
Tested automatically on Windows before it was published. Not tried by hand on a real PC yet.

- **Del deletes the body you clicked.** Nothing happened before, and the right-click menu had no **Delete** for an ordinary body. It
  becomes a step in the timeline (*Remove1*), so what was made from the body stays as it is. Ctrl+Z brings the body back, and so does
  deleting that step.
- **Del says so when nothing is selected**, and what to click.
- **Del works in number and text boxes**, like Backspace.

A design with a deleted body needs this version or newer to open correctly.

## v1.25.0

Sketches hold on to the part when it changes size, the Hole window makes real threads and several holes at once, and the stress study
can work out vibration, buckling, heat and lighter shapes.
Tested automatically on Windows before it was published. Not tried by hand on a real PC yet.

### Everyday parts without the annoyances

Three ordinary parts were built from nothing to a finished STL with the mouse and keyboard, the way you do it in Fusion: a sign holder
with screw holes, a box with a lid and a bracket with ribs. The first two also got a new size afterwards. What got in the way is fixed.

- **Sketches hold on to the part.** Draw onto an edge or a corner of the part, and what you drew follows when the part changes size.
  Before, a wall drawn along the back of a plate was left behind when the plate got deeper. **Project** (P) now takes single edges as
  well as faces, and what it brings in follows the part too.
- **Extrude and revolve take several areas.** Click more areas of the sketch while the window is open. Click one again to take it out.
- **New body** is a choice under **Operation**, next to Join and Cut, in extrude, revolve, loft and sweep.
- **The view turns for you.** Open a sketch, new or old, and you look straight at it. Finish it, and the view goes back to where it was.
- **Clicking a face of the part gives you that face**, also when one of the coloured planes is in front of it.
- **One area in the sketch? Then it is already picked** when you press E right after finishing the sketch. The same goes for the line of a rib.
- **Ribs fill the corner.** A rib with its line near the outside of the part went on the wrong side of the line. If you had pressed
  *Flip side* to put that right, press it once more.
- **Enter** exports in the export window. **Ctrl+A, Ctrl+C and Ctrl+V** work in number boxes. Before, Ctrl+A picked every shape in
  the sketch and threw away the number you were typing.

Three more parts showed the next round of annoyances: a box with rounded corners and a lid that clicks on, a clip for a pipe, and a
plate with threads and a cover that fits it. All three came out as closed STL files, and the box and the plate got new sizes afterwards.

- **Rounded corners can be drawn onto.** The edge of a rounded corner snaps, follows the part, and has a middle to put a circle in.
  **Project** on the rim of a box brings in the outside and the inside, so a lid drawn from it always fits. The opening of a threaded
  hole counts as a circle too.
- **Project takes a narrow face.** On a thin rim you always got one edge. Now you get the face, unless you are right on the edge.
- **Fillet and chamfer leave hidden edges alone.** They used to pick edges on the back of the part, through it. X-ray still takes all.
- **Extrude works on the part you drew on.** With several bodies it took the last one used, also when that one was hidden.
- **Mirror and Pattern ask what to copy.** Pick the whole part or one step, like a hole, in the window. Before, you had to cancel and
  select it in the timeline first.
- **Cuts along a rounded corner are clean.** They left thin slivers behind.
- **No false alarm while you type.** Typing 90 went by way of 9, and the program said that the part had lost its faces.
- **Home view (0)** shows the whole part, also when you had zoomed in.
- Sizes of circles inside each other no longer lie on top of each other.

### Threads and several holes in the Hole window

- **Real threads.** Pick a screw in the Hole window and choose **Threaded**: the hole gets a thread you can print and turn a real
  screw into. Pitch and room for the screw are filled in, and you can change both. Works with counterbore and countersink too.
- **Several holes in one step.** Set **Placement** to **Several holes** and click the face once for each. They share the same size,
  and each has its own distances from the edges. Click a dot to pick a hole, drag it to move it.
- **Several sketch circles.** With **At sketch circles** you click as many circles as you like, or press one button to take all of
  the same size.
- New screw sizes: M10, M12, M16 and M20.
- Holes in designs you have saved are not changed.
- **Fixed: left-handed threads.** The **Thread** tool made threads that wind the wrong way when the circle was on a face, so normal
  screws didn't fit. New threads always wind right. Threads in designs you have saved stay as they were: open one and press
  **Make it wind right** to change it.

### Vibration, buckling, heat and lighter shapes

The stress study can now answer more of the questions that the big professional programs answer. Choose in the list at the top of
the panel. All of it is checked against textbook answers.

- **Vibration:** the six slowest speeds where the part shakes by itself, in Hz and rpm, and how it moves. For motors and fans.
- **Buckling:** when thin parts that are pressed jump out to the side, which can happen long before the plastic breaks.
- **Heat:** faces with a temperature or a heater, air and cooling. Shows how warm the part gets, warns when the plastic goes soft,
  and counts the strain from the heat together with the loads.
- **Lighter shape:** takes away the material that does no work, down to the share you want to keep. **Use this shape** puts it on
  the part as a step in the timeline and tests it again.
- **Lasts:** how many times a load can come and go before the part cracks.
- **Trust it?** works the answer out again with smaller cubes and says if it changed.
- **More exact answers.** Thin parts that bend came out too stiff before, so the numbers for an old design can change a little.
- Not there yet: the PDF report is only for the ordinary stress study.

### Stress on a point

- **Loads and holds on a point.** Press **+ Force**, **+ Pressure**, **+ Twist** or **+ Held**, choose **Point** and click the exact
  place on the part. Before, a load always took the whole face.
- The point catches corners and the middle of a face when the mouse is close. Afterwards you can type X, Y and Z, and how wide the
  place is (5 mm to begin with).
- One load can have several points, and points and whole faces together. Click a point again to take it away.
- The points are saved with the design and named in the report.
- **+ Point**, which reads the stress in a place, is now called **Read a point**, so the two are not mixed up.

## v1.24.0

The stress study now understands 3D prints, with layers and infill, and makes a report of several pages. All icons are drawn again, one
Import button takes every kind of file, and the program keeps its own files out of your Downloads folder.
Tested automatically on Windows before it was published. Not tried by hand on a real PC yet: the file window that Import opens, and
moving the files from an older version.

### Stress study made for 3D prints

The stress study now knows that a print is made of layers and is not solid, and the report went from one page to a small booklet.

- **Layers count.** Choose which way they are stacked, and the study tells you when the layers would come apart before the plastic
  breaks. The report shows how strong the part would be printed the other ways.
- **Infill and wall thickness.** Type the same numbers as in your slicer. Weight, movement and stress follow.
- **Eleven materials** in place of four: ASA, PC, nylon, PLA and nylon with carbon fibre, resin and aluminium are new.
- **Can take** says how big each load may get before the safety factor is down to 2, and when the part gives way.
- **New ways to look at it:** *Movement*, *Layers*, *Cut open* through the weakest spot, and *Play*, which bends the part back and forth.
- **+ Point:** click places on the part to read the stress, movement or safety there. The points are saved with the design.
- **Forces in any direction:** choose *Own way* and type X, Y and Z. Directions are now a list to choose from.
- **The report** has the answer on page one, then the part from all sides and cut open, the weakest spots close up, what holds and
  what every load does on its own, and tables of print directions and materials.
- Studies you saved before keep their answers: layers are left out there until you choose a direction.
- Fixed: a click in an open drop-down list could also press the button or list under it.

### New icons

Every icon in the program is drawn again, in one style: light grey parts, light blue where the tool does something, and
no black edges.

- **All of them look like they belong together.** Parts are seen from the same side with the same light. In sketches the
  lines are thin and white with blue points, and the rules on CONSTRAIN are red, so you see at once what draws and what sets a rule.
- **Sharp at every size.** Icons are painted at exactly the size they have on your screen, also at 150 % and in the small menus.
- **The light theme has its own colours**, darker, so the icons don't fade into the background.
- *Cut* and *Sketch fillet* have icons of their own that show what they do.

### One Import button

- **Import** (`Ctrl+I`) is one button for every file the program can read. It has its own **INSERT** group on the SOLID tab, and is there
  while you sketch too. The kind of file decides what happens:
  - **STL, OBJ and STEP** become bodies in the design.
  - **SVG and DXF** become a sketch. You no longer have to open one first: click the plane or face the drawing should lie on.
  - **A design (.pcad)** comes in as a linked component.
- Dropping a file on the open design does the same.
- The old entries for mesh, STEP and SVG files at the bottom of CREATE and on the MAKE tab are gone. *Insert one of my designs*,
  *Lithophane*, *Canvas* and *Trace a picture* moved to the INSERT list.

### View cube

- **The names on the view cube are painted on its sides**, so TOP, FRONT and the others turn and lean with the cube.
- **Click its edges and corners** as well as its sides to look from there, or **drag the cube** to turn the view. The view now turns
  softly to the new side instead of jumping.
- **TOP and BOTTOM show the part square on the screen.** It used to stay at the angle you had.

### The program's files in their own folder

- **No more loose files next to the program.** Settings, theme, UI size, the recent list and autosave copies were put wherever the
  exe was, often in Downloads. They are now in `%LOCALAPPDATA%\ParametricCAD`, and *Settings > Files > Open the folder* shows them.
  Files from an older version are moved the first time you start this one: your settings stay, and so does unsaved work.
- **Exports go with the model.** STL, 3MF, STEP, DXF, PDF, pictures and stress reports are suggested in the folder the model is in
  (`Documents\ParametricCAD` if it isn't saved yet). Pick another folder and that is the suggestion from then on.

## v1.23.0

Holes, boxes and moving parts now work like in Fusion, with arrows to drag and numbers to type right where you work. New construction
planes, axes and points follow the part, and the program is the right size on screens where Windows is scaled up.
Tested on Windows before it was published.

### Hole, Box and Move like in Fusion

- **Hole** (`H`): click the face, and the hole is there, in red, before you say OK. Click one or two edges to measure from and type the
  distances, or drag the white dot. Drag the arrow for the depth. The drawing in the window shows the hole cut in half, and you type
  the sizes straight into it: diameter, depth, counterbore, countersink angle and drill point.
  - It keeps its distance to those edges when the part gets another size.
  - A hole with a depth has a pointed bottom like from a real drill (118°), or a flat one. Holes you made before stay as they are.
  - *At a sketch circle* works as before. With a circle selected, `H` goes straight there.
- **Box, Cylinder, Sphere, Torus and Tube** have their own window with the sizes that matter, and arrows on the part to drag. Put them on
  the ground, a face or a construction plane. A box grows from its middle or from a corner. Taper, rounded edges and shell are under *More*.
- **Move/Copy** (`M`): arrows shift, squares slide in a plane and rings turn, about all three axes at once. Click several bodies to
  move them together. *Point to point* takes a corner to another corner. Turn around the middle of the body, the origin or a
  point you click, and tick *Create copy* to leave the original where it is.
- **`Tab` goes to the next number** in every tool's window, `Shift+Tab` to the one before.
- **Undo while one of these windows is open** takes back the last step in it and leaves the window open. Cancel on a new box or other ready-made part removes it.

### Fixes from a test on Windows

- **Quick clicks and key presses always count.** A tap on the touchpad, or a click while the program was busy drawing, could
  get lost. Now every one is handled, in the right order and where the mouse was.
- **The program follows the size you have set in Windows** (Settings > Display > Scale). At 150 % the text, icons and
  panels, and the window it starts in, are now as big as in other programs. In a small window it shrinks a little so the whole ribbon fits.
- **The title bar has the program's colours**, dark in the dark theme.
- **STEP files:** a body is named after its component when it is only called "Body1", as in files from Fusion, and no two bodies
  get the same name. Saved files hold the colour of each face as well as of the body, with a name, so more programs show it.
- **Hover boxes on the ribbon** come after a second and under the ribbon, so they no longer hide the buttons beside the mouse.
- **Settings > Updates** shows all of what is new, and the wheel scrolls it. The part about a token is gone unless it is needed.
  A click on the version number at the top right goes there.
- **Edges of the part are smooth, even lines.** Round ones looked dashed.
- The file type in the Open window is no longer cut off, and the home screen doesn't show the same models twice.

### Construction planes, axes and points

- **New CONSTRUCT group on the SOLID tab**, the same tools as in Fusion:
  - *Planes:* at a distance from a face or another plane, at an angle through an edge, touching a round face, halfway between
    two faces, and through three points.
  - *Axes:* through a hole or post, through two points, and along an edge.
  - *Points:* on a corner, and in the middle of a round edge.
- **They follow the part.** Make the box taller and the plane on top of it goes along, with everything that is sketched on it.
  They are steps in the timeline, so you can edit, move, switch off and rename them like any other.
- **Use them where you need them:** sketch on a plane (select it and press `K`), mirror across it or split along it, and turn a
  revolve or a pattern round an axis. In those dialogs you can pick one from the list or click it in the view.
- They have a **Construction** folder in the browser, with an eye to hide each one. Right-click for the rest.
- When what one was made from is gone, it says so and stays where it was until you pick something else.
- Fixed: a sketch on a level plane could open with the view turned upside down.

## v1.22.0

Assemblies are much easier to build, sketching works more like Fusion, and parts can move to and from other CAD programs as
STEP files. Heavy steps no longer freeze the program, and the tool lists are tidier. Tested on Windows before it was published,
but STEP files have not been tried in Fusion itself yet.

### Easier assemblies

- **Insert your own models:** press Insert on the ASSEMBLE tab and pick one, or drag a model out of the data panel and drop
  it where it should stand. It shows where it will land while you drag.
- **An inserted model keeps its bodies apart**, with their names and colours. It is one component: a click takes all of it,
  and it moves in one piece. Assemblies can hold other assemblies.
- **Components have their own level in the browser,** with their bodies under them. Hide, rename, lock, insert another or
  open the original from the right-click menu. **Make component** puts bodies you drew here together.
- **Drag a part to move it.** Hold `Shift` for up and down, `Alt` for no snapping. Sides snap level with the parts next to
  it, and everything joined to it goes along. A part on a hinge, turn or slider joint moves the way the joint lets it.
- **Lock a component in place.** It can't be dragged, and in a joint the other part comes to it.
- **Joints show the part where it will go** before you click. They hold on to holes, corners and edge middles as well as the
  middle of a face: point at a bolt, then at a hole. New in the panel: flip, and an offset along the face.
- **Collision warning:** parts turn red when they run into each other while you drag, and a bar tells you afterwards.
  Ignore it for parts that should overlap, or switch it off on the ASSEMBLE tab.
- To pick other faces for a joint, press **Pick the faces again** in its panel. Clicking a third time no longer starts over.
- Designs with a component from an older version look the same as before. Insert the model again to get its bodies apart.

### Sketching like Fusion

- **Help while you draw.** The mouse snaps to ends, middles, centres, quarter points, crossings and anywhere on a line or
  circle. Dashed lines show which points you are in line with. Hold `Ctrl` to draw without any of it.
- **Rules come by themselves:** a line that is drawn flat, upright, square to, parallel with or tangent to another stays so,
  and a point put on something stays on it. A small yellow mark by the mouse shows which rule you get.
- **Dimensions like in Fusion:** click what to measure, move, click where the number goes, type. Where you put it decides
  between straight across, width and height, and which side of an angle. Sizes you type while drawing become dimensions too.
- **Drag a dimension's number** to move it, click it to change it, right-click it for more (radius or diameter, only show).
- **A dimension too many** doesn't break anything: it goes in brackets and only shows its measure. A value the sketch can't
  have is taken back, with a message.
- **Drag what you like:** a point, a whole line, the side of a rectangle or the edge of a circle. What is joined follows,
  dimensions hold, and the old shape stays as a shadow until you let go. Double-click a line to select all that is joined.
- **Clear marks** for the rules, on each line they are about. Point at one to see what it ties together, `Del` removes it.
- **Colours line by line:** blue can still move, white (dark in the light theme) is fully decided. The panel says how much is left.
- **More switches in the sketch panel:** draw construction lines, show construction lines, and Slice, which cuts the part at
  the sketch so you can see inside.
- **New tools:** rectangle by three points (at an angle), circle by two points, arc round a centre, and the rule Collinear.
- **Line tool:** press on the last point and pull for an arc that carries on smoothly. `Ctrl+Z` takes back one point.
- **Trim, extend and fillet keep the rules** of the lines they touch. A line that got another length loses its length dimension.
- **Changed:** `Esc` no longer leaves the sketch, it only steps back. `Enter` or the green tick finishes it. `Esc` in a
  menu closes just the menu.

### STEP files

Parts can now move between this program and **Fusion** (and FreeCAD, SolidWorks, Onshape...) as **STEP files**, both ways.

**Not tried in Fusion itself yet.** The files have only been checked with other tools so far, so look over a part the first
time you move it to or from Fusion, and say so if something looks wrong.

- **Save as STEP**: MAKE > OTHER CAD, the list under MAKE in the SOLID tab, or right-click a body. Pick the bodies
  first. Names and colours go along, sizes are in mm.
- The file holds **real surfaces, not triangles**. Flat faces, holes, cylinders, cones, balls and rounded rims are exact, so
  Fusion can measure a hole, put a sketch on a face or fillet an edge.
- **Open a STEP file** with `Ctrl+O`, by dropping it on the window, or with MAKE > OTHER CAD > Insert STEP. Every solid
  becomes a body, with its name, colour and place. Assemblies work, and inches are turned into mm.
- An opened part remembers its round faces, also after you cut it, scale it or save the design. Saved as STEP again, they
  are still round.

**What is approximated**, and the program says so when it happens:

- Inside this program an opened part is made of fine flat triangles (at most about 0.03 mm off).
- Splines, ellipses and letters are saved as smooth free curves that follow the part very closely.
- Threads, twists, coils and most lofts are saved as many small flat pieces. They look right, but Fusion can't treat them as
  one curved face, and a part with thousands of them is slow to work with there.
- A STEP file never holds the sketches and steps behind a part, so those don't come along either way.

### Tidier tool lists

- **The tools' drop-down lists are sorted.** Lines split them by what the tools are for, so in CREATE the holes and threads,
  the basic shapes, the ready-made parts and what you bring in from files each stand together. The icons are as small as
  the text, and the lists are shorter.

### No more freezing on heavy parts

- **Patterns are many times faster** when there are many copies: 200 copies of a detailed part take seconds, not minutes.
- **A shell, pattern or mirror that takes more than 30 seconds stops.** Before, a shell of a very detailed part could freeze
  the program for many minutes. The step stays in the timeline, marked as failed, and in the saved file.
- **Let it run to the end** on the right-click menu gives such a step the time it needs. That is saved with the design.
- **An export asks first** when a step that was stopped is missing from the part.

## v1.21.0

Your models now live in the program, with a home screen, projects and tabs, and it works and looks much more like Fusion.
Also new: drawings of assemblies, a better stress study, fillets and joints that follow the part when you change it,
and much faster large models. Tested on Windows before it was published.

### Home screen, projects and notes

Your models now live **in the program**: a home screen with pictures of all of them, projects that hold several
models and their documentation, and a `Ctrl+S` that just saves.

- **Ctrl+S saves at once.** The first time you give the model a name and pick a project. After that every `Ctrl+S`
  saves the newest version, with no window in the way. `Ctrl+Shift+S` saves a copy.
- **Home** (the house tab): the last models you worked on, your projects, and models without a project, all with
  pictures. Search, sort by date or name, show as pictures or a list. Double-click opens. Right-click to rename,
  move, copy, delete, see versions, or insert the model into the one you have open.
- **Projects.** Put models that belong together in a project. Drag a model onto a project to move it. Pick a model to
  see its size, bodies, joints and versions, and which notes mention it. Double-click an old version to open it.
- **Documentation** in every project: notes with headings, check lists, bold and italic, plus pictures, PDFs and other
  files (drop them on the page). A note can show a model or its drawing, always the newest version. Notes save by themselves.
- **Data panel** (the four squares top left, `Ctrl+P`): the models and documents of a project beside the 3D view.
- **Deleted** keeps what you delete until you restore it or remove it for good.
- The program asks before you lose unsaved work.
- Everything is ordinary files in `Documents\ParametricCAD`: a project is a folder, a note is a Markdown file.
  Files you already have somewhere else still open with `Ctrl+O`, and can be copied into the library with a right-click.
- Rather start with an empty design? **Settings > Files > Start with**.

### Several models in tabs

Have **several models open at once**, each in its own tab at the top.

- Opening a model, an example or a new design no longer closes the one you have open: it gets **its own tab**. Opening a
  model that is open already goes to its tab. A file dropped on the window opens in a tab too, also several at once.
- Every tab keeps its **own undo list, view, workspace** (design, drawing or render), hidden bodies, section view and
  the sketch you were in the middle of. Going back to a tab is instant.
- `Ctrl+Tab` and `Ctrl+Shift+Tab` go through the tabs, `Ctrl+W` or a middle click closes one. Drag a tab to move it.
  Right-click for save, show in Explorer and close the others. With more tabs than fit, the arrow at the end lists them all.
- An orange square on a tab means **not saved**. Closing it asks about that model, and closing the program asks about each
  model with unsaved work. Cancel at any point and nothing is lost.
- **Autosave** keeps a copy of every tab with unsaved work, and brings them all back after a crash.
- Change a part in one tab and press `Ctrl+S`: an assembly in another tab that uses it is up to date when you go back to it.

### Works and looks more like Fusion

Built from recordings of Fusion in use.

- **Numbers where you look:** while you drag an extrude, press pull or fillet, its size sits in a box beside the arrow.
  Type there or in the panel, it is the same number.
- **Fillet and chamfer have an arrow** to drag, at the edge you picked last.
- **Drawing in a sketch:** the sizes sit beside the shape instead of at the bottom of the window. A line now has an angle
  too: type the length, `Tab`, the angle, `Enter`.
- **Editing an earlier step shows the part as it was then.** Later steps are grey in the timeline and come back when you
  press OK. An export or a motion study always uses the whole part.
- **Point at a step in the timeline** and the faces it made turn blue. **Point at a body in the browser** and it lights up,
  also when it is hidden (then you can see through it).
- **New look, closer to Fusion:** blue-grey colours, dialogs at the right edge with drop-down lists, OK and Cancel side by
  side, eyes in the browser, and the X, Y and Z axes on the view cube. The light theme keeps its colours.
- **Sketch panel with switches** for the grid, snapping to it, closed areas in blue, points, dimensions and constraints.
  Dimensions are green lines with arrows, and there are numbers along the axes.
- **The grid** can be switched off in sketches too, in the sketch panel or with the grid button under the view.
- **Shortcut keys are Fusion's:** `F` fillet, `M` move, `I` measure, `J` joint, `A` colour, `V` hide or show, `S` search at
  the mouse, `F6` fit. In a sketch: `D` dimension, `F` fillet, `T` trim, `O` offset, `P` project. The tools that lost their
  key have it with `Shift`: revolve `Shift+V`, pattern `Shift+A`, mirror `Shift+I`, slot `Shift+O`, polygon `Shift+P`, text
  `Shift+T`. `F1` shows them all.
- **What is selected** is written at the bottom right of the view, with its length, area or volume.
- **Right-click a step in the timeline** to edit its sketch or roll the timeline back to it.
- **OK is grey** while the size is 0 or nothing is picked, and says what is missing when you point at it.

### Drawings of assemblies

The DRAWING workspace now handles designs with many parts and parts you have to look inside.

- **Parts list** (`P`): a table over the title block with item number, quantity, name and material. Equal bodies share a
  line and are counted, also when they are turned; mirrored ones are not mixed up. Click a line to change its name or material.
- **Balloons:** every item gets its number beside the isometric view. Drag them where you want, or place one yourself
  on a part in any view (`B`).
- **Exploded isometric view:** pulls the bodies apart so all of them can be seen.
- **Section views** (`C`): click two points in a view and the part is cut open along that line, with hatching (different
  for each body), arrows and letters. The side you put it on decides which way it looks. Drag the line to cut somewhere else.
- **Detail views** (`M`): a small area drawn bigger, also of a section.
- **Tolerances:** pick a dimension and choose ±, upper and lower, or limits. Works on the automatic dimensions too, and they
  keep following the part. A general tolerance (ISO 2768 f, m, c or v) goes in the title block.
- **Notes** (`T`): text with an arrow, or loose on the sheet. Dimensions can have a line of text under them.
- Automatic dimensions can be dragged and hidden one by one.
- All of it is in the PDF and the DXF (hatching and balloons have their own DXF layers) and is saved with the design.

### Better stress study

The stress study now handles real cases, and **remembers its setup**.

- **Saved in the design:** what is held and what pushes comes back when you open the model, follows the part when it
  changes, and can be undone with `Ctrl+Z`. If a face disappears, the study says which one instead of guessing.
- **Several loads at once:** force, **pressure**, **twist** and the part's **own weight**, each with its own size and direction.
- **Several held faces:** *Fixed*, or *Slides* (held square to the face, free along it; a pin or bearing in a round hole).
- **The weakest spot** is labelled in the view with its safety factor, and the panel says which load causes it. Buttons
  1, 2 and 3 turn the view to the weakest spots.
- **Safety view:** colours by safety factor, so red always means it breaks. The colour map is also much finer.
- **Report as PDF:** one page with the answer, pictures, loads and weakest spots.
- A part that can still slide away or turn is now refused with a message, instead of giving a wrong answer.

### Features that follow the part

Change an early sketch or size, and everything you built on it later finds its place again.

- **Fillets and chamfers follow.** A rounded edge stays rounded when the box gets longer, the hole gets bigger or the
  plate gets thicker. Before this, a fillet stayed where the edge used to be.
- **The right face, not just the nearest.** Joints, sketches on faces, press pull, shells and lay flat now remember which
  feature made the face and which sketch line it stands on. A sketch also turns along when its face starts to lean, and
  a hinge line stays on its edge.
- **You see what broke.** When a face or edge is really gone, that feature gets a red warning sign in the timeline and
  says why ("BigHole is switched off"). The rest of the part is still built. Turn the feature on again and it heals itself.
- **Pick again.** Right-click the feature: **Pick its edges again**, or **Pick a new face** for a sketch. What is lost is
  shown in red where it last was. Sketches also have **Place on another face**, at any time.
- Old files open as before and get the same help from then on.

### Faster with large models, and bug fixes

**Faster**

- **Changing a large model:** only what comes after your change is built again. A plate with 256 holes went from almost a
  minute to about half a second, the gearbox example from 0.34 s to 0.08 s.
- **Pointing and clicking** in large models no longer lags. Finding the shape under the mouse in a sketch with 325 shapes
  went from 3.9 s to under 0.1 s per picture, and measuring is about four times as quick.
- **The Shell tool** uses all processor cores and takes a second or so where it could freeze the program for a minute.
- When a design is slow to build, it waits for a pause in your typing instead of building for every digit.

**Fixed**

- The program **froze for good** when a dashed (construction) line ran far out of the picture.
- **Cancel** and `Esc` in a dialog now put everything back, also after dragging an arrow, and leave no empty undo steps.
  Undo, redo and delete keep the marker in the timeline where it was.
- **Crash recovery** also works when you start by double-clicking a file, and two running copies leave each other's
  recovery files alone. The list of recent files is not lost any more.
- **Hidden bodies**, and what a section view has cut away, can't be clicked or measured by accident.
- **File windows on Windows:** names with æ, ø, å and other letters, long paths, and names with a dot in them ("part v1.2")
  work, and the program asks before it writes over a file.
- **Drop an STL or OBJ** on the open design to put it in as a body, or an SVG or DXF on an open sketch.
- **Export:** bodies with the same name no longer write over each other's STL file, and a file that can't be written is reported.
- A design file with a broken number or name in it opens with the rest intact. Numbers too big to be real are refused.
- The motion check leaves out joints that are switched off, and section views follow parts that have moved.
- Keyboard shortcuts no longer reach the design behind the export window.

### Grey tools tell you why

- **Point at a grey icon** and it says why it can't be used now, and what to do about it ("Needs a part. Draw a sketch
  and extrude it first."). It works on the toolbar, in the drop-down and right-click menus, on undo and redo, in the
  timeline and in the command search.
- **The icon you point at has an outline:** blue when you can use it, grey when you can't.
- **Fixed:** the command search could go on refusing a tool, like Stress, after the part it needed was made. It also did
  nothing when you picked a tool from the SHEET METAL tab while another tab was open.
- **Fixed:** Delete on the sketch toolbar was grey when a sketch rule was selected, though the `Del` key worked.

### Clearer browser tree

- **The browser shows what belongs to what.** Everything under a folder now starts further right than the folder itself,
  one step for each level, so sketches, bodies and joints no longer line up with their own heading.

### Updates and licences

- **Updates need no GitHub token any more**, since the project is public. An old or expired token in Settings no longer stops
  the update check.
- Licence texts for the libraries and fonts are in `THIRD-PARTY-NOTICES.txt`, next to the program on the release page.

## v1.20.0

A big one: a new flat look, a real sketch solver, stress study, a render workspace, linked components, variants and command search with an undo list. Also tested on Windows before it was published.

### New look: flatter, icon-only toolbar

The whole program has a new look: flat, dark blue-grey, square corners and **only icons on the tool buttons**.

- **New icons.** Every tool is a small filled drawing of what it does, in grey and blue with orange marks. Tools that
  used to share an icon (box, cylinder, sphere, bolt, nut, gear...) now each have their own.
- **Names are in the tooltips.** Hold the mouse over a button for its name, its key and what it does. The lists under
  the group names (CREATE, MODIFY...) still show icon and name, and `Ctrl+K` searches by name.
- **More room for the part.** The 3D view goes all the way to the left edge. The browser floats over it, with
  light bulbs to show and hide things, and you can click the part between the rows.
- **Toolbar** is lower, and the tabs have a blue line under the open one. In small windows the buttons move closer.
- **Timeline** icons stand on a track. The part's size and triangle count are in the status bar at the bottom.
- **Light theme** (half-moon button, top right) has the same flat look.
- New typeface: IBM Plex Sans Condensed. Text you put on parts still uses Inter, so your designs don't change.

### Sketch solver

Sketches now work like in real CAD: rules between shapes, dimensions that drive the geometry, and a colour that
tells you when a sketch is fully defined.

- **New CONSTRAIN group** on the SKETCH tab. **Dimension** (`B`) plus small buttons for **Coincident**,
  **Horizontal / vertical**, **Tangent**, **Equal**, **Parallel**, **Perpendicular**, **Concentric** and
  **Midpoint**. **Symmetric** and **Fix** are in the group's list.
- **Rules work between different shapes**, not only inside one line shape: join the end of a line to a circle,
  make a line touch an arc, keep two holes the same size, put a point on the X axis, and so on. The origin and the
  red and green axes can be clicked too.
- **Dimensions drive the sketch.** Click a line for its length, a circle for its diameter, two points or a point
  and a line for a distance, two lines for the angle (or the distance between them if they are parallel). Type
  the number and the sketch changes to match. Formulas and parameters work (`width / 2`), so a parameter can
  resize a whole sketch.
- **Fully constrained shapes turn white** (black in the light theme). The panel says how many degrees of freedom
  are left, like "3 degrees of freedom left", or "Fully constrained".
- **Drag a point and everything follows the rules:** a line hinged on the origin with a fixed length swings
  round, joined corners stay joined.
- **Corners you snap together while drawing are joined automatically** (a rectangle drawn from the origin stays on
  the origin, a line drawn from the end of another stays attached).
- **Rule marks in the sketch** (H, V, //, T, =...) and dimension numbers. Click one to select it (its geometry
  lights up), `Del` removes it; click a dimension number to type a new value. The panel lists every rule with its
  value and an x to delete it.
- A rule that would fight the rules already there is not added (you get a message instead).
- **New example: "L plate held by sketch rules"** (Examples menu): change `length`, `arm` or `hole` in the
  parameters and the whole plate, holes included, follows.
- The old X/Y position dimension is still there: CONSTRAIN list > *Position*. *Import* and *Project* moved into the
  CREATE list so the ribbon still fits on a 1280 pixel wide screen.

### Stress study

Will the part hold? **SIMULATE > Stress** works it out.

- **Pick the faces that are held still** (screwed or glued down) and **the faces a force pushes on**. One click picks
  a whole face, also a curved one like the inside of a hole. Click a picked face again to take it away.
- **Force** in newtons (the panel shows it in kg too), pointing into the face, out of it, down, up, along X or along Z.
- **Material:** PLA, PETG, ABS or steel.
- The part turns into a **colour map** from blue to red, with the highest stress marked, and the panel shows the
  **safety factor** (green: holds, orange: close, red: breaks), the highest stress and how far the part moves.
- **Show bent shape** draws the part bent the way the force bends it (made bigger so you can see it).
- It runs in the background (a progress bar, Stop button) and changing the force updates the numbers at once.
- Behind it: linear finite elements on small cubes, checked against the textbook answer for a beam
  (within 5%). Printed parts are weaker across their layers, so keep a safety factor of 2 or more.

### Render workspace

A new **RENDER** workspace (workspace menu top left, or **Render** on the MAKE tab) makes pictures of your part
that look like the real thing.

- **Material library.** Click a body, then a material: glossy or matte plastic, PLA print (you can see the
  0.2 mm layer lines), rubber, car paint, white ceramic, brushed, polished or anodised aluminium, steel, chrome,
  gold, copper, brass, oak (with grain) and glass. Plastics and paint use the body's own colour.
  With no body picked the material goes on every body.
- **Light.** Studio, Outdoor (blue sky and sun), Dark studio and White. The light shows up in shiny surfaces.
  Sliders turn the light, raise it and make the shadows harder or softer; Brightness for the rest.
- **Floor.** Catches the shadow, gets a soft dark patch where the part stands, and can reflect the part
  (Soft or Mirror). Turn it off for a part floating in the environment.
- **In-canvas render.** While nothing moves the view keeps getting smoother: softer shadows and clean edges.
  Switch it off with **Refine** for the fastest view.
- **Render PNG** (`R`): 1280x720 up to 3840x2160 (4K), or twice the size of the view; Draft, Good or Best quality.
- Materials and the scene are saved in the design (old versions of the program just ignore them).

### Linked components

- **Linked components.** Insert another design (.pcad) into this one as a body: ASSEMBLE tab, *Component*
  (or SOLID, CREATE list, *Insert design*). It stays linked: change and save the other design and the copy here
  updates by itself, also while both are open. Use it for a bolt, a bracket or a motor mount that turns up in
  several designs.
- Components can hold components. A design that would hold itself is refused instead of hanging.
- The link is kept as a path relative to your design, so moving the whole folder (or sending it to someone) keeps
  it working. If the file is gone, the last copy stays and the panel says so.
- Click the component in the timeline for *Update now*, *Open that design* and *Unlink (keep a copy)*. Move it
  with Move or snap it with a joint like any other body.
- For now the component comes in as one body in one colour, even if its design has several bodies.

### Variants (design table)

- **Variants (design table).** In the Parameters panel, *Save values as new variant* stores the current
  parameter values under a name (S, M, L... click the name to change it). Change the values, save again, and
  you have a family of sizes of the same part. *Use* switches between them with one click and the part rebuilds.
- *Export STL of every variant* writes one STL per variant in one go (`part_S.stl`, `part_M.stl`, ...).
- The variant you are on is marked. Change a value by hand and *Update S with these values* stores it.
- Hover *Use* to see what a variant sets. Variants are saved in the design. Renaming a parameter keeps its
  values in every variant (and in sketch dimensions, which forgot to follow before).
- The example *L plate held by sketch rules* now comes in S, M and L.

### Command search, undo list

- **Search commands.** Press `Ctrl+K` (or `S` when no sketch is open), or click the magnifier in the top bar, and
  type part of a tool's name: *fillet*, *hinge*, *section*, *stl*... The list shows every tool that matches,
  which tab it is on and its shortcut. `Enter` or a click runs it (it switches to the right tab for you).
  Tools that can't be used right now are greyed out. In a sketch it finds the sketch tools.
- **Undo list.** The small arrow next to Undo shows the last 20 changes by name ("Edit Sketch1", "Add Fillet2",
  "Colours", "Parameters"...). Pick one to undo it and everything after it in one go; `Ctrl+Y` brings them back.

### Tested on Windows

- Every release is now tested on a real Windows PC before it is published: the self-check runs there, and the
  program has to open, build an example and save a screenshot. Crashes that only happen on Windows are caught
  before you download.
- `ParametricCAD.exe --check > out.txt` now writes the self-check results to the file instead of the console.

## v1.19.0

A new **SHEET METAL** tab for bent parts made from flat sheet.

- **Sheet** turns a closed sketch shape into a flat plate, with its own thickness, inside bend radius and K-factor.
- **Flange** bends a strip up (or down) from an edge you click, at any angle up to 180°. Flanges can go on the tips of
  other flanges, for lips and channels.
- **Bend** folds the sheet along a line drawn across it in a sketch.
- **Unfold / Refold** shows the flat pattern, exactly the size to cut.
- **Flat DXF** saves the flat pattern for a laser cutter: outline on layer CUT, bend lines with direction, angle and
  radius on layer BEND.
- Two new examples: a mounting bracket and a Z bracket (Examples on the SHEET METAL tab).

## v1.18.1

- Dragging a slider in the motion study (or using any panel over the 3D view) no longer starts a box
  selection.

## v1.18.0

Joints, hinges and the motion study are easy to find now, and selecting things works like in other CAD programs.

- **More tabs.** Next to **SOLID**: **ASSEMBLE** (joints, print-in-place parts, move/combine bodies, exploded view),
  **SIMULATE** (motion study, Play, Gravity, Reset, Contact, collisions), **INSPECT** (measure, section, X-ray,
  overhang, thin walls) and **MAKE** (STL, 3MF, print layout, pictures, drawing).
- **Joints in their own group.** **JOINTS** on the SOLID tab has **Joint**, **Hinge** and **Motion** (Turn and
  Slider are in its drop-down list); the ASSEMBLE and SIMULATE tabs have all four as buttons. Hinge, Turn and Slider
  start a joint with that motion already set, and the dialog walks you through the clicks.
- **"As built" joints.** New *Placing: As built* in the joint dialog: the part stays where you modelled it and the
  joint only says how it moves. Handy when the parts are already in place.
- **The print-in-place hinge now moves.** Its leaves come with a hinge joint, so it opens in the motion study.
- **How to simulate.** The motion study opens from SIMULATE, from JOINTS, from the browser and from the right-click
  menu. With nothing that moves yet it explains the three steps and has buttons for them (or opens the robot arm).
- **Version next to the name** at the top right (and in the window title), so you can see which one you run.
- **Click bodies in the 3D view** to select them (bright blue, with blue edges); `Shift`/`Ctrl`-click adds more.
  `Esc` clears, `Ctrl+A` selects all.
- **Drag a box** over empty space to select several things: left to right picks what is completely inside, right to
  left also what it only touches. Works for bodies, and for shapes in a sketch (then `Del` deletes them all and
  dragging one moves them all).
- **Right-click menu** in the 3D view, the browser and the timeline: hide, show only, export the selected bodies,
  colour, add a hinge/turn/slider, edit, switch off, duplicate, delete, play a joint, view options...
- **Model browser** lists the **Joints** (with what kind they are, tick box to switch one off) and the **Motion**
  study with where every joint stands. Folders fold away (Origin and long sketch lists start folded) and the tree
  scrolls when it gets long.
- **Export picks the bodies first.** STL and 3MF (and `Ctrl+E`) open a window: tick the bodies to export (the
  selected ones are ticked), then one STL, one STL per body, or laid out side by side for printing.
- **New examples, the small ones are gone from the menu:** *Robot arm* (four turn joints in a chain),
  *Gear train with crank* (one driven joint, three linked gears), *Cabinet* (drawer slider, two door hinges and a
  latch that turns on a door) and *Tower crane* (slewing tower, tipping jib, trolley on a slider). The showcase
  gearbox and rocket, the bolt and nut and the print-in-place hinge stay.

## v1.17.0

- **Technical drawings.** New **DRAWING** workspace (workspace menu, top left): the part on a paper sheet (A4, A3, A2)
  with front, top and side views lined up (1st angle ISO or 3rd angle US), an isometric view, dashed hidden
  lines, centre marks on holes and a title block (title, part number, material, drawn by, date, scale). The scale
  is picked to fit or set by hand.
- **Dimensions on the drawing.** Overall sizes and hole diameters (`4× Ø6`) are added by themselves. Add your own with
  **Dimension** (`D`): click two corners, then where it goes; click a circle for its diameter. Add text before or after
  the number (`2×`, ` H7`, ` ±0.1`), drag to move, `Del` to delete. Views can be dragged too.
- **Export PDF and DXF.** The PDF prints at the paper size with real line widths; the DXF is in mm with layers for
  visible, hidden and centre lines, dimensions and text, for other CAD programs or a laser cutter.
- The drawing is saved in the design and follows every change to the part.

## v1.16.0

- **Updates by itself.** On start the program looks on GitHub for a newer release. When there is one, a blue
  **Update** button shows at the top right: click it, wait for the download and press **Restart now**. The open
  design comes back after the restart (you're asked to save first). Also in the new **Settings > Updates** tab:
  which version you have, *Check now*, switch the check at start on or off, and what's new in the next version.
  While the repository is private, paste a read-only GitHub token there once (see the README).
  This version still has to be downloaded by hand; the ones after it come by themselves.

## v1.15.0

Things can move now, every save is kept as a version, and the program has a logo.
(v1.14.0 was never released on its own, so its version history is in here too.)

### Motion: hinges, gravity and contact
- **Hinges.** A joint's Motion can now be **Hinge**: after clicking the two faces, click an edge of the
  body it sits on and the part swings about that edge, like a box lid or a door. **Open** sets how far
  it stands open in the model (and in STL/3MF exports); From/To set how far it can swing.
- **Motion study** (new *Motion* button in MODIFY). One slider per moving joint to move it by hand,
  **Play** to swing everything back and forth, and **Gravity**: let go and hinged parts fall, swing,
  bounce a little and settle, with real weight and inertia from their shape. Speed 1/4x to 2x.
- **Contact.** With *Contact* on, moving parts stop where they touch another body instead of passing
  through it. The part of a slider it can't reach is red.
- **Parts ride along.** A part jointed onto a moving part moves with it: a knob on a lid swings with
  the lid and can still turn on its own.
- **Motion links.** *Driven by* in the joint dialog makes one joint follow another with a ratio
  (2 = twice as far, -1 = the other way), for gears or doors that open together.
- Five new examples (Examples menu) to try it on: **Hinged box** (lid on a hinge, knob riding along),
  **Laptop** (screen on a hinge: Gravity drops it back to its stop), **Pendulum** (lift it and let go: it
  swings and slowly settles), **Drawer in a cabinet** (slides out, stops at the back wall) and **Gears
  turning together** (the small gear is linked to the big one, ratio -2).
- Fixed: a joint onto a ring-shaped face (like the rim of an open box) could land on the wrong face.

### Version history and branches (from v1.14.0)
- Every save (Ctrl+S) is also kept as a *version*. Click the clock at the top right (or **Ctrl+H**) to see them
  all with what changed, give one a name, or open an old one again. Nothing is thrown away.
- **Branches**: try an idea on its own branch without touching *main*, and switch back with one click.
- Kept in a folder next to the design (`MyPart.pcad-history`). All the details are in CHANGELOG.md under v1.14.0.

### Also new
- **A logo**: the letter P drawn as a sketch profile, on the exe, the window and the app bar.
- **Two new showcase examples** in Examples: a *gearbox* (filleted base with counterbored screw holes and
  engraved lettering, meshing gears on bosses, a knurled knob, a threaded stud with a nut: five coloured bodies)
  and a *rocket* (turned body with an arc nose cone, four fins in a circular pattern, lettering and portholes
  bent round the tube).
- Several examples now have colours (gears, bolt and nut, coin, vase, hinge, Voronoi panel and more).
- New README pictures made from these examples.
- For screenshots: `--camera yaw pitch zoom` and `--section-at axis offset`.
- Fixed: a rare crash when a version-history file on disk was damaged (it is now checked before it is unpacked).

## v1.14.0

_Not released on its own: these changes came out in v1.15.0._

- **Version history, like git.** Every time you save (Ctrl+S), the design is also kept as a *version*. Click the
  clock at the top right (or press **Ctrl+H**) to see them all, newest first: number, your description, what
  changed ("changed Extrude1, added Fillet2") and when.
  - Type a description and press Enter (or **Save version**) to save a version with a name, like "Thicker base plate".
  - Pick an old version and click **Open this version** to bring it back. Nothing is thrown away: save it and it
    becomes the newest version, or press Ctrl+Z to go back to what you had.
- **Branches.** Want to try an idea without wrecking the design? **New branch...**, give it a name like
  "lighter version", and keep working. Versions you save go on that branch; *main* stays as it was. Click a
  branch in the list to switch: the design jumps to the newest version on that branch (unsaved work is saved as
  a version first, so nothing is lost). Hover a branch and click x to delete it. **New branch from here**
  starts a branch from any old version.
- The history is kept in a folder next to the design: `MyPart.pcad` gets `MyPart.pcad-history`. Keep them
  together when you move or copy the design. Versions are compressed, and saving without changes doesn't make a
  new one.
- Don't want a version on every save? *Settings > Files > Versions: Only by hand.*
- Built so a cloud version can come later (sync and share designs): see `docs/version-history.md`.

## v1.13.0

- **Settings window.** Click the gear at the top right (next to "AA"), or press **Ctrl + ,**. Four tabs:
  - *Appearance*: theme (dark / light), UI size, fullscreen.
  - *View & mouse*: grid and edges on or off, perspective or orthographic camera, orbit speed
    (slow / normal / fast) and which way the mouse wheel zooms.
  - *Files*: autosave every 1, 2, 5 or 10 minutes, or off; show or hide the start panel on an empty
    design; clear the recent files list.
  - *3D printing*: the material and infill used for the weight guess in Properties.
- Everything works straight away and is remembered (in `settings.txt` next to the program). The grid,
  edges and orthographic buttons under the 3D view, and the material/infill in Properties, are
  remembered too now. **Reset to defaults** puts everything back. Esc or Enter closes the window.

## v1.12.1

- **"Save changes before closing?" no longer hides behind the program** (issue #2). The question, the
  "bring back unsaved work" question and the Open/Save file windows now belong to the program window, so
  clicking the program while one is open brings the question to the front instead of hiding it.

## v1.12.0

- **The UI no longer gets tiny in fullscreen.** Toolbar, browser, panels, text and icons now scale with
  the screen. The program follows the Windows display scale (125 %, 150 %, ...) and grows a bit more when
  the window is big, for example fullscreen on a 1440p or 4K monitor. Text is redrawn sharper at bigger
  sizes, and the 3D view still uses every pixel of the screen.
- **UI size button** (the small "AA" at the top right, next to the theme switch): *Automatic* or a fixed
  100 % to 250 %. Your choice is remembered (in `uisize.txt` next to the program).
  Shortcuts: **Ctrl +** bigger, **Ctrl -** smaller, **Ctrl 0** back to automatic.
- **F11** switches fullscreen on and off (also in the UI size menu).
- On a high-DPI screen the window now opens at a sensible size, and it can't be made so small that the
  toolbar no longer fits. If you pick a size that is too big for the window, it shrinks to fit.

## v1.11.0

- **Drag arrow for Press pull** too: after clicking a face with Press pull (Q), grab the blue arrow on it
  and drag the face out or in, with the distance shown next to it. Same steps as the extrude arrow
  (0.5 mm, Shift for 0.1 mm).

## v1.10.0

- **Wall round an open line**: select an open line, arc chain or spline and press Offset (G). Instead of
  refusing, it now makes a closed wall of that thickness centred on the line, flat at the ends and round
  at the bends, and turns the line into a construction guide. Change *Wall thickness* any time; the wall
  follows the line when you edit it. Draw a path, give it 2 mm, extrude: instant ribs, walls and clips.

## v1.9.0

- **Best way up** (button in the Overhang bar, INSPECT > Overhang): tries every big flat face and the six
  sides face down, and turns the body the way that needs the least support (and rests most on the bed).
  It adds a normal *Lay flat* step called "Best way up", so undo or delete it to turn the part back.

## v1.8.0

- **Exploded view** (new button in the bottom view bar): pushes the bodies apart from the middle so you
  can see how a box and lid, a hinge, or a bolt and nut fit together. Slide to set how far. It is view
  only: nothing in the design moves, and pictures/GIFs taken meanwhile show it exploded.

## v1.7.0

- **Trace a picture into outlines** (SKETCH, Import drop-down): pick a PNG/JPG of a logo, a drawing or a
  silhouette and its dark parts become closed outlines in the open sketch, 50 mm wide and centred.
  Transparent areas count as light, the light/dark split is picked from the picture itself, and outlines
  inside outlines become holes when you extrude. Scale them afterwards with Select + Scale.

## v1.6.0

- **Drag arrow for extrudes**: while an extrude's dialog is open, a blue arrow sits on its end. Grab it
  and drag to make the extrude longer or shorter, watching the part change as you go. Steps of 0.5 mm,
  hold Shift for 0.1 mm. Typing a number still works too; dragging replaces a formula with a plain number.

## v1.5.0

- **Hull** in Combine: wraps one tight skin round two bodies, like shrink-wrap. Two round bosses become a
  smooth link or strap, a small and a big cylinder a tapered arm, a ball and a disc a cone. Pick it as the
  fourth *Operation* in Combine (MODIFY).

## v1.4.0

- **STL, laid out for printing** (MAKE drop-down): every body set down on the ground and spread out side
  by side (5 mm apart, rows up to 220 mm wide) in one STL, centred on the plate. A box and its lid, or a
  hinge's two leaves, go to the slicer in one file without moving anything in your design.

## v1.3.0

- **Snap-fit hook** (CREATE drop-down): a springy beam with a catch on a small base, ready to join to
  a lid or a case. Flat back so it holds, sloped front so it slides in. Resize it with *snap_l*
  (beam length), *snap_t* (thickness), *snap_catch* (how far the catch sticks out) and *snap_w* in
  Parameters. Print it lying on its side so the layers run along the beam.

## v1.2.0

- **Pipe along a path** (CREATE drop-down): click any line, arc chain, spline or outline and a round pipe
  follows it. No profile sketch needed. Set *Pipe width* and *Wall* (0 = a solid rod, more = a hollow
  tube whose bore runs cleanly out of both ends). Closed outlines give a closed ring. Twist does nothing
  to a round pipe, but *End size* makes it taper.

## v1.1.0

- **Loft through more than two shapes**: edit a loft and press *Add a shape to go through*, then click a
  shape in another sketch. Add as many as you like; the skin bends smoothly through all of them in order.
  *Remove the last shape* takes one off again, and deleting a sketch only drops that one shape.
- New example: **Bottle lofted through four shapes** (round foot, belly, rounded-square shoulder, neck).

## v1.0.0

One hundred releases since the cube-only v0.1, so this one gets the big number.

- **Start panel**: an empty design now shows a Start panel with *New sketch*, *Open a file*, your
  recent files and every built-in example as one-click buttons. Close it with x; it comes back on
  File > New.
- Everything from the overnight run (v0.31 to v0.99) is in here: moving joints, interference, STL/DXF/SVG
  import, sketch trim/extend/dimensions/angles, gears, threads, hinges, boxes with lids, text along curves,
  twisted and tapered extrudes and sweeps, wrapping, Voronoi and honeycomb fills, knurling, thin-wall
  check, centre of mass, PNG pictures and spinning GIFs.

## v0.99.0

- **Grip pattern** for round extrudes: set *Grip pattern depth* on an extrude of a circle and its side
  gets knurled, either **Diamonds** (classic knurl) or **Ribs** (straight grooves). The pitch follows the
  depth and always fits a whole number of teeth round the edge. Great for knobs and thumb wheels.
- New example: **Knurled thumb wheel**, a diamond-knurled wheel with a hex pocket for an M5 bolt head.

## v0.98.0

- Sweep can now twist and taper: open a sweep and set **Twist (deg)** to turn the shape as it travels
  along the path, and **End size (%)** to shrink or grow it towards the end. Works on bent paths too
  (paths with two ends; a closed loop can't twist without tearing).
- New example: **Twisted horn** (File > Examples), a square swept up a curve, half a turn, 25% at the tip.

## v0.97.0

**Tubes: hollow with both ends open**

- A hollow **Extrude** can now leave the start open too (**Start: Open / Closed**, under End). Open at both ends it's a tube, a sleeve, a ring, a frame or a cookie cutter outline, from any shape.
- The part CREATE drop-down list has **Tube**: a 20 mm tube with 2 mm walls to start from.

## v0.96.0

**Duplicate a feature**

- Select a feature in the timeline and press **Ctrl+D** (or **Duplicate** in its panel) to put a copy right after it. A feature drawn from a sketch gets its own copy of the sketch too, so you can change the copy (another size, another plane offset, cut instead of join) without touching the original.
- The keyboard list (F1) has the new shortcut.

## v0.95.0

**Voronoi fill**

- The sketch **Honeycomb** fill has a second pattern: **Voronoi**. It fills the selected shape with irregular, organic-looking cells, with the same wall and margin settings. **Shuffle** gives a new random layout.
- Light and stiff like honeycomb, but looks like something out of nature: lamp shades, phone stands, coasters, panels.
- New demo 22: a Voronoi panel.

## v0.94.0

**Thin wall check**

- INSPECT drop-down list: **Thin walls (print check)** colours every wall thinner than a limit red, and walls under twice the limit yellow. A bar at the bottom sets the limit (1 mm to start; with a 0.4 mm nozzle, walls under about 0.8 mm print badly or not at all) and shows how much surface is too thin.
- It measures straight through the material from each face, so it also finds thin floors, thin skins over holes and weak spots round pins.

## v0.93.0

**Print-in-place hinge**

- The part CREATE drop-down list has **Hinge (print in place)**: two leaves and five knuckles round a pin, with 0.4 mm play everywhere. Print it flat in one go, snap it loose, and it turns.
- Its sizes are parameters: **hinge_l** (length), **hinge_w** (leaf width) and **hinge_play** (the gaps; go up to 0.5 if your printer fuses it). The two leaves are separate bodies, so the Interference check shows they don't touch.
- New demo 21 (also in the Examples menu).

## v0.92.0

**Move as a copy**

- **Move** has **Result: Move it / Copy**. With Copy the moved, turned body is added as a new body and the original stays where it was: a quick way to get a second wheel, a mirrored-by-turning partner part, or a spare to try changes on.
- The copy is a body of its own, so it can be coloured, hidden, exported or cut on its own.

## v0.91.0

**Gears you can change afterwards**

- A gear drawn with the Gear tool now stays a gear: select it in the sketch to change **Teeth**, **Module** (tooth size), **Play** and **Rotation**, and the extrude follows. Before, it turned into a plain line shape that couldn't be resized.
- The panel shows the pitch and outside diameters, and how far apart to put two gears so they mesh.
- Module and play take formulas and parameters, so a pair of gears can share one size. Demo 16 (meshing gears) uses the new gears.

## v0.90.0

**Examples menu**

- New folder button at the top left, next to Open: **Examples** lists all 20 built-in example parts (gears, coin, twisted vase, box with lid, bolt and nut, spring, ...). Click one to open it as a new, unsaved design.
- Double-click its features in the timeline to see how it was made. Ctrl+Z brings back what you had open before.
- Until now the examples could only be opened from the command line.

## v0.89.0

**Revolve around any line**

- **Revolve** can spin around a line you drew in the sketch, not only the sketch's X or Y axis: set **Axis** to **Line** and pick the line with **< >**. The line can be anywhere and at any angle (its first segment is used).
- Draw the axis as a helper line (X) so it doesn't get in the way. Handy for rings, wheels with a hole, pulleys, or a profile drawn away from the origin.

## v0.88.0

**Spinning picture (GIF)**

- MAKE drop-down list: **Spinning picture (GIF)** saves an animated GIF of the part turning once round (36 pictures, about 3 seconds, loops forever). Send it to someone or post it: it plays everywhere, also on phones.
- It spins round the middle of the part from the current viewing height, using the current colours and view settings.

## v0.87.0

**Parameter sliders**

- In **Parameters**, every parameter that is a plain number has a slider under it. Drag it and the part changes live: the quickest way to try sizes (try dragging box_w on the box with lid, demo 18).
- The slider goes from 0 to twice the current value; let go and it re-centres, so you can keep dragging further. Values snap to tidy steps. Ctrl+Z undoes a whole drag.

## v0.86.0

**Stars**

- A sketch polygon can be a **Star**: select it and switch **Shape** to Star. **Inner points (%)** sets how deep the points go (50% is a classic star, 80% a chunky one, 20% spiky).
- Sides sets the number of points, and Corner radius rounds the tips and the inner corners. Good for badges, cookie cutters, Christmas decorations.

## v0.85.0

**Wrap round a cylinder**

- **Extrude** has **Wrap round radius**: the extrude is bent round a cylinder of that radius, so text, logos and patterns sit on a round surface (a name on a pen cup, grip lines on a handle, a label on a bottle).
- How to use it: sketch on a plane that touches the cylinder (for a cylinder of radius 25 standing on the ground: the Front plane with offset 25), draw the text, extrude it 1 to 2 mm with **Wrap round radius** 25. As **Cut** going into the part it engraves instead.
- **Cylinder along** picks whether the cylinder stands upright in the sketch (Sketch Y) or lies along it (Sketch X).
- New demo 20: a pen cup with raised lettering.

## v0.84.0

**Extrude end size**

- **Extrude** has **End size (%)**: the far end grows or shrinks around the middle of the shape. 0% makes a point (a pyramid or cone from any shape), 50% a frustum, 150% a flared shape.
- Works together with **Twist** and **Hollow**: a twisted vase that opens up towards the top is still one extrude.
- Twisted extrudes are smoother and more exact now: no more creases on flat sides, and the volume is right to 0.1%.
- Demo 19's vase now flares out 30% towards the top.

## v0.83.0

**Angle rule for corners**

- Each line row of a selected line shape has a new **°** button: it locks the corner between this line and the one before it at the angle it has now.
- The locked corners get their own rows below the lines (**Corner N angle**): type any angle (or a formula / parameter), the line turns to match. **x** removes the rule. 90° and an angle on the same corner replace each other.
- Locked angles are labelled at the corner in the sketch.

## v0.82.0

**Twisted extrude, smooth shading**

- **Extrude** has **Twist (deg)**: the shape turns around its middle on the way up. Twisted vases, pen holders, spiral columns, drill-bit looking things. Works with Hollow, so a twisted vase with an open top is one extrude.
- Curved surfaces (cylinders, fillets, holes, twists, spheres) are now shaded smoothly instead of in stripes. Sharp edges stay sharp.
- New demo 19: a twisted vase.

## v0.81.0

**Recent files**

- The small arrow next to **Open** (top left) lists the last 8 projects you opened or saved. Click one to open it.
- The list is kept in recent.txt next to the program. Files that have been moved or deleted drop off the list when you try them.

## v0.80.0

**Save a picture of the part**

- MAKE drop-down list: **Picture (PNG)** saves the part as it is in view, without the toolbars and panels, at twice the window's size with smooth edges. Handy to show a design to someone or post it.
- Uses the current view, colours, theme, grid, x-ray and section settings.
- Demo 17 (the coin) now has its lettering readable from the front.

## v0.79.0

**Box with lid**

- The part CREATE drop-down list has **Box with lid**: a rounded box with 2 mm walls and a push-on lid lying next to it, ready to print. The lid's lip fits inside the box with 0.2 mm play.
- Its sizes are parameters: change **box_w**, **box_d**, **box_h**, **box_wall** and **box_play** in **Parameters** and the box and lid both follow. A second box gets box2_w and so on.
- Box and lid are separate bodies (named Box and Lid), so they export and print as two parts.
- New demo 18 shows it.

## v0.78.0

**Grid pattern**

- A **Line** pattern now has **Rows**: set it above 1 to copy in a second direction too, so you get a grid (a pin board, a grid of holes for a pegboard, a tray of cups).
- **Row spacing** and **Row direction** (X, Y or Z) set how far apart the rows are and which way they go. Row spacing takes formulas like the other fields.

## v0.77.0

**Text along a curve**

- Select a text in a sketch and use **Follow curve < >** to put it on any other shape of the sketch: a circle, an arc, a spline, a line. Every letter sits on the curve and turns with it.
- **Start at (mm)** slides the text along the curve, **Other side** puts the letters on the inside of a circle (or the other side of a line).
- On a closed curve the letters stand on the outside by default and wrap round; on an open one letters that don't fit are left off.
- Tip: draw the curve as a construction shape (X) so it doesn't become a part of its own.
- New demo 17: a coin with lettering round the edge.

## v0.76.0

**Centre of mass**

- **Properties** (INSPECT) now shows each body's centre of mass, and marks it in the view with an orange cross that shows through the part.
- Useful to see if a part will stand without tipping over, where to hold or hang it, and how to balance things like a stand or a spinning top.

## v0.75.0

**Ready-made bolt and nut**

- The part CREATE drop-down list has **Bolt (M5)** and **Nut (M5)**: an M5 x 16 hex bolt and a matching nut, with real threads that print and screw together (the nut has 0.2 mm play).
- Built from normal features, so you can change them: the bolt's length in **Shaft**, the thread's pitch, length and play in **Thread**, the hex size in the sketch.

## v0.74.0

**See-through and orthographic views**

- New **X-ray** button in the view bar at the bottom: the part turns see-through and every edge shows, also the hidden ones behind and inside. Good for checking holes and inner pockets.
- New **Orthographic** button next to it: no perspective, so parallel lines stay parallel, like a technical drawing. Handy with the front / top / right views (1, 2, 3). Press it again for normal perspective.

## v0.73.0

**Gears**

- New **Gear** in the sketch CREATE drop-down list: set the number of **teeth**, the **module** (tooth size), a **bore** for the axle and the **play**, then click where the centre goes. You get a proper involute spur gear outline, ready to extrude.
- Gears mesh when they have the same module and their centres are (teeth 1 + teeth 2) x module / 2 apart. The panel shows the pitch and outside diameter.
- The play (0.2 mm to start) thins the teeth a little so printed gears turn freely. **Interference** shows the actual gap.
- New example: **demo 16**, two meshing gears.

## v0.72.0

**Lithophanes from pictures**

- New **Lithophane from a picture** in the part CREATE drop-down list: pick a PNG, JPG or BMP and it becomes a plate whose thickness follows the picture. Dark parts are thick, light parts thin, so the picture appears when you hold the print up to a light.
- Set the **width**, the **thinnest** and **thickest** spots (0.8 and 3 mm to start) and whether dark or light parts are thick. The picture is kept in the project, so you can change these later.
- It's a normal body: cut it, add a frame around it, put a hole in it for hanging. Print it standing up with 100% infill in white.

## v0.71.0

**Fillet a whole face at once**

- In **Fillet** / **Chamfer**, click a flat face (not an edge) and every edge around it is picked: the outline, the holes in it and the inside corners where other parts stand on it. Hovering shows which edges you will get.
- Click the same face again to take them all out. Single edges still work as before.

## v0.70.0

**Clearance between bodies**

- **Interference** now also lists how far apart bodies are at their closest point, for every pair closer than 5 mm that doesn't touch.
- Gaps under 0.2 mm are marked "very tight to print" in orange: handy for print-in-place hinges, lids and sliding parts, where you usually want 0.2 to 0.4 mm.

## v0.69.0

**Name bodies, show only one**

- Click a body in the browser: a panel opens where you can give it a name ("Lid", "Base plate"). The name is used everywhere: the browser, dialogs, the Properties list and 3MF exports.
- **Show only this body** hides all the others; **Show all bodies** brings them back. Right-clicking a body in the browser does the same in one click.
- Names are saved in the .pcad file.

## v0.68.0

**Save a section cut as DXF**

- The **Section** view box has a new **DXF** button: it saves the outline where the section plane cuts the part (all bodies, holes included) as a DXF drawing.
- Use it for a laser cutter or CNC, to print a paper template, or to import the outline into a new sketch (Import in the sketch tab) and build on it.
- The drawing is seen the same way as the matching origin plane: X cut like the Right plane, Y like Top, Z like Front.

## v0.67.0

**Turn and scale sketch shapes**

- Select a shape in a sketch: the panel has **Turn by** and **Scale by** rows. Type an angle or a factor and press the button next to it; the shape turns or grows around its own middle.
- Works on lines, rectangles, circles, slots, polygons, ellipses and text. Press it again to repeat (90° four times brings it back). Ctrl+Z undoes it.

## v0.66.0

**Pattern along a path**

- **Pattern** has a third type next to Line and Circle: **Path**. Pick any sketch curve (a line, arc, spline, circle, even a hidden construction line) with the < > buttons, and the copies are spread evenly along it from start to end, or all the way round a closed curve.
- **Turn along** turns each copy with the curve (like chairs around a round table), **Keep angle** only moves them.
- New example: **demo 15**, a plate with a row of pegs following an arc.

## v0.65.0

**Rename and reorder features**

- Click a feature in the timeline: the panel now has a **Name** field, so "Extrude7" can become "Lid" or "Screw holes".
- **< Earlier** and **Later >** move the feature one step in the timeline, for example to put a fillet before a cut.
- It refuses moves that make no sense (an extrude before its own sketch) and puts the feature back if the move would break something further down, with a message saying why.

## v0.64.0

**Ready-made solids: box, cylinder, sphere, torus**

- The CREATE drop-down list (part mode) has **Box**, **Cylinder**, **Sphere** and **Torus**. One click puts a 20 mm solid at the origin, sitting on the ground, and opens its dialog.
- They are normal sketch + extrude / revolve features, so everything stays editable: change the height in the dialog, the other sizes in their sketch (double-click it in the timeline), and fillet, cut or pattern them like anything else.
- If the timeline is rolled back, the new solid goes in at the marker.

## v0.63.0

**Copy and paste sketch shapes**

- In a sketch, select a shape and press **Ctrl+C**, then **Ctrl+V**: a copy follows the cursor (snapping as usual) until you click where it goes. **Ctrl+D** does both in one go.
- The copy can go into another sketch too: copy, finish the sketch, open or start another one and paste. Handy for putting the same hole or outline on a different face.
- Also in the sketch MODIFY drop-down list, and on the F1 key list.

## v0.62.0

**Ellipses**

- New **Ellipse** in the sketch CREATE drop-down list: click the centre, then the end of the long side (that sets the width and the angle), then the height. Or type width, Tab, height, Enter.
- Select an ellipse to change its centre, width, height and rotation in the panel. It works like any closed shape: extrude, cut, revolve, mirror, pattern, trim.
- Whole ellipses in DXF files now come in as real ellipses you can resize, instead of a string of short lines.

## v0.61.0

**Walls from open lines (thin extrude)**

- **Extrude** now also takes an open line, arc or spline: click it and it becomes a wall along the line, 2 mm thick to start with. Change it under **Wall thickness** in the dialog.
- Great for brackets, dividers, boxes with odd shapes and anything 3D printed with thin walls: draw the path once, set the thickness, done. Corners come out rounded on the outside.
- Join, Cut, Both sides and Taper work as on any other extrude.

## v0.60.0

**Autosave: no more lost work after a crash**

- While you work, ParametricCAD keeps a copy of your unsaved changes every minute (autosave.pcad, next to the program).
- If the program crashes or the computer turns off, the next start asks whether to bring that work back. Say yes and it opens with everything you had, ready to save.
- Saving, or closing the program normally, removes the copy, so you are only asked when something really went wrong.

## v0.59.0

**3-point circles and centre rectangles**

- New **3-point circle** in the sketch CREATE drop-down list: click three points and the circle goes through all of them. Handy for fitting a circle to an existing arc or to three holes.
- New **Centre rectangle** in the same list: click the middle, then a corner. Type a width (Tab, height) for exact sizes; typing only a width gives a square.

## v0.58.0

**Measure angles and face areas**

- **Measure** (M) takes a third click now: after the distance between the first two points it shows the angle at the middle point, plus the length of the second leg.
- Hover over a flat face while measuring and it lights up: the panel shows its area in mm² and the length of all edges around it.

## v0.57.0

**Round every edge at once, and one STL per body**

- The **Fillet** / **Chamfer** dialog has an **All edges of the body** button: every edge of the body is picked in one go, the quick way to soften a whole part (or break all its sharp edges with a small chamfer). Click single edges afterwards to take some out again.
- New **STL, one file per body** in the **MAKE** drop-down list (when there is more than one body). It saves name_Body1.stl, name_Body2.stl and so on, so each part can be printed on its own.

## v0.56.0

**Roll back the timeline**

- Drag the marker at the end of the timeline (bottom of the window) to the left to roll the part back: it shows how it looked at that point, and the later features turn grey.
- New sketches and features you make while rolled back go in at the marker, before the later ones, the way it works in Fusion. Drag the marker to the end again to see everything.
- Double-clicking a feature that is rolled back rolls the timeline forward to it first, so you see what you edit.

## v0.55.0

**Suppress features**

- **Right-click** a feature in the timeline at the bottom to switch it off (suppress it). The part is rebuilt as if that feature weren't there, but it stays in the timeline with all its settings, crossed out in red. Right-click it again to switch it back on.
- Handy to compare with and without a fillet or a hole, to find which feature breaks something, or to keep an idea around without deleting it. Saved with the file.

## v0.54.0

**Any font for text**

- Text in sketches can use any TrueType or OpenType font. Select a text shape, then **Choose font file...** in its panel and pick a .ttf or .otf (Windows keeps its fonts in C:\Windows\Fonts, or use one downloaded from Google Fonts). **Built-in font** goes back to Inter.
- The font is saved inside the .pcad file, so the text looks the same on another computer. Fonts no text uses any more are left out of the file.
- Great for name tags, key rings and labels with some character.

## v0.53.0

**Tilted sketch planes**

- The sketch panel has a new **Plane tilt (deg)** box under Plane offset. It tips the whole sketch about its red (X) axis, so you can draw and extrude at an angle: angled holes, slanted supports, a sloped face for a label. Combine it with Plane offset to put the tilted plane where you need it.
- Like every number it takes a formula or parameter name, and it is saved with the file.

## v0.52.0

**Sketch chamfers and more snap points**

- The sketch **Fillet** tool (**D**) can cut corners straight too: switch **Corner** to **Chamfer** in the panel and set the size. Works on line shapes and where two separate lines meet.
- While drawing, the cursor also snaps to the middle of straight lines, the middles of rectangle sides and the four quarter points of circles.

## v0.51.0

**Drag points, and lines stay connected**

- With **Select** (**S**) in a sketch, grab a corner or the end of a line and drag just that point. It snaps onto other points as you move it, so you can join lines up by hand.
- Ends of other lines that sit on what you drag now come along: drag one line of an outline drawn line by line, and the lines meeting it stretch to stay attached instead of leaving gaps.

## v0.50.0

**Canvas: trace over a picture**

- New **Canvas (picture to trace)** in the sketch's **CREATE** drop-down list. Pick a PNG, JPG or BMP (a photo of a part, a drawing, a scan) and it lies flat on the sketch plane, a little see-through, so you can draw over it.
- In the sketch panel set the picture's **Width** in mm (measure something known in the photo and make it match), move it with **Centre X / Y**, and set the **Opacity**. **Remove picture** takes it away.
- The picture is saved inside the .pcad file, so it opens on any computer. It only shows with its sketch and never becomes part of the solid or the STL.

## v0.49.0

**Round corners between separate lines, and a shortcut list**

- The sketch **Fillet** (**D**) now also rounds the corner where the ends of two separate lines meet. The two lines become one shape with a smooth arc between them. Handy after drawing an outline line by line, or after Trim.
- Press **F1** for a card with every keyboard shortcut, for the part and for sketches. Press F1 again (or the x) to close it.

## v0.48.0

**Screw hole presets**

- The **Hole** dialog has a **Screw** row: **M2** to **M8**. Pick one and the hole gets the right size for that screw, so you don't have to look up tables.
- Then choose what the hole is **For**: **Free** (the screw slides through), **Bore** (counterbore for a socket head), **Sink** (countersink for a flat head), **Insert** (a heat-set insert, with the right depth) or **Tap** (the screw cuts its own thread into the plastic).
- The sizes are meant for 3D printing, a little looser than machining tables. Every number can still be changed to suit your printer, and **Use the circle's size** goes back to the old way.

## v0.47.0

**Ribs**

- New **Rib** tool (click **CREATE** under the buttons, then **Rib**). Draw an open line in a sketch that cuts through the part, for example across the inside corner of an L bracket, and click it: a wall grows from the line until it meets the part. That is the web that makes brackets and shelves stiff.
- Set the **Thickness** (the rib is centred on the sketch plane). The rib goes on the side where the part closes it in; **Flip side** puts it on the other side.
- New example: `--demo14`, an L bracket with a rib.

**Changed**

- The release build retries when the download of its compiler fails, so fewer releases need a second run.

## v0.46.0

**Honeycomb fill**

- New **Honeycomb fill** in the sketch (select a closed shape, then **MODIFY** drop-down list → **Honeycomb fill**). It fills the shape with hexagons, so the extruded part gets a honeycomb of holes: light, stiff panels, lids, vents and grilles that print fast.
- Set the **Cell size**, the **Wall** left between cells and a solid **Margin** around the edge and around any holes in the shape. The cells show as you change the numbers, with a count, and the layout that fits the most cells is picked for you (symmetric when it can be).
- New example: `--demo13`, a honeycomb panel with four mounting holes.

## v0.45.0

**Extend, and better snapping in sketches**

- New **Extend** tool in the sketch (**U**, under MODIFY). Hover near the straight end of a line: the bit it would grow shows in green, up to the next shape it points at. Click to lengthen it. Together with **Trim** that is the usual way to tidy up a sketch.
- While drawing, the cursor now also snaps to points where shapes cross, and onto any line, arc or circle (not just their ends and centres). So a new line can start exactly on the side of a rectangle or the edge of a circle, and closes an area with it. Hold **Alt** to switch snapping off, as before.

## v0.44.0

**DXF import and export**

- The sketch's **Import** button now reads **DXF** files as well as SVG: lines, arcs, circles, polylines (with arcs), splines and ellipses, in real size. Inch, cm and metre drawings are converted to mm.
- Loose lines and arcs whose ends meet are joined into one shape, and closed when they come back to the start, so a DXF outline is ready to extrude straight away.
- New **Export sketch as DXF** (in the sketch's **CREATE** drop-down list): saves the open sketch as a DXF in mm, with real arcs and circles. Good for laser cutters, CNC software, or taking a profile into another CAD program. Construction lines are left out.
- Blocks, text and hatches in DXF files are not read yet.

## v0.43.0

**Coils and springs**

- New **Coil / spring** tool (click **CREATE** under the buttons, then **Coil / spring**). Click a circle in a sketch and a wire winds around it, starting on the sketch: springs, spirals, coiled handles.
- Set the **Turns**, the **Pitch** (how far it rises per turn), the **Wire** thickness, and **Round** or **Square** wire. **Flip direction** winds it the other way along the circle's axis. The dialog shows the total height.
- Choose **Cut** instead of Join for a spiral groove, for example around a cylinder.
- It warns you when the wire is thicker than the pitch (the turns would run into each other) or too thick for the circle.
- New example: `--demo12`, a square-wire spring on a round base.

## v0.42.0

**Trim, and outlines from separate lines**

- New **Trim** tool in the sketch (**Y**, under MODIFY). Hover over a piece of a line, arc, circle or rectangle: the part that would go turns red, from where the mouse is to the nearest points where other shapes cross it (or to the next corner). Click to cut it away. A shape nothing crosses goes completely.
- Separate lines, arcs and curves that meet or cross now make closed areas you can extrude, revolve or cut, just like a rectangle or circle. Draw four lines that meet at the corners, or a line across a circle, and click the area you want.
- Together that is the normal CAD way to draw odd outlines: draw a rectangle and a circle overlapping, trim the bits inside each other, and extrude the shape that is left. A line across a rectangle splits it into two areas you can pick one by one.
- New example: `--demo11`, a tab with a round end drawn exactly like that.

## v0.41.0

**Press pull**

- New **Press pull face** tool: press **Q**, or click **MODIFY** under the buttons and pick **Press pull face**. Click any flat face and type a distance: above 0 pulls the face straight out and adds material, below 0 pushes it in and cuts.
- Quick fixes without going back to a sketch: make a plate thicker, push a pocket into a face, lengthen a peg.
- It is saved in the timeline like everything else, and follows its face when earlier features change size.

## v0.40.0

**Lay flat on face**

- New **Lay flat on face** tool (click **MODIFY** under the buttons, then **Lay flat on face**). Click any flat face of a body and the body turns so that face lies on the print bed, the way slicers do it, but saved in the timeline so it survives edits.
- **Turn on bed** spins the body around the up axis afterwards, and **Turn 90°** steps it a quarter turn.
- The body is moved back to the middle of the bed and sits exactly on the floor.

## v0.39.0

**Fillets and chamfers on curved edges**

- **Fillet** and **Chamfer** now work on curved edges too: the top rim of a cylinder, the foot of a round boss where it meets a plate, the outline of a rounded rectangle. Before, only straight edges could be picked.
- Clicking a curved edge picks it all the way along, and carries on through edges that run smoothly into each other (like the straight sides and round corners of a rounded plate), the way bigger CAD programs do. Click it again to take it out.
- Inside (concave) curved edges get material added, so a boss grows a smooth foot into its plate. That makes printed parts much stronger.
- If the radius is too big for how tightly an edge curves, the fillet turns red and says so.
- New example: `--demo10`, a knob with a rounded top and a rounded foot.

## v0.38.0

**Properties: size, volume and printed weight**

- New **Properties** panel (click **INSPECT** under the buttons, then **Properties**). For every body it shows the size (X × Y × Z, Z up like your printer), the volume and surface area, and roughly how many grams and metres of filament it takes to print.
- Pick the material (**PLA**, **PETG**, **ABS** or **TPU**) and the **Infill** percentage. The guess counts about 1.2 mm of solid walls all round plus the infill inside, so it lands close to what a slicer says for normal settings.

**Changed**

- The toolbar was getting too wide for smaller screens. **Play motion** and **Properties** live in the **INSPECT** drop-down list instead of having their own buttons.

## v0.37.0

**Overhang view for 3D printing**

- New **Overhang** tool (SOLID → INSPECT). It colours orange every face that points down too steeply to print without support, so you can see before slicing where supports will go.
- The angle is 45° by default (what most printers manage). Change it with **-** / **+** or type a number in the bar at the bottom of the view. The bar also says how much area needs support, or "no support needed".
- Faces lying flat on the bed don't count. Turn the part with **Move** (or **Split** it) and watch the orange shrink.

## v0.36.0

**Split and scale bodies**

- New **Split body** (SOLID → MODIFY list). Cut a body in two with a flat cut across X, Y (up) or Z at the position you type, or press **Middle of the body**. The other half becomes its own body, or is thrown away if you pick **Throw away**. **Swap halves** changes which side keeps the body. Great for printing a part too tall for your printer in two pieces, or cutting a round part flat so it prints without supports.
- New **Scale body** (same list). Grow or shrink a body by a factor or a percentage. It grows from the middle of its bottom, so it stays on the ground.
- Both sit in the timeline, so you can change the numbers later.
- Both live in the **MODIFY** drop-down list (click the word MODIFY under the buttons), to keep the ribbon short.

**Fixed**

- Picking **Fit** or **Home** from the VIEW drop-down list turned on the section view or opened the colour picker instead.

## v0.35.0

**Insert STL and OBJ meshes as bodies**

- New **Mesh** tool (SOLID → CREATE). Pick an .stl or .obj file, for example something from Printables or Thingiverse, and it comes in as a solid body. Then you can cut holes in it, join things onto it, combine it with your own bodies, put it on a joint, check interference and export it again.
- The dialog lets you pick the **Body** (a new one by default), **Join** or **Cut** (use a mesh as a cutting tool, for example to make a mould or a socket that fits it), the **Scale**, and the **File units**: mm, cm or inch. Files that look like they were saved in inches or metres are scaled for you, and the message says so.
- **Position**: **On ground** puts it in the middle, standing on the ground; **As in file** keeps the file's own coordinates.
- The mesh is stored inside your .pcad file, so the project still works if the STL is moved or deleted.
- The mesh has to be closed (watertight). If it isn't, the feature turns red and says so. Most slicers can repair a mesh for you.
- The self-check now exports a part to STL, inserts it again and checks that nothing was lost.

## v0.34.0

**Interference check**

- New **Interference** tool (SOLID → INSPECT). It finds bodies that take up the same space and shows the shared lump in see-through red, with how big it is in mm³. Use it before printing parts that have to fit together, like a lid in a box or a bolt in a nut.
- It also runs every moving joint (Turn or Slide) from its From to its To value and tells you where it first bumps into another body, for example "Joint1 hits Body1 at 135°". So you can see whether a lid can open all the way before you print it.
- Faces that only touch (a lid resting on a box) don't count as overlapping.
- The panel stays open and updates as you change the part. Close it with **x** or click the tool again.

## v0.33.0

**Joints that move**

- A joint can now **Turn** or **Slide** instead of being fixed. Pick it under **Motion** in the joint dialog and set where it goes **From** and **To**: degrees for a knob or a turntable lid, millimetres for a drawer or a piston.
- Press **Play** in the dialog to watch the body swing back and forth, or use the new **Motion** button (SOLID → INSPECT) to play every moving joint at once. Click again to stop. It only moves the view: saving, STL and 3MF keep the joint where you set it.
- Turning happens about the face the body sits on, through the face centre; sliding goes along that face's normal.
- New example: `--demo9` is a box with a knob that turns 270°.

**Sketches on any flat face follow it**

- Sketches on the end face of an extrude already moved along when you changed the extrude length. Now a sketch on **any** flat face does: a side of a box, a step, the flat face of a revolve, the top of a body after a joint. Make the box wider and the boss you sketched on its side moves out with the side, instead of floating in the air or sinking into the box.
- The sketch slides straight along its normal to where the face is now. Where the shapes sit on the face stays the same.
- If the face is gone, the sketch stays where it was.

**Fixed**

- Editing a joint and pressing Enter could set the **Gap** to the joint's turn (often 360 mm), throwing the body far away. The cursor now starts in the Gap box with the gap in it.

## v0.32.0

**Joints follow their faces**

- A joint now finds its two faces again every time the part is rebuilt. Make the box taller, wider or longer, and the lid that is jointed onto it moves with the top face instead of floating where the old face used to be. No more editing the joint and clicking the faces again.
- It looks for a flat face pointing the same way, under the spot where the old face centre was. If the face is really gone (for example you cut it away), the joint turns red and says so.
- The self-check now also makes a jointed box bigger and checks that the part on top follows.

## v0.31.0

**Self-check, so updates stop breaking things**

- Nothing new to click this time. Instead, every change to the program is now tested automatically on GitHub before a release is built: eight example parts (plates with holes, a flange, a hollow box, a name tag, a loft, a spool with a counterbored hole and fillets, a bolt with a nut, and two bodies joined and combined) are built from scratch, checked for leaks and compared with their known volume. Saving and opening each one again must give exactly the same part. If anything is off, there is no release.
- You can run it yourself from a command prompt: `ParametricCAD.exe --check`. Add your own .pcad files to the end of that line to check them too.
- More example parts to open from the command line: `--demo6`, `--demo7` and `--demo8`.

**Try this (15 minutes)**

1. Open the program, draw a rectangle (`R`) with a circle inside (`C`), extrude it (`E`) and export STL (`Ctrl+E`). Open the STL in your slicer.
2. Put a sketch on the top face, draw a circle and use **Thread** on it (after extruding it into a rod).
3. Make a second body (Body → New body in the extrude dialog), then use **Joint** to snap it onto the first one.
4. Save, close and open the file again. Change a number in the timeline and see that everything follows.

Anything that breaks or feels wrong goes to the top of the list.

## v0.30.0

**Joints: put bodies together**

- New **Joint** tool (SOLID → MODIFY). Click a flat face on the body you want to move, then a face on another body: the first body jumps over, face to face, with the two face centres lined up. Great for stacking a lid on a box or putting a knob on a panel without doing any maths.
- **Gap** keeps the faces apart (or pushes one into the other with a negative number), **Turn** spins the body around the face, and **Turn 90°** does quarter turns with one click.
- Click a third time to start over and pick new faces.
- Joints sit in the timeline like everything else, so you can edit or delete them later.

## v0.29.0

**Import SVG drawings**

- New **Import SVG** button in the sketch ribbon. Pick an .svg file and its outlines land in the open sketch, centred on the origin, ready to extrude. Great for logos, name tags, cookie cutters and stencils.
- Reads paths (lines, curves, arcs), rectangles, circles, ellipses, polygons and lines, including moved, scaled and rotated groups. Hidden layers are skipped.
- Sizes: a file saved in mm, cm or inches (Inkscape does this) comes in at its real size. Icons without units (like a 24 px icon) are scaled to 50 mm across.
- Shapes inside other shapes become holes, as with anything else you draw.
- Text has to be turned into paths first (in Inkscape: Path → Object to Path).

## v0.28.0

**More than one body**

- A part can now be made of several separate **bodies**, like in big CAD programs. Handy for a lid and a box in one file, a mould and its part, or anything you want to print as separate pieces.
- Every extrude, revolve, loft and sweep has a **Body** row: leave it on the current body, or step it to **New body** to start a separate one. Fillets, shells, moves, patterns and threads work on one body. A shell or fillet picks the body you click on.
- Cuts and holes can hit one body or **All bodies**.
- New **Combine** tool (SOLID → MODIFY): **Join**, **Cut** or **Intersect** one body with another. **Keep** the tool body (for example to cut a socket that fits a plug exactly) or **use it up**.
- The browser lists every body. The eye hides or shows a body; clicking a body picks it for **Colour**, so each body can have its own colour.
- **3MF** export writes each body as its own object with its own colour, so slicers see separate parts. STL export puts all bodies in one file.

## v0.27.0

**Spline curves**

- New **Spline** tool in the sketch (`W`, or SKETCH → CREATE). Click points and a smooth curve runs through every one of them, no tangent handles to fiddle with.
  - Click the first point again to close the spline: it becomes a profile you can extrude, revolve, cut and so on, like any other closed shape.
  - Press `Enter` to keep it open, for example as a sweep path.
- Select a spline to move its points by typing numbers in the panel. Splines are saved in the .pcad file.
- Sketch fillet and constraints skip splines (they are already smooth).

## v0.26.0

**Screw threads**

- New **Thread** tool (SOLID → CREATE). Click a circle in a sketch and you get a real, printable metric screw thread (60 degree profile). The circle's diameter is the thread size, so a circle of 8 gives M8, and the standard coarse pitch is filled in for you (M8 x 1.25, M10 x 1.5 and so on). You can change the pitch.
  - **Outside** makes a bolt. Extrude the circle into a rod first, then thread it: the rod's surface is replaced by the thread for the length you set.
  - **Inside** makes a nut. Draw the circle on solid material without a hole: the thread cuts its own hole. **Clearance** (0.2 mm by default) makes the nut a little larger so printed bolts actually screw in.
  - **Flip direction** if the thread goes the wrong way from the sketch.
- Threads are right-handed.

## v0.25.0

**Part colour and 3MF export**

- New **Colour** tool (SOLID → INSPECT): pick one of ten colours for the part. It is saved in the .pcad file. "Theme grey" goes back to the default.
- New **3MF** export (SOLID → MAKE). 3MF is the modern alternative to STL: it stores that the numbers are millimetres (no more parts that come in 25 times too small) and it carries the part's colour. PrusaSlicer, Bambu Studio, OrcaSlicer and Cura all open it.
- STL export works exactly as before.

## v0.24.0

**Move and turn the part**

- New **Move** tool (SOLID → MODIFY). It shifts the whole part along X, Y (up) and Z, and can turn it around the X, Y or Z axis by any angle. It sits in the timeline like any other feature, so you can edit or delete it later.
  - **Drop onto the ground** lifts or lowers the part so its lowest point sits exactly at height 0. Do this before exporting an STL for printing.
  - Turning happens first, around the origin, then the shift.
  - Formulas and parameters work in all the boxes.

## v0.23.0

**Section view**

- New **Section** tool (SOLID → INSPECT, and a button in the view bar at the bottom). It cuts the part open on screen so you can see inside: walls of a shell, depth of holes, how a counterbore really looks. The cut faces show in orange.
  - Pick the cut direction (**X**, **Y** or **Z**), **Flip** which half is hidden, and slide the cut with **-** / **+** or type a position in mm.
  - It only changes the view. Saving and STL export always use the whole part.
  - Close it with **x** on the section bar, or click Section again.

## v0.22.0

**Dimensions between shapes**

- New **Dimension** tool in the sketch ribbon (shortcut **B**). Click a point (a corner, line end, centre, or the sketch origin), then a point on another shape. The second shape is now placed at that X and Y distance from the first, and the cursor jumps to the X box so you can type the exact number.
  - Change the numbers any time in the sketch panel, or remove a dimension with **x**. Formulas and parameters work in these boxes too.
  - Move or resize the first shape and the second follows it. A hole stays 8 mm from the corner of its plate, wherever the plate goes.
  - Dimensions show in the sketch as dotted lines with their X, Y distances.
  - A shape can only be placed by one dimension, and a dimensioned shape snaps back if you drag it (change its numbers instead).

## v0.21.0

**Sketch pattern**

- New **Pattern** tool in the sketch ribbon. Select a shape, press Pattern, and copy it in a **row** (count plus an X/Y step) or in a **circle** around the sketch origin (count plus total angle; 360 spreads them evenly). Copies show as a preview while you set the numbers; press **Apply** or Enter to add them.
  - Good for rows of holes, vent slots, or bolt circles straight in the sketch.
  - Text can be copied in a circle too, and turns with it.
  - The copies are normal shapes afterwards, so you can move or delete any of them.

## v0.20.0

**Sketch mirror**

- New **Mirror** tool in the sketch ribbon (shortcut **I** while sketching). Select a shape, press Mirror, then click a straight line in the sketch, or the red or green axis, to drop a mirrored copy on the other side. A faint preview shows where the copy will land before you click.
  - Works for lines (arcs flip the right way), rectangles, circles, slots and polygons.
  - Draw a construction line as the mirror line if you don't want it in the solid.
  - Text and offset shapes can't be mirrored (mirror the original and offset the copy instead).

## v0.19.0

**Construction lines**

- Any sketch shape can now be a **construction** shape: a helper you draw to line things up, which never becomes part of the solid. Select a shape and press **X**, or pick **Construction** under "Use" in the shape panel. Construction shapes are drawn dashed.
  - A construction circle inside a rectangle does not make a hole, and clicking inside it while extruding picks the shape around it.
  - Handy for centre lines, guide circles for hole patterns, or keeping an old outline around for reference.
  - Press **X** again (or pick **Normal**) to turn it back into a regular shape.

## v0.18.0

**Sketch fillet**

- New **Fillet** tool in the sketch ribbon (shortcut **D**). Set the corner radius in the panel, then click corners of line shapes to round them with a smooth arc. Works on inside and outside corners, and the arc meets both lines without a kink.
  - Great for rounding the corners of a shape before you extrude it, which is quicker and cleaner than filleting the edges of the solid afterwards.
  - Both sides of the corner need to be straight lines, and the radius has to fit (you get a message if it is too big).
  - Locked lengths on the two shortened lines are released, since the lines got shorter. Other rules (flat, upright, parallel) stay.

## v0.17.0

**Project: copy a face into your sketch**

- New **Project** tool in the sketch ribbon (shortcut **J**). Hover the part and the outline of the flat face under the mouse lights up orange; click to copy that outline into the sketch as line shapes. Holes in the face come along as their own shapes.
  - Use it to build on what is already there: draw a lid that matches a box, extrude a boss from the exact shape of a face, or cut a pocket that follows an edge.
  - The copy is flattened onto the sketch plane, so you can project a face from any height. Faces seen edge-on are skipped.
  - Curved edges come through as many short lines. The copied shapes are normal lines, so you can move or delete them like anything else.

## v0.16.0

**Fillet and chamfer inside corners**

- **Fillet** and **Chamfer** now work on inside (concave) edges too, like the corner where the two arms of an L meet. On an inside edge they add material instead of cutting it, so the corner gets a smooth curve (or a flat bevel). This makes parts stronger and is what you want where a wall meets a floor.
- You can mix inside and outside edges in one fillet.
- Inside edges no longer show up red or get refused when you hover them.

## v0.15.0

**Shell any part**

- **Shell** (SOLID → MODIFY) now hollows out the whole part, whatever shape it is: lofts, sweeps, fillets, text and all. Click Shell with nothing selected, type the wall thickness, and click the flat faces you want to leave open (they light up blue; click again to close one). With no faces picked you get a closed, hollow part.
  - Good for boxes, cups and enclosures: make the outside shape, round the edges, then shell it from the top face.
  - Inside corners come out rounded by the wall thickness, outside corners stay as they are.
  - Big parts can take a few seconds to shell. While the dialog is open it uses a quicker, rougher preview, and the full version is built when you press OK. Results are remembered, so later edits further down the timeline stay fast.
- With an extrude selected, Shell still shells only that extrude, like before.

## v0.14.0

**Copy the whole part, and tangent arcs**

- **Pattern** and **Mirror** no longer need a feature selected. With nothing selected they copy the whole part as it is at that point in the timeline, fillets and holes included. Select a feature in the timeline first if you only want to copy that one, like before.
- New **T** (tangent) constraint for line shapes with arcs. Click **T** on an arc's row and the arc bends so it flows smoothly out of the segment before it, with no kink. Click **T** on a line that comes right after an arc to make the arc end smoothly into that line. The corner shows a small **T** label in the sketch.
- The T button is greyed out on rows where there is no arc on either side.

## v0.13.0

**Fillet and Chamfer on any edge**

- **Fillet** and **Chamfer** (SOLID → MODIFY) now work on any straight outside edge of the part, not just extrude ends. Click Fillet with nothing selected, hover the part (the edge under the mouse lights up orange), and click edges to pick them (blue). Click a picked edge again to drop it.
  - Type the radius (or chamfer distance) right away: the number field stays ready while you pick edges. Formulas and named parameters work here too.
  - Edges that continue in a straight line are picked together, so a long edge split by the mesh counts as one.
  - Switch between Round and Bevel in the dialog, or clear all edges and start over.
  - Inside (concave) edges are refused for now, with a message.
- With an extrude selected, Fillet and Chamfer still round its end edges like before.
- The panel for a selected feature now says what it is (for example "Fillet 2 edge(s), 4 mm" or "Mirror of Extrude1") instead of a wrong "Revolve" label.

## v0.12.0

**Sweep, plus equal and parallel lines**

- New **Sweep** tool (SOLID → CREATE). Click a closed shape, then a path: a line, a chain of lines and arcs, or any outline in another sketch. The shape slides along the path, which is good for pipes, handles, rails and wires. Draw the shape on a plane that crosses the start of the path (for example, the path on Top and a circle on Front at the path's first point).
  - Sharp corners in the path are mitred so the wall keeps its thickness. Smooth corners (tangent arcs) give round bends.
  - A closed path (like a rectangle) makes a ring with no ends.
  - It can join or cut, so you can also cut grooves along a path.
- New constraints for lines: **=** (equal length) and **//** (parallel). Click the button on one line, then the same button on another. A locked length on either line wins.
- When a line shape is selected, the sketch numbers its lines (`1: 40  H  =3`), so you can match them up with the rows in the dialog.

## v0.11.0

**Hole tool**

- New **Hole** tool (`H`, or SOLID → CREATE). Sketch a circle where you want the hole, then press `H` and click the circle. The hole takes the circle's size and position, so changing the circle moves and resizes the hole.
- **Extent:** go through the whole part, or to a set depth.
- **Type:** simple, **counterbore** (a wider, flat-bottomed step for a bolt head) or **countersink** (a 90° cone for flat-head screws). You set the bore or sink diameter and the bore depth. Sensible sizes are filled in from the circle.
- The hole drills into the face it was sketched on. **Flip direction** sends it the other way.
- Works with Pattern and Mirror, so you can make a ring of countersunk holes from one hole.

## v0.10.0

**Sketch constraints**

- Lines drawn with the Line tool now follow rules, like in Fusion. When you select a line shape, the dialog lists each of its lines:
  - **Type a length** to lock it. A locked length shows a small lock, and `|40|` in the sketch. Click **x** to unlock it.
  - **H** keeps a line flat and **V** keeps it upright.
  - **90°** keeps a line square to the line before it.
- Rules are picked up while you draw: a length you type is locked, and lines that come out flat or upright get **H** or **V**. Four lines drawn on the grid make a real rectangle: change one side and the shape stays square.
- Locked lengths accept formulas and parameters too (`width - 2 * wall`).
- The first point stays where it is, and the rest of the shape moves to meet the rules.
- If the rules can't all be met (two locked sides that disagree, say), the sketch dialog says so.

## v0.9.0

**Named parameters and formulas**

- New **Parameters** tool (SOLID tab, MODIFY group). It makes named numbers like `wall = 2` or `width = 40 + wall * 2`. Parameters can use the ones listed above them.
- Every number box accepts formulas: `40/2 + 3`, `width * 2`, `sqrt(a^2 + b^2)`, `sin(30)` (in degrees). You can add `mm` or `deg` after a number.
- A number that comes from a parameter shows a small **fx**. Hover over it to see the formula. Change the parameter and every number that uses it updates.
- If you rename a parameter, the formulas that use it are renamed too.
- A formula with a mistake shows a red border, and the old value is kept.
- If you drag a shape by hand, its position formula is replaced by the new position. Size formulas are kept.
- Parameters and formulas are saved in `.pcad` files.

## v0.8.0

**New interface: engineer style**

- The default look is now dark grey: square, bevelled controls and classic tabs.
- A workspace menu and a document tab at the top.
- Tool groups have drop-down lists.
- The tree browser has check boxes to show or hide things.
- Dialogs use property grids.
- An axis triad sits in the corner, with a coordinate read-out and a view toolbar at the bottom.
- A light theme is available from the button at the top right.

## v0.7.2

**Loft**

- New **Loft** tool: click one shape, then a shape in another sketch. It makes a smooth skin between them, for example a square base turning into a round top. It can join or cut.
- Sketches have a **Plane offset**, set in the sketch dialog. It moves the sketch up from its plane, so you can stack sketches for a loft.

## v0.7.1

**Arcs**

- New **Arc** tool (`A`). While you draw lines, press `A` and the next segment curves on smoothly from the last one. Press `L` to go back to straight lines.
- On its own, the Arc tool works with three clicks: the start, the end, then a point the arc passes through.
- Arc segments show their radius (`R 16`) when the shape is selected.
- A line plus an arc can close into a shape (like a D) and be extruded.

## v0.7.0

**Text and offsets**

- New **Text** tool (`T`). Click where the text starts, then type it in the dialog, where you can also set the height and rotation. Extrude the text to raise the letters, or put it inside another shape to cut the letters into it.
- New **Offset** (`G`). Select a closed shape, press `G` and type a distance (negative goes inward). The offset follows the original shape when that shape changes. The ring between them is its own profile, which is handy for rims and walls.

## v0.6.0

**Fillet, chamfer, shell, taper**

- **Fillet** and **Chamfer** round or bevel the top and/or bottom edges of an extrude.
- **Shell** hollows an extrude out with a wall thickness. The top can be left open or closed.
- **Taper** gives an extrude a draft angle.

## v0.5.0

**New interface**

- A ribbon toolbar with icons and tooltips.
- The browser on the left, the timeline strip at the bottom and the view cube at the top right.
- Floating dialogs and the Inter font.

## v0.4.0

**More sketch shapes, copying features**

- **Slot** (`O`) and **Polygon** (`P`) shapes.
- Drag shapes to move them.
- **Pattern** (`A`) copies a feature in a line or a circle.
- **Mirror** (`I`) copies a feature across the Top, Front or Right plane.
- Standard views on the number keys: `0` iso, `1` front, `2` top, `3` right.

## v0.3.0

**A real parametric modeller**

- A timeline: double-click any feature to change it, and everything after it updates.
- Sketch on the face of a part. The sketch moves along when that face moves.
- Extrudes can **Cut** as well as join.
- **Revolve** (`V`) spins a shape around an axis.
- Rounded corners on shapes.
- Measure two points (`M`).
- Save and open projects (`.pcad` files), undo and redo.

## v0.2.0

**Sketch and extrude**

- Draw lines, rectangles and circles on the ground plane, and type exact sizes.
- Extrude a closed shape into a solid. Shapes drawn inside it become holes.
- Export STL for your slicer (`Ctrl+E`).

## v0.1.0

**First window**

- A 3D window with a grid, axes and a cube.
- An orbit camera: right drag to orbit, middle drag to pan, wheel to zoom.
