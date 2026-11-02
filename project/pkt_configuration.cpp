#include "pkt_project.h"
#include "pkt_sim.h"
#include "pkt_device_config.h"
#include <algorithm>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif
#include <stdexcept>
#include <sstream>

namespace pkt {
Port NetworkProject::configured_port(int device,int port) const {
    if(device<0 || device>=int(snapshot().devices.size()) || port<0 || port>=int(snapshot().devices[device].ports.size()))throw std::runtime_error("Port no longer exists");
    const auto& d=snapshot().devices[device];auto saved=device_configuration(d);
    const auto& iface=saved.interfaces[port];Port result=d.ports[port];
    result.name=iface.name;result.ip.clear();
    for(const auto& address:iface.addresses)if(!address.secondary){result.ip=address.address;result.subnet=address.mask;break;}
    result.power=iface.enabled?"true":"false";result.dhcp_enabled=iface.dhcp;
    result.gateway=iface.gateway;result.dns=iface.dns;result.mac=iface.mac;result.bia=iface.bia;result.description=iface.description;

    return result;
}

std::vector<std::string> NetworkProject::configuration_issues(int device) const {
    std::vector<std::string> issues;
    SimNetwork net;net.build_from(snapshot());
    if(device<0 || device>=int(net.devices.size()))return issues;
    const auto& d=net.devices[device];
    for(const auto& p:d.ifaces) {
        if(p.peer<0)continue;
        if(!p.admin_up)issues.push_back(p.name+" is administratively disabled.");
        if(d.role==Role::Router && p.ip.is_zero() && p.parent<0) {
            bool sub=false;for(const auto& other:d.ifaces)if(other.parent==p.index && !other.ip.is_zero())sub=true;
            if(!sub)issues.push_back(p.name+" is connected but has no IPv4 address. Assign a different subnet to each routed interface.");
        }
        if(!p.ip.is_zero()) {
            Ipv4Prefix prefix{p.ip,p.prefix};
            if(!p.gateway.is_zero() && !prefix.contains(p.gateway))issues.push_back(p.name+": gateway is outside its subnet.");
            for(const auto& other:net.devices)if(other.index!=device)for(const auto& q:other.ifaces)
                if(q.ip==p.ip && q.up && q.peer>=0)issues.push_back(p.name+": duplicate IPv4 address also used by "+other.name+".");
            if(d.role==Role::Router && !d.home_router)for(const auto& q:d.ifaces) {
                if(q.index<=p.index || q.peer<0 || q.ip.is_zero())continue;
                if(prefix.contains(q.ip) || Ipv4Prefix{q.ip,q.prefix}.contains(p.ip))issues.push_back(p.name+" overlaps "+q.name+". A router needs separate subnets on separate interfaces.");
            }
        }
    }
    for(const auto& line:snapshot().devices[device].running_config) {
        if(line.rfind("ip route ",0)!=0)continue;
        std::istringstream input(line);std::string ip,route,network,mask;input>>ip>>route>>network>>mask;
        auto address=Ipv4Addr::from_dotted(network);uint32_t bits=0;
        for(uint32_t m=Ipv4Addr::from_dotted(mask).v;m;m&=m-1)++bits;
        uint32_t normalized=address.v & Ipv4Prefix{address,uint8_t(bits)}.mask().v;
        bool installed=false;for(const auto& r:d.routes)if(r.distance>0 && r.distance!=120 && r.prefix.bits==bits && r.prefix.net.v==normalized)installed=true;
        if(!installed)issues.push_back("Static route to "+network+"/"+std::to_string(bits)+" is not installed. Check the outgoing interface and next hop.");
    }
    if(snapshot().devices[device].power=="false" || snapshot().devices[device].power=="0")issues.push_back("Device is powered off.");
    return issues;
}

void NetworkProject::add_static_route(int device,const std::string& network,const std::string& mask,const std::string& next_hop,const std::string& interface) {
    if(device<0 || device>=int(snapshot().devices.size()))throw std::runtime_error("Device no longer exists");
    auto valid=[](const std::string& value){in_addr address{};return inet_pton(AF_INET,value.c_str(),&address)==1;};
    if(!valid(network) || !valid(mask) || (!next_hop.empty() && !valid(next_hop)))throw std::runtime_error("Enter valid IPv4 network, mask and next hop.");
    uint32_t m=Ipv4Addr::from_dotted(mask).v,inv=~m;
    if(inv & (inv+1))throw std::runtime_error("Subnet mask must be contiguous.");
    if((Ipv4Addr::from_dotted(network).v & m)!=Ipv4Addr::from_dotted(network).v)throw std::runtime_error("Destination must be a network address for this mask.");
    if(next_hop.empty() && interface.empty())throw std::runtime_error("Choose an outgoing interface or enter a next hop.");
    if(!next_hop.empty() && Ipv4Addr::from_dotted(next_hop).is_zero())throw std::runtime_error("Next hop cannot be 0.0.0.0.");
    SimNetwork net;net.build_from(snapshot());bool found=interface.empty();
    for(const auto& p:net.devices[device].ifaces)if(p.name==interface)found=true;
    if(!found)throw std::runtime_error("Unknown outgoing interface.");
    const auto& d=snapshot().devices[device];auto config=d.running_config;
    std::string command="ip route "+network+" "+mask+(interface.empty()?"":" "+interface)+(next_hop.empty()?"":" "+next_hop);
    if(std::find(config.begin(),config.end(),command)!=config.end())return;
    if(!config.empty() && config.back()=="end")config.pop_back();
    config.push_back("!");config.push_back(command);
    update_device(device,d.name,d.power!="false" && d.power!="0",d.ssid,config);
}
}
