# Physical 3D view

The C++ app offers a perspective view of the current physical location. Toggle
with **V** in Physical mode, use the navigation bar's **2D / 3D** button, or
launch with `--3d`. Logical mode and the initial top-down physical map retain
their existing cameras; racks retain their front-view 2D inventory.

| Input | Action |
| --- | --- |
| Right drag | Look around |
| Right mouse + W/S, A/D | Fly forward/back, left/right |
| Right mouse + Q/E | Move down/up along world Z |
| Shift while flying | Triple movement speed |
| Middle drag | Pan in the camera plane |
| Alt + left drag | Orbit around a point five metres ahead |
| Wheel | Dolly forward/back |
| F | Frame equipment, containers and decoration |
| G / R / S | Select Move / Rotate / Scale gizmos |
| Ctrl while manipulating | Snap position (0.1 m), rotation (15°), scale factor (0.1) |
| Esc while manipulating | Cancel the drag |
| Left click | Select equipment/cube or enter a container |
| Left drag on equipment/cube | Move on its horizontal plane |
| Double-click equipment | Open device configuration |
| Delete | Delete the selected cube or device |
| Ctrl+Z / Ctrl+Y | Undo / Redo |

Z is up. The axis compass follows the camera. Coordinates are metres; imported
X/Y values map to X/-Y at 100 units per metre. The renderer uses each physical
container's local frame. Rack equipment uses rack-local transforms that remain
consistent when viewed from the room or inside the rack.

## Equipment and cables

Procedural geometry comes from device family, physical placement and saved port
inventory: desktop monitors/towers, laptops, servers, network chassis, racks,
sockets and radio antennas. Port count controls panel layout; copper, fiber,
serial, USB and wireless ports have different details. These are generic visual
models, rather than exact replicas of manufacturer hardware. Saved rack slots
and inventory order supply default heights where no 3D override exists.

Lighting, chamfered chassis edges, multisample antialiasing (when available),
small PNG materials and contact shadows provide inexpensive depth cues. Cable
meshes follow curved paths to device port panels. Wi-Fi uses radio glyphs and
airborne packet markers, with no physical cable or connector between radios.
Rack patch leads run out from their sockets to a clear front plane and through
side channels, with small rounded corners and no vertical sag. Other runs have
only modest slack. Socket anchors match the port-panel layout, including
multiple rows and transformed equipment. Simulation packet markers travel along
these same paths. Sockets and cable ends share the same layout, including
multiple port rows and transformed devices. Capped continuous cable meshes,
connector plugs and a minimum-width depth-tested stroke keep leads attached and
readable when zoomed out. Bright cable colors have a dark contrasting edge;
selecting or hovering over equipment highlights its attached leads in gold.
Routing reuses clear lanes, checks clearance along rounded cable segments, and
adds small rounded detours at crowded crossings. Routes are cached during camera
movement and packet playback and update when equipment moves. Routing is best
effort in crowded layouts; collapsed destinations still share a socket, and
overlapping saved socket positions cannot always be separated. This is illustrative cable
routing; it does not reconstruct Packet Tracer's saved physical cable routes.

## Rack-mounted equipment

Equipment placed inside a rack stays on its rails. Both body dragging and the
move gizmo adjust only height, snapping to free rack units regardless of the
ordinary Snap toggle. **Rack unit** in the bottom panel provides direct slot
selection. Lateral movement, rotation and scaling are disabled while mounted;
the project model enforces the same rules for numeric edits and saved overrides.
The generic rack has 42 units, each 44.45 mm high, numbered from the top. Network
chassis occupy 2U and generic host/server chassis 5U. Placement respects their
whole height, avoids occupied units, and rejects additions to a full rack.
Catalog devices use their declared chassis dimensions and rack units (the
bundled 2960 models occupy 1U, and the 1941/2911 occupy 2U). Desktop modems
cannot be placed on rack rails. Front/rear artwork and socket anchors come from
the package hardware definition; rear connectors face away from the front panel.
Legacy detached transforms are normalized on load. Room view and rack view use
the same slot placement; Undo/Redo and package saves preserve it.

## Connections between physical locations

Connections remain visible when the peer is inside a collapsed container or
outside the current location. External peers terminate at purple **To:** markers
labeled with their destination. Click a marker to enter that location. This works
in 2D and 3D, including connections to parent locations, other rooms, deeper
containers and unplaced devices. **External connections** in the location sidebar
lists the actual device and port pairs and can focus a remote endpoint. Markers
are generated from cables; they do not add objects or links to the project.

## Decoration and editing

