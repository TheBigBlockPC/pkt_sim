# Large-network simulation verification

The campus fixture exposed a real forwarding error: switch access/trunk settings
and router dot1Q encapsulation were ignored. All main-campus DHCP clients could
hear the first pool instead of their department's pool. Before this fix startup
produced 2,624 logged events, including 504 misleading unsolicited-DHCP-reply
errors. With VLAN isolation it produces 300 events and no such errors.

The simulator now applies access VLANs, trunk allowed VLAN lists/ranges, native
VLANs and tagged router subinterfaces, and learns MAC addresses separately for
each VLAN. Native VLAN frames leave trunks untagged. Packet details retain the
wire tag. The semantics follow [Cisco's access/trunk interface documentation](https://www.cisco.com/c/en/us/td/docs/switches/datacenter/nexus6000/sw/layer2/7x/b_6k_Layer2_Config_7x/configuring_access_and_trunk_interfaces.pdf).
DHCP selects a pool matching the receiving interface. A broadcast for another
client or a non-server is ignored rather than reported as delivery/failure.
Queued packets share an outstanding ARP lookup. Multiple wireless clients can
associate with one AP.

The forwarding graph uses a deterministic per-VLAN spanning forest to keep
redundant bridge links from circulating broadcasts. Standby VLANs are shown on
hover and affected links are amber. This is a static forwarding decision, not a
BPDU protocol, root-priority election, or STP convergence timer implementation.
Routing uses connected routes, explicit static/default routes and a simplified
router-graph approximation restricted to RIP-enabled routers. See the
[configuration guide](native-projects.md) for supported commands and limits.
Full IOS routing protocols and port-security enforcement are not implemented.

Follow playback processes simultaneous arrivals as one time batch, and waits
for wire transit rather than lingering outcome pulses. It retains all new
animations in Follow mode. Full speed still caps displayed history to keep the
view responsive. Reset generations invalidate stale animations even if a reset
replaces the log with the same number of entries.

## Checks

`pkt_network_scale` exercises:

- 274 devices: 16 access switches, a core switch, a router and 256 clients in
  four VLANs. All 256 obtain unique addresses in their own VLAN simultaneously.
- 256 concurrent cross-VLAN pings, exactly one echo reply each, with deterministic
  replay after reset (92,672 packet-log records per complete run).
- A redundant uplink and a three-switch cycle: traffic settles with standby
  ports rather than looping.
- Native VLAN 10, tagged VLAN 30, allowed-VLAN pruning, DHCP timeout, and the
  same MAC learned independently in two VLANs.
- 32 wireless clients sharing one AP, unique DHCP addresses, and a wireless ping.
- A 50-packet routed burst: one initial host ARP lookup, exactly 50 echo replies.
- The real campus PKT's department-specific subnets. Its saved `192.178.70.0/24`
  network is retained as written.
- The real enterprise PKT's Sales1, HR1 and HR2 clients: their VLAN interfaces
  lack IP addresses, so DHCP times out instead of borrowing another VLAN's pool.
  Reachable clients still receive leases. Test discovery now requires an
  addressed server interface and matching pool in the client's VLAN.

`pkt_renderer_regression` additionally drives 600 concurrent packets through
OpenGL Follow playback: all 600 outgoing frames remain visible and the exchange
finishes in six test frames (each advancing the presentation clock by 150 ms
with 100 ms hops). This checks concurrency, not a real-time performance benchmark.
The existing physical/logical picking, pause/step, long-hop, reset and embedded
image checks remain active. All fixture scenario tests are part of CTest.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## Icons

The switch PNG is unchanged. The router is a round router symbol with four
routing arrows. The fallback Other icon is a chip/component; known Cloud and
Power Distribution Device kinds use cloud and power-strip shapes. HomeGateway
uses the router shape. Source PNGs remain in `assets/icons`, and
`tools/generate_icons.py` regenerates them without changing the switch.
