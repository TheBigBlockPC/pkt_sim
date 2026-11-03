# C++ simulator

A C++17 implementation of the [original port brief](doc/design/cpp-port-brief.md): the Packet Tracer
reader, a deterministic 7-layer network simulator, and an OpenGL/Dear ImGui
renderer + UI. Each engine is a shared object (`.so`); `pkt_app` composes them.

## Status

| Component | File | State |
| --- | --- | --- |
| Reader (decode + model) | `libpkt_reader.so` | **Done — byte-exact, verified** |
| Inspect harness | `pkt_inspect` | Done |
| Simulator (deterministic, 7-layer) | `libpkt_sim.so` | **Done — verified on all 3 fixtures** |
| Sim test harness | `pkt_sim_test` | 10 fixture scenarios plus `pkt_sim_regression` |
| Renderer (logical + physical views) | `libpkt_renderer.so` | **Done** (GLFW/OpenGL/Dear ImGui) |
| App (reset / speed / follow-packet, send packet, inspect) | `pkt_app` | **Done** |

## Build

The [complete Linux, macOS and Windows source-build guide](doc/build-from-source.md)
contains fresh-system dependency installation, official download links, command
lines, test setup, packaging and troubleshooting. The commands here are a short
reference for an already configured development machine.

Requires g++, CMake, zlib, **Libgcrypt 1.8+** (runtime `libgcrypt.so.20`;
the reader `dlopen`s it — no dev package needed), and **GLFW + OpenGL**
(development packages), libwebp development files, and Python 3.10+ for device
packaging. Lua, the JSON parser and SVG rasterizer are vendored and built in.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Outputs: `build/lib/libpkt_{reader,sim,renderer}.so` and
`build/bin/{pkt_inspect,pkt_sim_test,pkt_app}`.

### macOS

```sh
brew install cmake ninja glfw webp libgcrypt python
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Outputs `build/lib/libpkt_{reader,sim,renderer}.dylib` and the same
executables under `build/bin/`. macOS has no OpenGL compatibility profile, so
the app runs on the legacy OpenGL 2.1 context and Dear ImGui uses its
fixed-function OpenGL2 backend there; the OpenGL3 backend stays in use on Linux
and Windows. Libgcrypt is loaded at runtime from `/opt/homebrew/lib` or
`/usr/local/lib`, which are not on dyld's default search path — set
`PKT_LIBGCRYPT` if it lives elsewhere. See the
[macOS build notes](doc/build-from-source.md#macos-homebrew).

### Windows x64 build and portable ZIP

Install [MSYS2](https://www.msys2.org/), then open its **UCRT64** terminal and
install the build tools and Windows dependencies:

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-gcc \
  mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-zlib mingw-w64-ucrt-x86_64-glfw \
  mingw-w64-ucrt-x86_64-libgcrypt mingw-w64-ucrt-x86_64-libwebp \
  mingw-w64-ucrt-x86_64-python
```

From PowerShell or Command Prompt in this repository, run:

```bat
build-windows.bat
```

This builds Release executables, runs the Windows regression tests, and creates:

- `build/windows/portable/pkt_app.exe` with all required DLLs and `assets/`.
- `build/windows/pkt-sim-windows-x64.zip`, containing the portable application.
- `pkt_inspect.exe` and `pkt_sim_test.exe`, included as command-line tools.

Copy or extract the **whole folder** to a Windows x64 machine, then open
`pkt_app.exe`. MSYS2, Python and a compiler are not needed on the destination
machine. Keep all DLLs and the `assets` directory beside the EXE. An OpenGL 3.2
capable graphics driver is required. Libgcrypt and Libgpg-error are included so
modern encrypted `.pkt` imports work without setting `PKT_LIBGCRYPT`.

For a different MSYS2 installation, use
`build-windows.bat -MsysRoot D:\msys64`. The PowerShell script also accepts
`-BuildDir` and `-Jobs`. The supported native Windows build uses MSYS2 MinGW-w64.

### Cross-compile Windows from Linux

