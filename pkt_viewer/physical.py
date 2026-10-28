"""Saved physical hierarchy and explicit UUID-path device placement joins."""

from collections import defaultdict
from dataclasses import dataclass, field
import math
import xml.etree.ElementTree as ET


def text(node, path):
    return node.findtext(path, default="") if node is not None else ""


def coordinates(node):
    try:
        result = float(text(node, "X")), float(text(node, "Y"))
        return result if all(math.isfinite(n) for n in result) else None
    except (ValueError, OverflowError):
        return None


@dataclass
class PhysicalNode:
    index: int
    name: str
    kind: str
    uuid: str
    uuid_path: tuple[str, ...]
    source_path: str
    position: tuple[float, float] | None
    element: ET.Element
    parent: int | None
    children: list[int] = field(default_factory=list)
    device_indices: list[int] = field(default_factory=list)


@dataclass
class PhysicalPlacement:
    device_index: int
    uuid_path: tuple[str, ...]
    node_index: int | None
    cpur: ET.Element | None
    reason: str = ""


@dataclass
class PhysicalWorkspace:
    nodes: list[PhysicalNode] = field(default_factory=list)
    roots: list[int] = field(default_factory=list)
    placements: dict[int, PhysicalPlacement] = field(default_factory=dict)
    diagnostics: list[str] = field(default_factory=list)

    def ancestors(self, index):
        result = []
        while index is not None:
            node = self.nodes[index]
            result.append(node)
            index = node.parent
        return list(reversed(result))


def read_physical(root, devices, paths):
    workspace = PhysicalWorkspace()
    by_path = defaultdict(list)
    def visit(element, parent, uuid_path):
        uuid = text(element, "UUID_STR")
        node = PhysicalNode(
            len(workspace.nodes), text(element, "NAME") or "Unnamed location",
            text(element, "TYPE"), uuid, uuid_path + (uuid,), paths[element],
            coordinates(element), element, parent,
        )
        workspace.nodes.append(node)
        if all(node.uuid_path):
            by_path[node.uuid_path].append(node.index)
        if parent is None:
            workspace.roots.append(node.index)
        else:
            workspace.nodes[parent].children.append(node.index)
        for child in element.findall("CHILDREN/NODE"):
            visit(child, node.index, node.uuid_path)
    for node in root.findall("PHYSICALWORKSPACE/NODE"):
        visit(node, None, ())
    for device in devices:
        raw = text(device.element, "WORKSPACE/PHYSICAL")
        uuid_path = tuple(part.strip() for part in raw.split(",")) if raw.strip() else ()
        candidates = by_path.get(uuid_path, [])
        node_index = candidates[0] if len(candidates) == 1 else None
        reason = ""
        if node_index is None:
            reason = ("No saved physical UUID path" if not uuid_path else
                      "Ambiguous physical UUID path" if len(candidates) > 1 else
                      "Saved physical UUID path does not resolve")
            if workspace.nodes or uuid_path:
                workspace.diagnostics.append(f"{device.name}: {reason}.")
        else:
            workspace.nodes[node_index].device_indices.append(device.index)
        workspace.placements[device.index] = PhysicalPlacement(
            device.index, uuid_path, node_index, device.element.find("WORKSPACE/PHYSICAL_CPUR"), reason,
        )
    return workspace
