# Native projects and network editor

Start `build/bin/pkt_app` with no arguments to create a new network, or pass a
`.ptre`, `.netsim`, `.pkt` or `.pka` path. File > Open / Import opens the in-app directory
browser. It supports typed paths, parent-directory navigation, file filtering,
and double-click to open. File > New creates an empty project; Save / Save as
write `.ptre` packages by default, or `.netsim` files when that extension is chosen.
New, Open and Quit prompt to save unsaved changes, and
Save as asks before replacing an existing file. PKT imports are never overwritten.

## Editing

**Examples...** in the top bar opens the [built-in example chooser](examples.md).
Its five projects are generated in memory as editable, unsaved copies. Change
topology, settings and scenes immediately; **Save example copy...** or Ctrl+S
asks where to save your version. Saving never changes the built-in generator,
and reloading restores the original example. The same unsaved-work prompt
protects edits before loading another project or example.

The **Create & connect** palette provides PC, laptop, server, switch, router and
access point templates. Choose a device and click the OpenGL canvas to place it.
The **Device catalog** selector adds the packaged Cisco switch/router and NETGEAR
modem models with their declared ports. Double-click a catalog device and open
the **Device** tab for its package-defined panel views, controls and inspection
terminal. Hover over a control or socket for its interaction description.
Power and port changes support Undo/Redo and update simulation; inspection
commands preserve running traffic. Package bytes and instance state are embedded
in both native formats, so reopening needs no original catalog installation.
See the [device format](design/devie_descriptors.md) for authoring definitions.

Place more devices or press Escape / Select to leave placement mode. Drag a
device to move it; dragging empty canvas pans. Positions persist in both logical
and physical views. Moving a device preserves the running simulation; topology
and configuration edits rebuild it and restart saved DHCP clients.

Choose a cable type, press Connect, and click two devices. The port picker shows
only compatible, free ports. A port can have one cable. Cables can be removed
from the palette's Cables section; Delete removes the selected device and its
attached cables. Undo / Redo restore the saved model and refresh the simulation.

| Cable | Compatible ports | Display / simulation |
| --- | --- | --- |
| Copper straight-through | Copper Ethernet | Blue-gray, 10 µs propagation |
| Copper crossover | Copper Ethernet | Orange, 10 µs propagation |
| Fiber | Fiber Ethernet | Teal, 5 µs propagation |
| Serial DCE / DTE | Serial | Green, 1 ms propagation; DCE/DTE choice retained |
| Console | Host RS232 ↔ device Console0 | Light blue management cable; excluded from IP forwarding |
| Coaxial | Coax connectors | Transparent cable-modem bridge; DOCSIS signaling and bandwidth negotiation are not simulated |

These are simulator propagation delays, not bandwidth or serialization models.
Serial DCE/DTE clock negotiation and console terminal emulation are not provided.
Copper selection is explicit; automatic MDI/MDIX/crossover negotiation is not
simulated. Wireless clients associate through their saved SSID.

New PCs/laptops/servers receive unused `192.168.1.10`–`.254` addresses with `/24`
masks, so two hosts connected through a switch work immediately. Double-click a
device, or select it and press **Properties**, to open its configuration:

- **General**: name, power, SSID and addressing diagnostics. Router warnings
  identify connected interfaces without addresses, overlapping subnets, duplicate
  addresses and uninstalled static routes.
- **Interfaces**: effective IP addresses, administrative state and link state;
  edit saved IPv4/mask, host gateway, DNS and DHCP. DHCP leases and IOS
  subinterfaces appear in the table; subinterfaces are configured in the IOS tab.
  Console/RS232 ports have no IP settings.
- **Routing** (routers): inspect installed connected, static and simplified RIP
  routes; add/remove static or default routes using a next hop, outgoing interface,
  or both. A default route uses destination/mask `0.0.0.0` / `0.0.0.0`.
- **IOS configuration**: edit the running configuration or paste configuration
  commands. Interface aliases such as `Gi0/0` work. Supported commands include
  `ip address`, `no ip address`, `ip address dhcp`, `shutdown`, `no shutdown`,
  VLAN/trunk/dot1Q settings, static routes, DHCP pools and existing NAT settings.
  Unsupported commands are preserved. This is not a complete IOS emulator.

Interface forms show the effective configuration rather than stale raw PKT port
fields. Applying a form updates the matching IOS stanza and preserves unrelated
commands. Applying a replacement IOS configuration updates native fields too;
removed address commands cannot resurrect old addresses. Invalid IPv4/mask edits
leave the project and undo history intact. Device power and port administration
are separate; `no shutdown` cannot power on a device. A cabled peer that is off
or disabled lowers link carrier.

Routers start without IP addresses. Give each connected routed interface an
address in a **different subnet**, then set each host's gateway to the router
address on that host's LAN. Hosts with an empty gateway can communicate within
their own subnet; the simulator no longer silently invents a gateway. Connected
routes install automatically. Networks beyond another router need explicit
static routes or the simplified RIP approximation; routers no longer discover
all remote networks automatically. Static routes support recursive next-hop
resolution, interface-only and fully specified forms, and administrative distance.
Connected routes take preference; unreachable next hops/down interfaces do not
install a static route. RIP remains an approximation between RIP-enabled routers,
without network-statement filtering, routing advertisements or convergence timers.

