// pkt_sim_test.cpp — headless verification for libpkt_sim.so.
//
// Loads a .pkt, builds the deterministic simulator, and runs protocol
// scenarios against it (DHCP, local ping with ARP + MAC learning, routed
// ping, NAT, DNS, HTTP, ARP failure, reset, determinism).
//
// usage: pkt_sim_test <file.pkt> [--snapshot N] [--scenario a,b,...]
//                      [--trace N] [--events]
// exit code = number of failed scenarios (0 = all pass).

#include "pkt_reader.h"
#include "pkt_sim.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

using namespace pkt;

struct Result {
    bool pass = false;
    bool skipped = false; // fixture does not contain what the scenario needs
    std::string detail;
};

// ------------------------------------------------------------ helpers -----

static int first_ip(const SimDevice& d) {
    for (int i = 0; i < (int)d.ifaces.size(); ++i)
        if (!d.ifaces[i].ip.is_zero()) return i;
    return -1;
}
static bool has_ip(const SimDevice& d) { return first_ip(d) >= 0; }

static std::vector<int> hosts_of(const SimNetwork& n) {
    std::vector<int> out;
    for (auto& d : n.devices)
        if (d.role == Role::Host) out.push_back(d.index);
    return out;
}

// Devices sharing an active VLAN broadcast domain with this endpoint.
static std::set<int> domain_of(const SimNetwork& n, int dev) {
    std::set<int> seen_dev, domains;
    for(const auto& p:n.devices[dev].ifaces)if(p.up && p.broadcast_domain>=0)domains.insert(p.broadcast_domain);
    for(const auto& d:n.devices)for(const auto& p:d.ifaces)
        if(p.up && domains.count(p.broadcast_domain))seen_dev.insert(d.index);
    seen_dev.insert(dev);
    return seen_dev;
}
static bool same_domain(const SimNetwork& n, int a, int b) {
    return domain_of(n, a).count(b) > 0;
}
static Ipv4Addr gateway_of(const SimNetwork& n, int dev) {
    for (auto& si : n.devices[dev].ifaces)
        if (!si.gateway.is_zero()) return si.gateway;
    return Ipv4Addr{0};
}

// A server device on the segment is insufficient: that receiving interface
// must have an address in a configured pool (including VLAN subinterfaces).
static bool dhcp_available(const SimNetwork& net,int host) {
    for(const auto& hp:net.devices[host].ifaces) {
        if(!hp.up || hp.broadcast_domain<0)continue;
        for(const auto& server:net.devices)if(server.dhcp_server)
            for(const auto& sp:server.ifaces)if(sp.up && !sp.ip.is_zero() && sp.broadcast_domain==hp.broadcast_domain)
                for(const auto& pool:server.dhcp_pools)
                    if(Ipv4Prefix{pool.base,pool.prefix}.contains(sp.ip))return true;
    }
    return false;
}

static bool ensure_ip(Simulator& sim, int dev, int64_t budget_us) {
    const auto* d = sim.net().find(dev);
    if (!d) return false;
    if (has_ip(*d)) return true;
    if (sim.send_dhcp(dev) > 0) {
        sim.run_for(budget_us);
        return has_ip(*sim.net().find(dev));
    }
    return false;
}

static bool log_has(const std::vector<PacketEvent>& ev, const std::string& type,
                    const std::string& src, const std::string& summ) {
    for (auto& e : ev) {
        if (!type.empty() && e.type.rfind(type, 0) != 0) continue;
        if (!src.empty() && e.src.find(src) == std::string::npos) continue;
        if (!summ.empty() && e.summary.find(summ) == std::string::npos) continue;
        return true;
    }
    return false;
}

static std::string fingerprint(const Simulator& sim) {
    std::string s;
    for (auto& e : sim.events())
        s += std::to_string(e.time) + "|" + e.type + "|" + e.src + "|" + e.dst + "|" +
             e.summary + "\n";
    s += "now=" + std::to_string(sim.now()) + " pkts=" + std::to_string(sim.packet_count());
    return s;
}