Use a MinGW-w64 GCC or LLVM-MinGW compiler and Windows x64 builds of zlib, GLFW,
Libgcrypt, Libgpg-error and libwebp. Python 3.10+ must be available on the build
host for packaging devices. `PKT_WINDOWS_PREFIX` points to a dependency prefix
with `include`, `lib`, `bin` and optionally `share/licenses`. The MSYS2 **MINGW64**
packages work with an MSVCRT toolchain; use **UCRT64** packages with a UCRT
toolchain. Keep the C++ compiler and its runtime DLLs from the same distribution.
GNU `objdump` is required to collect runtime dependencies (the normal Linux
binutils build can read x64 PE files).

```sh
export PATH=/path/to/mingw/bin:$PATH
cmake -S . -B build/windows -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/mingw-w64.cmake \
  -DPKT_WINDOWS_PREFIX=/path/to/windows-deps \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build/windows --parallel
cmake --install build/windows --prefix "$PWD/build/windows/portable"
cpack --config build/windows/CPackConfig.cmake -B build/windows
```

If DLLs live elsewhere, set `PKT_WINDOWS_RUNTIME_DIR` to that directory.
Packaging recursively collects imported dependency DLLs and also includes the
dynamically loaded Libgcrypt DLL; it fails if a required runtime is missing.
Windows system DLLs such as `opengl32.dll` are supplied by Windows.

## Built-in examples

The top-bar **Examples...** button generates editable copies in memory
for LAN services, VLANs, Wi-Fi/NAT, a coax WAN and a 3D rack lab. Edit freely and
save to your own file; reloading restores the original. See [Examples](doc/examples.md),
or run `pkt_app --list-examples` / `pkt_app --example rack-lab`.

## Reader

`libpkt_reader.so` is a faithful port of `pkt_viewer/` (parser, crypto, physical),
built from the behavioral specs in `PTRE/`. It decodes the three profiles
(plain / modern / legacy), applies the documented byte transforms, authenticates
modern files with Twofish-128/EAX (via Libgcrypt), decompresses the zlib payload,
and derives a simulation-oriented model:

- `Document` → `Snapshot[]` → `Device[]` (name/kind/model/ref-id/position/
  ports/running+startup config/SSID), `Link[]` (both ordered cable `PORT`s,
  resolved endpoints), `Note[]`, and the physical `PhysicalWorkspace` (UUID-path
  placement joins).
- The authoritative decompressed payload is retained verbatim (lossless); the
  model is a derived view.
- Stage SHA-256 hashes (input / envelope / plaintext / compressed / payload) are
  computed and exposed for verification.

Two interfaces:
- **C ABI** (`extern "C"`, `pkt_reader_*`) — loadable standalone from C/Python
  (ctypes) or other tools.
- **C++ model** (`pkt::Document` …) — the in-build interface for the renderer
  and simulator shared objects.

## Simulator

`libpkt_sim.so` is a deterministic, event-based network simulator covering all
7 OSI layers (pragmatically): L2 ARP + switch MAC-table learning, L3 IP
forwarding/longest-prefix routing + ICMP echo + NAT (PAT), L4 UDP + minimal
TCP, L7 DNS / DHCP (4-way, pools from `ip dhcp pool`) / HTTP-lite. A virtual
clock (integer µs) and a `(time, seq)`-keyed min-heap event queue make runs
fully deterministic (no wall clock; a seeded splitmix64 PRNG only for DHCP
xids). IOS running-configs are parsed (interface IPs/masks, NAT, DHCP pools +
excluded addresses, name-servers, HTTP server, 802.1Q subinterfaces); L2
domains drive router adjacency. Connected/static/default routes are applied;
the simplified BFS RIP approximation is restricted to RIP-enabled routers. Host
gateways come from saved settings or DHCP.

Saved port MACs, subnet masks, gateways, power state and DHCP client flags are
retained. Home wireless routers (`WirelessRouterNewGeneration` / `WirelessRouter`)
use their native LAN/WAN settings and enabled `DHCP_SERVER/POOLS` ranges. Their
LAN sockets form a bridge, isolated from WAN. The app starts saved DHCP clients
on load and after Reset; lease failures time out and can be retried manually.

## App (renderer + UI)

`pkt_app <file.pkt>` builds a `Simulator` from the snapshot and runs
`libpkt_renderer.so`:

- **Logical view** — devices at their saved positions, with PNG icons; cables
  color-coded (copper/serial/wireless-dashed); drag-pan, wheel-zoom, `F` fit;
  click to select; minimap top-right.
