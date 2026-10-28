# Serialized network data model

This is Agent A's description of serialized input data, rather than application
implementation structure. The examples and counts describe the investigated
enterprise document: root `PACKETTRACER5`, version `9.0.0.0810`, no root attributes
or XML namespaces. Its exact payload is 1,332,298 bytes, SHA-256
`1cecc24d9bccdffb988afe316e07d7d42bff4876c95df85ba64236e50f543447`.

Observed inventory: 29,909 elements, 863 attribute occurrences, 1,182 distinct
absolute element paths, maximum nesting depth 15. These counts are validation
observations, not universal schema constraints. A field absent in this example
may occur in other device families or versions. Preserve unknown fields. Saved
state does not prove that a device booted, carried traffic or acquired a lease.

The byte container is specified in `file-format.md`; activity containment is
specified in `activity-format.md`. No accompanying executable, implementation,
script payload, or analysis evidence is needed to read these specifications.

## Top-level structure

Paths below are relative to `/PACKETTRACER5` unless explicitly absolute.

| Root child | Observed purpose and contents |
|---|---|
| `VERSION` | Producer version string, `9.0.0.0810`. |
| `PIXMAPBANK` | One `IMAGE`, whose `IMAGE_PATH` and `IMAGE_CONTENT` are empty. |
| `MOVIEBANK` | Empty in this fixture. |
| `NETWORK` | `DEVICES`, `LINKS`, empty `SHAPETESTS` and empty `DESCRIPTION`. |
| `SCENARIOSET` | One `SCENARIO` named `Scenario 0` with an empty description. |
| `OPTIONS` | 76 direct child sections: preferences, application/service settings, external-app state, certificates, font/color choices and assessment-tree preferences. |
| `PHYSICALWORKSPACE` | Home-rack settings, recursive physical `NODE` tree, grid settings and three notes. |
| `FILTERS` | Protocol switches as attributes such as `ARP="yes"`, plus `ACL_FILTERS` and `CUSTOM_TYPE_FILTERS`. |
| `CLUSTERS` | One `ROOTCLUSTER` named `Root`, with `CLUSTERID` `1-1`. |
| `LINES`, `RECTANGLES`, `ELLIPSES`, `POLYGONS` | Empty drawing containers. |
| `USER_PROFILE` | `NAME`, `EMAIL`, `ADDITIONAL_INFO` fields. |
| `MULTIUSER` | `REMOTE_NETWORKS`, `PORT_VISIBILITY`. |
| `GEOVIEW_GRAPHICSITEMS` | Four `ParentPhyObject` entries; separate from topology devices. |
| `SCRIPT_MODULE` | Document-associated application metadata, password/open-if-denied fields, script/interface sections and custom interfaces. |
| `CODE_TESTING` | Empty. |
| `COMMAND_LOGS` | 260 hexadecimal `LOG_ENTRY` records. |
| `CEPS`, `EXT_PORT_MGR` | Empty. |

Attribute spelling and case matter. Examples include lower-case `model`, `customModel`, `translate`, `class`, `number`, `name`, `rspan`, `isanim` and camel-case `isOriginalSize`. Do not normalize tags: `ParentPhyObject`, `Firmware_Version`, `PTP_ENALBED` and `SUB_SLOT` occur with their literal spellings.

## Device objects and stable references

Each network device is `NETWORK/DEVICES/DEVICE`, with `ENGINE` and `WORKSPACE` children. There are 29 devices:

| `ENGINE/TYPE` text | `TYPE/@model` | Count |
|---|---|---:|
| `Router` | `2911` | 2 |
| `Switch` | `2960-24TT` | 2 |
| `AccessPoint` | `AccessPoint-PT` | 3 |
| `Pc` | `PC-PT` | 12 |
| `Laptop` | `Laptop-PT` | 3 |
| `Printer` | `Printer-PT` | 3 |
| `Pda` | `SMARTPHONE-PT` | 3 |
| `Power Distribution Device` | `Power Distribution Device` | 1 |

