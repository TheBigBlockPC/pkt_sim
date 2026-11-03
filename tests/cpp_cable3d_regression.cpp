#include "pkt_renderer.h"
#include <GLFW/glfw3.h>
#include <iostream>
#include <stdexcept>

using namespace pkt;
static void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
static void frames(PktRenderer& r,Simulator& s){for(int n=0;n<3;++n){r.frame(s,0);r.swap();}}
static double point_segment(Vec3 p,Vec3 a,Vec3 b) {
    auto v=b-a;double t=dot(v,v)>1e-16?std::clamp(dot(p-a,v)/dot(v,v),0.,1.):0;
    return length(p-(a+v*t));
}
// Check boundary minima and the interior minimum independently. Sampling just
// the path vertices misses a crossing in the middle of two long segments.
static double separation(Vec3 a,Vec3 b,Vec3 c,Vec3 d) {
    double result=std::min({point_segment(a,c,d),point_segment(b,c,d),point_segment(c,a,b),point_segment(d,a,b)});
    auto u=b-a,v=d-c,n=cross(u,v);double denominator=dot(n,n);
    if(denominator>1e-18) {
        double s=dot(cross(c-a,v),n)/denominator,t=dot(cross(c-a,u),n)/denominator;
        if(s>=0 && s<=1 && t>=0 && t<=1)result=std::min(result,length(a+u*s-c-v*t));
    }
    return result;
}
static void clear_paths(const std::vector<std::vector<Vec3>>& paths) {
    double minimum=1e9;size_t first=0,second=0,segment_a=0,segment_b=0;
    for(size_t i=0;i<paths.size();++i)for(size_t j=0;j<i;++j)
        for(size_t a=1;a<paths[i].size();++a)for(size_t b=1;b<paths[j].size();++b) {
            auto distance=separation(paths[i][a-1],paths[i][a],paths[j][b-1],paths[j][b]);
            if(distance<minimum){minimum=distance;first=i;second=j;segment_a=a;segment_b=b;}
        }
    if(minimum<.0099){std::cerr<<"Cable "<<first<<" / "<<second<<" clearance: "<<minimum<<" m\n";for(auto p:{paths[first][segment_a-1],paths[first][segment_a],paths[second][segment_b-1],paths[second][segment_b]})std::cerr<<p.x<<", "<<p.y<<", "<<p.z<<"\n";}
    check(minimum>=.0099,"cable jackets intersected or lost their clearance");
}
int main(int argc,char** argv) {
    try {
        NetworkProject p;auto& physical=p.document().snapshots[0].physical;
        PhysicalNode rack;rack.index=int(physical.nodes.size());rack.parent=0;rack.name="Dense rack";rack.kind="4";rack.uuid="native:dense-rack";rack.uuid_path={"native:lab",rack.uuid};
        physical.nodes[0].children.push_back(rack.index);physical.nodes.push_back(rack);
        int upper=p.add_device(DeviceTemplate::Switch,160,94,"root",rack.index),lower=p.add_device(DeviceTemplate::Switch,160,230,"root",rack.index);
        for(int dev:{upper,lower}) {
            auto& ports=p.document().snapshots[0].devices[dev].ports;ports.clear();
            for(int n=0;n<24;++n){Port port;port.name="GigabitEthernet0/"+std::to_string(n);port.kind="eCopperGigabitEthernet";port.power="true";ports.push_back(port);}
        }
        // More than the old twelve lanes, reversed to force crossings between
        // socket fan-outs and the horizontal/vertical side-channel runs.
        for(int n=0;n<24;++n)p.connect(upper,n,lower,23-n,CableKind::Straight);
        Simulator sim(p.snapshot());PktRenderer r;check(r.init("3D cable regression",1600,950),"GL init failed");
        r.set_scene(sim.net(),p.snapshot());r.set_project(p);r.set_mode(PktRenderer::Mode::Paused);r.set_3d_view(true);r.enter_location(rack.index);frames(r,sim);
        auto collect=[&] {
            std::vector<std::vector<Vec3>> paths;
            for(int n=0;n<24;++n) {
                auto port="GigabitEthernet0/"+std::to_string(n);auto path=r.debug_wire_path3d(upper,lower,port);Vec3 a,b;
                check(path.size()>2 && r.debug_port_anchor3d(upper,port,a) && r.debug_port_anchor3d(lower,"Gi0/"+std::to_string(23-n),b),"patch lead missing");
                check(length(path.front()-a)<1e-9 && length(path.back()-b)<1e-9,"routing moved a cable off its socket");
                for(auto point:path)check(point.z>=std::min(a.z,b.z)-1e-6,"rack patch lead sagged below its sockets");
                paths.push_back(std::move(path));
            }
            return paths;
        };
        auto paths=collect();clear_paths(paths);
        Camera3D camera;camera.eye={3,-4,2.7};camera.yaw=std::atan2(3.,-1.4);camera.pitch=-.37;r.debug_camera3d(camera);frames(r,sim);
        auto stable=collect();for(size_t i=0;i<paths.size();++i){check(paths[i].size()==stable[i].size(),"camera changed routing");for(size_t j=0;j<paths[i].size();++j)check(length(paths[i][j]-stable[i][j])<1e-12,"camera changed cable shape");}
        r.frame(sim,0);if(argc>1)check(r.grab_frame_bmp(argv[1]),"screenshot failed");
        auto generation=sim.generation();Transform3D moved;moved.position={0,0,.8};p.transform_device(lower,moved);frames(r,sim);clear_paths(collect());
        check(sim.generation()==generation,"cable rerouting reset simulation");p.undo();frames(r,sim);clear_paths(collect());
        NetworkProject room;std::vector<int> devices;
        for(auto position:{Vec3{-1,0,.5},Vec3{1,0,1.5},Vec3{-1,0,1.5},Vec3{1,0,.5}}) {
            int dev=room.add_device(DeviceTemplate::Switch,100,100);Transform3D pose;pose.position={position.x,position.y,position.z};room.transform_device(dev,pose);devices.push_back(dev);
        }
        room.connect(devices[0],0,devices[1],0,CableKind::Straight);room.connect(devices[2],0,devices[3],0,CableKind::Straight);
        Simulator room_sim(room.snapshot());r.set_scene(room_sim.net(),room.snapshot());r.set_project(room);r.enter_location(0);frames(r,room_sim);
        auto first=r.debug_wire_path3d(devices[0],devices[1]),second=r.debug_wire_path3d(devices[2],devices[3]);
        check(first.size()>2 && second.size()>2,"room-level crossing disappeared");clear_paths({first,second});
        check(glGetError()==GL_NO_ERROR,"OpenGL error rendering cable outlines");r.shutdown();
        std::cout<<"PASS 24 crossed rack leads and room crossings: exact anchors, jacket clearance, camera stability, transform/Undo rerouting and GL rendering\n";
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