- **Physical view** (`P`) — navigable OpenGL locations, rooms, racks, and device placements.
- **SimControl** (top bar) — `Full speed` / `Follow` (0.05–30 seconds per hop), Pause / Step, `Reset`, live t / packet / event counters.
- **Packet log** — per-event type + src→dst + summary; the selected event (or
  the latest one in follow mode) shows the full per-layer packet content.
- **Send packet** — pick source/destination host + L7 kind (ICMP/UDP/DNS/
  HTTP/DHCP) + payload; switches to follow mode so you can watch it.
- **Inspect** — MAC tables per switch, NAT table per router, ARP cache per
  device.

## Verify

```sh
python3 tests/cpp_reader_crosscheck.py
./build/bin/pkt_inspect enterprise-network.pkt            # stage hashes + counts
./build/bin/pkt_inspect "4 Campus network design.pkt" --devices

# simulator: 10 scenarios (dhcp, dhcp-startup, ping-local, ping-routed, nat, dns, http,
# arp-fail, reset, determinism); exit code = number of failed scenarios
./build/bin/pkt_sim_test enterprise-network.pkt
./build/bin/pkt_sim_test "4 Campus network design.pkt"
./build/bin/pkt_sim_test "4 Campus network design.pkt" --scenario http --events
ctest --test-dir build --output-on-failure

# app: interactive (needs a display); --smoke N renders N frames and exits
# (works under Xvfb: xvfb-run ./build/bin/pkt_app file.pkt --smoke 60)
# (macOS has no Xvfb; run it directly on a desktop session)
./build/bin/pkt_app enterprise-network.pkt

# headless input/geometry regression checks (exit 0 = pass), e.g. under Xvfb:
# --pick-test NAME: synthetic click on NAME's screen position must select it
#   (verifies mouse input end-to-end; device name from the fixture)
# --y-orient-test: larger world Y must render lower on screen (.pkt is Y-down)
# --screenshot PATH: dump the framebuffer as a 24-bit BMP (visual UI check)
xvfb-run ./build/bin/pkt_app "4 Campus network design.pkt" \
    --pick-test "Main Campus Router" --y-orient-test
```

`cpp_reader_crosscheck.py` asserts the documented PTRE stage-hash vectors
(`PTRE/file-format.md`) and field-by-field parity between the C++ model and the
Python model on all supplied fixtures. `pkt_sim_test` runs headless simulation
scenarios end-to-end; all three supplied fixtures pass (scenarios whose
precondition a fixture lacks are reported as SKIP).

`pkt_sim_regression` decodes a small XML topology and checks concurrent leases,
pool boundaries, static address exclusion, timeout/retry, reset, LAN bridging,
WAN isolation/NAT, saved masks/gateways/MACs, disabled ports and router ARP sender
identity. A failed DHCP attempt is reported as FAIL, not SKIP.

## Reader C ABI (summary)

```c
pkt_reader_t pkt_reader_load(const char* path, unsigned long long max_bytes);
void  pkt_reader_free(pkt_reader_t);
const char* pkt_reader_profile(pkt_reader_t);         // "plain"/"modern"/"legacy"
const char* pkt_reader_root_tag(pkt_reader_t);
const char* pkt_reader_<stage>_sha256(pkt_reader_t);  // input/envelope/plaintext/compressed/payload
long  pkt_reader_device_count(pkt_reader_t, long snapshot);
long  pkt_reader_link_count(pkt_reader_t, long snapshot);
long  pkt_reader_resolved_link_count(pkt_reader_t, long snapshot);
long  pkt_reader_port_count(pkt_reader_t, long snapshot);
long  pkt_reader_running_config_count(pkt_reader_t, long snapshot);
char* pkt_reader_dump(pkt_reader_t, long snapshot);   // tab-separated model dump
void  pkt_reader_free_string(char*);
```

## OpenGL workspaces and packet playback

Both scenes now draw their backgrounds, PNG device icons, cables, labels,
minimap, selection outlines, and packet envelopes directly in OpenGL. ImGui
provides navigation and control panels. Scene fitting uses the available canvas
between the panels, and mouse coordinates remain correct on high-DPI displays.

