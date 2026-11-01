#include "pkt_reader.h"
#include "pkt_sim.h"

#include <cstdio>
#include <stdexcept>
#include <string>

using namespace pkt;

static void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

static std::string port(const std::string& extra = "") {
    return "<PORT><TYPE>eCopperGigabitEthernet</TYPE><POWER>true</POWER>" + extra + "</PORT>";
}

// A home router with clients on two separate LAN sockets and a host on WAN.
// Decode real XML so these checks cover reader settings as well as simulation.
static Snapshot fixture() {
    std::string xml = R"(<PACKETTRACER5><NETWORK><DEVICES>
      <DEVICE><ENGINE><TYPE model="HomeRouter-PT-AC">WirelessRouterNewGeneration</TYPE>
      <NAME>Home</NAME><SAVE_REF_ID>r</SAVE_REF_ID><POWER>true</POWER><MODULE>)";
    for (int i = 0; i < 5; ++i) xml += port();
    xml += R"(</MODULE><LAN_IP_ADDRESS>192.168.0.1</LAN_IP_ADDRESS>
      <LAN_SUBNET_MASK>255.255.255.0</LAN_SUBNET_MASK>
      <INTERNET_IP_ADDRESS>198.51.100.1</INTERNET_IP_ADDRESS>
      <INTERNET_SUBNET_MASK>255.255.255.252</INTERNET_SUBNET_MASK>
      <DHCP_SERVER><ENABLED>1</ENABLED><POOLS><POOL>
      <NETWORK>192.168.0.0</NETWORK><MASK>255.255.255.0</MASK>
      <START_IP>192.168.0.100</START_IP><END_IP>192.168.0.101</END_IP>
      <DEFAULT_ROUTER>0.0.0.0</DEFAULT_ROUTER><DNS_SERVER>192.168.0.53</DNS_SERVER>
      </POOL></POOLS></DHCP_SERVER></ENGINE></DEVICE>)";
    for (int i = 1; i <= 3; ++i) {
        xml += "<DEVICE><ENGINE><TYPE>Pc</TYPE><NAME>PC" + std::to_string(i) +
               "</NAME><SAVE_REF_ID>p" + std::to_string(i) + "</SAVE_REF_ID><MODULE>";
        if (i < 3)
            xml += port("<PORT_DHCP_ENABLE>true</PORT_DHCP_ENABLE><MACADDRESS>0001.0000.000" +
                        std::to_string(i) + "</MACADDRESS>");
        else
            xml += port("<IP>198.51.100.2</IP><SUBNET>255.255.255.252</SUBNET>"
                        "<PORT_GATEWAY>198.51.100.1</PORT_GATEWAY>");
        xml += "</MODULE></ENGINE></DEVICE>";
    }
    xml += "</DEVICES><LINKS>";
    for (int i = 1; i <= 3; ++i)
        xml += "<LINK><TYPE>eCopper</TYPE><CABLE><TYPE>eStraightThrough</TYPE>"
               "<FROM>r</FROM><PORT>" +
               (i == 3 ? std::string("Internet") : "GigabitEthernet " + std::to_string(i)) +
               "</PORT><TO>p" + std::to_string(i) + "</TO><PORT>GigabitEthernet0</PORT>"
               "</CABLE></LINK>";
    xml += "</LINKS></NETWORK></PACKETTRACER5>";
    return decode(std::vector<uint8_t>(xml.begin(), xml.end())).snapshots.at(0);
}

static bool delivered(const Simulator& sim, const std::string& name) {
    for (const auto& e : sim.events())
        if (e.type.rfind("delivered: ICMP echo reply", 0) == 0 && e.src.rfind(name + " ", 0) == 0)
            return true;
    return false;
}

static void home_dhcp_and_forwarding() {
    Snapshot snap = fixture();
    require(snap.devices[0].dhcp_pools.size() == 1, "reader lost native DHCP pool");
    require(snap.devices[1].ports[0].dhcp_enabled, "reader lost DHCP client flag");
    require(snap.devices[3].ports[0].subnet == "255.255.255.252", "reader lost subnet mask");
    Simulator sim(snap);
    require(sim.net().links.size() == 3, "home router cable mapping failed");
    require(sim.start_dhcp_clients() == 2, "both DHCP clients must start");
    require(sim.start_dhcp_clients() == 0, "duplicate startup must not consume more offers");
    sim.run_for(1000000);
    const auto& a = sim.net().devices[1].ifaces[0];
    const auto& b = sim.net().devices[2].ifaces[0];
    require(a.ip.str() == "192.168.0.100" && b.ip.str() == "192.168.0.101", "clients did not receive unique addresses from saved range");
    require(a.gateway.str() == "192.168.0.1" && a.dns.str() == "192.168.0.53", "lease options not installed");
    require(a.mac.str() == "00:01:00:00:00:01", "saved MAC not preserved");
    require(sim.net().devices[3].ifaces[0].prefix == 30, "static /30 mask replaced");
    for (const auto& e : sim.events())
        require(!(e.type.rfind("DHCP ", 0) == 0 && e.src.rfind("Home Internet ", 0) == 0), "LAN DHCP leaked to WAN");
    for (auto pair : {std::pair<int, int>{1, 2}, {2, 1}, {1, 0}, {1, 3}}) {
        auto before = sim.events().size();
        require(sim.send_icmp(pair.first, pair.second) == 1, "ping could not be sent");
        sim.run_for(1000000);
        bool got_reply = false;
        for (size_t i = before; i < sim.events().size(); ++i)
            if (sim.events()[i].type.rfind("delivered: ICMP echo reply", 0) == 0)
                got_reply = true;
        require(got_reply, "LAN bridge/router/WAN ping failed");
    }
    require(!sim.nat_table(0).empty(), "WAN traffic did not create NAT mapping");
    sim.reset();
    require(sim.net().devices[1].ifaces[0].ip.is_zero(), "reset retained dynamic lease");
    require(sim.start_dhcp_clients() == 2, "DHCP did not restart after reset");
    sim.run_for(1000000);
    require(sim.net().devices[1].ifaces[0].ip.str() == "192.168.0.100", "reset did not restore pool allocation");
}

