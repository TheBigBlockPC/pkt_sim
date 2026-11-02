// pkt_sim.cpp — deterministic event-based 7-layer network simulator.
//
// Implements everything declared in pkt_sim.h. See doc/cpp-architecture.md for
// the design. Determinism: virtual clock in integer µs, event min-heap keyed
// by (time, seq), no wall clock, no std::random_device.

#include "pkt_sim.h"

#include "pkt_reader.h"
#include "pkt_device_config.h"
#include "pkt_l2.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace pkt {

namespace {

constexpr int64_t kCopperDelayUs = 10;    // per cable hop
constexpr int64_t kWirelessDelayUs = 100;
constexpr int64_t kSerialDelayUs = 1000;
constexpr int64_t kArpRetryUs = 100000;   // 100 ms between ARP retries
constexpr int kArpRetries = 3;

enum EvKind : int { EV_ARRIVE = 0, EV_ARPRETRY = 1, EV_DHCP_TIMEOUT = 2 };

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string tolower_copy(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// Lowercase alphanumerics only — canonical key for name matching.
std::string norm_name(const std::string& s) {
    std::string out;
    for (char c : s)
        if (std::isalnum((unsigned char)c)) out += (char)std::tolower((unsigned char)c);
    return out;
}

// Normalize an interface label for fuzzy matching: expand Gi/Fa/Se
// abbreviations, ignore whitespace, preserve slash/dot boundaries.
std::string norm_ifname(const std::string& name) { return interface_key(name); }

std::vector<std::string> split_ws(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream in(s);
    std::string tok;
    while (in >> tok) out.push_back(tok);
    return out;
}

uint32_t popcount32(uint32_t x) {
    uint32_t c = 0;
    while (x) { x &= x - 1; ++c; }
    return c;
}

// ---------------------------------------------------------------- roles -----
Role role_of(const std::string& kind) {
    switch(device_family(kind)) {
        case DeviceFamily::Router:case DeviceFamily::HomeRouter:case DeviceFamily::Firewall:return Role::Router;
        case DeviceFamily::Switch:case DeviceFamily::MultilayerSwitch:case DeviceFamily::Hub:case DeviceFamily::Modem:return Role::Switch;
        case DeviceFamily::AccessPoint:case DeviceFamily::Controller:return Role::AccessPoint;
        case DeviceFamily::Host:case DeviceFamily::IoT:return Role::Host;
        default:return Role::Other;
    }
}

// Model-specific interface naming (Packet Tracer conventions, calibrated
// against the fixtures):
//   Router          GigabitEthernet0/{i} 0-based, Serial0/0/{i} 0-based
//   Switch          FastEthernet0/{i}, GigabitEthernet0/{i} 1-based
//   MultiLayerSwitch GigabitEthernet1/0/{i} 1-based
//   Host            FastEthernet0 (first copper), Wireless0
//   AccessPoint     "Port {i}" (wired, 0-based), Wireless0
std::string name_interface(Role role, const std::string& kind, const std::string& port_kind,
                           std::map<std::string, int>& counters) {
    std::string type;
    if (port_kind.find("GigabitEthernet") != std::string::npos) type = "GigabitEthernet";
    else if (port_kind.find("FastEthernet") != std::string::npos) type = "FastEthernet";
    else if (port_kind.find("Serial") != std::string::npos) type = "Serial";
    else if (port_kind.find("Wireless") != std::string::npos) type = "Wireless";
    else type = "Port";
    int n = ++counters[type]; // 1-based per type
    auto itoa = [](int x) { return std::to_string(x); };
    if (role == Role::Router) {
        if (type == "Serial") return "Serial0/0/" + itoa(n - 1);
        if (type != "Port" && type != "Wireless") return type + "0/" + itoa(n - 1);
        if (type == "Wireless") return "Wireless0/" + itoa(n - 1);
        return "Port " + itoa(n - 1);
    }
    if (role == Role::Switch) {
        if (kind == "MultiLayerSwitch") {
            if (type == "Serial") return "Serial0/0/" + itoa(n - 1);
            if (type == "GigabitEthernet" || type == "FastEthernet")
                return type + "1/0/" + itoa(n);
            if (type == "Wireless") return "Wireless0/" + itoa(n - 1);
            return "Port " + itoa(n - 1);
        }
        if (type == "GigabitEthernet" || type == "FastEthernet") return type + "0/" + itoa(n);
        if (type == "Serial") return "Serial0/0/" + itoa(n - 1);
        if (type == "Wireless") return "Wireless0/" + itoa(n - 1);
        return "Port " + itoa(n - 1);
    }
    if (role == Role::AccessPoint) {
        if (type == "GigabitEthernet" || type == "FastEthernet") return "Port " + itoa(n - 1);
        if (type == "Wireless") return "Wireless" + (n > 1 ? itoa(n - 1) : std::string("0"));
        return "Port " + itoa(n - 1);
    }
    if (role == Role::Host) {
        if (type == "GigabitEthernet" || type == "FastEthernet") return type + itoa(n - 1);
        if (type == "Wireless") return "Wireless" + (n > 1 ? itoa(n - 1) : std::string("0"));
        return "Port " + itoa(n - 1);
    }
    return "Port " + itoa(n - 1);
}

// ------------------------------------------------------- IOS config parsing --
struct IfaceCfg {
    std::string name;
    Ipv4Addr ip;
    uint8_t prefix = 0;
    bool nat_in = false, nat_out = false;
    bool down = false;
    bool address_set = false, dhcp = false, state_set = false;
    bool trunk = false, restrict_vlans = false, dot1q_native = false;
    uint16_t access_vlan = 1, native_vlan = 1, dot1q_vlan = 0;
    std::vector<uint16_t> allowed_vlans;
};

struct DevCfg {
    struct StaticRoute { Ipv4Prefix prefix; Ipv4Addr next_hop; std::string iface; int distance=1; };
    std::vector<StaticRoute> routes;
    std::vector<IfaceCfg> ifaces;
    std::vector<SimDevice::DhcpPool> pools;
    std::vector<std::pair<Ipv4Addr, Ipv4Addr>> excluded; // inclusive ranges
    std::string nat_overload_if; // "ip nat inside source list N interface X overload"
    std::string nat_pool_name;
    std::map<std::string, Ipv4Prefix> named_pools; // "ip pool NAME net mask"
    bool http_server_cfg = false;
    bool rip = false;
    std::vector<Ipv4Addr> dns_refs; // "ip name-server X"
};

// IOS comma/range syntax, bounded to valid VLAN IDs.
std::vector<uint16_t> vlan_list(const std::string& text) {
    std::set<uint16_t> values;
    std::istringstream input(text); std::string part;
    while(std::getline(input,part,',')) {
        int first=0,last=0;
        if(std::sscanf(part.c_str(),"%d-%d",&first,&last)!=2) {
            if(std::sscanf(part.c_str(),"%d",&first)!=1)continue;
            last=first;
        }
        for(int n=std::max(1,first);n<=std::min(4094,last);++n)values.insert(uint16_t(n));
    }
    return {values.begin(),values.end()};
}

DevCfg parse_config(const std::vector<std::string>& lines) {
    DevCfg cfg;
    std::string cur_if;
    bool in_pool = false;
    int cur_if_idx = -1;
    int cur_pool_idx = -1;
    for (const std::string& raw : lines) {
        std::string s = trim(raw);
        bool indented = !raw.empty() && (raw[0] == ' ' || raw[0] == '\t');
        if (s.empty()) continue;
        if (s == "!" || s == "exit" || s == "end") { in_pool = false; cur_if_idx=-1; cur_if.clear(); continue; }
        // Accept both show-running-config indentation and pasted configuration
        // commands. Interface/pool context ends on a global command or exit.
        bool global=s.rfind("interface ",0)==0 || s.rfind("router ",0)==0 ||
            s.rfind("ip route ",0)==0 || s.rfind("no ip route ",0)==0 ||
            s.rfind("ip dhcp ",0)==0 || s.rfind("ip nat inside source ",0)==0 ||
            s.rfind("ip pool ",0)==0 || s.rfind("ip name-server ",0)==0 ||
            s=="ip http server" || s.rfind("line ",0)==0 || s.rfind("vlan ",0)==0 ||
            s.rfind("hostname ",0)==0;
        if (global || (!indented && cur_if_idx<0 && !in_pool)) {
            in_pool = false;
            if (s.rfind("interface ", 0) == 0) {
                cur_if = trim(s.substr(10));
                cur_if_idx = -1;
                for (int i = 0; i < (int)cfg.ifaces.size(); ++i)
                    if (norm_ifname(cfg.ifaces[i].name) == norm_ifname(cur_if)) cur_if_idx = i;
                if (cur_if_idx < 0) { cfg.ifaces.push_back(IfaceCfg{}); cfg.ifaces.back().name=cur_if; cur_if_idx = (int)cfg.ifaces.size() - 1; }
                continue;
            }
            cur_if.clear();
            cur_if_idx = -1;
            if (s.rfind("ip route ",0)==0 || s.rfind("no ip route ",0)==0) {
                bool remove=s.rfind("no ",0)==0;
                auto v=split_ws(remove?s.substr(3):s);
                if(v.size()>=5 && v[2]!="vrf") {
                    DevCfg::StaticRoute route;
                    route.prefix={Ipv4Addr::from_dotted(v[2]),uint8_t(popcount32(Ipv4Addr::from_dotted(v[3]).v))};
                    route.prefix.net.v &= route.prefix.mask().v;
                    size_t n=4;
                    if(v[n].find('.')==std::string::npos || !std::isdigit(static_cast<unsigned char>(v[n][0]))) {
                        route.iface=v[n++];
                        if(n<v.size() && std::isdigit(static_cast<unsigned char>(v[n][0])) && v[n].find('/')!=std::string::npos)route.iface+=v[n++];
                    }
                    if(n<v.size() && v[n].find('.')!=std::string::npos)route.next_hop=Ipv4Addr::from_dotted(v[n++]);
                    if(n<v.size() && v[n].find_first_not_of("0123456789")==std::string::npos)route.distance=std::atoi(v[n].c_str());
                    auto same=[&](const DevCfg::StaticRoute& r){return r.prefix.net==route.prefix.net && r.prefix.bits==route.prefix.bits && r.next_hop==route.next_hop && norm_ifname(r.iface)==norm_ifname(route.iface);};
                    cfg.routes.erase(std::remove_if(cfg.routes.begin(),cfg.routes.end(),same),cfg.routes.end());
                    if(!remove && route.distance>0 && route.distance<255)cfg.routes.push_back(route);
                }
                continue;
            }
            if (s.rfind("ip dhcp pool ", 0) == 0) {
                cfg.pools.push_back(SimDevice::DhcpPool{});
                cur_pool_idx = (int)cfg.pools.size() - 1;
                in_pool = true;
                continue;
            }
            if (s.rfind("ip dhcp excluded-address ", 0) == 0) {
                std::vector<std::string> v = split_ws(s); // ip dhcp excluded-address A [B]
                if (v.size() >= 4) {
                    Ipv4Addr a = Ipv4Addr::from_dotted(v[3]);
                    Ipv4Addr b = v.size() >= 5 ? Ipv4Addr::from_dotted(v[4]) : a;
                    if (!a.is_zero()) cfg.excluded.push_back({a, b});
                }
                continue;
            }
            if (s.rfind("ip nat inside source list ", 0) == 0) {
                auto pos_if = s.find(" interface ");
                auto pos_pool = s.find(" pool ");
                if (pos_if != std::string::npos) {
                    std::vector<std::string> v =
                        split_ws(trim(s.substr(pos_if + 11))); // "GigabitEthernet0/1 overload"
                    if (!v.empty()) cfg.nat_overload_if = v[0];
                } else if (pos_pool != std::string::npos) {
                    std::vector<std::string> v = split_ws(trim(s.substr(pos_pool + 6)));
                    if (!v.empty()) cfg.nat_pool_name = v[0];
                }
                continue;
            }
            if (s.rfind("ip pool ", 0) == 0) {
                std::vector<std::string> v = split_ws(s); // ip pool NAME net mask
                if (v.size() >= 5) {
                    Ipv4Prefix p;
                    p.net = Ipv4Addr::from_dotted(v[3]);
                    uint32_t m = Ipv4Addr::from_dotted(v[4]).v;
                    p.bits = (uint8_t)std::min(32u, popcount32(m));
                    cfg.named_pools[v[2]] = p;
                }
                continue;
            }
            if (s.rfind("ip name-server ", 0) == 0) {
                Ipv4Addr a = Ipv4Addr::from_dotted(trim(s.substr(15)));
                if (!a.is_zero()) cfg.dns_refs.push_back(a);
                continue;
            }
            if (s == "ip http server") { cfg.http_server_cfg = true; continue; }
            if (s == "router rip") { cfg.rip = true; continue; }
            continue;
        }
        // indented line
        if (in_pool && cur_pool_idx >= 0) {
            SimDevice::DhcpPool& pl = cfg.pools[cur_pool_idx];
            if (s.rfind("network ", 0) == 0) {
                std::vector<std::string> v = split_ws(s);
                if (v.size() >= 3) {
                    pl.base = Ipv4Addr::from_dotted(v[1]);
                    uint32_t m = Ipv4Addr::from_dotted(v[2]).v;
                    pl.prefix = (uint8_t)std::min(32u, popcount32(m));
                    pl.base.v &= Ipv4Prefix{pl.base, pl.prefix}.mask().v;
                    uint32_t hostbits = 32u - pl.prefix;
                    pl.count = hostbits >= 2 ? (1u << (hostbits - 1)) * 2u - 2u : 0;
                }
            } else if (s.rfind("default-router ", 0) == 0) {
                pl.gw = Ipv4Addr::from_dotted(trim(s.substr(15)));
            } else if (s.rfind("dns-server ", 0) == 0) {
                pl.dns = Ipv4Addr::from_dotted(trim(s.substr(11)));
            }
            continue;
        }
        if (cur_if_idx >= 0) {
            IfaceCfg& ic = cfg.ifaces[cur_if_idx];
            if (s.rfind("ip address ", 0) == 0) {
                std::vector<std::string> v = split_ws(s); // ip address A B
                if (v.size() >= 4) {
                    ic.address_set=true;ic.dhcp=false;
                    ic.ip = Ipv4Addr::from_dotted(v[2]);
                    uint32_t m = Ipv4Addr::from_dotted(v[3]).v;
                    ic.prefix = (uint8_t)std::min(32u, popcount32(m));
                } else if(v.size()==3 && v[2]=="dhcp") {
                    ic.address_set=true;ic.dhcp=true;ic.ip={};ic.prefix=0;
                }
            } else if (s == "no ip address") {
                ic.address_set=true;ic.dhcp=false;ic.ip={};ic.prefix=0;
            } else if (s == "ip nat inside") {
                ic.nat_in = true;
            } else if (s == "ip nat outside") {
                ic.nat_out = true;
            } else if(s == "switchport mode trunk") {
                ic.trunk=true;
            } else if(s == "switchport mode access") {
                ic.trunk=false;
            } else if(s.rfind("switchport access vlan ",0)==0) {
                auto v=vlan_list(s.substr(23));if(!v.empty())ic.access_vlan=v[0];
            } else if(s.rfind("switchport trunk native vlan ",0)==0) {
                auto v=vlan_list(s.substr(29));if(!v.empty())ic.native_vlan=v[0];
            } else if(s.rfind("switchport trunk allowed vlan ",0)==0) {
                std::string spec=trim(s.substr(30));
                bool add=spec.rfind("add ",0)==0, remove=spec.rfind("remove ",0)==0;
                if(add)spec=spec.substr(4);
                if(remove)spec=spec.substr(7);
                auto vlans=vlan_list(spec);
                if(spec=="all"){ic.restrict_vlans=false;ic.allowed_vlans.clear();}
                else {
                    if((add || remove) && !ic.restrict_vlans)ic.allowed_vlans=vlan_list("1-4094");
                    if(!add && !remove)ic.allowed_vlans=vlans;
                    else if(add)ic.allowed_vlans.insert(ic.allowed_vlans.end(),vlans.begin(),vlans.end());
                    else for(auto v:vlans)ic.allowed_vlans.erase(std::remove(ic.allowed_vlans.begin(),ic.allowed_vlans.end(),v),ic.allowed_vlans.end());
                    ic.restrict_vlans=true;
                }
            } else if(s.rfind("encapsulation dot1Q ",0)==0 || s.rfind("encapsulation dot1q ",0)==0) {
                auto v=vlan_list(s.substr(20));if(!v.empty())ic.dot1q_vlan=v[0];
                ic.dot1q_native=s.find(" native")!=std::string::npos;
            } else if (s == "shutdown" || s == "no shutdown") {
                ic.down = s=="shutdown";ic.state_set=true;
            }
        }
    }
    return cfg;
}

} // namespace

// ============================================================= addresses ====

std::string MacAddr::str() const {
    char buf[20];
    std::snprintf(buf, sizeof buf, "%02x:%02x:%02x:%02x:%02x:%02x", b[0], b[1], b[2],
                  b[3], b[4], b[5]);
    return buf;
}

MacAddr MacAddr::from_bytes(const uint8_t raw[6]) {
    MacAddr m;
    std::memcpy(m.b, raw, 6);
    return m;
}

bool MacAddr::parse(const std::string& s) {
    std::string t = tolower_copy(trim(s));
    // collect hex pairs
    std::string hex;
    for (char c : t)
        if (std::isxdigit((unsigned char)c)) hex += c;
    if (hex.size() != 12) return false;
    for (int i = 0; i < 6; ++i)
        b[i] = (uint8_t)std::stoi(hex.substr(2 * i, 2), nullptr, 16);
    return true;
}

MacAddr MacAddr::from_str(const std::string& s) {
    MacAddr m;
    m.parse(s);
    return m;
}

std::string Ipv4Addr::str() const {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%u.%u.%u.%u", (v >> 24) & 0xFF, (v >> 16) & 0xFF,
                  (v >> 8) & 0xFF, v & 0xFF);
    return buf;
}