`ENGINE/NAME` is the display label, such as `Router0`, `Switch0`, `Access Point SALES` or `ISP Router`. `ENGINE/SYS_NAME`, when present, is separate: Router0 has display name `Router0` and system name `Router`. Preserve both. `ENGINE/TYPE/@customModel` is `2960 IOS15` on the two switches and empty on the other observed device types.

`ENGINE/SAVE_REF_ID` is the join key used by cable endpoints. Preserve its full text, including the `save-ref-id:` prefix; do not assume that a device name, physical UUID, integer position or memory address is interchangeable with it. All 29 IDs are distinct in this fixture. Example: Router0 is `save-ref-id:4750705019819191009`; Switch0 is `save-ref-id:2137879314830516045`.

Every observed engine also has `POWER`, `DESCRIPTION`, `MODULE`, `CUSTOM_VARS`, `CUSTOM_INTERFACE`, `SYS_CONTACT`, `SYS_LOCATION`, `COORD_SETTINGS`, `SERIALNUMBER`, `EXT_ATTRIBUTES`, `USB_PORT_COUNT`, `TEMPLATE_CREATION_TIME`, `IGNORE_TEMPLATE_CREATION_TIME`, `STARTTIME`, `STARTSIMTIME`, `USER_APPS` and `IGNORED_VERSION`. Other sections depend on the device family. Router/switch engine branches include configurations, file manager, boot/configuration-register settings, license/security data, VLAN and VTP state. Host branches include DNS, DHCP, wireless/cellular, ACL, terminal, PPPoE, locks, HTML/GUI and other desktop/application state. Access points instead have a wireless-server branch.

Treat fields such as `STARTTIME` as stored numbers unless the binary reader or additional evidence establishes the unit/epoch. The fixture alone does not establish whether every numeric enum is stable across versions.

## Module/slot/port hierarchy

Hardware is recursive, for example:

```text
DEVICE/ENGINE/MODULE
  TYPE
  MODEL
  SLOT (repeated, ordered)
    TYPE
    MODULE (optional)
      TYPE
      MODEL
      SLOT (optional, repeated)
      PORT (optional, repeated)
```

An empty `SLOT` with only `TYPE` is meaningful. A module may contain several direct `PORT` children. On Router0, the three physical Ethernet ports are at `ENGINE/MODULE/SLOT/MODULE/PORT`. Do not hard-code only this depth for other devices: recursively walk module/slot branches and retain the indexed structural path. Under an `ENGINE`, `.//MODULE/PORT` selects observed module ports while avoiding `DHCP_CLIENT/.../PORT`, which is a textual interface reference rather than a hardware object. There are 88 module-port objects here: 66 `eCopperFastEthernet`, 10 `eCopperGigabitEthernet`, six `eHostWirelessN`, three `eAccessPointWirelessG` and three with an empty `TYPE` (cellular-related host slots). `BLUETOOTH_PORT` is a separate tag and is not included in this count.

The port objects expose, according to model:

- Physical/interface state: `TYPE`, `POWER`, `MEDIATYPE`, `PINS`, `FIBERMULTIMODE`, `BANDWIDTH`, `SPEED`, `FULLDUPLEX`, `AUTONEGOTIATEBANDWIDTH`, `AUTONEGOTIATESPEED`, `AUTONEGOTIATEDUPLEX`, `MACADDRESS`, `BIA`, `CLOCKRATE`, `CLOCKRATEFLAG`, `DESCRIPTION`, `TIMEOUT`, `UP_METHOD`.
- Addressing: `IP`, `SUBNET`, `PORT_GATEWAY`, `PORT_DNS`, `PORT_DHCP_ENABLE`, `DHCP_SERVER_IP`, `IP_UNNUMBERED`, `MANAGEMENT_INTERFACE`.
- IPv6: `IPV6_ENABLED`, `IPV6_ADDRESS_AUTOCONFIG`, `IPV6_PORT_GATEWAY`, `IPV6_PORT_DNS`, `IPV6_LINK_LOCAL`, `IPV6_DEFAULT_LINK_LOCAL`, `IPV6_PORT_DHCP_ENABLED`, `IPV6_ADDRESSES`, `ND_SUPPRESSED`, `ND_IPV6_DNS_ADDRESSES`.
- Access control and host behavior: `ACL_IN_ID`, `ACL_OUT_ID`, `ACLv6_IN_ID`, `ACLv6_OUT_ID`, `PC_FIREWALL`, `PC_IPV6_FIREWALL`.
- Radio state: `CHANNEL`, `CHANNEL5GHZ`, `COVERAGERANGE` and model-specific descendants.

