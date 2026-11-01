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
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static std::string read(const fs::path& path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static void frames(PktRenderer& r,Simulator& sim,int count=3){while(count--){r.frame(sim,0);r.swap();}}
static void click(PktRenderer& r,Simulator& sim,double x,double y){r.debug_move(x,y);frames(r,sim,1);r.debug_click(x,y);frames(r,sim);}
static ImGuiWindow* window(const char* name){auto* w=ImGui::FindWindowByName(name);check(w && w->Active,name);return w;}
static ImGuiWindow* popup(){auto& stack=ImGui::GetCurrentContext()->OpenPopupStack;check(!stack.empty() && stack.back().Window,"popup did not open");return stack.back().Window;}
static float width(const char* label){return ImGui::CalcTextSize(label).x+2*ImGui::GetStyle().FramePadding.x;}
static ImGuiWindow* background(PktRenderer& r,Simulator& sim,std::initializer_list<const char*> breadcrumbs) {
    auto* nav=window("##navigation");auto& style=ImGui::GetStyle();float x=nav->Pos.x+style.WindowPadding.x;
    for(auto label:breadcrumbs)x+=width(label)+style.ItemSpacing.x;
    x+=width("Fit [F]")+style.ItemSpacing.x;
    if(r.physical_view())x+=width(r.view_3d()?"3D [V]":"2D [V]")+style.ItemSpacing.x;
    click(r,sim,x+width("Background...")/2,nav->Pos.y+style.WindowPadding.y+ImGui::GetFontSize()/2);return popup();
}
static void choose_background(PktRenderer& r,Simulator& sim,std::initializer_list<const char*> breadcrumbs) {
    auto* p=background(r,sim,breadcrumbs);click(r,sim,p->Pos.x+50,p->Pos.y+ImGui::GetStyle().WindowPadding.y+2*ImGui::GetTextLineHeightWithSpacing()+ImGui::GetFrameHeight()/2);
    window("PNG images");
}
static void type_filename(PktRenderer& r,Simulator& sim,const fs::path& path) {
    auto* w=window("PNG images");click(r,sim,w->Pos.x+200,w->Pos.y+465);ImGui::GetIO().AddInputCharactersUTF8(path.c_str());frames(r,sim);
}
static void open_file(PktRenderer& r,Simulator& sim){auto* w=window("PNG images");click(r,sim,w->Pos.x+58,w->Pos.y+506);}
static void import_file(PktRenderer& r,Simulator& sim,const fs::path& path){type_filename(r,sim,path);open_file(r,sim);check(!ImGui::FindWindowByName("PNG images")->Active,"PNG explorer did not close after import");}
static void cancel(PktRenderer& r,Simulator& sim){auto* w=window("PNG images");click(r,sim,w->Pos.x+158,w->Pos.y+506);}
int main(int argc,char** argv) {
    char tmp[]="/tmp/pkt-backgrounds-XXXXXX";auto directory=mkdtemp(tmp);
    try {
        check(directory && argc>1,"missing temporary directory or source path");fs::path dir=directory;fs::create_directory(dir/"images");
        auto png=read(fs::path(argv[1])/"tests/fixtures/floor-corners.png");auto wood=read(fs::path(argv[1])/"assets/textures/wood.png");
        std::ofstream(dir/"images/plan.PNG",std::ios::binary)<<png;std::ofstream(dir/"images/corrupt.png")<<"not a PNG";std::ofstream(dir/"images/notes.txt")<<"not an image";
        NetworkProject project;auto& snapshot=project.document().snapshots[0];snapshot.clusters[0].background_bytes={wood.begin(),wood.end()};
        LogicalCluster cluster;cluster.id="child";cluster.name="Office";cluster.parent=0;snapshot.clusters.push_back(cluster);
        auto& ws=snapshot.physical;PhysicalNode room;room.index=1;room.name="Office";room.kind="3";room.uuid="office";room.parent=0;room.uuid_path={"native:lab","office"};ws.nodes[0].children={1};ws.nodes.push_back(room);
        snapshot.images.push_back({"old.png",{wood.begin(),wood.end()}});ws.nodes[0].background="old.png";ws.nodes[0].width=900;ws.nodes[0].height=600;
        project.save((dir/"network.netsim").string());Simulator sim(project.snapshot());PktRenderer r;
        check(r.init("Background browser regression",1600,950),"GL init failed");r.set_scene(sim.net(),project.snapshot());r.set_project(project);r.set_mode(PktRenderer::Mode::Paused);frames(r,sim);auto generation=sim.generation();
        check(r.background_loaded(),"initial inline logical background missing");
        // Reuse the real explorer: folders remain visible, while non-PNG files are filtered out.
        choose_background(r,sim,{"Logical workspace"});auto* browser=window("PNG images");ImGuiWindow* files=nullptr;
        for(auto* w:ImGui::GetCurrentContext()->Windows)if(w->ParentWindow==browser && (w->Flags&ImGuiWindowFlags_ChildWindow))files=w;
        check(files,"explorer file list missing");click(r,sim,files->Pos.x+60,files->Pos.y+ImGui::GetStyle().WindowPadding.y+ImGui::GetFontSize()/2);
        // Directory contains corrupt.png, notes.txt, plan.PNG; row two must be plan.PNG.
        click(r,sim,files->Pos.x+100,files->Pos.y+ImGui::GetStyle().WindowPadding.y+1.5*ImGui::GetTextLineHeightWithSpacing());open_file(r,sim);
        check(project.snapshot().clusters[0].background_bytes.empty() && !project.snapshot().clusters[0].background.empty(),"folder navigation/PNG filter/import failed");
        auto logical=project.snapshot().clusters[0].background;check(r.background_loaded() && sim.generation()==generation,"logical image did not refresh or reset traffic");
        project.undo();frames(r,sim);check(!project.snapshot().clusters[0].background_bytes.empty() && r.background_loaded(),"inline background undo failed");project.redo();frames(r,sim);
        auto* p=background(r,sim,{"Logical workspace"});float y=p->Pos.y+ImGui::GetStyle().WindowPadding.y+2*ImGui::GetTextLineHeightWithSpacing()+ImGui::GetFrameHeight()/2;
        click(r,sim,p->Pos.x+ImGui::GetStyle().WindowPadding.x+width("Choose PNG...")+ImGui::GetStyle().ItemSpacing.x+width("Remove")/2,y);
        check(!r.background_loaded() && project.snapshot().clusters[0].background.empty(),"Remove did not clear the background/cache");project.undo();frames(r,sim);check(r.background_loaded(),"removed background undo did not upload image");
        // Both nested logical clusters and physical nodes keep independent backgrounds.
        r.enter_cluster(1);frames(r,sim);check(!r.background_loaded(),"parent background leaked into child cluster");choose_background(r,sim,{"Logical workspace","Office"});import_file(r,sim,dir/"images/plan.PNG");
        check(project.snapshot().clusters[0].background==logical && !project.snapshot().clusters[1].background.empty(),"nested logical background overwrote parent");
        r.enter_location(0);frames(r,sim);choose_background(r,sim,{"Lab"});import_file(r,sim,dir/"images/plan.PNG");
        check(project.snapshot().physical.nodes[0].width==0 && r.background_loaded(),"physical background retained old image dimensions");r.set_3d_view(true);frames(r,sim);
        check(r.debug_floor_texture3d().width==32 && r.floor_bounds3d()==std::array<double,4>{0,0,.32,-.32},"default 3D floor did not follow the new physical image");
        project.undo();frames(r,sim);check(r.floor_bounds3d()==std::array<double,4>{0,0,9,-6},"physical background undo did not restore original bounds");project.redo();frames(r,sim);
        r.enter_location(1);frames(r,sim);choose_background(r,sim,{"Lab","Office"});import_file(r,sim,dir/"images/plan.PNG");
        p=background(r,sim,{"Lab","Office"});click(r,sim,p->Pos.x+25,p->Pos.y+ImGui::GetStyle().WindowPadding.y+2*ImGui::GetTextLineHeightWithSpacing()+ImGui::GetFrameHeight()+ImGui::GetStyle().ItemSpacing.y+ImGui::GetFrameHeight()/2);
        check(project.snapshot().physical.nodes[1].tiled,"Tile image control failed");r.debug_key(GLFW_KEY_ESCAPE);frames(r,sim);project.undo();frames(r,sim);check(!project.snapshot().physical.nodes[1].tiled,"tiling undo failed");
        // Cancel and malformed files leave the scene and history untouched.
        auto revision=project.revision();choose_background(r,sim,{"Lab","Office"});cancel(r,sim);check(project.revision()==revision,"Cancel changed the background");
        choose_background(r,sim,{"Lab","Office"});type_filename(r,sim,dir/"images/corrupt.png");open_file(r,sim);window("PNG images");check(project.revision()==revision,"corrupt PNG changed the project");cancel(r,sim);
        choose_background(r,sim,{"Lab","Office"});type_filename(r,sim,dir/"images/notes.txt");open_file(r,sim);window("PNG images");check(project.revision()==revision,"non-PNG file changed the project");cancel(r,sim);
        // Floor and cube material imports open the same explorer, without typed path popups.
        auto* floor=window("##3d-floor");click(r,sim,floor->Pos.x+ImGui::GetStyle().WindowPadding.x+ImGui::CalcTextSize("Base plane").x+230+2*ImGui::GetStyle().ItemSpacing.x+width("Import PNG...")/2,floor->Pos.y+15);import_file(r,sim,dir/"images/plan.PNG");
        check(project.floor_texture("office").rfind("assets/textures/",0)==0,"floor explorer did not apply texture");
        auto* tools=window("Physical scene objects");click(r,sim,tools->Pos.x+40,tools->Pos.y+37);check(!r.selected_cube().empty(),"Add cube failed");
        float row=tools->Pos.y+ImGui::GetStyle().WindowPadding.y+ImGui::GetFrameHeight()+4*(ImGui::GetFrameHeight()+ImGui::GetStyle().ItemSpacing.y)+ImGui::GetFrameHeight()/2;
        click(r,sim,tools->Pos.x+ImGui::GetStyle().WindowPadding.x+width("Apply transform")+width("Delete cube")+2*ImGui::GetStyle().ItemSpacing.x+width("Materials...")/2,row);
        p=popup();click(r,sim,p->Pos.x+60,p->Pos.y+ImGui::GetStyle().WindowPadding.y+2*(ImGui::GetFrameHeight()+ImGui::GetStyle().ItemSpacing.y)+ImGui::GetFrameHeight()/2);import_file(r,sim,dir/"images/plan.PNG");
        check(project.physical_scene().cubes[0].texture.rfind("assets/textures/",0)==0 && sim.generation()==generation,"cube explorer failed or visual edits restarted traffic");
        auto archive=dir/"backgrounds.ptre";project.save(archive.string());fs::remove_all(dir/"images");NetworkProject loaded;loaded.open(archive.string());
        for(auto& c:loaded.snapshot().clusters)check(!c.background.empty(),"cluster background lost on reopen");for(auto& n:loaded.snapshot().physical.nodes)check(!n.background.empty(),"physical background lost on reopen");
        Simulator restored(loaded.snapshot());r.set_scene(restored.net(),loaded.snapshot());r.set_project(loaded);r.enter_cluster(1);frames(r,restored);check(r.background_loaded(),"embedded logical PNG missing after source deletion");r.enter_location(0);frames(r,restored);check(r.debug_floor_texture3d().width==32,"embedded physical PNG missing after source deletion");
        loaded.remove_scene_cube(loaded.physical_scene().cubes[0].id);loaded.set_floor_texture("office","physical");loaded.save((dir/"backgrounds.netsim").string());NetworkProject standalone;standalone.open((dir/"backgrounds.netsim").string());check(standalone.snapshot().clusters[1].background==loaded.snapshot().clusters[1].background && standalone.snapshot().images.size()==loaded.snapshot().images.size(),"standalone background embedding failed");
        if(argc>2){r.frame(restored,0);r.grab_frame_bmp(argv[2]);}
        r.shutdown();fs::remove_all(dir);std::cout<<"PASS shared PNG explorer folder/filter/import/cancel/errors, all view backgrounds, cube/floor browser, independent locations, undo/redo, live asset refresh, tiling and portable native saves\n";
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';if(directory)fs::remove_all(directory);return 1;}
}
