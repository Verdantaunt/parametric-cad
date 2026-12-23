# Version history

Every time you save, the design is kept as a version. You can always go back.

![The version history](images/version-history.png)

Open it with `Ctrl+H` or the clock at the top right.

## Going back

1. Click a version. Under each one it says what changed.
2. Click **Open this version**.
3. Save if you want it to be the newest. Or press `Ctrl+Z` to go back to where you were.

Nothing is lost. Going back makes a new version on top, and the later ones are still there.

Write a line in the box before you save if a version is special: *the one that fitted*, for example.

## Branches

A branch is a side road where you can try something without touching the main one.

1. **New branch...**, or **New branch from here** on an old version.
2. Give it a name, such as `lighter-lid`.
3. Work and save as normal. The versions go on that branch.
4. Click `main` to go back to the main one.

If you know git, this is the same idea. Branches can't be merged yet.

## Settings

*Settings > Files > Versions* can be set to **Only by hand**. Then `Ctrl+S` saves the file, and you make versions with the button in this window.

## Where they are

In a folder beside the model, `Name.pcad-history`. Take it along if you move the model by hand. How it works inside is described in [docs/version-history.md](https://github.com/Verdantaunt/parametric-cad/blob/main/docs/version-history.md).
