"""Concise device summaries derived from saved hardware, without model guesses."""

from collections import Counter
from dataclasses import dataclass

from .parser import value


PORT_LABELS = {
    "eCopperFastEthernet": "Fast Ethernet · copper",
    "eCopperGigabitEthernet": "Gigabit Ethernet · copper",
    "eHostWirelessN": "Wireless N · client",
    "eAccessPointWirelessG": "Wireless G · access point",
    "eSmartSerial": "Smart Serial",
    "eBluetooth": "Bluetooth",
    "": "Unspecified port type",
}


@dataclass(frozen=True)
class CapabilitySummary:
    module_port_count: int
    port_types: tuple[tuple[str, int], ...]
    roles: tuple[str, ...]
    wireless: str
    ssid: str
    usb_ports: int | None
    bluetooth_ports: int
    bluetooth_off: int


def summarize(device):
    counts = Counter(port.kind for port in device.ports)
    kinds = {kind.casefold() for kind in counts}
    roles = []
    if device.kind in {"Router", "MultiLayerSwitch"}:
        roles.append("Routing")
    if device.kind in {"Switch", "MultiLayerSwitch"}:
        roles.append("Switching")
    if any("ethernet" in kind for kind in kinds):
        roles.append("Ethernet")
    if any("serial" in kind for kind in kinds):
        roles.append("Serial")
    wireless_kinds = {kind for kind in kinds if "wireless" in kind}
    if not wireless_kinds:
        wireless = "No radio port recorded"
    elif any("accesspoint" in kind for kind in wireless_kinds):
        wireless = "Access point" if all("accesspoint" in kind for kind in wireless_kinds) else "Access point + wireless"
    elif all("hostwireless" in kind for kind in wireless_kinds):
        wireless = "Wireless client"
    else:
        wireless = "Wireless radio"
    # These explicit auxiliary ports are distinct from MODULE/PORT records.
    bluetooth = device.element.findall("ENGINE/BLUETOOTH_PORT/PORT")
    bluetooth_off = sum(value(port, "POWER").casefold() in {"false", "0"} for port in bluetooth)
    try:
        usb = int(value(device.engine, "USB_PORT_COUNT"))
        if not 0 <= usb <= 1_000_000:
            usb = None
    except ValueError:
        usb = None
    return CapabilitySummary(
        len(device.ports), tuple(counts.items()), tuple(roles), wireless,
        device.ssid if wireless_kinds else "", usb, len(bluetooth), bluetooth_off,
    )
