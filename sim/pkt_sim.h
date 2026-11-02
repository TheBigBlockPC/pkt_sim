// pkt_sim.h — deterministic event-based 7-layer network simulator.
//
// Pragmatic full stack (see doc/cpp-architecture.md): real L2 (ARP + switch
// MAC-table learning), L3 (IP forwarding/routing + ICMP echo + NAT), L4
// (UDP + basic TCP), L7 (DNS/DHCP/HTTP-lite). Built on top of the reader's
// pkt::Snapshot. A virtual clock (integer µs) and a (time, seq)-keyed event
// queue make runs deterministic: no wall clock, no std::random_device.

#pragma once

#include <cstdint>
#include <cstring>
#include <map>
#include <queue>
#include <string>
#include <vector>

namespace pkt {

struct Snapshot; // forward decl (from pkt_reader.h); simulator builds from it
std::string normalize_interface_name(const std::string& name);

// ---------------------------------------------------------------- addresses --
struct MacAddr {
    uint8_t b[6] = {0, 0, 0, 0, 0, 0};
    bool operator==(const MacAddr& o) const { return 0 == std::memcmp(b, o.b, 6); }
    bool operator!=(const MacAddr& o) const { return !(*this == o); }
    bool is_zero() const { for (int i = 0; i < 6; ++i) if (b[i]) return false; return true; }
    static MacAddr broadcast() { MacAddr m; for (int i = 0; i < 6; ++i) m.b[i] = 0xff; return m; }
    std::string str() const;
    static MacAddr from_str(const std::string& s);
    static MacAddr from_bytes(const uint8_t raw[6]);
    bool parse(const std::string& s);
};

struct Ipv4Addr {
    uint32_t v = 0; // network byte order stored as-is (host-order int of dotted quad)
    bool operator==(const Ipv4Addr& o) const { return v == o.v; }
    bool operator!=(const Ipv4Addr& o) const { return v != o.v; }
    bool is_zero() const { return v == 0; }
    std::string str() const;
    static Ipv4Addr from_dotted(const std::string& s); // "1.2.3.4" or ""
    uint32_t host() const { return v; }
};

// Dotted-quad + prefix helpers.
struct Ipv4Prefix {
    Ipv4Addr net;
    uint8_t bits = 32;
    bool contains(const Ipv4Addr& a) const;
    Ipv4Addr mask() const;
};

// ---------------------------------------------------------------- L7 kinds ---
enum class L7Kind : int {
    ICMP = 0, // ping (echo request/reply)
    UDP = 1,
    TCP = 2,
    DNS = 3,
    DHCP = 4,
    HTTP = 5,
    ARP = 6, // really L2.5, kept as a sendable "kind" for ARP probes
};

// ------------------------------------------------------------------ packet ---
struct Packet {
    // L2
    MacAddr l2_src, l2_dst;
    uint16_t ethertype = 0; // 0x0800 IPv4, 0x0806 ARP, 0x86dd IPv6
    // L3
    Ipv4Addr l3_src, l3_dst;
    uint16_t vlan_tag = 0; // wire 802.1Q tag; zero means untagged
    uint8_t ttl = 64;
    // L4
    uint8_t proto = 0; // 1 ICMP, 6 TCP, 17 UDP
    uint16_t l4_src = 0, l4_dst = 0;
    // L7
    L7Kind l7 = L7Kind::ICMP;
    std::string l7_type; // "echo request", "echo reply", "SYN", "query", "DISCOVER", ...
    std::string payload; // application data / parameters (for inspection)
    uint32_t dhcp_xid = 0;
    // ARP-specific (carried when ethertype == 0x0806)
    Ipv4Addr arp_target_ip;
    Ipv4Addr arp_sender_ip;
    // meta
    uint64_t seq = 0;
    int64_t t_create = 0;
    std::vector<std::string> path; // device names traversed

