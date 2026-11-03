# Packet Atlas

Open Packet Tracer networks, edit native projects, and simulate traffic with a
C++17 desktop app built on GLFW, OpenGL 3.3 Core and Dear ImGui. The repository also keeps
the original Python/Pygame viewer and reader as a reference implementation.
Packet Tracer itself is not required.

Click **Examples...** in the app to load a generated demonstration:
LAN services, VLAN routing, Wi-Fi/NAT, a coax WAN, or a physical rack lab.
Edit and experiment immediately, then save your copy to a file you choose.
Reloading restores the untouched original. See the [example guide](doc/examples.md).

## Linux build

Install a C++17 compiler, CMake, Ninja, zlib, GLFW, OpenGL development libraries,
libwebp, Python 3.10+, and the Libgcrypt runtime. On Debian/Ubuntu:

```sh
sudo apt-get update
sudo apt-get install build-essential binutils cmake ninja-build python3 git \
  zlib1g-dev libglfw3-dev libgl1-mesa-dev libwebp-dev libgcrypt20
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/bin/pkt_app
```

Pass a `.pkt`, `.pka`, `.ptre` or `.netsim` path to open a network at startup.
The app saves editable projects as `.ptre` or `.netsim`.
For a complete fresh-system setup, optional test tools, dependency download links,
and troubleshooting, see [Building from source](doc/build-from-source.md).

## Windows build

Use **Visual Studio 2022 / Build Tools 2022** with **Desktop development with
C++** (MSVC v143 and Windows SDK), [CMake 3.24+](https://cmake.org/download/),
[Git for Windows](https://git-scm.com/downloads/win), and [Python 3.10+](https://www.python.org/downloads/windows/).
Put CMake, Git and Python on PATH. In a normal **PowerShell** terminal:

```powershell
git clone https://github.com/microsoft/vcpkg.git "$env:USERPROFILE\vcpkg"
& "$env:USERPROFILE\vcpkg\bootstrap-vcpkg.bat" -disableMetrics
$env:VCPKG_ROOT = "$env:USERPROFILE\vcpkg"
# From this repository's source directory:
.\build-windows.bat
```

The helper installs the pinned native dependencies through vcpkg, builds Release,
runs tests, and creates `build/windows-msvc/pkt-sim-windows-x64.zip` and
`build/windows-msvc/portable/pkt_app.exe`. Extract the entire ZIP and keep its
DLLs and `assets/` beside the executable. MSYS2, MinGW and a Unix shell are not
required. See the [full Windows build instructions](doc/build-from-source.md#windows-x64-visual-studio-2022-and-vcpkg)
for installer details, manual commands and troubleshooting.

## Verify

```sh
ctest --test-dir build --output-on-failure
python3 -m unittest tests.test_device_descriptors -v
```

Install `requirements.txt` for Python/Pygame tests and `xvfb` for headless Linux
GUI tests. Packet Tracer fixtures are local, ignored files; see
[samples](samples/README.md) for the embedded-image fixture and fixture setup.
The reader crosscheck requires the enterprise fixture. Synthetic C++ regressions
and generated examples run without Packet Tracer files; fixture-dependent cases run when their inputs
are present.

## Repository guide

| Path | Contents |
| --- | --- |
| `app/` | Desktop app and command-line tools |
| `reader/`, `sim/`, `project/`, `renderer/` | C++ reader, simulator, project editing, and UI |
| `pkt_viewer/`, `main.py` | Original Python viewer and reader |
| `assets/`, `samples/` | Artwork and example networks |
| `project/pkt_examples.cpp` | Procedural in-app example projects (no project assets) |
| `devices/` | Editable device descriptions; package with `python3 tools/package_devices.py` |
| `tests/` | C++ and Python regression suites |
| `cmake/`, `tools/` | Build, Windows packaging, and asset tools |
| `third_party/` | Vendored source dependencies and notices |
| `doc/`, `PTRE/` | User/developer documentation and Packet Tracer format reference |

See the [C++ app guide](README_cpp.md), [Python viewer guide](doc/python-viewer.md),
[native project guide](doc/native-projects.md), [PTRE package format](doc/ptre-format.md),
and [physical 3D guide](doc/physical-3d.md). Original implementation briefs are
preserved in `doc/design/`.

Build outputs, local network saves, UI state, and backups are ignored by Git.