// ------------------------------------------------------------ scenarios ---

static Result scen_dhcp_startup(Simulator& sim) {
    std::vector<int> expected;
    for (int h : hosts_of(sim.net())) {
        const auto& d = sim.net().devices[h];
        bool dynamic = false, server = false;
        for (const auto& si : d.ifaces)
            if (si.up && si.peer >= 0 && si.dhcp_enabled && si.ip.is_zero()) dynamic = true;
        if (!dynamic) continue;
        server=dhcp_available(sim.net(),h);
        if (server) expected.push_back(h);
    }
    if (expected.empty()) return {false, true, "no saved DHCP clients with a local server"};
    sim.start_dhcp_clients();
    sim.run_for(1000000);
    Result r{true, false, ""};
    for (int h : expected) {
        const auto& d = sim.net().devices[h];
        int fi = first_ip(d);
        if (fi < 0 || d.dhcp_waiting) r.pass = false;
        if (!r.detail.empty()) r.detail += ", ";
        r.detail += d.name + "=" + (fi < 0 ? "NO ADDRESS" : d.ifaces[fi].ip.str());
    }
    return r;
}

static Result scen_dhcp(Simulator& sim) {
    Result r;
    bool attempted = false;
    const auto& n0 = sim.net();
    for (int h : hosts_of(n0)) {
        const auto* d = n0.find(h);
        if (has_ip(*d)) continue;
        bool cabled = false;
        for (auto& si : d->ifaces)
            if (si.peer >= 0) cabled = true;
        if (!cabled) continue;
        bool dhcp_srv = dhcp_available(n0,h);
        if (!dhcp_srv) continue;
        attempted = true;
        if (sim.send_dhcp(h) <= 0) {
            r.detail = d->name + ": DHCP DISCOVER could not be sent";
            return r;
        }
        sim.run_for(1000000);
        const auto* d2 = sim.net().find(h);
        if (has_ip(*d2)) {
            int fi = first_ip(*d2);
            r.pass = true;
            r.detail = d->name + " got " + d2->ifaces[fi].ip.str() + "/" +
                       std::to_string((int)d2->ifaces[fi].prefix) + " gw " +
                       d2->ifaces[fi].gateway.str();
        }
        break;
    }
    if (!r.pass) {
        r.skipped = !attempted;
        r.detail = attempted ? "DHCP exchange failed: client received no address" :
            "fixture has no cabled host on a segment with a DHCP server";
        return r;
    }
    const auto& ev = sim.events();
    for (const char* m : {"DISCOVER", "OFFER", "REQUEST", "ACK"}) {
        if (!log_has(ev, "DHCP ", "", m)) {
            r.pass = false;
            r.detail = "missing DHCP " + std::string(m) + " in log";
            return r;
        }
    }
    r.detail += "  (DISCOVER/OFFER/REQUEST/ACK all present)";
    return r;
}

