"""Runnable verification for libpkt_reader.so against the Python reference.

Checks two independent things:
  1. Byte-exact decode: the documented PTRE stage SHA-256 vectors
     (input / envelope / plaintext / compressed / payload) for the
     enterprise fixture, plus the documented model counts.
  2. Field-by-field model parity: the C++ model (via the C ABI dump) matches
     the Python pkt_viewer model for every device, port, link, note, physical
     node, placement, and diagnostic, on all supplied fixtures.

Run:  python3 tests/cpp_reader_crosscheck.py [path/to/libpkt_reader.so]
Exit 0 on pass, 1 on any mismatch.
"""

import ctypes
import os
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Documented vectors from PTRE/file-format.md (enterprise fixture).
ENTERPRISE_VECTORS = {
    "profile": "modern",
    "root": "PACKETTRACER5",
    "input_sha256": "7e8248ae36e1f218fa60d08c3401b689e396c09321402829e5217fdeb66fc648",
    "envelope_sha256": "4da8c3bad87d5dc341ad95f5cf96ab35eae15126c6841dc1fb986be0bbe9a8cb",
    "plaintext_sha256": "41b64123acb386482eb0d5fe181d86dc76416a62383adaef80d9a7a2a48eff58",
    "compressed_sha256": "4f835ffc570f91c8ed1de29fdbd857381e6c9092b9f890eb4df6fd773b3bd475",
    "payload_sha256": "1cecc24d9bccdffb988afe316e07d7d42bff4876c95df85ba64236e50f543447",
    "devices": 29,
    "links": 21,
    "resolved_links": 21,
    "ports": 88,
    "running_configs": 4,
}


def load_lib(argv):
    if len(argv) > 1:
        path = argv[1]
    else:
        # macOS uses .dylib, Linux/Windows use .so/.dll.
        ext = {"darwin": ".dylib", "win32": ".dll"}.get(sys.platform, ".so")
        path = os.path.join(HERE, "build", "lib", "libpkt_reader" + ext)
    lib = ctypes.CDLL(path)
    lib.pkt_reader_load.restype = ctypes.c_void_p
    lib.pkt_reader_load.argtypes = [ctypes.c_char_p, ctypes.c_ulonglong]
    lib.pkt_reader_free.argtypes = [ctypes.c_void_p]
    lib.pkt_reader_profile.restype = ctypes.c_char_p
    lib.pkt_reader_root_tag.restype = ctypes.c_char_p
    for name in ("pkt_reader_input_sha256", "pkt_reader_envelope_sha256",
                 "pkt_reader_plaintext_sha256", "pkt_reader_compressed_sha256",
                 "pkt_reader_payload_sha256"):
        getattr(lib, name).restype = ctypes.c_char_p
    for name in ("pkt_reader_device_count", "pkt_reader_link_count",
                 "pkt_reader_resolved_link_count", "pkt_reader_port_count",
                 "pkt_reader_running_config_count"):
        getattr(lib, name).restype = ctypes.c_long
        getattr(lib, name).argtypes = [ctypes.c_void_p, ctypes.c_long]
    lib.pkt_reader_dump.restype = ctypes.c_void_p
    lib.pkt_reader_free_string.argtypes = [ctypes.c_void_p]
    lib.pkt_reader_dump.argtypes = [ctypes.c_void_p, ctypes.c_long]
    return lib


