#include "pkt_renderer.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <unistd.h>
using namespace pkt;
namespace fs=std::filesystem;
static void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
template<class F>static void rejects(F f,const char* why){try{f();}catch(const std::exception&){return;}throw std::runtime_error(why);}
static void frames(PktRenderer& r,Simulator& sim,int n=3){for(int i=0;i<n;++i){r.frame(sim,0);r.swap();}}
static void click(PktRenderer& r,Simulator& sim,double x,double y){r.debug_move(x,y);frames(r,sim,1);r.debug_click(x,y);frames(r,sim);}
static std::string read(const fs::path& path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv) {
    char tmp[]="/tmp/pkt-scene3d-XXXXXX";auto directory=mkdtemp(tmp);
    try {
        check(directory && argc>1,"missing test directory or source path");fs::path dir=directory;
        // Projection/rays must agree independently of OpenGL viewport scale.
        Camera3D camera;auto point=camera.eye+camera.forward()*5+camera.right()*.7+camera.up()*.3;
        double x,y;check(camera.project(point,225,78,945,682,x,y),"projection rejected visible point");
        auto ray=camera.ray(x,y,225,78,945,682);check(dot(ray,unit(point-camera.eye))>.999999,"camera ray and projection disagree");
        Transform3D rotated;rotated.position={0,0,0};rotated.rotation={0,0,45};rotated.scale={2,1,1};
        check(ray_box({0,-5,0},{0,1,0},rotated,{1,1,1})>0,"rotated/scaled box missed");
        check(ray_box({4,-5,0},{0,1,0},rotated,{1,1,1})<0,"ray hit empty space");
        NetworkProject project;int pc=project.add_device(DeviceTemplate::PC,150,100),sw=project.add_device(DeviceTemplate::Switch,300,300);
        project.connect(pc,0,sw,0,CableKind::Straight);
        auto simulation_revision=project.simulation_revision();auto network=encode_project(project.document(),project.name());
        Transform3D t;t.position={4,-1,.5};t.rotation={10,20,35};t.scale={.8,.6,1.3};
        auto id=project.add_scene_cube("native:lab",t);
        check(project.simulation_revision()==simulation_revision,"cube edit changed simulation revision");
        check(encode_project(project.document(),project.name())==network,"cube leaked into network data");
        auto c=project.physical_scene().cubes[0];c.name="Textured desk";c.texture="wood";project.update_scene_cube(c);
        auto png=dir/"source.png";fs::copy_file(fs::path(argv[1])/"assets/textures/wood.png",png);
        project.import_scene_texture(id,png.string());auto texture=project.physical_scene().cubes[0].texture,bytes=read(png);
        project.undo();check(project.physical_scene().cubes[0].texture=="wood","texture undo failed");
        check(project.simulation_revision()==simulation_revision,"scene undo reset simulation");
        project.redo();check(project.physical_scene().textures.at(texture)==bytes,"texture redo failed");
        auto package=dir/"scene.ptre";project.save(package.string());fs::remove(png);
        auto files=decode_zip(read(package));check(files.at(texture)==bytes && files.count("scene/physical.xml"),"scene or PNG missing from package");
        check(files.at("network.netsim").find("Textured desk")==std::string::npos,"scene objects serialized into network.netsim");
        NetworkProject reopened;reopened.open(package.string());check(reopened.physical_scene().cubes[0].transform.rotation==t.rotation && reopened.physical_scene().textures.at(texture)==bytes,"scene roundtrip failed");
        rejects([&]{reopened.save((dir/"lossy.netsim").string());},"standalone export silently lost scene");
        auto revision=reopened.revision();auto path=reopened.path();files.erase(texture);std::ofstream(dir/"broken.ptre",std::ios::binary)<<encode_zip(files);
        rejects([&]{reopened.open((dir/"broken.ptre").string());},"missing texture was accepted");
        check(reopened.revision()==revision && reopened.path()==path && reopened.physical_scene().cubes.size()==1,"failed open changed active scene");
        t.scale[0]=0;rejects([&]{project.add_scene_cube("native:lab",t);},"zero scale accepted");
        t.scale[0]=1;t.position[0]=std::numeric_limits<double>::quiet_NaN();rejects([&]{project.transform_device(0,t);},"non-finite position accepted");
        rejects([&]{decode_physical_scene("<PHYSICAL_SCENE version='2'/>");},"unknown scene version accepted");
        Simulator sim(reopened.snapshot());PktRenderer renderer;check(renderer.init("3D regression",1600,950),"GL init failed");
        renderer.set_scene(sim.net(),reopened.snapshot());renderer.set_project(reopened);renderer.set_mode(PktRenderer::Mode::Paused);renderer.set_3d_view(true);frames(renderer,sim);
        check(renderer.view_3d(),"3D toggle failed");
        double cx,cy;check(renderer.cube_screen_pos(id,cx,cy),"cube not projected");click(renderer,sim,cx,cy);
        check(renderer.selected_cube()==id,"3D cube picking failed");
        auto before=reopened.physical_scene().cubes[0].transform.position;auto generation=sim.generation();
        renderer.debug_drag(cx,cy,cx+40,cy+10);frames(renderer,sim);
        check(reopened.physical_scene().cubes[0].transform.position!=before && sim.generation()==generation,"cube drag failed or reset traffic");
        check(renderer.device_screen_pos(pc,cx,cy),"device not projected");click(renderer,sim,cx,cy);
        check(renderer.selected_device()==pc,"3D equipment picking failed");
        auto old=reopened.snapshot().devices[pc].physical_position;
        renderer.debug_drag(cx,cy,cx+25,cy+10);frames(renderer,sim);
        check(reopened.snapshot().devices[pc].physical_position!=old && sim.generation()==generation,"3D equipment drag failed or reset traffic");
        auto moved=reopened.physical_scene().devices.at(reopened.snapshot().devices[pc].ref_id).position;
        reopened.undo();frames(renderer,sim);check(sim.generation()==generation && reopened.snapshot().devices[pc].physical_position==old,"geometry undo failed or reset traffic");
        reopened.redo();frames(renderer,sim);
        // Exercise the actual Add cube control.
        auto* controls=ImGui::FindWindowByName("Physical scene objects");check(controls && controls->Active,"3D tools missing");
        click(renderer,sim,controls->Pos.x+40,controls->Pos.y+36);
        check(reopened.physical_scene().cubes.size()==2,"Add cube button failed");
        click(renderer,sim,controls->Pos.x+265,controls->Pos.y+130);
        check(!ImGui::GetCurrentContext()->OpenPopupStack.empty(),"Materials popup failed to open");
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true);frames(renderer,sim);ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);frames(renderer,sim);
        renderer.frame(sim,0);check(glGetError()==GL_NO_ERROR,"OpenGL error in 3D scene");
        if(argc>2)renderer.grab_frame_bmp(argv[2]);
        renderer.cube_screen_pos(id,cx,cy);double old_x=cx,old_y=cy;
        renderer.debug_move(700,350);frames(renderer,sim,1);
        renderer.debug_drag(700,350,720,370,GLFW_MOUSE_BUTTON_RIGHT);frames(renderer,sim);
        renderer.cube_screen_pos(id,cx,cy);check(std::hypot(cx-old_x,cy-old_y)>1,"right mouse look did not move camera");
        renderer.fit_scene();frames(renderer,sim);
        reopened.save(package.string());NetworkProject again;again.open(package.string());
        check(again.physical_scene().cubes.size()==2 && again.physical_scene().devices.at(again.snapshot().devices[pc].ref_id).position==moved,"edited scene did not persist");
        renderer.set_3d_view(false);frames(renderer,sim);check(renderer.physical_view() && !renderer.view_3d(),"2D physical toggle failed");
        double ox,oy;renderer.device_screen_pos(pc,ox,oy);click(renderer,sim,ox,oy);check(renderer.selected_device()==pc,"2D picking regressed");
        renderer.set_3d_view(true);renderer.set_physical_view(false);frames(renderer,sim);check(!renderer.view_3d(),"logical view remained perspective");
        // Rack overrides remain in the rack's coordinate frame across navigation.
        NetworkProject rack_project;auto& workspace=rack_project.document().snapshots[0].physical;
        PhysicalNode rack;rack.index=1;rack.parent=0;rack.kind="4";rack.name="Rack";rack.uuid="native:rack";rack.uuid_path={"native:lab",rack.uuid};
        workspace.nodes[0].children.push_back(1);workspace.nodes.push_back(rack);
        int mounted=rack_project.add_device(DeviceTemplate::Switch,160,94,"root",1);
        Transform3D mounted_transform;mounted_transform.position={0,0,1.3};rack_project.transform_device(mounted,mounted_transform);mounted_transform=rack_project.constrain_device_transform(mounted,mounted_transform);
        Simulator rack_sim(rack_project.snapshot());renderer.set_scene(rack_sim.net(),rack_project.snapshot());renderer.set_project(rack_project);renderer.set_3d_view(true);renderer.enter_location(0);frames(renderer,rack_sim);
        renderer.device_screen_pos(mounted,cx,cy);click(renderer,rack_sim,cx,cy);check(renderer.selected_device()==mounted,"rack equipment not selectable from room");
        renderer.enter_location(1);frames(renderer,rack_sim);renderer.device_screen_pos(mounted,cx,cy);click(renderer,rack_sim,cx,cy);
        check(renderer.selected_device()==mounted && rack_project.physical_scene().devices.begin()->second.position==mounted_transform.position,"rack navigation changed equipment transform");
        renderer.shutdown();fs::remove_all(dir);
        std::cout<<"PASS 3D projection, picking, drags, UI cube creation, geometry undo, PNG portability, package roundtrip and malformed scene rejection\n";
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';if(directory)fs::remove_all(directory);return 1;}
}