    std::string summary() const; // one-line description
    std::string layers() const;  // per-layer breakdown for the log/inspection
};

// An event in the packet log (follow-packet view + inspection).
struct PacketEvent {
    int from_iface = -1, to_iface = -1; // exact wire hop, including broadcasts
    int64_t time = 0;
    std::string type;   // "ARP request", "ICMP echo request", "IP UDP 1024->53", ...
    std::string src;    // "Router0 Gi0/0  00:0c:29:..:a1"
    std::string dst;    // "Switch0 Fa0/5  ..."
    std::string summary;
    std::string detail; // Packet::layers()
    Packet pkt;
};

// ---------------------------------------------------------------- interfaces -
struct SimInterface {
    int device = -1;
    int index = -1; // index within the device
    std::string name; // from cable record, else "if<n>"
    MacAddr mac;
    Ipv4Addr ip;
    uint8_t prefix = 0;
    Ipv4Addr gateway;
    bool up = false;
    bool admin_up = true; // configured state, independent of device power/carrier
    bool management = false; // console/auxiliary/USB never forward data
    int peer = -1; // peer interface global id (across the link), -1 if none
    int parent = -1; // >=0: 802.1Q subinterface riding on physical port `parent`
    int64_t link_delay_us = 0; // propagation delay of the attached cable
    bool nat_inside = false;   // "ip nat inside" (router)
    bool nat_outside = false;  // "ip nat outside" (router)
    int bridge_group = -1; // home router LAN ports; WAN remains separate
    bool trunk = false;
    uint16_t access_vlan = 1, native_vlan = 1, dot1q_vlan = 0;
    bool dot1q_native = false;
    // Empty list means all VLANs, unless restrict_vlans is set ("none").
    bool restrict_vlans = false;
    std::vector<uint16_t> allowed_vlans, blocked_vlans;
    int broadcast_domain = -1;
    bool dhcp_enabled = false;
    Ipv4Addr dns;
    std::string saved_ip; // raw saved IP (for diagnostics)
    std::string saved_mac;
};

// ------------------------------------------------------------------- routes --
struct Route {
    Ipv4Prefix prefix;
    int out_iface = -1;  // interface global id
    Ipv4Addr next_hop;   // next-hop IP (0 == directly connected, use dst)
    bool is_default = false;
    int distance = 0; // connected 0, static 1, simplified RIP 120
};

struct MacTableEntry {
    MacAddr mac;
    int iface = -1; // interface global id
    int64_t seen = 0; // last-seen time (for aging)
    uint16_t vlan = 1;
};

struct NatEntry {
    Ipv4Addr in_ip;
    uint16_t in_port;
    Ipv4Addr out_ip;
    uint16_t out_port;
    int64_t created = 0;
    uint64_t packets = 0;
    uint8_t protocol = 0;
};

// -------------------------------------------------------------------- device -
enum class Role : int { Host, Switch, Router, AccessPoint, Other };

struct SimDevice {
    int index = -1;
    std::string name;
    std::string kind; // reader kind (Pc, Switch, Router, ...)
    Role role = Role::Other;
    bool home_router = false;
    std::vector<SimInterface> ifaces; // global id == devices[dev].ifaces[iface]

    // L3
    std::vector<Route> routes;
    // L2 (switches)
    std::vector<MacTableEntry> mac_table;
    // host ARP cache: index into arp_cache keys
    struct ArpEntry { Ipv4Addr ip; MacAddr mac; int64_t seen = 0; };
    std::vector<ArpEntry> arp_cache;
    // L3 NAT (routers) — direction flags live on the interfaces
    Ipv4Addr nat_pool; // outside pool base (e.g. 209.165.200.2, or the overload iface IP)
    uint8_t nat_prefix = 0;
    std::vector<NatEntry> nat_entries;
    uint16_t nat_next_port = 1024;