static Result scen_ping_local(Simulator& sim) {
    Result r;
    auto hs = hosts_of(sim.net());
    std::vector<int> up;
    for (int h : hs)
        if (ensure_ip(sim, h, 1000000) && has_ip(*sim.net().find(h))) up.push_back(h);
    int a = -1, b = -1;
    // same L2 domain AND same subnet: guarantees a direct L2 exchange (ARP to
    // the target, switch learning on both sides) rather than a routed one.
    for (size_t i = 0; i < up.size() && a < 0; ++i)
        for (size_t j = i + 1; j < up.size(); ++j) {
            int ia = first_ip(sim.net().devices[up[i]]);
            int ib = first_ip(sim.net().devices[up[j]]);
            if (ia < 0 || ib < 0) continue;
            const auto& A = sim.net().devices[up[i]].ifaces[ia];
            const auto& B = sim.net().devices[up[j]].ifaces[ib];
            if (same_domain(sim.net(), up[i], up[j]) &&
                Ipv4Prefix{A.ip, A.prefix ? A.prefix : uint8_t{24}}.contains(B.ip) &&
                Ipv4Prefix{B.ip, B.prefix ? B.prefix : uint8_t{24}}.contains(A.ip)) {
                a = up[i];
                b = up[j];
                break;
            }
        }
    if (a < 0) {
        r.skipped = true;
        r.detail = "no two same-subnet hosts in one L2 domain";
        return r;
    }
    const auto& na = sim.net().devices[a].name;
    const auto& nb = sim.net().devices[b].name;
    Ipv4Addr ia = sim.net().devices[a].ifaces[first_ip(sim.net().devices[a])].ip;
    Ipv4Addr ib = sim.net().devices[b].ifaces[first_ip(sim.net().devices[b])].ip;
    MacAddr ma = sim.net().devices[a].ifaces[first_ip(sim.net().devices[a])].mac;
    MacAddr mb = sim.net().devices[b].ifaces[first_ip(sim.net().devices[b])].mac;
    sim.send_icmp(a, b);
    sim.run_for(5000000);
    const auto& ev = sim.events();
    bool ok = log_has(ev, "ARP request", na, ib.str()) && log_has(ev, "ARP reply", nb, ib.str()) &&
              log_has(ev, "ICMP echo request", na, ib.str()) &&
              log_has(ev, "ICMP echo reply", nb, ia.str()) &&
              log_has(ev, "delivered: ICMP echo reply", na, "");
    // MAC learning: any switch in the domain that saw both MACs (the pair may
    // sit on one department switch inside a larger bridged domain)
    int sw = -1, sw_count = 0;
    bool any_switch = false;
    auto dom = domain_of(sim.net(), a);
    for (int x : dom) {
        if (sim.net().devices[x].role != Role::Switch) continue;
        any_switch = true;
        if (sw >= 0) continue;
        auto mt = sim.switch_mac_table(x);
        bool saw_a = false, saw_b = false;
        for (auto& e : mt) {
            if (e.mac == ma) saw_a = true;
            if (e.mac == mb) saw_b = true;
        }
        if (saw_a && saw_b) { sw = x; sw_count = (int)mt.size(); }
    }
    bool learned;
    if (sw >= 0) {
        learned = true;
        r.detail = na + " (" + ia.str() + ") <-> " + nb + " (" + ib.str() + "), " +
                   sim.net().devices[sw].name + " learned " + std::to_string(sw_count) + " MACs";
    } else if (!any_switch) {
        r.detail = na + " <-> " + nb + " (direct link, no switch)";
        learned = true;
    } else {
        learned = false;
        r.detail = na + " (" + ia.str() + ") <-> " + nb + " (" + ib.str() +
                   ") [no switch saw both MACs]";
    }
    r.pass = ok && learned;
    if (!ok) r.detail += " — packet-flow check FAILED";
    if (!learned) r.detail += " — MAC-learning check FAILED";
    return r;
}

