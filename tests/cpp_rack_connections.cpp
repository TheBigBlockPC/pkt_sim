#include "pkt_renderer.h"
#include <GLFW/glfw3.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unistd.h>
using namespace pkt;
namespace fs=std::filesystem;
static void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
static void frames(PktRenderer& r,Simulator& s,int n=3){for(int i=0;i<n;++i){r.frame(s,0);r.swap();}}
static void click(PktRenderer& r,Simulator& s,double x,double y){r.debug_move(x,y);frames(r,s,1);r.debug_click(x,y);frames(r,s);}
static std::string read(const fs::path& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static int add_rack(NetworkProject& p){auto& w=p.document().snapshots[0].physical;PhysicalNode n;n.index=int(w.nodes.size());n.parent=0;n.name="Rack";n.kind="4";n.uuid="native:rack";n.uuid_path={"native:lab",n.uuid};w.nodes[0].children.push_back(n.index);w.nodes.push_back(n);return n.index;}
static void mounted(const Snapshot& s,int dev,const Transform3D& t,bool world=false) {
    auto expected=rack_transform(s,dev,rack_layout(s));
    check(std::abs(t.position[0]-(world?1.6:0))<1e-7 && std::abs(t.position[1]-(world?-1:0))<1e-7,"mounted component left its rails");
    check(t.rotation==std::array<double,3>{0,0,0} && t.scale==std::array<double,3>{1,1,1},"mounted component rotated or scaled out of the rack");
    check(std::abs(t.position[2]-expected.position[2])<1e-7,"component is not snapped to the saved rack unit");
    double half=(rack_device_units(s.devices[dev])*rack_unit_height-.004)/2;
    check(t.position[2]-half>=rack_bottom && t.position[2]+half<=rack_top,"component exceeded usable rack height");
}
int main(int argc,char** argv) {
    char tmp[]="/tmp/pkt-rack-connections-XXXXXX";char* directory=mkdtemp(tmp);
    try {
        check(directory,"temporary directory failed");fs::path dir=directory;
        NetworkProject p;int rack=add_rack(p),a=p.add_device(DeviceTemplate::Switch,160,94,"root",rack),b=p.add_device(DeviceTemplate::Switch,160,150,"root",rack);
        p.connect(a,0,b,0,CableKind::Straight);int neighbor=rack_layout(p.snapshot())[b];
        Transform3D bad;bad.position={100,-100,1.234567};bad.rotation={45,90,180};bad.scale={8,2,4};p.transform_device(a,bad);
        auto t=p.physical_scene().devices.at(p.snapshot().devices[a].ref_id);mounted(p.snapshot(),a,t);
        check(rack_layout(p.snapshot())[b]==neighbor,"moving one rack component shifted another");
        for(double height:{-1000000.,1000000.,rack_unit_center(neighbor,2)}) {
            bad.position[2]=height;p.transform_device(a,bad);t=p.physical_scene().devices.at(p.snapshot().devices[a].ref_id);mounted(p.snapshot(),a,t);
            auto slots=rack_layout(p.snapshot());check(slots[a]+2<=slots[b] || slots[b]+2<=slots[a],"rack unit placement overlapped another component");
        }
        p.move_device(a,99999,70+(8-1)*rack_map_unit,true);mounted(p.snapshot(),a,p.physical_scene().devices.at(p.snapshot().devices[a].ref_id));
        auto file=dir/"rack.ptre";p.save(file.string());NetworkProject reopened;reopened.open(file.string());mounted(reopened.snapshot(),a,reopened.physical_scene().devices.at(reopened.snapshot().devices[a].ref_id));
        // Earlier scene files could contain detached transforms; loading repairs
        // those overrides without changing the imported source rack inventory.
        auto files=decode_zip(read(file));PhysicalScene corrupt=reopened.physical_scene();corrupt.devices[reopened.snapshot().devices[a].ref_id]=bad;files["scene/physical.xml"]=encode_physical_scene(corrupt);
        std::ofstream(dir/"legacy.ptre",std::ios::binary)<<encode_zip(files);NetworkProject legacy;legacy.open((dir/"legacy.ptre").string());
        mounted(legacy.snapshot(),a,legacy.physical_scene().devices.at(legacy.snapshot().devices[a].ref_id));check(!legacy.dirty(),"legacy scene repair dirtied network");
        NetworkProject full;int full_rack=add_rack(full);for(int n=0;n<21;++n)full.add_device(DeviceTemplate::Switch,160,70,"root",full_rack);
        auto revision=full.revision();bool rejected=false;try{full.add_device(DeviceTemplate::PC,160,70,"root",full_rack);}catch(const std::exception&){rejected=true;}
        check(rejected && full.revision()==revision && full.snapshot().devices.size()==21,"overfull rack placement was not transactional");
        Simulator sim(p.snapshot());PktRenderer r;check(r.init("Rack and connections",1600,950),"GL init failed");r.set_scene(sim.net(),p.snapshot());r.set_project(p);r.set_mode(PktRenderer::Mode::Paused);r.set_3d_view(true);r.enter_location(rack);r.select(a);r.center_on(a);frames(r,sim);
        double x,y;check(!r.gizmo_handle_screen_pos(0,x,y) && !r.gizmo_handle_screen_pos(1,x,y) && !r.gizmo_handle_screen_pos(4,x,y),"rack exposed lateral gizmo handles");
        r.set_gizmo_mode(PktRenderer::GizmoMode::Scale);check(r.gizmo_handle_screen_pos(2,x,y),"rack lost its vertical move handle");
        auto before=rack_layout(p.snapshot());auto generation=sim.generation();revision=p.revision();r.debug_move(x,y);frames(r,sim,1);r.debug_mouse_button(GLFW_MOUSE_BUTTON_LEFT,true);r.debug_move(x+60,y-45);frames(r,sim);
        Transform3D preview;check(r.debug_device_transform3d(a,preview),"rack preview missing");check(p.revision()==revision,"gizmo preview modified project before release");
        check(std::abs(preview.position[0]-1.6)<1e-7 && std::abs(preview.position[1]+1)<1e-7,"gizmo preview left rack rails");
        double unit=(rack_top-preview.position[2])/rack_unit_height-rack_device_units(p.snapshot().devices[a])*.5+1;check(std::abs(unit-std::round(unit))<1e-7,"preview was not unit-snapped");
        auto path=r.debug_wire_path3d(a,b);Vec3 anchor;check(r.debug_port_anchor3d(a,"GigabitEthernet0/1",anchor) && length(path.front()-anchor)<1e-9,"cable disconnected while previewing a rack move");
        r.debug_mouse_button(GLFW_MOUSE_BUTTON_LEFT,false);frames(r,sim);mounted(p.snapshot(),a,p.physical_scene().devices.at(p.snapshot().devices[a].ref_id));check(sim.generation()==generation,"rack move restarted simulation");
        p.undo();frames(r,sim);check(rack_layout(p.snapshot())==before,"rack unit drag was not a single Undo step");p.redo();frames(r,sim);
        r.device_screen_pos(a,x,y);r.debug_move(x,y);frames(r,sim,1);r.debug_drag(x,y,x+160,y+35);frames(r,sim);mounted(p.snapshot(),a,p.physical_scene().devices.at(p.snapshot().devices[a].ref_id));
        if(argc>1){r.frame(sim,0);r.grab_frame_bmp((std::string(argv[1])+"-rack.bmp"));}
        // Multi-row sockets and transformed equipment use exactly the same
        // anchor positions as the visible port geometry.
        NetworkProject ports;int sw=ports.add_device(DeviceTemplate::Switch,300,100),pc=ports.add_device(DeviceTemplate::PC,100,100);auto& device=ports.document().snapshots[0].devices[sw];device.ports.clear();
        for(int n=0;n<56;++n){Port port;port.name="GigabitEthernet0/"+std::to_string(n);port.kind="eCopperGigabitEthernet";port.power="true";device.ports.push_back(port);}
        ports.connect(pc,0,sw,49,CableKind::Straight);Transform3D pose;pose.position={3,-1,.5};pose.rotation={20,35,140};pose.scale={1.2,.7,1.4};ports.transform_device(sw,pose);
        Simulator port_sim(ports.snapshot());r.set_scene(port_sim.net(),ports.snapshot());r.set_project(ports);r.enter_location(0);frames(r,port_sim);
        path=r.debug_wire_path3d(pc,sw);check(r.debug_port_anchor3d(sw,"Gi0/49",anchor),"multi-row port anchor missing");
        double ph=std::min(.022,.07*.65/3);Vec3 local{(-.49*.425+(49%24+.5)*(.49*.85/24))*1.2,(-.30/2-.014-.0065)*.7,(49/24-1)*ph*1.25*1.4};
        auto expected=vec(pose.position)+rotate3(local,pose.rotation);check(length(anchor-expected)<1e-9 && length(path.back()-expected)<1e-9,"transformed cable end did not meet its socket face");
        if(argc>1){r.frame(port_sim,0);r.grab_frame_bmp(std::string(argv[1])+"-ports.bmp");}
        // A real simulator association must remain wireless: no cable path or
        // connector mesh, while airborne packet playback still works.
        NetworkProject wifi;int ap=wifi.add_device(DeviceTemplate::AccessPoint,300,100),laptop=wifi.add_device(DeviceTemplate::Laptop,500,250),host=wifi.add_device(DeviceTemplate::PC,100,250);wifi.connect(host,0,ap,0,CableKind::Straight);
        auto ip=wifi.configured_port(host,0);ip.ip="192.168.1.2";ip.subnet="255.255.255.0";wifi.update_port(host,0,ip);
        ip=wifi.configured_port(laptop,1);ip.ip="192.168.1.3";ip.subnet="255.255.255.0";wifi.update_port(laptop,1,ip);
        Simulator wireless(wifi.snapshot());r.set_scene(wireless.net(),wifi.snapshot());r.set_project(wifi);r.enter_location(0);r.fit_scene();frames(r,wireless);
        check(r.wireless_association_count3d()==1 && r.debug_wire_path3d(ap,laptop).empty() && !r.debug_wire_path3d(host,ap).empty(),"Wi-Fi association generated a physical cable or hid copper");
        check(!r.debug_port_anchor3d(ap,"Wireless0",anchor),"radio got a cable socket");
        check(wireless.send_to_ip(host,Ipv4Addr::from_dotted("192.168.1.3"),L7Kind::ICMP)>0,"Wi-Fi ping could not start");r.set_mode(PktRenderer::Mode::Follow);r.set_hop_seconds(.05f);
        for(int n=0;n<200 && !wireless.idle();++n){r.frame(wireless,.25);r.swap();}
        bool delivered=false;for(const auto& event:wireless.events())if(event.type.rfind("delivered: ICMP echo reply",0)==0)delivered=true;check(delivered,"airborne playback broke wireless simulation");
        // Check actual pixel coverage, not just path coordinates: an uncabled
        // low-resolution tube previously disappeared between MSAA samples.
        r.frame(wireless,0);auto copper=r.debug_wire_path3d(host,ap);Vec3 sa,sb;double longest=0;
        for(size_t n=1;n<copper.size();++n){double ax,ay,bx,by;if(r.debug_world_screen3d(copper[n-1],ax,ay) && r.debug_world_screen3d(copper[n],bx,by) && std::hypot(ax-bx,ay-by)>longest){longest=std::hypot(ax-bx,ay-by);sa=copper[n-1];sb=copper[n];}}
        check(longest>30,"no exposed copper segment for pixel check");int covered=0;glPixelStorei(GL_PACK_ALIGNMENT,1);
        for(int n=0;n<20;++n){double x,y;auto point=sa+(sb-sa)*(.15+.7*n/19.);check(r.debug_world_screen3d(point,x,y),"wire projection failed");unsigned char pixels[27];glReadPixels(int(std::round(x))-1,950-int(std::round(y))-2,3,3,GL_RGB,GL_UNSIGNED_BYTE,pixels);bool blue=false;
            for(int p=0;p<27;p+=3)if(int(pixels[p+2])>int(pixels[p])+25 && int(pixels[p+2])>int(pixels[p+1])+10)blue=true;
            if(blue)++covered;
        }
        check(covered>=18,"thin copper cable rendered as disconnected fragments");
        if(argc>1){r.frame(wireless,0);r.grab_frame_bmp(std::string(argv[1])+"-wifi.bmp");}
        check(r.debug_wire_path3d(ap,laptop).empty() && glGetError()==GL_NO_ERROR,"wireless playback drew a cable or caused a GL error");r.shutdown();fs::remove_all(dir);
        std::cout<<"PASS rack rails, unit occupancy/bounds, full racks, legacy repair, live gizmos, Undo, exact multi-row socket anchors and wireless-only playback\n";
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';if(directory)fs::remove_all(directory);return 1;}
}
