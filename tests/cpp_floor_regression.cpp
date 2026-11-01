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
static void check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
template<class F>static void rejects(F f,const char* why){try{f();}catch(const std::exception&){return;}throw std::runtime_error(why);}
static std::string read(const fs::path& path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static void frames(PktRenderer& r,Simulator& sim,int n=3){for(int i=0;i<n;++i){r.frame(sim,0);r.swap();}}
static void click(PktRenderer& r,Simulator& s,double x,double y){r.debug_move(x,y);frames(r,s,1);r.debug_click(x,y);frames(r,s);}
static std::array<int,3> pixel(PktRenderer& r,Vec3 point) {
    double x,y;check(r.debug_world_screen3d(point,x,y),"point behind camera");unsigned char rgb[3];glPixelStorei(GL_PACK_ALIGNMENT,1);glReadPixels(int(std::round(x)),949-int(std::round(y)),1,1,GL_RGB,GL_UNSIGNED_BYTE,rgb);return {rgb[0],rgb[1],rgb[2]};
}
static void check_floor_pixels(PktRenderer& r) {
    Vec3 points[]={{2,-1,0},{6,-1,0},{2,-3,0},{6,-3,0}};int expected[][3]={{255,0,0},{0,255,0},{0,0,255},{255,255,0}};
    for(int n=0;n<4;++n){auto color=pixel(r,points[n]);for(int channel=0;channel<3;++channel)check(std::abs(color[channel]-expected[n][channel])<10,"physical floor image flipped, tinted or misaligned");}
}
int main(int argc,char** argv) {
    char temporary[]="/tmp/pkt-floor-XXXXXX";auto directory=mkdtemp(temporary);
    try {
        check(directory && argc>1,"missing source path or temporary directory");fs::path dir=directory;
        auto png=read(fs::path(argv[1])/"tests/fixtures/floor-corners.png");NetworkProject project;
        auto& snapshot=project.document().snapshots[0];snapshot.images.push_back({"physical-plan.png",{png.begin(),png.end()}});
        auto& room=snapshot.physical.nodes[0];room.background="physical-plan.png";room.width=800;room.height=400;room.sx=room.sy=1;
        Simulator sim(project.snapshot());PktRenderer r;check(r.init("Floor regression",1600,950),"GL init failed");r.set_scene(sim.net(),project.snapshot());r.set_project(project);r.set_mode(PktRenderer::Mode::Paused);r.set_3d_view(true);
        Camera3D camera;camera.eye={4,-2,10};camera.yaw=1.57079632679;camera.pitch=-1.57069632679;r.debug_camera3d(camera);frames(r,sim);r.frame(sim,0);
        check(r.debug_culling3d() && !glIsEnabled(GL_CULL_FACE),"world culling was disabled or leaked into the UI");
        check(r.background_loaded() && r.debug_floor_texture3d().id,"physical image missing from floor");
        check(r.floor_bounds3d()==std::array<double,4>{0,0,8,-4},"floor bounds differ from physical-view dimensions");check_floor_pixels(r);
        if(argc>2)check(r.grab_frame_bmp(std::string(argv[2])+"-image.bmp"),"capture failed");
        camera.eye={4,-2,-10};camera.pitch=1.57069632679;r.debug_camera3d(camera);r.frame(sim,0);auto underside=pixel(r,{2,-1,0});check(underside[0]+underside[1]+underside[2]<90,"floor back face was rendered");
        camera.eye={4,-2,10};camera.pitch=-1.57069632679;r.debug_camera3d(camera);frames(r,sim);auto generation=sim.generation();
        // Select Wood through the actual on-canvas floor texture control.
        auto* window=ImGui::FindWindowByName("##3d-floor");check(window && window->Active,"floor selector missing");click(r,sim,window->Pos.x+200,window->Pos.y+15);
        auto& stack=ImGui::GetCurrentContext()->OpenPopupStack;check(!stack.empty() && stack.back().Window,"floor selector did not open");auto* popup=stack.back().Window;
        click(r,sim,popup->Pos.x+70,popup->Pos.y+ImGui::GetStyle().WindowPadding.y+2.5*ImGui::GetTextLineHeightWithSpacing());
        check(project.floor_texture("native:lab")=="wood" && sim.generation()==generation,"floor selector failed or reset traffic");
        project.undo();frames(r,sim);r.frame(sim,0);check(project.floor_texture("native:lab")=="physical","floor selection undo failed");check_floor_pixels(r);
        project.redo();frames(r,sim);check(project.floor_texture("native:lab")=="wood" && sim.generation()==generation,"floor redo restarted traffic");
        project.set_floor_texture("another-location","metal");check(project.floor_texture("native:lab")=="wood","floor leaked across locations");
        auto original=dir/"custom.png";std::ofstream(original,std::ios::binary)<<png;project.import_floor_texture("native:lab",original.string());auto texture=project.floor_texture("native:lab");
        auto path=dir/"floor.ptre";project.save(path.string());fs::remove(original);NetworkProject loaded;loaded.open(path.string());
        check(loaded.floor_texture("native:lab")==texture && loaded.floor_texture("another-location")=="metal" && loaded.physical_scene().textures.at(texture)==png,"custom floor PNG or selection did not survive save/reopen");
        rejects([&]{loaded.save((dir/"lossy.netsim").string());},"standalone save silently discarded floor overrides");
        rejects([&]{loaded.set_floor_texture("native:lab","unknown");},"unknown floor texture accepted");
        auto files=decode_zip(read(path));files.erase(texture);std::ofstream(dir/"missing.ptre",std::ios::binary)<<encode_zip(files);auto revision=loaded.revision();
        rejects([&]{loaded.open((dir/"missing.ptre").string());},"missing floor asset accepted");check(loaded.revision()==revision && loaded.floor_texture("native:lab")==texture,"failed open changed active floor");
        rejects([&]{decode_physical_scene("<PHYSICAL_SCENE version='1'><floor location='a' texture='wood'/><floor location='a' texture='metal'/></PHYSICAL_SCENE>");},"duplicate floor override accepted");
        Simulator restored(loaded.snapshot());r.set_scene(restored.net(),loaded.snapshot());r.set_project(loaded);r.enter_location(0);r.debug_camera3d(camera);frames(r,restored);r.frame(restored,0);check_floor_pixels(r);
        // A closed chassis must remain visible from every outside direction
        // with culling enabled, including its underside and chamfered caps.
        NetworkProject geometry;geometry.document()=loaded.document();int sw=geometry.add_device(DeviceTemplate::Switch,400,200);Transform3D t;t.position={4,-2,1};geometry.transform_device(sw,t);
        Simulator gear(geometry.snapshot());r.set_scene(gear.net(),geometry.snapshot());r.set_project(geometry);r.enter_location(0);frames(r,gear);
        Vec3 directions[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        for(auto direction:directions) {
            Camera3D view;view.eye=vec(t.position)+direction*2;auto forward=direction*-1;view.yaw=std::abs(forward.z)>.9?1.57079632679:std::atan2(forward.y,forward.x);view.pitch=std::asin(std::clamp(forward.z,-.999999,.999999));r.debug_camera3d(view);r.frame(gear,0);
            auto point=vec(t.position)+(std::abs(direction.z)>.9?view.up()*.09:Vec3{});auto with_mesh=pixel(r,point);
            if(argc>2)r.grab_frame_bmp(std::string(argv[2])+"-face-"+std::to_string(int(direction.x))+"_"+std::to_string(int(direction.y))+"_"+std::to_string(int(direction.z))+".bmp");
            geometry.remove_device(sw);frames(r,gear);r.frame(gear,0);auto without_mesh=pixel(r,point);int difference=0;for(int c=0;c<3;++c)difference+=std::abs(with_mesh[c]-without_mesh[c]);
            if(difference<=5)std::cerr<<"Face "<<direction.x<<","<<direction.y<<","<<direction.z<<" colors "<<with_mesh[0]<<","<<with_mesh[1]<<","<<with_mesh[2]<<" vs "<<without_mesh[0]<<","<<without_mesh[1]<<","<<without_mesh[2]<<"\n";
            check(difference>5,"chassis face disappeared with backface culling");geometry.undo();frames(r,gear);
        }
        r.set_3d_view(false);frames(r,gear);check(!glIsEnabled(GL_CULL_FACE),"culling leaked into 2D physical view");r.set_physical_view(false);frames(r,gear);check(glGetError()==GL_NO_ERROR,"OpenGL error after floor/culling edits");
        r.shutdown();fs::remove_all(dir);std::cout<<"PASS physical-image floor orientation/bounds, backface culling, six chassis faces, selector UI, per-location undo, portable PNGs and malformed scenes\n";
    }catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';if(directory)fs::remove_all(directory);return 1;}
}