static void pool_exhaustion_and_timeout() {
    auto snap = fixture();
    snap.devices[0].dhcp_pools[0].end = "192.168.0.100";
    Simulator sim(snap);
    sim.start_dhcp_clients();
    sim.run_for(1000000);
    require(!sim.net().devices[1].ifaces[0].ip.is_zero(), "first client did not obtain only lease");
    require(sim.net().devices[2].ifaces[0].ip.is_zero(), "pool handed out address past END_IP");
    require(!sim.net().devices[2].dhcp_waiting, "failed DHCP never timed out");
    require(sim.send_dhcp(2) == 1, "client cannot retry DHCP after timeout");
    sim.run_for(1000000);
    require(sim.net().devices[2].ifaces[0].ip.is_zero(), "retry reused another client's lease");
    sim.run_for(1234);
    require(sim.now() == 2001234, "idle run_for did not advance virtual time");
}

static void static_settings_and_shutdown() {
    auto snap = fixture();
    snap.devices[1].ports[0].ip = "192.168.0.100";
    snap.devices[1].ports[0].subnet = "255.255.255.0";
    snap.devices[1].ports[0].gateway = "192.168.0.254";
    snap.devices[1].ports[0].dhcp_enabled = false;
    Simulator sim(snap);
    require(sim.net().devices[1].ifaces[0].gateway.str() == "192.168.0.254", "saved gateway overwritten by inferred gateway");
    require(sim.start_dhcp_clients() == 1, "static host attempted DHCP");
    sim.run_for(1000000);
    require(sim.net().devices[2].ifaces[0].ip.str() == "192.168.0.101", "DHCP offered an address already owned by a static host");
    snap.devices[2].ports[0].power = "false";
    Simulator down(snap);
    require(!down.net().devices[2].ifaces[0].up, "cable attachment powered up disabled port");
    require(down.start_dhcp_clients() == 0, "disabled port started DHCP");
}

static void routed_arp_identity() {
    auto snap = fixture();
    snap.devices[0].kind = "Router";
    // This test changes the imported hardware family; its old home-router
    // interface names no longer describe the replacement router.
    for(auto& p:snap.devices[0].ports){p.name.clear();p.name_source.clear();}
    snap.devices[0].dhcp_pools.clear();
    snap.devices[0].running_config = {
        "interface GigabitEthernet0/0", " ip address 198.51.100.1 255.255.255.252",
        "interface GigabitEthernet0/1", " ip address 192.168.0.1 255.255.255.0"};
    snap.links.erase(snap.links.begin() + 1); // remove second LAN client
    snap.links[0].from_port = "GigabitEthernet0/1";
    snap.links[1].from_port = "GigabitEthernet0/0";
    auto& client = snap.devices[1].ports[0];
    client.ip = "192.168.0.100";
    client.subnet = "255.255.255.0";
    client.gateway = "192.168.0.1";
    Simulator sim(snap);
    require(sim.send_icmp(1, 3) == 1, "routed ping could not start");
    sim.run_for(1000000);
    require(delivered(sim, "PC1"), "routed ping failed");
    bool saw_router_arp = false;
    for (const auto& e : sim.events())
        if (e.type == "ARP request" && e.src.rfind("Home GigabitEthernet0/0 ", 0) == 0) {
            saw_router_arp = true;
            require(e.pkt.arp_sender_ip.str() == "198.51.100.1", "router ARP advertised forwarded host's IP");
        }
    require(saw_router_arp, "routed ARP was not exercised");
    const auto& outside = sim.net().devices[3].arp_cache;
    for (const auto& entry : outside)
        require(entry.ip.str() != "192.168.0.100", "router poisoned outside host ARP cache");
}

int main() {
    int failed = 0;
    for (auto test : {std::pair<const char*, void (*)()>{"home DHCP and forwarding", home_dhcp_and_forwarding},
                      {"pool exhaustion and timeout", pool_exhaustion_and_timeout},
                      {"static settings and shutdown", static_settings_and_shutdown},
                      {"routed ARP identity", routed_arp_identity}}) {
        try { test.second(); std::printf("PASS %s\n", test.first); }
        catch (const std::exception& e) { ++failed; std::printf("FAIL %s: %s\n", test.first, e.what()); }
    }
    return failed;
}
