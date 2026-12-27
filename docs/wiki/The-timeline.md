# The timeline

The strip at the bottom shows every step the part is made of, in order. The program builds the part by going through them from left to right. That is why you can change an early step and the rest follows.

| Do this | To |
| --- | --- |
| Double-click a step | Edit it. Later steps go grey until you press OK. |
| Point at a step | See which faces it made |
| Right-click a step | Edit its sketch, switch it off, duplicate, delete and more |
| Drag a step | Move it to another place. A line shows where it goes in, and a red one says why it can't. |
| Drag the marker at the end | Roll back. New steps go in where the marker is. |
| The arrows on the left | Move the marker one step at a time. **Play** shows how the part was made. |
| `Shift` + click, `Ctrl` + click | Pick several steps, to drag, switch off or delete them together |
| `Ctrl+G` | Put the picked steps in a **group** |

Click a step to see its name, which you can change, and the **Earlier** and **Later** buttons that move it.

**Switch off** keeps a step but builds without it. It is a safe way to find out which step makes trouble.

## Groups

Pick the steps that belong together, such as the four that make a screw post, and press `Ctrl+G`. The group folds up to one box with a name. Click the small arrow to open it, double-click the name to change it. A group is moved, switched off and deleted as one. The steps in it have to stand next to each other.

Is the timeline longer than the window? Turn the wheel over it.

## Warnings

**2 problems** at the right end counts the steps that need a look. Point at it for the list, and click it to go to the next one.


Point at a step with a colour to read what is wrong and what to do about it.

- **Yellow** is a warning. The step is built, but something it was made on is gone. A hole stays where it last was, for example.
- **Red** is a problem. The step is not built. The rest of the part is.

The colour goes away when what the step needs comes back.

## Steps that take too long

A shell, pattern or mirror that takes more than 30 seconds is stopped, so that the program doesn't freeze. Right-click it and choose **Let it run to the end** to give it the time it needs. An export asks you first if such a step is missing.

## Good habits

- Give important steps a name. *Screw holes* tells you more than *Extrude7*.
- Big shapes first, details after, fillets last.
- Sketch on the origin planes when you can. They never go away.
