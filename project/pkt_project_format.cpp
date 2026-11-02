#include "pkt_project.h"
#include "tinyxml2.h"
#include <cmath>
#include <map>
#include <stdexcept>

namespace pkt {
namespace {
using namespace tinyxml2;
constexpr size_t max_bytes = 512ull * 1024 * 1024;
std::string b64(const std::vector<uint8_t>& bytes) {
    static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;out.reserve((bytes.size()+2)/3*4);
    for(size_t i=0;i<bytes.size();i+=3) {
        unsigned v=unsigned(bytes[i])<<16;
        if(i+1<bytes.size())v|=unsigned(bytes[i+1])<<8;
        if(i+2<bytes.size())v|=bytes[i+2];
        out+=alphabet[(v>>18)&63];out+=alphabet[(v>>12)&63];
        out+=i+1<bytes.size()?alphabet[(v>>6)&63]:'=';
        out+=i+2<bytes.size()?alphabet[v&63]:'=';
    }
    return out;
}
std::vector<uint8_t> unb64(const std::string& text) {
    static const std::string alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<uint8_t> out;unsigned acc=0;int bits=0;bool padded=false;
    for(unsigned char ch:text) {
        if(ch==' ' || ch=='\r' || ch=='\n' || ch=='\t')continue;
        if(ch=='='){padded=true;continue;}
        auto n=alphabet.find(ch);
        if(padded || n==std::string::npos)throw std::runtime_error("Invalid embedded base64 data");
        acc=(acc<<6)|unsigned(n);bits+=6;
        if(bits>=8){bits-=8;out.push_back(uint8_t(acc>>bits));}
    }
    return out;
}
struct Archive {
    XMLDocument& doc;XMLElement* node;bool reading;
    XMLElement* child(const char* key) {
        if(reading)return node->FirstChildElement(key);
        auto* e=doc.NewElement(key);node->InsertEndChild(e);return e;
    }
    void field(const char* key,std::string& v) {
        auto* e=child(key);if(reading)v=e && e->GetText()?e->GetText():"";else e->SetText(v.c_str());
    }
    void field(const char* key,int& v) {
        auto* e=child(key);if(reading){if(e && e->QueryIntText(&v)!=XML_SUCCESS)throw std::runtime_error(std::string("Invalid integer: ")+key);}else e->SetText(v);
    }
    void field(const char* key,double& v) {
        auto* e=child(key);if(reading){if(e && (e->QueryDoubleText(&v)!=XML_SUCCESS || !std::isfinite(v) || std::abs(v)>1e12))throw std::runtime_error(std::string("Invalid coordinate: ")+key);}else e->SetText(v);
    }
    void field(const char* key,bool& v) {
        auto* e=child(key);if(reading){if(e && e->QueryBoolText(&v)!=XML_SUCCESS)throw std::runtime_error(std::string("Invalid boolean: ")+key);}else e->SetText(v);
    }
    void field(const char* key,std::optional<bool>& v) {
        if(reading){if(!node->FirstChildElement(key)){v.reset();return;}bool b=false;field(key,b);v=b;}
        else if(v){bool b=*v;field(key,b);}
    }
    void field(const char* key,std::vector<uint8_t>& v) {
        std::string text;if(!reading)text=b64(v);field(key,text);if(reading)v=unb64(text);
    }
    void field(const char* key,std::pair<double,double>& v) {
        auto* e=child(key);if(!e)return;Archive a{doc,e,reading};a.field("x",v.first);a.field("y",v.second);
    }
    void field(const char* key,std::optional<std::pair<double,double>>& v) {
        if(reading){if(!node->FirstChildElement(key)){v.reset();return;}std::pair<double,double> p;field(key,p);v=p;}
        else if(v)field(key,*v);
    }
    template<class T> void list(const char* key,std::vector<T>& v) {
        auto* list=child(key);if(!list)return;
        if(reading){v.clear();for(auto* e=list->FirstChildElement("item");e;e=e->NextSiblingElement("item")){T item{};Archive a{doc,e,true};io(a,item);v.push_back(std::move(item));}}
        else for(auto& item:v){auto* e=doc.NewElement("item");list->InsertEndChild(e);Archive a{doc,e,false};io(a,item);}
    }
};
void io(Archive& a,std::string& v){a.field("value",v);}
void io(Archive& a,int& v){a.field("value",v);}
#define F(x) a.field(#x,v.x)
#define L(x) a.list(#x,v.x)
void io(Archive& a,Port& v){F(name);F(name_source);F(module_model);L(hardware_slots);F(module_port_index);F(bia);F(description);F(speed);F(duplex);F(ipv6_link_local);L(ipv6_addresses);F(lease_ip);F(lease_mask);F(lease_gateway);F(lease_dns);F(lease_server);F(source_path);F(kind);F(ip);F(subnet);F(gateway);F(dns);F(mac);F(power);F(dhcp_enabled);}
void io(Archive& a,VlanConfig& v){F(id);F(name);F(source);F(rspan);}
void io(Archive& a,DhcpLeaseConfig& v){F(ip);F(mac);F(host_port);F(lease_time);F(mask);F(gateway);F(dns);}
void io(Archive& a,DhcpPoolConfig& v){F(network);F(mask);F(start);F(end);F(gateway);F(dns);}
void io(Archive& a,Device& v){
    F(index);F(ref_id);F(name);F(kind);F(model);F(system_name);F(power);F(position);F(physical_position);
    F(descriptor_package);F(descriptor_state);
    F(logical_icon);F(physical_icon);F(cluster);F(source_path);L(ports);L(running_config);L(startup_config);
    F(ssid);F(gateway);F(dns);F(base_mac);L(vlans);F(lan_ip);F(lan_subnet);F(internet_ip);F(internet_subnet);F(internet_gateway);
    L(dhcp_pools);L(dhcp_leases);F(dhcp_server_enabled);F(dns_enabled);F(http_enabled);
}
void io(Archive& a,Link& v){F(index);F(kind);F(cable_type);F(from_ref);F(to_ref);F(from_port);F(to_port);F(functional);F(source_path);F(recognized);F(source);F(target);}
void io(Archive& a,Note& v){F(text);F(position);F(cluster);F(source_path);}
void io(Archive& a,PhysicalNode& v){F(index);F(name);F(kind);F(uuid);L(uuid_path);F(source_path);F(position);F(background);F(width);F(height);F(sx);F(sy);F(tiled);F(slot);F(subslot);F(parent);L(children);L(device_indices);}
void io(Archive& a,PhysicalPlacement& v){F(device_index);L(uuid_path);F(node_index);F(reason);}
void io(Archive& a,PhysicalWorkspace& v){L(nodes);L(roots);L(placements);L(diagnostics);}
void io(Archive& a,LogicalCluster& v){F(id);F(name);F(background);F(background_bytes);F(position);F(tiled);F(parent);}
void io(Archive& a,EmbeddedImage& v){F(path);F(bytes);}
void io(Archive& a,Snapshot& v){
    F(role);F(version);F(source_path);L(devices);L(links);L(notes);L(diagnostics);L(import_diagnostics);L(images);L(clusters);
    F(logical_background);F(logical_background_tiled);F(logical_background_bytes);
    auto* e=a.child("physical");if(e){Archive child{a.doc,e,a.reading};io(child,v.physical);}
}
void io(Archive& a,Document& v){
    F(profile);F(source);F(root_tag);F(version);F(payload);L(snapshots);L(diagnostics);
    F(input_sha256);F(envelope_sha256);F(plaintext_sha256);F(compressed_sha256);F(payload_sha256);
}
#undef F
#undef L
void validate(Document& d) {
    if(d.snapshots.empty())throw std::runtime_error("Project contains no network");
    for(auto& s:d.snapshots) {
        if(s.devices.size()>10000 || s.physical.nodes.size()>20000)throw std::runtime_error("Project exceeds supported topology size");
        std::map<std::string,int> refs;
        for(size_t i=0;i<s.devices.size();++i) {
            auto& v=s.devices[i];v.index=int(i);
            if(!v.descriptor_package.empty()) {
                restore_device_descriptor(v);
            }else if(!v.descriptor_state.empty())throw std::runtime_error("Descriptor state has no attached package");
            if(v.ref_id.empty() || !refs.emplace(v.ref_id,int(i)).second)throw std::runtime_error("Device IDs must be nonempty and unique");
            if(v.ports.size()>=1000)throw std::runtime_error("Too many ports on a device");
        }
        for(size_t i=0;i<s.links.size();++i){auto& l=s.links[i];l.index=int(i);auto a=refs.find(l.from_ref),b=refs.find(l.to_ref);l.source=a==refs.end()?-1:a->second;l.target=b==refs.end()?-1:b->second;}
        auto parents=[](const auto& nodes){
            for(size_t i=0;i<nodes.size();++i){int n=int(i),depth=0;while(n>=0){if(n>=int(nodes.size()) || ++depth>128)throw std::runtime_error("Invalid or cyclic container hierarchy");n=nodes[n].parent;if(n < -1)throw std::runtime_error("Invalid container parent");}}
        };
        parents(s.clusters);parents(s.physical.nodes);
        for(auto& p:s.physical.placements)
            if(p.device_index<0 || p.device_index>=int(s.devices.size()) || p.node_index < -1 || p.node_index>=int(s.physical.nodes.size()))throw std::runtime_error("Invalid physical placement");
        // Derived child/device indexes are rebuilt from authoritative parents/placements.
        s.physical.roots.clear();for(auto& n:s.physical.nodes){n.children.clear();n.device_indices.clear();}
        for(size_t i=0;i<s.physical.nodes.size();++i){auto& n=s.physical.nodes[i];n.index=int(i);if(n.parent<0)s.physical.roots.push_back(int(i));else s.physical.nodes[n.parent].children.push_back(int(i));}
        std::vector<PhysicalPlacement> placements(s.devices.size());
        for(size_t i=0;i<placements.size();++i)placements[i].device_index=int(i);
        for(auto& p:s.physical.placements)placements[p.device_index]=p;
        s.physical.placements=std::move(placements);
        for(auto& p:s.physical.placements)if(p.node_index>=0)s.physical.nodes[p.node_index].device_indices.push_back(p.device_index);
    }
}
}
std::string encode_project(const Document& document,const std::string& name) {
    Document copy=document;validate(copy);
    XMLDocument xml;auto* root=xml.NewElement("NETSIM");root->SetAttribute("version",1);xml.InsertEndChild(root);
    Archive a{xml,root,false};std::string title=name;a.field("name",title);io(a,copy);
    XMLPrinter printer;xml.Print(&printer);
    if(size_t(printer.CStrSize())>max_bytes)throw std::runtime_error("Project exceeds 512 MiB file limit");
    return printer.CStr();
}
Document decode_project(const std::string& text,std::string* name) {
    if(text.size()>max_bytes)throw std::runtime_error("Project exceeds 512 MiB file limit");
    XMLDocument xml;
    if(xml.Parse(text.data(),text.size())!=XML_SUCCESS)throw std::runtime_error(std::string("Invalid project XML: ")+xml.ErrorStr());
    auto* root=xml.RootElement();
    if(!root || std::string(root->Name())!="NETSIM" || root->IntAttribute("version",-1)!=1)throw std::runtime_error("Unsupported NETSIM project/version");
    Document result;Archive a{xml,root,true};std::string title;a.field("name",title);io(a,result);validate(result);
    if(name)*name=title;
    return result;
}
}
