# Format
File extension: .ptre
container: zip

internal folder structure:
```text
network.ptre
│
├── manifest.json
├── network.netsim
│
├── assets/
│   ├── images/
│   ├── icons/
│   └── backgrounds/
│
├── machines/
│   └── ...
│
└── extensions/
    └── ...
```

manifest.json: file metadata
network.netsim: the network itself, can reuse the netsim export code

assets: the included assets
machines: reserved for future use (actual virtual machines, planned for way later)
extensions: reserved for future use

## C++ implementation (version 1)

`pkt_app` opens and saves `.ptre` projects through `pkt::NetworkProject`.
New projects default to `.ptre`; standalone `.netsim` import/export remains
available. Saving uses a same-directory temporary file and atomic rename.

The root `manifest.json` is a UTF-8 JSON object:

```json
{
  "format": "ptre",
  "version": 1,
  "name": "My network",
  "network": "network.netsim"
}
```

`format`, `version`, and `network` are required and checked before loading.
`name` is descriptive metadata; the network title in `network.netsim` is
authoritative. Unknown metadata fields survive resaving a loaded package.

`network.netsim` uses the existing version 1 NETSIM XML serializer. Image-bank
entries retain their place in the model, reference archive-relative asset paths,
and have empty byte fields on disk. Image bytes live in `assets/images/`,
`assets/icons/`, or `assets/backgrounds/`. Inline backgrounds and available
external PNG/JPEG references are bundled too. Opening restores the image bytes
in memory, so rendering and standalone `.netsim` export work without extraction.
Imported source XML, configurations, all snapshots and topology are retained.

Ancillary archive entries, including unused assets and files under `machines/`
and `extensions/`, survive opening, editing and resaving as `.ptre`. Reserved
contents are inert. Standalone `.netsim` export contains the network and images;
it does not represent reserved package files.

Archives use ordinary ZIP32 with stored or raw-deflate entries and CRC-32.
Both compression methods, ZIP comments and data descriptors are accepted.
ZIP64, encryption, multi-disk archives, symlinks, duplicate or unsafe paths,
overlapping entries and corrupt checksums are rejected. Contents are read in
memory; paths are never extracted. Project archives use the available system memory up to the ZIP32 format
limits (32-bit sizes/offsets and fewer than 65,535 entries). Manifests remain
limited to 1 MiB.
Invalid opens leave the active project untouched.


## Physical 3D scene (optional)

`scene/physical.xml` stores physical decoration and equipment transforms separately
from `network.netsim`. Its root is `<PHYSICAL_SCENE version="1">`. Cube records
have `id`, `location` (physical node UUID, or `unplaced`), `name` and `texture`.
Device records use `ref` to join a saved device reference ID. Both record types
store `x/y/z`, `rx/ry/rz`, and `sx/sy/sz` attributes. Position uses metres with
Z up; Euler angles use degrees in X, Y, Z order. Scale must be positive.
Imported network X/Y map to scene X/-Y at 100 network units per metre.
Rack equipment transforms are local to the rack, so navigating into it retains
placement. Physical device X/Y and rack-slot mirrors also remain available to
the 2D view in `network.netsim`.

Cube textures are built-in names (`concrete`, `wood`, `metal`) or PNG entries
under `assets/textures/`. Custom PNG bytes are bundled in the archive and read
in memory; original files are unnecessary on reopen. Existing packages without
a scene entry load an empty scene. Invalid scene data or missing referenced
textures rejects the open transaction. `.netsim` cannot represent scene data;
the project API rejects a standalone save that would discard it.


Optional `<floor location="physical-node-uuid" texture="wood"/>` records in
`scene/physical.xml` override the base plane per location. No record means
`physical`: the resolved 2D physical-view image, with the same dimensions,
orientation and tiling. Other values are `concrete`, `wood`, `metal`, or an
archive-relative PNG path under `assets/textures/`. Floor PNG bytes use the same
bundling and validation rules as cube textures. Missing referenced assets and
duplicate floor locations reject the open transaction. Floor-only edits also
require `.ptre`; `.netsim` cannot represent them.

## Imported model assets

A scene `<cube>` may include `model="assets/models/model-N.pmesh"`; it then
represents a model instance instead of a cube. Its transform and location retain
the same meaning. Optional `<part index="0" texture="assets/textures/custom-N.png"/>`
children override individual model parts. `<device_model ref="device-reference"
model="assets/models/model-N.pmesh">` records assign a custom body to equipment
and accept the same part children. Omitting `model` on a device model record
applies its overrides to the model embedded in the device's descriptor package.
Models and their part indices are checked before replacing the active project.

Each `.pmesh` is a self-contained ZIP with `mesh.json` and optional `image-N`
entries containing original PNG/JPEG bytes. The JSON object has `version: 1` and
`parts`; each part has `name`, `color` (RGBA), `double_sided`, optional `image`
(member name), and `vertices`. Vertices are expanded triangles, each represented
by eight numbers: XYZ position, XYZ normal, UV. Colored vertices append four
RGBA values in the 0–1 range (12 numbers total); older eight-number records
load with white vertex color. Vertex and part colors multiply when rendering. Geometry is centred, in metres,
with Z up. Bounds are derived on load. No source filenames or filesystem paths
are needed. There is no model-specific vertex or expanded-byte cap; storage
uses available resources within the ZIP32 representation limits.

Device descriptor packages already travel with network instances, including
optional model files and their dependencies. Scene custom models and part
texture overrides require `.ptre`; standalone `.netsim` saves reject them.
