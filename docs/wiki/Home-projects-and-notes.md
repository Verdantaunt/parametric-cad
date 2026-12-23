# Home, projects and notes

![The home screen](images/home.png)

The **house** tab shows everything you have saved, with pictures. Double-click to open. Right-click to rename, move, copy or delete.

## Saving

- `Ctrl+S` saves. The first time it asks for a name and a project, and after that it just saves.
- `Ctrl+Shift+S` saves a copy.
- An orange square on a tab means it isn't saved.

Every save is also kept as a [version](Version-history.md).

## Tabs

Each model has its own tab, with its own undo list and view. `Ctrl+Tab` goes to the next one and `Ctrl+W` closes it.

## Projects

A project holds models that belong together, and their documentation.

![A project](images/project.png)

Drag a model onto a project to move it there. Click one to see its size, bodies and versions.

## Notes

![A note with a model in it](images/note.png)

Under **DOCUMENTATION** in a project you can write notes with headings, check lists, bold and italic, and add pictures, PDFs and other files. Drop them on the page.

A note can show a **model** or a **drawing**. It is always the newest version, so the picture is never out of date. Notes save by themselves.

## Data panel

`Ctrl+P` shows your models beside the 3D view. Drag one into the view to use it as a [component](Bodies-and-components.md).

## Deleted

What you delete ends up under **Deleted**, and can be put back from there. **Delete for good** removes it and all its versions, and that can't be undone.

## On the disk

It is all ordinary files in `Documents\ParametricCAD`. A project is a folder and a note is a Markdown file.

```
ParametricCAD/
    Box.pcad                  a model without a project
    Box.pcad-history/         its versions
    Robot arm/                a project
        Arm.pcad
        Documentation/        notes, pictures and files
```

Copying the folder is a complete backup. You can move files in Explorer, but move and rename them in the program if other models use them, because then the links are updated.
