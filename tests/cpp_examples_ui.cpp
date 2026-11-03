#include "pkt_renderer.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <GLFW/glfw3.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include "temporary_directory.h"
using namespace pkt;
static void check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
static void frames(PktRenderer& r,Simulator& s,int n=3){for(int i=0;i<n;++i){r.frame(s,0);r.swap();}}
static void click(PktRenderer& r,Simulator& s,double x,double y){r.debug_move(x,y);frames(r,s,1);r.debug_click(x,y);frames(r,s);}
static ImGuiWindow* window(const char* name){auto* w=ImGui::FindWindowByName(name);check(w && w->Active,name);return w;}
static void bottom(PktRenderer& r,Simulator& s,ImGuiWindow* w,double x){click(r,s,w->Pos.x+x,w->Pos.y+w->Size.y-ImGui::GetStyle().WindowPadding.y-ImGui::GetFrameHeight()/2);}
int main(int argc,char** argv)try {
    auto temporary=pkt_test::temporary_directory("pkt-examples-ui-");struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{temporary};
    NetworkProject project;project.add_device(DeviceTemplate::PC,200,200);Simulator sim(project.snapshot());PktRenderer r;
    check(r.init("Examples UI regression",1600,950),"OpenGL init failed");r.set_scene(sim.net(),project.snapshot());r.set_project(project);r.set_mode(PktRenderer::Mode::Paused);frames(r,sim);
    // Open the actual top-bar button and cancel the unsaved-work prompt first.
    click(r,sim,140,17);auto* chooser=window("Built-in examples");
    // Selecting rows previews examples without closing the chooser or loading them.
    click(r,sim,chooser->Pos.x+75,chooser->Pos.y+85);chooser=window("Built-in examples");
    check(project.snapshot().devices.size()==1 && project.dirty() && !project.is_example(),"selecting an example changed the project before Load example");
    bottom(r,sim,chooser,75);
    auto* unsaved=window("Unsaved changes");bottom(r,sim,unsaved,270);
    check(project.snapshot().devices.size()==1 && project.dirty(),"cancel did not protect unsaved work");
    click(r,sim,140,17);chooser=window("Built-in examples");
    click(r,sim,chooser->Pos.x+75,chooser->Pos.y+68);chooser=window("Built-in examples");
    bottom(r,sim,chooser,75);unsaved=window("Unsaved changes");bottom(r,sim,unsaved,160);
    check(project.is_example() && project.example_id()=="lan-services" && sim.net().devices.size()==6,"chooser did not generate the example and refresh simulation");
    const auto count=project.snapshot().devices.size(),revision=project.revision();
    double x,y;check(r.device_screen_pos(0,x,y),"example switch not visible");
    r.debug_move(x,y);frames(r,sim,1);
    const auto position=project.snapshot().devices[0].position;r.debug_drag(x,y,x+50,y+35);frames(r,sim);
    check(project.snapshot().devices[0].position!=position && project.revision()>revision,"example canvas drag was blocked");
    r.set_place_tool(DeviceTemplate::PC);click(r,sim,750,450);check(project.snapshot().devices.size()==count+1,"example placement was blocked");
    r.debug_key(GLFW_KEY_ESCAPE);frames(r,sim);r.select(int(count));r.debug_key(GLFW_KEY_DELETE);frames(r,sim);check(project.snapshot().devices.size()==count,"example Delete was blocked");
    r.device_screen_pos(0,x,y);click(r,sim,x,y);click(r,sim,x,y);window("Device properties");
    double bx,by;check(r.debug_descriptor_control("power",bx,by),"descriptor controls missing");click(r,sim,bx,by);
    check(project.snapshot().devices[0].power=="false","example descriptor action was blocked");
    r.debug_descriptor_control("power",bx,by);click(r,sim,bx,by);check(project.snapshot().devices[0].power=="true","example power could not be restored");
    check(r.debug_descriptor_control("input:terminal",bx,by),"inspection terminal missing");click(r,sim,bx,by);ImGui::GetIO().AddInputCharactersUTF8("show version");frames(r,sim);
    r.debug_descriptor_control("run:terminal",bx,by);click(r,sim,bx,by);check(r.debug_descriptor_output("terminal").find("WS-C2960-24TT-L")!=std::string::npos,"example blocked inspection CLI");
    check(project.dirty() && project.path().empty(),"editing an example did not keep it an unsaved copy");
    const auto edited=encode_project(project.document(),project.name());
    // Save the edits through the normal file chooser, then reopen and reload.
    r.choose_file(true);frames(r,sim);auto* files=window("Network files");
    click(r,sim,files->Pos.x+200,files->Pos.y+465);ImGui::GetIO().AddKeyEvent(ImGuiKey_ModCtrl,true);ImGui::GetIO().AddKeyEvent(ImGuiKey_A,true);frames(r,sim,1);ImGui::GetIO().AddKeyEvent(ImGuiKey_A,false);ImGui::GetIO().AddKeyEvent(ImGuiKey_ModCtrl,false);
    const auto copy=(temporary/"example-copy.ptre").string();ImGui::GetIO().AddInputCharactersUTF8(copy.c_str());frames(r,sim);click(r,sim,files->Pos.x+58,files->Pos.y+506);
    check(!project.is_example() && std::filesystem::exists(copy),"Save copy did not create a regular project");
    NetworkProject reopened;reopened.open(copy);check(encode_project(reopened.document(),reopened.name())==edited,"Save copy lost example edits");
    project.add_device(DeviceTemplate::PC,800,500);frames(r,sim);check(project.dirty(),"copy did not accept edits");
    // Generate the rack scene with the same model path used by the chooser.
    project.load_example("rack-lab",r.device_catalog());r.set_project(project);frames(r,sim);
    // An external model load does not request a view reset; switch explicitly.
    r.set_3d_view(true);frames(r,sim);check(r.view_3d() && project.is_example(),"rack example could not be inspected in 3D");
    auto* objects=window("Physical scene objects");const auto cubes=project.physical_scene().cubes.size();
    click(r,sim,objects->Pos.x+45,objects->Pos.y+35);check(project.physical_scene().cubes.size()==cubes+1,"example 3D cube editing was blocked");
    if(argc>1){r.choose_example();frames(r,sim);r.frame(sim,0);check(r.grab_frame_bmp(argv[1]),"example chooser screenshot failed");}
    std::cout<<"PASS example chooser, unsaved cancel/discard, editable canvas/delete/actions, inspection terminal, save/reopen and 3D editing\n";
    return 0;
}catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
