# The .pcad file

A design is saved as plain text in JSON. You can open it in Notepad and read it.

It holds the **steps**, not the finished shape. That makes the files small, and the program builds the part again when it opens one. The exception is things that came from other files, such as an STL or a picture. Those are kept inside, so the design works without them.

## What is in it

| Key | What |
| --- | --- |
| `app`, `version` | Which program, and which version of the format |
| `features` | The timeline, in order |
| `params` | Parameters, with name and formula |
| `variants` | Saved sets of parameter values |
| `bodyNames`, `bodyColors`, `color` | Names and colours |
| `components` | Bodies that belong together |
| `drawing` | The technical drawing: the sheet that is open |
| `otherSheets`, `sheetAt` | The other sheets of the drawing, and which place the open one has |
| `render` | Materials, decals, light and camera of the RENDER workspace |
| `stress` | The setup of the stress study |
| `fonts` | Fonts used by text in the design |
| `nextId` | The number the next step gets |

A key that isn't used is often left out.

## A step

This is a part of an extrude:

```json
{
  "id": 2,
  "type": "extrude",
  "name": "Plate",
  "sketchId": 1,
  "shapeId": 1,
  "distance": 5.0,
  "cut": false,
  "taper": 0.0
}
```

`sketchId` and `shapeId` say which shape in which sketch it pulls up. A number typed as a formula is stored both as the number and as the formula.

## Variants

```json
{ "name": "S", "values": { "length": "50", "height": "32", "hole": "4" } }
```

## If you want to edit it by hand

- Take a copy first.
- Steps can only use steps that come before them.
- Every `id` has to be different.
- A broken number or name doesn't stop the file from opening. The program skips what it can't read.

## Old and new versions

New versions of the program open old files. An old program skips things it doesn't know, so if you open a new design in an old version and save it, those things are gone.

## Beside the file

`Name.pcad-history` holds the [versions](Version-history.md) and the preview picture.