    // L7 services
    bool dns_server = false;
    struct DhcpPool {
        Ipv4Addr base;
        uint8_t prefix;
        uint32_t count;
        Ipv4Addr gw;
        Ipv4Addr dns;
        Ipv4Addr start; // optional explicit first address, inclusive
        std::vector<uint32_t> used;      // committed at ACK
        std::vector<uint32_t> reserved;  // offered, not yet committed
        std::vector<uint32_t> excluded;  // "ip dhcp excluded-address"
    };
    bool dhcp_server = false;
    std::vector<DhcpPool> dhcp_pools;
    bool http_server = false;

    // L4 TCP (minimal handshake state)
    struct TcpConn {
        Ipv4Addr peer;
        uint16_t peer_port = 0, my_port = 0;
        int stage = 0;
        bool client = false;      // this endpoint initiated
        std::string app_data;     // pending client payload (GET line)
    };
    std::vector<TcpConn> tcp;
    bool dhcp_waiting = false; // host: DISCOVER sent, awaiting OFFER/ACK
    Ipv4Addr dhcp_offer;       // last OFFERed address (for the REQUEST)
    Ipv4Addr dhcp_selected_server;
    int dhcp_iface = -1;
    uint32_t dhcp_xid = 0;

    // helpers
    int iface_global(int i) const { return index * 1000 + i; } // unique id (fewer than 1000 interfaces per device)
    SimInterface& iface_at(int global);
    const SimInterface& iface_at(int global) const;
};

struct SimLink {
    int a = -1, b = -1; // interface global ids
    int64_t delay_us = 0; // propagation delay
    std::string type;     // cable type
};

// -------------------------------------------------------------------- network
class SimNetwork {
public:
    std::vector<SimDevice> devices;
    std::vector<SimLink> links;

    // Build from a reader snapshot. Deterministic: MACs/IPs absent from the
    // save use derived MACs; IP addresses come from saved settings or DHCP.
    void build_from(const Snapshot& snap);
    int device_by_name(const std::string& name) const; // -1 if none
    int host_by_name(const std::string& name) const;   // -1 if not a host
    SimDevice* find(int idx);
    const SimDevice* find(int idx) const;
};

// ------------------------------------------------------------------ simulator
class Simulator {
public:
    Simulator();
    explicit Simulator(const Snapshot& snap);
    void build_from(const Snapshot& snap);

    // control
    void reset();
    void run_for(int64_t micros); // advance the virtual clock
    void step();                  // run until the next event, or until idle
    bool idle() const { return queue_.empty(); }
    int64_t next_event_time() const { return queue_.empty() ? -1 : queue_.top().time; }
    uint64_t generation() const { return generation_; }

    // initiate a packet from src host to dst host at the given L7 kind.
    // Returns the number of packets enqueued (>=1), 0 on invalid endpoints.
    int send(int src_device, int dst_device, L7Kind kind, const std::string& payload = "");
    int send_icmp(int src, int dst); // ping
    int send_udp(int src, int dst, uint16_t sport, uint16_t dport, const std::string& payload);
    int send_dns(int src, int dst_server, const std::string& qname);
    int send_dhcp(int src);
    int start_dhcp_clients(); // start saved, connected DHCP clients (app startup/reset)
    int send_http(int src, int dst_server);
    // Send to an explicit destination IP (the peer may not be a saved device).
    int send_to_ip(int src, Ipv4Addr dst_ip, L7Kind kind, const std::string& payload = "");

    // inspection (read-only views over current state)
    const SimNetwork& net() const { return net_; }
    const std::vector<PacketEvent>& events() const { return log_; }
    std::vector<MacTableEntry> switch_mac_table(int device) const;
    std::vector<NatEntry> nat_table(int device) const;
    std::vector<SimDevice::ArpEntry> arp_cache(int device) const;
    int64_t now() const { return now_; }
    uint64_t packet_count() const { return packets_sent_; }

