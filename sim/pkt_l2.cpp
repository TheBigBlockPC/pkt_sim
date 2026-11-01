#include "pkt_l2.h"
#include <map>
#include <set>

namespace pkt {
namespace {
// Stable union/find identifiers make the forwarding forest reproducible.
class DisjointSet {
public:
    uint64_t root(uint64_t n) {
        auto p=parent_.emplace(n,n).first;
        if(p->second!=n)p->second=root(p->second);
        return p->second;
    }
    bool join(uint64_t a,uint64_t b) {
        a=root(a);b=root(b);if(a==b)return false;
        parent_[std::max(a,b)]=std::min(a,b);return true;
    }
private:
    std::map<uint64_t,uint64_t> parent_;
};
uint64_t endpoint_key(int iface,int vlan) {return (uint64_t(iface)<<12)|uint64_t(vlan);}
uint64_t bridge_key(const SimDevice& d,const SimInterface& p,int vlan) {
    return (uint64_t(d.index)<<24)|(uint64_t(std::max(0,p.bridge_group))<<12)|uint64_t(vlan);
}
}

std::map<int,std::vector<int>> build_l2_domains(std::vector<SimDevice>& devices,
                                              const std::vector<SimLink>& links) {
    std::set<int> tags{0,1};
    for(auto& d:devices)for(auto& p:d.ifaces) {
        p.blocked_vlans.clear();p.broadcast_domain=-1;
        tags.insert(p.access_vlan);tags.insert(p.native_vlan);
        if(p.dot1q_vlan)tags.insert(p.dot1q_vlan);
    }
    // Map a tag on a cable to the endpoint that actually receives it.
    auto endpoint=[&](int global,int tag,uint64_t& key,int& vlan) {
        auto& d=devices[global/1000];auto& p=d.ifaces[global%1000];
        if(!p.up)return false;
        if(bridge_port(d,p)) {
            vlan=ingress_vlan(p,tag);if(vlan<0)return false;
            key=endpoint_key(global,vlan);return true;
        }
        for(auto& sub:d.ifaces)if(sub.parent==p.index && sub.up && sub.dot1q_vlan &&
                (tag==sub.dot1q_vlan || (tag==0 && sub.dot1q_native))) {
            vlan=sub.dot1q_vlan;key=endpoint_key(d.iface_global(sub.index),0);return true;
        }
        if(tag)return false;
        vlan=0;key=endpoint_key(global,0);return true;
    };
    // A static per-VLAN forwarding forest prevents endless broadcast circulation
    // on redundant bridge links. This is not a BPDU/STP timer implementation.
    DisjointSet forest;
    for(const auto& l:links) {
        auto& ad=devices[l.a/1000];auto& a=ad.ifaces[l.a%1000];
        auto& bd=devices[l.b/1000];auto& b=bd.ifaces[l.b%1000];
        if(!bridge_port(ad,a) || !bridge_port(bd,b))continue;
        std::set<std::pair<uint64_t,uint64_t>> seen;
        for(int tag:tags) {
            uint64_t ak,bk;int av,bv;
            if(!endpoint(l.a,tag,ak,av) || !endpoint(l.b,tag,bk,bv) || !seen.insert({ak,bk}).second)continue;
            if(!forest.join(bridge_key(ad,a,av),bridge_key(bd,b,bv))) {
                a.blocked_vlans.push_back(uint16_t(av));b.blocked_vlans.push_back(uint16_t(bv));
            }
        }
    }
    DisjointSet domains;
    std::set<uint64_t> connected;
    std::map<uint64_t,uint64_t> bridges;
    auto attach=[&](int global,uint64_t key,int vlan) {
        connected.insert(key);
        auto& d=devices[global/1000];auto& p=d.ifaces[global%1000];
        if(bridge_port(d,p)) {
            uint64_t bridge=bridge_key(d,p,vlan);
            auto i=bridges.emplace(bridge,key);
            domains.join(key,i.first->second);
        }
    };
    for(const auto& l:links)for(int tag:tags) {
        uint64_t ak,bk;int av,bv;
        if(!endpoint(l.a,tag,ak,av) || !endpoint(l.b,tag,bk,bv))continue;
        attach(l.a,ak,av);attach(l.b,bk,bv);domains.join(ak,bk);
    }
    std::map<uint64_t,int> ids;
    std::map<int,std::vector<int>> result;
    for(auto& d:devices)for(auto& p:d.ifaces) {
        if(!p.up)continue;
        int vlan=bridge_port(d,p)?(p.trunk?p.native_vlan:p.access_vlan):0;
        auto key=endpoint_key(d.iface_global(p.index),vlan);
        if(!connected.count(key))continue;
        auto id=ids.emplace(domains.root(key),int(ids.size())).first->second;
        p.broadcast_domain=id;result[id].push_back(d.iface_global(p.index));
    }
    return result;
}
}
