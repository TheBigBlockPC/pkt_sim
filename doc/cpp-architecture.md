# C++ architecture — class plan

Component layout. Each of the three engines is its own shared object; the app
links all of them. All three are done and verified (see [the C++ guide](../README_cpp.md)).

```
libpkt_reader.so    (reader)     pkt::Document → Snapshot → Device/Link/Port/Note/Physical
libpkt_sim.so       (simulator)  pkt::Simulator — deterministic 7-layer event loop
libpkt_renderer.so  (renderer)   pkt::PktRenderer — GLFW + OpenGL + Dear ImGui
app/pkt_app         (main)       wires Document → Simulator → PktRenderer
```

The simulator uses the reader's model and shared saved-configuration parser; the
renderer links the simulator because its panels (log/send/inspect) read live
sim state and issue sim commands. The app composes them: it owns a `Document`,
a `Simulator` built from a chosen snapshot, and a `PktRenderer` that draws the
network + panels.

Implementation notes (beyond the original plan):
- Router 802.1Q subinterfaces (`Gi0/0.10`) become logical L3 interfaces riding
  on the physical port's L2 domain — this is how VLAN subnets get routed.
- Build-time L2 domains bridge all switch/AP ports (and subinterfaces join
  their parent port's segment); domains drive router adjacency. Routes come from connected interfaces and
  explicit static/default routes, plus a simplified BFS between RIP-enabled
  routers. Host gateways come from saved settings or DHCP.
- DHCP pools auto-exclude every device-owned interface IP inside the pool
  (so a router subinterface `.1` is never handed out).

## libpkt_sim.so — deterministic event-based simulator

Pragmatic full stack: real L2 (ARP + switch MAC-table learning), L3 (IP
forwarding/routing + ICMP echo + NAT), L4 (UDP + basic TCP), L7 (DNS/DHCP/
HTTP-lite). A virtual clock (integer µs) and a min-heap event queue keyed by
`(time, seq)` make the run deterministic — no wall clock, no `rand()`.

```
pkt::Simulator
  ├── SimNetwork net            built from a reader Snapshot
  │     ├── SimDevice[]         one per reader Device
  │     │     ├── name, kind, role (host/switch/router/ap)
  │     │     ├── SimInterface[]  one per reader hardware PORT
  │     │     │     ├── name, mac, ip, prefix, up, peer-iface ids
  │     │     │     ├── (host) arp_cache, services, dhcp/tcp state
  │     │     │     └── (router) inside/outside NAT flags
  │     │     ├── Route[]         L3 table: prefix → (iface, next-hop ip)
  │     │     ├── MacTableEntry[] L2 table (switch): mac → (iface, age)
  │     │     ├── NatEntry[]      L3 NAT: inside ip/port → outside ip/port
  │     │     └── L7 service state (DNS server, DHCP pool, HTTP server)
  │     └── SimLink[]           connects two SimInterface, propagation delay (µs)
  ├── EventQueue                min-heap of Event{time, seq, kind, payload}
  ├── int64_t now               virtual clock (µs)
  ├── uint64_t seq_counter      monotonic tie-breaker
  ├── uint64_t rng              seeded LCG (deterministic) — only for tie-breaks
  ├── vector<PacketEvent> log   every packet event, for follow-packet + inspection
  │
  // control
  void reset()                  rebuild network, clear clock/log/tables
  void run_for(int64_t micros)  advance the virtual clock
  void step()                   run until the next event (or idle)
  void send(src_host, dst_host, L7Kind, payload)  enqueue a fresh packet
  const vector<PacketEvent>& events() const
  // inspection views (read-only over current state)
  MacTable switch_mac_table(device) ; NatTable nat_table(router) ; ...

pkt::Packet                     layered frame (each layer addressable for the log)
  ├── L2  l2_dst/l2_src (MAC), ethertype
  ├── L3  l3_src/l3_dst (IPv4), ttl
  ├── L4  proto (ICMP/TCP/UDP), src/dst port
  ├── L7  kind (ICMP/DNS/DHCP/HTTP/TCP/UDP/ARP), payload (for inspection)
  └── meta create_time, path (devices traversed)

pkt::Event kinds: PACKET_ARRIVES(iface, packet), TIMER(arp/nat/dhcp/tcp, at)
```

Determinism rules:
- Event order = (time, seq). `seq` is assigned at enqueue, so equal-time events
  keep a fixed order.
- All handlers are pure functions of `(state, event)`. No `std::random_device`,
  no `std::chrono`, no pointer-derived ordering.
- Missing MACs are derived deterministically from device name and interface
  index. IP addresses come from saved settings or DHCP.
- Home routers bridge their LAN sockets and keep WAN separate. Native saved
  LAN/WAN addresses and DHCP pool ranges are read alongside IOS configuration.
- The app starts saved DHCP clients on load and after reset. The simulator's
  bare `reset()` restores the saved state; `start_dhcp_clients()` starts leasing.

Protocol behavior (pragmatic):
- L2 switch: learn `src MAC → in-iface`; forward known `dst MAC` to its iface,
  else flood to all other up ifaces. Broadcast/multicast floods.
- L2 ARP: request (broadcast) → the owning host/router unicasts a reply; hosts
  keep an ARP cache (IP→MAC) with a long timeout.
- L3 router: longest-prefix match; forward to the matched iface (ARP-resolve the
  next-hop MAC first if unknown), decrement TTL, drop on no-route/TTL-0.
- L3 NAT: on an inside→outside transition, map the source to a pool address
  (port-allocated); reverse on the return path; age entries.
- L4 UDP: deliver to the destination port. TCP: minimal SYN/SYN-ACK/ACK + data.
- L7: DNS (query→answer), DHCP (DISCOVER/OFFER/REQUEST/ACK from a configured
  pool), HTTP-lite (GET→200 body). ICMP echo (ping) generates the reply.

## libpkt_renderer.so — OpenGL renderer (Dear ImGui)

All platforms use GLSL 330 and Dear ImGui's OpenGL3 backend. `SceneDraw`
triangulates CPU geometry and streams positions, normals, colors and UVs into a
VAO/VBO. Explicit projection, view and model matrices replace the matrix stack
API. A world-space directional light supplies per-fragment ambient, diffuse and
Blinn–Phong specular lighting; inverse-transpose normal transforms preserve
lighting under nonuniform scaling. Maps, text and UI overlays use an unlit shader
path. Wide strokes and point markers become screen-space triangles, including
homogeneous clipping for lines crossing the near plane.

```
pkt::PktRenderer
  ├── GLFW window + OpenGL 3.3 Core context + ImGui init
  ├── Camera        2D: pan offset, zoom scale; fit-to-content (F)
  ├── LogicalView   VAO/VBO meshes: devices (saved X/Y, role-colored),
  │                 cables (color-coded: copper/serial/wireless-dashed);
  │                 raw OpenGL labels, minimap, hover/selection outline, PNG textures
  ├── PhysicalView  navigable GL containers (P), saved CPUR placements, racks,
  │                 backgrounds, tiling; ImGui tree and breadcrumb navigation
  ├── Panels (ImGui)
  │     ├── DeviceSidebar    role-colored list, click = select + center
  │     ├── TopBar           Full speed / Follow (seconds/hop), Pause / Step,
  │     │                    Reset, Logical/Physical toggle, t/pkts/events
  │     ├── PacketLog        per-event: type, src→dst, summary; selected or
  │     │                    (follow mode) latest shows full layer content
  │     ├── SendPacket       pick src host, dst host, L7 kind (ICMP/UDP/DNS/
  │     │                    HTTP/DHCP), payload; auto-switches to Follow
  │     └── Inspect          tabs: MAC tables (per switch), NAT (per router),
  │                          ARP cache (per device)
  └── frame(Sim&)  advances the sim per mode, then draws scene + UI
```

The renderer owns view/camera/selection, GL textures and timed packet animations. It reads the
`SimNetwork` (topology), the `Snapshot` (positions, physical) and the
`Simulator` (current tables, event log) each frame and issues sim commands on
user input.

## app/pkt_app

`pkt_project` also owns native device descriptors: validated `.ptdev` ZIP/JSON
definitions, a catalog, and bounded Lua callbacks. The reader model carries an
explicit immutable definition, portable package bytes and per-instance state;
imported Packet Tracer scripts stay inert. `pkt_device_ui.cpp` renders the
declared controls and dispatches actions through transactional project methods.
Power/interface changes rebuild the simulator through its existing revision
tracking, while CLI inspection and scene-only edits preserve active traffic.
The 3D renderer uses the same descriptor port coordinates for visible sockets
and cable endpoints. CMake packages the editable sources into runtime assets;
the Windows installer and CPack include those generated archives.

Loads a `.pkt` (reader), picks a snapshot, builds the `Simulator`, and runs the
`PktRenderer` main loop. Command line: file path + `--smoke N` (render N
frames headlessly under Xvfb and exit — used for CI-style verification).
