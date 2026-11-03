# Editable device catalog

Each directory is the complete source for one `.ptdev` ZIP package. Edit its
JSON, Lua or original SVG artwork directly, then run:

```sh
python3 tools/package_devices.py --check
python3 tools/package_devices.py
```

Packages appear in `build/devices/`. Select devices by directory name, for
example `python3 tools/package_devices.py cisco-1941 netgear-cm500`.
Python 3.10+ is the only dependency. No network access is needed to package.

| Directory | Device | Fixed network ports |
| --- | --- | --- |
| `cisco-2960-24tt-l` | Cisco Catalyst WS-C2960-24TT-L | 24 Fast Ethernet, 2 copper Gigabit uplinks |
| `cisco-2960-48tt-l` | Cisco Catalyst WS-C2960-48TT-L | 48 Fast Ethernet, 2 copper Gigabit uplinks |
| `cisco-1941` | Cisco CISCO1941/K9 | 2 copper Gigabit routed ports |
| `cisco-2911` | Cisco CISCO2911/K9 | 3 copper Gigabit routed ports |
| `netgear-cm500` | NETGEAR CM500 | 1 Gigabit Ethernet, 1 coax; DOCSIS 3.0 16x4 |
| `netgear-cm600` | NETGEAR CM600 | 1 Gigabit Ethernet, 1 coax; DOCSIS 3.0 24x8 |

Manufacturer documents and supporting sections are recorded in each
`device.json`. Port counts and hardware facts are paraphrased from the
[Catalyst 2960 data sheet](https://www.cisco.com/c/dam/en_us/solutions/small-business/products/routers-switches/catalyst-2960-series-switches/2960LAN_DS.pdf),
[1941 data sheet](https://www.cisco.com/c/en/us/products/collateral/routers/1900-series-integrated-services-routers-isr/data_sheet_c78_556319.html),
[2900 data sheet](https://www.cisco.com/c/en/us/products/collateral/routers/2900-series-integrated-services-routers-isr/data_sheet_c78_553896.html),
[CM500 data sheet](https://www.downloads.netgear.com/files/GDC/datasheet/en/CM500.pdf)
and [CM600 data sheet](https://www.downloads.netgear.com/files/GDC/datasheet/en/CM600.pdf).
Model names identify the described hardware; the catalog includes no vendor
firmware or downloaded artwork. SVG panels and port coordinates are original,
approximate schematics. `hardware.json` records geometry caveats and omitted
connectors; the CM600 source sheet has conflicting inch/metric dimensions, so
that descriptor explicitly uses the published inch dimensions converted to mm.

Normal CMake builds also generate the catalog under `bin/assets/devices/`, and
Windows portable builds include it. Choose **Device catalog** in the app's
**Create & connect** palette, place a model, then double-click it and open the
**Device** tab. Its layout declares buttons, indicators, terminal and panel socket
interactions. Lua callbacks apply power/reset/port state to the network model;
the inspection terminal reads current administrative state. Package bytes and
state travel with native project saves. See the
[format and runtime contract](../doc/design/devie_descriptors.md) for file fields,
validation rules, callback signatures and the implemented Lua sandbox.

Optional `hardware.json` field `physical.model` supplies a packaged GLB, OBJ or PLY
body for the 3D view. Include material libraries and PNG/JPEG dependencies in
the source directory. See [optional 3D bodies](../doc/design/devie_descriptors.md#optional-3d-body).