ICMP can originate from hosts and routers. The Send packet panel lets you choose
the destination interface/address explicitly. Router replies retain the requested
interface's source IP even when the reply exits another interface. Forwarding to
a next hop through the receiving interface is supported.

The original `network.netsim` has an unaddressed Router3 and hosts in the same
subnet across two isolated LANs. Its configured counterpart is
[`samples/network-configured.netsim`](../samples/network-configured.netsim):

| Device/interface | Address | Gateway |
| --- | --- | --- |
| Router3 G0/0 | 192.168.1.1/24 | — |
| Router3 G0/1 | 192.168.2.1/24 | — |
| PC1 | 192.168.1.10/24 | 192.168.1.1 |
| PC2 | 192.168.1.11/24 | 192.168.1.1 |
| Server6 | 192.168.2.12/24 | 192.168.2.1 |

The original file is unchanged. Open the copy with
`./build/bin/pkt_app samples/network-configured.netsim`.

Interface command semantics follow Cisco's [IPv4 interface configuration guide](https://www.cisco.com/c/en/us/td/docs/routers/ios/config/17-x/ip-addressing/b-ip-addressing/m_config-ipv4-addr-0.html)
and [static route command reference](https://www.cisco.com/c/en/us/td/docs/ios-xml/ios/iproute_pi/command/iri-cr-book.pdf).

Keyboard shortcuts: Ctrl+N New, Ctrl+O Open, Ctrl+S Save, Ctrl+Shift+S Save as,
Ctrl+Z Undo, Ctrl+Y Redo, Delete selected device, Esc cancel tool. Existing F fit,
P physical/logical and simulation playback shortcuts remain available.

## `.ptre` packages

The ZIP-based [PTRE format](ptre-format.md) includes `manifest.json`,
`network.netsim`, images, icons and backgrounds. The package also reserves
`machines/` and `extensions/` for future use. Unknown metadata and ancillary
entries survive a package resave. Assets load directly into memory without
extracting files. Saving a loaded package as `.netsim` exports a standalone
network with embedded images; reserved files are represented only in `.ptre`.
Ctrl+S preserves the current native file type, and Save as accepts either type.

`ptre_regression` covers package layout, metadata, assets, PKT imports, editing,
simulation, reserved contents, failed operations and malformed inputs.
`ptre_crosscheck` uses Python ZIP/JSON readers to verify stored/deflated entries,
streaming data descriptors, Unicode filenames and independent interoperability.
The renderer and editor regressions cover package backgrounds and the `.ptre`
save/overwrite/open flow.

## `.netsim` version 1

The format is UTF-8 XML with `<NETSIM version="1">` as its root. It is independent
of the Packet Tracer envelope. Named scalar fields, `<item>` list entries, stable
reference IDs, and explicit native port names represent the model. The version
is checked before opening. Device IDs, hierarchy parents, positions and placement
indexes are validated. Invalid files leave the current project intact.

All imported snapshots are retained; the editor edits the first/current network.
The format preserves devices, ports, configurations, DHCP pools, links, notes,
logical clusters, physical hierarchy/placements, backgrounds, custom icon
references and embedded images. Binary fields use base64. Original imported XML
and its stage hashes are retained as source metadata; this archived XML does not
change when you edit the derived model. Imported Packet Tracer scripts and
ancillary package scripts remain inert. Explicit native `.ptdev` attachments
execute only their declared callbacks in the bounded device Lua environment.

Existing external PNG/JPEG backgrounds/icons are bundled on save when available.
Unavailable installation graphics continue to use the viewer's generic assets.
A native file is portable without its original PKT or accompanying image files.
Saving writes and flushes a temporary file next to the target, then renames it
atomically. The temporary file is removed on failure. Undo/Redo keeps up to 24
model snapshots in memory and is not serialized. Files are limited to 512 MiB.

Open the ready-to-run [basic LAN](../samples/basic-lan.netsim):

```sh
./build/bin/pkt_app samples/basic-lan.netsim
```

`project_regression` tests native round trips across every bundled PKT fixture,
including all 59 Smart Home images, typed cable validation, live port changes,
fiber/serial traffic, console isolation, geometry, undo/redo, failed opens and
self-contained assets. `editor_regression` clicks through actual OpenGL/ImGui UI
placement, port picking, ping, dragging, save/overwrite, deletion/undo, unsaved
changes, New, and file-selector Open under Xvfb.

`configuration_regression` reproduces the two-LAN router failure, checks the
configured topology in both directions, IOS/form synchronization and deletion,
shutdown/no shutdown, explicit/default/recursive static routing, route preference,
same-interface forwarding and peer carrier. It edits router interfaces in four enterprise/campus PKT fixtures and a host
interface in the Smart Home fixture and verifies native round trips and preserved source XML.
`configuration_ui` double-clicks a router, switches tabs, enters IP/mask, applies
settings, disables the port, pastes IOS/no shutdown and completes a router ping.

The **Saved settings** tab separates imported configuration from live simulation:
IP/MAC/BIA values, VLAN database names and membership, logical interfaces, IPv6
inspection and recorded DHCP leases. The IOS tab can show the saved startup
configuration separately. See [Packet Tracer import fidelity](packet-tracer-import.md).
