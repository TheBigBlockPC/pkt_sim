import unittest

from pkt_viewer import decode, load
from pkt_viewer.capabilities import PORT_LABELS, summarize
from tests.test_parser import ROOT, device, network


class CapabilityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.devices = {d.name: d for d in load(ROOT / "enterprise-network.pkt").snapshots[0].devices}

    def test_switch_count_is_saved_hardware_not_connected_cables(self):
        summary = summarize(self.devices["Switch0"])
        self.assertEqual(summary.module_port_count, 26)
        self.assertEqual(dict(summary.port_types), {"eCopperFastEthernet": 24, "eCopperGigabitEthernet": 2})
        self.assertIn("Switching", summary.roles)
        self.assertEqual(summary.wireless, "No radio port recorded")

    def test_wireless_access_point_and_client(self):
        ap = summarize(self.devices["Access Point SALES"])
        self.assertEqual(ap.module_port_count, 2)
        self.assertEqual(ap.wireless, "Access point")
        self.assertEqual(ap.ssid, "SALES_WIFI")
        laptop = summarize(self.devices["Laptop0"])
        self.assertEqual(laptop.wireless, "Wireless client")
        self.assertEqual(laptop.module_port_count, 1)
        self.assertEqual(laptop.usb_ports, 2)
        self.assertEqual((laptop.bluetooth_ports, laptop.bluetooth_off), (1, 1))

    def test_saved_wireless_profiles_do_not_imply_radio_hardware(self):
        pc = self.devices["Sales3"]
        self.assertIsNotNone(pc.engine.find("WIRELESS_CLIENT"))
        summary = summarize(pc)
        self.assertEqual(summary.wireless, "No radio port recorded")
        self.assertEqual(summary.ssid, "")
        self.assertEqual(summary.module_port_count, 1)

    def test_router_and_serial_ports(self):
        router = load(ROOT / "4 Campus network design.pkt").snapshots[0].devices[0]
        summary = summarize(router)
        self.assertEqual(summary.module_port_count, 5)
        self.assertEqual(dict(summary.port_types)["eSmartSerial"], 2)
        self.assertIn("Routing", summary.roles)
        self.assertIn("Serial", summary.roles)

    def test_unknown_types_and_empty_hardware_remain_explicit(self):
        doc = decode(network(device(extra='<MODULE><PORT><TYPE>future-enum</TYPE></PORT><PORT><TYPE/></PORT></MODULE><USB_PORT_COUNT>bad</USB_PORT_COUNT>')))
        summary = summarize(doc.snapshots[0].devices[0])
        self.assertEqual(summary.port_types, (("future-enum", 1), ("", 1)))
        self.assertEqual(PORT_LABELS[""], "Unspecified port type")
        self.assertIsNone(summary.usb_ports)
        empty = summarize(self.devices["Power Distribution Device0"])
        self.assertEqual((empty.module_port_count, empty.port_types), (0, ()))

    def test_blank_cellular_slot_is_not_given_a_guessed_type(self):
        summary = summarize(self.devices["Smartphone0"])
        self.assertEqual(summary.module_port_count, 2)
        self.assertIn(("", 1), summary.port_types)
        self.assertEqual(summary.bluetooth_ports, 1)


if __name__ == "__main__":
    unittest.main()
