#pragma once
#include "pkt_sim.h"
#include <algorithm>
#include <map>
namespace pkt {
inline bool bridge_port(const SimDevice& d, const SimInterface& p) {
    return !p.management && (d.role == Role::Switch || d.role == Role::AccessPoint || p.bridge_group >= 0);
}
inline bool vlan_allowed(const SimInterface& p, int vlan) {
    if (vlan < 1 || vlan > 4094) return false;
    if (!p.trunk && p.access_vlan != vlan) return false;
    if (p.trunk && p.restrict_vlans &&
        std::find(p.allowed_vlans.begin(), p.allowed_vlans.end(), vlan) == p.allowed_vlans.end()) return false;
    return std::find(p.blocked_vlans.begin(), p.blocked_vlans.end(), vlan) == p.blocked_vlans.end();
}
inline int ingress_vlan(const SimInterface& p, int tag) {
    if (!p.trunk && tag != 0) return -1;
    int vlan = p.trunk ? (tag ? tag : p.native_vlan) : p.access_vlan;
    return vlan_allowed(p, vlan) ? vlan : -1;
}
inline uint16_t egress_tag(const SimInterface& p, int vlan) {
    return p.trunk && vlan != p.native_vlan ? uint16_t(vlan) : 0;
}

std::map<int, std::vector<int>> build_l2_domains(std::vector<SimDevice>& devices,
                                              const std::vector<SimLink>& links);
}