    // deterministic address derivation (also used by SimNetwork::build_from)
    static MacAddr derive_mac(const std::string& name, int iface, bool ap);
    static Ipv4Addr derive_ip(const std::string& name, int iface);

private:
    struct Event {
        int64_t time = 0;
        uint64_t seq = 0;
        int kind = 0;   // 0 = arrive at iface, 1 = ARP retransmit
        int iface = -1; // destination iface (arrive) / sending iface (retry)
        Packet pkt;
    };
    struct QueueCmp {
        bool operator()(const Event& a, const Event& b) const {
            if (a.time != b.time) return a.time > b.time; // min-heap on time
            return a.seq > b.seq;                         // then on seq
        }
    };

    uint64_t generation_ = 0; // changes on reset, even when the new log has the same length
    SimNetwork net_;
    SimNetwork pristine_; // network state at build time — reset() restores it
    std::vector<PacketEvent> log_;
    // event queue: min-heap keyed by (time, seq) — deterministic
    std::priority_queue<Event, std::vector<Event>, QueueCmp> queue_;
    std::map<std::string, Ipv4Addr> dns_names_; // lowercased name -> IP (for DNS answers)
    int64_t now_ = 0;
    uint64_t seq_ = 0;
    uint64_t packets_sent_ = 0;
    uint64_t rng_ = 0x2545F4914F6CDD1DULL;

    // IP packets waiting for an ARP resolution: (device, wait_ip, out_iface, pkt).
    struct Pending { int device; Ipv4Addr wait_ip; int out_iface; Packet pkt; };
    std::vector<Pending> pending_;

    // deterministic PRNG (splitmix64) — only for tie-breaks/allocations.
    uint64_t rng_next();

    // event scheduling
    void schedule(int64_t at, int kind, int iface, Packet pkt);
    Event pop();
    void arrive(int iface_global, Packet p);
    void arp_retry(int iface_global, Packet a);
    void dhcp_timeout(int iface_global, const Packet& p);

    // L2
    void switch_receive(int iface_global, Packet p);
    void end_receive(int iface_global, Packet p); // host/router/AP: ARP + L3
    void transmit(int out_iface_global, Packet p); // across the link to the peer
    void transmit_frame(int out_iface_global, Packet p);
    // Frame `p` for `next_hop_ip` on `out_iface`: transmit now if the MAC is
    // cached, else broadcast an ARP request, queue p, and set `queued`.
    void resolve_or_arp(int device, Ipv4Addr next_hop_ip, int out_iface, Packet& p, bool& queued);
    void arp_reply_sent(int device, Ipv4Addr for_ip); // flush pending_ after a reply

    // L3
    void route(int device, int in_iface_global, Packet p);
    void deliver_local(int device, int in_iface_global, Packet p);
    Route longest_prefix(const SimDevice& d, Ipv4Addr dst) const; // .out_iface==-1: none
    int send_ip_locally(int device, Packet p); // route + frame + transmit (0 = dropped)
    bool owns_ip(const SimDevice& d, Ipv4Addr ip) const;
    int iface_with_ip(const SimDevice& d, Ipv4Addr ip) const; // -1 if none
    static Ipv4Addr broadcast_of(const Ipv4Prefix& p);

    // NAT
    void nat_out(SimDevice& d, Packet& p);
    void nat_in(SimDevice& d, Packet& p);

    // L4/L7
    void l4_l7_deliver(int device, int in_iface, Packet p);
    void tcp_deliver(int device, int in_iface, Packet p);
    void dhcp_client_response(int device, int in_iface, Packet p);
    void do_dns(int device, int in_iface, Packet p);
    void do_dhcp(int device, int in_iface, Packet p);
    void do_icmp_reply(int device, int in_iface, Packet p);
    void do_http(int device, int in_iface, Packet p);

    void log_event(const std::string& type, const std::string& src, const std::string& dst,
                   const Packet& p);
};

} // namespace pkt
