Cloud Engine C

C99 library for procedural cloud simulation and rendering. Includes configurable
layers, wind and shape maps, two shading modes, runtime state persistence, and
GIF capture.

Requirements

  CMake 3.16 or newer.
  A C99-capable C compiler and its build tool.
  Windows instructions below use MinGW; put its bin directory on PATH.

Build on Windows with MinGW, (debian based linux on day maybe)

Run these commands from the repository root:

  cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
  cmake --build build --parallel

Output: build/libcloud_engine.a
Public headers: include/

Build on Linux or macOS

  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
  cmake --build build --parallel

Output: build/libcloud_engine.a with the default Makefiles or Ninja generator.
Use a separate build directory when changing compiler or generator.

License

See LICENSE for Cyberknight's Personal Distribution License.