static Result scen_ping_routed(Simulator& sim) {
    Result r;
    auto hs = hosts_of(sim.net());
    std::vector<int> up;
    for (size_t i = 0; i < hs.size() && up.size() < 6; ++i)
        if (ensure_ip(sim, hs[i], 1000000) && has_ip(*sim.net().find(hs[i]))) up.push_back(hs[i]);
    int a = -1, b = -1;
    for (size_t i = 0; i < up.size() && a < 0; ++i)
        for (size_t j = i + 1; j < up.size() && a < 0; ++j)
            if (!same_domain(sim.net(), up[i], up[j])) {
                Ipv4Addr ga = gateway_of(sim.net(), up[i]);
                Ipv4Addr gb = gateway_of(sim.net(), up[j]);
                if (!ga.is_zero() && !gb.is_zero() && ga != gb) { a = up[i]; b = up[j]; }
            }
    std::string bname;
    if (a < 0) {
        // fallback: host -> router outside its own domain
        for (int h : up) {
            for (size_t i = 0; i < sim.net().devices.size() && a < 0; ++i) {
                const auto& d = sim.net().devices[i];
                if (d.role != Role::Router || !has_ip(d)) continue;
                if (same_domain(sim.net(), h, i)) continue;
                a = h;
                b = i;
                bname = d.name;
            }
            if (a >= 0) break;
        }
    } else {
        bname = sim.net().devices[b].name;
    }
    if (a < 0) { r.skipped = true; r.detail = "no cross-domain host pair / router found"; return r; }
    const auto& na = sim.net().devices[a].name;
    sim.send_icmp(a, b);
    sim.run_for(10000000);
    const auto& ev = sim.events();
    bool delivered = log_has(ev, "delivered: ICMP echo reply", na, "");
    bool router_hop = false;
    for (auto& e : ev)
        if (e.type == "ICMP echo request") {
            for (auto& d : sim.net().devices)
                if (d.role == Role::Router && e.src.rfind(d.name, 0) == 0) router_hop = true;
        }
    r.pass = delivered && router_hop;
    r.detail = na + " -> " + bname + (delivered ? "" : " [no reply]") +
               (router_hop ? "" : " [no router hop]");
    return r;
}

static Result scen_nat(Simulator& sim) {
    Result r;
    const auto& n = sim.net();
    int natr = -1;
    for (auto& d : n.devices)
        if (d.role == Role::Router && !d.nat_pool.is_zero()) { natr = d.index; break; }
    if (natr < 0) { r.skipped = true; r.detail = "no router with a NAT pool"; return r; }
    const auto& rd = n.devices[natr];
    int outside_if = -1, inside_if = -1;
    for (auto& si : rd.ifaces) {
        if (si.nat_outside && si.ip.is_zero() == false) outside_if = si.index;
        if (si.nat_inside && si.ip.is_zero() == false) inside_if = si.index;
    }
    if (outside_if < 0 || inside_if < 0) {
        r.skipped = true;
        r.detail = "NAT router missing inside/outside iface";
        return r;
    }
    auto dom = domain_of(n, natr);
    int dst = -1;
    for (int x : dom)
        if (x != natr && has_ip(n.devices[x])) { dst = x; break; }
    if (dst < 0) { r.skipped = true; r.detail = "no IP-bearing peer outside"; return r; }
    int src = -1;
    for (int h : hosts_of(n)) {
        if (!same_domain(n, h, natr)) continue;
        if (ensure_ip(sim, h, 1000000) && has_ip(*sim.net().find(h))) { src = h; break; }
    }
    if (src < 0) { r.skipped = true; r.detail = "no inside host available"; return r; }
    const auto& ns = sim.net().devices[src].name;
    const auto& nd = sim.net().devices[dst].name;
    sim.send_icmp(src, dst);
    sim.run_for(10000000);
    auto nt = sim.nat_table(natr);
    bool delivered = log_has(sim.events(), "delivered: ICMP echo reply", ns, "");
    r.pass = !nt.empty() && delivered;
    r.detail = ns + " -> " + nd + ": ";
    if (nt.empty()) r.detail += "no NAT entries";
    else {
        const auto& e = nt[0];
        r.detail += e.in_ip.str() + ":" + std::to_string(e.in_port) + " -> " + e.out_ip.str() +
                    ":" + std::to_string(e.out_port) + " (" + std::to_string(e.packets) +
                    " pkts)";
    }
    if (!delivered) r.detail += " [no reply]";
    return r;
}

