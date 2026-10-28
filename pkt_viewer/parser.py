"""Independent reader based on the behavioral specifications in PTRE/."""

from collections import Counter
from dataclasses import dataclass, field
import hashlib
import math
from pathlib import Path
import uuid
import xml.etree.ElementTree as ET
import zlib

from .crypto import AuthenticationError, CryptoUnavailable, TwofishEAX
from .physical import PhysicalWorkspace, read_physical

MAX_BYTES = 512 * 1024 * 1024
NETWORK_ROOTS = {"PACKETTRACER", "PACKETTRACER5"}
ACTIVITY_ROOTS = {"PACKETTRACER_ACTIVITY", "PACKETTRACER5_ACTIVITY"}


class DecodeError(ValueError):
    """An invalid, unsupported, or oversized input document."""


def value(node, path, default=""):
    found = node.find(path) if node is not None else None
    return found.text if found is not None and found.text is not None else default


@dataclass
class Port:
    source_path: str
    element: ET.Element

    @property
    def kind(self):
        return value(self.element, "TYPE")

    @property
    def ip(self):
        return value(self.element, "IP")


@dataclass
class Device:
    index: int
    ref_id: str
    name: str
    kind: str
    model: str
    system_name: str
    power: str
    position: tuple[float, float] | None
    cluster: str
    source_path: str
    element: ET.Element
    ports: list[Port]
    running_config: list[str]
    startup_config: list[str]

    @property
    def engine(self):
        return self.element.find("ENGINE")

    @property
    def ssid(self):
        return (value(self.engine, "WIRELESS_SERVER/WIRELESS_COMMON/SSID")
                or value(self.engine, "WIRELESS_CLIENT/WIRELESS_COMMON/SSID"))


@dataclass
class Link:
    index: int
    kind: str
    cable_type: str
    from_ref: str
    to_ref: str
    from_port: str
    to_port: str
    functional: str
    source_path: str
    element: ET.Element
    recognized: bool
    source: Device | None = None
    target: Device | None = None

    @property
    def resolved(self):
        return self.recognized and self.source is not None and self.target is not None


@dataclass
class Note:
    text: str
    position: tuple[float, float]
    cluster: str
    source_path: str


@dataclass
class Snapshot:
    role: str
    version: str
    source_path: str
    element: ET.Element
    devices: list[Device] = field(default_factory=list)
    links: list[Link] = field(default_factory=list)
    notes: list[Note] = field(default_factory=list)
    diagnostics: list[str] = field(default_factory=list)
    physical: PhysicalWorkspace = field(default_factory=PhysicalWorkspace)


@dataclass
class Document:
    payload: bytes
    root: ET.Element
    profile: str
    snapshots: list[Snapshot]
    diagnostics: list[str]
    source: str = ""

    @property
    def authenticated(self):
        return self.profile == "modern"

    @property
    def sha256(self):
        return hashlib.sha256(self.payload).hexdigest()

    @property
    def version(self):
        return value(self.root, "VERSION")


class _SafeTreeBuilder(ET.TreeBuilder):
    def __init__(self):
        super().__init__(insert_comments=True, insert_pis=True)
        self.depth = self.count = 0

    def doctype(self, name, pubid, system):
        raise DecodeError("XML document type / entity declarations are not allowed.")

    def start(self, tag, attrs):
        self.depth += 1
        self.count += 1
        if self.depth > 256 or self.count > 1_000_000:
            raise DecodeError("XML exceeds the element count or nesting limit.")
        return super().start(tag, attrs)

    def end(self, tag):
        self.depth -= 1
        return super().end(tag)


def _parse_xml(payload):
    diagnostics = []
    derived = payload
    marker = None
    # Only the documented UTF-8 banner delimiter is tolerated. U+E000 is legal
    # XML character data but not an XML name character, so broken markup stays
    # invalid. A literal marker also round-trips CDATA, comments, and PI text.
    if b"\x03" in payload and not payload.startswith((b"\xff\xfe", b"\xfe\xff")):
        marker = "\ue000" + uuid.uuid4().hex
        derived = payload.replace(b"\x03", marker.encode("utf-8"))
        diagnostics.append("Preserved XML-incompatible 0x03 banner delimiters in the derived tree; original payload is unchanged.")
    try:
        root = ET.fromstring(derived, parser=ET.XMLParser(target=_SafeTreeBuilder()))
    except (ET.ParseError, LookupError, ValueError) as exc:
        raise DecodeError(f"Invalid XML document: {exc}") from exc
    if root.tag not in NETWORK_ROOTS | ACTIVITY_ROOTS:
        raise DecodeError(f"Unsupported document root: {root.tag!r}.")
    if marker:
        for node in root.iter():
            if node.text:
                node.text = node.text.replace(marker, "\x03")
            if node.tail:
                node.tail = node.tail.replace(marker, "\x03")
            for key, text in node.attrib.items():
                node.attrib[key] = text.replace(marker, "\x03")
    return root, diagnostics