- Physical: click a location icon or the location tree to enter a city,
  building, room, or rack. Breadcrumb buttons and Backspace navigate upward.
  The reader retains saved CPUR coordinates, node dimensions/scales, background
  paths, tiling, and rack slots. Devices appear at their saved room coordinates;
  rack devices are spaced vertically. Links between collapsed containers and
  packet activity use the corresponding container as the visible endpoint.
  Unresolved placements remain accessible under **Unplaced / unresolved**.
- Logical: nested clusters are navigable; each cluster uses its own background
  and coordinates. Physical-only power distribution devices do not distort the
  logical fit. Choosing a device in the sidebar enters its container/cluster.
- Assets: base64 PNG/JPEG image-bank entries, inline cluster backgrounds,
  custom logical/physical icons, and accompanying image files are supported.
  Image decoding uses file signatures, with compressed-input and decoded-size
  limits. Missing installation artwork uses original schematic PNGs from
  `assets/backgrounds/` and `assets/icons/`. Embedded decode failures appear in
  the physical sidebar. `pkt_inspect FILE --assets` reports embedded bytes and
  saved background references. See [samples/README.md](samples/README.md) for the
  downloaded Smart Home PKT with **59 embedded PNGs**.
- Playback: **Follow** advances only after the current wire animation arrives.
  Set **seconds / hop** from **0.05 to 30 seconds** (logarithmic slider; Ctrl-click
  allows numeric input). **Pause** / Space freezes simulation and animations;
  **Step** / Right Arrow processes one simulator event. **Full speed** drains
  quickly. Reset clears active animations and restarts saved DHCP clients.
- Colors: amber ARP, purple DHCP, teal DNS, cyan ICMP, blue TCP/HTTP, pink UDP;
  green indicates delivery and red indicates a drop/failure. Matching log colors,
  packet envelopes, trails, and component pulses use the same palette. Wireless
  cables are dashed; down links are red. Hover a device to see port labels.

