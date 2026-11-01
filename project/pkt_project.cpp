#include "pkt_project.h"
#include "pkt_sim.h"
#include "pkt_device_config.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unistd.h>

namespace pkt {
namespace {
void require(bool ok,const std::string& why){if(!ok)throw std::runtime_error(why);}
std::string lower(std::string s){for(char& c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
void ipv4(const std::string& v){in_addr address{};require(v.empty() || inet_pton(AF_INET,v.c_str(),&address)==1,"Invalid IPv4 address: "+v);}
std::string read_file(const std::filesystem::path& path,size_t limit=512ull*1024*1024) {
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    require(bool(file),"Cannot open "+path.string());auto size=file.tellg();
    require(size>=0 && uint64_t(size)<=limit,"File exceeds size limit");
    std::string text(size_t(size),'\0');file.seekg(0);
    require(text.empty() || bool(file.read(text.data(),text.size())),"Could not read "+path.string());return text;
}
void embed_references(Document& doc,const std::string& source) {
    auto base=source.empty()?std::filesystem::current_path():std::filesystem::absolute(source).parent_path();
    for(auto& s:doc.snapshots) {
        std::set<std::string> existing;for(auto& im:s.images)existing.insert(im.path);
        auto image=[&](const std::string& path){
            if(path.empty() || existing.count(path))return;
            std::string normalized=path;std::replace(normalized.begin(),normalized.end(),'\\','/');
            for(auto file:{base/normalized,base/std::filesystem::path(normalized).filename()}) {
                std::error_code ec;if(!std::filesystem::is_regular_file(file,ec))continue;
                auto bytes=read_file(file,32*1024*1024);
                if(bytes.compare(0,4,"\x89PNG",4)!=0 && !(bytes.size()>2 && uint8_t(bytes[0])==255 && uint8_t(bytes[1])==216))continue;
                s.images.push_back({path,std::vector<uint8_t>(bytes.begin(),bytes.end())});existing.insert(path);return;
            }
        };
        image(s.logical_background);for(auto& c:s.clusters)image(c.background);
        for(auto& n:s.physical.nodes)image(n.background);
        for(auto& d:s.devices){image(d.logical_icon);image(d.physical_icon);}
    }
}
void atomic_write(const std::filesystem::path& path,const std::string& bytes) {
    std::string pattern=path.string()+".tmp.XXXXXX";std::vector<char> temp(pattern.begin(),pattern.end());temp.push_back(0);
    int fd=mkstemp(temp.data());require(fd>=0,"Cannot create project file: "+std::string(std::strerror(errno)));
    try {
        size_t offset=0;
        while(offset<bytes.size()) {ssize_t n=::write(fd,bytes.data()+offset,bytes.size()-offset);if(n<0 && errno==EINTR)continue;require(n>0,"Could not write project");offset+=size_t(n);}
        require(::fsync(fd)==0,"Could not flush project to disk");
        int result=::close(fd);fd=-1;require(result==0,"Could not close project file");
        std::filesystem::rename(temp.data(),path);
    }catch(...){if(fd>=0)::close(fd);std::error_code ec;std::filesystem::remove(temp.data(),ec);throw;}
}
Port port(std::string name,std::string kind){Port p;p.name=std::move(name);p.kind=std::move(kind);p.power="true";return p;}
bool copper(const Port& p){return p.kind.find("Copper")!=std::string::npos;}
bool fiber(const Port& p){return p.kind.find("Fiber")!=std::string::npos;}
bool serial(const Port& p){return p.kind.find("Serial")!=std::string::npos;}
void reindex(Snapshot& s) {
    for(size_t i=0;i<s.devices.size();++i)s.devices[i].index=int(i);
    for(size_t i=0;i<s.links.size();++i)s.links[i].index=int(i);
    for(auto& n:s.physical.nodes)n.device_indices.clear();
    for(size_t i=0;i<s.physical.placements.size();++i){auto& p=s.physical.placements[i];p.device_index=int(i);if(p.node_index>=0)s.physical.nodes[p.node_index].device_indices.push_back(int(i));}
}
}
const char* device_template_name(DeviceTemplate t){switch(t){case DeviceTemplate::PC:return "PC";case DeviceTemplate::Laptop:return "Laptop";case DeviceTemplate::Server:return "Server";case DeviceTemplate::Switch:return "Switch";case DeviceTemplate::Router:return "Router";case DeviceTemplate::AccessPoint:return "Access point";}return "Device";}
const char* cable_name(CableKind t){switch(t){case CableKind::Straight:return "Copper straight-through";case CableKind::CrossOver:return "Copper crossover";case CableKind::Fiber:return "Fiber";case CableKind::SerialDCE:return "Serial DCE";case CableKind::SerialDTE:return "Serial DTE";case CableKind::Console:return "Console";}return "Cable";}
NetworkProject::NetworkProject(){create();}
void NetworkProject::create(const std::string& name) {
    document_={};document_.profile="native";document_.root_tag="NETSIM";document_.version="1";
    Snapshot s;s.role="Network";s.version="1";LogicalCluster root;root.id="root";root.name="Logical workspace";s.clusters.push_back(root);
    PhysicalNode room;room.name="Lab";room.kind="3";room.uuid="native:lab";room.uuid_path={room.uuid};s.physical.nodes.push_back(room);s.physical.roots={0};
    document_.snapshots.push_back(std::move(s));name_=name;path_.clear();asset_source_.clear();package_files_.clear();undo_.clear();redo_.clear();dirty_=false;++revision_;++simulation_revision_;
}
void NetworkProject::open(const std::string& path) {
    auto text=read_file(path);Document next;ProjectFiles files;std::string name=std::filesystem::path(path).stem().string();
    auto ext=lower(std::filesystem::path(path).extension().string());
    if(ext==".ptre" || text.compare(0,4,"PK\003\004")==0)next=decode_ptre(text,&name,&files);
    else if(ext==".netsim" || text.substr(0,1024).find("<NETSIM")!=std::string::npos)next=decode_project(text,&name);
    else next=pkt::decode(std::vector<uint8_t>(text.begin(),text.end()),path);
    require(!next.snapshots.empty(),"File contains no network");
    document_=std::move(next);package_files_=std::move(files);name_=name;path_=std::filesystem::absolute(path).string();asset_source_=path_;undo_.clear();redo_.clear();dirty_=false;++revision_;++simulation_revision_;
}
void NetworkProject::save(const std::string& path) {
    auto file=std::filesystem::absolute(path);
    auto ext=lower(file.extension().string());
    require(ext==".netsim" || ext==".ptre","Save native projects with the .ptre or .netsim extension; PKT import files cannot be overwritten");
    Document portable=document_;embed_references(portable,asset_source_);
    std::string title=name_=="Untitled network"?file.stem().string():name_;
    atomic_write(file,ext==".ptre"?encode_ptre(portable,title,package_files_):encode_project(portable,title));name_=title;path_=file.string();dirty_=false;
}
void NetworkProject::checkpoint(){undo_.push_back(snapshot());if(undo_.size()>24)undo_.erase(undo_.begin());redo_.clear();}
void NetworkProject::changed(bool simulation){dirty_=true;++revision_;if(simulation)++simulation_revision_;}
void NetworkProject::undo(){if(undo_.empty())return;redo_.push_back(snapshot());document_.snapshots[0]=std::move(undo_.back());undo_.pop_back();changed();}
void NetworkProject::redo(){if(redo_.empty())return;undo_.push_back(snapshot());document_.snapshots[0]=std::move(redo_.back());redo_.pop_back();changed();}
int NetworkProject::add_device(DeviceTemplate t,double x,double y,const std::string& cluster,int container) {
    require(std::isfinite(x) && std::isfinite(y),"Invalid device position");checkpoint();auto& s=document_.snapshots[0];
    Device d;d.index=int(s.devices.size());d.kind=device_template_name(t);if(t==DeviceTemplate::PC)d.kind="Pc";if(t==DeviceTemplate::AccessPoint)d.kind="AccessPoint";
    d.model="Generic "+std::string(device_template_name(t));d.power="true";d.position={{x,y}};d.physical_position=d.position;d.cluster=cluster;
    int id=1;while(std::any_of(s.devices.begin(),s.devices.end(),[&](const Device& v){return v.ref_id=="native:"+std::to_string(id);})){++id;}
    d.ref_id="native:"+std::to_string(id);d.name=std::string(device_template_name(t))+std::to_string(id);
    while(std::any_of(s.devices.begin(),s.devices.end(),[&](const Device& v){return v.name==d.name;}))d.name+="_";
    if(t==DeviceTemplate::Switch){for(int i=1;i<=8;++i)d.ports.push_back(port("GigabitEthernet0/"+std::to_string(i),"eCopperGigabitEthernet"));for(int i=9;i<=10;++i)d.ports.push_back(port("GigabitEthernet0/"+std::to_string(i),"eFiberGigabitEthernet"));}
    else if(t==DeviceTemplate::Router){for(int i=0;i<2;++i)d.ports.push_back(port("GigabitEthernet0/"+std::to_string(i),"eCopperGigabitEthernet"));d.ports.push_back(port("GigabitEthernet0/2","eFiberGigabitEthernet"));for(int i=0;i<2;++i)d.ports.push_back(port("Serial0/0/"+std::to_string(i),"eSerial"));}
    else if(t==DeviceTemplate::AccessPoint){d.ports.push_back(port("Port 0","eCopperGigabitEthernet"));d.ports.push_back(port("Wireless0","eAccessPointWirelessG"));d.ssid="Lab";}
    else {d.ports.push_back(port("GigabitEthernet0","eCopperGigabitEthernet"));if(t==DeviceTemplate::Server)d.ports.push_back(port("GigabitEthernet1","eCopperGigabitEthernet"));if(t==DeviceTemplate::Laptop){d.ports.push_back(port("Wireless0","eHostWirelessN"));d.ssid="Lab";}}
    if(t==DeviceTemplate::Router || t==DeviceTemplate::Switch)d.ports.push_back(port("Console0","eConsole"));
    if(t==DeviceTemplate::PC || t==DeviceTemplate::Laptop || t==DeviceTemplate::Server)d.ports.push_back(port("RS232","eRS232"));
    if(t==DeviceTemplate::PC || t==DeviceTemplate::Laptop || t==DeviceTemplate::Server) {
        for(int n=10;n<255;++n){std::string ip="192.168.1."+std::to_string(n);bool used=false;for(auto& v:s.devices)for(auto& p:v.ports)if(p.ip==ip)used=true;if(!used){d.ports[0].ip=ip;d.ports[0].subnet="255.255.255.0";break;}}
    }
    s.devices.push_back(std::move(d));
    PhysicalPlacement placement;placement.device_index=int(s.devices.size())-1;
    if(container<0 && !s.physical.roots.empty())container=s.physical.roots[0];
    if(container>=0 && container<int(s.physical.nodes.size())) {
        PhysicalNode leaf;leaf.index=int(s.physical.nodes.size());leaf.parent=container;leaf.kind="6";leaf.name=s.devices.back().name;leaf.uuid=s.devices.back().ref_id;leaf.uuid_path=s.physical.nodes[container].uuid_path;leaf.uuid_path.push_back(leaf.uuid);leaf.position={{x,y}};
        if(s.physical.nodes[container].kind=="4"){leaf.slot=std::max(1,int(std::round((y-70)/24)));leaf.position={{double(leaf.slot),0}};}
        placement.node_index=leaf.index;placement.uuid_path=leaf.uuid_path;s.physical.nodes[container].children.push_back(leaf.index);s.physical.nodes.push_back(std::move(leaf));
    }else placement.reason="No physical container";
    s.physical.placements.push_back(std::move(placement));reindex(s);changed();return int(s.devices.size())-1;
}
std::vector<ProjectPort> NetworkProject::ports(int device) const {
    require(device>=0 && device<int(snapshot().devices.size()),"Device no longer exists");
    SimNetwork net;net.build_from(snapshot());const auto& d=snapshot().devices[device];std::vector<ProjectPort> result;
    for(size_t i=0;i<d.ports.size();++i){std::string name=d.ports[i].name.empty()?net.devices[device].ifaces[i].name:d.ports[i].name;bool used=false;
        for(auto& l:snapshot().links)if((l.source==device && l.from_port==name) || (l.target==device && l.to_port==name))used=true;
        result.push_back({int(i),name,d.ports[i].kind,used});}
    return result;
}
bool NetworkProject::port_accepts(int device,int p,CableKind cable) const {
    if(device<0 || device>=int(snapshot().devices.size()) || p<0 || p>=int(snapshot().devices[device].ports.size()))return false;
    const auto& v=snapshot().devices[device].ports[p];
    switch(cable){case CableKind::Straight:case CableKind::CrossOver:return copper(v);case CableKind::Fiber:return fiber(v);case CableKind::SerialDCE:case CableKind::SerialDTE:return serial(v);case CableKind::Console:return v.kind=="eConsole" || v.kind=="eRS232";}return false;
}
int NetworkProject::connect(int a,int ap,int b,int bp,CableKind type) {
    require(a!=b,"Connect two different devices");require(port_accepts(a,ap,type) && port_accepts(b,bp,type),"Cable does not match the selected ports");
    auto left=ports(a),right=ports(b);require(!left[ap].occupied && !right[bp].occupied,"A selected port is already connected");
    if(type==CableKind::Console)require(snapshot().devices[a].ports[ap].kind!=snapshot().devices[b].ports[bp].kind,"Console cables connect RS232 to Console0");
    checkpoint();auto& s=document_.snapshots[0];Link l;l.index=int(s.links.size());l.source=a;l.target=b;l.from_ref=s.devices[a].ref_id;l.to_ref=s.devices[b].ref_id;l.from_port=left[ap].name;l.to_port=right[bp].name;l.recognized=true;l.functional="true";
    switch(type){case CableKind::Straight:l.kind="eCopper";l.cable_type="eStraightThrough";break;case CableKind::CrossOver:l.kind="eCopper";l.cable_type="eCrossOver";break;case CableKind::Fiber:l.kind="eFiber";l.cable_type="eFiber";break;case CableKind::SerialDCE:l.kind="eSerial";l.cable_type="eDCE";break;case CableKind::SerialDTE:l.kind="eSerial";l.cable_type="eDTE";break;case CableKind::Console:l.kind="eConsole";l.cable_type="eConsole";break;}
    s.links.push_back(l);changed();return l.index;
}
void NetworkProject::disconnect(int link){require(link>=0 && link<int(snapshot().links.size()),"Cable no longer exists");checkpoint();auto& s=document_.snapshots[0];s.links.erase(s.links.begin()+link);reindex(s);changed();}
void NetworkProject::remove_device(int dev) {
    require(dev>=0 && dev<int(snapshot().devices.size()),"Device no longer exists");checkpoint();auto& s=document_.snapshots[0];
    s.links.erase(std::remove_if(s.links.begin(),s.links.end(),[&](const Link& l){return l.source==dev || l.target==dev;}),s.links.end());
    for(auto& l:s.links){if(l.source>dev)--l.source;if(l.target>dev)--l.target;}
    s.devices.erase(s.devices.begin()+dev);if(dev<int(s.physical.placements.size()))s.physical.placements.erase(s.physical.placements.begin()+dev);reindex(s);changed();
}
void NetworkProject::move_device(int dev,double x,double y,bool physical) {
    require(dev>=0 && dev<int(snapshot().devices.size()) && std::isfinite(x) && std::isfinite(y),"Invalid device position");
    const auto& d=snapshot().devices[dev];if((physical?d.physical_position:d.position)==std::make_optional(std::make_pair(x,y)))return;
    checkpoint();auto& s=document_.snapshots[0];if(physical){s.devices[dev].physical_position={{x,y}};if(dev<int(s.physical.placements.size())){int node=s.physical.placements[dev].node_index;if(node>=0){auto& n=s.physical.nodes[node];if(n.parent>=0 && s.physical.nodes[n.parent].kind=="4"){n.slot=std::max(1,int(std::round((y-70)/24)));n.position={{double(n.slot),0}};}else n.position={{x,y}};}}}
    else s.devices[dev].position={{x,y}};
    changed(false);
}
void NetworkProject::update_device(int dev,const std::string& name,bool powered,const std::string& ssid,const std::vector<std::string>& config) {
    require(dev>=0 && dev<int(snapshot().devices.size()),"Device no longer exists");require(!name.empty(),"Device name is required");
    for(auto& d:snapshot().devices)require(d.index==dev || d.name!=name,"Another device already uses that name");
    // Validate understood address commands before changing history or state.
    // Unimplemented IOS commands remain intact for imported Packet Tracer data.
    if(config!=snapshot().devices[dev].running_config)for(const auto& line:config) {
        std::istringstream input(line);std::vector<std::string> words;std::string word;
        while(input>>word)words.push_back(word);
        size_t offset=!words.empty() && words[0]=="no"?1:0;
        if(words.size()>offset+2 && words[offset]=="ip" && (words[offset+1]=="address" || words[offset+1]=="route")) {
            size_t a=offset+2;
            if(words[a]=="dhcp" || words[a]=="negotiated" || words[a]=="vrf")continue;
            ipv4(words[a]);
            if(words.size()>a+1) {
                ipv4(words[a+1]);uint32_t inv=~Ipv4Addr::from_dotted(words[a+1]).v;
                require((inv & (inv+1))==0,"Subnet mask must be contiguous");
            }
        }
    }
    Snapshot next=snapshot();auto& edited=next.devices[dev];edited.name=name;edited.power=powered?"true":"false";edited.ssid=ssid;edited.running_config=config;
    if(config!=snapshot().devices[dev].running_config) {
        // Replacing an IOS running configuration also removes commands that
        // were deleted from it. Saved native mirrors must not resurrect them.
        std::set<std::string> managed;
        for(const auto& line:snapshot().devices[dev].running_config) {
            auto first=line.find_first_not_of(" \t");
            if(first!=std::string::npos && line.compare(first,10,"interface ")==0)managed.insert(normalize_interface_name(line.substr(first+10)));
        }
        SimNetwork previous;previous.build_from(snapshot());
        for(size_t p=0;p<edited.ports.size();++p)if(managed.count(normalize_interface_name(previous.devices[dev].ifaces[p].name))) {
            edited.ports[p].ip.clear();edited.ports[p].subnet.clear();edited.ports[p].power="true";edited.ports[p].dhcp_enabled=false;
        }
    }
    SimNetwork effective;effective.build_from(next);
    // Mirror effective physical interface settings back to native port fields.
    // This prevents a stale imported address/power value reappearing on reload.
    if(config!=snapshot().devices[dev].running_config)for(size_t p=0;p<edited.ports.size();++p) {
        const auto& iface=effective.devices[dev].ifaces[p];auto& saved=edited.ports[p];
        saved.ip=iface.ip.is_zero()?"":iface.ip.str();
        if(!iface.ip.is_zero())saved.subnet=Ipv4Prefix{iface.ip,iface.prefix}.mask().str();
        saved.power=iface.admin_up?"true":"false";saved.dhcp_enabled=iface.dhcp_enabled;
    }
    checkpoint();auto& s=document_.snapshots[0];s.devices[dev]=std::move(edited);
    if(dev<int(s.physical.placements.size())){int n=s.physical.placements[dev].node_index;if(n>=0 && s.physical.nodes[n].kind=="6")s.physical.nodes[n].name=name;}changed();
}
void NetworkProject::update_port(int dev,int index,const Port& port) {
    require(dev>=0 && dev<int(snapshot().devices.size()) && index>=0 && index<int(snapshot().devices[dev].ports.size()),"Port no longer exists");
    ipv4(port.ip);ipv4(port.subnet);ipv4(port.gateway);ipv4(port.dns);
    if(!port.subnet.empty()){uint32_t mask=Ipv4Addr::from_dotted(port.subnet).v;uint32_t inv=~mask;require((inv & (inv+1))==0,"Subnet mask must be contiguous");}
    if(!port.mac.empty())require(!MacAddr::from_str(port.mac).is_zero(),"Invalid or zero MAC address");
    auto names=ports(dev);
    auto previous=configured_port(dev,index);
    bool change_mac=MacAddr::from_str(previous.mac)!=MacAddr::from_str(port.mac);
    Port value=port;value.lease_ip.clear();value.lease_mask.clear();value.lease_gateway.clear();value.lease_dns.clear();value.lease_server.clear();
    if(value.dhcp_enabled)value.ip.clear();
    value.name=names[index].name;value.kind=snapshot().devices[dev].ports[index].kind;
    checkpoint();auto& d=document_.snapshots[0].devices[dev];d.ports[index]=value;
    // Keep the IOS source of truth in sync, including abbreviated imported
    // interface labels. Preserve unrelated commands and all other blocks.
    bool active=false,found=false;std::vector<std::string> config;
    auto commands=[&]{
        config.push_back(value.dhcp_enabled?" ip address dhcp":value.ip.empty()?" no ip address":" ip address "+value.ip+" "+(value.subnet.empty()?"255.255.255.0":value.subnet));
        config.push_back(value.power=="false" || value.power=="0"?" shutdown":" no shutdown");
        if(change_mac)config.push_back(value.mac.empty()?" no mac-address":" mac-address "+value.mac);
    };
    for(const auto& line:d.running_config) {
        auto first=line.find_first_not_of(" \t\r");std::string text=first==std::string::npos?"":line.substr(first);
        if(text.rfind("interface ",0)==0) {
            active=normalize_interface_name(text.substr(10))==normalize_interface_name(value.name);
            config.push_back(line);if(active){found=true;commands();}continue;
        }
        if(text=="!" || text=="exit" || text=="end" || (text.rfind("router ",0)==0 || text.rfind("ip route ",0)==0 || text.rfind("ip dhcp ",0)==0 || text.rfind("line ",0)==0 || text.rfind("vlan ",0)==0 || text.rfind("hostname ",0)==0))active=false;
        if(active && ((text.rfind("ip address ",0)==0 && (text.find(" secondary")==std::string::npos || value.ip.empty() || value.dhcp_enabled)) || text=="no ip address" || text=="shutdown" || text=="no shutdown" || (change_mac && (text.rfind("mac-address ",0)==0 || text=="no mac-address"))))continue;
        config.push_back(line);
    }
    if(!found && (d.kind=="Router" || d.kind=="Switch" || d.kind=="MultiLayerSwitch")) {
        // Append outside any existing stanza, before IOS's optional end marker.
        if(!config.empty() && config.back()=="end")config.pop_back();
        config.push_back("!");config.push_back("interface "+value.name);commands();config.push_back("!");
    }
    d.running_config=std::move(config);
    if(device_family(d.kind,d.model)==DeviceFamily::HomeRouter) {
        if(index==0){d.internet_ip=port.ip;d.internet_subnet=port.subnet;d.internet_gateway=port.gateway;}
        else {d.lan_ip=port.ip;d.lan_subnet=port.subnet;}
    }
    changed();
}
}