These port nodes do not provide a universal interface-name field. The cable endpoints and IOS configurations provide explicit names, but assigning every recursive port to a name requires model-specific naming rules or recovered engine code. An extractor should keep an ordered module-port list with source paths, not silently label every first port `GigabitEthernet0/0`.

The fixture has physical-port IPv4 values on Router0 (`192.168.10.1/24`, `209.165.200.2/30`, `192.168.30.1/24`) and ISP Router (`209.165.200.1/30`). Many host `IP` fields are empty even though profile data stores address strings. Keep saved physical-port state and wireless profile state in separate fields rather than treating every nonempty descendant named `IP_ADDRESS` as the device address.

## Cable endpoints and duplicate element names

All 21 `NETWORK/LINKS/LINK` records have `TYPE` `eCopper`, containing a `CABLE`. Twenty cable subtype values are `eStraightThrough`; one is `eCrossOver` (ISP Router to Router0). A typical cable is serialized in this order:

```xml
<CABLE>
  <LENGTH>1</LENGTH>
  <FUNCTIONAL>true</FUNCTIONAL>
  <FROM>save-ref-id:2137879314830516045</FROM>
  <PORT>GigabitEthernet0/1</PORT>
  <TO>save-ref-id:14769429940777684263</TO>
  <PORT>GigabitEthernet0/1</PORT>
  ...
  <TYPE>eStraightThrough</TYPE>
</CABLE>
```

Resolve `FROM` and `TO` through the device-ID table. Read **both ordered `PORT` siblings**: the first is the source interface label and the second is the destination interface label in this fixture. Selecting only the first matching tag or collapsing siblings into one value loses the destination interface. Require the expected endpoint structure or report it as unrecognized rather than fabricate a mapping for another link family.

Other saved cable children are `FROM_DEVICE_MEM_ADDR`, `TO_DEVICE_MEM_ADDR`, `FROM_PORT_MEM_ADDR`, `TO_PORT_MEM_ADDR`, `GEO_VIEW_COLOR` and `IS_MANAGED_IN_RACK_VIEW`. The device memory-address values agree with `WORKSPACE/LOGICAL/DEV_ADDR` for the connected devices, but the explicit saved-reference IDs are the better join key. Treat stored addresses as opaque serialization metadata, never pointers to dereference in the current process.

Observed topology: Router0 connects to Switch0; Switch0 connects to Switch1; three access points and three printers connect through the switches; twelve PCs connect through the switches; ISP Router connects to Router0. Six laptop/smartphone devices and the power distribution object have no copper cable record. Wireless credentials and SSIDs are stored in engine state, but no wireless `LINK` record establishes association in this fixture.

## IOS running/startup configurations and VLANs

Four engines have `RUNNINGCONFIG` and `STARTUPCONFIG`. Configuration text is an **ordered sequence of `LINE` elements**, not the direct text of `RUNNINGCONFIG`:

| Device display name | Running lines | Startup lines |
|---|---:|---:|
| Router0 | 118 | 0 |
| Switch0 | 123 | 0 |
| Switch1 | 104 | 0 |
| ISP Router | 83 | 0 |