Ipv4Addr Ipv4Addr::from_dotted(const std::string& s) {
    std::string t = trim(s);
    uint32_t out = 0;
    int parts = 0, cur = 0;
    for (char c : t) {
        if (c == '.') {
            out = (out << 8) | cur;
            cur = 0;
            ++parts;
            if (parts > 3) return Ipv4Addr{0};
        } else if (std::isdigit((unsigned char)c)) {
            cur = cur * 10 + (c - '0');
            if (cur > 255) return Ipv4Addr{0};
        } else {
            return Ipv4Addr{0};
        }
    }
    if (parts != 3) return Ipv4Addr{0};
    out = (out << 8) | cur;
    return Ipv4Addr{out};
}

Ipv4Addr Ipv4Prefix::mask() const {
    if (bits >= 32) return Ipv4Addr{0xFFFFFFFFu};
    if (bits == 0) return Ipv4Addr{0};
    return Ipv4Addr{(0xFFFFFFFFu << (32 - bits)) & 0xFFFFFFFFu};
}

bool Ipv4Prefix::contains(const Ipv4Addr& a) const {
    if (a.is_zero()) return false;
    return (a.v & mask().v) == (net.v & mask().v);
}

Ipv4Addr Simulator::broadcast_of(const Ipv4Prefix& p) {
    return Ipv4Addr{p.net.v | ~p.mask().v};
}

// ================================================================ packet ====

std::string Packet::summary() const {
    std::ostringstream o;
    if (ethertype == 0x0806) {
        if (l7_type == "request")
            o << "ARP who-has " << arp_target_ip.str() << " tell " << arp_sender_ip.str();
        else
            o << "ARP " << arp_sender_ip.str() << " is-at " << l2_src.str();
        return o.str();
    }
    if(vlan_tag)o << "VLAN " << vlan_tag << "  ";
    o << "IP " << l3_src.str() << " -> " << l3_dst.str() << " ttl=" << (int)ttl;
    switch (proto) {
        case 1: o << " ICMP echo " << (l7_type == "echo request" ? "request" : "reply"); break;
        case 17:
            if (l4_dst == 67 || l4_dst == 68) o << " DHCP " << l7_type;
            else if (l4_dst == 53 || l4_src == 53)
                o << " DNS " << (l4_src == 53 ? "answer" : "query");
            else o << " UDP " << l4_src << " -> " << l4_dst;
            break;
        case 6: o << " TCP " << l4_src << " -> " << l4_dst << " " << l7_type; break;
        default: o << " proto=" << (int)proto;
    }
    if (!payload.empty()) o << " | " << payload;
    return o.str();
}

std::string Packet::layers() const {
    std::ostringstream o;
    char hex[8];
    std::snprintf(hex, sizeof hex, "%04x", ethertype);
    o << "L2  " << l2_src.str() << " -> " << l2_dst.str() << "  ethertype=0x" << hex;
    if (ethertype == 0x0806) {
        o << "\nARP sender_ip=" << arp_sender_ip.str() << "  target_ip="
          << arp_target_ip.str() << "  (" << (l7_type == "request" ? "request" : "reply")
          << ")";
    } else {
        o << "\nL3  " << l3_src.str() << " -> " << l3_dst.str() << "  ttl=" << (int)ttl
          << "\nL4  proto=" << (int)proto << "  " << l4_src << " -> " << l4_dst
          << "\nL7  " << l7_type;
        if (!payload.empty()) o << "  payload=" << payload;
    }
    if (!path.empty()) {
        o << "\npath  ";
        for (size_t i = 0; i < path.size(); ++i) {
            if (i) o << " -> ";
            o << path[i];
        }
    }
    return o.str();
}

// =========================================================== model helpers ==

SimInterface& SimDevice::iface_at(int global) { return ifaces[global % 1000]; }
const SimInterface& SimDevice::iface_at(int global) const { return ifaces[global % 1000]; }

int SimNetwork::device_by_name(const std::string& name) const {
    for (const auto& d : devices)
        if (d.name == name) return d.index;
    return -1;
}

int SimNetwork::host_by_name(const std::string& name) const {
    for (const auto& d : devices)
        if (d.name == name && d.role == Role::Host) return d.index;
    return -1;
}

SimDevice* SimNetwork::find(int idx) {
    if (idx < 0 || idx >= (int)devices.size()) return nullptr;
    return &devices[idx];
}

const SimDevice* SimNetwork::find(int idx) const {
    if (idx < 0 || idx >= (int)devices.size()) return nullptr;
    return &devices[idx];
}

