# The window

![The main window](images/window.png)

| Where | What |
| --- | --- |
| Top row | Data panel, new, open, save, undo, search, and a tab for each open model. The **house** tab is the [home screen](Home-projects-and-notes.md). |
| Top right | Versions, settings, UI size, light or dark, and the version you are running |
| Ribbon | The tools, sorted in tabs |
| Left | The **browser**: everything the design is made of |
| Top right in the view | The **view cube**, with the directions X, Y and Z. Z is up. |
| Bottom of the view | Zoom, fit, grid, edges, X-ray, perspective, exploded view and section |
| Bottom | The [timeline](The-timeline.md) |
| Last line | A hint about what to do now, the size of the part and the number of triangles |

## The ribbon

![The SOLID tab](images/ribbon-solid.png)

The buttons have no names on them. Hold the mouse over one to see its name, its key and what it does. **Click the name of a group** (CREATE, MODIFY ...) to get the whole list with names. It often has more tools than there are buttons.

![The list under CREATE](images/create-list.png)

A grey button can't be used right now. Point at it, and it tells you why.

| Tab | What is there |
| --- | --- |
| **SOLID** | Sketch, create, change, construction planes, joints, inspect, import |
| **ASSEMBLE** | [Components](Bodies-and-components.md) and [joints](Joints.md), ready-made hinge, hook and box |
| **SIMULATE** | [Motion study](Motion-study.md) and [stress study](Stress-study.md) |
| **INSPECT** | [Measure, section, X-ray, print checks](Measuring-and-inspecting.md) |
| **MAKE** | [STL, 3MF, STEP](Import-and-export.md), pictures, drawings |
| **SHEET METAL** | [Bent parts](Sheet-metal.md) |

When a sketch is open, a **SKETCH** tab takes over.

The button furthest to the left picks the workspace: **Design**, **Render** or **Drawing**.

## Search instead

Press `S` (or `Ctrl+K`), type part of a name and press `Enter`. It finds every tool on every tab, and shows where the tool is and which key it has.

## Moving the view

| Do this | To |
| --- | --- |
| Drag with the right button | Turn |
| Drag with the middle button | Move sideways |
| `Shift` and drag with the middle button | Turn |
| Wheel | Zoom to where the mouse is |
| Double-click the wheel | Fit everything in the view |
| `F6` | Fit everything in the view |
| `0` `1` `2` `3` | Home (shows the whole part), front, top, right |
| Click a side, edge or corner of the cube | Look from there |
| Drag the cube | Turn |

## Selecting

- **Click** a face or an edge to pick it. `Shift` or `Ctrl` adds more. Then start a tool, and it works on what you picked: `F` rounds the edges, `Q` or `E` pulls the face, `H` puts a hole on it, `K` starts a sketch on it, `Del` removes it and closes the gap.
- **Click a closed area** of a sketch to pick it, then press `E`. `Shift` adds more areas. Double-click opens the sketch.
- **Double-click** a part to select all of it. Hide, colour and move work after a single click too.
- The timeline lights up the step that made the face you picked. Right-click the face to edit that step.
- **Drag a box** over empty space. From left to right it takes what is completely inside, from right to left also what it touches.
- **Right-click** for a menu that fits what is under the mouse. This works in the view, the browser and the timeline. The first line repeats the last tool, and while a dialog is open the menu has OK and Cancel.
- `Esc` clears, `Ctrl+A` selects everything, `V` hides or shows what is selected.

## The browser

Everything in the design, in folders: origin planes, sketches, construction, bodies, components, joints and motion. The **eye** hides and shows. Double-click to edit. Point at a body and it lights up in the view, also when it is hidden.

- The eye on a **folder** hides or shows everything in it.
- `F2` renames a sketch, body, component or view right in the list.
- Right-click beside the part and choose **Save this view** to keep the way you look at it now. It gets its own line in the browser. Click it to look from there again.

## Panels and numbers

A tool opens a panel on the right. Sizes also stand beside the part, and many of them have an arrow to drag. It is the same number in both places.

- `Tab` goes to the next number, `Shift+Tab` to the one before.
- `Enter` is OK, `Esc` is Cancel.
- You can type sums: `40/2 + 3`. See [Parameters and variants](Parameters-and-variants.md).

## Light theme

The half-moon at the top right, or *Settings > Appearance*.

![The light theme](images/light-theme.png)
