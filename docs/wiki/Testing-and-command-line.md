# Testing and command line

## The self-check

```bash
./build/ParametricCAD --check
```

Run it from the top folder of the repository. It opens no window. It builds all the example parts and tries the tools, and fails if:

- a step doesn't work any more
- a part leaks, which means that it isn't watertight
- the volume of a part is different from the one in `tests/expected.txt`

If a change is **meant** to alter a part, write the new volumes down:

```bash
./build/ParametricCAD --check --update
```

Before you push, run the same check in the same Ubuntu and with the same compiler as GitHub:

```
sudo scripts/check-like-github.sh
```

It finds the mistakes that only show up there, before GitHub sends a "checks failed" email. It needs Linux. The first run takes
about four minutes, later ones less.

You can check your own designs too: `--check my-part.pcad`. Files in `tests/models` are checked on every pull request.

GitHub runs this on every pull request that changes code. Before a release it is also run on real Windows.

## Opening files

`ParametricCAD.exe part.pcad` opens a design. Several files open in a tab each, and a STEP file works as well.

## Useful options

These were made for testing and for the pictures in this wiki. They can change from version to version.

| Option | Does |
| --- | --- |
| `--demo26` | Opens built-in example number 26 (1 to 39) |
| `--export file` | Saves the part. The ending decides: `.stl`, `.3mf`, `.step`, `.pcad` |
| `--drawing-export file` | Saves the drawing as `.pdf` (every sheet) or `.dxf`, or its tables as `.csv` |
| `--render-export file` | Saves a rendered PNG |
| `--stress-report file` | Saves a stress report as PDF |
| `--stress --stress-kind 1` | Opens the stress study: 0 stress, 1 vibration, 2 buckling, 3 heat, 4 lighter shape, 5 drop |
| `--gif file` | Saves a spinning GIF |
| `--import file` | Imports a file |
| `--screenshot file` | Takes a picture of the window and closes |
| `--size W H` | Window size |
| `--theme 1` | Light theme |
| `--uiscale 150` | UI size in % |
| `--tab N` | Opens a tab: 0 is SOLID, 5 is SHEET METAL |
| `--library folder` | Uses another folder than `Documents\ParametricCAD` |

This is how the picture on the front page was made:

```bash
./build/ParametricCAD --demo26 --size 1500 900 --screenshot window.png
```

## Looking for trouble

| Option | Does |
| --- | --- |
| `--bench` | Prints how long building, picking and drawing take |
| `--monkey SEED COUNT --library folder` | Clicks and types at random. The same seed gives the same clicks, so a crash can be repeated. |

Always give `--monkey` a library folder of its own. It saves and deletes things.
