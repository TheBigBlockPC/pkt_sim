import unittest

from pkt_viewer import decode, load
from tests.test_parser import ROOT, device, network


def node(uuid, name, children="", x="1", y="2", kind="3"):
    return f'<NODE><UUID_STR>{uuid}</UUID_STR><NAME>{name}</NAME><TYPE>{kind}</TYPE><X>{x}</X><Y>{y}</Y><CHILDREN>{children}</CHILDREN></NODE>'


def document(devices, nodes):
    data = network(devices).decode().replace('</PACKETTRACER5>', f'<PHYSICALWORKSPACE>{nodes}</PHYSICALWORKSPACE></PACKETTRACER5>')
    return decode(data.encode())


def placed_device(path, extra=""):
    return device(extra=extra).replace('<WORKSPACE>', f'<WORKSPACE><PHYSICAL>{path}</PHYSICAL>')


class PhysicalTests(unittest.TestCase):
    def test_real_fixtures_resolve_all_devices(self):
        for filename, nodes, devices in (("enterprise-network.pkt", 34, 29), ("4 Campus network design.pkt", 54, 45)):
            snapshot = load(ROOT / filename).snapshots[0]
            workspace = snapshot.physical
            self.assertEqual(len(workspace.nodes), nodes)
            self.assertEqual(len(workspace.placements), devices)
            self.assertTrue(all(p.node_index is not None for p in workspace.placements.values()))
            self.assertEqual(workspace.diagnostics, [])
            for dev in snapshot.devices:
                placement = workspace.placements[dev.index]
                self.assertEqual(workspace.nodes[placement.node_index].name, dev.name)

    def test_hierarchy_joins_path_and_preserves_order(self):
        tree = node("root", "City", node("room", "Office", node("device", "Different name", kind="6")))
        workspace = document(placed_device("root,room,device"), tree).snapshots[0].physical
        self.assertEqual([n.name for n in workspace.nodes], ["City", "Office", "Different name"])
        placement = workspace.placements[0]
        self.assertEqual(placement.node_index, 2)
        self.assertEqual([n.index for n in workspace.ancestors(2)], [0, 1, 2])
        self.assertEqual(workspace.nodes[2].device_indices, [0])
        self.assertIn("CHILDREN[1]/NODE[1]", workspace.nodes[2].source_path)

    def test_duplicate_uuid_paths_are_unresolved(self):
        tree = node("root", "City", node("same", "A") + node("same", "B"))
        workspace = document(placed_device("root,same"), tree).snapshots[0].physical
        self.assertIsNone(workspace.placements[0].node_index)
        self.assertIn("Ambiguous", workspace.placements[0].reason)

    def test_device_name_and_original_uuid_are_not_join_keys(self):
        data = placed_device("root,missing").replace('</WORKSPACE>', '<PHYSICAL_CPUR><ORIGINAL_DEVICE_UUID>device</ORIGINAL_DEVICE_UUID></PHYSICAL_CPUR></WORKSPACE>')
        workspace = document(data, node("root", "City", node("device", "Router0"))).snapshots[0].physical
        self.assertIsNone(workspace.placements[0].node_index)
        self.assertTrue(workspace.diagnostics)

    def test_same_leaf_uuid_under_distinct_parents_is_unambiguous(self):
        tree = node("root", "City", node("a", "A", node("same", "Device A")) + node("b", "B", node("same", "Device B")))
        workspace = document(placed_device("root,b,same"), tree).snapshots[0].physical
        self.assertEqual(workspace.nodes[workspace.placements[0].node_index].name, "Device B")

    def test_absent_physical_data_is_explicit(self):
        workspace = decode(network(device())).snapshots[0].physical
        self.assertEqual(workspace.nodes, [])
        self.assertIsNone(workspace.placements[0].node_index)
        self.assertIn("No saved", workspace.placements[0].reason)

    def test_invalid_coordinates_and_unknown_types_preserved(self):
        tree = node("root", "Location", x="NaN", kind="future-enum")
        workspace = document("", tree).snapshots[0].physical
        self.assertIsNone(workspace.nodes[0].position)
        self.assertEqual(workspace.nodes[0].kind, "future-enum")


if __name__ == "__main__":
    unittest.main()
