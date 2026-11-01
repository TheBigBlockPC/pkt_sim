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
memory; paths are never extracted. Compressed and total expanded archive sizes
are limited to 512 MiB, manifests to 1 MiB, and entry count to 10,000.
Invalid opens leave the active project untouched.
