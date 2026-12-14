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

// Theme
namespace col {
const Color appBar      = {52, 58, 68, 255};
const Color appBarText  = {225, 230, 238, 255};
const Color ribbon      = {246, 247, 249, 255};
const Color ribbonLine  = {214, 218, 225, 255};
const Color tabActive   = {255, 255, 255, 255};
const Color panel       = {250, 251, 252, 255};
const Color panelHeader = {238, 241, 245, 255};
const Color border      = {205, 210, 218, 255};
const Color text        = {38, 42, 52, 255};
const Color subtle      = {112, 118, 132, 255};
const Color faint       = {170, 175, 186, 255};
const Color accent      = {0, 120, 212, 255};
const Color accentSoft  = {222, 236, 250, 255};
const Color hover       = {232, 238, 246, 255};
const Color error       = {210, 60, 50, 255};
const Color ok          = {40, 150, 80, 255};
const Color sketch      = {30, 80, 190, 255};
const Color highlight   = {245, 130, 20, 255};
const Color bgTop       = {250, 251, 253, 255};
const Color bgBottom    = {214, 222, 232, 255};
}  // namespace col

enum class Icon {
    New, Open, Save, Export, Undo, Redo,
    Sketch, Extrude, Revolve, Pattern, Mirror, Measure, Fit, Home,
    Line, Rect, Circle, Slot, Polygon, Select, Delete, LookAt, Finish,
    Plane, Body, Eye, EyeOff, Folder, Cut, Fillet, Chamfer, Shell, Text, Offset, Arc, Loft,
};

// Draw an icon inside r (square works best).
void icon(Icon which, Rectangle r, Color c);

}  // namespace ui