static Result scen_dns(Simulator& sim) {
    Result r;
    const auto& n = sim.net();
    int ds = -1;
    for (auto& d : n.devices)
        if (d.dns_server && has_ip(d)) { ds = d.index; break; }
    if (ds < 0) {
        r.skipped = true;
        r.detail = "no DNS server (no device owns a referenced DNS IP)";
        return r;
    }
    int src = -1;
    for (int h : hosts_of(n))
        if (ensure_ip(sim, h, 1000000) && has_ip(*sim.net().find(h))) {
            if (same_domain(sim.net(), h, ds) || src < 0) {
                src = h;
                if (same_domain(sim.net(), h, ds)) break;
            }
        }
    if (src < 0) { r.skipped = true; r.detail = "no client host"; return r; }
    std::string qname = "WEB Server";
    if (n.device_by_name(qname) < 0) qname = sim.net().devices[hosts_of(n)[0]].name;
    const auto& ns = sim.net().devices[src].name;
    const auto& nds = sim.net().devices[ds].name;
    sim.send_dns(src, ds, qname);
    sim.run_for(5000000);
    const auto& ev = sim.events();
    bool ok = log_has(ev, "DNS answer", nds, qname) &&
              log_has(ev, "delivered: UDP port 1024", ns, "");
    r.pass = ok;
    r.detail = ns + " asked " + nds + " for \"" + qname + "\"";
    if (ok) {
        for (auto& e : ev)
            if (e.type == "DNS answer") { r.detail += " -> " + e.summary; break; }
    }
    return r;
}

static Result scen_http(Simulator& sim) {
    Result r;
    const auto& n = sim.net();
    int ds = -1;
    for (auto& d : n.devices)
        if (d.http_server && has_ip(d)) { ds = d.index; break; }
    if (ds < 0) { r.skipped = true; r.detail = "no HTTP server"; return r; }
    int src = -1;
    for (int h : hosts_of(n))
        if (ensure_ip(sim, h, 1000000) && has_ip(*sim.net().find(h))) { src = h; break; }
    if (src < 0) { r.skipped = true; r.detail = "no client host"; return r; }
    const auto& ns = sim.net().devices[src].name;
    const auto& nd = sim.net().devices[ds].name;
    sim.send_http(src, ds);
    sim.run_for(10000000);
    const auto& ev = sim.events();
    bool ok = log_has(ev, "TCP SYN", ns, "") && log_has(ev, "TCP SYN-ACK", "", "") &&
              log_has(ev, "TCP DATA", "", "GET /") && log_has(ev, "TCP DATA", nd, "200 OK") &&
              log_has(ev, "delivered: TCP data", ns, "");
    r.pass = ok;
    r.detail = ns + " GET http://" + nd + "/ " + (ok ? "-> 200 OK" : "-> FAILED");
    return r;
}

static Result scen_arp_fail(Simulator& sim) {
    Result r;
    const auto& n = sim.net();
    int h = -1;
    for (int x : hosts_of(n))
        if (ensure_ip(sim, x, 1000000) && has_ip(*sim.net().find(x))) { h = x; break; }
    if (h < 0) { r.skipped = true; r.detail = "no host with an IP"; return r; }
    const auto& hd = sim.net().devices[h];
    int fi = first_ip(hd);
    Ipv4Prefix p{hd.ifaces[fi].ip, hd.ifaces[fi].prefix ? hd.ifaces[fi].prefix : (uint8_t)24};
    // find an address in the subnet no device owns
    Ipv4Addr target{0};
    {
        uint32_t net = p.net.v & p.mask().v;
        std::set<uint32_t> owned;
        for (auto& d : sim.net().devices)
            for (auto& si : d.ifaces)
                if (!si.ip.is_zero()) owned.insert(si.ip.v);
        for (uint32_t i = 1; i + net < 0xFFFFFFFEu; ++i) {
            uint32_t cand = net + i;
            if (cand == net || cand == (net | ~p.mask().v)) continue;
            if (!owned.count(cand)) { target = Ipv4Addr{cand}; break; }
        }
    }
    if (target.is_zero()) { r.detail = "no free address in the subnet"; return r; }
    const auto& nh = sim.net().devices[h].name;
    sim.send_to_ip(h, target, L7Kind::ICMP);
    sim.run_for(1000000);
    const auto& ev = sim.events();
    int reqs = 0;
    for (auto& e : ev)
        if (e.type == "ARP request" && e.src.rfind(nh, 0) == 0 &&
            e.summary.find(target.str()) != std::string::npos)
            ++reqs; // logical requests from the host (not switch retransmits)
    bool ok = log_has(ev, "drop: ARP failed", "", target.str()) &&
              !log_has(ev, "delivered: ICMP echo reply", nh, "");
    r.pass = ok;
    r.detail = nh + " pinged unowned " + target.str() + ": " + std::to_string(reqs) +
               " ARP requests, then " + (ok ? "dropped" : "UNEXPECTED REPLY");
    return r;
}

