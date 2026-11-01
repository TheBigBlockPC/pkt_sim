#include "pkt_renderer.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <unistd.h>
using namespace pkt;
static void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
static void frames(PktRenderer& r,Simulator& s,int n=3){for(int i=0;i<n;++i){r.frame(s,0);r.swap();}}
static void click(PktRenderer& r,Simulator& s,double x,double y){r.debug_move(x,y);frames(r,s,1);r.debug_click(x,y);frames(r,s);}
static void drag(PktRenderer& r,Simulator& s,double x,double y,double ex,double ey){r.debug_move(x,y);frames(r,s,1);r.debug_drag(x,y,ex,ey);frames(r,s);}
static bool close(double a,double b){return std::abs(a-b)<1e-7;}
static int location(NetworkProject& p,const std::string& name,const std::string& kind,int parent) {
    auto& ws=p.document().snapshots[0].physical;PhysicalNode node;node.index=int(ws.nodes.size());node.name=name;node.kind=kind;node.parent=parent;node.uuid="native:"+name;node.uuid_path=ws.nodes[parent].uuid_path;node.uuid_path.push_back(node.uuid);ws.nodes[parent].children.push_back(node.index);ws.nodes.push_back(node);return node.index;
}
static bool inside(Vec3 p,const Transform3D& t,Vec3 size) {
    auto local=rotate3(p-vec(t.position),t.rotation,true);
    return std::abs(local.x)<size.x*t.scale[0]/2-.001 && std::abs(local.y)<size.y*t.scale[1]/2-.001 && std::abs(local.z)<size.z*t.scale[2]/2-.001;
}
int main(int argc,char** argv) {
    char tmp[]="/tmp/pkt-physical-tools-XXXXXX";auto directory=mkdtemp(tmp);
    try {
        check(directory,"temporary directory failed");
        NetworkProject project;Transform3D t;t.position={1,-1,.6};t.rotation={15,25,10};t.scale={1.1,.8,1};
        auto id=project.add_scene_cube("native:lab",t);Simulator sim(project.snapshot());PktRenderer r;
        check(r.init("Physical tools regression",1600,950),"GL init failed");r.set_scene(sim.net(),project.snapshot());r.set_project(project);r.set_mode(PktRenderer::Mode::Paused);r.set_3d_view(true);frames(r,sim);
        double x,y,cx,cy;r.cube_screen_pos(id,cx,cy);click(r,sim,cx,cy);check(r.selected_cube()==id,"cube selection failed");
        auto generation=sim.generation();
        // Screen-space Z translation must change only world Z, with one undo step.
        check(r.gizmo_handle_screen_pos(2,x,y),"Z move handle unavailable");drag(r,sim,x,y,x,y-45);
        auto moved=project.physical_scene().cubes[0].transform;
        check(moved.position[2]>t.position[2]+.1 && close(moved.position[0],t.position[0]) && close(moved.position[1],t.position[1]),"Z gizmo did not constrain translation");
        check(sim.generation()==generation,"gizmo restarted traffic");project.undo();frames(r,sim);check(project.physical_scene().cubes[0].transform.position==t.position,"one undo did not restore gizmo drag");
        check(r.gizmo_handle_screen_pos(4,x,y),"XZ plane handle unavailable");drag(r,sim,x,y,x+25,y-20);
        moved=project.physical_scene().cubes[0].transform;
        check(!close(moved.position[0],t.position[0]) && !close(moved.position[2],t.position[2]) && close(moved.position[1],t.position[1]),"move plane changed the wrong axes");
        project.undo();frames(r,sim);
        r.set_gizmo_mode(PktRenderer::GizmoMode::Rotate);frames(r,sim);
        check(r.gizmo_handle_screen_pos(2,x,y),"Z rotation ring unavailable");r.cube_screen_pos(id,cx,cy);
        double a=.4,ex=cx+(x-cx)*std::cos(a)-(y-cy)*std::sin(a),ey=cy+(x-cx)*std::sin(a)+(y-cy)*std::cos(a);
        drag(r,sim,x,y,ex,ey);auto rotated=project.physical_scene().cubes[0].transform;
        if(std::abs(rotated.rotation[2]-t.rotation[2])<=1 || !close(rotated.rotation[0],t.rotation[0]) || !close(rotated.rotation[1],t.rotation[1]))std::cerr<<"Rotation after drag: "<<rotated.rotation[0]<<", "<<rotated.rotation[1]<<", "<<rotated.rotation[2]<<"\n";
        check(std::abs(rotated.rotation[2]-t.rotation[2])>1 && close(rotated.rotation[0],t.rotation[0]) && close(rotated.rotation[1],t.rotation[1]) && rotated.position==t.position,"rotation ring changed the wrong transform");
        project.undo();frames(r,sim);
        r.set_gizmo_mode(PktRenderer::GizmoMode::Scale);frames(r,sim);
        check(r.gizmo_handle_screen_pos(0,x,y),"local X scale handle unavailable");drag(r,sim,x,y,x+35,y);
        auto scaled=project.physical_scene().cubes[0].transform;
        check(std::abs(scaled.scale[0]-t.scale[0])>.05 && close(scaled.scale[1],t.scale[1]) && close(scaled.scale[2],t.scale[2]) && scaled.rotation==t.rotation,"local scale changed other axes");
        project.undo();frames(r,sim);
        check(r.gizmo_handle_screen_pos(3,x,y),"uniform scale handle unavailable");drag(r,sim,x,y,x+30,y-20);
        scaled=project.physical_scene().cubes[0].transform;
        check(scaled.scale[0]>t.scale[0] && close(scaled.scale[0]/t.scale[0],scaled.scale[1]/t.scale[1]) && close(scaled.scale[0]/t.scale[0],scaled.scale[2]/t.scale[2]),"uniform scale ratios changed");
        project.undo();frames(r,sim);
        r.set_gizmo_mode(PktRenderer::GizmoMode::Move);frames(r,sim);check(r.gizmo_handle_screen_pos(2,x,y),"cancel handle unavailable");
        r.debug_move(x,y);frames(r,sim,1);auto revision=project.revision();r.debug_mouse_button(GLFW_MOUSE_BUTTON_LEFT,true);r.debug_move(x,y-45);frames(r,sim);
        r.debug_key(GLFW_KEY_ESCAPE);r.debug_mouse_button(GLFW_MOUSE_BUTTON_LEFT,false);frames(r,sim);
        check(project.revision()==revision && project.physical_scene().cubes[0].transform.position==t.position && r.selected_cube()==id,"Escape committed or deselected a gizmo drag");
        // Toggle the real snap checkbox and verify a quantized gizmo drag.
        click(r,sim,618,103);check(r.gizmo_handle_screen_pos(2,x,y),"snap handle unavailable");drag(r,sim,x,y,x,y-23);
        double snapped=project.physical_scene().cubes[0].transform.position[2]-t.position[2];
        check(snapped>.01 && close(snapped*10,std::round(snapped*10)),"gizmo snapping failed");
        project.undo();frames(r,sim);click(r,sim,618,103);
        // The same handles also manipulate real network equipment.
        int device=project.add_device(DeviceTemplate::Switch,300,100);frames(r,sim);r.select(device);r.center_on(device);frames(r,sim);
        check(r.gizmo_handle_screen_pos(2,x,y),"equipment Z handle unavailable");generation=sim.generation();drag(r,sim,x,y,x,y-30);
        check(project.physical_scene().devices.count(project.snapshot().devices[device].ref_id) && sim.generation()==generation,"equipment gizmo failed or restarted traffic");
        // Build a hierarchy with parent, sibling, descendant and unplaced peers.
        NetworkProject network;auto& ws=network.document().snapshots[0].physical;ws.nodes[0].name="Building";ws.nodes[0].kind="2";
        int office=location(network,"Office","3",0),closet=location(network,"Closet","3",0),rack=location(network,"Rack","4",closet);
        int pc=network.add_device(DeviceTemplate::PC,100,100,"root",office);
        int top=network.add_device(DeviceTemplate::Router,400,100,"root",0);
        int sw=network.add_device(DeviceTemplate::Switch,160,94,"root",rack);
        int sw2=network.add_device(DeviceTemplate::Switch,160,140,"root",rack);
        int room=network.add_device(DeviceTemplate::PC,100,250,"root",closet);
        int unplaced=network.add_device(DeviceTemplate::PC,200,100);network.document().snapshots[0].physical.placements[unplaced].node_index=-1;
        network.connect(unplaced,0,sw,3,CableKind::Straight);
        network.connect(pc,0,sw,0,CableKind::Straight);network.connect(sw,1,sw2,0,CableKind::Straight);network.connect(top,0,sw,2,CableKind::Straight);network.connect(room,0,sw2,1,CableKind::Straight);
        Transform3D upper,lower;upper.position={0,0,1.3};lower.position={0,0,1.18};network.transform_device(sw,upper);network.transform_device(sw2,lower);upper=network.constrain_device_transform(sw,upper);lower=network.constrain_device_transform(sw2,lower);
        Simulator network_sim(network.snapshot());r.set_scene(network_sim.net(),network.snapshot());r.set_project(network);r.enter_location(office);frames(r,network_sim);
        check(!r.debug_wire_path3d(pc,sw).empty(),"office-to-closet cable disappeared");
        check(r.debug_wire_path3d(top,sw).empty(),"unrelated remote cable leaked into office view");
        check(r.container_screen_pos(rack,x,y),"remote rack marker missing");click(r,network_sim,x,y);check(r.location()==rack,"remote marker did not navigate to destination");
        check(!r.debug_wire_path3d(sw,pc).empty() && !r.debug_wire_path3d(sw,top).empty() && !r.debug_wire_path3d(sw2,room).empty(),"rack lost sibling, ancestor or parent connections");
        check(!r.debug_wire_path3d(sw,unplaced).empty() && r.container_screen_pos(-2,x,y),"unplaced endpoint marker missing");
        auto path=r.debug_wire_path3d(sw,sw2);check(path.size()>2,"rack patch cable missing");
        upper.position[0]=lower.position[0]=1.6;upper.position[1]=lower.position[1]=-1;
        double min_z=std::min(path.front().z,path.back().z);
        for(size_t i=1;i<path.size();++i)for(int sample=0;sample<=8;++sample) {
            auto p=path[i-1]+(path[i]-path[i-1])*(sample/8.);
            check(p.z>=min_z-1e-6,"rack patch cable sagged below its connectors");
            check(!inside(p,upper,{.483,.38,.065}) && !inside(p,lower,{.483,.38,.065}),"rack cable intersected equipment");
        }
        Transform3D reversed;reversed.position={0,0,1.3};reversed.rotation={0,0,180};network.transform_device(sw,reversed);frames(r,network_sim);
        auto reversed_world=network.constrain_device_transform(sw,reversed);reversed_world.position[0]=1.6;reversed_world.position[1]=-1;
        check(reversed_world.rotation==std::array<double,3>{0,0,0},"rack rotation was not constrained");
        path=r.debug_wire_path3d(sw,sw2);
        for(size_t i=1;i<path.size();++i)for(int sample=0;sample<=8;++sample){auto p=path[i-1]+(path[i]-path[i-1])*(sample/8.);check(!inside(p,reversed_world,{.483,.38,.065}) && !inside(p,lower,{.483,.38,.065}),"rotated rack cable crossed a chassis");}
        r.select(sw);r.center_on(sw);frames(r,network_sim);
        if(argc>1){r.frame(network_sim,0);check(r.grab_frame_bmp(argv[1]),"screenshot failed");}
        // Both ends remain visible while browsing up and down the hierarchy.
        r.enter_location(0);frames(r,network_sim);check(!r.debug_wire_path3d(top,sw).empty(),"collapsed lower-level cable disappeared");
        r.set_3d_view(false);r.enter_location(office);frames(r,network_sim);check(r.container_screen_pos(rack,x,y),"2D external marker missing");click(r,network_sim,x,y);check(r.location()==rack,"2D external marker did not navigate");
        r.set_3d_view(true);r.enter_location(rack);frames(r,network_sim);
        check(r.container_screen_pos(-2,x,y),"3D unplaced marker missing");click(r,network_sim,x,y);if(r.location()!=-2)std::cerr<<"Unplaced marker landed in location "<<r.location()<<"\n";check(r.location()==-2 && !r.debug_wire_path3d(unplaced,sw).empty(),"unplaced marker navigation failed");
        r.set_3d_view(false);frames(r,network_sim);check(r.container_screen_pos(rack,x,y),"unplaced 2D view lost its remote rack");
        // Move/rotate/scale changes survive save/reopen with network topology.
        auto file=std::filesystem::path(directory)/"gizmos.ptre";project.save(file.string());NetworkProject restored;restored.open(file.string());check(restored.physical_scene().devices.size()==1 && restored.snapshot().devices.size()==1,"gizmo changes did not persist");
        r.frame(network_sim,0);check(glGetError()==GL_NO_ERROR,"OpenGL error drawing gizmos or portals");r.shutdown();std::filesystem::remove_all(directory);
        std::cout<<"PASS gizmo axes/planes/rotation/local and uniform scale, cancel, undo, equipment editing, rack clearance, hierarchy cables and portal navigation in 2D/3D\n";
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';if(directory)std::filesystem::remove_all(directory);return 1;}
}
