#include "pkt_renderer.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <unistd.h>
using namespace pkt;
namespace fs=std::filesystem;
static void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
static void frames(PktRenderer& r,Simulator& sim,int n=3){for(int i=0;i<n;++i){r.frame(sim,0);r.swap();}}
static void click(PktRenderer& r,Simulator& sim,double x,double y){r.debug_move(x,y);frames(r,sim,1);r.debug_click(x,y);frames(r,sim);}
static ImGuiWindow* window(const char* name){auto* w=ImGui::FindWindowByName(name);check(w && w->Active,name);return w;}
static void bottom_button(PktRenderer& r,Simulator& sim,ImGuiWindow* w,double x){click(r,sim,w->Pos.x+x,w->Pos.y+w->Size.y-ImGui::GetStyle().WindowPadding.y-ImGui::GetFrameHeight()/2);}
int main(){char temporary[]="/tmp/pkt-editor-test-XXXXXX";char* directory=mkdtemp(temporary);try{
    check(directory,"cannot create test directory");
    NetworkProject project;Simulator sim(project.snapshot());PktRenderer renderer;
    check(renderer.init("Editor regression",1600,950),"OpenGL initialization failed");renderer.set_scene(sim.net(),project.snapshot());renderer.set_project(project);renderer.set_mode(PktRenderer::Mode::Paused);frames(renderer,sim);
    renderer.set_place_tool(DeviceTemplate::PC);click(renderer,sim,500,300);click(renderer,sim,850,300);
    renderer.set_place_tool(DeviceTemplate::Switch);click(renderer,sim,675,500);
    check(project.snapshot().devices.size()==3 && sim.net().devices.size()==3,"canvas tool did not add devices and refresh simulation");
    for(int dev:{0,1}){
        renderer.set_cable_tool(dev==0?CableKind::Straight:CableKind::CrossOver);
        double ax,ay,bx,by;check(renderer.device_screen_pos(dev,ax,ay) && renderer.device_screen_pos(2,bx,by),"editor device is not visible");
        click(renderer,sim,ax,ay);click(renderer,sim,bx,by);
        auto* modal=window("Connect devices");bottom_button(renderer,sim,modal,63);
    }
    check(project.snapshot().links.size()==2 && sim.net().links.size()==2,"UI port picker did not connect cables");
    check(sim.send_icmp(0,1)==1,"native editor network could not send a packet");sim.run_for(1000000);
    bool delivered=false;for(auto& event:sim.events())if(event.type.rfind("delivered: ICMP echo reply",0)==0)delivered=true;
    check(delivered,"UI-created LAN failed to deliver ping");
    // Device drags update saved geometry without clearing the packet state.
    renderer.set_place_tool(DeviceTemplate::PC); // switch back through the actual palette button
    click(renderer,sim,163,200);
    double dx,dy;renderer.device_screen_pos(0,dx,dy);renderer.debug_move(dx,dy);frames(renderer,sim,1);
    auto old_position=project.snapshot().devices[0].position;auto clock=sim.now();auto generation=sim.generation();
    renderer.debug_drag(dx,dy,dx+45,dy+35);frames(renderer,sim);
    check(project.snapshot().devices[0].position!=old_position && sim.now()==clock && sim.generation()==generation,"dragging a device lost its geometry or reset traffic");
    auto file=fs::path(directory)/"editor.ptre";project.save(file.string());
    renderer.choose_file(true);frames(renderer,sim);auto* browser=window("Network files");
    click(renderer,sim,browser->Pos.x+58,browser->Pos.y+506);
    auto* replace=window("Replace project?");bottom_button(renderer,sim,replace,36);
    check(ImGui::GetCurrentContext()->OpenPopupStack.Size==0,"save modal did not close");
    check(!window("Devices")->Hidden,"editor did not recover after save dialog");
    // Undo/redo remain effective when the renderer is bound to a mutable model.
    project.remove_device(2);frames(renderer,sim);check(sim.net().devices.size()==2 && sim.net().links.empty(),"device delete left stale simulation links");
    project.undo();frames(renderer,sim);check(sim.net().links.size()==2,"undo did not restore simulation");
    // File > New should protect unsaved work with the actual UI modal.
    click(renderer,sim,25,17);
    auto& stack=ImGui::GetCurrentContext()->OpenPopupStack;check(!stack.empty() && stack.back().Window,"File menu failed to open");
    auto* menu=stack.back().Window;click(renderer,sim,menu->Pos.x+70,menu->Pos.y+14);
    auto* unsaved=window("Unsaved changes");bottom_button(renderer,sim,unsaved,166);
    check(project.snapshot().devices.empty() && sim.net().devices.empty(),"New did not discard the old network");
    // Use the real file picker to reopen the only file in its directory.
    // Empty projects start in cwd, so type the saved absolute path into Filename.
    renderer.choose_file();frames(renderer,sim);browser=window("Network files");
    click(renderer,sim,browser->Pos.x+200,browser->Pos.y+465);
    ImGui::GetIO().AddInputCharactersUTF8(file.c_str());frames(renderer,sim);
    click(renderer,sim,browser->Pos.x+58,browser->Pos.y+506);
    check(project.snapshot().devices.size()==3 && sim.net().links.size()==2,"file selector did not reopen native project");
    std::cout<<"PASS actual editor UI: canvas placement, typed cable dialog, ping, save/overwrite, delete/undo, unsaved changes, New and file-selector Open\n";
    fs::remove_all(directory);
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";if(directory)fs::remove_all(directory);return 1;}}
