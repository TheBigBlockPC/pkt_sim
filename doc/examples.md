# Built-in examples

Click **Examples...** in the top bar, choose a project, and press **Load example**.
The same chooser is available under **File > Load example...**. Loading protects
unsaved work with the normal Save / Discard / Cancel prompt.

Examples are generated in memory by `project/pkt_examples.cpp`, using the
installed device catalog where applicable. There are no example `.ptre` or
`.netsim` assets to install, download or overwrite. Each load starts from a fresh,
deterministic network and clears previous traffic/history.

The generated project opens as an **editable, unsaved copy**. Change topology,
configuration, power/socket controls, placement, backgrounds, floors and scene
objects immediately; undo/redo and all simulation tools work normally. The
sidebar explains what to try and offers **Save example copy...**. Save / Ctrl+S
asks for a location because the copy has no original file path. Saving as `.ptre`
preserves your edits, packages, configuration and 3D scene. Later saves update
your chosen file. A failed or cancelled save leaves your edits intact.

The built-in original cannot be overwritten: it is a generator, not a project
file. Reloading always restores its original state and prompts to save or
discard any unsaved edits. Other open copies and previously saved files are
independent.

## LAN services and redundant links (`lan-services`)

Two desktops obtain `10.1.0.x` DHCP leases from **Web server** at `10.1.0.10`.
Three Catalyst switches form a triangle; the simulator's deterministic VLAN
forwarding forest keeps a redundant link on standby.

1. Press **Play** to finish DHCP.
2. In **Send packet**, select **Desktop 1** and **Web server**. Try ICMP, DNS
   (query `Web server`) and HTTP.
3. Switch to **Follow** to watch ARP and replies. Inspect learned switch MAC
   addresses and the standby link.

## VLANs and router-on-a-stick (`vlan-campus`)

A Catalyst 2960 separates Engineering (VLAN 10, `10.10.0.0/24`) and Design
(VLAN 20, `10.20.0.0/24`). A Cisco 1941 receives both over an 802.1Q trunk and
supplies distinct DHCP pools through its subinterfaces.

1. Press **Play** and inspect the leased addresses of **Engineering 1** and
   **Design 1**.
2. Ping between those hosts; inspect VLAN tags and the router hop in the log.
3. Open switch/router properties to inspect access-port, trunk, subinterface,
   DHCP and route settings.

## Wi-Fi, DHCP and NAT (`wireless-nat`)

**Laptop 1**, **Laptop 2** and **Wired desktop** share a home gateway. The laptops
associate with a separate access point using SSID **Atlas WiFi**. Clients lease
`192.168.10.x` addresses. **Internet server** is outside at `198.51.100.2`.

1. Press **Play** to obtain leases, then send HTTP or ICMP from **Laptop 1**
   to **Internet server**.
2. Inspect the **Home gateway** NAT table and packet addresses on each side.
3. Enter **Physical > 3D**: radio links have antenna markers and no physical
   cable, while wired connections terminate at sockets.

## Cable modems across a WAN (`coax-wan`)

A Cisco 1941 branch and Cisco 2911 remote router communicate through CM500/CM600
Ethernet/coax bridges. `10.30.0.0/24` and `10.40.0.0/24` reach each other over a
`192.0.2.0/30` transit network with explicit static routes.

1. Send ICMP or HTTP from **Branch PC** to **Remote server**.
2. Use **Follow** to trace the path through both routers and modems.
3. Inspect modem panels and the routers' routes. The modems model a transparent
   bridge; DOCSIS signaling, provisioning and negotiated bandwidth are not simulated.

## Physical rack lab (`rack-lab`)

Two racks contain 1U Catalyst switches, 2U Cisco routers and a server. Routed
traffic crosses between them. A workbench, divider and wood base plane show the
separate physical scene and material system. This example opens in 3D.

1. Use **RMB + WASD/QE** to fly, or click a rack to enter its inventory.
2. Send ICMP or HTTP from **Lab workstation** to **Rack web server**; inspect
   front/rear socket anchors and cross-rack cables.
3. Open a Cisco device's **Device** tab for the package-defined panel and
   inspection terminal. Try rack slots, move/rotate/scale gizmos, cubes and
   materials, then save your changes as a `.ptre` copy.

## Command line and verification

```sh
./build/bin/pkt_app --list-examples
./build/bin/pkt_app --example lan-services
./build/bin/pkt_app --example rack-lab
ctest --test-dir build -R 'examples_' --output-on-failure
```

On Windows use `pkt_app.exe --example lan-services` from the portable directory.
The example IDs are the same on both platforms. Loading an example requires its
referenced device packages in `assets/devices/`; a missing package reports an
error and leaves the active project intact.

`examples_regression` checks deterministic generation, actual DHCP/ICMP/DNS/HTTP,
VLAN isolation, NAT, standby links, coax routing, rack scenes, editing and
undo/redo, failed loads/saves, native round trips and pristine reloads.
`examples_ui` exercises the chooser and unsaved-changes workflow, canvas edits,
keyboard and device actions, inspection, saving a copy and 3D editing under Xvfb.
