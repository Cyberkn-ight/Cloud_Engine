Cloud Engine C

C99 library for procedural cloud simulation and rendering. Includes configurable
layers, wind and shape maps, two shading modes, runtime state persistence, and
GIF capture with full-loop export. The build produces a static library for a
host application to link against.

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

Use from another CMake project

After creating your application's CMake target, add:

  add_subdirectory(path/to/cloud-engine-c)
  target_link_libraries(your_application PRIVATE CloudEngine::cloud_engine)

Replace the path and target name with your own. The target supplies the public
include directory and the required math-library linkage automatically.
cloud_engine.h exposes the fluid solver; cloud_density_flow.h exposes the
layered procedural clouds; cloud_density_export.h exposes GIF export.

Install

  cmake --install build --prefix install --config Release

This installs the static library, public headers, CMake package and license.
An installed copy can be consumed with:

  find_package(CloudEngine CONFIG REQUIRED)
  target_link_libraries(your_application PRIVATE CloudEngine::cloud_engine)

Set CMAKE_PREFIX_PATH to the installation directory when configuring the host
project. For Visual Studio builds, select Release with --config Release when
building; the library is named cloud_engine.lib.

License

See LICENSE for Cyberknight's Personal Distribution License.
