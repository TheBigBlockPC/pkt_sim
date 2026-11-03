#include "pkt_project.h"
#include "pkt_sim.h"
#include "pkt_device_config.h"
#include <algorithm>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <unistd.h>
#endif
#include <cerrno>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <random>
#include <system_error>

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
std::string read_scene_png(const std::string& path) {
    auto bytes=read_file(path,32*1024*1024);
    require(bytes.size()>=24 && bytes.compare(0,8,"\x89PNG\r\n\x1a\n",8)==0,"Images must be PNG images");
    auto dim=[&](int at){uint32_t v=0;for(int i=0;i<4;++i)v=(v<<8)|uint8_t(bytes[at+i]);return v;};
    auto w=dim(16),h=dim(20);require(w>0 && h>0 && w<=8192 && h<=8192 && uint64_t(w)*h<=16*1024*1024,"PNG image dimensions exceed limits");
    return bytes;
}
struct BackgroundRef {
    std::string& path;
    std::vector<uint8_t>* bytes;
    bool& tiled;
    PhysicalNode* node=nullptr;
};
BackgroundRef background_ref(Snapshot& snapshot,bool physical,const std::string& container) {
    if(physical) {
        for(auto& node:snapshot.physical.nodes)if(node.uuid==container)return {node.background,nullptr,node.tiled,&node};
    }else {
        if(snapshot.clusters.empty() && container.empty())return {snapshot.logical_background,&snapshot.logical_background_bytes,snapshot.logical_background_tiled};
        for(auto& cluster:snapshot.clusters)if(cluster.id==container)return {cluster.background,&cluster.background_bytes,cluster.tiled};
    }
    throw std::runtime_error("Background location no longer exists");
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
#ifdef _WIN32
    // CREATE_NEW reserves a sibling file; replacement must also work when saving
    // an existing project (std::filesystem::rename does not replace on Windows).
    std::random_device random;
    std::filesystem::path temp;
    HANDLE file=INVALID_HANDLE_VALUE;
    for(int attempt=0;attempt<100;++attempt) {
        temp=path;temp+=L".tmp."+std::to_wstring(random());
        file=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file!=INVALID_HANDLE_VALUE)break;
        if(GetLastError()!=ERROR_FILE_EXISTS)throw std::system_error(GetLastError(),std::system_category(),"Cannot create project file");
    }
    require(file!=INVALID_HANDLE_VALUE,"Cannot reserve a temporary project file");
    try {
        size_t offset=0;
        while(offset<bytes.size()) {
            DWORD written=0,chunk=DWORD(std::min<size_t>(bytes.size()-offset,1024*1024));
            if(!WriteFile(file,bytes.data()+offset,chunk,&written,nullptr) || !written)
                throw std::system_error(GetLastError(),std::system_category(),"Could not write project");
            offset+=written;
        }
        if(!FlushFileBuffers(file))throw std::system_error(GetLastError(),std::system_category(),"Could not flush project");
        BOOL closed=CloseHandle(file);file=INVALID_HANDLE_VALUE;
        if(!closed)throw std::system_error(GetLastError(),std::system_category(),"Could not close project");
        if(!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            throw std::system_error(GetLastError(),std::system_category(),"Could not replace project");
    }catch(...){if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);std::error_code ec;std::filesystem::remove(temp,ec);throw;}
#else
    std::string pattern=path.string()+".tmp.XXXXXX";std::vector<char> temp(pattern.begin(),pattern.end());temp.push_back(0);
    int fd=mkstemp(temp.data());require(fd>=0,"Cannot create project file: "+std::string(std::strerror(errno)));
    try {
        size_t offset=0;
        while(offset<bytes.size()) {ssize_t n=::write(fd,bytes.data()+offset,bytes.size()-offset);if(n<0 && errno==EINTR)continue;require(n>0,"Could not write project");offset+=size_t(n);}
        require(::fsync(fd)==0,"Could not flush project to disk");
        int result=::close(fd);fd=-1;require(result==0,"Could not close project file");
        std::filesystem::rename(temp.data(),path);
    }catch(...){if(fd>=0)::close(fd);std::error_code ec;std::filesystem::remove(temp.data(),ec);throw;}