The bottom panel's **Add cube** places a unit cube near the centre of the view.
Cubes belong to the active location. Select one in the scene or the object
selector, edit XYZ position, Euler angles or XYZ scale, then **Apply transform**.
Unmounted equipment supports the same transform controls. Select **Move [G]**, **Rotate [R]**
or **Scale [S]** in the scene toolbar to manipulate an object directly. Move has
world XYZ arrows and XY/XZ/YZ plane handles; rotation has Euler-axis rings; scale
has local XYZ handles and a white centre handle for uniform scaling. Handles
stay a usable size while zooming. **Snap** or holding **Ctrl** enables snapping.
**Esc** cancels a drag. Each completed drag is one Undo step, with live preview
and no simulation reset. Rotation is applied X, Y, Z;
scale is local to the object. Dragging retains height. Rack height changes also
update the saved slot used by the 2D inventory.

**Materials...** offers concrete, metal and wood, and **Import PNG...** opens
the existing file explorer, filtered to PNG images. The dialog also renames cubes. The default
materials are in `assets/textures/`; rebuild them with
`python3 tools/generate_scene_textures.py` (Pillow). Custom images follow the
renderer limits: 32 MiB encoded, 8192 pixels per side and 16 megapixels total.

Save as `.ptre` for portable decoration and textures. `scene/physical.xml` and
`assets/textures/` are independent of `network.netsim`. Standalone `.netsim`
saves cannot carry the scene; Save opens a `.ptre` Save As dialog when needed.
Scene-only editing and its Undo/Redo preserve simulation playback.

## Verification

```sh
cmake --build build
xvfb-run -a build/bin/pkt_scene3d_regression "$PWD"
xvfb-run -a build/bin/pkt_app samples/basic-lan.netsim --3d \
    --screenshot /tmp/physical-3d.bmp
```

The regression checks projection/ray agreement, rotated-box picking, actual
cube/device clicks and drags, the Add cube button, geometry Undo/Redo, PNG
portability after removing the original file, package round trips, rejection of
invalid transforms/missing textures, OpenGL errors and returning to 2D/logical
views. Existing renderer and editor regressions cover the unchanged network UI.


`pkt_physical_tools` additionally checks constrained gizmo drags, rotation and
scale on rotated objects, uniform scale, snapping, cancellation, one-step Undo,
equipment manipulation, sampled rack cable clearance, and clickable hierarchy
markers in both physical views.


`pkt_rack_connections` checks mounted rail/height restrictions, rack-unit
occupancy, full-rack rejection, legacy transform repair, live constrained drag
previews, exact socket endpoints for transformed multi-row chassis, framebuffer coverage
of thin cable runs, and wireless
packet delivery without a physical cable path.

`pkt_cable3d_regression` checks clearance between 24 reversed rack patch leads
(including their socket fan-outs), room-level crossings, exact socket attachment,
camera-independent routes, and rerouting after equipment moves and Undo.


## Floor and face culling

The 3D base plane defaults to the current physical view's image, including
embedded images and the same fallback artwork. Its dimensions and top-left
orientation match the 2D map; saved tiling is respected. Locations without a
physical image use the concrete/grid fallback.

The on-canvas **Base plane** selector offers **Physical view image (default)**,
**Concrete**, **Wood**, **Metal**, and imported PNG textures. **Import PNG...**
opens the same PNG file explorer and bundles the bytes in the `.ptre` package. Floor choices
are per location, support Undo/Redo and preserve active simulation playback.
Return to the default entry to follow the physical view's image again.

Backface culling is enabled for the 3D world with outward, counterclockwise mesh
faces, including chassis bevels and cable sides/caps. It is disabled for screen
labels, controls and the 2D scenes. The floor is one-sided and hidden from below.
`pkt_floor_regression` checks actual floor pixels for image alignment, the hidden
underside, chassis visibility from six directions, the real selector UI, and
portable floor textures after removing the original PNG.

## Backgrounds in every view

**Background...** in the navigation bar sets an image for the current logical
workspace/cluster or physical location, including cities, buildings, rooms and
racks. **Choose PNG...** uses the project file explorer with a PNG filter, folder
navigation and an optional **Show all files** toggle. **Remove** clears the image;
**Tile image** repeats it. Each container keeps its own choice. The default 3D
base plane follows the physical background; a floor texture override remains
independent. Backgrounds are embedded in both `.netsim` and `.ptre` saves. Changes
and Undo/Redo refresh images immediately and preserve running simulation traffic.

`pkt_background_browser` exercises the actual PNG explorer for backgrounds,
cube materials and floor textures, including folder navigation, filtering,
cancellation, malformed files, independent nested locations, image-cache refresh,
Undo/Redo, tiling and native saves after deleting the source PNG.