static Result scen_reset(Simulator& sim) {
    Result r;
    auto hs = hosts_of(sim.net());
    int h = -1;
    for (int x : hs)
        if (ensure_ip(sim, x, 1000000) && has_ip(*sim.net().find(x))) { h = x; break; }
    if (h < 0) { r.skipped = true; r.detail = "no host to exercise"; return r; }
    int other = -1;
    for (int x : hs)
        if (x != h && has_ip(*sim.net().find(x))) { other = x; break; }
    uint64_t before = 0;
    if (other >= 0) {
        sim.send_icmp(h, other);
        sim.run_for(5000000);
    }
    before = sim.packet_count();
    size_t evs = sim.events().size();
    const std::string name = sim.net().devices[h].name;
    int hi = first_ip(sim.net().devices[h]);
    bool had_dhcp_ip = hi >= 0 && sim.net().devices[h].ifaces[hi].saved_ip.empty();
    sim.reset();
    bool ok = sim.events().empty() && sim.now() == 0 && sim.packet_count() == 0 && before > 0;
    if (ok && had_dhcp_ip)
        ok = first_ip(sim.net().devices[h]) < 0; // dynamic IP must be gone
    r.pass = ok;
    r.detail = "cleared " + std::to_string(evs) + " events / " + std::to_string(before) +
               " packets; " + name + (ok ? " back to pre-DHCP state" : " NOT reset");
    return r;
}

static Result scen_determinism(Simulator& sim) {
    Result r;
    auto hs = hosts_of(sim.net());
    std::vector<int> up;
    for (int x : hs)
        if (up.size() < 2) up.push_back(x);
    if (up.size() < 2) { r.skipped = true; r.detail = "need two hosts"; return r; }
    int h1 = up[0], h2 = up[1];
    auto seq = [&]() {
        sim.reset();
        ensure_ip(sim, h1, 1000000);
        ensure_ip(sim, h2, 1000000);
        sim.send_icmp(h1, h2);
        sim.run_for(5000000);
        return fingerprint(sim);
    };
    std::string s1 = seq();
    std::string s2 = seq();
    r.pass = s1 == s2 && !s1.empty();
    r.detail = std::to_string(sim.events().size()) + " events, fingerprint " +
               std::to_string(s1.size()) + " chars, " +
               (r.pass ? "identical across two runs" : "DIVERGED");
    return r;
}