def check_vectors(lib):
    h = lib.pkt_reader_load(os.path.join(HERE, "enterprise-network.pkt").encode(), 0)
    if not h:
        print("FAIL: could not load enterprise fixture")
        return False
    got = {
        "profile": lib.pkt_reader_profile(h).decode(),
        "root": lib.pkt_reader_root_tag(h).decode(),
        "input_sha256": lib.pkt_reader_input_sha256(h).decode(),
        "envelope_sha256": lib.pkt_reader_envelope_sha256(h).decode(),
        "plaintext_sha256": lib.pkt_reader_plaintext_sha256(h).decode(),
        "compressed_sha256": lib.pkt_reader_compressed_sha256(h).decode(),
        "payload_sha256": lib.pkt_reader_payload_sha256(h).decode(),
        "devices": lib.pkt_reader_device_count(h, 0),
        "links": lib.pkt_reader_link_count(h, 0),
        "resolved_links": lib.pkt_reader_resolved_link_count(h, 0),
        "ports": lib.pkt_reader_port_count(h, 0),
        "running_configs": lib.pkt_reader_running_config_count(h, 0),
    }
    lib.pkt_reader_free(h)
    ok = True
    for k, want in ENTERPRISE_VECTORS.items():
        if got[k] != want:
            print(f"  MISMATCH {k}: got {got[k]!r} want {want!r}")
            ok = False
    return ok


def unesc(s):
    import re
    return re.sub(r"\\([\\tnr])", lambda m: {"\\": "\\", "t": "\t", "n": "\n", "r": "\r"}[m[1]], s)


def cpp_model(lib, path):
    h = lib.pkt_reader_load(path.encode(), 0)
    if not h:
        raise RuntimeError(f"could not load {path}")
    buffer = lib.pkt_reader_dump(h, 0)
    raw = ctypes.string_at(buffer).decode()
    lib.pkt_reader_free_string(buffer)
    lib.pkt_reader_free(h)
    rec = {k: [] for k in ("devices", "ports", "links", "notes", "phys", "pl", "diag", "physdiag", "portcfg", "devicecfg", "vlancfg", "running", "startup")}
    meta = {}
    for line in raw.splitlines():
        f = [unesc(x) for x in line.split("\t")]
        if f[0] == "PROFILE":
            meta["profile"] = f[1]
        elif f[0] == "ROOT":
            meta["root"] = f[1]
        elif f[0] == "DEVICE":
            rec["devices"].append(tuple(f[1:]))
        elif f[0] == "PORT":
            rec["ports"].append(tuple(f[1:]))
        elif f[0] in ("PORTCFG", "DEVICECFG", "VLANCFG", "RUNNING", "STARTUP"):
            rec[f[0].lower()].append(tuple(f[1:]))
        elif f[0] == "LINK":
            rec["links"].append(tuple(f[1:]))
        elif f[0] == "NOTE":
            rec["notes"].append((f[1], f[2]))
        elif f[0] == "PHYS":
            rec["phys"].append(tuple(f[1:]))
        elif f[0] == "PLACEMENT":
            rec["pl"].append((f[1], f[2], f[3]))
        elif f[0] == "DIAG":
            rec["diag"].append(f[1])
        elif f[0] == "PHYS_DIAG":
            rec["physdiag"].append(f[1])
    return meta, rec


def parse_pos(s):
    if not s:
        return None
    a, b = s.split()
    return (float(a), float(b))


def norm(p):
    return "None" if p in ("-1", "None") else p


