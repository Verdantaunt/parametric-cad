#pragma once
// Look and feel: fonts, colours and the hand-drawn tool icons.

#include "raylib.h"
#include <string>

namespace ui {

enum class Weight { Regular, Bold };

void  loadFonts();
void  unloadFonts();
void  text(const std::string& s, float x, float y, int size, Color c, Weight w = Weight::Regular);
float textWidth(const std::string& s, int size, Weight w = Weight::Regular);
// Text centred in a rectangle
void  textCentered(const std::string& s, Rectangle r, int size, Color c, Weight w = Weight::Regular);

// Theme: colours and a few layout switches. applyTheme() fills these in.
struct Theme {
    const char* name        = "Light";
    bool        dark        = false;
    bool        floatingBrowser = true;   // browser as a card over the 3D view instead of a docked column
    bool        colorIcons  = true;       // two-tone icons with coloured fills
    bool        compactRibbon = false;    // small icons without labels
    bool        navBar      = true;       // floating view toolbar at the bottom of the 3D view
};
inline Theme theme;

int         themeCount();
const char* themeName(int index);
void        applyTheme(int index);
int         currentTheme();

namespace col {
inline Color appBar, appBarText, appBarFaint, appBarHover;
inline Color tabBar, ribbon, ribbonLine, tabActive;
inline Color panel, panelHeader, border, borderHover;
inline Color text, subtle, faint;
inline Color accent, accentSoft, hover;
inline Color error, ok, sketch, highlight;
inline Color bgTop, bgBottom;
inline Color dialog, dialogHeader, dialogTitle, field, fieldSelect, tooltip, strip, chip, overlay, shadow;
inline Color gridMinor, gridMajor, part, partSketch, edge, openLine;
inline Color cubeFace, cubeHover, cubeEdge, cubeText, label, labelBorder;
}  // namespace col

// Rectangles with a small corner radius given in pixels (the look is mostly square).
void box(Rectangle r, float radius, Color c);
void boxLines(Rectangle r, float radius, float thick, Color c);

// Fill colour for the coloured parts of an icon (by tool family).
Color iconTint(int which);

enum class Icon {
    New, Open, Save, Export, Undo, Redo,
    Sketch, Extrude, Revolve, Pattern, Mirror, Measure, Fit, Home,
    Line, Rect, Circle, Slot, Polygon, Select, Delete, LookAt, Finish,
    Plane, Body, Eye, EyeOff, Folder, Cut, Fillet, Chamfer, Shell, Text, Offset, Arc,
    Orbit, ZoomIn, ZoomOut, Grid, Edges, Theme, Bulb, BulbOff,
};

// Draw an icon inside r (square works best).
void icon(Icon which, Rectangle r, Color c);

}  // namespace ui
