#include "pkt_reader.h"
#include "pkt_sim.h"
#include <cstdio>
#include <set>
#include <stdexcept>
using namespace pkt;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static Device device(Snapshot& s,const std::string& name,const std::string& kind,int ports,const std::string& port_type="eCopperGigabitEthernet") {
    Device d;d.index=int(s.devices.size());d.name=name;d.kind=kind;d.ref_id=name;
    d.position=std::make_pair(double(d.index%20)*100,double(d.index/20)*100);
    for(int i=0;i<ports;++i){Port p;p.kind=port_type;p.power="true";d.ports.push_back(p);}
    return d;
}
static void cable(Snapshot& s,int a,const std::string& ap,int b,const std::string& bp) {
    Link l;l.index=int(s.links.size());l.source=a;l.target=b;l.recognized=true;l.kind="eCopper";
    l.cable_type="eStraightThrough";l.from_port=ap;l.to_port=bp;
    l.from_ref=s.devices[a].ref_id;l.to_ref=s.devices[b].ref_id;s.links.push_back(l);
}
static void pool(Device& d,int vlan) {
    std::string n=std::to_string(vlan);
    d.running_config.insert(d.running_config.end(),{"ip dhcp pool V"+n," network 10."+n+".0.0 255.255.255.0"," default-router 10."+n+".0.1"});
}
static Snapshot campus(int leaves=16,int per_leaf=16,bool native=false,bool prune=false) {
    Snapshot s;
    auto r=device(s,"Router","Router",1);
    r.running_config={"interface GigabitEthernet0/0"," no ip address"};
    for(int v:{10,20,30,40}) {
        std::string n=std::to_string(v);
        r.running_config.insert(r.running_config.end(),{"interface GigabitEthernet0/0."+n,
            " encapsulation dot1Q "+n+(native && v==10?" native":"")," ip address 10."+n+".0.1 255.255.255.0"});
        pool(r,v);
    }
    s.devices.push_back(r);
    auto core=device(s,"Core","Switch",leaves+2);
    core.running_config={"interface GigabitEthernet0/1"," switchport mode trunk",
        std::string(" switchport trunk native vlan ")+(native?"10":"99"),
        std::string(" switchport trunk allowed vlan ")+(prune?"10,30,40,99":"10,20,30,40,99")};
    for(int i=0;i<leaves+1;++i)core.running_config.insert(core.running_config.end(),{
        "interface GigabitEthernet0/"+std::to_string(i+2)," switchport mode access",
        " switchport access vlan "+std::to_string(10*((i%leaves)%4+1))});
    s.devices.push_back(core);cable(s,0,"GigabitEthernet0/0",1,"GigabitEthernet0/1");
    for(int i=0;i<leaves;++i) {
        auto leaf=device(s,"Leaf"+std::to_string(i),"Switch",per_leaf+2);
        for(int p=1;p<=per_leaf+2;++p)leaf.running_config.insert(leaf.running_config.end(),{
            "interface GigabitEthernet0/"+std::to_string(p)," switchport mode access",
            " switchport access vlan "+std::to_string(10*(i%4+1))});
        s.devices.push_back(leaf);cable(s,1,"GigabitEthernet0/"+std::to_string(i+2),leaf.index,"GigabitEthernet0/1");
    }
    for(int i=0;i<leaves;++i)for(int p=0;p<per_leaf;++p) {
        auto h=device(s,"Host"+std::to_string(i*per_leaf+p),"Pc",1);
        h.ports[0].dhcp_enabled=true;s.devices.push_back(h);
        cable(s,2+i,"GigabitEthernet0/"+std::to_string(p+2),h.index,"GigabitEthernet0");
    }
    // A second uplink must remain standby, not circulate broadcasts forever.
    cable(s,1,"GigabitEthernet0/"+std::to_string(leaves+2),2,"GigabitEthernet0/"+std::to_string(per_leaf+2));
    if(leaves>=8)cable(s,3,"GigabitEthernet0/"+std::to_string(per_leaf+2),7,"GigabitEthernet0/"+std::to_string(per_leaf+2));
    return s;
}
static size_t replies(const Simulator& sim) {
    size_t n=0;for(auto& e:sim.events())if(e.type.rfind("delivered: ICMP echo reply",0)==0)++n;return n;
}
static uint64_t fingerprint(const Simulator& sim) {
    uint64_t h=1469598103934665603ULL;
    for(auto& e:sim.events())for(unsigned char c:std::to_string(e.time)+e.type+e.src+e.dst+e.summary){h^=c;h*=1099511628211ULL;}
    return h;
}
static void large_campus() {
    auto s=campus();Simulator sim(s);uint64_t expected=0;
    for(int run=0;run<2;++run) {
        if(run)sim.reset();
        check(sim.start_dhcp_clients()==256,"not all 256 DHCP clients started");sim.run_for(1000000);
        check(sim.idle(),"broadcasts did not settle with redundant uplinks");
        std::set<uint32_t> addresses;
        for(int i=0;i<256;++i) {
            const auto& d=sim.net().devices[18+i];const auto& p=d.ifaces[0];
            int v=10*((i/16)%4+1);
            check(!p.ip.is_zero() && !d.dhcp_waiting,"client did not obtain a lease");
            check(Ipv4Prefix{Ipv4Addr::from_dotted("10."+std::to_string(v)+".0.0"),24}.contains(p.ip),"DHCP crossed a VLAN boundary");
            check(addresses.insert(p.ip.v).second,"DHCP assigned a duplicate address");
        }
        check(!sim.net().devices[1].ifaces.back().blocked_vlans.empty(),"redundant bridge link was not put in standby");
        check(!sim.net().devices[3].ifaces.back().blocked_vlans.empty(),"three-switch cycle was not blocked");
        for(auto& e:sim.events())check(e.type.rfind("drop:",0)!=0,"valid DHCP startup reported a failure");
        for(int i=0;i<256;++i)check(sim.send_icmp(18+i,18+(i+17)%256)==1,"concurrent routed ping could not start");
        sim.run_for(1000000);check(replies(sim)==256,"not all concurrent cross-VLAN pings completed exactly once");
        check(sim.idle() && sim.events().size()<150000,"traffic failed to settle or amplified without bound");
        auto h=fingerprint(sim);if(!run)expected=h;else check(h==expected,"large network replay is not deterministic");
        std::printf("PASS 274 devices, 256 simultaneous leases, 256 routed pings, standby uplink, %zu events, deterministic replay %d\n",sim.events().size(),run+1);
    }
}
static void native_and_pruned() {
    for(bool prune:{false,true}) {
        auto s=campus(4,2,true,prune);
        s.devices[6].ports[0].mac=s.devices[8].ports[0].mac="02:00:00:00:00:01";
        Simulator sim(s);
        sim.start_dhcp_clients();sim.run_for(1000000);
        bool native_seen=false,tagged_seen=false;
        for(auto& e:sim.events())if(e.from_iface/1000==0 && e.type=="DHCP OFFER") {
            if(e.src.find("0/0.10 ")!=std::string::npos){check(e.pkt.vlan_tag==0,"native VLAN was sent tagged");native_seen=true;}
            if(e.src.find("0/0.30 ")!=std::string::npos){check(e.pkt.vlan_tag==30,"trunk lost 802.1Q tag");tagged_seen=true;}
        }
        std::set<int> learned_vlans;
        for(auto& e:sim.switch_mac_table(1))if(e.mac==MacAddr::from_str("02:00:00:00:00:01"))learned_vlans.insert(e.vlan);
        check(learned_vlans.count(10) && learned_vlans.count(20),"same MAC on different VLANs overwrote the forwarding table");
        check(native_seen && tagged_seen,"native/tagged VLAN paths not exercised");
        for(int i=0;i<8;++i) {
            const auto& d=sim.net().devices[6+i];
            check(d.ifaces[0].ip.is_zero()==(prune && i/2==1),"allowed-VLAN filtering failed");
            check(!d.dhcp_waiting,"pruned client did not time out");
        }
    }
    std::puts("PASS native VLAN 10, tagged VLAN 30, allowed-VLAN pruning and timeout");
}
static void shared_wireless() {
    Snapshot s;auto r=device(s,"DHCP","Router",1);
    r.running_config={"interface GigabitEthernet0/0"," ip address 10.50.0.1 255.255.255.0"};pool(r,50);s.devices.push_back(r);
    auto ap=device(s,"AP","AccessPoint",1);Port radio;radio.kind="eAccessPointWirelessG";ap.ports.push_back(radio);ap.ssid="ScaleLab";
    s.devices.push_back(ap);cable(s,0,"GigabitEthernet0/0",1,"Port 0");
    for(int i=0;i<32;++i){auto h=device(s,"Laptop"+std::to_string(i),"Laptop",1,"eHostWirelessN");h.ssid="ScaleLab";h.ports[0].dhcp_enabled=true;s.devices.push_back(h);}
    Simulator sim(s);check(sim.net().links.size()==33,"AP did not associate every wireless client");
    check(sim.start_dhcp_clients()==32,"wireless clients did not start DHCP");sim.run_for(1000000);
    std::set<uint32_t> ips;for(int i=2;i<34;++i)check(!sim.net().devices[i].ifaces[0].ip.is_zero() && ips.insert(sim.net().devices[i].ifaces[0].ip.v).second,"wireless DHCP failed or reused an address");
    check(sim.send_icmp(2,33)==1,"wireless ping could not start");sim.run_for(1000000);check(replies(sim)==1,"wireless bridging failed");
    std::puts("PASS 32 clients share one AP, unique DHCP leases and wireless ping");
}
static void arp_burst() {
    auto s=campus(4,2);Simulator sim(s);sim.start_dhcp_clients();sim.run_for(1000000);
    size_t first=sim.events().size();
    for(int i=0;i<50;++i)check(sim.send_icmp(6,8)==1,"burst ping could not start");
    sim.run_for(1000000);check(replies(sim)==50,"burst lost or duplicated ping replies");
    int arps=0;for(size_t i=first;i<sim.events().size();++i)
        if(sim.events()[i].type=="ARP request" && sim.events()[i].from_iface/1000==6)++arps;
    check(arps==1,"queued burst sent redundant ARP requests");
    std::puts("PASS 50-packet routed burst shares one ARP lookup and delivers exactly 50 replies");
}
static void saved_fixtures(const char* enterprise,const char* campus_file) {
    auto doc=load(enterprise);Simulator sim(doc.snapshots.at(0));
    sim.start_dhcp_clients();sim.run_for(1000000);
    for(const char* name:{"Sales1","HR1","HR2"}) {
        int i=sim.net().device_by_name(name);check(i>=0,"saved client missing");
        check(sim.net().devices[i].ifaces[0].ip.is_zero() && !sim.net().devices[i].dhcp_waiting,
              "unaddressed enterprise VLAN silently borrowed another VLAN's pool");
    }
    auto campus_doc=load(campus_file);Simulator campus_sim(campus_doc.snapshots.at(0));
    campus_sim.start_dhcp_clients();campus_sim.run_for(1000000);
    for(int i=0;i<9;++i) {
        int h=campus_sim.net().device_by_name("Laptop"+std::to_string(i));
        std::string base=i==6?"192.178.70.0":"192.168."+std::to_string((i+1)*10)+".0";
        check(h>=0 && Ipv4Prefix{Ipv4Addr::from_dotted(base),24}.contains(campus_sim.net().devices[h].ifaces[0].ip),
              "saved campus client received a lease from the wrong department");
    }
    std::puts("PASS saved campus department leases and enterprise VLAN configuration failures");
}
int main(int argc,char** argv){try{large_campus();native_and_pruned();shared_wireless();arp_burst();
    if(argc>2)saved_fixtures(argv[1],argv[2]);
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