namespace {

int first_ip_iface(const SimDevice& d) {
    for (int i = 0; i < (int)d.ifaces.size(); ++i)
        if (!d.ifaces[i].ip.is_zero() && d.ifaces[i].up && d.ifaces[i].peer>=0) return i;
    return -1;
}

MacAddr arp_lookup(const SimDevice& d, const Ipv4Addr& ip) {
    for (const auto& e : d.arp_cache)
        if (e.ip == ip) return e.mac;
    return MacAddr{};
}

void arp_upsert(SimDevice& d, const Ipv4Addr& ip, const MacAddr& mac, int64_t now) {
    for (auto& e : d.arp_cache)
        if (e.ip == ip) { e.mac = mac; e.seen = now; return; }
    d.arp_cache.push_back({ip, mac, now});
}

void mac_learn(SimDevice& d, int iface_global, const MacAddr& mac, int64_t now, uint16_t vlan) {
    for (auto& e : d.mac_table)
        if (e.mac == mac && e.vlan == vlan) { e.iface = iface_global; e.seen = now; return; }
    d.mac_table.push_back({mac, iface_global, now, vlan});
}

bool prefix_seen(std::map<uint64_t, bool>& seen, const Ipv4Prefix& p) {
    uint64_t key = ((uint64_t)(p.net.v & p.mask().v) << 8) | p.bits;
    if (seen.count(key)) return true;
    seen[key] = true;
    return false;
}

} // namespace

// ====================================================== SimNetwork build ====
std::string normalize_interface_name(const std::string& name) { return interface_key(name); }

