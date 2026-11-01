#include "pkt_renderer.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <iostream>
#include <stdexcept>
#include <cstring>
using namespace pkt;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static void frames(PktRenderer& r,Simulator& s,int n=3){for(int i=0;i<n;++i){r.frame(s,0);r.swap();}}
static void click(PktRenderer& r,Simulator& s,double x,double y){r.debug_move(x,y);frames(r,s,1);r.debug_click(x,y);frames(r,s);}
static ImGuiWindow* properties(){auto* w=ImGui::FindWindowByName("Device properties");check(w && w->Active,"double click did not open configuration");return w;}
static void tab(PktRenderer& r,Simulator& s,const char* name) {
    auto* w=properties();auto* bar=ImGui::GetCurrentContext()->TabBars.GetByKey(w->GetID("Configuration tabs"));check(bar,"configuration tabs not found");
    for(auto& item:bar->Tabs)if(std::strcmp(ImGui::TabBarGetTabName(bar,&item),name)==0){click(r,s,bar->BarRect.Min.x+item.Offset+item.Width/2,bar->BarRect.GetCenter().y);return;}
    throw std::runtime_error("tab not found");
}
static void type(PktRenderer& r,Simulator& s,double x,double y,const char* text) {
    click(r,s,x,y);auto& io=ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);frames(r,s,1);
    io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8(text);frames(r,s);
}
static void imported_ui(const char* file,const char* screenshot) {
    NetworkProject p;p.open(file);int selected=-1;
    for(const auto& d:p.snapshot().devices)if(d.kind=="MultiLayerSwitch"){selected=d.index;break;}
    check(selected>=0,"import fixture has no multilayer switch");
    Simulator sim(p.snapshot());PktRenderer r;check(r.init("Imported configuration UI",1600,950),"OpenGL initialization failed");ImGui::GetIO().IniFilename=nullptr;
    r.set_scene(sim.net(),p.snapshot());r.set_project(p);r.set_mode(PktRenderer::Mode::Paused);r.center_on(selected);frames(r,sim);
    double x,y;check(r.device_screen_pos(selected,x,y),"imported switch missing");click(r,sim,x,y);click(r,sim,x,y);properties();tab(r,sim,"Saved settings");
    int tables=0;auto& pool=ImGui::GetCurrentContext()->Tables;for(int i=0;i<pool.GetBufSize();++i)if(pool.Buf[i].OuterWindow==properties() && pool.Buf[i].LastFrameActive==ImGui::GetFrameCount())++tables;
    check(tables>=2,"saved interfaces and VLAN tables were not rendered");
    check(!p.dirty(),"viewing imported settings changed the project");
    if(screenshot){r.frame(sim,0);check(r.grab_frame_bmp(screenshot),"import screenshot failed");r.swap();}
    tab(r,sim,"IOS configuration");
    std::cout<<"PASS actual imported UI: multilayer switch selection, saved MAC/IP/VLAN tables and IOS without mutating imported data\n";
}
int main(int argc,char** argv){try {
    if(argc>2 && std::string(argv[1])=="--import"){imported_ui(argv[2],argc>3?argv[3]:nullptr);return 0;}

    NetworkProject p;int router=p.add_device(DeviceTemplate::Router,0,0),host=p.add_device(DeviceTemplate::PC,300,0);p.connect(router,0,host,0,CableKind::Straight);
    Simulator sim(p.snapshot());PktRenderer r;check(r.init("Configuration UI",1600,950),"OpenGL initialization failed");ImGui::GetIO().IniFilename=nullptr;r.set_scene(sim.net(),p.snapshot());r.set_project(p);r.set_mode(PktRenderer::Mode::Paused);frames(r,sim);
    double x,y;check(r.device_screen_pos(router,x,y),"router missing");click(r,sim,x,y);click(r,sim,x,y);properties();
    tab(r,sim,"Interfaces");
    if(argc>1){r.frame(sim,0);r.grab_frame_bmp(argv[1]);r.swap();}
    auto* w=properties();
    type(r,sim,w->Pos.x+100,w->Pos.y+327,"192.168.1.1");
    type(r,sim,w->Pos.x+100,w->Pos.y+350,"255.255.255.0");
    click(r,sim,w->Pos.x+60,w->Pos.y+396);
    check(p.configured_port(router,0).ip=="192.168.1.1" && sim.net().devices[router].ifaces[0].ip.str()=="192.168.1.1","interface form did not apply IPv4 settings to simulator");
    click(r,sim,w->Pos.x+16,w->Pos.y+280);click(r,sim,w->Pos.x+60,w->Pos.y+396);
    check(!sim.net().devices[router].ifaces[0].up,"Port enabled checkbox had no effect");
    tab(r,sim,"IOS configuration");
    type(r,sim,w->Pos.x+100,w->Pos.y+170,"interface Gi0/0\n description configured-through-ui\nip address 192.168.1.1 255.255.255.0\nno shutdown\nexit\n");
    click(r,sim,w->Pos.x+60,w->Pos.y+501);
    check(sim.net().devices[router].ifaces[0].up && p.configured_port(router,0).power=="true","IOS editor did not reenable a disabled native interface");
    check(sim.send_icmp(router,host)==1,"UI-configured router could not send ping");sim.run_for(1000000);
    bool reply=false;for(const auto& event:sim.events())if(event.type.rfind("delivered: ICMP echo reply",0)==0)reply=true;check(reply,"UI-configured router ping did not complete");
    if(argc>1){r.frame(sim,0);r.grab_frame_bmp(std::string(argv[1])+"-ios.bmp");r.swap();}
    tab(r,sim,"Routing");tab(r,sim,"General");
    std::cout<<"PASS actual UI: double-click router, configuration tabs, enter IPv4/mask, apply, disable port, paste IOS/no shutdown and ping\n";
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
