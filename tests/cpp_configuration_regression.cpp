#include "pkt_project.h"
#include "pkt_sim.h"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace pkt;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static void address(NetworkProject& p,int d,int i,const char* ip,const char* mask="255.255.255.0",const char* gateway="") {
    auto port=p.configured_port(d,i);port.ip=ip;port.subnet=mask;port.gateway=gateway;port.dhcp_enabled=false;p.update_port(d,i,port);
}
static void cli(NetworkProject& p,int d,std::vector<std::string> config) {
    const auto device=p.snapshot().devices[d];p.update_device(d,device.name,device.power!="false",device.ssid,config);
}
static bool ping(Simulator& sim,int from,int to) {
    size_t start=sim.events().size();if(!sim.send_icmp(from,to))return false;
    sim.run_for(1000000);for(size_t i=start;i<sim.events().size();++i)if(sim.events()[i].type.rfind("delivered: ICMP echo reply",0)==0)return true;return false;
}
static void user_network(const char* path,const char* example) {
    NetworkProject p;
    if(path)p.open(path);
    else {
        for(auto type:{DeviceTemplate::PC,DeviceTemplate::PC,DeviceTemplate::Router,DeviceTemplate::Switch,DeviceTemplate::Switch,DeviceTemplate::Server})p.add_device(type,0,0);
        p.connect(1,0,3,0,CableKind::Straight);p.connect(0,0,3,1,CableKind::Straight);p.connect(2,0,3,2,CableKind::Straight);
        p.connect(5,0,4,0,CableKind::Straight);p.connect(4,1,2,1,CableKind::Straight);
    }
    check(p.configuration_issues(2).size()==2,"unaddressed router did not explain both missing interface addresses");
    Simulator broken(p.snapshot());check(!ping(broken,0,5),"unconfigured router unexpectedly bridged two LANs");
    address(p,2,0,"192.168.1.1");address(p,2,1,"192.168.2.1");
    address(p,0,0,"192.168.1.10","255.255.255.0","192.168.1.1");
    address(p,1,0,"192.168.1.11","255.255.255.0","192.168.1.1");
    address(p,5,0,"192.168.2.12","255.255.255.0","192.168.2.1");
    check(p.configuration_issues(2).empty(),"configured router still has addressing warnings");
    Simulator sim(p.snapshot());for(auto pair:{std::pair{0,5},std::pair{5,1},std::pair{2,5},std::pair{0,1}})check(ping(sim,pair.first,pair.second),"configured network.netsim cannot deliver ping");
    auto target=Ipv4Addr::from_dotted("192.168.2.1");size_t start=sim.events().size();
    check(sim.send_to_ip(0,target,L7Kind::ICMP)==1,"cannot address a particular router interface");sim.run_for(1000000);
    bool correct=false;for(size_t i=start;i<sim.events().size();++i)if(sim.events()[i].type.rfind("delivered: ICMP echo reply",0)==0)correct=sim.events()[i].pkt.l3_src==target;
    check(correct,"router reply changed source IP to a different interface");
    address(p,2,1,"192.168.1.2");check(!p.configuration_issues(2).empty(),"overlapping routed subnets were not diagnosed");p.undo();
    if(example)p.save(example);
    std::cout<<"PASS original network.netsim diagnosis and configured two-subnet LAN, reverse/router pings and reply source\n";
}
static void ios_and_forms() {
    NetworkProject p;int a=p.add_device(DeviceTemplate::Router,0,0),b=p.add_device(DeviceTemplate::Router,100,0);
    p.connect(a,0,b,0,CableKind::CrossOver);address(p,a,0,"10.0.0.1");address(p,b,0,"10.0.0.2");
    cli(p,a,{"interface Gi0/0"," description keep-this-command"," shutdown"," no ip address","!"});
    check(p.configured_port(a,0).ip.empty() && p.configured_port(a,0).power=="false","IOS no ip address/shutdown did not override native port fields");
    cli(p,a,{"interface Gi0/0"," description keep-this-command","ip address 10.0.0.1 255.255.255.0","no shutdown","exit"});
    check(p.configured_port(a,0).power=="true","IOS no shutdown could not reenable a disabled saved port");
    Simulator sim(p.snapshot());check(ping(sim,a,b),"pasted unindented CLI config cannot enable routing");
    auto port=p.configured_port(a,0);port.ip="10.0.0.3";p.update_port(a,0,port);
    auto config=p.snapshot().devices[a].running_config;
    check(std::count(config.begin(),config.end()," ip address 10.0.0.3 255.255.255.0")==1,"form did not replace abbreviated IOS interface address");
    check(std::find(config.begin(),config.end()," description keep-this-command")!=config.end(),"form removed an unrelated IOS command");
    auto encoded=encode_project(p.document(),p.name());auto copy=decode_project(encoded);Simulator after(copy.snapshots[0]);check(ping(after,a,b),"IOS/form state changed after native roundtrip");
    auto revision=p.revision();bool rejected=false;try{cli(p,a,{"interface Gi0/0"," ip address 999.0.0.1 255.255.255.0"});}catch(const std::exception&){rejected=true;}
    check(rejected && p.revision()==revision,"malformed IOS edit was not transactional");
    cli(p,a,{"interface Gi0/0"," no shutdown","!"});check(p.configured_port(a,0).ip.empty(),"deleting IOS address command resurrected a saved native IP");
    cli(p,a,{"interface Gi0/0"," ip address dhcp"," no shutdown","!"});check(p.configured_port(a,0).dhcp_enabled && p.configured_port(a,0).ip.empty(),"IOS DHCP retained stale static IP");
    check(normalize_interface_name("Gi 0/0.10")==normalize_interface_name("GigabitEthernet0/0.10") && normalize_interface_name("Gi0/0.10")!=normalize_interface_name("Gi0/01/0"),"interface normalization conflates different subinterfaces");
    std::cout<<"PASS bidirectional IOS/form edits, no IP, DHCP, shutdown/no shutdown, aliases, unrelated commands, validation and roundtrip\n";
}
static void static_routing() {
    NetworkProject p;int a=p.add_device(DeviceTemplate::PC,0,0),r=p.add_device(DeviceTemplate::Router,100,0),s=p.add_device(DeviceTemplate::Router,200,0),b=p.add_device(DeviceTemplate::PC,300,0);
    p.connect(a,0,r,0,CableKind::CrossOver);p.connect(r,1,s,1,CableKind::CrossOver);p.connect(s,0,b,0,CableKind::CrossOver);
    address(p,a,0,"10.1.0.10","255.255.255.0","10.1.0.1");address(p,r,0,"10.1.0.1");address(p,r,1,"172.16.0.1","255.255.255.252");
    address(p,s,1,"172.16.0.2","255.255.255.252");address(p,s,0,"10.2.0.1");address(p,b,0,"10.2.0.10","255.255.255.0","10.2.0.1");
    Simulator missing(p.snapshot());check(!ping(missing,a,b),"routers invented an unconfigured remote route");
    p.add_static_route(r,"10.2.0.0","255.255.255.0","172.16.0.2");p.add_static_route(s,"0.0.0.0","0.0.0.0","172.16.0.1");
    p.add_static_route(r,"203.0.113.0","255.255.255.0","198.51.100.1");
    Simulator sim(p.snapshot());check(ping(sim,a,b) && ping(sim,b,a),"static/default routes failed bidirectional routed ping");
    for(const auto& route:sim.net().devices[r].routes)check(route.prefix.net!=Ipv4Addr::from_dotted("203.0.113.0"),"unreachable static next hop was installed");
    check(!p.configuration_issues(r).empty(),"unresolved static route was not diagnosed");
    p.add_static_route(r,"198.51.100.1","255.255.255.255","172.16.0.2","GigabitEthernet0/1");
    Simulator recursive(p.snapshot());bool resolved=false;
    for(const auto& route:recursive.net().devices[r].routes)if(route.prefix.net==Ipv4Addr::from_dotted("203.0.113.0"))resolved=route.next_hop==Ipv4Addr::from_dotted("172.16.0.2");
    check(resolved,"recursive next hop did not resolve through fully specified static host route");
    // Connected route wins over a conflicting configured static route.
    p.add_static_route(r,"10.1.0.0","255.255.255.0","172.16.0.2");Simulator prefer(p.snapshot());check(ping(prefer,b,a),"static route overrode a connected route");
    auto down=p.configured_port(r,1);down.power="false";p.update_port(r,1,down);Simulator offline(p.snapshot());check(!ping(offline,a,b),"shutdown interface retained usable remote route");
    p.undo();auto rconfig=p.snapshot().devices[r].running_config;auto sconfig=p.snapshot().devices[s].running_config;
    auto strip=[](auto v){v.erase(std::remove_if(v.begin(),v.end(),[](auto& line){return line.rfind("ip route ",0)==0;}),v.end());return v;};
    rconfig=strip(rconfig);sconfig=strip(sconfig);rconfig.push_back("router rip");cli(p,r,rconfig);cli(p,s,sconfig);Simulator one(p.snapshot());check(!ping(one,a,b),"RIP learned through router without RIP enabled");
    sconfig.push_back("router rip");cli(p,s,sconfig);Simulator rip(p.snapshot());check(ping(rip,a,b),"configured simplified RIP no longer converges");
    std::cout<<"PASS explicit static/default routes, missing/unreachable routes, connected preference, shutdown and opt-in RIP\n";
}
static void imported_configuration() {
#ifdef PKT_TEST_SOURCE_DIR
    for(const char* filename:{"enterprise-network.pkt","4 Campus network design.pkt","4 Campus network design2.pkt","ptre_test.pkt","samples/smart-home.pkt"}) {
        auto path=std::filesystem::path(PKT_TEST_SOURCE_DIR)/filename;
        if(!std::filesystem::exists(path)){std::cout<<"SKIP missing fixture: "<<filename<<'\n';continue;}
        NetworkProject p;p.open(path.string());
        SimNetwork net;net.build_from(p.snapshot());bool edited=false;
        bool has_router=std::any_of(net.devices.begin(),net.devices.end(),[](const auto& d){return d.role==Role::Router;});
        for(const auto& d:net.devices) {
            if(d.role!=(has_router?Role::Router:Role::Host))continue;
            for(size_t i=0;i<p.snapshot().devices[d.index].ports.size();++i) {
                if(d.ifaces[i].ip.is_zero())continue;
                auto port=p.configured_port(d.index,int(i));check(port.ip==d.ifaces[i].ip.str(),"imported Properties displayed stale raw port address");
                auto payload=p.document().payload;
                port.ip="203.0.113.1";port.subnet="255.255.255.252";port.dhcp_enabled=false;p.update_port(d.index,int(i),port);
                check(p.document().payload==payload,"editing imported interface changed archived Packet Tracer XML");
                NetworkProject restored;restored.document()=decode_project(encode_project(p.document(),p.name()));
                check(restored.configured_port(d.index,int(i)).ip==port.ip,"imported interface edit did not survive native roundtrip");edited=true;break;
            }
            if(edited)break;
        }
        check(edited,"fixture did not exercise imported interface configuration");
        std::cout<<"PASS edit imported interface and preserve source/roundtrip: "<<filename<<'\n';
    }
#endif
}
static void same_interface_forwarding() {
    NetworkProject p;
    for(auto type:{DeviceTemplate::PC,DeviceTemplate::Switch,DeviceTemplate::Router,DeviceTemplate::Router,DeviceTemplate::PC})p.add_device(type,0,0);
    p.connect(0,0,1,0,CableKind::Straight);p.connect(2,0,1,1,CableKind::Straight);p.connect(3,0,1,2,CableKind::Straight);p.connect(3,1,4,0,CableKind::CrossOver);
    address(p,0,0,"10.1.0.10","255.255.255.0","10.1.0.1");address(p,2,0,"10.1.0.1");address(p,3,0,"10.1.0.2");address(p,3,1,"10.2.0.1");address(p,4,0,"10.2.0.10","255.255.255.0","10.2.0.1");
    p.add_static_route(2,"10.2.0.0","255.255.255.0","10.1.0.2");Simulator sim(p.snapshot());
    check(ping(sim,0,4),"valid forwarding back through the receiving interface was dropped");
    auto device=p.snapshot().devices[3];p.update_device(3,device.name,false,device.ssid,device.running_config);Simulator off(p.snapshot());
    check(!off.net().devices[4].ifaces[0].up && !ping(off,0,4),"peer power-off did not lower carrier");
    std::cout<<"PASS same-interface next-hop forwarding and carrier on peer power-off\n";
}
int main(int argc,char** argv){try{ios_and_forms();static_routing();same_interface_forwarding();imported_configuration();user_network(argc>1?argv[1]:nullptr,argc>2?argv[2]:nullptr);}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