def check_parity(lib, path):
    from pkt_viewer import parser
    py = parser.load(path)
    snap = py.snapshots[0]
    meta, cpp = cpp_model(lib, path)
    mism = []
    if py.profile != meta["profile"] or py.root.tag != meta["root"]:
        mism.append("meta")
    for d, c in zip(snap.devices, cpp["devices"]):
        pc = f"ports={len(d.ports)} rc={len(d.running_config)} sc={len(d.startup_config)}"
        pyp = parse_pos(f"{d.position[0]} {d.position[1]}" if d.position else "")
        ccpp = parse_pos(c[5])
        okp = (pyp is None and ccpp is None) or (
            pyp and ccpp and abs(pyp[0] - ccpp[0]) < 1e-9 and abs(pyp[1] - ccpp[1]) < 1e-9)
        if (str(d.index), d.name, d.kind, d.model, d.ref_id, pc, d.ssid) != \
                (c[0], c[1], c[2], c[3], c[4], c[6], c[7]) or not okp:
            mism.append(f"device{d.index}")
    if [(str(d.index), str(pi), p.kind, p.ip) for d in snap.devices
        for pi, p in enumerate(d.ports)] != cpp["ports"]:
        mism.append("ports")
    if [(str(l.index), str(l.source.index if l.source else -1),
         str(l.target.index if l.target else -1), l.from_port, l.to_port,
         l.cable_type, str(int(l.recognized)), str(int(l.resolved))) for l in snap.links] \
            != cpp["links"]:
        mism.append("links")
    pyn = [(n.text, parse_pos(f"{n.position[0]} {n.position[1]}")) for n in snap.notes]
    cppn = [(t, parse_pos(pos)) for t, pos in cpp["notes"]]
    if not (len(pyn) == len(cppn) and all(
            a[0] == b[0] and (a[1] is None) == (b[1] is None) and (
                (a[1] is None) or (abs(a[1][0] - b[1][0]) < 1e-9 and abs(a[1][1] - b[1][1]) < 1e-9))
            for a, b in zip(pyn, cppn))):
        mism.append("notes")
    if [(str(n.index), norm(str(n.parent)), n.uuid, n.name, n.kind)
        for n in snap.physical.nodes] != \
            [(i, norm(p), u, nm, k) for (i, p, u, nm, k) in cpp["phys"]]:
        mism.append("phys")
    if [(str(p.device_index), str(p.node_index), p.reason)
        for p in snap.physical.placements.values()] != cpp["pl"]:
        mism.append("placements")
    # Compare saved configuration directly with the decoded XML nodes. The
    # original Python summary exposed only port TYPE/IP and missed these fields.
    from pkt_viewer.parser import value
    expected = {k: [] for k in ("portcfg", "devicecfg", "vlancfg", "running", "startup")}
    for d in snap.devices:
        did = str(d.index)
        expected["devicecfg"].append((did, value(d.engine, "GATEWAY"), value(d.engine, "DNS_CLIENT/SERVER_IP"), value(d.engine, "BUILD_IN_ADDR")))
        for i, p in enumerate(d.ports):
            e = p.element
            expected["portcfg"].append((did, str(i), *(value(e, k) for k in ("SUBNET", "PORT_GATEWAY", "PORT_DNS", "MACADDRESS", "POWER")),
                "1" if value(e, "PORT_DHCP_ENABLE") in ("true", "1") else "0", *(value(e, k) for k in ("BIA", "DESCRIPTION", "IPV6_LINK_LOCAL"))))
        for vlan in d.engine.findall("VLANS/VLAN"):
            expected["vlancfg"].append((did, str(int(vlan.get("number"))), vlan.get("name", ""), "1" if int(vlan.get("rspan", "0")) else "0"))
        expected["running"].extend((did, str(i), line) for i, line in enumerate(d.running_config))
        expected["startup"].extend((did, str(i), line) for i, line in enumerate(d.startup_config))
    for key, values in expected.items():
        if values != cpp[key]:
            mism.append(key)
    if snap.diagnostics != cpp["diag"]:
        mism.append("diag")
    if snap.physical.diagnostics != cpp["physdiag"]:
        mism.append("physdiag")
    return mism


def main():
    sys.path.insert(0, HERE)
    lib = load_lib(sys.argv)
    print("== documented stage-hash vectors (enterprise) ==")
    if not check_vectors(lib):
        print("VECTOR CHECK FAILED")
        return 1
    print("  all stage hashes + counts match PTRE/file-format.md")
    print("== field-by-field parity vs Python model ==")
    fixtures = ["enterprise-network.pkt", "4 Campus network design.pkt",
                "4 Campus network design2.pkt", "ptre_test.pkt", "samples/smart-home.pkt"]
    total = 0
    for path in fixtures:
        fp = os.path.join(HERE, path)
        if not os.path.exists(fp):
            continue
        mism = check_parity(lib, fp)
        total += len(mism)
        print(f"  {path}: {'OK' if not mism else 'MISMATCH ' + str(mism)}")
    if total:
        print(f"\nPARITY FAILED: {total} mismatches")
        return 1
    print("\nALL CHECKS PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
