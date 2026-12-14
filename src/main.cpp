// ParametricCAD - step 1: open a window and look at a cube in 3D.

#include "raylib.h"
#include "OrbitCamera.h"

// Draw the X (red), Y (green) and Z (blue) axes from the origin.
static void drawAxes(float length) {
    DrawLine3D({0, 0, 0}, {length, 0, 0}, RED);
    DrawLine3D({0, 0, 0}, {0, length, 0}, GREEN);
    DrawLine3D({0, 0, 0}, {0, 0, length}, BLUE);
}

int main() {
    // Window setup
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);  // resizable + smoother edges
    InitWindow(1280, 720, "ParametricCAD");
    SetTargetFPS(60);

    OrbitCamera orbit;

    // The main loop: runs once per frame until you close the window.
    while (!WindowShouldClose()) {
        // 1. Update: read input, change state
        orbit.update();

        // 2. Draw
        BeginDrawing();
        ClearBackground({235, 238, 242, 255});  // light grey, like most CAD apps

        BeginMode3D(orbit.camera());
            DrawGrid(20, 1.0f);                                    // 20x20 floor grid
            drawAxes(3.0f);
            DrawCube({0.0f, 1.0f, 0.0f}, 2.0f, 2.0f, 2.0f, {90, 140, 200, 255});
            DrawCubeWires({0.0f, 1.0f, 0.0f}, 2.0f, 2.0f, 2.0f, DARKBLUE);
        EndMode3D();

        // 2D overlay drawn on top of the 3D view
        DrawText("Right drag: orbit   Middle drag: pan   Wheel: zoom", 10, 10, 20, DARKGRAY);
        DrawFPS(10, GetScreenHeight() - 30);

        EndDrawing();
    }

    CloseWindow();
    return 0;
}