void SimNetwork::build_from(const Snapshot& snap) {
    devices.clear();
    links.clear();
    devices.reserve(snap.devices.size());

    // 1) devices + interfaces (naming, MACs, saved IPs)
    for (const auto& rd : snap.devices) {
        SimDevice sd;
        sd.index = (int)devices.size();
        sd.name = rd.name;
        sd.kind = rd.kind;
        sd.role = role_of(rd.kind);
        if(sd.role==Role::Other && (rd.kind.empty() || rd.kind=="Unknown")) {
            auto family=device_family(rd.kind,rd.model);if(family==DeviceFamily::Router || family==DeviceFamily::Firewall)sd.role=Role::Router;
            else if(family==DeviceFamily::Switch || family==DeviceFamily::MultilayerSwitch)sd.role=Role::Switch;
        }
        sd.home_router = device_family(rd.kind,rd.model)==DeviceFamily::HomeRouter;
        std::map<std::string, int> counters;
        for (int pi = 0; pi < (int)rd.ports.size(); ++pi) {
            const auto& rp = rd.ports[pi];
            SimInterface si;
            si.device = sd.index;
            si.index = pi;
            si.management=rp.kind=="eConsole" || rp.kind=="eRS232" || rp.kind=="eAuxiliary" || rp.kind=="eUSB";
            si.name = name_interface(sd.role, rd.kind, rp.kind, counters);
            if(!rp.name.empty())si.name=rp.name;
            si.mac = Simulator::derive_mac(rd.name, pi, sd.role == Role::AccessPoint);
            MacAddr saved_mac = MacAddr::from_str(rp.mac);
            if (!saved_mac.is_zero()) si.mac = saved_mac;
            si.saved_mac = rp.mac;
            si.admin_up=rp.power!="false" && rp.power!="0";
            si.up = rd.power != "false" && rd.power != "0" && si.admin_up;
            si.dhcp_enabled = rp.dhcp_enabled;
            si.gateway = Ipv4Addr::from_dotted(rp.gateway.empty() ? rd.gateway : rp.gateway);
            si.dns = Ipv4Addr::from_dotted(rp.dns);
            if (!rp.ip.empty()) {
                si.ip = Ipv4Addr::from_dotted(rp.ip);
                si.saved_ip = rp.ip;
                si.prefix = rp.subnet.empty() ? 24 : popcount32(Ipv4Addr::from_dotted(rp.subnet).v);
            }
            if (sd.home_router) {
                // Hardware order: WAN, four switched LAN ports, then radios.
                if(rp.name.empty())si.name = pi == 0 ? "Internet" :
                    (rp.kind.find("Wireless") != std::string::npos ? "Wireless" + std::to_string(pi - 5)
                                                                  : "GigabitEthernet " + std::to_string(pi));
                si.bridge_group = pi == 0 ? -1 : 0;
                si.ip = Ipv4Addr::from_dotted(pi == 0 ? rd.internet_ip : rd.lan_ip);
                si.prefix = popcount32(Ipv4Addr::from_dotted(pi == 0 ? rd.internet_subnet : rd.lan_subnet).v);
                si.gateway = pi == 0 ? Ipv4Addr::from_dotted(rd.internet_gateway) : Ipv4Addr{};
                si.saved_ip = si.ip.is_zero() ? "" : si.ip.str();
                si.nat_inside = pi != 0;
                si.nat_outside = pi == 0;
            }
            sd.ifaces.push_back(si);
        }
        devices.push_back(std::move(sd));
    }

    // per-device name maps
    std::vector<std::map<std::string, int>> exact(devices.size());
    std::vector<std::map<std::string, int>> fuzzy(devices.size());
    for (auto& d : devices)
        for (int i = 0; i < (int)d.ifaces.size(); ++i) {
            exact[d.index][d.ifaces[i].name] = i;
            fuzzy[d.index][norm_ifname(d.ifaces[i].name)] = i;
        }

    // 2) running configs: iface IPs/masks/NAT/shutdown, pools, services
    std::vector<DevCfg> cfgs(devices.size());
    std::vector<Ipv4Addr> dns_refs;
    for (size_t i = 0; i < devices.size(); ++i) {
        cfgs[i] = parse_config(snap.devices[i].running_config);
        for (auto& a : cfgs[i].dns_refs) dns_refs.push_back(a);
        for (auto& pl : cfgs[i].pools)
            if (!pl.dns.is_zero()) dns_refs.push_back(pl.dns);
    }
    for (size_t i = 0; i < devices.size(); ++i) {
        auto& d = devices[i];
        auto& cfg = cfgs[i];
        for (auto& ic : cfg.ifaces) {
            int li = -1;
            auto it = exact[d.index].find(ic.name);
            if (it != exact[d.index].end()) li = it->second;
            else {
                auto it2 = fuzzy[d.index].find(norm_ifname(ic.name));
                if (it2 != fuzzy[d.index].end()) li = it2->second;
            }
            if (li < 0) {
                // 802.1Q subinterface ("GigabitEthernet0/0.10"): a logical L3
                // interface riding on the physical port's L2 domain — this is
                // how a router routes between VLANs on a trunk. Vlan1/SVIs and
                // unknown names are skipped (no hardware domain to ride on).
                size_t dot = ic.name.find('.');
                if (dot == std::string::npos) continue;
                std::string base = ic.name.substr(0, dot);
                int pi = -1;
                auto it3 = exact[d.index].find(base);
                if (it3 != exact[d.index].end()) pi = it3->second;
                else {
                    auto it4 = fuzzy[d.index].find(norm_ifname(base));
                    if (it4 != fuzzy[d.index].end()) pi = it4->second;
                }
                if (pi < 0) continue; // no physical port to ride on
                const auto& base_if = d.ifaces[pi];
                SimInterface sub;
                sub.device = d.index;
                sub.index = (int)d.ifaces.size();
                sub.name = ic.name;
                sub.mac = base_if.mac; // shares the port's MAC
                sub.up = base_if.up;
                sub.peer = base_if.peer;
                sub.link_delay_us = base_if.link_delay_us;
                sub.parent = pi;
                d.ifaces.push_back(std::move(sub));
                li = (int)d.ifaces.size() - 1;
            }
            auto& si = d.ifaces[li];
            if(ic.address_set) {
                si.ip=ic.ip;si.prefix=ic.prefix;si.dhcp_enabled=ic.dhcp;
                si.saved_ip=ic.ip.is_zero()?"":ic.ip.str();
            }
            si.trunk=ic.trunk;si.access_vlan=ic.access_vlan;si.native_vlan=ic.native_vlan;
            si.restrict_vlans=ic.restrict_vlans;si.allowed_vlans=ic.allowed_vlans;
            si.dot1q_vlan=ic.dot1q_vlan;si.dot1q_native=ic.dot1q_native;
            si.nat_inside = ic.nat_in;
            si.nat_outside = ic.nat_out;
            if(ic.state_set)si.admin_up=!ic.down;
            si.up=snap.devices[i].power!="false" && snap.devices[i].power!="0" && si.admin_up;
        }
        d.dhcp_pools = cfg.pools;
        for (const auto& saved : snap.devices[i].dhcp_pools) {
            if(snap.devices[i].dhcp_server_enabled==false)continue;
            SimDevice::DhcpPool pl{};
            pl.base = Ipv4Addr::from_dotted(saved.network);
            pl.prefix = popcount32(Ipv4Addr::from_dotted(saved.mask).v);
            pl.base.v &= Ipv4Prefix{pl.base, pl.prefix}.mask().v;
            pl.start = Ipv4Addr::from_dotted(saved.start);
            Ipv4Addr end = Ipv4Addr::from_dotted(saved.end);
            uint32_t broadcast = pl.base.v | ~Ipv4Prefix{pl.base, pl.prefix}.mask().v;
            if (pl.start.v <= pl.base.v || end.v >= broadcast || end.v < pl.start.v) continue;
            pl.count = end.v - pl.start.v + 1;
            pl.gw = Ipv4Addr::from_dotted(saved.gateway);
            if (d.home_router && pl.gw.is_zero())
                pl.gw = Ipv4Addr::from_dotted(snap.devices[i].lan_ip);
            pl.dns = Ipv4Addr::from_dotted(saved.dns);
            d.dhcp_pools.push_back(std::move(pl));
        }
        if (!cfg.excluded.empty())
            for (auto& pl : d.dhcp_pools)
                for (auto& r : cfg.excluded) {
                    uint64_t first = std::max(r.first.v, pl.base.v);
                    uint64_t last = std::min(r.second.v, pl.base.v | ~Ipv4Prefix{pl.base, pl.prefix}.mask().v);
                    for (uint64_t a = first; a <= last; ++a)
                        pl.excluded.push_back(static_cast<uint32_t>(a));
                }
        if (!cfg.nat_overload_if.empty()) {
            auto it = exact[d.index].find(cfg.nat_overload_if);
            if (it != exact[d.index].end() && !d.ifaces[it->second].ip.is_zero()) {
                d.nat_pool = d.ifaces[it->second].ip;
                d.nat_prefix = d.ifaces[it->second].prefix;
            }
        } else if (!cfg.nat_pool_name.empty()) {
            auto it = cfg.named_pools.find(cfg.nat_pool_name);
            if (it != cfg.named_pools.end()) {
                d.nat_pool = Ipv4Addr{it->second.net.v + 1};
                d.nat_prefix = it->second.bits;
            }
        }
        d.dhcp_server = !d.dhcp_pools.empty();
        d.http_server = cfg.http_server_cfg ||
                        (d.kind == "Server" && tolower_copy(d.name).find("web") != std::string::npos);
        if (snap.devices[i].http_enabled) d.http_server = *snap.devices[i].http_enabled;
        for (auto& a : dns_refs)
            for (auto& si : d.ifaces)
                if (si.ip == a) { d.dns_server = true; break; }
        if (snap.devices[i].dns_enabled) d.dns_server = *snap.devices[i].dns_enabled;
        if (d.home_router && !d.ifaces.empty()) d.nat_pool = d.ifaces[0].ip;
    }
    // The saved-settings model is authoritative for imported addresses, MACs
    // and interface identities. Simulation configuration must not collapse a
    // secondary address into the primary or replace recorded per-port MACs.
    for(auto& d:devices) {
        const auto& rd=snap.devices[d.index];auto saved=device_configuration(rd);
        for(const auto& config:saved.interfaces) {
            int index=config.port_index;
            if(index<0)for(size_t j=0;j<d.ifaces.size();++j)if(interface_key(d.ifaces[j].name)==interface_key(config.name)){index=int(j);break;}
            if(index<0) {
                SimInterface logical;logical.device=d.index;logical.index=int(d.ifaces.size());logical.name=config.name;logical.parent=config.parent_port;
                logical.mac=Simulator::derive_mac(rd.name,logical.index,false);d.ifaces.push_back(logical);index=logical.index;
            }
            auto& si=d.ifaces[index];
            if(!config.name.empty())si.name=config.name;
            si.ip={};si.prefix=0;si.saved_ip.clear();
            for(const auto& address:config.addresses)if(!address.secondary) {
                si.ip=Ipv4Addr::from_dotted(address.address);si.prefix=address.mask.empty()?24:uint8_t(popcount32(Ipv4Addr::from_dotted(address.mask).v));si.saved_ip=address.address;break;
            }
            auto mac=MacAddr::from_str(config.mac);
            if(!mac.is_zero()){si.mac=mac;si.saved_mac=config.mac;}
            else if(config.parent_port>=0){si.mac=d.ifaces[config.parent_port].mac;si.saved_mac=d.ifaces[config.parent_port].saved_mac;}
            si.admin_up=config.enabled;si.up=rd.power!="false" && rd.power!="0" && config.enabled;si.dhcp_enabled=config.dhcp;
            si.gateway=Ipv4Addr::from_dotted(config.gateway);si.dns=Ipv4Addr::from_dotted(config.dns);
            si.trunk=config.switchport_mode=="trunk";si.access_vlan=uint16_t(config.access_vlan);si.native_vlan=uint16_t(config.native_vlan);
            si.dot1q_vlan=uint16_t(config.encapsulation_vlan);si.dot1q_native=config.encapsulation_native;
            si.restrict_vlans=config.allowed_vlans!="all";si.allowed_vlans=si.restrict_vlans?vlan_list(config.allowed_vlans):std::vector<uint16_t>{};
        }
    }
    // auto-exclude: a device-owned interface IP inside a pool (e.g. a router
    // subinterface .1) must never be handed out by DHCP
    for (auto& d : devices) {
        if (d.dhcp_pools.empty()) continue;
        for (auto& e : devices)
            for (auto& si : e.ifaces) {
                if (si.ip.is_zero()) continue;
                for (auto& pl : d.dhcp_pools)
                    if (Ipv4Prefix{pl.base, pl.prefix}.contains(si.ip))
                        pl.excluded.push_back(si.ip.v);
            }
    }

    // 3) cables → links. Each cable end claims one interface per device:
    // Exact/normalized labels for imported hardware; ordinal fallback is only
    // for legacy hand-built snapshots without saved interface identities.
    auto match_iface = [&](int dev, const std::string& label,
                           std::vector<char>& used) -> int {
        auto& d = devices[dev];
        auto it = exact[dev].find(label);
        if (it != exact[dev].end() && !used[it->second]) return it->second;
        auto it2 = fuzzy[dev].find(norm_ifname(label));
        if (it2 != fuzzy[dev].end() && !used[it2->second]) {
            d.ifaces[it2->second].name = label; // adopt the cable's authoritative label
            return it2->second;
        }
        if(!snap.devices[dev].source_path.empty() || std::all_of(snap.devices[dev].ports.begin(),snap.devices[dev].ports.end(),[](const Port& p){return !p.name.empty();}))return -1;
        for (int i = 0; i < (int)d.ifaces.size(); ++i)
            if (!used[i] && d.ifaces[i].parent < 0) { d.ifaces[i].name = label; return i; }
        return -1;
    };
    for (const auto& rl : snap.links) {
        if(rl.kind=="eConsole")continue; // management cable, not an IP data link
        if (!rl.recognized || rl.source < 0 || rl.target < 0) continue;
        if (rl.source >= (int)devices.size() || rl.target >= (int)devices.size()) continue;
        std::vector<char> usedA(devices[rl.source].ifaces.size(), 0);
        std::vector<char> usedB(devices[rl.target].ifaces.size(), 0);
        for (const auto& L : links) {
            if (L.a / 1000 == rl.source) usedA[L.a % 1000] = 1;
            if (L.b / 1000 == rl.source) usedA[L.b % 1000] = 1;
            if (L.a / 1000 == rl.target) usedB[L.a % 1000] = 1;
            if (L.b / 1000 == rl.target) usedB[L.b % 1000] = 1;
        }
        int ai = match_iface(rl.source, rl.from_port, usedA);
        int bi = match_iface(rl.target, rl.to_port, usedB);
        if (ai < 0 || bi < 0) continue;
        if(devices[rl.source].ifaces[ai].management || devices[rl.target].ifaces[bi].management)continue;
        int ga = devices[rl.source].iface_global(ai);
        int gb = devices[rl.target].iface_global(bi);
        int64_t delay = rl.kind.find("Serial") != std::string::npos ? kSerialDelayUs
                        : rl.kind.find("Fiber")!=std::string::npos ? 5 : kCopperDelayUs;
        SimLink sl;
        sl.a = ga;
        sl.b = gb;
        sl.delay_us = delay;
        sl.type = rl.cable_type.empty() ? "cable" : rl.cable_type;
        auto& ia = devices[rl.source].ifaces[ai];
        auto& ib = devices[rl.target].ifaces[bi];
        ia.peer = gb;
        ib.peer = ga;
        ia.link_delay_us = delay;
        ib.link_delay_us = delay;
        links.push_back(sl);
    }

    // 4) wireless links (host SSID == AP SSID)
    for (size_t i = 0; i < devices.size(); ++i) {
        auto& d = devices[i];
        if (d.role != Role::Host) continue;
        if (snap.devices[i].ssid.empty() || snap.devices[i].ssid == "Default") continue;
        int wi = -1;
        for (int k = 0; k < (int)d.ifaces.size(); ++k)
            if (d.ifaces[k].name.rfind("Wireless", 0) == 0) { wi = k; break; }
        if (wi < 0) continue;
        for (size_t j = 0; j < devices.size(); ++j) {
            auto& ap = devices[j];
            if (ap.role != Role::AccessPoint) continue;
            if (snap.devices[j].ssid != snap.devices[i].ssid) continue;
            int awi = -1;
            for (int k = 0; k < (int)ap.ifaces.size(); ++k)
                if (ap.ifaces[k].name.rfind("Wireless", 0) == 0) { awi = k; break; }
            if (awi < 0) continue;
            int ga = d.iface_global(wi);
            int gb = ap.iface_global(awi);
            if (d.ifaces[wi].peer >= 0) continue;
            if(ap.ifaces[awi].peer>=0) {
                // A radio is shared by multiple associated stations. Each
                // station gets a link endpoint on the same AP bridge.
                SimInterface station=ap.ifaces[awi];
                station.index=int(ap.ifaces.size());station.peer=-1;
                station.name="Wireless0/client"+std::to_string(i);
                ap.ifaces.push_back(std::move(station));awi=int(ap.ifaces.size())-1;
                gb=ap.iface_global(awi);
            }
            SimLink sl;
            sl.a = ga;
            sl.b = gb;
            sl.delay_us = kWirelessDelayUs;
            sl.type = "wireless";
            d.ifaces[wi].peer = gb;
            ap.ifaces[awi].peer = ga;
            d.ifaces[wi].link_delay_us = kWirelessDelayUs;
            ap.ifaces[awi].link_delay_us = kWirelessDelayUs;
            links.push_back(sl);
            break;
        }
    }

    // 4b) subinterfaces inherit the physical port's L2 state (cables attach
    // to the physical port, not to the subinterface)
    for (auto& d : devices)
        for (auto& si : d.ifaces) {
            if (si.parent < 0) continue;
            const auto& base = d.ifaces[si.parent];
            si.peer = base.peer;
            si.up = si.up && base.up && base.peer >= 0;
            si.link_delay_us = base.link_delay_us;
        }

    // A cabled interface loses carrier when its peer is powered off or
    // administratively disabled. Compute from the pre-carrier states so the
    // result does not depend on device iteration order.
    std::vector<std::vector<bool>> operational;
    for(const auto& d:devices) {
        std::vector<bool> state;
        for(const auto& si:d.ifaces)state.push_back(si.up && (si.peer<0 || devices[si.peer/1000].ifaces[si.peer%1000].up));
        operational.push_back(std::move(state));
    }
    for(auto& d:devices)for(auto& si:d.ifaces) {
        si.up=operational[d.index][si.index];
        if(si.parent>=0)si.up=si.up && operational[d.index][si.parent];
    }

    // 5) VLAN-aware broadcast domains and loop-free bridge forwarding.
    auto domain=build_l2_domains(devices,links);

    // Router neighbors must share a VLAN and compatible IP subnets.
    // edge: router -> (out_iface, next_hop)
    std::vector<std::vector<std::pair<int, std::pair<int, Ipv4Addr>>>> adj(devices.size());
    for (auto& [r, v] : domain) {
        std::vector<std::pair<int, int>> routers; // (dev, local iface) with IP
        for (int g : v) {
            auto& d = devices[g / 1000];
            if (d.role != Role::Router) continue;
            if (d.ifaces[g % 1000].ip.is_zero() || !d.ifaces[g % 1000].up ||
                d.ifaces[g % 1000].peer < 0) continue;
            routers.push_back({d.index, g % 1000});
        }
        for (size_t x = 0; x < routers.size(); ++x)
            for (size_t y = 0; y < routers.size(); ++y)
                if (routers[x].first != routers[y].first &&
                    Ipv4Prefix{devices[routers[x].first].ifaces[routers[x].second].ip,devices[routers[x].first].ifaces[routers[x].second].prefix}.contains(devices[routers[y].first].ifaces[routers[y].second].ip) &&
                    Ipv4Prefix{devices[routers[y].first].ifaces[routers[y].second].ip,devices[routers[y].first].ifaces[routers[y].second].prefix}.contains(devices[routers[x].first].ifaces[routers[x].second].ip))
                    adj[routers[x].first].push_back(
                        {routers[y].first,
                         {devices[routers[x].first].iface_global(routers[x].second),
                          devices[routers[y].first].ifaces[routers[y].second].ip}});
    }
    for (auto& v : adj) std::sort(v.begin(), v.end(), [](auto& a, auto& b) {
        return a.first < b.first;
    });

    // 6) routes
    for (auto& d : devices) {
        std::map<uint64_t, bool> seen;
        for (auto& si : d.ifaces)
            if (!si.ip.is_zero() && si.up && si.peer >= 0) {
                Ipv4Prefix p{si.ip, si.prefix};
                if (!prefix_seen(seen, p))
                    d.routes.push_back({p, d.iface_global(si.index), Ipv4Addr{0}, false});
            }
        if (d.role == Role::Host) {
            for (auto& si : d.ifaces) {
                if (!si.ip.is_zero() && !si.gateway.is_zero()) {
                    Ipv4Prefix def{Ipv4Addr{0}, 0};
                    d.routes.push_back({def, d.iface_global(si.index), si.gateway, true});
                }
            }
        }
        if (d.home_router && !d.ifaces.empty() && !d.ifaces[0].gateway.is_zero())
            d.routes.push_back({{Ipv4Addr{}, 0}, d.iface_global(0), d.ifaces[0].gateway, true});
    }
    // Resolve configured static routes recursively against connected/static
    // routes. Unreachable next hops and shutdown ports do not enter the RIB.
    for(auto& d:devices) {
        std::vector<bool> installed(cfgs[d.index].routes.size(),false);
        for(size_t pass=0;pass<installed.size();++pass) {
            bool progress=false;
            for(size_t k=0;k<installed.size();++k) {
                if(installed[k])continue;
                const auto& config=cfgs[d.index].routes[k];
                int out=-1;Ipv4Addr next=config.next_hop;
                if(!config.iface.empty()) {
                    for(const auto& si:d.ifaces)if(norm_ifname(si.name)==norm_ifname(config.iface) && si.up && si.peer>=0)out=d.iface_global(si.index);
                    if(out<0)continue;
                } else if(!next.is_zero()) {
                    const Route* best=nullptr;
                    for(const auto& r:d.routes)if(r.prefix.contains(next) && (!best || r.prefix.bits>best->prefix.bits || (r.prefix.bits==best->prefix.bits && r.distance<best->distance)))best=&r;
                    if(!best)continue;
                    out=best->out_iface;
                    if(!best->next_hop.is_zero())next=best->next_hop;
                }
                if(out<0)continue;
                bool self=false;for(const auto& si:d.ifaces)if(si.ip==config.next_hop && !si.ip.is_zero())self=true;
                if(self)continue;
                d.routes.push_back({config.prefix,out,next,config.prefix.bits==0,config.distance});
                installed[k]=true;progress=true;
            }
            if(!progress)break;
        }
    }
    // Simplified RIP convergence only between routers configured for RIP.
    // This remains a deterministic approximation, without protocol timers.
    for (auto& d : devices) {
        if (d.role != Role::Router || !cfgs[d.index].rip) continue;
        std::map<uint64_t, bool> seen;
        for (auto& si : d.ifaces)
            if (!si.ip.is_zero() && si.up)
                prefix_seen(seen, Ipv4Prefix{si.ip, si.prefix});
        // BFS
        int me = d.index;
        std::map<int, std::pair<int, Ipv4Addr>> first_hop; // node -> (out, nh)
        std::vector<int> order;
        {
            std::vector<int> queue{me};
            std::map<int, bool> visited{{me, true}};
            size_t qh = 0;
            while (qh < queue.size()) {
                int u = queue[qh++];
                for (auto& [v, e] : adj[u])
                    if (!visited[v] && cfgs[v].rip) {
                        visited[v] = true;
                        first_hop[v] = (u == me) ? std::pair<int, Ipv4Addr>{e.first, e.second}
                                                  : first_hop[u];
                        queue.push_back(v);
                    }
                order.push_back(u);
            }
        }
        for (int u : order) {
            if (u == me) continue;
            auto& nd = devices[u];
            for (auto& si : nd.ifaces) {
                if (si.ip.is_zero() || !si.up) continue;
                Ipv4Prefix p{si.ip, si.prefix};
                if (prefix_seen(seen, p)) continue;
                d.routes.push_back({p, first_hop[u].first, first_hop[u].second, false,120});
            }
        }
    }
}

