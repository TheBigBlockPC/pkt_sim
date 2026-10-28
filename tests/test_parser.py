"""Format contracts from PTRE, independently constructed inputs, real fixtures."""

import hashlib
from pathlib import Path
import unittest
from unittest.mock import patch
import zlib

from pkt_viewer import DecodeError, decode, load
from pkt_viewer.crypto import CryptoUnavailable, TwofishEAX
from pkt_viewer.parser import _inner_transform

ROOT = Path(__file__).resolve().parents[1]


def legacy(payload, *, size=None, suffix=b""):
    frame = (len(payload) if size is None else size).to_bytes(4, "big") + zlib.compress(payload) + suffix
    return _inner_transform(frame)


def device(ref="a", name="Router0", x="1", y="2", extra=""):
    return f"""<DEVICE><ENGINE><SAVE_REF_ID>{ref}</SAVE_REF_ID><NAME>{name}</NAME>
    <TYPE model="2911">Router</TYPE>{extra}</ENGINE>
    <WORKSPACE><LOGICAL><X>{x}</X><Y>{y}</Y><DEVCLUSTERID>1-1</DEVCLUSTERID></LOGICAL></WORKSPACE></DEVICE>"""


def network(devices="", links="", root="PACKETTRACER5"):
    return f"<{root}><VERSION>test</VERSION><NETWORK><DEVICES>{devices}</DEVICES><LINKS>{links}</LINKS></NETWORK></{root}>".encode()


