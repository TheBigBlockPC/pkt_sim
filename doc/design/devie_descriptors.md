# Device descriptors (`.ptdev`), version 1

Device descriptions live as editable source directories in [`devices/`](../../devices/README.md).
The standard-library Python packager validates them and creates one ZIP archive
with extension `.ptdev` per device. Files are at the archive root, with no wrapper
directory. Packaging needs Python 3.10 or newer and works offline.

The desktop app discovers packages in `assets/devices/` beside the executable
(or beneath `PKT_ASSET_DIR` when set). **Create & connect > Device catalog**
selects a model for canvas placement. Each new instance uses its packaged
identity, fixed ports and startup callback. The Device properties **Device** tab
renders package-defined controls and dispatches their Lua callbacks. Unknown or
invalid packages produce catalog warnings while other devices remain usable.

Switches and routers use the existing deterministic simulation and configuration
engine. Modems act as transparent Ethernet/coax bridges; DOCSIS signaling,
provisioning, PHY effects and negotiated bandwidth are not modeled. Hardware
technical specifications are visible metadata; port inventories, media, chassis
dimensions, panel positions and rack units drive the editor and 3D view.

## Source and archive layout

```text
devices/cisco-2960-24tt-l/        -> cisco-2960-24tt-l.ptdev
├── manifest.json
├── device.json
├── hardware.json
├── assets/
│   ├── icon.svg
│   ├── front.svg
│   └── rear.svg
├── ui/
│   ├── layout.json
│   └── interactions.lua
└── scripts/
    ├── startup.lua
    └── cli.lua
```

Panel artwork may also use PNG or WebP. Additional JSON, Lua, SVG, PNG, WebP and
Markdown files, including future module artwork under `assets/modules/`, are
included verbatim. Hidden files/directories, symlinks, special files and other
extensions are rejected so local scratch files cannot silently enter a package.
All JSON files must contain objects, use UTF-8, have unique keys and contain
finite numbers. References use relative POSIX paths and must resolve to regular
files inside the same source directory. Absolute paths, empty path components,
`.`/`..`, backslashes, colons, control characters and case-insensitive path
collisions are rejected.

## Manifest

```json
{
  "format": "ptdev",
  "format_version": 1,
  "id": "cisco-2960-24tt-l",
  "version": "0.1.0",
  "device": "device.json",
  "hardware": "hardware.json"
}
```

`format_version` is the integer schema version. `version` is the independent
three-integer package revision. `id` is a lowercase ASCII slug of letters,
digits and single separating hyphens. It must match the source directory name
and `device.json` identity. Output names are `<id>.ptdev`. Version 1 fixes the
identity and hardware documents to `device.json` and `hardware.json`.

## Device identity and provenance

`device.json` contains these required fields:

| Field | Meaning |
| --- | --- |
| `id` | Stable identity matching the manifest |
| `manufacturer`, `model`, `description` | Nonempty manufacturer/model identity and scope |
| `kind` | `switch`, `router` or `modem` |
| `assets.icon` | Relative icon asset path |
| `scripts.startup`, `scripts.cli` | Relative Lua callback paths |
| `ui.layout`, `ui.interactions` | Relative JSON layout and Lua interaction paths |
| `sources` | Nonempty array of `{title, url, sections}` manufacturer references |

Source URLs use HTTPS; `sections` identifies the tables or drawings supporting
the description. The packager checks their structure without fetching them.
The catalog contains factual summaries and original schematic art, with no
vendor firmware, logos, photographs or copied manuals. Referenced manufacturer
documents remain on their respective websites.

## Hardware

`hardware.json` separates physical construction from identity:

* `physical.mount`: `rack` or `desktop`.
* `physical.rack_units`: positive integer for rack devices, zero for desktop.
* `physical.dimensions_mm`: positive `width`, `height`, `depth`, excluding rack
  ears unless the manufacturer specification says otherwise.
* `physical.panels`: panel names (`front`, `rear`, `left`, `right`, `top`,
  `bottom`) mapped to artwork paths. Front and rear are required.
* `physical.geometry_notes`: nonempty explanation of drawing accuracy and
  any deliberately omitted connectors or modules.