PNG assets are copied into `build/bin/assets` on configure. They can be edited
there, or overridden with `PKT_ASSET_DIR=/path/to/assets`. Rebuild original artwork
with `python3 tools/generate_icons.py` (Pillow). `stb_image.h` is vendored from
[nothings/stb](https://github.com/nothings/stb) with its upstream license included.

```sh
./build/bin/pkt_app samples/smart-home.pkt
./build/bin/pkt_app enterprise-network.pkt --physical --location Rack --follow --hop-seconds 5
xvfb-run -a ./build/bin/pkt_renderer_regression samples/smart-home.pkt
```

The renderer regression covers actual OpenGL texture uploads, all 59 embedded
sample images, logical/physical navigation and picking, broadcast wire endpoints,
pause, single step, 30-second hops, end-to-end ping, and animation reset. It is
registered with CTest when Xvfb is installed. CLI options `--fixed-dt SECONDS`,
`--screenshot-frames N`, and `--send SRC DST` support repeatable visual checks.

IoT programs and animated component states saved in a PKT remain inert data;
the viewer displays generic component artwork when installation graphics are
absent. The downloaded sample's static house background is rendered from its
embedded image bank.

## Larger-network corrections

Switch access/trunk VLANs, native VLANs, allowed lists, router dot1Q termination,
and per-VLAN MAC learning now keep department traffic isolated. Redundant bridge
links use a static per-VLAN forwarding forest. Wireless APs support multiple
clients, and queued bursts share ARP resolution. Follow playback advances
simultaneous arrivals together instead of serializing the entire network.

The switch PNG is unchanged; router/Other use distinct round-router and
component symbols, with separate cloud/power icons for those known device types.
See [simulation validation](doc/simulation-validation.md) for the 274-device,
256-client, 600-packet playback checks and the simulator's remaining limits.

## Native projects and editor

Launch `./build/bin/pkt_app` without arguments for a new network. File > Open /
Import browses `.ptre`, `.netsim`, `.pkt`, and `.pka` files. Save defaults to
ZIP-based `.ptre` packages with JSON metadata, `network.netsim`, and bundled
assets. Reserved machine/extension files survive package resaves. Standalone
`.netsim` open/save remains supported. Both formats retain device/port settings,
cables, logical/physical positions and images. PKT sources remain intact.
See [the package format](doc/ptre-format.md).

Use the sidebar palette to place devices, then Connect to pick endpoints and
compatible ports. Copper straight/crossover, fiber, serial DCE/DTE and console
cables are supported. Select/drag moves devices; Properties edits IP settings and
configuration. Delete and Undo/Redo operate on the network model. New/Open/Quit
protect unsaved changes. See [native format and editor](doc/native-projects.md)
for details, shortcuts and current cable simulation limits.

Try `./build/bin/pkt_app samples/basic-lan.netsim` for a ready-to-run network.

Device configuration: double-click a device for interface settings, routing and
IOS configuration. See [the configuration guide](doc/native-projects.md).
The [configured two-LAN example](samples/network-configured.netsim) uses Router3
between `192.168.1.0/24` and `192.168.2.0/24`. PKT/PKA import remains supported;
edited projects save as `.ptre` or `.netsim` (Packet Tracer export is not implemented).

Packet Tracer import now has a separate **Saved settings** view for recorded
IP/MAC addresses, VLAN names/membership, logical interfaces and saved DHCP leases.
See [import fidelity and coverage](doc/packet-tracer-import.md) for mapping rules,
verification and current limits. `pkt_inspect <file.pkt> --config` prints imported
interface/VLAN settings and both running and startup configurations.


## Physical 3D view

In Physical mode, click **2D [V]** or press **V** to switch to 3D. The default
2D map remains top down, with rack inventories shown in elevation. You can also
launch directly with `./build/bin/pkt_app samples/basic-lan.netsim --3d`.

Hold **right mouse + WASD** to fly, **Q/E** to move down/up, and **Shift** for
faster movement. Right drag looks around, middle drag pans, **Alt + left drag**
orbits, the wheel dollies, and **F** frames the scene. **Z is up**.
Click equipment or containers to select/navigate; double-click equipment for
its network settings. Drag equipment/cubes on their horizontal plane. Use the
bottom **Physical scene objects** panel for precise XYZ position, Euler rotation
and scale, then **Apply transform**. Select a device in the sidebar to focus it.

**Add cube** creates a scene object at the centre of the view. **Materials...**
provides concrete, wood and metal PNGs, renaming, and a **PNG path / Import PNG**
control for custom images. Objects belong to the current physical location.
Select **Move [G]**, **Rotate [R]** or **Scale [S]** in the scene toolbar for
interactive XYZ arrows, move planes, rotation rings, and local/uniform scale
handles. **Ctrl** or **Snap** enables snapping; **Esc** cancels a drag. Each drag
is one Undo step.

Equipment uses lightweight lit procedural chassis, monitors, rack frames,
port-type-specific sockets and radio antennas. Wired links are curved tubes;
Wi-Fi uses radio glyphs and airborne packet markers without physical cables.
Wired packet playback follows the routed wires. Rack
patch leads use clear front/side channels with minimal slack. Connections to
other physical locations remain visible at labeled, clickable **To:** markers
in both 2D and 3D; the sidebar lists external device/port pairs.

**Background...** in the navigation bar sets, removes or tiles PNG backgrounds
for each logical workspace/cluster and physical location. The default 3D floor
follows its physical background. Backgrounds, cube materials and floor textures
all use the existing file explorer to browse PNGs. Background images are embedded
in `.netsim` and `.ptre` saves, with Undo/Redo that preserves simulation traffic.

Save as **.ptre** to retain cubes, 3D transforms and bundled custom textures.
The scene lives in `scene/physical.xml`, separately from `network.netsim`.
Save from a `.netsim` with 3D edits opens Save As with a `.ptre` filename;
the project API rejects lossy standalone saves. Scene edits support Undo/Redo
without restarting traffic. See [physical 3D details](doc/physical-3d.md).


Rack-mounted components move only vertically and snap to available units in the
42U rack. Use the Z handle, drag the component, or edit **Rack unit**. Rotation,
scale and lateral movement are locked while mounted. Full racks reject new
components; slot placement survives Undo/Redo and `.ptre` saves. Cable ends share
the socket layout and have connector plugs, continuous tube joins and a readable
minimum width when zoomed out.


The 3D floor uses the current physical view's image at its saved dimensions and
orientation. The **Base plane** selector changes it to a built-in material or
an imported PNG; choices are saved per location, and custom PNGs are bundled in
`.ptre`. 3D meshes use backface culling with consistent outward face winding.