Reconstruct readable configuration text by joining the ordered `LINE` text values with newline separators, optionally adding a final newline. Preserve leading and trailing whitespace within each line: leading spaces identify interface/pool/line subcommands. Empty startup nodes indicate no startup text was serialized here, not a failed extraction.

Router0's running config includes three DHCP pools (SALES, HR, IT), excluded addresses, an inside/outside NAT setup, VLAN subinterfaces, and interface addressing. Its `GigabitEthernet0/2` is configured with `192.168.30.1/24` and `shutdown`; the physical port's `POWER` is `false`. The observed config text does not establish that DHCP or NAT were working at the time of save.

`ENGINE/VLANS/VLAN` uses attributes, for example `<VLAN name="SALES" number="10" rspan="0"/>`. Switch0 and Switch1 each contain VLANs 1, 10, 20, 30, 1002, 1003, 1004 and 1005. Routers also contain default VLAN records. Separate `FILE_CONTENT` branches may hold additional serialized VLAN representations. Select the desired source path rather than counting all `VLAN` descendants as unique network VLANs. `CURRENT_COMMAND_SET`, `CURRENT_BOOT_FILE`, `CONFIG_BOOT_FILES`, `CONFIG_REGISTER`, `NEXT_CONFIG_REGISTER` and license/security branches are separate saved engine data and should survive lossless extraction.

## Host addressing and wireless configuration

Host-level gateway and DNS data appear at `ENGINE/GATEWAY`, `GATEWAYV6`, and `DNS_CLIENT/SERVER_IP` or `SERVER_IPV6`. Per-port gateway and DNS fields can differ or be empty. DHCP-enabled interfaces are also listed as textual names under `DHCP_CLIENT/PORT_DATA_MAP/PORT_DATA_ENTRY/PORT`.

Access-point SSIDs are `ENGINE/WIRELESS_SERVER/WIRELESS_COMMON/SSID`; the observed values are `SALES_WIFI`, `HR_WIFI` and `IT_WIFI`. Client settings are `ENGINE/WIRELESS_CLIENT/WIRELESS_COMMON`, with additional saved profiles under `PROFILES/WIRELESS_PROFILE` and `CURRENT_PROFILE/WIRELESS_PROFILE`. These branches contain SSID, authentication/encryption/radio numeric enums and, where configured, `WEP_PROCESS/KEY`, `USERID`, `PASSWORD`, or profile `WEP_KEY`, `WPA_EAP_USERID`, `WPA_EAP_PASSWORD`. The literal tag `WEP_PROCESS` alone does not prove that the configured security mode is WEP; keep numeric mode values until engine enum semantics are established.

The six laptop/smartphone clients have departmental SSIDs in `WIRELESS_COMMON`; saved default profiles may still say `Default` and may contain address strings. Expose common settings, current profile and stored profiles independently. DHCP flags are not proof of an acquired address, and matching SSIDs are only a candidate connection relation.

## Simulated file systems are typed objects

Twenty-five engines contain `FILE_MANAGER/FILE`. A file recursively contains `FILES/FILE`. There are 207 file objects in total: 25 `CDirectory`, 67 `CFileSystem`, and 115 `CFile` values of `FILE/@class`.

Common children are `FILE_NUMBER`, `NAME`, `DATE_TIME`, `PERMISSION` and `FILE_CONTENT`. Directory/file-system objects can also contain `FILES`, `FILE_COUNTER` and `CAPACITY`. Preserve hierarchy and per-parent order; a `FILE_NUMBER` need not be a global ID. The empty-name root is an object container, and names such as `flash:` or `Desktop:` identify simulated volumes.

`FILE_CONTENT/@class` dispatches the payload shape. Observed classes and counts are:

| Class | Count | Observed content role |
|---|---:|---|
| `CLinksysFirmwareUpgPage` | 105 | Firmware-page metadata, including `TEXT` and `Firmware_Version`. |
| `CTextFileContent` | 63 | `TEXT` content, including sample text. |
| `CIpsDatFileContent` | 6 | IPS signature state under `ICMP_SIGNATURE`. |
| `CVlanDatFileContent` | 6 | Simulated VLAN database state. |
| `CIosFileContent` | 4 | IOS identity metadata such as `DEVICE_TYPE`, `SET_NAME`. |
| `CIpsCategoryFileContent` | 2 | Signature-category state. |
| No `class` attribute | 21 | Preserve as serialized; do not infer a class from the filename. |

For example, `flash:/c2900-universalk9-mz.SPA.151-4.M4.bin` is represented by a `CIosFileContent` with device type/command-set metadata. The `.bin` suffix does **not** mean the real IOS executable bytes are embedded. Likewise firmware entries are typed simulation objects, not automatically downloadable firmware binaries. Export the file metadata/content XML or typed JSON, and extract literal text only where present. Never claim recovery of physical IOS images from these records.

## Encoded fields, extension data and logs

`ENGINE/CUSTOM_VARS` is nonempty base64 on all 29 devices. Decoding Router0 yields bytes beginning `00000002 00000010 00500054005f004d004f00440045004c ...`, containing UTF-16BE `PT_MODEL`, `2911`, `PT_VERSION` and `15.1`. This resembles Qt serialized map/variant data; this XML observation alone does not establish the complete stream type, stream version or all legal value types. Keep original base64 and decoded bytes until the binary reader establishes the type.

`OPTIONS/SCRIPT_MODULE_MANAGER/SCRIPT_MODULES/SCRIPT_MODULE` contains six configured extensions with `FILE_PATH` references: ActivitySequencer, Clear Terminal Agent, Marvel, PTINTERNAL, PcSoftware and resource. These are external package paths, not proof their full code is embedded. Under their `SCRIPT_MODULE_DATA/SCRIPT_DATA_STORES/DATA_STORE`, seven nonempty `CONTENT` fields are strict base64 and decode as JSON:

| `DATA_STORE/ID` | Decoded bytes |
|---|---:|
| `software.json` | 514 |
| `devices.json` | 22,782 |
| `devices.txt` | 22,831 |
| `grading.json` | 23 |
| `inactiveGrading.json` | 52 |
| `links.json` | 648 |
| `modules.json` | 1,290 |

`devices.txt` also contains JSON despite its suffix. These stores include extension device-resource/cost/grading metadata; their names do not identify a second topology. Inventory them by indexed XML path and store ID. Decode only known base64 fields: `OPTIONS/ANSWER_TREE_CHECK_BOX` is a 20,614-character plain delimited string, not base64.

Five `OPTIONS/IPC_MANAGER/TRUSTED_PUBLISHERS/CERTIFICATE` elements contain PEM certificate text. These are application trust settings, not automatically device TLS certificates. No nonempty `RSA_KEY` value was observed in the router/switch security branch. `PIXMAPBANK/IMAGE/IMAGE_CONTENT` and `CLUSTERS/ROOTCLUSTER/CLUSTER_EMBEDDED_BG_IMAGE` are empty here; external background paths remain in physical nodes. Preserve other nonempty payload fields rather than assuming all images are in the pixmap bank.

All 260 `COMMAND_LOGS/LOG_ENTRY` values decode as hexadecimal into bytes with **five NUL-separated fields**. The first observed record decodes to:

```text
Mon Jun 22 10:11:03 2026 | Router0 | Router> | enable | enable
```

The first three fields visibly carry timestamp text, display name and prompt. The final two are command-related strings; do not infer their exact different roles from the equal values in this one example. Preserve the original hex, decoded raw bytes and the ordered five-field list. Locale/timezone and command-log completeness are not established. Hex is a distinct encoding from the base64 used by custom variables and data stores.

## Logical/physical workspace and annotations