#endif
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
const char* cable_name(CableKind t){switch(t){case CableKind::Straight:return "Copper straight-through";case CableKind::CrossOver:return "Copper crossover";case CableKind::Fiber:return "Fiber";case CableKind::SerialDCE:return "Serial DCE";case CableKind::SerialDTE:return "Serial DTE";case CableKind::Console:return "Console";case CableKind::Coax:return "Coaxial";}return "Cable";}
NetworkProject::NetworkProject(){create();}
void NetworkProject::create(const std::string& name) {
    document_={};document_.profile="native";document_.root_tag="NETSIM";document_.version="1";
    Snapshot s;s.role="Network";s.version="1";LogicalCluster root;root.id="root";root.name="Logical workspace";s.clusters.push_back(root);
    PhysicalNode room;room.name="Lab";room.kind="3";room.uuid="native:lab";room.uuid_path={room.uuid};s.physical.nodes.push_back(room);s.physical.roots={0};
    document_.snapshots.push_back(std::move(s));name_=name;path_.clear();asset_source_.clear();example_id_.clear();package_files_.clear();scene_={};undo_.clear();redo_.clear();dirty_=false;++revision_;++simulation_revision_;++asset_revision_;
}
void NetworkProject::open(const std::string& path) {
    auto text=read_file(path,std::numeric_limits<size_t>::max());Document next;ProjectFiles files;std::string name=std::filesystem::path(path).stem().string();
    auto ext=lower(std::filesystem::path(path).extension().string());
    if(ext==".ptre" || text.compare(0,4,"PK\003\004")==0)next=decode_ptre(text,&name,&files);
    else if(ext==".netsim" || text.substr(0,1024).find("<NETSIM")!=std::string::npos)next=decode_project(text,&name);
    else next=pkt::decode(std::vector<uint8_t>(text.begin(),text.end()),path);
    require(!next.snapshots.empty(),"File contains no network");
    PhysicalScene next_scene;
    if(files.count("scene/physical.xml")) {
        next_scene=decode_physical_scene(files.at("scene/physical.xml"));
        auto texture=[&](const std::string& path){if(path.rfind("assets/textures/",0)==0){require(files.count(path),"Missing physical scene texture");next_scene.textures[path]=files.at(path);}};
        auto binding=[&](const ModelBinding& b,const Model3D* fallback=nullptr){
            const Model3D* model=fallback;
            if(!b.model.empty()) {
                require(files.count(b.model),"Missing physical scene model");
                if(!next_scene.models.count(b.model))next_scene.models[b.model]=decode_model3d(files.at(b.model));
                model=next_scene.models.at(b.model).get();
            }
            require(b.textures.empty() || model,"Material override has no model");
            for(const auto& part:b.textures){require(model && part.first<model->parts.size(),"Invalid model part index");texture(part.second);}
        };
        for(const auto& cube:next_scene.cubes){texture(cube.texture);binding(cube);}
        for(const auto& b:next_scene.device_models){
            auto d=std::find_if(next.snapshots[0].devices.begin(),next.snapshots[0].devices.end(),[&](const Device& d){return d.ref_id==b.first;});
            require(d!=next.snapshots[0].devices.end(),"Model refers to missing device");binding(b.second,d->descriptor?d->descriptor->model3d.get():nullptr);
        }
        for(const auto& floor:next_scene.floors)texture(floor.second);
    }
    auto imported_slots=rack_layout(next.snapshots[0]);
    for(size_t d=0;d<next.snapshots[0].devices.size();++d)if(rack_container(next.snapshots[0],int(d))>=0) {
        auto found=next_scene.devices.find(next.snapshots[0].devices[d].ref_id);
        if(found!=next_scene.devices.end())found->second=rack_transform(next.snapshots[0],int(d),imported_slots);
    }
    document_=std::move(next);scene_=std::move(next_scene);package_files_=std::move(files);name_=name;path_=std::filesystem::absolute(path).string();asset_source_=path_;example_id_.clear();undo_.clear();redo_.clear();dirty_=false;++revision_;++simulation_revision_;++asset_revision_;
}
void NetworkProject::save(const std::string& path) {
    auto file=std::filesystem::absolute(path);
    auto ext=lower(file.extension().string());
    require(ext==".netsim" || ext==".ptre","Save native projects with the .ptre or .netsim extension; PKT import files cannot be overwritten");
    Document portable=document_;embed_references(portable,asset_source_);
    std::string title=name_=="Untitled network"?file.stem().string():name_;
    auto files=package_files_;
    if(ext==".ptre") {
        files["scene/physical.xml"]=encode_physical_scene(scene_);
        for(const auto& model:scene_.models)files[model.first]=encode_model3d(*model.second);
        for(const auto& texture:scene_.textures)files[texture.first]=texture.second;
    }
    // Scene-only edits cannot be represented by the standalone network format.
    require(ext==".ptre" || (scene_.cubes.empty() && scene_.devices.empty() && scene_.floors.empty() && scene_.device_models.empty()),"Save as .ptre to retain 3D scene objects and transforms");
    atomic_write(file,ext==".ptre"?encode_ptre(portable,title,files):encode_project(portable,title));name_=title;path_=file.string();dirty_=false;
    if(is_example()){example_id_.clear();++revision_;}
}
void NetworkProject::checkpoint(bool simulation,bool assets){undo_.push_back({snapshot(),scene_,simulation,assets});if(undo_.size()>24)undo_.erase(undo_.begin());redo_.clear();}
void NetworkProject::changed(bool simulation,bool assets){dirty_=true;++revision_;if(simulation)++simulation_revision_;if(assets)++asset_revision_;}
void NetworkProject::undo(){if(undo_.empty())return;bool simulation=undo_.back().simulation,assets=undo_.back().assets;redo_.push_back({snapshot(),scene_,simulation,assets});document_.snapshots[0]=std::move(undo_.back().snapshot);scene_=std::move(undo_.back().scene);undo_.pop_back();changed(simulation,assets);}
void NetworkProject::redo(){if(redo_.empty())return;bool simulation=redo_.back().simulation,assets=redo_.back().assets;undo_.push_back({snapshot(),scene_,simulation,assets});document_.snapshots[0]=std::move(redo_.back().snapshot);scene_=std::move(redo_.back().scene);redo_.pop_back();changed(simulation,assets);}
int NetworkProject::add_device(DeviceTemplate t,double x,double y,const std::string& cluster,int container) {
    const auto& s=snapshot();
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
    return insert_device(std::move(d),x,y,cluster,container);
}
int NetworkProject::add_device(std::shared_ptr<const DeviceDescriptor> descriptor,double x,double y,const std::string& cluster,int container) {
    require(bool(descriptor),"Choose a device from the catalog");
    Device d;d.descriptor=std::move(descriptor);d.descriptor_package=d.descriptor->package;
    d.descriptor_state=descriptor_startup(*d.descriptor).dump();
    d.kind=d.descriptor->kind=="switch"?"Switch":d.descriptor->kind=="router"?"Router":"Modem";
    d.model=d.descriptor->model;d.system_name=DescriptorJson::parse(d.descriptor_state).at("hostname").get<std::string>();
    const auto state=DescriptorJson::parse(d.descriptor_state);d.power=state.at("powered").get<bool>()?"true":"false";
    for(const auto& source:d.descriptor->ports) {
        auto value=port(source.id,source.kind);value.name_source="device descriptor";value.module_model=d.model;
        value.power=state.at("ports").at(source.id).at("admin_up").get<bool>()?"true":"false";
        if(source.speed_mbps)value.speed=std::to_string(int(source.speed_mbps));
        d.ports.push_back(std::move(value));
    }
    return insert_device(std::move(d),x,y,cluster,container);
}
int NetworkProject::insert_device(Device d,double x,double y,const std::string& cluster,int container) {
    require(std::isfinite(x) && std::isfinite(y) && std::abs(x)<1e9 && std::abs(y)<1e9,"Invalid device position");
    require(snapshot().devices.size()<10000,"Too many devices");
    if(container<0 && !snapshot().physical.roots.empty())container=snapshot().physical.roots[0];
    require(container>=-1 && container<int(snapshot().physical.nodes.size()),"Invalid physical container");
    int new_slot=0;std::vector<int> existing_slots;
    if(container>=0 && snapshot().physical.nodes[container].kind=="4") {
        require(!d.descriptor || d.descriptor->rack_units>0,"Desktop equipment cannot be placed on rack rails");
        int units=rack_device_units(d);
        new_slot=available_rack_slot(snapshot(),container,units,std::clamp(1+int(std::round((y-70)/rack_map_unit)),1,rack_capacity-units+1));
        require(new_slot>0,"Rack is full: no available units for this component");existing_slots=rack_layout(snapshot());
    }
    checkpoint();auto& s=document_.snapshots[0];if(new_slot)apply_rack_layout(s,existing_slots,container);
    d.index=int(s.devices.size());d.position={{x,y}};d.physical_position=d.position;d.cluster=cluster;
    int id=1;while(std::any_of(s.devices.begin(),s.devices.end(),[&](const Device& v){return v.ref_id=="native:"+std::to_string(id);})){++id;}
    d.ref_id="native:"+std::to_string(id);
    if(d.name.empty())d.name=d.model+" "+std::to_string(id);
    while(std::any_of(s.devices.begin(),s.devices.end(),[&](const Device& v){return v.name==d.name;}))d.name+="_";
    if(new_slot)d.physical_position={{160,70+(new_slot-1)*rack_map_unit}};
    s.devices.push_back(std::move(d));
    PhysicalPlacement placement;placement.device_index=int(s.devices.size())-1;
    if(container<0 && !s.physical.roots.empty())container=s.physical.roots[0];
    if(container>=0 && container<int(s.physical.nodes.size())) {
        PhysicalNode leaf;leaf.index=int(s.physical.nodes.size());leaf.parent=container;leaf.kind="6";leaf.name=s.devices.back().name;leaf.uuid=s.devices.back().ref_id;leaf.uuid_path=s.physical.nodes[container].uuid_path;leaf.uuid_path.push_back(leaf.uuid);leaf.position={{x,y}};
        if(s.physical.nodes[container].kind=="4"){leaf.slot=new_slot;leaf.position={{double(leaf.slot),0}};}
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
    switch(cable){case CableKind::Straight:case CableKind::CrossOver:return copper(v);case CableKind::Fiber:return fiber(v);case CableKind::SerialDCE:case CableKind::SerialDTE:return serial(v);case CableKind::Console:return v.kind=="eConsole" || v.kind=="eRS232";case CableKind::Coax:return v.kind=="eCoaxial";}return false;
}
int NetworkProject::connect(int a,int ap,int b,int bp,CableKind type) {
    require(a!=b,"Connect two different devices");require(port_accepts(a,ap,type) && port_accepts(b,bp,type),"Cable does not match the selected ports");
    auto left=ports(a),right=ports(b);require(!left[ap].occupied && !right[bp].occupied,"A selected port is already connected");
    if(type==CableKind::Console)require(snapshot().devices[a].ports[ap].kind!=snapshot().devices[b].ports[bp].kind,"Console cables connect RS232 to Console0");
    checkpoint();auto& s=document_.snapshots[0];Link l;l.index=int(s.links.size());l.source=a;l.target=b;l.from_ref=s.devices[a].ref_id;l.to_ref=s.devices[b].ref_id;l.from_port=left[ap].name;l.to_port=right[bp].name;l.recognized=true;l.functional="true";
    switch(type){case CableKind::Straight:l.kind="eCopper";l.cable_type="eStraightThrough";break;case CableKind::CrossOver:l.kind="eCopper";l.cable_type="eCrossOver";break;case CableKind::Fiber:l.kind="eFiber";l.cable_type="eFiber";break;case CableKind::SerialDCE:l.kind="eSerial";l.cable_type="eDCE";break;case CableKind::SerialDTE:l.kind="eSerial";l.cable_type="eDTE";break;case CableKind::Console:l.kind="eConsole";l.cable_type="eConsole";break;case CableKind::Coax:l.kind="eCoaxial";l.cable_type="eCoaxial";break;}
    s.links.push_back(l);changed();return l.index;
}
void NetworkProject::device_action(int dev,const std::string& action,const std::string& target) {
    require(dev>=0 && dev<int(snapshot().devices.size()),"Device no longer exists");
    const auto& current=snapshot().devices[dev];auto state=descriptor_interact(current,action,target);
    Device next=current;next.power=state.at("powered").get<bool>()?"true":"false";
    next.system_name=state.at("hostname").get<std::string>();next.descriptor_state=state.dump();
    // A final interface stanza overrides previous shutdown commands without
    // touching addresses, VLANs, routes or unsupported imported commands.
    auto previous=device_configuration(current);
    if(!next.running_config.empty() && next.running_config.back()=="end")next.running_config.pop_back();
    bool simulation=next.power!=current.power;
    for(size_t i=0;i<next.ports.size();++i) {
        bool up=state.at("ports").at(next.ports[i].name).at("admin_up").get<bool>();
        next.ports[i].power=up?"true":"false";
        if(up!=previous.interfaces[i].enabled) {
            simulation=true;
            if(next.kind=="Router" || next.kind=="Switch") {
                next.running_config.push_back("!");next.running_config.push_back("interface "+next.ports[i].name);
                next.running_config.push_back(up?" no shutdown":" shutdown");next.running_config.push_back("!");
            }
        }
    }
    if(!current.running_config.empty() && current.running_config.back()=="end")next.running_config.push_back("end");
    checkpoint(simulation);document_.snapshots[0].devices[dev]=std::move(next);changed(simulation);
}
std::string NetworkProject::device_command(int dev,const std::string& command) const {
    require(dev>=0 && dev<int(snapshot().devices.size()),"Device no longer exists");
    return descriptor_cli(snapshot().devices[dev],command);
}
void NetworkProject::disconnect(int link){require(link>=0 && link<int(snapshot().links.size()),"Cable no longer exists");checkpoint();auto& s=document_.snapshots[0];s.links.erase(s.links.begin()+link);reindex(s);changed();}
void NetworkProject::remove_device(int dev) {
    require(dev>=0 && dev<int(snapshot().devices.size()),"Device no longer exists");checkpoint();auto& s=document_.snapshots[0];
    s.links.erase(std::remove_if(s.links.begin(),s.links.end(),[&](const Link& l){return l.source==dev || l.target==dev;}),s.links.end());
    for(auto& l:s.links){if(l.source>dev)--l.source;if(l.target>dev)--l.target;}
    scene_.device_models.erase(s.devices[dev].ref_id);scene_.devices.erase(s.devices[dev].ref_id);s.devices.erase(s.devices.begin()+dev);if(dev<int(s.physical.placements.size()))s.physical.placements.erase(s.physical.placements.begin()+dev);reindex(s);changed();
}
void NetworkProject::move_device(int dev,double x,double y,bool physical) {
    require(dev>=0 && dev<int(snapshot().devices.size()) && std::isfinite(x) && std::isfinite(y),"Invalid device position");
    const auto& d=snapshot().devices[dev];if((physical?d.physical_position:d.position)==std::make_optional(std::make_pair(x,y)))return;
    if(physical && rack_container(snapshot(),dev)>=0) {
        auto slots=rack_layout(snapshot());auto t=rack_transform(snapshot(),dev,slots);
        int slot=std::clamp(1+int(std::round((y-70)/rack_map_unit)),1,rack_capacity-rack_device_units(d)+1);
        t.position[2]=rack_unit_center(slot,rack_device_units(d));transform_device(dev,t);return;
    }
    checkpoint(false);auto& s=document_.snapshots[0];
    if(physical) {
        s.devices[dev].physical_position={{x,y}};
        if(dev<int(s.physical.placements.size())){int n=s.physical.placements[dev].node_index;if(n>=0)s.physical.nodes[n].position={{x,y}};}
        auto transform=scene_.devices.find(s.devices[dev].ref_id);
        if(transform!=scene_.devices.end()){transform->second.position[0]=x/100;transform->second.position[1]=-y/100;}
    }else s.devices[dev].position={{x,y}};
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
std::string NetworkProject::add_scene_cube(const std::string& location,const Transform3D& transform) {
    validate_transform(transform);
    require(scene_.cubes.size()<10000,"Too many scene objects");
    SceneCube cube;int id=1;
    while(std::any_of(scene_.cubes.begin(),scene_.cubes.end(),[&](const SceneCube& c){return c.id=="cube:"+std::to_string(id);}))++id;
    cube.id="cube:"+std::to_string(id);cube.location=location;cube.name="Cube "+std::to_string(id);cube.transform=transform;
    checkpoint(false);scene_.cubes.push_back(cube);changed(false);return cube.id;
}
void NetworkProject::update_scene_cube(const SceneCube& cube) {
    validate_transform(cube.transform);
    require(cube.texture=="wood" || cube.texture=="metal" || cube.texture=="concrete" || scene_.textures.count(cube.texture),"Unknown scene texture");
    auto it=std::find_if(scene_.cubes.begin(),scene_.cubes.end(),[&](const SceneCube& c){return c.id==cube.id;});require(it!=scene_.cubes.end(),"Scene object no longer exists");
    if(!cube.model.empty())require(scene_.models.count(cube.model),"Unknown scene model");
    for(const auto& part:cube.textures){require(!cube.model.empty() && part.first<scene_.models.at(cube.model)->parts.size(),"Invalid model part");require(part.second=="wood" || part.second=="metal" || part.second=="concrete" || scene_.textures.count(part.second),"Unknown part texture");}
    checkpoint(false);*it=cube;changed(false);
}
void NetworkProject::remove_scene_cube(const std::string& id) {
    auto it=std::find_if(scene_.cubes.begin(),scene_.cubes.end(),[&](const SceneCube& c){return c.id==id;});require(it!=scene_.cubes.end(),"Scene object no longer exists");
    checkpoint(false);scene_.cubes.erase(it);changed(false);
}
Transform3D NetworkProject::constrain_device_transform(int device,const Transform3D& transform) const {
    validate_transform(transform);require(device>=0 && device<int(snapshot().devices.size()),"Device no longer exists");
    return constrain_rack_transform(snapshot(),device,transform);
}
void NetworkProject::transform_device(int device,const Transform3D& requested) {
    auto transform=constrain_device_transform(device,requested);
    int rack=rack_container(snapshot(),device);auto slots=rack>=0?rack_layout(snapshot()):std::vector<int>{};
    if(rack>=0) {
        auto current=rack_transform(snapshot(),device,slots);
        if(current.position==transform.position)return;
    }
    checkpoint(false);auto& s=document_.snapshots[0];
    if(rack>=0) {
        apply_rack_layout(s,slots,rack);
        int n=s.physical.placements[device].node_index;
        int slot=rack_slot_at_height(transform.position[2],rack_device_units(s.devices[device]));
        s.physical.nodes[n].slot=slot;s.physical.nodes[n].position={{double(slot),0}};
        s.devices[device].physical_position={{160,70+(slot-1)*rack_map_unit}};
        // Slot placement is authoritative for every member of this rack.
        auto placed_slots=rack_layout(s);
        for(size_t d=0;d<s.devices.size();++d)if(rack_container(s,int(d))==rack) {
            auto found=scene_.devices.find(s.devices[d].ref_id);
            if(found!=scene_.devices.end())found->second=rack_transform(s,int(d),placed_slots);
        }
    }else {
        s.devices[device].physical_position={{transform.position[0]*100,-transform.position[1]*100}};
        int n=device<int(s.physical.placements.size())?s.physical.placements[device].node_index:-1;
        if(n>=0)s.physical.nodes[n].position=s.devices[device].physical_position;
    }
    scene_.devices[s.devices[device].ref_id]=transform;changed(false);
}
void NetworkProject::import_scene_texture(const std::string& id,const std::string& path) {
    auto bytes=read_scene_png(path);
    auto it=std::find_if(scene_.cubes.begin(),scene_.cubes.end(),[&](const SceneCube& c){return c.id==id;});require(it!=scene_.cubes.end(),"Scene object no longer exists");
    auto key=next_scene_texture_key();
    checkpoint(false);scene_.textures[key]=std::move(bytes);it->texture=key;changed(false);
}

std::string NetworkProject::next_scene_texture_key() const {
    int index=1;std::string key;
    do{key="assets/textures/custom-"+std::to_string(index++)+".png";}while(scene_.textures.count(key) || package_files_.count(key));
    return key;
}
std::string NetworkProject::floor_texture(const std::string& location) const {
    auto found=scene_.floors.find(location);return found==scene_.floors.end()?"physical":found->second;
}
void NetworkProject::set_floor_texture(const std::string& location,const std::string& texture) {
    require(texture=="physical" || texture=="concrete" || texture=="wood" || texture=="metal" || scene_.textures.count(texture),"Unknown floor texture");
    if(floor_texture(location)==texture)return;
    checkpoint(false);
    if(texture=="physical")scene_.floors.erase(location);else scene_.floors[location]=texture;
    changed(false);
}
void NetworkProject::import_floor_texture(const std::string& location,const std::string& path) {
    auto bytes=read_scene_png(path);auto key=next_scene_texture_key();
    checkpoint(false);scene_.textures[key]=std::move(bytes);scene_.floors[location]=key;changed(false);
}

void NetworkProject::import_background(bool physical,const std::string& container,const std::string& path) {
    auto bytes=read_scene_png(path);auto& snapshot=document_.snapshots[0];
    auto target=background_ref(snapshot,physical,container);
    int index=1;std::string key;
    do{key="assets/backgrounds/custom-"+std::to_string(index++)+".png";}
    while(package_files_.count(key) || std::any_of(snapshot.images.begin(),snapshot.images.end(),[&](const EmbeddedImage& image){return image.path==key;}));
    checkpoint(false,true);
    snapshot.images.push_back({key,{bytes.begin(),bytes.end()}});
    target.path=key;target.tiled=false;if(target.bytes)target.bytes->clear();
    if(target.node){target.node->width=target.node->height=0;target.node->sx=target.node->sy=1;}
    changed(false,true);
}
void NetworkProject::clear_background(bool physical,const std::string& container) {
    auto target=background_ref(document_.snapshots[0],physical,container);
    if(target.path.empty() && (!target.bytes || target.bytes->empty()))return;
    checkpoint(false,true);target.path.clear();if(target.bytes)target.bytes->clear();target.tiled=false;changed(false,true);
}
void NetworkProject::set_background_tiled(bool physical,const std::string& container,bool tiled) {
    auto target=background_ref(document_.snapshots[0],physical,container);
    if(target.tiled==tiled)return;
    checkpoint(false);target.tiled=tiled;changed(false);
}

std::string NetworkProject::next_scene_model_key() const {
    int i=1;std::string key;do{key="assets/models/model-"+std::to_string(i++)+".pmesh";}while(scene_.models.count(key) || package_files_.count(key));return key;
}
std::shared_ptr<const Model3D> NetworkProject::scene_model(const ModelBinding& binding) const {
    auto it=scene_.models.find(binding.model);return it==scene_.models.end()?nullptr:it->second;
}
ModelBinding NetworkProject::device_model_binding(int device) const {
    require(device>=0 && device<int(snapshot().devices.size()),"Invalid device");
    auto it=scene_.device_models.find(snapshot().devices[device].ref_id);return it==scene_.device_models.end()?ModelBinding{}:it->second;
}
std::shared_ptr<const Model3D> NetworkProject::device_model(int device) const {
    auto binding=device_model_binding(device);if(!binding.model.empty())return scene_model(binding);
    auto descriptor=snapshot().devices[device].descriptor;return descriptor?descriptor->model3d:nullptr;
}
std::string NetworkProject::import_scene_model(const std::string& location,const Transform3D& transform,const std::string& path) {
    validate_transform(transform);require(scene_.cubes.size()<10000,"Too many scene objects");
    auto model=import_model3d_file(path);auto key=next_scene_model_key();SceneCube c;int i=1;
    do{c.id="model:"+std::to_string(i++);}while(std::any_of(scene_.cubes.begin(),scene_.cubes.end(),[&](const SceneCube& a){return a.id==c.id;}));
    c.name=std::filesystem::path(path).stem().string();c.location=location;c.transform=transform;c.model=key;
    // The supplied position is on the ground; centre the model above it.
    c.transform.position[2]+=model->size[2]*transform.scale[2]/2;validate_transform(c.transform);
    checkpoint(false);scene_.models[key]=std::move(model);scene_.cubes.push_back(c);changed(false);return c.id;
}
void NetworkProject::import_device_model(int device,const std::string& path) {
    require(device>=0 && device<int(snapshot().devices.size()),"Invalid device");auto model=import_model3d_file(path);auto key=next_scene_model_key();
    checkpoint(false);scene_.models[key]=std::move(model);scene_.device_models[snapshot().devices[device].ref_id]={key,{}};changed(false);
}
void NetworkProject::clear_device_model(int device) {
    require(device>=0 && device<int(snapshot().devices.size()),"Invalid device");
    auto key=snapshot().devices[device].ref_id;if(!scene_.device_models.count(key))return;checkpoint(false);scene_.device_models.erase(key);changed(false);
}
void NetworkProject::set_model_texture(const std::string& target,int device,size_t part,const std::string& texture) {
    require(texture.empty() || texture=="wood" || texture=="metal" || texture=="concrete" || scene_.textures.count(texture),"Unknown model texture");
    auto it=std::find_if(scene_.cubes.begin(),scene_.cubes.end(),[&](const SceneCube& c){return c.id==target;});
    auto model=target.empty()?device_model(device):(it==scene_.cubes.end()?nullptr:scene_model(*it));require(model && part<model->parts.size(),"Invalid model part");
    checkpoint(false);auto& binding=target.empty()?scene_.device_models[snapshot().devices[device].ref_id]:static_cast<ModelBinding&>(*it);
    if(texture.empty())binding.textures.erase(part);else binding.textures[part]=texture;
    if(target.empty() && binding.model.empty() && binding.textures.empty())scene_.device_models.erase(snapshot().devices[device].ref_id);
    changed(false);
}
void NetworkProject::import_model_texture(const std::string& target,int device,size_t part,const std::string& path) {
    auto bytes=read_scene_png(path);auto it=std::find_if(scene_.cubes.begin(),scene_.cubes.end(),[&](const SceneCube& c){return c.id==target;});
    auto model=target.empty()?device_model(device):(it==scene_.cubes.end()?nullptr:scene_model(*it));require(model && part<model->parts.size(),"Invalid model part");
    auto key=next_scene_texture_key();checkpoint(false);scene_.textures[key]=std::move(bytes);
    auto& binding=target.empty()?scene_.device_models[snapshot().devices[device].ref_id]:static_cast<ModelBinding&>(*it);binding.textures[part]=key;changed(false);
}

}
