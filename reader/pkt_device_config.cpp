#include "pkt_device_config.h"
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <sstream>

namespace pkt {
namespace {
std::string trim(const std::string& s){auto a=s.find_first_not_of(" \t\r\n");return a==s.npos?"":s.substr(a,s.find_last_not_of(" \t\r\n")-a+1);}
std::string lower(std::string s){for(char& c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
std::vector<std::string> words(const std::string& text){std::istringstream in(text);std::vector<std::string> out;std::string s;while(in>>s)out.push_back(s);return out;}
bool off(const std::string& value){return value=="false" || value=="0";}
std::string label_type(const std::string& name){auto key=interface_key(name);auto n=key.find_first_of("0123456789");return n==key.npos?key:key.substr(0,n);}
bool physical(const std::string& name){auto k=interface_key(name);return k.find('.')==k.npos && (k.rfind("fastethernet",0)==0 || k.rfind("gigabitethernet",0)==0 || k.rfind("tengigabitethernet",0)==0 || k.rfind("ethernet",0)==0 || k.rfind("serial",0)==0 || k.rfind("fortygigabitethernet",0)==0 || k.rfind("hundredgige",0)==0);}
std::string fallback_name(const Device& d,const Port& p,int n,int wired) {
    auto family=device_family(d.kind,d.model);auto type=interface_type(p.kind.empty()?p.module_model:p.kind);
    if(family==DeviceFamily::HomeRouter) {
        if(type=="Wireless")return "Wireless"+std::to_string(n);
        if(type.find("Ethernet")!=std::string::npos)return wired==0?"Internet":(d.kind=="HomeGateway"?"Ethernet ":"GigabitEthernet ")+std::to_string(wired);
    }
    if(type=="3G/4G Cell" && !p.hardware_slots.empty())return type+std::to_string(p.hardware_slots.back());
    if(type=="Console" || type=="RS232")return type+(n?std::to_string(n):type=="Console"?"0":"");
    if(type=="Wireless")return type+std::to_string(n);
    if(family==DeviceFamily::Router || family==DeviceFamily::Firewall) {
        if(p.module_port_index>=0 && (type=="Serial" || type.find("Ethernet")!=std::string::npos)) {
            bool expansion=p.hardware_slots.size()>1 || !p.module_model.empty();
            if(expansion && !p.hardware_slots.empty())return type+"0/"+std::to_string(p.hardware_slots.back())+"/"+std::to_string(p.module_port_index);
            if(type=="Serial")return "Serial0/0/"+std::to_string(p.module_port_index);
            return type+"0/"+std::to_string(p.module_port_index);
        }
        if(type=="Serial")return "Serial0/0/"+std::to_string(n);
        if(type.find("Ethernet")!=std::string::npos)return type+"0/"+std::to_string(n);
    }
    if(family==DeviceFamily::MultilayerSwitch) {
        if(p.hardware_slots.size()>1 && p.module_port_index>=0)return type+"1/"+std::to_string(p.hardware_slots.back())+"/"+std::to_string(p.module_port_index+1);
        return type+"1/0/"+std::to_string(n+1);
    }
    if(family==DeviceFamily::Switch)return type+"0/"+std::to_string(n+1);
    if(family==DeviceFamily::AccessPoint)return "Port "+std::to_string(wired);
    return type+std::to_string(n);
}
void vlan_commands(std::string spec,InterfaceConfig& iface) {
    if(spec=="all" || spec=="none"){iface.allowed_vlans=spec;return;}
    auto parse=[](std::string text){std::set<int> out;std::istringstream in(text);std::string item;while(std::getline(in,item,',')){auto dash=item.find('-');try{int a=std::stoi(item),b=dash==item.npos?a:std::stoi(item.substr(dash+1));for(int n=std::max(1,a);n<=std::min(4094,b);++n)out.insert(n);}catch(...) {}}return out;};
    bool add=spec.rfind("add ",0)==0,remove=spec.rfind("remove ",0)==0,except=spec.rfind("except ",0)==0;
    auto selected=parse(spec.substr(add?4:remove?7:except?7:0));
    std::set<int> values;
    if(add || remove)values=iface.allowed_vlans=="all"?parse("1-4094"):parse(iface.allowed_vlans);
    if(except)values=parse("1-4094");
    if(remove || except)for(int n:selected)values.erase(n);else values.insert(selected.begin(),selected.end());
    if(!add && !remove && !except)values=std::move(selected);
    iface.allowed_vlans.clear();for(auto it=values.begin();it!=values.end();) {int a=*it,b=a;auto next=std::next(it);while(next!=values.end() && *next==b+1){b=*next;++next;}if(!iface.allowed_vlans.empty())iface.allowed_vlans+=",";iface.allowed_vlans+=std::to_string(a);if(b!=a)iface.allowed_vlans+="-"+std::to_string(b);it=next;}
    if(values.empty())iface.allowed_vlans="none";
}
}
DeviceFamily device_family(const std::string& kind,const std::string& model) {
    std::string k=lower(kind),m=lower(model);
    if(k=="wirelessrouter" || k=="wirelessrouternewgeneration" || k=="homegateway")return DeviceFamily::HomeRouter;
    if(k=="router" || k=="routerpt" || k=="isr" || k=="industrialrouter")return DeviceFamily::Router;
    if(k=="multilayerswitch" || k=="layer3switch")return DeviceFamily::MultilayerSwitch;
    if(k=="switch" || k=="switchpt" || k=="industrialswitch" || k=="bridgeswitch")return DeviceFamily::Switch;
    if(k=="accesspoint" || k=="lightweightaccesspoint" || k=="lap" || k=="accesspointpt")return DeviceFamily::AccessPoint;
    if(k=="pc" || k=="laptop" || k=="server" || k=="pda" || k=="tabletpc" || k=="smartphone" || k=="printer" || k=="ipphone" || k=="voipphone" || k=="wirelessenddevice")return DeviceFamily::Host;
    if(k=="hub" || k=="repeater" || k=="bridge")return DeviceFamily::Hub;
    if(k=="cloud" || k=="cloudpt" || k=="wanemulation")return DeviceFamily::Cloud;
    if(k=="cablemodem" || k=="dslmodem" || k=="modem")return DeviceFamily::Modem;
    if(k=="asa" || k=="firewall" || k=="securityappliance" || k=="asafirewall")return DeviceFamily::Firewall;
    if(k=="wirelesslancontroller" || k=="wirelesscontroller" || k=="wlc")return DeviceFamily::Controller;
    if(k=="mcucomponent" || k=="mcu" || k=="sbc" || k=="thing" || k=="iotdevice")return DeviceFamily::IoT;
    if(k=="power distribution device" || k=="powerdistributiondevice")return DeviceFamily::Power;
    // Kind remains authoritative. Model hints are used only for missing kinds.
    if(k.empty() || k=="unknown") {
        if(m.rfind("asa",0)==0)return DeviceFamily::Firewall;
        if(m.rfind("isr",0)==0 || m=="2911" || m=="1941" || m=="2811" || m=="1841" || m=="4331")return DeviceFamily::Router;
        if(m.rfind("2960",0)==0 || m.rfind("2950",0)==0)return DeviceFamily::Switch;
        if(m.rfind("3650",0)==0 || m.rfind("3560",0)==0)return DeviceFamily::MultilayerSwitch;
    }
    return DeviceFamily::Other;
}
const char* family_name(DeviceFamily f){switch(f){case DeviceFamily::Router:return "Router";case DeviceFamily::HomeRouter:return "Home gateway/router";case DeviceFamily::Switch:return "Switch";case DeviceFamily::MultilayerSwitch:return "Multilayer switch";case DeviceFamily::AccessPoint:return "Access point";case DeviceFamily::Host:return "Host";case DeviceFamily::Hub:return "Hub/bridge";case DeviceFamily::Cloud:return "WAN cloud";case DeviceFamily::Modem:return "Modem";case DeviceFamily::Firewall:return "Firewall";case DeviceFamily::Controller:return "Wireless controller";case DeviceFamily::IoT:return "IoT/component";case DeviceFamily::Power:return "Power distribution";default:return "Unmapped device";}}
std::string interface_key(const std::string& name) {
    std::string s;for(unsigned char c:name)if(!std::isspace(c))s+=char(std::tolower(c));
    auto n=s.find_first_of("0123456789");if(n==s.npos)return s;
    auto type=s.substr(0,n);auto suffix=s.substr(n);
    static const std::map<std::string,std::string> aliases={{"gi","gigabitethernet"},{"gig","gigabitethernet"},{"gigabit","gigabitethernet"},{"fa","fastethernet"},{"fast","fastethernet"},{"eth","ethernet"},{"et","ethernet"},{"se","serial"},{"ser","serial"},{"te","tengigabitethernet"},{"ten","tengigabitethernet"},{"fo","fortygigabitethernet"},{"hu","hundredgige"},{"vl","vlan"},{"lo","loopback"},{"po","port-channel"},{"tu","tunnel"}};
    auto it=aliases.find(type);return (it==aliases.end()?type:it->second)+suffix;
}
std::string interface_type(const std::string& type) {
    auto k=lower(type);
    if(k.find("tengig")!=k.npos || k.find("10gig")!=k.npos)return "TenGigabitEthernet";
    if(k.find("fortygig")!=k.npos)return "FortyGigabitEthernet";
    if(k.find("hundredgig")!=k.npos)return "HundredGigE";
    if(k.find("gigabitethernet")!=k.npos)return "GigabitEthernet";
    if(k.find("fastethernet")!=k.npos)return "FastEthernet";
    if(k.find("ethernet")!=k.npos)return "Ethernet";
    if(k.find("serial")!=k.npos)return "Serial";
    if(k.find("wireless")!=k.npos)return "Wireless";
    if(k.find("console")!=k.npos)return "Console";
    if(k.find("rs232")!=k.npos)return "RS232";
    if(k.find("coax")!=k.npos)return "Coaxial";
    if(k.find("cell")!=k.npos || k.find("3g")!=k.npos)return "3G/4G Cell";
    if(k.find("usb")!=k.npos)return "USB";
    return "Port ";
}
void map_device_interfaces(Device& d,std::vector<std::string>& diagnostics) {
    std::map<std::string,std::vector<int>> groups;std::map<std::string,std::vector<std::string>> labels;
    std::set<std::string> seen;
    for(const auto& raw:d.running_config){auto line=trim(raw);if(line.rfind("interface ",0)==0){auto name=trim(line.substr(10));if(physical(name) && seen.insert(interface_key(name)).second)labels[label_type(name)].push_back(name);}}
    std::map<std::string,int> counters;int wired=0;
    for(size_t i=0;i<d.ports.size();++i) {
        auto& p=d.ports[i];auto type=interface_type(p.kind.empty()?p.module_model:p.kind);int n=counters[type]++;
        if(p.name.empty()){p.name=fallback_name(d,p,n,wired);p.name_source="hardware fallback";}
        else if(p.name_source.empty())p.name_source="saved name";
        if(type.find("Ethernet")!=type.npos)++wired;
        groups[label_type(type+"0")].push_back(int(i));
    }
    for(auto& [type,indices]:groups) {
        auto it=labels.find(type);if(it==labels.end())continue;
        const auto& names=it->second;
        std::set<std::string> declared;for(const auto& name:names)declared.insert(interface_key(name));
        std::set<std::string> used;
        for(int index:indices)if(d.ports[index].name_source!="hardware fallback")used.insert(interface_key(d.ports[index].name));
        for(int index:indices) {
            auto& port=d.ports[index];auto key=interface_key(port.name);
            if(port.name_source=="hardware fallback" && declared.count(key) && !used.count(key)) {
                for(const auto& name:names)if(interface_key(name)==key)port.name=name;
                port.name_source="IOS + hardware slot";used.insert(key);
            }
        }
        if(names.size()==indices.size()) {
            std::vector<std::string> remaining;for(const auto& name:names)if(!used.count(interface_key(name)))remaining.push_back(name);
            size_t next=0;for(int index:indices){auto& port=d.ports[index];if(port.name_source=="hardware fallback" && next<remaining.size()){port.name=remaining[next++];port.name_source="IOS hardware order";}}
        } else diagnostics.push_back(d.name+": incomplete "+type+" interface list; unmatched hardware names use a fallback.");
    }
    if(device_family(d.kind,d.model)==DeviceFamily::Other)diagnostics.push_back(d.name+": unmapped device kind '"+d.kind+"' / model '"+d.model+"'; saved hardware and configuration are retained.");
}
void reconcile_cable_interfaces(Snapshot& s) {
    for(const auto& l:s.links)for(auto end:{std::pair<int,std::string>{l.source,l.from_port},{l.target,l.to_port}}) {
        if(end.first<0 || end.first>=int(s.devices.size()) || end.second.empty())continue;
        auto& d=s.devices[end.first];bool found=false;
        for(auto& p:d.ports)if(interface_key(p.name)==interface_key(end.second)){if(p.name_source=="hardware fallback")p.name_source="cable name match";p.name=end.second;found=true;break;}
        if(found)continue;
        std::vector<int> candidates;
        for(size_t i=0;i<d.ports.size();++i)if(d.ports[i].name_source=="hardware fallback" && label_type(d.ports[i].name)==label_type(end.second))candidates.push_back(int(i));
        if(candidates.size()==1){auto& p=d.ports[candidates[0]];p.name=end.second;p.name_source="unique cable/type match";}
        else s.import_diagnostics.push_back(d.name+": cable interface '"+end.second+"' cannot be matched unambiguously to saved hardware; no arbitrary MAC/port assignment was made.");
    }
}

void restore_saved_dhcp_leases(Snapshot& s) {
    auto mac_key=[](const std::string& mac){std::string key;for(unsigned char c:mac)if(std::isxdigit(c))key+=char(std::tolower(c));return key.size()==12?key:std::string();};
    struct Lease { DhcpLeaseConfig value; std::string server; };
    std::map<std::string,std::vector<Lease>> saved;
    for(const auto& d:s.devices)for(const auto& lease:d.dhcp_leases) {
        auto key=mac_key(lease.mac);if(!key.empty() && !lease.ip.empty() && lease.ip!="0.0.0.0")saved[key].push_back({lease,d.ref_id});
    }
    for(auto& d:s.devices)for(auto& p:d.ports) {
        if(!p.dhcp_enabled || (!p.ip.empty() && p.ip!="0.0.0.0"))continue;
        auto key=mac_key(p.mac.empty()?p.bia:p.mac);auto found=saved.find(key);if(found==saved.end())continue;
        const auto& candidates=found->second;const auto& first=candidates[0];bool unique=true;
        for(const auto& candidate:candidates)if(candidate.value.ip!=first.value.ip || candidate.value.mask!=first.value.mask)unique=false;
        if(!unique){s.import_diagnostics.push_back(d.name+": conflicting saved DHCP leases; no address selected.");continue;}
        p.lease_ip=first.value.ip;p.lease_mask=first.value.mask;p.lease_gateway=first.value.gateway;p.lease_dns=first.value.dns;p.lease_server=first.server;
    }
}

DeviceConfiguration device_configuration(const Device& source) {
    Device mapped=source;std::vector<std::string> mapping_diagnostics;
    if(std::any_of(mapped.ports.begin(),mapped.ports.end(),[](const Port& p){return p.name.empty();}))map_device_interfaces(mapped,mapping_diagnostics);
    const auto& d=mapped;
    DeviceConfiguration result;result.diagnostics=std::move(mapping_diagnostics);result.family=device_family(d.kind,d.model);result.vlans=d.vlans;
    std::map<std::string,int> lookup;
    for(size_t i=0;i<d.ports.size();++i) {
        const auto& p=d.ports[i];InterfaceConfig v;v.name=p.name;v.name_source=p.name_source;v.source_path=p.source_path;v.kind=p.kind;v.port_index=int(i);
        v.enabled=!off(p.power);v.dhcp=p.dhcp_enabled;v.mac=p.mac.empty()?p.bia:p.mac;v.mac_source=p.mac.empty()?(p.bia.empty()?"not saved":"burned-in address"):"saved port";v.bia=p.bia;v.description=p.description;
        v.gateway=p.gateway.empty()?d.gateway:p.gateway;v.dns=p.dns.empty()?d.dns:p.dns;
        if(result.family==DeviceFamily::Switch || result.family==DeviceFamily::MultilayerSwitch)v.switchport_mode="default";
        v.ipv6_addresses=p.ipv6_addresses;v.ipv6_link_local=p.ipv6_link_local;
        if(!p.ip.empty() && p.ip!="0.0.0.0"){v.addresses.push_back({p.ip,p.subnet,false});v.ipv4_source="saved port";}
        if(v.addresses.empty() && p.dhcp_enabled && !p.lease_ip.empty()) {
            v.addresses.push_back({p.lease_ip,p.lease_mask,false});v.saved_lease=true;v.ipv4_source="saved DHCP lease";
            v.gateway=p.lease_gateway;v.dns=p.lease_dns;
        }
        if(result.family==DeviceFamily::HomeRouter) {
            auto ip=i==0?d.internet_ip:d.lan_ip;auto mask=i==0?d.internet_subnet:d.lan_subnet;
            if(!ip.empty()){v.addresses.clear();if(ip!="0.0.0.0")v.addresses.push_back({ip,mask,false});v.ipv4_source=i==0?"saved WAN settings":"saved LAN settings";}
            if(i==0)v.gateway=d.internet_gateway;
        }
        lookup[interface_key(v.name)]=int(result.interfaces.size());result.interfaces.push_back(std::move(v));
    }
    int current=-1;std::vector<int> current_vlans;
    auto vlan=[&](int id)->VlanConfig&{for(auto& v:result.vlans)if(v.id==id)return v;result.vlans.push_back({id,"VLAN"+std::to_string(id),"IOS",false});return result.vlans.back();};
    for(const auto& raw:d.running_config) {
        auto s=trim(raw);if(s.empty())continue;
        if(s=="!" || s=="exit" || s=="end"){current=-1;current_vlans.clear();continue;}
        if(s.rfind("interface range ",0)==0){current=-1;current_vlans.clear();result.diagnostics.push_back("Interface range commands retained as text; expanded running-config interface stanzas are preferred.");continue;}
        if(s.rfind("interface ",0)==0) {
            auto name=trim(s.substr(10));auto key=interface_key(name);auto it=lookup.find(key);
            if(it==lookup.end()){InterfaceConfig v;v.name=name;v.name_source="IOS logical interface";v.mac=d.base_mac;v.mac_source=d.base_mac.empty()?"not saved":"device base address";lookup[key]=int(result.interfaces.size());result.interfaces.push_back(std::move(v));}
            current=lookup[key];current_vlans.clear();continue;
        }
        if(s.rfind("vlan ",0)==0) {
            current=-1;current_vlans.clear();std::string spec=s.substr(5);InterfaceConfig temp;vlan_commands(spec,temp);std::istringstream in(temp.allowed_vlans);std::string item;
            while(std::getline(in,item,',')){try{auto dash=item.find('-');int a=std::stoi(item),b=dash==item.npos?a:std::stoi(item.substr(dash+1));for(int id=a;id<=b && id<=4094;++id){vlan(id);current_vlans.push_back(id);}}catch(...) {}}
            continue;
        }
        bool global=s.rfind("router ",0)==0 || s.rfind("ip route ",0)==0 || s.rfind("ip dhcp ",0)==0 || s.rfind("line ",0)==0 || s.rfind("hostname ",0)==0;
        if(global){current=-1;current_vlans.clear();continue;}
        if(!current_vlans.empty()) {if(s.rfind("name ",0)==0)for(int id:current_vlans)vlan(id).name=s.substr(5);if(s=="remote-span")for(int id:current_vlans)vlan(id).rspan=true;continue;}
        if(current<0)continue;
        auto& v=result.interfaces[current];v.commands.push_back(raw);auto w=words(s);
        if(s=="shutdown" || s=="no shutdown")v.enabled=s!="shutdown";
        else if(s.rfind("description ",0)==0)v.description=s.substr(12);
        else if(s.rfind("mac-address ",0)==0 && w.size()==2){v.mac=w[1];v.mac_source="IOS override";}
        else if(s=="no mac-address"){if(v.port_index>=0){const auto& p=d.ports[v.port_index];v.mac=p.bia.empty()?p.mac:p.bia;v.mac_source="burned-in address";}else {v.mac=d.base_mac;v.mac_source="device base address";}}
        else if(s=="no ip address"){v.addresses.clear();v.dhcp=false;v.saved_lease=false;v.ipv4_source="IOS (unassigned)";}
        else if(s=="ip address dhcp"){if(!v.saved_lease)v.addresses.clear();v.dhcp=true;}
        else if(w.size()>=4 && w[0]=="ip" && w[1]=="address") {
            bool secondary=std::find(w.begin()+4,w.end(),"secondary")!=w.end();
            v.addresses.erase(std::remove_if(v.addresses.begin(),v.addresses.end(),[&](const InterfaceAddress& a){return secondary?a.address==w[2]:!a.secondary;}),v.addresses.end());
            v.addresses.push_back({w[2],w[3],secondary});v.dhcp=false;v.saved_lease=false;v.ipv4_source="IOS configuration";
        }
        else if(w.size()>=3 && w[0]=="ipv6" && w[1]=="address") {
            if(std::find(w.begin()+3,w.end(),"link-local")!=w.end())v.ipv6_link_local=w[2];
            else if(std::find(v.ipv6_addresses.begin(),v.ipv6_addresses.end(),w[2])==v.ipv6_addresses.end())v.ipv6_addresses.push_back(w[2]);
        }
        else if(s=="no switchport")v.switchport_mode="routed";
        else if(s=="switchport")v.switchport_mode="access";
        else if(s.rfind("switchport mode ",0)==0)v.switchport_mode=s.substr(16);
        else if(w.size()==4 && w[0]=="switchport" && w[2]=="vlan") {try{int id=std::stoi(w[3]);if(w[1]=="access")v.access_vlan=id;else if(w[1]=="voice")v.voice_vlan=id;}catch(...) {}}
        else if(s.rfind("switchport trunk native vlan ",0)==0){try{v.native_vlan=std::stoi(s.substr(29));}catch(...) {}}
        else if(s.rfind("switchport trunk allowed vlan ",0)==0)vlan_commands(s.substr(30),v);
        else if(w.size()>=3 && w[0]=="encapsulation" && lower(w[1])=="dot1q"){try{v.encapsulation_vlan=std::stoi(w[2]);v.encapsulation_native=w.size()>3 && w[3]=="native";}catch(...) {}}
    }
    for(auto& v:result.interfaces) {
        auto dot=v.name.find('.');if(dot!=v.name.npos){auto it=lookup.find(interface_key(v.name.substr(0,dot)));if(it!=lookup.end()) {
            const auto& parent=result.interfaces[it->second];v.parent_port=parent.port_index;
            if(v.mac_source=="device base address" || v.mac_source=="not saved"){v.mac=parent.mac;v.bia=parent.bia;v.mac_source=parent.mac.empty()?"not saved":"parent interface";}
        }}
        std::stable_sort(v.addresses.begin(),v.addresses.end(),[](auto& a,auto& b){return !a.secondary && b.secondary;});
    }
    return result;
}
}
