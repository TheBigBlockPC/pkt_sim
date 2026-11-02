# Packet Atlas

A Pygame desktop app for opening Cisco Packet Tracer `.pkt` files and exploring
their saved networks. The reader is implemented from the behavioral documentation
in [PTRE](../PTRE/README.md). Packet Tracer itself is not required.

## Run

Run the commands below from the repository root.

Requires Python 3.10+, Pygame 2.5+, and **Libgcrypt 1.8+** for modern encrypted
files. On Debian/Ubuntu, the system packages work without a Python virtualenv:

```sh
sudo apt install python3-pygame libgcrypt20
python3 main.py
```

Alternatively, install the Python dependency into a virtualenv (Libgcrypt remains
a system dependency):

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
.venv/bin/python main.py enterprise-network.pkt
```

You can also launch with `python3 -m pkt_viewer`. Paths containing spaces need
quotes:

```sh
python3 main.py "4 Campus network design.pkt"
```

On macOS, install Libgcrypt with `brew install libgcrypt`. If the dynamic loader
cannot find it, set `PKT_LIBGCRYPT` to its full library path. On Windows, provide
a compatible Libgcrypt DLL and its dependencies and set `PKT_LIBGCRYPT` to the
DLL path. Windows and macOS have not been tested. Plain XML and legacy saves
can be read without Libgcrypt.

## Explore

- Use **Open file**, **Ctrl+O**, or drag a file onto the window. The built-in
  browser supports folders and typed paths; it does not require Tkinter.
- Zoom with the mouse wheel or `+` / `-`. Drag the background to pan;
  middle/right drag also pans.
- Click devices or cables for details. The device sidebar scrolls independently.
- Hover over a device icon, sidebar entry, or physical rack row for a capability
  card after a short pause. It shows saved module-port totals and types, routing
  / switching roles, wireless radio role and SSID, and separate USB / Bluetooth
  counts. Unknown port types stay explicit. Radio capability comes from saved
  hardware ports; saved wireless profiles alone do not establish installed radio
  hardware. These counts describe the saved inventory, not free/connected ports.
- **Overview**, **Ports**, and **Config** show saved metadata, physical-port
  state, cable interface labels, VLANs, and running/startup configuration lines.
  Scroll inside the inspector to read longer content.
- The top-left **Physical** tab (or **P**) opens the saved physical workspace.
  Navigate the location tree or click locations on the map to enter cities,
  buildings, wiring closets, and racks. **Up** / **Backspace** returns to the
  parent; **Root** shows the top-level locations. Zoom and pan work in both views.
- Racks show a schematic inventory in serialized child order, with selectable
  devices. This order is not interpreted as rack-unit numbering. Other scenes
  use saved parent-local X/Y values; overlapping objects are separated for
  display. **Fit scene** frames the current location; **Fit all** includes
  distant utility objects. The logical camera and display positions are retained
  when switching workspaces.
- Each device also has a **Physical** inspector tab showing its resolved location,
  original placement fields, slot/subslot values, and module/slot/port hierarchy.
  Physical search can focus a device inside its saved container. Devices with
  unresolved physical paths appear under **Unplaced devices**.
- `/` or **Ctrl+F** searches names, device families, models, saved IPv4 values,
  reference IDs, and SSIDs. **Enter** focuses the first result. **Esc** clears
  search or selection.
- **F** fits network devices. **Shift+F** fits all devices, including distant
  power-distribution objects. The minimap always includes every device; click it
  to center the view on a location. Labels that overlap are hidden until hovered
  or selected.
- Drag a device to rearrange the display; **R** restores the saved positions.
  Display changes do not write to the source file.
- **L** toggles cable port labels, **N** toggles saved text notes, and **F1**
  shows help.
- Activity `.pka` files expose their ordered current, initial, answer, and any
  additional snapshots. Use the snapshot button or **Tab** to cycle through them.

Family colors distinguish device types. An amber device dot indicates a saved
power-off flag; red cables indicate a saved false functional flag. These are
serialized values, not live connectivity tests. Devices without cable records
remain visible. Matching wireless SSIDs do not create inferred links.

## Reader behavior

The app supports the documented modern Twofish-EAX, legacy size-prefixed zlib,
and plain XML profiles. It uses Libgcrypt's native Twofish-EAX implementation
and checks the complete 16-byte tag before accepting modern plaintext. See the
[Libgcrypt API reference](https://www.gnupg.org/documentation/manuals/gcrypt/Working-with-cipher-handles.html).

`pkt_viewer.load(path)` returns a `Document` with the **exact decompressed
payload bytes**, the complete ordered XML tree (including unknown branches,
attributes, text, tails, comments, and repeated siblings), the successful input
profile, diagnostics, and derived network snapshots. Devices and links carry
indexed source XML paths. Hardware-port names are not guessed; explicit interface
names come from cable records. Duplicate or missing saved device IDs and unknown
endpoint structures remain unresolved with diagnostics.
Each snapshot also exposes `physical`: the complete ordered location hierarchy,
parent/child relationships, source XML paths, and device placements joined by
the full saved UUID path. Names and `ORIGINAL_DEVICE_UUID` are not used as join
keys. Physical diagnostics identify missing or ambiguous paths.

The documented `0x03` banner delimiter is retained in both original bytes and
the derived UTF-8 XML tree, with a compatibility diagnostic. Other malformed XML
is rejected. Input and actual decompressed output are bounded to 512 MiB by
default; callers can pass `max_bytes` to `load` or `decode`. Length mismatch,
bad zlib checksums, truncated/trailing/concatenated streams, DTD/entity
declarations, and excessive XML depth or element counts are rejected. Embedded
scripts, HTML, certificates, object paths, and simulated files remain inert data.

This is a **saved-topology viewer**, not a Packet Tracer simulation or grading
engine. Saved logical positions, text notes, and physical locations are displayed.
Racks use a schematic representation; external background artwork, custom
embedded artwork, drawing shapes, physical cable routing, and simulator-specific
behavior are not rendered. Referenced background files are never opened.
Undocumented link structures are retained rather than guessed.
Compatibility is bounded to the PTRE specification and the tested fixtures.

## Verify

```sh
python3 -m unittest discover -v
python3 main.py enterprise-network.pkt --inspect
SDL_VIDEODRIVER=dummy python3 main.py enterprise-network.pkt --screenshot /tmp/network.png
```

`--inspect` prints inventory JSON without importing Pygame or opening a window.
`--screenshot` captures a rendered PNG after decoding and exits; `--frames N`
can also limit a GUI run for smoke tests. No output overwrites a source save file.
GUI verification in this workspace used SDL dummy/offscreen rendering; a live
desktop display was not available.

The included enterprise fixture is checked against the documented payload
SHA-256, 29 devices, 21 resolved cables, 88 hardware ports, and four running
configurations. The included campus fixture has 45 devices and 41 resolved
cables. Synthetic tests cover legacy/plain inputs, activity snapshot ordering,
preservation, ambiguous links, malformed input, resource bounds, physical UUID
joins, location/rack navigation, and GUI events. All 74 device placements across
the supplied files resolve to their saved physical nodes.
