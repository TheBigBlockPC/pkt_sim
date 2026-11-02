#include "pkt_device_config.h"
#include "pkt_project.h"
#include "pkt_sim.h"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace pkt;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static const InterfaceConfig& iface(const DeviceConfiguration& c,const std::string& name){for(const auto& i:c.interfaces)if(interface_key(i.name)==interface_key(name))return i;throw std::runtime_error("missing interface "+name);}
static void variants() {
    const std::string xml=R"(<PACKETTRACER5><NETWORK><DEVICES>
    <DEVICE><ENGINE><TYPE model="3650-24PS">MultiLayerSwitch</TYPE><NAME>Distribution</NAME><POWER>true</POWER><SAVE_REF_ID>s</SAVE_REF_ID><BUILD_IN_ADDR>0011.2233.4400</BUILD_IN_ADDR>
    <MODULE><SLOT><MODULE><MODEL>built-in</MODEL>
    <PORT><TYPE>eCopperGigabitEthernet</TYPE><MACADDRESS>0011.2233.4401</MACADDRESS><BIA>0011.2233.4401</BIA></PORT>
    <PORT><TYPE>eCopperGigabitEthernet</TYPE><MACADDRESS>0011.2233.4402</MACADDRESS><BIA>0011.2233.4402</BIA></PORT>
    </MODULE></SLOT><SLOT><MODULE><MODEL>uplink</MODEL>
    <PORT><TYPE>eFiberGigabitEthernet</TYPE><MACADDRESS>00aa.bbcc.dd01</MACADDRESS><BIA>00aa.bbcc.dd01</BIA></PORT></MODULE></SLOT></MODULE>
    <DHCP_SERVER><ENABLED>0</ENABLED><POOLS><POOL><NETWORK>10.9.0.0</NETWORK><MASK>255.255.255.0</MASK><START_IP>10.9.0.100</START_IP><END_IP>10.9.0.110</END_IP><DEFAULT_ROUTER>10.9.0.1</DEFAULT_ROUTER></POOL></POOLS></DHCP_SERVER>
    <VLANS><VLAN number="1" name="default"/><VLAN number="10" name="Sales Floor"/><VLAN number="99" name="Native" rspan="1"/></VLANS>
    <RUNNINGCONFIG><LINE>hostname Distribution</LINE><LINE>!</LINE>
    <LINE>interface GigabitEthernet1/0/1</LINE><LINE> switchport mode access</LINE><LINE> switchport access vlan 10</LINE><LINE> switchport voice vlan 20</LINE><LINE>!</LINE>
    <LINE>interface GigabitEthernet1/0/2</LINE><LINE> no switchport</LINE><LINE> ip address 10.0.0.1 255.255.255.0</LINE><LINE> ip address 192.0.2.1 255.255.255.0 secondary</LINE><LINE> mac-address 00ff.eedd.ccbb</LINE><LINE> ipv6 address 2001:db8::1/64</LINE><LINE> ipv6 address fe80::1 link-local</LINE><LINE> description production uplink</LINE><LINE>!</LINE>
    <LINE>interface GigabitEthernet1/1/1</LINE><LINE> switchport mode trunk</LINE><LINE> switchport trunk native vlan 99</LINE><LINE> switchport trunk allowed vlan 10,20</LINE><LINE> switchport trunk allowed vlan add 30</LINE><LINE> switchport trunk allowed vlan remove 20</LINE><LINE>!</LINE>
    <LINE>interface Vlan10</LINE><LINE> ip address 10.10.0.1 255.255.255.0</LINE><LINE> shutdown</LINE><LINE>!</LINE>
    <LINE>interface Loopback0</LINE><LINE> ip address 172.16.0.1 255.255.255.255</LINE><LINE>!</LINE>
    <LINE>vlan 30</LINE><LINE> name Research Lab</LINE><LINE>!</LINE><LINE>unsupported future command preserved</LINE>
    </RUNNINGCONFIG><STARTUPCONFIG><LINE>hostname Earlier-Startup</LINE><LINE>! startup differs from running</LINE></STARTUPCONFIG></ENGINE></DEVICE>
    <DEVICE><ENGINE><TYPE model="Future appliance">UnlistedVendorKind</TYPE><NAME>Future</NAME><SAVE_REF_ID>u</SAVE_REF_ID><DNS_CLIENT><SERVER_IP>9.9.9.9</SERVER_IP></DNS_CLIENT><GATEWAY>192.168.8.1</GATEWAY><MODULE><PORT><NAME>TenGigabitEthernet2/0/8</NAME><TYPE>eFiberTenGigabitEthernet</TYPE><IP>192.168.8.8</IP><SUBNET>255.255.255.0</SUBNET><BIA>00ab.cdef.1234</BIA><IPV6_LINK_LOCAL>fe80::8</IPV6_LINK_LOCAL><IPV6_ADDRESSES><ADDRESS><ADDRESS>2001:db8:8::8</ADDRESS><PREFIX_LENGTH>64</PREFIX_LENGTH></ADDRESS></IPV6_ADDRESSES></PORT></MODULE><RUNNINGCONFIG><LINE>future option retained</LINE></RUNNINGCONFIG></ENGINE></DEVICE>
    </DEVICES></NETWORK></PACKETTRACER5>)";
    auto doc=decode(std::vector<uint8_t>(xml.begin(),xml.end()));const auto& s=doc.snapshots[0];const auto& d=s.devices[0];auto c=device_configuration(d);
    check(d.ports[2].name=="GigabitEthernet1/1/1" && d.ports[2].module_model=="uplink","uplink was flattened into the wrong switch bank");
    check(iface(c,"Gi1/0/1").access_vlan==10 && iface(c,"Gi1/0/1").voice_vlan==20,"access/voice VLAN lost");
    const auto& uplink=iface(c,"Gi1/1/1");check(uplink.switchport_mode=="trunk" && uplink.native_vlan==99 && uplink.allowed_vlans=="10,30","trunk/native/allowed VLAN lost");
    const auto& routed=iface(c,"Gi1/0/2");check(routed.addresses.size()==2 && routed.addresses[0].address=="10.0.0.1" && routed.addresses[1].secondary,"secondary IPv4 replaced the primary");
    check(routed.mac=="00ff.eedd.ccbb" && routed.bia=="0011.2233.4402" && routed.mac_source=="IOS override","MAC override and BIA were conflated");
    check(routed.ipv6_addresses.size()==1 && routed.ipv6_link_local=="fe80::1","IOS IPv6 addresses lost");
    check(iface(c,"Vl10").addresses[0].address=="10.10.0.1" && !iface(c,"Vl10").enabled && iface(c,"Lo0").addresses[0].mask=="255.255.255.255","SVI/loopback/admin settings lost");
    bool db=false,ios=false;for(const auto& v:c.vlans){if(v.id==10)db=v.name=="Sales Floor";if(v.id==30)ios=v.name=="Research Lab";}check(db && ios,"separate VLAN database/IOS names lost");
    const auto& future=s.devices[1];auto f=device_configuration(future);check(f.family==DeviceFamily::Other && f.interfaces[0].dns=="9.9.9.9" && f.interfaces[0].mac=="00ab.cdef.1234","unknown hardware or DNS/BIA fallback discarded");
    check(f.interfaces[0].ipv6_addresses==std::vector<std::string>{"2001:db8:8::8/64"},"saved hardware IPv6 address lost");
    check(!s.import_diagnostics.empty(),"unmapped family not disclosed");
    check(d.dhcp_server_enabled==false && d.dhcp_pools.size()==1,"disabled DHCP pool settings were discarded");
    Snapshot ambiguous=s;Link link;link.source=0;link.target=1;link.from_port="GigabitEthernet9/9";link.to_port="TenGigabitEthernet2/0/8";link.recognized=true;link.kind="eFiber";ambiguous.links.push_back(link);SimNetwork unresolved;unresolved.build_from(ambiguous);check(unresolved.links.empty(),"unmatched cable was assigned an arbitrary saved port/MAC");
    Simulator sim(s);check(!sim.net().devices[0].dhcp_server,"disabled DHCP server started serving its preserved pools");check(sim.net().devices[0].ifaces[1].ip.str()=="10.0.0.1" && sim.net().devices[0].ifaces[1].mac==MacAddr::from_str(routed.mac),"runtime changed primary IP/MAC");
    check(sim.net().devices[0].ifaces[2].mac==MacAddr::from_str(d.ports[2].mac),"uplink was assigned another port's MAC");
    auto encoded=encode_project(doc,"fidelity");auto restored=decode_project(encoded);check(encode_project(restored,"fidelity")==encoded && restored.payload==doc.payload,"native roundtrip changed saved config/metadata/source");
    check(restored.snapshots[0].devices[0].startup_config==d.startup_config && d.startup_config!=d.running_config,"startup/running config were conflated");
    NetworkProject project;project.document()=restored;auto port=project.configured_port(0,1);port.mac="0010.2030.4050";project.update_port(0,1,port);auto after=device_configuration(project.snapshot().devices[0]);check(after.interfaces[1].mac==port.mac,"MAC form edit lost to stale IOS override");check(after.interfaces[1].addresses.size()==2,"MAC edit removed an unrelated secondary IP address");
    std::cout<<"PASS saved IP/MAC/BIA, primary/secondary/IPv6, access/voice/native/trunk VLANs, SVI/loopback, unknown hardware, startup and native roundtrip\n";
}
static void expansion_cards() {
    // XML traverses removable hardware before built-in ports; IOS lists the
    // built-in ports first. A global ordinal would swap their MAC addresses.
    std::string xml=R"(<PACKETTRACER5><NETWORK><DEVICES><DEVICE><ENGINE><TYPE model="2911">Router</TYPE><NAME>Modular</NAME><SAVE_REF_ID>r</SAVE_REF_ID><MODULE><SLOT><MODULE><MODEL>HWIC-4ESW</MODEL><PORT><TYPE>eCopperFastEthernet</TYPE><MACADDRESS>0001.0000.0001</MACADDRESS></PORT><PORT><TYPE>eCopperFastEthernet</TYPE><MACADDRESS>0001.0000.0002</MACADDRESS></PORT></MODULE></SLOT><PORT><TYPE>eCopperFastEthernet</TYPE><MACADDRESS>0002.0000.0001</MACADDRESS></PORT><PORT><TYPE>eCopperFastEthernet</TYPE><MACADDRESS>0002.0000.0002</MACADDRESS></PORT></MODULE><RUNNINGCONFIG><LINE>interface FastEthernet0/0</LINE><LINE>!</LINE><LINE>interface FastEthernet0/1</LINE><LINE>!</LINE><LINE>interface FastEthernet0/0/0</LINE><LINE>!</LINE><LINE>interface FastEthernet0/0/1</LINE></RUNNINGCONFIG></ENGINE></DEVICE></DEVICES></NETWORK></PACKETTRACER5>)";
    auto doc=decode(std::vector<uint8_t>(xml.begin(),xml.end()));const auto& d=doc.snapshots[0].devices[0];
    check(d.ports[0].name=="FastEthernet0/0/0" && d.ports[2].name=="FastEthernet0/0","modular router port/MAC identity followed global traversal order");
    std::cout<<"PASS expansion-card versus built-in interface/MAC mapping\n";
}
static void fixture(const std::string& path) {
    if(!std::filesystem::exists(path)){std::cout<<"SKIP missing fixture: "<<path<<'\n';return;}
    auto doc=load(path);for(const auto& s:doc.snapshots) {
        SimNetwork net;net.build_from(s);size_t leases=0,restored_leases=0;
        for(const auto& d:s.devices) {
            leases+=d.dhcp_leases.size();
            auto c=device_configuration(d);check(c.interfaces.size()>=d.ports.size(),"import lost hardware ports");
            for(size_t i=0;i<d.ports.size();++i) {
                if(!d.ports[i].lease_ip.empty()){++restored_leases;check(c.interfaces[i].saved_lease && c.interfaces[i].addresses[0].address==d.ports[i].lease_ip && net.devices[d.index].ifaces[i].ip.str()==d.ports[i].lease_ip,"recorded DHCP address was replaced");}
                auto expected=MacAddr::from_str(c.interfaces[i].mac);
                if(!expected.is_zero())check(net.devices[d.index].ifaces[i].mac==expected,"saved MAC changed during simulation build");
            }
            if(d.kind=="MultiLayerSwitch" && d.model=="3650-24PS")check(d.ports.at(24).name=="GigabitEthernet1/1/1" && d.ports.at(27).name=="GigabitEthernet1/1/4","3650 uplink mapping regression");
        }
        if(leases)check(restored_leases>0,"saved DHCP leases were not associated with client MACs");
    }
    auto encoded=encode_project(doc,"fixture");check(encode_project(decode_project(encoded),"fixture")==encoded,"real PKT native metadata roundtrip changed");
    std::cout<<"PASS real PKT interface/MAC/native roundtrip: "<<path<<'\n';
}
int main(int argc,char** argv){try{variants();expansion_cards();if(argc>1)for(const char* name:{"enterprise-network.pkt","4 Campus network design.pkt","4 Campus network design2.pkt","ptre_test.pkt","samples/smart-home.pkt"})fixture(std::string(argv[1])+"/"+name);}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