class FormatTests(unittest.TestCase):
    def test_plain_complete_document_and_bytes(self):
        payload = network()
        doc = decode(payload)
        self.assertEqual(doc.profile, "plain")
        self.assertFalse(doc.authenticated)
        self.assertEqual(doc.payload, payload)

    def test_legacy(self):
        doc = decode(legacy(network()))
        self.assertEqual(doc.profile, "legacy")
        self.assertFalse(doc.authenticated)

    def test_historical_roots_and_utf16(self):
        for root in ("PACKETTRACER", "PACKETTRACER5"):
            payload = network(root=root).decode().encode("utf-16")
            doc = decode(payload)
            self.assertEqual(doc.root.tag, root)
            self.assertEqual(doc.payload, payload)

    def test_real_enterprise_contract(self):
        data = (ROOT / "enterprise-network.pkt").read_bytes()
        self.assertEqual(len(data), 76449)
        self.assertEqual(hashlib.sha256(data).hexdigest(), "7e8248ae36e1f218fa60d08c3401b689e396c09321402829e5217fdeb66fc648")
        doc = decode(data)
        self.assertTrue(doc.authenticated)
        self.assertEqual(len(doc.payload), 1332298)
        self.assertEqual(doc.sha256, "1cecc24d9bccdffb988afe316e07d7d42bff4876c95df85ba64236e50f543447")
        snapshot = doc.snapshots[0]
        self.assertEqual((len(snapshot.devices), len(snapshot.links)), (29, 21))
        self.assertTrue(all(link.resolved for link in snapshot.links))
        self.assertEqual(sum(len(d.ports) for d in snapshot.devices), 88)
        self.assertEqual([len(d.running_config) for d in snapshot.devices if d.running_config], [118, 123, 104, 83])
        self.assertEqual(snapshot.devices[0].position, (511.5, 15))

    def test_real_campus(self):
        doc = load(ROOT / "4 Campus network design.pkt")
        self.assertTrue(doc.authenticated)
        self.assertEqual(len(doc.snapshots[0].devices), 45)
        self.assertEqual(sum(l.resolved for l in doc.snapshots[0].links), 41)

    def test_tampering_rejected(self):
        data = bytearray((ROOT / "enterprise-network.pkt").read_bytes())
        data[20] ^= 1
        with self.assertRaisesRegex(DecodeError, "authentication failed"):
            decode(bytes(data))

    def test_authenticated_invalid_payload_does_not_retry_legacy(self):
        with patch.object(TwofishEAX, "decrypt", return_value=b"bad"):
            with self.assertRaisesRegex(DecodeError, "Compressed document is too short"):
                decode(b"x" * 32)

    def test_encrypted_input_can_coincidentally_start_like_xml(self):
        with patch.object(TwofishEAX, "decrypt", return_value=legacy(network())):
            self.assertEqual(decode(b"<" + b"x" * 31).profile, "modern")

    def test_legacy_without_crypto_dependency(self):
        with patch("pkt_viewer.parser.TwofishEAX", side_effect=CryptoUnavailable("Install Libgcrypt")):
            self.assertEqual(decode(legacy(network())).profile, "legacy")
            with self.assertRaisesRegex(DecodeError, "Install Libgcrypt"):
                decode(b"invalid ciphertext" * 3)

    def test_size_prefix_and_actual_output_are_bounded(self):
        payload = network()
        for data in (legacy(payload, size=1), legacy(payload, size=len(payload) + 1)):
            with self.assertRaisesRegex(DecodeError, "size mismatch"):
                decode(data)
        bomb = legacy(b"a" * 1000000, size=8)
        with self.assertRaises(DecodeError):
            decode(bomb, max_bytes=4096)
        with self.assertRaisesRegex(DecodeError, "Declared payload exceeds"):
            decode(legacy(payload, size=100000), max_bytes=4096)

    def test_input_limit_and_empty(self):
        with self.assertRaisesRegex(DecodeError, "Input exceeds"):
            decode(b"12345", max_bytes=4)
        with self.assertRaisesRegex(DecodeError, "empty"):
            decode(b"")
        with self.assertRaises(ValueError):
            load(ROOT / "enterprise-network.pkt", max_bytes=-1)

    def test_trailing_or_concatenated_streams_rejected(self):
        for tail in (b"trailing", zlib.compress(network())):
            with self.assertRaisesRegex(DecodeError, "Unexpected data"):
                decode(legacy(network(), suffix=tail))

    def test_truncation_and_checksum(self):
        framed = _inner_transform(legacy(network()))
        for corrupt in (framed[:-1], framed[:-1] + bytes([framed[-1] ^ 1])):
            with self.assertRaises(DecodeError):
                decode(_inner_transform(corrupt))

    def test_entities_are_inert_and_rejected(self):
        for declaration in (
            '<!DOCTYPE PACKETTRACER5 [<!ENTITY secret SYSTEM "file:///etc/passwd">]>',
            '<!DOCTYPE PACKETTRACER5 [<!ENTITY secret "expanded">]>',
        ):
            payload = (declaration + '<PACKETTRACER5><VERSION>&secret;</VERSION></PACKETTRACER5>').encode()
            with self.assertRaisesRegex(DecodeError, "entity declarations"):
                decode(payload)
            with self.assertRaisesRegex(DecodeError, "entity declarations"):
                decode(payload.decode().encode("utf-16"))

    def test_invalid_xml_not_repaired(self):
        for payload in (b"<PACKETTRACER5><X>\x00</X></PACKETTRACER5>", b"<PACKETTRACER5>", b"<OTHER/>", b"<PACKETTRACER5><x\x03/></PACKETTRACER5>"):
            with self.assertRaises(DecodeError):
                decode(payload)

    def test_control_banner_payload_and_tree_preserved(self):
        payload = network(device(extra="<RUNNINGCONFIG><LINE>banner \x03hello\x03</LINE><LINE>  indent </LINE><LINE/></RUNNINGCONFIG>"))
        doc = decode(legacy(payload))
        self.assertEqual(doc.payload, payload)
        self.assertEqual(doc.snapshots[0].devices[0].running_config, ["banner \x03hello\x03", "  indent ", ""])
        self.assertTrue(doc.diagnostics)

    def test_control_delimiters_in_cdata_and_comments_preserved(self):
        payload = b'<PACKETTRACER5><X><![CDATA[banner \x03text\x03]]></X><!--banner \x03--></PACKETTRACER5>'
        doc = decode(payload)
        self.assertEqual(doc.payload, payload)
        self.assertEqual(doc.root.findtext("X"), "banner \x03text\x03")
        self.assertEqual(doc.root[1].text, "banner \x03")

    def test_unknown_mixed_content_and_order_retained(self):
        payload = b'<PACKETTRACER5><UNKNOWN flag="0">before<A/>between<A key="false">after</A>tail</UNKNOWN><!--keep--><?hint data?></PACKETTRACER5>'
        doc = decode(payload)
        unknown = doc.root.find("UNKNOWN")
        self.assertEqual(unknown.attrib, {"flag": "0"})
        self.assertEqual(unknown.text, "before")
        self.assertEqual([n.tag for n in unknown], ["A", "A"])
        self.assertEqual([n.tail for n in unknown], ["between", "tail"])
        self.assertEqual(len(doc.root), 3)

    def test_depth_limit(self):
        payload = b"<PACKETTRACER5>" + b"<A>" * 260 + b"</A>" * 260 + b"</PACKETTRACER5>"
        with self.assertRaisesRegex(DecodeError, "nesting limit"):
            decode(payload)


