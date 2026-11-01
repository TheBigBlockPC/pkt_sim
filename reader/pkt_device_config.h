#pragma once
#include "pkt_reader.h"

namespace pkt {
// Classification never replaces the saved TYPE/model. Unrecognized devices
// remain inspectable and keep their complete hardware/configuration records.
enum class DeviceFamily { Router, HomeRouter, Switch, MultilayerSwitch, AccessPoint, Host, Hub, Cloud, Modem, Firewall, Controller, IoT, Power, Other };
DeviceFamily device_family(const std::string& kind,const std::string& model="");
const char* family_name(DeviceFamily family);
std::string interface_key(const std::string& name);
std::string interface_type(const std::string& hardware_type);
void map_device_interfaces(Device& device,std::vector<std::string>& diagnostics);
void reconcile_cable_interfaces(Snapshot& snapshot);
void restore_saved_dhcp_leases(Snapshot& snapshot);

struct InterfaceAddress { std::string address,mask; bool secondary=false; };
struct InterfaceConfig {
    std::string name,name_source,source_path,kind,mac,mac_source,bia,description,gateway,dns,ipv4_source;
    int port_index=-1,parent_port=-1;
    bool enabled=true,dhcp=false,encapsulation_native=false;
    bool saved_lease=false;
    std::vector<InterfaceAddress> addresses;
    std::vector<std::string> ipv6_addresses,commands;
    std::string ipv6_link_local,switchport_mode,allowed_vlans="all";
    int access_vlan=1,native_vlan=1,voice_vlan=0,encapsulation_vlan=0;
};
struct DeviceConfiguration {
    DeviceFamily family=DeviceFamily::Other;
    std::vector<InterfaceConfig> interfaces;
    std::vector<VlanConfig> vlans;
    std::vector<std::string> diagnostics;
};
// Saved configuration only: no DHCP requests, generated MACs or topology-based
// rewrites. IOS primary/secondary addresses and logical interfaces are distinct.
DeviceConfiguration device_configuration(const Device& device);
}
