#include "pkt_renderer.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace pkt;
static void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
static void frames(PktRenderer& renderer,Simulator& sim,int count=3){for(int i=0;i<count;++i){renderer.frame(sim,0);renderer.swap();}}
static void click(PktRenderer& renderer,Simulator& sim,double x,double y){renderer.debug_move(x,y);frames(renderer,sim,1);renderer.debug_click(x,y);frames(renderer,sim);}
static void control(PktRenderer& renderer,Simulator& sim,const std::string& id){double x,y;check(renderer.debug_descriptor_control(id,x,y),("missing control: "+id).c_str());click(renderer,sim,x,y);}
int main(int argc,char** argv)try {
    NetworkProject project;Simulator sim(project.snapshot());PktRenderer renderer;
    check(renderer.init("Descriptor interaction regression",1600,950),"OpenGL init failed");
    check(renderer.device_catalog().devices.size()==6,"adjacent packaged device assets not discovered");
    const auto initial_textures=renderer.texture_count();
    renderer.set_scene(sim.net(),project.snapshot());renderer.set_project(project);renderer.set_mode(PktRenderer::Mode::Paused);frames(renderer,sim);
    renderer.set_place_device("cisco-2960-24tt-l");click(renderer,sim,700,380);
    check(project.snapshot().devices.size()==1 && project.snapshot().devices[0].ports.size()==27,"catalog canvas placement did not use descriptor ports");
    // Add an extra control by changing only the package UI definition.
    auto files=project.snapshot().devices[0].descriptor->files;
    auto layout=project.snapshot().devices[0].descriptor->layout;
    DescriptorJson custom={{"id","custom-power"},{"type","button"},{"label","Chassis power"},{"action","power-toggle"},{"description","Package-defined extra control"}};
    layout["controls"].insert(layout["controls"].begin(),custom);
    files["ui/layout.json"]=layout.dump();const auto bytes=encode_zip(files);
    auto descriptor=decode_device_descriptor(std::vector<uint8_t>(bytes.begin(),bytes.end()));
    project.create();project.add_device(descriptor,200,200);frames(renderer,sim);
    renderer.debug_key(256); // Escape cancels placement.
    double x,y;check(renderer.device_screen_pos(0,x,y),"device is not visible");
    click(renderer,sim,x,y);click(renderer,sim,x,y);
    auto* properties=ImGui::FindWindowByName("Device properties");check(properties && properties->Active,"double click did not open properties");
    control(renderer,sim,"custom-power");check(project.snapshot().devices[0].power=="false" && !sim.net().devices[0].ifaces[0].up,"package-defined button did not execute Lua and refresh simulation");
    project.undo();frames(renderer,sim);check(project.snapshot().devices[0].power=="true","UI interaction is not undoable");
    control(renderer,sim,"port:FastEthernet0/1");check(!sim.net().devices[0].ifaces[0].admin_up,"socket click ignored descriptor port interaction");
    control(renderer,sim,"reset");check(sim.net().devices[0].ifaces[0].admin_up,"descriptor reset did not enable ports");
    control(renderer,sim,"input:terminal");ImGui::GetIO().AddInputCharactersUTF8("show version");frames(renderer,sim);
    control(renderer,sim,"run:terminal");check(renderer.debug_descriptor_output("terminal").find("WS-C2960-24TT-L")!=std::string::npos,"terminal input did not run descriptor Lua");
    control(renderer,sim,"panel:rear");double cx,cy;check(renderer.debug_descriptor_control("port:Console",cx,cy),"rear panel socket UI not available");
    check(renderer.texture_count()>initial_textures,"descriptor SVG assets did not load as textures");
    renderer.set_physical_view(true);renderer.set_3d_view(true);frames(renderer,sim);
    Transform3D transform;check(renderer.debug_device_transform3d(0,transform),"descriptor chassis missing from 3D scene");
    Vec3 front,rear;check(renderer.debug_port_anchor3d(0,"FastEthernet0/1",front) && renderer.debug_port_anchor3d(0,"Console",rear),"descriptor socket anchors missing");
    check(front.y<transform.position[1] && rear.y>transform.position[1],"3D cables did not respect front/rear panel positions");
    renderer.set_3d_view(false);renderer.frame(sim,0);
    if(argc>1)check(renderer.grab_frame_bmp(argv[1]),"cannot save descriptor UI preview");
    std::cout<<"PASS actual descriptor UI: catalog placement, arbitrary package-defined control, Lua power/reset, clickable sockets, terminal, SVG artwork and front/rear 3D anchors\n";
    return 0;
}catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