* `specifications`: an object of device-specific technical facts, such as
  `mac_table_entries`, memory, expansion slots or DOCSIS channel counts.
  These are descriptive metadata, not simulator settings.
* `ports`: a nonempty array of individual fixed ports. Port IDs are unique
  within a device. A connector is represented even when no cable is connected.

For example:

```json
{
  "id": "GigabitEthernet0/1",
  "medium": "ethernet",
  "connector": "rj45",
  "role": "uplink",
  "position": {"panel": "front", "u": 0.87, "v": 0.59},
  "capabilities": {
    "speeds_mbps": [10, 100, 1000],
    "auto_negotiation": true,
    "poe": false
  }
}
```

`medium` supports `ethernet` (copper), `fiber`, `coax`, `wifi`, `serial` and
`usb`. `connector` names the physical connector or antenna. `role` is `lan`,
`wan`, `uplink`, `routed`, `console` or `auxiliary`; an RJ45 console connector
is serial, never Ethernet. Ethernet/fiber capabilities require positive
`speeds_mbps`; other capabilities may record duplex by speed, PoE, wireless
standards, serial baud rate or DOCSIS channel bonding. Port line rates are not
chassis routing throughput or a guaranteed internet service speed.

`position.u` and `position.v` are normalized panel coordinates in `[0, 1]`,
measured from the upper-left corner of the panel **as viewed from outside**.
The shipped coordinates and artwork are schematic approximations; dimensions
and port counts come from the cited specifications. Optional expansion cards,
power connectors and storage USB sockets are not implicitly network ports.
The router definitions describe base chassis with no installed modules.

## UI and Lua callback contract

`ui/layout.json` contains `views`, an array of objects with `panel`,
`background` (asset path), and `ports` (port IDs on that panel). Every declared
port must appear exactly once across the views. `actions` is
a nonempty array of unique action IDs. The host uses hardware coordinates for
connector hit targets and draws each view's `background`. `label` names the
panel tab. A view can declare a `port_interaction` object with `action`,
`description` and `enabled_when` (`always` or `powered`). Clicking a socket
passes its port ID as the callback's `target` argument.

`controls` is an ordered array of objects. Every control has a unique `id`, a
visible `label`, a `type` and a `description` used as a tooltip:

| Type | Additional fields | Interaction |
| --- | --- | --- |
| `button` | `action`, optional `enabled_when` | Dispatches the named action to the interaction script |
| `indicator` | `bind`, `on_text`, `off_text` | Reads a boolean from instance state using a JSON pointer, such as `/powered` |
| `terminal` | `handler: "cli"`, `placeholder` | Sends input to the declared CLI script and displays its returned text |

For example, a control can be added or relabeled without changing C++:

```json
{
  "id": "power",
  "type": "button",
  "label": "Toggle power",
  "description": "Turn this device on or off.",
  "action": "power-toggle",
  "enabled_when": "always"
}
```

The UI describes what a user can do and which handler receives the event.
Action semantics live in Lua, not in renderer button labels or hardcoded model
checks. The shipped `power-toggle`, `reset` and `port-toggle` actions change
instance state. Reset powers on and enables all ports while retaining addresses,
VLANs and routing configuration. The host validates all returned state before
applying it as one undoable edit. Power or administrative port changes reset
traffic; inspection commands leave the project and traffic untouched.

Each Lua file returns a function:

| File | Callback | Result |
| --- | --- | --- |
| `scripts/startup.lua` | `(device, hardware)` | New descriptor-local state table |
| `scripts/cli.lua` | `(state, line, device, hardware)` | Display text |
| `ui/interactions.lua` | `(state, action, device, hardware, target)` | Success boolean and optional error text |

The shipped scripts initialize `powered`, `hostname` and administrative port
state; expose `help`, `show version` and `show interfaces status`; and handle
power, reset and port toggle actions. CLI status is administrative state, not cable link state.
They are educational callbacks, not vendor OS implementations. They do not
implement packet forwarding, configuration persistence, routing protocols or
DOCSIS signaling. The host applies power and port administration to the existing simulation and
keeps IOS shutdown commands synchronized. CLI callbacks are read-only: their
returned display text is used and scratch-state changes are discarded.