// ------------------------------------------------------------------ main ---

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr,
                     "usage: pkt_sim_test <file.pkt> [--snapshot N] [--scenario a,b,...]\n"
                     "                      [--trace N] [--events]\n"
                     "scenarios: dhcp dhcp-startup ping-local ping-routed nat dns http arp-fail reset "
                     "determinism (default: all)\n");
        return 2;
    }
    std::string file = argv[1];
    int snapshot = 0;
    std::set<std::string> want;
    int trace = 0;
    bool all_events = false;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--snapshot" && i + 1 < argc) snapshot = std::atoi(argv[++i]);
        else if (a == "--scenario" && i + 1 < argc) {
            std::string s = argv[++i];
            size_t p = 0;
            while (p <= s.size()) {
                size_t q = s.find(',', p);
                if (q == std::string::npos) q = s.size();
                if (q > p) want.insert(s.substr(p, q - p));
                p = q + 1;
            }
        } else if (a == "--trace" && i + 1 < argc) trace = std::atoi(argv[++i]);
        else if (a == "--events") all_events = true;
    }

    Document doc;
    try {
        doc = load(file);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: cannot load %s: %s\n", file.c_str(), e.what());
        return 1;
    }
    if (snapshot < 0 || snapshot >= (int)doc.snapshots.size()) {
        std::fprintf(stderr, "FAIL: snapshot %d out of range (have %d)\n", snapshot,
                     (int)doc.snapshots.size());
        return 1;
    }
    const auto& snap = doc.snapshots[snapshot];
    Simulator sim(snap);
    const auto& n = sim.net();

    int nh = 0, nsw = 0, nr = 0, nap = 0, noth = 0;
    for (auto& d : n.devices) {
        if (d.role == Role::Host) ++nh;
        else if (d.role == Role::Switch) ++nsw;
        else if (d.role == Role::Router) ++nr;
        else if (d.role == Role::AccessPoint) ++nap;
        else ++noth;
    }
    std::printf("== pkt_sim_test: %s (profile %s, snapshot %d: %s) ==\n", file.c_str(),
                doc.profile.c_str(), snapshot, snap.role.c_str());
    std::printf("devices %d (host %d, switch %d, router %d, ap %d, other %d), links %d\n",
                (int)n.devices.size(), nh, nsw, nr, nap, noth, (int)n.links.size());
    auto list_flag = [](const char* label, const std::vector<std::string>& names) {
        if (names.empty()) return;
        std::printf("  %s: ", label);
        for (size_t i = 0; i < names.size(); ++i)
            std::printf("%s%s", i ? ", " : "", names[i].c_str());
        std::printf("\n");
    };
    std::vector<std::string> dhcp_n, dns_n, http_n, nat_n;
    for (auto& d : n.devices) {
        if (d.dhcp_server) dhcp_n.push_back(d.name);
        if (d.dns_server) dns_n.push_back(d.name);
        if (d.http_server) http_n.push_back(d.name);
        if (!d.nat_pool.is_zero()) nat_n.push_back(d.name + " (" + d.nat_pool.str() + ")");
    }
    list_flag("dhcp servers", dhcp_n);
    list_flag("dns servers", dns_n);
    list_flag("http servers", http_n);
    list_flag("nat routers", nat_n);
    std::printf("\n");

    std::vector<std::pair<std::string, Result (*)(Simulator&)>> scenarios{
        {"dhcp", scen_dhcp},
        {"dhcp-startup", scen_dhcp_startup},
        {"ping-local", scen_ping_local},
        {"ping-routed", scen_ping_routed},
        {"nat", scen_nat},
        {"dns", scen_dns},
        {"http", scen_http},
        {"arp-fail", scen_arp_fail},
        {"reset", scen_reset},
        {"determinism", scen_determinism},
    };
    int failed = 0, skipped = 0;
    for (auto& s : scenarios) {
        if (!want.empty() && !want.count(s.first)) continue;
        sim.reset();
        Result r = s.second(sim);
        if (r.skipped) {
            std::printf("[SKIP] %-14s %s\n", s.first.c_str(), r.detail.c_str());
            ++skipped;
        } else {
            std::printf("[%s] %-14s %s\n", r.pass ? "PASS" : "FAIL", s.first.c_str(),
                        r.detail.c_str());
            if (!r.pass) ++failed;
        }
    }
    std::printf("\n%s (%d failed, %d skipped)\n", failed ? "RESULT: FAIL" : "RESULT: ALL PASS",
                failed, skipped);

    if (all_events || trace > 0) {
        const auto& ev = sim.events();
        size_t start = trace > 0 && ev.size() > (size_t)trace ? ev.size() - trace : 0;
        std::printf("\n== events (from index %d) ==\n", (int)start);
        for (size_t i = start; i < ev.size(); ++i) {
            const auto& e = ev[i];
            std::printf("%6lld µs  %-22s %-28s -> %-28s  %s\n", (long long)e.time,
                        e.type.c_str(), e.src.c_str(), e.dst.c_str(), e.summary.c_str());
        }
    }
    return failed;
}
