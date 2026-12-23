# The timeline

The strip at the bottom shows every step the part is made of, in order. The program builds the part by going through them from left to right. That is why you can change an early step and the rest follows.

| Do this | To |
| --- | --- |
| Double-click a step | Edit it. Later steps go grey until you press OK. |
| Point at a step | See which faces it made |
| Right-click a step | Edit its sketch, switch it off, duplicate, delete and more |
| Drag the marker at the end | Roll back. New steps go in where the marker is. |
| The arrows on the left | Go one step at a time and watch how it was built |

Click a step to see its name, which you can change, and the **Earlier** and **Later** buttons that move it.

**Switch off** keeps a step but builds without it. It is a safe way to find out which step makes trouble.

## Warnings

A step with a red sign has lost something it was built on, for example an edge that isn't there any more. Point at it to read why. The rest of the part is still built, and the sign goes away when what it needs comes back.

## Steps that take too long

A shell, pattern or mirror that takes more than 30 seconds is stopped, so that the program doesn't freeze. Right-click it and choose **Let it run to the end** to give it the time it needs. An export asks you first if such a step is missing.

## Good habits

- Give important steps a name. *Screw holes* tells you more than *Extrude7*.
- Big shapes first, details after, fillets last.
- Sketch on the origin planes when you can. They never go away.
