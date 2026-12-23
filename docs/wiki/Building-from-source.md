# Building from source

You don't need this to use the program. The [finished exe](https://github.com/Verdantaunt/parametric-cad/releases/latest) is all you need for that.

It is C++17 and CMake (3.25 or newer). CMake downloads the libraries by itself, so the first build needs internet and takes a few minutes.

## Windows, with Visual Studio

1. Install Visual Studio Community with **Desktop development with C++**.
2. Choose *Clone a repository* on the start screen and paste `https://github.com/Verdantaunt/parametric-cad`.
3. Wait until CMake is done.
4. Pick `ParametricCAD.exe` as the startup item and press `F5`.

## Linux

```bash
sudo apt-get install build-essential cmake git libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev
git clone https://github.com/Verdantaunt/parametric-cad
cd parametric-cad
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
./build/ParametricCAD
```

Linux is used for the tests. File windows and updates are made for Windows.

## A Windows exe from Linux

This is how the releases are made:

```bash
sudo apt-get install mingw-w64
cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_EXE_LINKER_FLAGS="-static -static-libgcc -static-libstdc++ -mwindows"
cmake --build build-win -j4
```

## Libraries

| Library | For | Licence |
| --- | --- | --- |
| [raylib](https://www.raylib.com/) 6.2 | Window, mouse and keyboard, drawing | zlib |
| [Manifold](https://github.com/elalish/manifold) 3.5.5 | Joining and cutting solids | Apache 2.0 |
| [nlohmann/json](https://github.com/nlohmann/json) 3.12.0 | Reading and writing files | MIT |

STEP, DXF, SVG, PDF, 3MF and GIF are read and written by our own code, and so are the sketch solver and the stress study.

The code itself has no licence, which means that all rights are reserved. The licences of the libraries and fonts are in [THIRD-PARTY-NOTICES.txt](https://github.com/Verdantaunt/parametric-cad/blob/main/THIRD-PARTY-NOTICES.txt).

## Making a release

1. Add a `## vX.Y.Z` section to [CHANGELOG.md](https://github.com/Verdantaunt/parametric-cad/blob/main/CHANGELOG.md). It becomes the text on the release page, and the release stops without it.
2. **Actions > Release > Run workflow**, and type the version.

GitHub runs the [tests](Testing-and-command-line.md) on Linux, builds the exe, runs it on a real Windows machine, and only then publishes it.
