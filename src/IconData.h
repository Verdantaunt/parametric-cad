#pragma once
// The shapes of the tool icons (IconData.cpp, made by scripts/icons/build.py). One after another, in
// the order of ui::Icon: each icon has some shapes, each shape some rings, each ring some points.

namespace ui {

struct IconShape {
    int dark, light;  // 0xrrggbb in the dark and the light theme, -1 = the colour the icon is asked for in
    int rings;        // outlines one way round, holes the other
};
extern const int            iconCount;
extern const unsigned char  iconShapes[];  // how many shapes each icon has
extern const IconShape      iconShape[];
extern const unsigned short iconRings[];   // how many points each ring has
extern const short          iconPoints[];  // x, y in hundredths on a 32 x 32 grid

}  // namespace ui