def _inner_transform(data):
    size = len(data)
    return bytes(byte ^ ((size - i) & 255) for i, byte in enumerate(data))


def _decompress(data, max_bytes):
    framed = _inner_transform(data)
    if len(framed) < 6:
        raise DecodeError("Compressed document is too short.")
    size = int.from_bytes(framed[:4], "big")
    if size > max_bytes:
        raise DecodeError(f"Declared payload exceeds the {max_bytes:,}-byte limit.")
    stream = zlib.decompressobj()
    try:
        # Bound actual output as well as the prefix. No unlimited flush follows.
        payload = stream.decompress(framed[4:], min(size, max_bytes) + 1)
    except zlib.error as exc:
        raise DecodeError(f"Invalid compressed document: {exc}") from exc
    if len(payload) != size:
        raise DecodeError(f"Decompressed size mismatch: expected {size:,}, got {len(payload):,} bytes.")
    if not stream.eof:
        raise DecodeError("Compressed document is truncated or exceeds its declared size.")
    if stream.unused_data or stream.unconsumed_tail:
        raise DecodeError("Unexpected data after the compressed document.")
    return payload


def _paths(root, base):
    result = {}
    pending = [(root, base)]
    while pending:
        node, path = pending.pop()
        result[node] = path
        counts = Counter()
        for child in node:
            if isinstance(child.tag, str):
                counts[child.tag] += 1
                pending.append((child, f"{path}/{child.tag}[{counts[child.tag]}]"))
    return result


def _position(node, x_path, y_path):
    try:
        x, y = float(value(node, x_path)), float(value(node, y_path))
        return (x, y) if math.isfinite(x) and math.isfinite(y) else None
    except (ValueError, OverflowError):
        return None


def _snapshot(root, role, path):
    snapshot = Snapshot(role, value(root, "VERSION"), path, root)
    paths = _paths(root, path)
    ids = {}
    for i, node in enumerate(root.findall("NETWORK/DEVICES/DEVICE")):
        engine = node.find("ENGINE")
        ports = []
        if engine is not None:
            hardware = engine.findall("MODULE")
            if hardware:
                # Descend only through hardware branches, never DHCP PORT text.
                pending = [(module, "ENGINE") for module in reversed(hardware)]
                while pending:
                    branch, parent_tag = pending.pop()
                    if branch.tag == "PORT" and parent_tag == "MODULE":
                        ports.append(Port(paths[branch], branch))
                    else:
                        pending.extend((n, branch.tag) for n in reversed(branch)
                                       if n.tag in {"MODULE", "SLOT", "SUB_SLOT", "PORT"})
        kind_node = engine.find("TYPE") if engine is not None else None
        device = Device(
            i, value(engine, "SAVE_REF_ID"), value(engine, "NAME", f"Device {i + 1}"),
            value(engine, "TYPE", "Unknown"), kind_node.get("model", "") if kind_node is not None else "",
            value(engine, "SYS_NAME"), value(engine, "POWER"),
            _position(node, "WORKSPACE/LOGICAL/X", "WORKSPACE/LOGICAL/Y"),
            value(node, "WORKSPACE/LOGICAL/DEVCLUSTERID"), paths[node], node, ports,
            [n.text or "" for n in node.findall("ENGINE/RUNNINGCONFIG/LINE")],
            [n.text or "" for n in node.findall("ENGINE/STARTUPCONFIG/LINE")],
        )
        snapshot.devices.append(device)
        if device.position is None:
            snapshot.diagnostics.append(f"{device.name}: missing/invalid saved logical coordinates; using a display fallback.")
        if device.ref_id:
            ids.setdefault(device.ref_id, []).append(device)
        else:
            snapshot.diagnostics.append(f"{device.name}: no SAVE_REF_ID; endpoints cannot resolve to this device.")
    for ref_id, devices in ids.items():
        if len(devices) > 1:
            snapshot.diagnostics.append(f"Ambiguous duplicate device reference: {ref_id}.")
    for i, node in enumerate(root.findall("NETWORK/LINKS/LINK")):
        cable = node.find("CABLE")
        endpoints = [c.tag for c in cable if c.tag in {"FROM", "TO", "PORT"}] if cable is not None else []
        recognized = endpoints == ["FROM", "PORT", "TO", "PORT"]
        ports = cable.findall("PORT") if cable is not None else []
        link = Link(
            i, value(node, "TYPE"), value(cable, "TYPE"), value(cable, "FROM"), value(cable, "TO"),
            (ports[0].text or "") if recognized else "", (ports[1].text or "") if recognized else "",
            value(cable, "FUNCTIONAL"), paths[node], node, recognized,
        )
        if recognized:
            sources, targets = ids.get(link.from_ref, []), ids.get(link.to_ref, [])
            link.source = sources[0] if len(sources) == 1 else None
            link.target = targets[0] if len(targets) == 1 else None
        if not link.resolved:
            snapshot.diagnostics.append(f"Link {i + 1}: unrecognized cable structure or unresolved endpoint; retained in XML.")
        snapshot.links.append(link)
    for node in root.findall("PHYSICALWORKSPACE/NOTES/NOTE"):
        position = _position(node, "X", "Y")
        if position is not None:
            snapshot.notes.append(Note(value(node, "TEXT"), position, value(node, "NOTECLUSTERID"), paths[node]))
    snapshot.physical = read_physical(root, snapshot.devices, paths)
    return snapshot


