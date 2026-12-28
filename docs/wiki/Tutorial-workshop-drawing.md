# Tutorial: a workshop drawing

A sheet with views, dimensions and a title block, ready to print or send to someone with a lathe. It uses the [shelf bracket](Tutorial-shelf-bracket.md), but any model will do. Every tool is described in [Drawings](Drawings.md).

![The finished sheet](images/drawing-bracket.png)

## 1. Get a sheet

1. Open the bracket.
2. Click the big button at the top left and choose **Drawing**.

You get an A4 with three views, a small 3D view and the main sizes. The program chose a scale that fits. Turn the wheel to zoom, drag with the right mouse button to move the paper, and press `F` to see all of it.

## 2. Add the sizes that are missing

The program gives the outer sizes and the holes. Where the holes sit, you have to say yourself.

1. Zoom in on the view with the two holes.
2. Press `D`. Click the middle of one hole, then the middle of the other.
3. Point above the view and click. `24` is there.
4. Press `Esc` when you have the dimensions you want.

To move a dimension, drag it. To change what it says or give it a tolerance, click it and use the panel at the right. `Del` takes it away.

## 3. Cut it open

A section shows the countersink much better than dashed lines do.

1. Press `C`.
2. Click the middle of the left hole, then straight below, under the view. That line is the cut.
3. Point to the left and click where the section should lie. It is named **A-A**, and the cut faces are hatched.

If the letter A lies on top of a dimension, drag the dimension a bit further out.

## 4. Fill in the title block

Click anywhere in the title block. **Sheet settings** opens.

![Sheet settings with the title block](images/drawing-title-block.png)

- **Material** and **Drawn by** go straight onto the sheet. The title and the date are there already.
- **General tolerance** (ISO 2768) is how exact everything without a tolerance has to be. `c` (coarse) is honest for a 3D print, `m` is usual for machined parts.
- **Paper**, **Scale** and **Projection** are here too. *1st angle* is what Europe uses, *3rd angle* is for the USA.

## 5. Get it out

Click <img src="icons/FilePdf.png" width="28" alt=""> in **EXPORT** for a PDF. The one beside it makes a DXF, for a laser cutter or another drawing program.

Click the green tick, **Finish**, to get back to the model. The sheet is saved in the same file. Change the model and the drawing follows, with new numbers in the dimensions.
