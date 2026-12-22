# The library: models, projects and documentation

Everything you save goes into one folder, `Documents\ParametricCAD` (wherever Windows has your Documents folder,
also when OneDrive looks after it). **On this PC** at the bottom left of the home screen opens it.

```
ParametricCAD/
    Box.pcad                     a model without a project
    Box.pcad-history/            its versions (see version-history.md) and its preview pictures
    Robot arm/                   a project is a folder
        Arm.pcad
        Arm.pcad-history/
        Gripper.pcad
        Documentation/           notes (.md), pictures and any other files
            Assembly steps.md
            First print.jpg
    .deleted/                    what was deleted, until it is restored or removed for good
        1766412000/
            what.json            what it was and where it came from
            content/             the files themselves
```

There is no database. The program reads the folders again every few seconds while the home screen or the data panel is
open, so you can also add, rename or remove files in Explorer. Copying the folder is a complete backup.

## Files that belong to a model

`<model>.pcad-history/` holds the versions, and three files the program makes itself and can make again:

| File | What |
| --- | --- |
| `thumb.png` | The picture on the cards, with a see-through background so it suits both themes. |
| `drawing.png` | The technical drawing, if the model has one. |
| `info.json` | Size, number of bodies and joints. Written last: if it is older than the model, all three are made again. |

## Notes

Notes are Markdown: `#` and `##` headings, `-` lists, `- [ ]` and `- [x]` check boxes, `**bold**` and `*italic*`.
Three kinds of lines show something:

```
[[model:Robot arm]]            the newest version of a model (first looked for in the note's own project)
[[drawing:Robot arm]]          its technical drawing
![](<First print.jpg>)         a picture in the same Documentation folder
```

When you rename a model or a picture in the program, the notes in its project are changed to match.

## Links between models

A model can hold another one as a component (**ASSEMBLE > Insert**, or drag it from the data panel into the view). When a model or a project is moved or renamed in
the program, the links to it are updated in every model in the library. Moving files in Explorer doesn't do that, but
models moved together with what they hold still find each other.

## Later: the cloud

`src/Library.*` is the only code that knows how the folders are arranged, and the versions already sync by content
(`vc::push` and `vc::pull`). A shared library would sync the version stores and the `Documentation` folders the same way.
