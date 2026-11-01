# Packet Tracer import fidelity

Open `.pkt` or `.pka` files through File > Open / Import. Double-click a device and
choose **Saved settings** to inspect imported interface addresses, MAC addresses,
VLANs and mapping sources. **IOS configuration** retains the ordered running
configuration and can show the separate saved startup configuration. Merely
viewing an import does not edit the project or normalize its configuration text.

Import fidelity and packet behavior are separate. The saved-settings view uses
recorded hardware fields and IOS commands, without starting DHCP or inventing a
MAC address. The live interface table and packet animation use the approximate
simulator. Unsupported commands remain in the running/startup text and original
XML even when the simulator cannot execute them.

## Data retained

- Saved device TYPE, model, name, system name and reference ID remain intact.
  Classification covers router/home gateway, switch/multilayer switch, AP,
  host/tablet/phone, hub/bridge, cloud, modem, firewall, controller, IoT and power
  families. Unknown kinds remain inspectable, with an import mapping note.
- Hardware ports retain IP, subnet, gateway, DNS, DHCP mode, MAC address, BIA,
  administration state, description, module model and slot/port identity.
  Device-level gateway and DNS provide explicit saved fallbacks.
- IOS primary and secondary IPv4 addresses are separate. A secondary address
  cannot replace the primary. Subinterfaces, VLAN interfaces, loopbacks and other
  logical interface stanzas remain visible. IPv6 addresses and link-local values
  are retained for inspection; the simulator does not implement IPv6 forwarding.
- A saved MAC override takes precedence over the burned-in address. If no MAC
  was recorded, the viewer labels it as missing; a simulator-generated fallback
  is not presented as a Packet Tracer MAC. Home-router LAN ports retain their
  individual saved MACs instead of being rewritten to one shared MAC.
- The separate `ENGINE/VLANS` database preserves VLAN IDs, names and RSPAN flags.
  IOS VLAN definitions supplement it. Access/voice VLAN, trunk mode, native VLAN,
  allowed VLAN lists and dot1Q encapsulation are shown per interface. Allowed-list
  add/remove/except operations are interpreted for this saved-settings summary.
- DHCP server enable state, pools and saved lease tables are retained, including
  pool settings on disabled servers. Unique saved leases are associated with
  DHCP-enabled client MACs and labeled as saved leases, so opening a project does
  not need to allocate those addresses again. Conflicting saved leases are
  reported; no address is chosen arbitrarily. Lease expiry/renewal is approximate.
- Running and startup configuration lines retain their order, whitespace and
  contents. The original decompressed XML and stage hashes remain archived.
  Editing a name or device power does not rewrite interface configuration.

VLAN definitions can live outside the running configuration; see Cisco's
[VLAN database documentation](https://www.cisco.com/c/en/us/td/docs/switches/lan/catalyst3650/software/release/16-1/configuration_guide/b_161_consolidated_3650_cg/b_161_consolidated_3650_cg_chapter_01101100.html).
Primary/secondary address handling follows Cisco's
[IP address command reference](https://www.cisco.com/c/en/us/td/docs/ios-xml/ios/ipaddr/command/ipaddr-cr-book/ipaddr-c1.html).

## Interface mapping

Explicit saved names take priority. IOS interface names are matched with saved
hardware slot/port identities, then complete per-media IOS interface lists provide
an ordering fallback. Mapping evidence is displayed with the selected interface.
Cable labels corroborate known names or identify a unique compatible port. A
cable with ambiguous hardware identity is retained as topology data and reported;
it is not assigned to an arbitrary port with somebody else's MAC address.

This fixes the 3650's `GigabitEthernet1/1/1`–`1/1/4` uplinks previously being
flattened into `GigabitEthernet1/0/25`–`1/0/28`. Expansion-card ports are distinguished
from built-in ports even when XML traversal lists expansion hardware first.
Router/switch models that save explicit IOS interface inventories do not need a
hardcoded model-specific port-count table. Incomplete inventories and unknown
models can still require a labeled fallback; this is not a claim of universal
Packet Tracer model coverage.

Saved metadata travels with `.netsim` projects as optional version-1 fields.
Older native projects still open. Saving edited imports writes `.netsim`; PKT/PKA
export is not provided.

## Verification

`python3 tests/cpp_reader_crosscheck.py` compares decoded XML directly with the
C++ reader for raw port addresses/masks/MACs/BIA, gateway/DNS, DHCP flags, VLAN
records, and every running/startup configuration line, across all five bundled
PKT files. It also verifies the documented enterprise decode hashes.

`import_fidelity` checks real-fixture MAC identity, 3650 uplinks, expansion-card
ordering, primary/secondary IPs, IPv6 inspection, MAC overrides, access/voice/
native/trunk VLANs, SVIs/loopbacks, disabled DHCP pools, cached leases, unknown
kinds, ambiguous cables and native round trips. `import_ui` opens the campus PKT
in OpenGL, selects its multilayer switch, and displays Saved settings and IOS
without making the imported project dirty. Existing simulation, scale and editor
regressions remain in CTest.

A text inspection path is also available:

```sh
./build/bin/pkt_inspect '4 Campus network design.pkt' --config
```

These checks establish fidelity for the supplied examples and explicitly tested
schema variants. New Packet Tracer versions and untested device families may
contain additional fields; original XML and unknown commands remain retained.