// ============================================================ simulator =====

Simulator::Simulator() = default;
Simulator::Simulator(const Snapshot& snap) { build_from(snap); }

void Simulator::build_from(const Snapshot& snap) {
    net_.build_from(snap);
    pristine_ = net_;
    dns_names_.clear();
    for (auto& d : net_.devices) {
        int fi = first_ip_iface(d);
        if (fi < 0) continue;
        dns_names_[norm_name(d.name)] = d.ifaces[fi].ip;
    }
    reset();
}

void Simulator::reset() {
    ++generation_;
    net_ = pristine_;
    log_.clear();
    queue_ = std::priority_queue<Event, std::vector<Event>, QueueCmp>{};
    pending_.clear();
    now_ = 0;
    seq_ = 0;
    packets_sent_ = 0;
    rng_ = 0x2545F4914F6CDD1DULL;
}

uint64_t Simulator::rng_next() {
    rng_ += 0x9E3779B97F4A7C15ULL;
    uint64_t z = rng_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

void Simulator::schedule(int64_t at, int kind, int iface, Packet pkt) {
    queue_.push(Event{at, seq_++, kind, iface, std::move(pkt)});
}

Simulator::Event Simulator::pop() {
    Event e = queue_.top();
    queue_.pop();
    return e;
}

void Simulator::run_for(int64_t micros) {
    if (micros < 0) return;
    int64_t target = now_ + micros;
    while (!queue_.empty() && queue_.top().time <= target) {
        Event e = pop();
        now_ = e.time;
        if (e.kind == EV_ARRIVE) arrive(e.iface, std::move(e.pkt));
        else if (e.kind == EV_ARPRETRY) arp_retry(e.iface, std::move(e.pkt));
        else dhcp_timeout(e.iface, e.pkt);
    }
    now_ = target;
}

void Simulator::step() {
    if (queue_.empty()) return;
    Event e = pop();
    now_ = e.time;
    if (e.kind == EV_ARRIVE) arrive(e.iface, std::move(e.pkt));
    else if (e.kind == EV_ARPRETRY) arp_retry(e.iface, std::move(e.pkt));
    else dhcp_timeout(e.iface, e.pkt);
}

void Simulator::dhcp_timeout(int iface_global, const Packet& p) {
    auto& d = net_.devices[iface_global / 1000];
    if (!d.dhcp_waiting || d.dhcp_xid != p.dhcp_xid) return;
    d.dhcp_waiting = false;
    d.dhcp_offer = {};
    log_event("drop: DHCP timed out (no ACK)", d.name, "n/a", p);
}

// ------------------------------------------------------------- event core --

void Simulator::arrive(int iface_global, Packet p) {
    int dev = iface_global / 1000;
    auto* d = net_.find(dev);
    if (!d || iface_global % 1000 >= (int)d->ifaces.size()) return;
    // A tagged frame terminates on its configured router subinterface.
    if(!bridge_port(*d,d->ifaces[iface_global%1000]) && d->ifaces[iface_global%1000].parent<0) {
        int physical=iface_global%1000, sub=-1;
        for(const auto& si:d->ifaces)
            if(si.parent==physical && si.dot1q_vlan &&
               (p.vlan_tag==si.dot1q_vlan || (p.vlan_tag==0 && si.dot1q_native))) {sub=si.index;break;}
        if(sub>=0)iface_global=d->iface_global(sub);
        else if(p.vlan_tag)return; // no VLAN termination on this endpoint
    }
    const auto& ifc = d->ifaces[iface_global % 1000];
    if (!ifc.up) {
        log_event("drop: rx on down interface", d->name + " " + ifc.name + "  " + ifc.mac.str(),
                  p.l2_dst.str(), p);
        return;
    }
    if (ifc.bridge_group >= 0) {
        // A home router switches LAN traffic and also terminates broadcasts
        // (DHCP/ARP) and frames addressed to its LAN interface.
        switch_receive(iface_global, p);
        if (p.l2_dst == MacAddr::broadcast() || p.l2_dst == ifc.mac)
            end_receive(iface_global, std::move(p));
    } else if (d->role == Role::Switch || d->role == Role::AccessPoint)
        switch_receive(iface_global, std::move(p));
    else
        end_receive(iface_global, std::move(p));
}

void Simulator::arp_retry(int iface_global, Packet a) {
    int dev = iface_global / 1000;
    auto* d = net_.find(dev);
    if (!d) return;
    Ipv4Addr wait_ip = a.arp_target_ip;
    if (!owns_ip(*d, wait_ip)) {
        // nothing pending for this (device, ip): resolved or already dropped
        bool any = false;
        for (auto& q : pending_)
            if (q.device == dev && q.wait_ip == wait_ip) any = true;
        if (!any) return;
    }
    if (!arp_lookup(*d, wait_ip).is_zero()) return; // resolved in the meantime
    if (a.ttl > 1) {
        a.ttl--;
        transmit(iface_global, a);
        schedule(now_ + kArpRetryUs, EV_ARPRETRY, iface_global, a);
    } else {
        // give up
        std::vector<Pending> keep;
        Packet victim;
        bool have = false;
        for (auto& q : pending_) {
            if (q.device == dev && q.wait_ip == wait_ip) {
                if (!have) { victim = q.pkt; have = true; }
            } else keep.push_back(q);
        }
        pending_.swap(keep);
        if (have) {
            auto& ifc = d->ifaces[iface_global % 1000];
            log_event("drop: ARP failed (no reply to " + wait_ip.str() + " after " +
                          std::to_string(kArpRetries) + " requests)",
                      d->name + " " + ifc.name + "  " + ifc.mac.str(), "n/a", victim);
        }
    }
}

// ------------------------------------------------------------------- L2 ----

void Simulator::switch_receive(int iface_global, Packet p) {
    auto& d = net_.devices[iface_global / 1000];
    const auto& in=d.ifaces[iface_global%1000];
    int vlan=ingress_vlan(in,p.vlan_tag);
    if(vlan<0)return; // filtered access/trunk VLAN or standby spanning-tree port
    mac_learn(d, iface_global, p.l2_src, now_, uint16_t(vlan));
    bool bcast = p.l2_dst == MacAddr::broadcast();
    int group=in.bridge_group;
    if (group >= 0 && p.l2_dst == in.mac) return;
    auto eligible=[&](int g) {
        const auto& out=d.ifaces[g%1000];
        return g!=iface_global && !out.management && out.up && out.peer>=0 && vlan_allowed(out,vlan) &&
               (group<0 || out.bridge_group==group);
    };
    std::vector<int> outs;
    bool known = false;
    if (!bcast)
        for (auto& e : d.mac_table)
            if (e.mac == p.l2_dst && e.vlan==vlan) {
                known = true;
                if(eligible(e.iface))outs.push_back(e.iface);
                break;
            }
    if (!known)
        for (int i=0;i<int(d.ifaces.size());++i)
            if(eligible(d.iface_global(i)))outs.push_back(d.iface_global(i));
    for (int g : outs) {
        Packet copy=p;copy.vlan_tag=egress_tag(d.ifaces[g%1000],vlan);
        transmit_frame(g,std::move(copy));
    }
}

void Simulator::end_receive(int iface_global, Packet p) {
    auto& d = net_.devices[iface_global / 1000];
    auto& ifc = d.ifaces[iface_global % 1000];
    auto drop = [&](const std::string& why) {
        log_event("drop: " + why, d.name + " " + ifc.name + "  " + ifc.mac.str(),
                  p.l2_dst.str(), p);
    };
    if (p.l2_dst != MacAddr::broadcast() && p.l2_dst != ifc.mac) {
        return; // a flooded unicast for another NIC is expected, not a failure

    }
    if (p.ethertype == 0x0806) {
        // ARP
        if (p.l7_type == "request") {
            if (ifc.ip == p.arp_target_ip || (ifc.bridge_group>=0 && owns_ip(d,p.arp_target_ip))) {
                arp_upsert(d, p.arp_sender_ip, p.l2_src, now_); // learn from the request
                Packet r = p;
                r.l2_src = ifc.mac;
                r.l2_dst = p.l2_src;
                r.l7_type = "reply";
                Ipv4Addr mine = p.arp_target_ip, theirs = p.arp_sender_ip;
                r.arp_sender_ip = mine;
                r.arp_target_ip = theirs;
                r.path.clear();
                r.t_create = now_;
                transmit(iface_global, r);
            }
        } else if (p.l7_type == "reply") {
            if (owns_ip(d, p.arp_target_ip) || p.l2_dst == ifc.mac) {
                arp_upsert(d, p.arp_sender_ip, p.l2_src, now_);
                arp_reply_sent(d.index, p.arp_sender_ip);
            }
        }
        return;
    }
    if (p.ethertype != 0x0800) {
        drop("unsupported ethertype");
        return;
    }
    if (d.role == Role::Router) {
        route(d.index, iface_global, std::move(p));
        return;
    }
    if (d.role == Role::Host) {
        if (owns_ip(d, p.l3_dst) || p.l3_dst.v == 0xFFFFFFFFu) {
            deliver_local(d.index, iface_global, std::move(p));
            return;
        }
        if(p.l2_dst!=MacAddr::broadcast())drop("IP not for this host");
        return;
    }
    drop("unhandled L3 endpoint");
}

void Simulator::transmit(int out_global, Packet p) {
    auto& d = net_.devices[out_global / 1000];
    const auto& out = d.ifaces[out_global % 1000];
    if (out.bridge_group < 0) {
        transmit_frame(out_global, std::move(p));
        return;
    }
    // The LAN route represents the whole built-in switch. Select a learned
    // port or flood only within the LAN; never send a LAN broadcast to WAN.
    for (const auto& e : d.mac_table)
        if (e.mac == p.l2_dst && d.ifaces[e.iface % 1000].bridge_group == out.bridge_group) {
            transmit_frame(e.iface, std::move(p));
            return;
        }
    for (const auto& si : d.ifaces)
        if (si.bridge_group == out.bridge_group && si.up && si.peer >= 0)
            transmit_frame(d.iface_global(si.index), p);
}

void Simulator::transmit_frame(int out_global, Packet p) {
    auto& d = net_.devices[out_global / 1000];
    auto& ifc = d.ifaces[out_global % 1000];
    if (!ifc.up || ifc.peer < 0) {
        log_event("drop: no cable/up on " + ifc.name, d.name + " " + ifc.name + "  " + ifc.mac.str(),
                  p.l2_dst.str(), p);
        return;
    }
    if(!bridge_port(d,ifc))p.vlan_tag=ifc.dot1q_native?0:ifc.dot1q_vlan;
    p.seq = seq_++;
    p.path.push_back(d.name);
    ++packets_sent_;
    std::string type;
    if (p.ethertype == 0x0806) type = p.l7_type == "request" ? "ARP request" : "ARP reply";
    else if (p.proto == 1)
        type = std::string("ICMP echo ") + (p.l7_type == "echo request" ? "request" : "reply");
    else if (p.proto == 17)
        type = (p.l4_dst == 67 || p.l4_dst == 68)
                   ? ("DHCP " + p.l7_type)
                   : (p.l4_src == 53 ? std::string("DNS answer")
                        : p.l4_dst == 53 ? std::string("DNS query")
                                         : ("UDP " + std::to_string(p.l4_src) + "->" +
                                            std::to_string(p.l4_dst)));
    else if (p.proto == 6) type = "TCP " + p.l7_type;
    else type = "IP proto=" + std::to_string(p.proto);
    std::string dst = p.l2_dst == MacAddr::broadcast()
                          ? std::string("broadcast")
                          : (net_.devices[ifc.peer / 1000].name + " " +
                             net_.devices[ifc.peer / 1000].ifaces[ifc.peer % 1000].name);
    log_event(type, d.name + " " + ifc.name + "  " + ifc.mac.str(), dst, p);
    log_.back().from_iface = out_global;
    log_.back().to_iface = ifc.peer;
    schedule(now_ + ifc.link_delay_us, EV_ARRIVE, ifc.peer, p);
}

void Simulator::resolve_or_arp(int device, Ipv4Addr next_hop_ip, int out_global, Packet& p,
                               bool& queued) {
    auto& d = net_.devices[device];
    auto& ifc = d.ifaces[out_global % 1000];
    MacAddr mac = arp_lookup(d, next_hop_ip);
    if (!mac.is_zero()) {
        p.l2_src = ifc.mac;
        p.l2_dst = mac;
        p.ethertype = 0x0800;
        transmit(out_global, p);
        queued = false;
        return;
    }
    // Queue a burst behind the existing neighbor lookup, rather than sending
    // one broadcast and one retry timer for every waiting IP packet.
    bool resolving=std::any_of(pending_.begin(),pending_.end(),[&](const Pending& q){
        return q.device==device && q.wait_ip==next_hop_ip && q.out_iface==out_global;
    });
    pending_.push_back({device,next_hop_ip,out_global,p});
    queued=true;
    if(resolving)return;
    Packet a;
    a.ethertype = 0x0806;
    a.l7 = L7Kind::ARP;
    a.l7_type = "request";
    a.l2_src = ifc.mac;
    a.l2_dst = MacAddr::broadcast();
    a.arp_sender_ip = ifc.ip; // ARP identifies this link's sender, not the forwarded host
    a.arp_target_ip = next_hop_ip;
    a.ttl = kArpRetries; // retry budget carried on the retry event
    a.t_create = now_;
    transmit(out_global, a);
    schedule(now_ + kArpRetryUs, EV_ARPRETRY, out_global, a);
    queued = true;
}

void Simulator::arp_reply_sent(int device, Ipv4Addr for_ip) {
    std::vector<Pending> keep;
    for (auto& q : pending_) {
        if (q.device == device && q.wait_ip == for_ip) {
            bool queued = false;
            Packet pk = q.pkt;
            resolve_or_arp(q.device, q.wait_ip, q.out_iface, pk, queued);
        } else {
            keep.push_back(q);
        }
    }
    pending_.swap(keep);
}

// ------------------------------------------------------------------- L3 ----

bool Simulator::owns_ip(const SimDevice& d, Ipv4Addr ip) const {
    if (ip.is_zero()) return false;
    for (auto& si : d.ifaces)
        if (si.ip == ip && si.up && si.peer>=0) return true;
    return false;
}

int Simulator::iface_with_ip(const SimDevice& d, Ipv4Addr ip) const {
    for (auto& si : d.ifaces)
        if (si.ip == ip) return si.index;
    return -1;
}

Route Simulator::longest_prefix(const SimDevice& d, Ipv4Addr dst) const {
    Route best{};
    best.out_iface = -1;
    for (auto& r : d.routes) {
        if (!r.prefix.contains(dst)) continue;
        if (best.out_iface < 0 || r.prefix.bits > best.prefix.bits ||
            (r.prefix.bits==best.prefix.bits && r.distance<best.distance)) best = r;
    }
    return best;
}

static bool nat_in_match(const SimDevice& d, const Packet& p) {
    for (auto& e : d.nat_entries) {
        if (e.out_ip != p.l3_dst || e.protocol != p.proto) continue;
        if (p.l4_dst == e.out_port || (p.proto==1 && p.l4_src == e.out_port)) return true;
    }
    return false;
}

void Simulator::route(int device, int in_global, Packet p) {
    auto& d = net_.devices[device];
    auto& in = d.ifaces[in_global % 1000];
    auto drop = [&](const std::string& why) {
        log_event("drop: " + why, d.name + " " + in.name + "  " + in.mac.str(),
                  p.l3_dst.str(), p);
    };
    // NAT return traffic: translate first (the pre-translation destination is
    // often this router's own outside address, which would otherwise route
    // "back out the same interface"), then route the inside address.
    if (in.nat_outside && nat_in_match(d, p)) nat_in(d, p);

    // Local delivery. L3 broadcast (255.255.255.255) is always local (this is
    // how a router's DHCP server hears DISCOVER/REQUEST).
    bool local = owns_ip(d, p.l3_dst);
    if (local || p.l3_dst.v == 0xFFFFFFFFu) {
        deliver_local(device, in_global, std::move(p));
        return;
    }
    Route r = longest_prefix(d, p.l3_dst);
    if (r.out_iface < 0) {
        drop("no route to " + p.l3_dst.str());
        return;
    }
    if (p.ttl <= 1) {
        drop("TTL expired");
        return;
    }
    --p.ttl;
    auto& out = d.ifaces[r.out_iface % 1000];
    if (in.nat_inside && out.nat_outside) nat_out(d, p);
    bool queued = false;
    resolve_or_arp(device, r.next_hop.is_zero() ? p.l3_dst : r.next_hop, r.out_iface, p, queued);
}

void Simulator::nat_out(SimDevice& d, Packet& p) {
    if (d.nat_pool.is_zero()) return; // no pool configured: passthrough
    // Keep an endpoint's translation stable across the TCP handshake/data and
    // subsequent UDP packets. Protocol separates equal TCP/UDP source ports.
    for(auto& entry:d.nat_entries)if(entry.in_ip==p.l3_src && entry.in_port==p.l4_src && entry.protocol==p.proto) {
        p.l3_src=entry.out_ip;p.l4_src=entry.out_port;++entry.packets;return;
    }
    uint16_t out_port = p.l4_src;
    // The educational ICMP model carries its echo identifier in l4_src; give
    // simultaneous inside clients distinct identifiers just as PAT does ports.
    if (p.proto == 17 || p.proto == 6 || p.proto == 1) out_port = d.nat_next_port++;
    d.nat_entries.push_back(NatEntry{p.l3_src, p.l4_src, d.nat_pool, out_port, now_, 1, p.proto});
    p.l3_src = d.nat_pool;
    p.l4_src = out_port;
}

void Simulator::nat_in(SimDevice& d, Packet& p) {
    for (auto& e : d.nat_entries) {
        if (e.out_ip != p.l3_dst || e.protocol != p.proto) continue;
        if (p.l4_dst == e.out_port) p.l4_dst = e.in_port;
        else if (p.proto==1 && p.l4_src == e.out_port) p.l4_src = e.in_port;
        else continue;
        p.l3_dst = e.in_ip;
        e.packets++;
        return;
    }
}

int Simulator::send_ip_locally(int device, Packet p) {
    auto& d = net_.devices[device];
    if (p.t_create == 0) p.t_create = now_;
    if(owns_ip(d,p.l3_dst)) {
        int port=iface_with_ip(d,p.l3_dst);
        if(p.l3_src.is_zero())p.l3_src=p.l3_dst;
        deliver_local(device,d.iface_global(port),std::move(p));return 1;
    }
    Route r = longest_prefix(d, p.l3_dst);
    if (r.out_iface < 0) {
        auto fi = first_ip_iface(d);
        std::string who = d.name + (fi >= 0 ? " " + d.ifaces[fi].name : "");
        log_event("drop: no route to " + p.l3_dst.str(), who, "n/a", p);
        return 0;
    }
    auto& out = d.ifaces[r.out_iface % 1000];
    if (!out.up) {
        log_event("drop: outgoing interface down", d.name + " " + out.name, "n/a", p);
        return 0;
    }
    if (p.l3_src.is_zero()) p.l3_src = out.ip; // locally originated requests select the egress address
    bool queued = false;
    resolve_or_arp(device, r.next_hop.is_zero() ? p.l3_dst : r.next_hop, r.out_iface, p, queued);
    return 1;
}

// ------------------------------------------------------------- L4 / L7 ----

void Simulator::deliver_local(int device, int in_global, Packet p) {
    auto& d = net_.devices[device];
    if (p.proto == 1) {
        do_icmp_reply(device, in_global, std::move(p));
        return;
    }
    if (p.proto == 17 || p.proto == 6) {
        l4_l7_deliver(device, in_global, std::move(p));
        return;
    }
    auto& ifc = d.ifaces[in_global % 1000];
    log_event("drop: unsupported protocol " + std::to_string(p.proto),
              d.name + " " + ifc.name, p.l3_dst.str(), p);
}

void Simulator::l4_l7_deliver(int device, int in_global, Packet p) {
    auto& d = net_.devices[device];
    auto& ifc = d.ifaces[in_global % 1000];
    auto delivered = [&](const std::string& what) {
        log_event("delivered: " + what, d.name + " " + ifc.name, p.l3_dst.str(), p);
    };
    if (p.proto == 17) {
        if (p.l4_dst == 68) {
            dhcp_client_response(device, in_global, std::move(p));
            return;
        }
        if (p.l4_dst == 53 && d.dns_server) {
            do_dns(device, in_global, std::move(p));
            return;
        }
        if (p.l4_dst == 67) {
            if(d.dhcp_server)do_dhcp(device, in_global, std::move(p));
            return; // other stations merely hear this broadcast
        }
        delivered("UDP port " + std::to_string(p.l4_dst) +
                  (p.l7_type.empty() ? std::string() : " (" + p.l7_type + ")"));
        return;
    }
    // TCP
    tcp_deliver(device, in_global, std::move(p));
}

// ---- TCP (minimal: SYN / SYN-ACK / ACK / DATA) ----
void Simulator::tcp_deliver(int device, int in_global, Packet p) {
    (void)in_global;
    auto& d = net_.devices[device];
    auto reply = [&](const std::string& type, const std::string& payload) {
        Packet r = p;
        std::swap(r.l3_src, r.l3_dst);
        std::swap(r.l4_src, r.l4_dst);
        r.ttl = 64;
        r.l7_type = type;
        r.payload = payload;
        r.t_create = now_;
        r.path.clear();
        send_ip_locally(device, r);
    };
    if (p.l7_type == "SYN") {
        d.tcp.push_back({p.l3_src, p.l4_src, p.l4_dst, 1, false, {}});
        reply("SYN-ACK", "");
        return;
    }
    if (p.l7_type == "SYN-ACK") {
        for (size_t i = 0; i < d.tcp.size(); ++i) {
            auto& c = d.tcp[i];
            if (c.client && c.peer == p.l3_src && c.peer_port == p.l4_src &&
                c.my_port == p.l4_dst && c.stage == 1) {
                c.stage = 2;
                reply("ACK", "");
                if (!c.app_data.empty()) {
                    std::string data = c.app_data;
                    c.app_data.clear();
                    reply("DATA", data);
                }
                return;
            }
        }
        return;
    }
    if (p.l7_type == "ACK") {
        for (size_t i = 0; i < d.tcp.size(); ++i) {
            auto& c = d.tcp[i];
            if (c.peer == p.l3_src && c.peer_port == p.l4_src && c.my_port == p.l4_dst) {
                if (c.client) return; // client waits for data; session ends on DATA
                c.stage = 3;          // server: handshake complete
                return;
            }
        }
        return;
    }
    if (p.l7_type == "DATA") {
        for (size_t i = 0; i < d.tcp.size(); ++i) {
            auto& c = d.tcp[i];
            if (c.peer == p.l3_src && c.peer_port == p.l4_src && c.my_port == p.l4_dst) {
                if (!c.client && c.stage >= 3) {
                    reply("ACK", "");
                    std::string body = d.http_server
                                          ? "HTTP/1.1 200 OK\n\n<html><body>" + d.name +
                                            "</body></html>"
                                          : "OK";
                    reply("DATA", body);
                } else {
                    log_event("delivered: TCP data (" + p.payload + ")", d.name, p.l3_src.str(), p);
                    reply("ACK", "");
                }
                d.tcp.erase(d.tcp.begin() + (int)i);
                return;
            }
        }
    }
}

void Simulator::do_dns(int device, int in_global, Packet p) {
    auto& d = net_.devices[device];
    auto& ifc = d.ifaces[in_global % 1000];
    std::string q = norm_name(p.payload);
    Ipv4Addr answer{0};
    auto it = dns_names_.find(q);
    if (it != dns_names_.end())
        answer = it->second;
    else {
        for (auto& nd : net_.devices)
            if (nd.role == Role::Host) {
                int fi = first_ip_iface(nd);
                if (fi >= 0) { answer = nd.ifaces[fi].ip; break; }
            }
    }
    Packet r;
    r.ethertype = 0x0800;
    r.l3_src = ifc.ip;
    r.l3_dst = p.l3_src;
    r.ttl = 64;
    r.proto = 17;
    r.l7 = L7Kind::DNS;
    r.l4_src = 53;
    r.l4_dst = p.l4_src;
    r.path.clear();
    r.l7_type = answer.is_zero() ? "NXDOMAIN" : "answer";
    r.payload = (answer.is_zero() ? "no such name " : "A ") + p.payload +
                (answer.is_zero() ? "" : " " + answer.str());
    r.t_create = now_;
    send_ip_locally(device, r);
}

// ---- DHCP ----
static Ipv4Addr dhcp_allocate(SimDevice::DhcpPool& pl) {
    if (pl.base.is_zero() || pl.count == 0) return Ipv4Addr{0};
    for (uint32_t i = 0; i < pl.count; ++i) {
        uint32_t cand = (pl.start.is_zero() ? pl.base.v + 1 : pl.start.v) + i;
        bool bad = false;
        for (uint32_t u : pl.used)
            if (u == cand) { bad = true; break; }
        if (!bad)
            for (uint32_t u : pl.reserved)
                if (u == cand) { bad = true; break; }
        if (!bad)
            for (uint32_t u : pl.excluded)
                if (u == cand) { bad = true; break; }
        if (!bad) return Ipv4Addr{cand};
    }
    return Ipv4Addr{0};
}

void Simulator::do_dhcp(int device, int in_global, Packet p) {
    auto& d = net_.devices[device];
    auto& ifc = d.ifaces[in_global % 1000];
    auto drop = [&](const std::string& why) {
        log_event("drop: DHCP " + why, d.name + " " + ifc.name, p.l3_dst.str(), p);
    };
    SimDevice::DhcpPool* pool = nullptr;
    for (auto& pl : d.dhcp_pools)
        if (!ifc.ip.is_zero() && Ipv4Prefix{pl.base, pl.prefix}.contains(ifc.ip)) { pool = &pl; break; }
    if (!pool) {
        drop("no matching pool");
        return;
    }
    Ipv4Addr server_ip = ifc.ip;
    if (server_ip.is_zero()) {
        for (const auto& si : d.ifaces)
            if (si.up && Ipv4Prefix{pool->base, pool->prefix}.contains(si.ip)) {
                server_ip = si.ip;
                break;
            }
    }
    if (p.l7_type == "REQUEST" &&
        p.payload.find(" server=" + server_ip.str()) == std::string::npos) return;
    auto offer = [&](const std::string& type, Ipv4Addr ip, uint32_t mark) {
        if (type == "OFFER") pool->reserved.push_back(mark);
        else {
            for (size_t i = 0; i < pool->reserved.size(); ++i)
                if (pool->reserved[i] == mark) pool->reserved.erase(pool->reserved.begin() + i);
            pool->used.push_back(mark);
        }
        Packet r;
        r.ethertype = 0x0800;
        r.l2_src = ifc.mac;
        r.l2_dst = MacAddr::broadcast();
        r.l3_src = server_ip;
        r.l3_dst = Ipv4Addr{0xFFFFFFFFu};
        r.ttl = 64;
        r.proto = 17;
        r.l7 = L7Kind::DHCP;
        r.l4_src = 67;
        r.l4_dst = 68;
        r.l7_type = type;
        r.dhcp_xid = p.dhcp_xid;
        // "to=" carries the client MAC: OFFER/ACK are broadcast, and every
        // waiting host on the segment hears them.
        r.payload = "ip=" + ip.str() + "/" + std::to_string(pool->prefix) +
                    " gw=" + pool->gw.str() + " dns=" + pool->dns.str() +
                    " to=" + p.l2_src.str();
        r.t_create = now_;
        r.path.clear();
        transmit(in_global, r);
    };
    if (p.l7_type == "DISCOVER") {
        Ipv4Addr ip = dhcp_allocate(*pool);
        if (ip.is_zero()) {
            drop("pool exhausted");
            return;
        }
        offer("OFFER", ip, ip.v);
    } else if (p.l7_type == "REQUEST") {
        // payload: "ip=<addr>"
        Ipv4Addr offered{0};
        auto pos = p.payload.find("ip=");
        if (pos != std::string::npos) {
            std::string rest = p.payload.substr(pos + 3);
            size_t end = rest.find_first_of(" /");
            offered = Ipv4Addr::from_dotted(end == std::string::npos ? rest : rest.substr(0, end));
        }
        bool reserved = false;
        for (uint32_t u : pool->reserved)
            if (u == offered.v) reserved = true;
        if (offered.is_zero() || !reserved) {
            drop("no matching OFFER");
            return;
        }
        offer("ACK", offered, offered.v);
    } else {
        drop("unexpected message " + p.l7_type);
    }
}

void Simulator::dhcp_client_response(int device, int in_global, Packet p) {
    auto& d = net_.devices[device];
    auto& ifc = d.ifaces[in_global % 1000];
    // Broadcast OFFER/ACK frames are expected at every client on the VLAN.
    // Only the matching transaction is an outcome for this client.
    if (!d.dhcp_waiting || d.dhcp_iface != in_global || d.dhcp_xid != p.dhcp_xid) return;
    if (p.payload.find(" to=" + ifc.mac.str()) == std::string::npos) return;
    auto parse_ip = [](const std::string& pl) {
        auto pos = pl.find("ip=");
        if (pos == std::string::npos) return Ipv4Addr{0};
        std::string rest = pl.substr(pos + 3);
        size_t end = rest.find_first_of(" /");
        return Ipv4Addr::from_dotted(end == std::string::npos ? rest : rest.substr(0, end));
    };
    if (p.l7_type == "OFFER") {
        if (!d.dhcp_offer.is_zero()) return; // select the first server's offer
        d.dhcp_offer = parse_ip(p.payload);
        if (d.dhcp_offer.is_zero()) return;
        d.dhcp_selected_server = p.l3_src;
        Packet r;
        r.ethertype = 0x0800;
        r.l2_src = ifc.mac;
        r.l2_dst = MacAddr::broadcast();
        r.l3_src = Ipv4Addr{0};
        r.l3_dst = Ipv4Addr{0xFFFFFFFFu};
        r.ttl = 64;
        r.proto = 17;
        r.l7 = L7Kind::DHCP;
        r.l4_src = 68;
        r.l4_dst = 67;
        r.l7_type = "REQUEST";
        r.dhcp_xid = d.dhcp_xid;
        r.payload = "ip=" + d.dhcp_offer.str() + " server=" + d.dhcp_selected_server.str();
        r.t_create = now_;
        transmit(in_global, r);
    } else if (p.l7_type == "ACK") {
        Ipv4Addr ip = parse_ip(p.payload);
        if (ip.is_zero() || ip != d.dhcp_offer || p.l3_src != d.dhcp_selected_server) return;
        uint8_t prefix = 24;
        auto pos = p.payload.find("/");
        if (pos != std::string::npos) {
            std::string rest = p.payload.substr(pos + 1);
            size_t end = rest.find(' ');
            prefix = (uint8_t)std::min(32, std::stoi(end == std::string::npos ? rest : rest.substr(0, end)));
        }
        Ipv4Addr gw{0};
        auto gp = p.payload.find("gw=");
        if (gp != std::string::npos) {
            std::string rest = p.payload.substr(gp + 3);
            size_t end = rest.find(' ');
            gw = Ipv4Addr::from_dotted(end == std::string::npos ? rest : rest.substr(0, end));
        }
        d.dhcp_waiting = false;
        ifc.ip = ip;
        ifc.prefix = prefix;
        ifc.gateway = gw;
        auto dp = p.payload.find("dns=");
        if (dp != std::string::npos) {
            std::string rest = p.payload.substr(dp + 4);
            ifc.dns = Ipv4Addr::from_dotted(rest.substr(0, rest.find(' ')));
        }
        int g = in_global;
        d.routes.erase(std::remove_if(d.routes.begin(), d.routes.end(),
                       [g](const Route& r) { return r.out_iface == g; }), d.routes.end());
        d.routes.push_back({Ipv4Prefix{ip, prefix}, g, Ipv4Addr{0}, false});
        if (!gw.is_zero()) d.routes.push_back({Ipv4Prefix{Ipv4Addr{0}, 0}, g, gw, true});
        log_event("delivered: DHCP ACK — assigned " + ip.str() + "/" + std::to_string(prefix) +
                      " gw " + gw.str(),
                  d.name + " " + ifc.name, p.l3_src.str(), p);
    }
}

// ---- ICMP ----
void Simulator::do_icmp_reply(int device, int in_global, Packet p) {
    auto& d = net_.devices[device];
    auto& ifc = d.ifaces[in_global % 1000];
    if (p.l7_type == "echo request") {
        Packet r = p;
        r.l3_src = p.l3_dst;
        r.l3_dst = p.l3_src;
        r.ttl = 64;
        r.l7_type = "echo reply";
        r.t_create = p.t_create; // keep the request's creation time (RTT)
        r.path.clear();
        send_ip_locally(device, r);
    } else if (p.l7_type == "echo reply") {
        int64_t rtt = p.t_create ? now_ - p.t_create : 0;
        log_event("delivered: ICMP echo reply (RTT " + std::to_string(rtt) + " µs)",
                  d.name + " " + ifc.name, p.l3_src.str(), p);
    }
}

// ---- public send API ----

int Simulator::send(int src, int dst, L7Kind kind, const std::string& payload) {
    switch (kind) {
        case L7Kind::ICMP: return send_icmp(src, dst);
        case L7Kind::UDP: return send_udp(src, dst, 1024, 9999, payload);
        case L7Kind::DNS: return send_dns(src, dst, payload);
        case L7Kind::DHCP: return send_dhcp(src);
        case L7Kind::HTTP: return send_http(src, dst);
        case L7Kind::TCP: return 0; // use send_http (port 80) or send_udp
        case L7Kind::ARP: {
            auto* s = net_.find(src);
            auto* t = net_.find(dst);
            if (!s || !t) return 0;
            int fi = first_ip_iface(*s), ti = first_ip_iface(*t);
            if (fi < 0 || ti < 0) return 0;
            Packet probe;
            probe.l3_src = s->ifaces[fi].ip;
            probe.l3_dst = t->ifaces[ti].ip;
            probe.ttl = 64;
            probe.t_create = now_;
            bool queued = false;
            Route r = longest_prefix(*s, probe.l3_dst);
            if (r.out_iface < 0) return 0;
            resolve_or_arp(src, r.next_hop.is_zero() ? probe.l3_dst : r.next_hop, r.out_iface,
                           probe, queued);
            (void)queued;
            return 1;
        }
    }
    return 0;
}

int Simulator::send_icmp(int src, int dst) {
    auto* s = net_.find(src);
    auto* t = net_.find(dst);
    if (!s || !t || (s->role != Role::Host && s->role != Role::Router)) return 0;
    int fi = first_ip_iface(*s), ti = first_ip_iface(*t);
    if (fi < 0) {
        log_event("send: " + s->name + " has no IP (send a DHCP DISCOVER first)", s->name, "n/a",
                  Packet{});
        return 0;
    }
    if (ti < 0) {
        log_event("send: " + t->name + " has no IP", "n/a", t->name, Packet{});
        return 0;
    }
    Packet p;
    p.ethertype = 0x0800;
    p.l3_src = {};
    p.l3_dst = t->ifaces[ti].ip;
    p.ttl = 64;
    p.proto = 1;
    p.l7 = L7Kind::ICMP;
    p.l7_type = "echo request";
    p.l4_src = 1;
    p.l4_dst = 1;
    p.payload = "seq=1";
    p.t_create = now_;
    return send_ip_locally(src, p);
}

int Simulator::send_udp(int src, int dst, uint16_t sport, uint16_t dport,
                        const std::string& payload) {
    auto* s = net_.find(src);
    auto* t = net_.find(dst);
    if (!s || !t) return 0;
    int fi = first_ip_iface(*s), ti = first_ip_iface(*t);
    if (fi < 0 || ti < 0) return 0;
    Packet p;
    p.ethertype = 0x0800;
    p.l3_src = {};
    p.l3_dst = t->ifaces[ti].ip;
    p.ttl = 64;
    p.proto = 17;
    p.l7 = L7Kind::UDP;
    p.l7_type = "datagram";
    p.l4_src = sport;
    p.l4_dst = dport;
    p.payload = payload;
    p.t_create = now_;
    return send_ip_locally(src, p);
}

int Simulator::send_dns(int src, int dst_server, const std::string& qname) {
    return send_udp(src, dst_server, 1024, 53, qname);
}

int Simulator::send_to_ip(int src, Ipv4Addr dst_ip, L7Kind kind, const std::string& payload) {
    auto* s = net_.find(src);
    if (!s || dst_ip.is_zero()) return 0;
    int fi = first_ip_iface(*s);
    if (fi < 0) return 0;
    Packet p;
    p.ethertype = 0x0800;
    p.l3_src = {};
    p.l3_dst = dst_ip;
    p.ttl = 64;
    p.t_create = now_;
    if (kind == L7Kind::ICMP) {
        p.proto = 1;
        p.l7 = L7Kind::ICMP;
        p.l7_type = "echo request";
        p.l4_src = 1;
        p.l4_dst = 1;
        p.payload = "seq=1";
    } else if (kind == L7Kind::UDP) {
        p.proto = 17;
        p.l7 = L7Kind::UDP;
        p.l7_type = "datagram";
        p.l4_src = 1024;
        p.l4_dst = 9999;
        p.payload = payload;
    } else {
        return 0;
    }
    return send_ip_locally(src, p);
}

int Simulator::send_dhcp(int src) {
    auto* s = net_.find(src);
    if (!s || s->role != Role::Host) return 0;
    if (s->dhcp_waiting) return 0;
    int fi = -1;
    for (int i = 0; i < (int)s->ifaces.size(); ++i)
        if (s->ifaces[i].up && s->ifaces[i].peer >= 0 && s->ifaces[i].ip.is_zero()) {
            if (fi < 0) fi = i;
            if (s->ifaces[i].dhcp_enabled) { fi = i; break; }
        }
    if (fi < 0) return 0;
    if (s->ifaces[fi].ip.is_zero() == false) return 0; // already has an IP
    Packet p;
    p.ethertype = 0x0800;
    p.l2_src = s->ifaces[fi].mac;
    p.l2_dst = MacAddr::broadcast();
    p.l3_src = Ipv4Addr{0};
    p.l3_dst = Ipv4Addr{0xFFFFFFFFu};
    p.ttl = 64;
    p.proto = 17;
    p.l7 = L7Kind::DHCP;
    p.l7_type = "DISCOVER";
    p.l4_src = 68;
    p.l4_dst = 67;
    p.dhcp_xid = static_cast<uint32_t>(rng_next());
    p.payload = "xid=" + std::to_string(p.dhcp_xid);
    p.t_create = now_;
    s->dhcp_waiting = true;
    s->dhcp_offer = {};
    s->dhcp_selected_server = {};
    s->dhcp_iface = s->iface_global(fi);
    s->dhcp_xid = p.dhcp_xid;
    transmit(s->iface_global(fi), p);
    schedule(now_ + 1000000, EV_DHCP_TIMEOUT, s->iface_global(fi), p);
    return 1;
}

int Simulator::start_dhcp_clients() {
    int started = 0;
    for (const auto& d : net_.devices) {
        if (d.role != Role::Host) continue;
        for (const auto& si : d.ifaces)
            if (si.dhcp_enabled && si.ip.is_zero() && si.up && si.peer >= 0) {
                started += send_dhcp(d.index);
                break;
            }
    }
    return started;
}

int Simulator::send_http(int src, int dst_server) {
    auto* s = net_.find(src);
    auto* t = net_.find(dst_server);
    if (!s || !t) return 0;
    int fi = first_ip_iface(*s), ti = first_ip_iface(*t);
    if (fi < 0 || ti < 0) return 0;
    uint16_t sport = 1024 + (uint16_t)(src % 2000);
    Packet p;
    p.ethertype = 0x0800;
    p.l3_src = {};
    p.l3_dst = t->ifaces[ti].ip;
    p.ttl = 64;
    p.proto = 6;
    p.l7 = L7Kind::HTTP;
    p.l7_type = "SYN";
    p.l4_src = sport;
    p.l4_dst = 80;
    p.payload = "GET / HTTP/1.0";
    p.t_create = now_;
    s->tcp.push_back({t->ifaces[ti].ip, 80, sport, 1, true, p.payload});
    return send_ip_locally(src, p);
}

// ------------------------------------------------------------- inspection --

std::vector<MacTableEntry> Simulator::switch_mac_table(int device) const {
    const auto* d = net_.find(device);
    return d ? d->mac_table : std::vector<MacTableEntry>{};
}

std::vector<NatEntry> Simulator::nat_table(int device) const {
    const auto* d = net_.find(device);
    return d ? d->nat_entries : std::vector<NatEntry>{};
}

std::vector<SimDevice::ArpEntry> Simulator::arp_cache(int device) const {
    const auto* d = net_.find(device);
    return d ? d->arp_cache : std::vector<SimDevice::ArpEntry>{};
}

void Simulator::log_event(const std::string& type, const std::string& src, const std::string& dst,
                          const Packet& p) {
    PacketEvent e;
    e.time = now_;
    e.type = type;
    e.src = src;
    e.dst = dst;
    e.summary = p.summary();
    e.detail = p.layers();
    e.pkt = p;
    log_.push_back(std::move(e));
}

// ------------------------------------------------- address derivation ------

MacAddr Simulator::derive_mac(const std::string& name, int iface, bool ap) {
    uint64_t h = fnv1a(name + "#if" + std::to_string(iface) + (ap ? "#ap" : ""));
    uint8_t raw[6];
    for (int i = 0; i < 6; ++i) raw[i] = (uint8_t)((h >> (8 * i)) & 0xFF);
    MacAddr m = MacAddr::from_bytes(raw);
    m.b[0] |= 0x02;  // locally administered
    m.b[0] &= ~0x01; // unicast
    return m;
}

Ipv4Addr Simulator::derive_ip(const std::string& name, int iface) {
    uint64_t h = fnv1a("ip#" + name + "#if" + std::to_string(iface));
    uint32_t v = 0xC0000000u | (113u << 8) | ((uint32_t)(h % 254u) + 1u);
    return Ipv4Addr{v}; // 203.0.113.x
}

} // namespace pkt
