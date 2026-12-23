#pragma once
// What raylib leaves out about the window itself: every click and key press however short, the screen's own
// scale (Windows "Display > Scale"), and a title bar in the program's colours.

namespace desk {

// raylib only remembers how each button stands when a frame starts, so a press and its release between two
// frames cancel out and the click is lost (a tap on a touchpad, or any click while a frame takes long).
// watchInput() puts a queue in front of it: at most one change per button or key goes through per frame, in
// the order they came, with the mouse where it was at that moment.
void watchInput();    // once, after InitWindow
void endFrame();      // instead of EndDrawing()

float screenScale();  // 1 = 100 %, 1.5 = 150 %. (raylib's GetWindowScaleDPI always says 1 without its high-DPI flag.)

struct Rgb { unsigned char r, g, b; };
void titleBar(bool dark, Rgb bar, Rgb text);  // Windows 10 and 11; nothing happens elsewhere

}  // namespace desk