def _document(payload, root, profile, diagnostics, source):
    if root.tag in NETWORK_ROOTS:
        snapshots = [_snapshot(root, "Network", f"/{root.tag}")]
    else:
        snapshots = []
        counts = Counter()
        for child in root:
            if child.tag in NETWORK_ROOTS:
                counts[child.tag] += 1
                role = ["User / current", "Initial / reset", "Answer / reference"]
                index = len(snapshots)
                snapshots.append(_snapshot(child, role[index] if index < 3 else f"Snapshot {index + 1}",
                                           f"/{root.tag}/{child.tag}[{counts[child.tag]}]"))
        if not snapshots:
            diagnostics.append("Activity has no recognized network snapshots.")
    return Document(payload, root, profile, snapshots, diagnostics, source)


def decode(data: bytes, *, source="", max_bytes=MAX_BYTES) -> Document:
    """Decode without executing any serialized scripts or following paths.

    Original decompressed bytes and the full ordered ElementTree are retained.
    Only authentication failure allows a legacy retry after a modern attempt.
    """
    if max_bytes < 1:
        raise ValueError("max_bytes must be positive")
    if len(data) > max_bytes:
        raise DecodeError(f"Input exceeds the {max_bytes:,}-byte limit.")
    if not data:
        raise DecodeError("The input file is empty.")
    plain_error = None
    if data.lstrip().startswith((b"<", b"\xef\xbb\xbf", b"\xff\xfe", b"\xfe\xff")):
        try:
            root, diagnostics = _parse_xml(data)
        except DecodeError as exc:
            # An encrypted/legacy file can coincidentally begin with '<'. Only
            # a complete recognized document selects the plain profile.
            plain_error = str(exc)
        else:
            return _document(data, root, "plain", diagnostics, source)
    crypto_error = None
    if len(data) >= 16:
        size = len(data)
        envelope = bytes(byte ^ ((size * (1 - i)) & 255) for i, byte in enumerate(reversed(data)))
        try:
            plaintext = TwofishEAX().decrypt(envelope)
        except AuthenticationError:
            pass
        except CryptoUnavailable as exc:
            crypto_error = str(exc)
        else:
            # Authenticated, but invalid payloads must never fall through.
            payload = _decompress(plaintext, max_bytes)
            root, diagnostics = _parse_xml(payload)
            return _document(payload, root, "modern", diagnostics, source)
    try:
        payload = _decompress(data, max_bytes)
        root, diagnostics = _parse_xml(payload)
    except DecodeError as exc:
        if plain_error:
            raise DecodeError(plain_error + " No valid modern or legacy document was found.") from exc
        if crypto_error:
            raise DecodeError(crypto_error + f" Legacy decoding also failed: {exc}") from exc
        raise DecodeError(f"Not a supported PKT document (modern authentication failed; legacy decoding failed: {exc}).") from exc
    return _document(payload, root, "legacy", diagnostics, source)


def load(path, *, max_bytes=MAX_BYTES):
    if max_bytes < 1:
        raise ValueError("max_bytes must be positive")
    path = Path(path)
    with path.open("rb") as stream:
        data = stream.read(max_bytes + 1)
    return decode(data, source=str(path), max_bytes=max_bytes)