class ModelTests(unittest.TestCase):
    def test_repeated_port_siblings_resolve_distinct_labels(self):
        cable = '<LINK><TYPE>eCopper</TYPE><CABLE><FROM>a</FROM><PORT>Gi0/1</PORT><TO>b</TO><PORT>Fa0/2</PORT><TYPE>eStraightThrough</TYPE></CABLE></LINK>'
        snapshot = decode(network(device() + device("b", "Switch"), cable)).snapshots[0]
        link = snapshot.links[0]
        self.assertTrue(link.resolved)
        self.assertEqual((link.from_port, link.to_port), ("Gi0/1", "Fa0/2"))
        self.assertEqual(link.target.name, "Switch")
        self.assertIn("LINK[1]", link.source_path)

    def test_ambiguous_missing_and_unrecognized_endpoints(self):
        for devices, cable in (
            (device() + device(), '<FROM>a</FROM><PORT>x</PORT><TO>a</TO><PORT>y</PORT>'),
            (device(), '<FROM>a</FROM><PORT>x</PORT><TO>missing</TO><PORT>y</PORT>'),
            (device(), '<FROM>a</FROM><TO>a</TO><PORT>x</PORT><PORT>y</PORT>'),
            (device(), ''),
        ):
            snapshot = decode(network(devices, f'<LINK><CABLE>{cable}</CABLE></LINK>')).snapshots[0]
            self.assertFalse(snapshot.links[0].resolved)
            self.assertTrue(snapshot.diagnostics)

    def test_hardware_ports_follow_document_order_and_exclude_dhcp(self):
        hardware = '<MODULE><SLOT><MODULE><PORT><IP>first</IP></PORT></MODULE></SLOT><PORT><IP>second</IP></PORT></MODULE><DHCP_CLIENT><PORT>not hardware</PORT></DHCP_CLIENT>'
        doc = decode(network(device(extra=hardware)))
        ports = doc.snapshots[0].devices[0].ports
        self.assertEqual([p.ip for p in ports], ["first", "second"])
        self.assertIn("MODULE[1]/SLOT[1]/MODULE[1]/PORT[1]", ports[0].source_path)

    def test_invalid_or_missing_coordinates_remain_explicit(self):
        for x in ("", "NaN", "inf", "not-a-number"):
            snapshot = decode(network(device(x=x))).snapshots[0]
            self.assertIsNone(snapshot.devices[0].position)
            self.assertTrue(snapshot.diagnostics)

    def test_activity_snapshot_order_and_independent_ids(self):
        payload = b'<PACKETTRACER5_ACTIVITY><VERSION>activity</VERSION>' + b''.join(
            network(device(name=f"Device {i}")) for i in range(4)
        ) + b'<UNKNOWN>retained</UNKNOWN></PACKETTRACER5_ACTIVITY>'
        doc = decode(legacy(payload))
        self.assertEqual([s.role for s in doc.snapshots], ["User / current", "Initial / reset", "Answer / reference", "Snapshot 4"])
        self.assertEqual([s.devices[0].name for s in doc.snapshots], [f"Device {i}" for i in range(4)])
        self.assertIn("PACKETTRACER5[3]", doc.snapshots[2].source_path)
        self.assertEqual(doc.root.findtext("UNKNOWN"), "retained")

    def test_empty_activity(self):
        doc = decode(b'<PACKETTRACER_ACTIVITY/>')
        self.assertEqual(doc.snapshots, [])
        self.assertTrue(doc.diagnostics)


if __name__ == "__main__":
    unittest.main()