Logical coordinates are `DEVICE/WORKSPACE/LOGICAL/X` and `Y`, with cluster membership in `DEVCLUSTERID`. Router0 is at `(511.5, 15)` in logical cluster `1-1`. `ENGINE/COORD_SETTINGS/X_COORD`, `Y_COORD`, `Z_COORD` is a separate coordinate set; do not substitute it for the logical view. `CUSTOM_IMAGE_LOGICAL`, `CUSTOM_IMAGE_PHYSICAL`, `MEM_ADDR` and `DEV_ADDR` also occur in logical state.

`WORKSPACE/PHYSICAL` is a comma-separated UUID path. `PHYSICAL_CPUR` additionally records normalized/scene coordinates, slot/subslot, `PARENT_PATH`, `CONTAINER_ID`, and `ORIGINAL_DEVICE_UUID`. The latter is not the same identifier as the physical tree node's UUID.

`PHYSICALWORKSPACE/NODE` recursively contains `CHILDREN/NODE`. There are 34 nodes: Intercity → Home City → Corporate Office → Main Wiring Closet → Rack, plus device placement nodes. Node identity is `UUID_STR`; node properties include `TYPE`, `NAME`, coordinates/scales/dimensions, background `PATH`, `BG_TILED`, `ENVIRONMENT`, slots and scene positions. `PATH/@isanim` is an attribute. Physical type numbers 0, 1, 2, 3, 4 and 6 correspond to the observed named hierarchy, but a universal enum needs binary evidence or more fixtures.

Three `PHYSICALWORKSPACE/NOTES/NOTE` objects carry a `uuid` attribute, X/Y/Z, text, `NOTECLUSTERID` and `MEM_ADDR`. Their text labels are `IT Department`, `HR Department` and `Sales Department`; they are annotations and do not create topology device objects. `CLUSTERS/ROOTCLUSTER/CLUSTERID` is `1-1`; image/tile settings are separate cluster properties.

## Practical extraction contract

For a faithful extraction, always retain the entire decoded XML byte stream. A compact topology summary is a derived view and should link every selected object back to its indexed XML path. Suggested extraction fields are:

1. Document identity: decoded SHA-256, root, `VERSION`, input-container identity and decode-layer information.
2. Devices: `ENGINE/SAVE_REF_ID`, `NAME`, `SYS_NAME`, `TYPE` text/attributes, power, serial number, recursive modules/ports, running/startup config line lists, VLAN attributes, wireless common/current/stored profiles, engine/per-port gateway and DNS, file-manager objects.
3. Links: `LINK/TYPE`, ordered `CABLE/FROM`, first `PORT`, `TO`, second `PORT`, cable subtype, length/functional flag; retain unresolved IDs explicitly.
4. Views: logical X/Y/cluster, original physical path, physical CPUR and recursive physical nodes, notes and drawings.
5. Payloads: field-specific base64/hex decode with original encoded values preserved, extension data-store IDs, typed file contents, certificates and script references.
6. Global state: scenario, options, filters, user/multiuser/script settings and any unknown branches, preserved losslessly even if the summary omits them.

Do not collapse repeated sibling tags, truncate long text, recursively gather every `PORT` as hardware, use filenames as payload types, or coerce every empty string/zero/false to the same value. Booleans appear as both `true`/`false` and `1`/`0`; numeric enum strings require context. The inventory's observed minimum cardinalities are not validation rules for other files.

## Remaining boundaries

This one fixture proves no PKA assessment-tree structure, answer/initial-network framing, password derivation or encrypted-container behavior. Its plain `ANSWER_TREE_CHECK_BOX` option and resource-extension grading stores are insufficient to establish those formats. It also does not provide examples of non-copper link variants, nonempty pixmap payloads, arbitrary device models, embedded real firmware, complete Qt custom-variable types, or all activity-specific object classes. Request additional behavioral clarification from Agent A for these questions. Do not present a path absent from this example as universally unsupported.