The implemented runtime creates a fresh Lua 5.4.9 interpreter per callback,
with an 8 MiB allocation limit and a 200,000 instruction limit. Source text only
is accepted; bytecode is rejected. `ipairs` and explicitly selected pure
string/table operations are exposed. Filesystem, network, process, environment,
package loading, debug, metatable and dynamic-code APIs are unavailable.
Metadata is supplied as disposable copies; script writes cannot change the
immutable loaded definition or another instance. The returned instance state
must contain boolean `powered`, text `hostname`, and an exact map of port IDs to
objects with boolean `admin_up`. State is limited to 64 KiB, 8,192 values and
24 nested levels; tables use string keys. Script failures leave the model and
undo history intact. The packager validates data without executing Lua.

The attached package bytes and instance state persist in native `.netsim` and
`.ptre` saves. Reopening validates the package and state without running startup
again. Reopening and undo therefore preserve addressing, power and disabled
ports without requiring the original catalog files. Imported Packet Tracer
scripts and arbitrary ancillary PTRE files remain inert.

The archive loader limits compressed and total expanded contents to 16 MiB and
128 entries before allocating entry data. JSON and Lua sources are each limited
to 1 MiB; JSON nesting is bounded. Native project opens remain transactional.
SVG shapes are rasterized in memory; the UI draws text labels and socket targets.
PNG, JPEG (existing project images) and WebP decoding share renderer image-size
limits. Textures are never fetched from URLs or extracted onto the filesystem.

## Packaging and verification

From the repository root:

```sh
python3 tools/package_devices.py --check
python3 tools/package_devices.py
python3 tools/package_devices.py cisco-1941 netgear-cm500 --output /tmp/ptdev
python3 -m unittest tests.test_device_descriptors -v
```

The default source root is `devices/`; default output is `build/devices/`.
`--source PATH` selects another catalog. Device arguments select directory
names; omitting them packages all immediate device directories. Paths default
relative to the repository containing the script, so it can run from another
working directory. `--check` writes nothing and requires no build dependencies.

The script validates the full selected catalog before writing outputs, exits
nonzero with a diagnostic on invalid inputs, and atomically replaces each
archive. Outputs must be outside the source tree. Archive entries are sorted,
use DEFLATE compression, a fixed 1980 timestamp and fixed regular-file
permissions. Source bytes are preserved, and repeated builds with the same
Python/zlib toolchain are byte-identical regardless of file timestamps or
source permissions. Generated archives stay in ignored `build/` by default.
CMake runs the packager automatically, including direct `pkt_app` target builds,
with output in `<build>/bin/assets/devices/`. It prunes stale `.ptdev` outputs
after successful full-catalog validation. Windows installation and CPack include
that generated directory alongside other assets. The PowerShell/batch build
uses this same CMake target. Python is needed on the build host; the portable app
has no Python or external Lua requirement. The standalone packaging command
remains available without a C++ build.

CTest's `device_runtime` regression covers package validation, startup/CLI/actions,
Lua capability denial and limits, forwarding, coax bridges, IOS synchronization,
undo/redo and portable saves. `device_ui` drives actual catalog placement,
package-defined extra controls, port clicks, terminal input, SVG images and
front/rear 3D cable anchors under Xvfb. The existing editor and simulation
regressions run alongside these tests.

## Optional 3D body

`hardware.json` may include `physical.model`, a relative path to a `.glb`,
`.obj` or `.ply` included in the package, for example `"model": "assets/body.glb"`.
The packager accepts GLB, OBJ, PLY, MTL, JPG and JPEG members in addition to existing
asset types. Keep OBJ material libraries and PNG/JPEG textures beside or below
the model file and use relative references. The runtime imports the model from
archive bytes, without extraction or filesystem/network access. Invalid models
or missing dependencies reject that descriptor with a catalog diagnostic.
Existing descriptors continue using procedural bodies.

The body fits `physical.dimensions_mm` in the 3D view. Existing port panel
coordinates, rack units and mount rules remain authoritative. Model files use
metres and Y up; import converts to Z up. Parts retain their names and base-color
textures and can receive per-instance texture overrides in the scene editor.
Packages remain embedded in saved instances, so model rendering is independent
of the installed catalog. See [supported model features](../physical-3d.md#imported-3d-models).
