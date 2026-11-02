#include "pkt_renderer.h"
#include "pkt_device_config.h"
#include <algorithm>
#include <map>
#include <set>
#include <cctype>

namespace pkt {
int PktRenderer::physical_container(int dev) const {
    if(!snap_ || dev<0 || dev>=int(snap_->physical.placements.size()))return -2;
    int n=snap_->physical.placements[dev].node_index;
    if(n<0 || n>=int(snap_->physical.nodes.size()))return -2;
    const auto& node=snap_->physical.nodes[n];
    if(node.kind=="6" || !node.device_indices.empty())n=node.parent;
    return n<0?-2:n;
}
void PktRenderer::add_physical_portals() {
    // Work from the original visibility mask: adding one external endpoint
    // must not pull its entire remote network into the current scene.
    const auto visible=pos_;
    std::map<int,std::set<int>> destinations;
    for(const auto& wire:wires_) {
        if(wireless_wire3d(wire))continue;
        if(wire.a<0 || wire.b<0 || wire.a>=int(pos_.size()) || wire.b>=int(pos_.size()))continue;
        bool a=visible[wire.a].valid,b=visible[wire.b].valid;
        if(a==b)continue;
        int remote=a?wire.b:wire.a;
        destinations[physical_container(remote)].insert(remote);
    }
    double right=160,top=100;
    bool first=true;
    for(const auto& p:visible)if(p.valid){right=std::max(right,p.x);if(first){top=p.y;first=false;}else top=std::min(top,p.y);}
    for(const auto& p:places_){right=std::max(right,p.p.x);if(first){top=p.p.y;first=false;}else top=std::min(top,p.p.y);}
    int row=0;
    for(const auto& destination:destinations) {
        std::string label="To: Unplaced devices";
        if(destination.first>=0) {
            const auto& node=snap_->physical.nodes[destination.first];
            label="To: ";
            if(node.parent>=0)label+=snap_->physical.nodes[node.parent].name+" / ";
            label+=node.name;
        }
        Place portal{destination.first,{right+180+(row/5)*220,top+(row%5)*140,true},label,true};
        int index=int(places_.size());places_.push_back(portal);++row;
        for(int device:destination.second){device_place_[device]=index;pos_[device]=portal.p;}
    }
}

std::vector<PktRenderer::PortVisual3D> PktRenderer::port_layout3d(int dev,Vec3 size) const {
    const auto& ports=snap_->devices[dev].ports;std::vector<PortVisual3D> result;
    const auto& device=snap_->devices[dev];bool mounted=rack_container(*snap_,dev)>=0;
    if(device.descriptor) {
        for(const auto& p:device.descriptor->ports) {
            Vec3 center{},normal{0,-1,0};double width=size.x,height=size.z;
            if(p.panel=="front")center={(p.u-.5)*size.x,-size.y/2-.007,(.5-p.v)*size.z};
            else if(p.panel=="rear"){center={(.5-p.u)*size.x,size.y/2+.007,(.5-p.v)*size.z};normal={0,1,0};}
            else if(p.panel=="left"){center={-size.x/2-.007,(.5-p.u)*size.y,(.5-p.v)*size.z};normal={-1,0,0};width=size.y;}
            else if(p.panel=="right"){center={size.x/2+.007,(p.u-.5)*size.y,(.5-p.v)*size.z};normal={1,0,0};width=size.y;}
            else if(p.panel=="top"){center={(p.u-.5)*size.x,(p.v-.5)*size.y,size.z/2+.007};normal={0,0,1};height=size.y;}
            else {center={(p.u-.5)*size.x,(.5-p.v)*size.y,-size.z/2-.007};normal={0,0,-1};height=size.y;}
            double pw=.014,ph=std::min(.012,height*.25);
            for(const auto& other:device.descriptor->ports)if(other.panel==p.panel && std::abs(other.v-p.v)<.01 && std::abs(other.u-p.u)>.0001)pw=std::min(pw,std::abs(other.u-p.u)*width*.85);
            result.push_back({center,pw,ph,p.medium=="wifi",normal});
        }
        return result;
    }
    bool laptop=device.kind.find("Laptop")!=std::string::npos && !mounted;
    bool desktop=device_family(device.kind,device.model)==DeviceFamily::Host && !mounted && !laptop && device.kind.find("Server")==std::string::npos;
    size_t columns=std::max(size_t(1),std::min(size_t(desktop?3:24),ports.size())),rows=(ports.size()+columns-1)/columns;
    double panel_width=desktop?.10:size.x*.85,pitch=panel_width/columns,pw=std::min(.035,pitch*.72),ph=std::min(.022,(desktop?.30:size.z*.65)/std::max(size_t(1),rows));
    for(size_t n=0;n<ports.size();++n) {
        auto kind=ports[n].kind;for(char& c:kind)c=char(std::tolower(static_cast<unsigned char>(c)));
        bool radio=kind.find("wireless")!=std::string::npos || kind.find("wifi")!=std::string::npos;
        double x=(desktop?.18:0)-panel_width/2+(n%columns+.5)*pitch,z=(double(n/columns)-(rows-1)*.5)*ph*1.25+(desktop?-.08:laptop?-size.z/2+.015:0);
        double y=desktop?-.1265:-size.y/2-(laptop?.0065:.014);
        result.push_back({radio?Vec3{x,size.y*.2,size.z/2+.18}:Vec3{x,y,z},pw*(kind.find("serial")!=std::string::npos?1.2:1),ph*(kind.find("usb")!=std::string::npos?.6:1),radio});
    }
    return result;
}
bool PktRenderer::wireless_wire3d(const Wire& wire) const {
    auto text=wire.type+" "+wire.from_port+" "+wire.to_port;
    for(char& c:text)c=char(std::tolower(static_cast<unsigned char>(c)));
    if(text.find("wireless")!=std::string::npos || text.find("wifi")!=std::string::npos || text.find("wi-fi")!=std::string::npos)return true;
    if(wire.sim_link>=0 && wire.sim_link<int(net_->links.size())) {
        const auto& link=net_->links[wire.sim_link];
        for(int endpoint:{link.a,link.b}) {
            const auto& iface=net_->devices[endpoint/1000].ifaces[endpoint%1000];
            if(iface.name.find("Wireless")!=std::string::npos)return true;
        }
    }
    return false;
}
bool PktRenderer::radio_endpoint3d(const std::vector<Item3D>& items,int dev,Vec3& point) const {
    for(const auto& item:items)if(item.device==dev)for(const auto& port:port_layout3d(dev,item.size))if(port.radio) {
        auto p=port.center;p={p.x*item.transform.scale[0],p.y*item.transform.scale[1],p.z*item.transform.scale[2]};
        point=vec(item.transform.position)+rotate3(p,item.transform.rotation);return true;
    }
    return false;
}
size_t PktRenderer::wireless_association_count3d() const {
    size_t count=0;auto items=scene_items3d();Vec3 a,b;
    for(const auto& wire:wires_)if(wireless_wire3d(wire) && radio_endpoint3d(items,wire.a,a) && radio_endpoint3d(items,wire.b,b))++count;
    return count;
}
bool PktRenderer::cable_endpoint3d(const std::vector<Item3D>& items,int dev,const std::string& name,Vec3& anchor,Vec3& outward) const {
    auto found=std::find_if(items.begin(),items.end(),[&](const Item3D& i){return i.device==dev;});
    bool container=found==items.end();
    if(container) {
        if(dev<0 || dev>=int(device_place_.size()) || device_place_[dev]<0)return false;
        int node=places_[device_place_[dev]].node;
        found=std::find_if(items.begin(),items.end(),[&](const Item3D& i){return i.place==node;});
        if(found==items.end())return false;
    }
    const auto& item=*found;Vec3 local{0,-item.size.y/2,0},normal{0,-1,0};
    if(!container) {
        local.y-=.011; // front of the chassis panel for an unknown saved port
        const auto& device=snap_->devices[dev];bool mounted=rack_container(*snap_,dev)>=0;
        bool laptop=device.kind.find("Laptop")!=std::string::npos && !mounted;
        if(laptop)local={0,-item.size.y/2,-item.size.z/2+.015};
        else if(device_family(device.kind,device.model)==DeviceFamily::Host && !mounted && device.kind.find("Server")==std::string::npos)local={.18,-.12,-.08};
        const auto& ports=snap_->devices[dev].ports;auto layout=port_layout3d(dev,item.size);
        for(size_t p=0;p<ports.size();++p) {
            std::string port_name=ports[p].name;
            if(dev<int(net_->devices.size()) && p<net_->devices[dev].ifaces.size() && normalize_interface_name(net_->devices[dev].ifaces[p].name)==normalize_interface_name(name))port_name=name;
            if(!name.empty() && normalize_interface_name(port_name)==normalize_interface_name(name)) {
                if(layout[p].radio)return false;
                normal=layout[p].outward;local=layout[p].center+normal*.0065;break; // exact socket face
            }
        }
    }
    local={local.x*item.transform.scale[0],local.y*item.transform.scale[1],local.z*item.transform.scale[2]};
    anchor=vec(item.transform.position)+rotate3(local,item.transform.rotation);
    outward=rotate3(normal,item.transform.rotation);return true;
}
bool PktRenderer::debug_port_anchor3d(int dev,const std::string& port,Vec3& point) const {Vec3 outward;return cable_endpoint3d(scene_items3d(),dev,port,point,outward);}
namespace {
std::vector<Vec3> rounded_path(const std::vector<Vec3>& input) {
    std::vector<Vec3> knots;
    for(auto p:input)if(knots.empty() || length(p-knots.back())>1e-6)knots.push_back(p);
    if(knots.size()<3)return knots;
    std::vector<Vec3> path{knots.front()};
    for(size_t i=1;i+1<knots.size();++i) {
        auto p=knots[i];double trim=std::min({.02,length(p-knots[i-1])*.2,length(knots[i+1]-p)*.2});
        auto a=p+unit(knots[i-1]-p)*trim,b=p+unit(knots[i+1]-p)*trim;
        path.push_back(a);
        for(int n=1;n<=5;++n){double t=n/5.;path.push_back(a*((1-t)*(1-t))+p*(2*t*(1-t))+b*(t*t));}
    }
    path.push_back(knots.back());return path;
}
double front_bound(const Transform3D& transform,Vec3 size) {
    double front=1e12;
    for(int n=0;n<8;++n) {
        Vec3 corner{(n&1?.5:-.5)*size.x*transform.scale[0],(n&2?.5:-.5)*size.y*transform.scale[1],(n&4?.5:-.5)*size.z*transform.scale[2]};
        front=std::min(front,transform.position[1]+rotate3(corner,transform.rotation).y);
    }
    return front;
}
}
std::vector<PktRenderer::CablePath3D> PktRenderer::cable_paths3d(const std::vector<Item3D>& items) const {
    std::vector<CablePath3D> result;
    double front=1e12;
    for(const auto& item:items)front=std::min(front,front_bound(item.transform,item.size));
    if(location_>=0 && snap_->physical.nodes[location_].kind=="4")front=std::min(front,-1.325);
    auto rack=[&](int dev){int n=physical_container(dev);return n>=0 && snap_->physical.nodes[n].kind=="4"?n:-1;};
    for(size_t index=0;index<wires_.size();++index) {
        const auto& wire=wires_[index];if(wireless_wire3d(wire))continue;Vec3 a,b,an,bn;
        if(!cable_endpoint3d(items,wire.a,wire.from_port,a,an) || !cable_endpoint3d(items,wire.b,wire.to_port,b,bn))continue;
        int pa=device_place_[wire.a],pb=device_place_[wire.b];
        if(pa>=0 && pa==pb && (places_[pa].portal || snap_->physical.nodes[places_[pa].node].kind!="4"))continue;
        auto lead_a=a+an*.045,lead_b=b+bn*.045;
        int rack_a=rack(wire.a),rack_b=rack(wire.b);
        // Outside devices represented by a portal/container have no local rack.
        bool real_a=std::any_of(items.begin(),items.end(),[&](const Item3D& i){return i.device==wire.a;}),real_b=std::any_of(items.begin(),items.end(),[&](const Item3D& i){return i.device==wire.b;});
        if(!real_a)rack_a=-1;
        if(!real_b)rack_b=-1;
        double lane=.006*(index%12),plane=std::min({front,lead_a.y,lead_b.y})-.075-lane;
        if(rack_a>=0 && rack_a==rack_b) {
            auto origin=rack_origin3d(wire.a);plane=origin.y-.40-lane;
            for(const auto& item:items)if(item.device>=0 && rack(item.device)==rack_a)plane=std::min(plane,front_bound(item.transform,item.size)-.075-lane);
        }
        // A rotated device can face sideways or backwards. Escape beside
        // its bounds before turning towards the front cable plane; otherwise
        // a 180-degree turn would run straight back through its chassis.
        auto escape=[&](int dev,Vec3 lead,Vec3 outward) {
            if(outward.y<-.001)return lead;
            auto item=std::find_if(items.begin(),items.end(),[&](const Item3D& i){return i.device==dev;});
            if(item==items.end())return lead;
            double radius=length(Vec3{item->size.x*item->transform.scale[0],item->size.y*item->transform.scale[1],item->size.z*item->transform.scale[2]})*.5;
            double sign=outward.x>=0?1:-1;
            lead.x=item->transform.position[0]+sign*(radius+.06);return lead;
        };
        auto exit_a=escape(wire.a,lead_a,an),exit_b=escape(wire.b,lead_b,bn);
        Vec3 ap{exit_a.x,plane,exit_a.z},bp{exit_b.x,plane,exit_b.z};
        std::vector<Vec3> knots{a,lead_a,exit_a,ap};
        if(rack_a>=0 && rack_a==rack_b) {
            auto origin=rack_origin3d(wire.a);double side=(a.x+b.x)/2>=origin.x?1:-1;
            double channel=origin.x+side*(.40+lane);
            for(const auto& item:items)if(item.device>=0 && rack(item.device)==rack_a) {
                double radius=length(Vec3{item.size.x*item.transform.scale[0],item.size.y*item.transform.scale[1],item.size.z*item.transform.scale[2]})*.5;
                channel=side>0?std::max(channel,item.transform.position[0]+radius+.05):std::min(channel,item.transform.position[0]-radius-.05);
            }
            knots.push_back({channel,plane,ap.z});knots.push_back({channel,plane,bp.z});
        }else {
            auto middle=(ap+bp)*.5;
            // Only room-level runs get a little slack. Rack runs never sag
            // below a connector or arc through another component's face.
            if(rack_a<0 && rack_b<0)middle.z=std::max(.025,middle.z-std::min(.035,length(ap-bp)*.02));
            knots.push_back(middle);
        }
        knots.push_back(bp);knots.push_back(exit_b);knots.push_back(lead_b);knots.push_back(b);
        result.push_back({int(index),rounded_path(knots)});
    }
    return result;
}
std::vector<Vec3> PktRenderer::debug_wire_path3d(int from,int to) const {
    for(const auto& path:cable_paths3d(scene_items3d())) {
        const auto& wire=wires_[path.wire];
        if(wire.a==from && wire.b==to)return path.points;
        if(wire.b==from && wire.a==to)return {path.points.rbegin(),path.points.rend()};
    }
    return {};
}
}
