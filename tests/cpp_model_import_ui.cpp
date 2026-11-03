#include "pkt_renderer.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unistd.h>
using namespace pkt;
namespace fs=std::filesystem;
static void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
static void frames(PktRenderer& r,Simulator& sim,int n=3){while(n--){r.frame(sim,0);r.swap();}}
static void click(PktRenderer& r,Simulator& sim,double x,double y){r.debug_move(x,y);frames(r,sim,1);r.debug_click(x,y);frames(r,sim);}
static ImGuiWindow* window(const char* name){auto w=ImGui::FindWindowByName(name);check(w && w->Active,name);return w;}
static float width(const char* label){return ImGui::CalcTextSize(label).x+2*ImGui::GetStyle().FramePadding.x;}
static void import(PktRenderer& r,Simulator& sim,const char* dialog,const fs::path& path){auto w=window(dialog);click(r,sim,w->Pos.x+200,w->Pos.y+465);ImGui::GetIO().AddInputCharactersUTF8(path.c_str());frames(r,sim);click(r,sim,w->Pos.x+58,w->Pos.y+506);check(!ImGui::FindWindowByName(dialog)->Active,"import dialog stayed open");}
static float last_row(ImGuiWindow* tools){return tools->Pos.y+ImGui::GetStyle().WindowPadding.y+ImGui::GetFrameHeight()+4*(ImGui::GetFrameHeight()+ImGui::GetStyle().ItemSpacing.y)+ImGui::GetFrameHeight()/2;}
int main(int argc,char** argv){char tmp[]="/tmp/pkt-model-ui-XXXXXX";auto directory=mkdtemp(tmp);
    try {check(directory && argc>1,"missing directory/source path");fs::path dir=directory;bool ply=argc>3 && std::string(argv[3])=="--ply";auto source=dir/(ply?"shape.ply":"shape.obj");
        std::ofstream(source)<<"v -1 0 -1\nv 1 0 -1\nv 1 0 1\nv -1 0 1\nv 0 1.5 0\ng sides\nf 1 5 2\nf 2 5 3\nf 3 5 4\nf 4 5 1\ng base\nf 4 3 2 1\n";
        if(ply)std::ofstream(source)<<"ply\nformat ascii 1.0\nelement vertex 5\nproperty float x\nproperty float y\nproperty float z\nproperty uchar red\nproperty uchar green\nproperty uchar blue\nproperty float u\nproperty float v\nelement face 5\nproperty list uchar int vertex_indices\nend_header\n-1 0 -1 255 0 0 0 0\n1 0 -1 0 255 0 1 0\n1 0 1 0 0 255 1 1\n-1 0 1 255 255 0 0 1\n0 1.5 0 255 255 255 .5 .5\n3 0 4 1\n3 1 4 2\n3 2 4 3\n3 3 4 0\n4 3 2 1 0\n";
        fs::copy_file(fs::path(argv[1])/"assets/textures/wood.png",dir/"texture.png");
        NetworkProject project;auto pc=project.add_device(DeviceTemplate::PC,100,100);Simulator sim(project.snapshot());PktRenderer r;
        check(r.init("Model import UI",1600,950),"GL init failed");r.set_scene(sim.net(),project.snapshot());r.set_project(project);r.set_mode(PktRenderer::Mode::Paused);r.set_3d_view(true);frames(r,sim);auto generation=sim.generation();
        auto tools=window("Physical scene objects");auto& style=ImGui::GetStyle();
        click(r,sim,tools->Pos.x+style.WindowPadding.x+width("Add cube")+style.ItemSpacing.x+width("Import model...")/2,tools->Pos.y+37);
        import(r,sim,"3D models",source);check(project.physical_scene().cubes.size()==1,"scene import control failed");auto id=r.selected_cube();check(!id.empty(),"imported model not selected");
        auto cube=project.physical_scene().cubes[0];cube.transform.position={4,-2,1};project.update_scene_cube(cube);r.fit_scene();frames(r,sim);
        double x,y;check(r.cube_screen_pos(id,x,y),"model not projected");click(r,sim,x,y);check(r.selected_cube()==id,"imported model picking failed");
        tools=window("Physical scene objects");click(r,sim,tools->Pos.x+style.WindowPadding.x+width("Apply transform")+width("Delete model")+width("Materials...")+3*style.ItemSpacing.x+width("Part textures...")/2,last_row(tools));
        auto& stack=ImGui::GetCurrentContext()->OpenPopupStack;check(!stack.empty(),"part dialog did not open");auto parts=stack.back().Window;ImGuiWindow* child=nullptr;
        for(auto w:ImGui::GetCurrentContext()->Windows)if(w->ParentWindow==parts && (w->Flags&ImGuiWindowFlags_ChildWindow))child=w;
        check(child,"part list missing");click(r,sim,child->Pos.x+50,child->Pos.y+style.WindowPadding.y+ImGui::GetTextLineHeightWithSpacing()+ImGui::GetFrameHeight()/2);
        import(r,sim,"PNG images",dir/"texture.png");check(project.physical_scene().cubes[0].textures.count(0),"part texture UI failed");
        check(r.device_screen_pos(pc,x,y),"device not projected");click(r,sim,x,y);check(r.selected_device()==pc,"device picking failed");tools=window("Physical scene objects");
        click(r,sim,tools->Pos.x+style.WindowPadding.x+width("Apply transform")+style.ItemSpacing.x+width("Custom model...")/2,last_row(tools));
        import(r,sim,"3D models",source);check(bool(project.device_model(pc)),"device model UI failed");check(sim.generation()==generation,"visual edits reset simulation");
        check(glGetError()==GL_NO_ERROR,"OpenGL error drawing imported models");project.save((dir/"portable.ptre").string());fs::remove(source);fs::remove(dir/"texture.png");NetworkProject reopened;reopened.open((dir/"portable.ptre").string());
        Simulator restored(reopened.snapshot());r.set_scene(restored.net(),reopened.snapshot());r.set_project(reopened);r.set_3d_view(true);r.fit_scene();frames(r,restored);check(reopened.device_model(pc) && r.texture_count()>0 && glGetError()==GL_NO_ERROR,"portable models did not render");
        if(argc>2)r.grab_frame_bmp(argv[2]);r.shutdown();fs::remove_all(dir);std::cout<<"model import UI OK\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';if(directory)fs::remove_all(directory);return 1;}
}
