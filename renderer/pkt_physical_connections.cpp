#include "pkt_renderer.h"
#include "pkt_device_config.h"
#include <algorithm>
#include <map>
#include <set>
#include <cctype>
#include <functional>
#include <queue>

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
std::vector<Vec3> rounded_path(const std::vector<Vec3>& input,double bend=.02) {
    std::vector<Vec3> knots;
    for(auto p:input)if(knots.empty() || length(p-knots.back())>1e-6)knots.push_back(p);
    if(knots.size()<3)return knots;
    std::vector<Vec3> path{knots.front()};
    for(size_t i=1;i+1<knots.size();++i) {
        auto p=knots[i];double trim=std::min({bend,length(p-knots[i-1])*.2,length(knots[i+1]-p)*.2});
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
// Closest points on finite segments, including parallel and zero-length leads.
double segment_clearance(Vec3 a,Vec3 b,Vec3 c,Vec3 d,Vec3& p,Vec3& q) {
    auto u=b-a,v=d-c,w=a-c;
    double uu=dot(u,u),vv=dot(v,v),uv=dot(u,v),uw=dot(u,w),vw=dot(v,w),s=0,t=0;
    if(uu>1e-16) {
        double denominator=uu*vv-uv*uv;
        if(denominator>1e-16)s=std::clamp((uv*vw-vv*uw)/denominator,0.,1.);
    }
    if(vv>1e-16)t=(uv*s+vw)/vv;
    if(t<0){t=0;s=uu>1e-16?std::clamp(-uw/uu,0.,1.):0;}
    else if(t>1){t=1;s=uu>1e-16?std::clamp((uv-uw)/uu,0.,1.):0;}
    else if(vv<=1e-16 && uu>1e-16)s=std::clamp(-uw/uu,0.,1.);
    p=a+u*s;q=c+v*t;return length(p-q);
}
bool nearby_segments(Vec3 a,Vec3 b,Vec3 c,Vec3 d,double gap) {
    return std::min(a.x,b.x)<=std::max(c.x,d.x)+gap && std::min(c.x,d.x)<=std::max(a.x,b.x)+gap
        && std::min(a.y,b.y)<=std::max(c.y,d.y)+gap && std::min(c.y,d.y)<=std::max(a.y,b.y)+gap
        && std::min(a.z,b.z)<=std::max(c.z,d.z)+gap && std::min(c.z,d.z)<=std::max(a.z,b.z)+gap;
}
// A small bounded 3D search around a crossing. Testing edges as well as nodes
// prevents a diagonal grid step from cutting through a neighboring jacket.
std::vector<Vec3> crossing_detour(Vec3 start,Vec3 finish,const std::function<bool(Vec3,Vec3)>& clear,double floor) {
    constexpr double step=.014,margin=.112;
    int lo[3],size[3];double a[]={start.x,start.y,start.z},b[]={finish.x,finish.y,finish.z};
    for(int k=0;k<3;++k){lo[k]=int(std::floor((std::min(a[k],b[k])-margin-a[k])/step));size[k]=int(std::ceil((std::max(a[k],b[k])+margin-a[k])/step))-lo[k]+1;}
    size_t count=size_t(size[0])*size[1]*size[2];if(count>150000)return {};
    auto index=[&](int x,int y,int z){return (z*size[1]+y)*size[0]+x;};
    auto position=[&](int id){int x=id%size[0],y=(id/size[0])%size[1],z=id/(size[0]*size[1]);return start+Vec3{(x+lo[0])*step,(y+lo[1])*step,(z+lo[2])*step};};
    int source=index(-lo[0],-lo[1],-lo[2]);
    std::vector<double> costs(count,std::numeric_limits<double>::infinity());std::vector<int> parents(count,-1);
    using Entry=std::pair<double,int>;std::priority_queue<Entry,std::vector<Entry>,std::greater<Entry>> open;
    costs[source]=0;open.push({length(finish-start),source});int target=-1;
    for(int visited=0;!open.empty() && visited<20000;++visited) {
        auto [estimate,id]=open.top();open.pop();auto p=position(id);
        if(estimate>costs[id]+length(finish-p)+1e-9)continue;
        if(length(finish-p)<step*2 && clear(p,finish)){target=id;break;}
        int x=id%size[0],y=(id/size[0])%size[1],z=id/(size[0]*size[1]);
        for(int dz=-1;dz<=1;++dz)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx) {
            if((!dx && !dy && !dz) || x+dx<0 || x+dx>=size[0] || y+dy<0 || y+dy>=size[1] || z+dz<0 || z+dz>=size[2])continue;
            int next=index(x+dx,y+dy,z+dz);auto q=position(next);double cost=costs[id]+length(q-p);
            if(cost>=costs[next] || q.z<floor || !clear(p,q))continue;
            costs[next]=cost;parents[next]=id;open.push({cost+length(finish-q),next});
        }
    }
    if(target<0)return {};
    std::vector<Vec3> route{finish};for(int id=target;id>=0;id=parents[id])route.push_back(position(id));std::reverse(route.begin(),route.end());
    // Remove grid stair steps while retaining the same clearance, then round
    // by at most 3 mm within the search's extra clearance allowance.
    std::vector<Vec3> simple{route.front()};
    for(size_t i=0;i+1<route.size();) {size_t j=route.size()-1;while(j>i+1 && !clear(route[i],route[j]))--j;simple.push_back(route[j]);i=j;}
    return rounded_path(simple,.003);
}
std::vector<Vec3> cable_bridge(const std::vector<Vec3>& path,double center,const std::function<bool(Vec3,Vec3)>& clear,double floor) {
    std::vector<double> distances{0};
    for(size_t i=1;i<path.size();++i)distances.push_back(distances.back()+length(path[i]-path[i-1]));
    double total=distances.back();
    for(double span:{.06,.12,.24,.48}) {
        double begin=std::max(.025,center-span),end=std::min(total-.025,center+span);
        if(center<=begin || center>=end)continue;
        auto a=path_point(path,begin/total),b=path_point(path,end/total);
        if(!clear(a,a) || !clear(b,b))continue;
        auto detour=crossing_detour(a,b,clear,floor);if(detour.empty())continue;
        std::vector<Vec3> result;
        for(size_t i=0;i<path.size();++i)if(distances[i]<begin)result.push_back(path[i]);
        result.insert(result.end(),detour.begin(),detour.end());
        for(size_t i=0;i<path.size();++i)if(distances[i]>end)result.push_back(path[i]);
        return result;
    }
    return {};
}
}
const std::vector<PktRenderer::CablePath3D>& PktRenderer::cable_paths3d(const std::vector<Item3D>& items) const {
    // Camera movement and packet playback do not change routing. Rebuild only
    // when the view/topology or an actual object transform changes (including
    // live drag previews); dense patch panels otherwise repeat a costly search.
    auto same_item=[](const Item3D& a,const Item3D& b) {
        return a.device==b.device && a.place==b.place && a.cube==b.cube && a.portal==b.portal
            && a.transform.position==b.transform.position && a.transform.rotation==b.transform.rotation && a.transform.scale==b.transform.scale
            && a.size.x==b.size.x && a.size.y==b.size.y && a.size.z==b.size.z;
    };
    if(cable_cache_valid3d_ && items.size()==cable_items3d_.size() && std::equal(items.begin(),items.end(),cable_items3d_.begin(),same_item))return cable_cache3d_;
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
        double plane=std::min({front,lead_a.y,lead_b.y})-.075;
        if(rack_a>=0 && rack_a==rack_b) {
            auto origin=rack_origin3d(wire.a);plane=origin.y-.40;
            for(const auto& item:items)if(item.device>=0 && rack(item.device)==rack_a)plane=std::min(plane,front_bound(item.transform,item.size)-.075);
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
        double channel=0;
        if(rack_a>=0 && rack_a==rack_b) {
            auto origin=rack_origin3d(wire.a);double side=(a.x+b.x)/2>=origin.x?1:-1;
            channel=origin.x+side*.40;
            for(const auto& item:items)if(item.device>=0 && rack(item.device)==rack_a) {
                double radius=length(Vec3{item.size.x*item.transform.scale[0],item.size.y*item.transform.scale[1],item.size.z*item.transform.scale[2]})*.5;
                channel=side>0?std::max(channel,item.transform.position[0]+radius+.05):std::min(channel,item.transform.position[0]-radius-.05);
            }
        }
        auto route=[&](double lane) {
            // Fan out in both depth and height: depth alone still lets the
            // horizontal run slice through another cable's socket lead.
            Vec3 ap{exit_a.x,plane-lane,exit_a.z+lane},bp{exit_b.x,plane-lane,exit_b.z+lane};
            auto raised_a=exit_a+Vec3{0,0,lane},raised_b=exit_b+Vec3{0,0,lane};
            std::vector<Vec3> knots{a,lead_a,exit_a,raised_a,ap};
            if(rack_a>=0 && rack_a==rack_b) {
                double side=channel>=rack_origin3d(wire.a).x?1:-1;
                knots.push_back({channel+side*lane,ap.y,ap.z});knots.push_back({channel+side*lane,bp.y,bp.z});
            }else {
                auto middle=(ap+bp)*.5;
                if(rack_a<0 && rack_b<0)middle.z=std::max(.025,middle.z-std::min(.035,length(ap-bp)*.02));
                knots.push_back(middle);
            }
            knots.push_back(bp);knots.push_back(raised_b);knots.push_back(exit_b);knots.push_back(lead_b);knots.push_back(b);
            return rounded_path(knots);
        };
        auto shared_exit=[&](Vec3 p,Vec3 q,const CablePath3D& other) {
            for(auto end:{a,b})for(auto peer:{other.points.front(),other.points.back()})
                if(length(end-peer)<1e-6 && length(p-end)<.06 && length(q-peer)<.06)return true;
            return false;
        };
        auto collisions=[&](const std::vector<Vec3>& points,double* contact=nullptr) {
            int count=0;
            for(const auto& other:result)for(size_t i=1;i<points.size();++i)for(size_t j=1;j<other.points.size();++j) {
                constexpr double gap=.010; // 6 mm cable diameter plus room between jackets
                auto c=other.points[j-1],d=other.points[j];
                if(!nearby_segments(points[i-1],points[i],c,d,gap))continue;
                Vec3 p,q;if(segment_clearance(points[i-1],points[i],c,d,p,q)>=gap)continue;
                // Collapsed destinations intentionally share a socket. Keep
                // those exact anchors, allowing only their short common exit.
                if(!shared_exit(p,q,other)) {
                    ++count;
                    if(contact) {
                        double distance=0;for(size_t n=1;n<i;++n)distance+=length(points[n]-points[n-1]);
                        *contact=distance+length(p-points[i-1]);
                        return count;
                    }
                }
            }
            return count;
        };
        auto clear=[&](Vec3 start,Vec3 finish) {
            constexpr double gap=.014;
            for(const auto& other:result)for(size_t j=1;j<other.points.size();++j) {
                auto c=other.points[j-1],d=other.points[j];if(!nearby_segments(start,finish,c,d,gap))continue;
                Vec3 p,q;if(segment_clearance(start,finish,c,d,p,q)<gap && !shared_exit(p,q,other))return false;
            }
            double distance=length(finish-start);
            for(const auto& item:items)if(item.device>=0 || !item.cube.empty()) {
                auto size=item.size+Vec3{.012/item.transform.scale[0],.012/item.transform.scale[1],.012/item.transform.scale[2]};
                double hit=ray_box(start,unit(finish-start),item.transform,size);
                if(hit>=0 && hit<=distance)return false;
            }
            return true;
        };
        std::vector<Vec3> best;int best_count=std::numeric_limits<int>::max();
        // Reuse clear lanes for unrelated runs instead of assigning ever more
        // distant lanes by wire index. Check the rounded mesh centreline, not
        // just the control points, so bends also retain their clearance.
        for(int attempt=0;attempt<24;++attempt) {
            auto points=route(attempt*.014);int count=collisions(points);
            if(count<best_count){best=std::move(points);best_count=count;}
            if(!count)break;
        }
        // Dense/reversed socket layouts can still cross inside their fan-out.
        // Make a small smooth overpass at the actual closest segment pair,
        // leaving anchors fixed instead of moving the whole run ever farther
        // away. Bounded work keeps malformed/shared port layouts usable.
        for(int attempt=0;best_count && attempt<24;++attempt) {
            double contact=0;
            if(!collisions(best,&contact))break;
            auto detour=cable_bridge(best,contact,clear,rack_a>=0 && rack_a==rack_b?std::min(a.z,b.z):.012);
            if(detour.empty())break;
            best=std::move(detour);
        }
        result.push_back({int(index),std::move(best)});
    }
    cable_items3d_=items;cable_cache3d_=std::move(result);cable_cache_valid3d_=true;
    return cable_cache3d_;
}
std::vector<Vec3> PktRenderer::debug_wire_path3d(int from,int to,const std::string& from_port) const {
    for(const auto& path:cable_paths3d(scene_items3d())) {
        const auto& wire=wires_[path.wire];
        if(wire.a==from && wire.b==to && (from_port.empty() || normalize_interface_name(from_port)==normalize_interface_name(wire.from_port)))return path.points;
        if(wire.b==from && wire.a==to && (from_port.empty() || normalize_interface_name(from_port)==normalize_interface_name(wire.to_port)))return {path.points.rbegin(),path.points.rend()};
    }
    return {};
}
}
