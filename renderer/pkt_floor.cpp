#include "pkt_renderer.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>

namespace pkt {
namespace {
void floor_quad(SceneDraw& draw,const std::array<double,4>& bounds,double z,double u=1,double v=1) {
    // CCW from above, with image (0,0) at the physical map's top-left.
    draw.normal(0,0,1);draw.mesh(Primitive::Quads);
    draw.uv(0,0);draw.vertex(bounds[0],bounds[1],z);
    draw.uv(0,v);draw.vertex(bounds[0],bounds[3],z);
    draw.uv(u,v);draw.vertex(bounds[2],bounds[3],z);
    draw.uv(u,0);draw.vertex(bounds[2],bounds[1],z);draw.submit();
}
const char* material_label(const std::string& material) {
    if(material=="physical")return "Physical view image (default)";
    if(material=="concrete")return "Concrete";
    if(material=="wood")return "Wood";
    if(material=="metal")return "Metal";
    return nullptr;
}
}
Texture PktRenderer::material_texture3d(const std::string& name) {
    if(name=="concrete" || name=="wood" || name=="metal")return textures_.file(asset_dir_+"/textures/"+name+".png");
    if(project_){
        if(material_revision_!=project_->revision()){material_gpu_.clear();material_revision_=project_->revision();}
        auto cached=material_gpu_.find(name);if(cached!=material_gpu_.end())return cached->second;
        auto it=project_->physical_scene().textures.find(name);
        if(it!=project_->physical_scene().textures.end()){
            auto texture=textures_.load("scene:"+name+":"+std::to_string(std::hash<std::string>{}(it->second)),{it->second.begin(),it->second.end()});
            material_gpu_[name]=texture;return texture;
        }
    }
    return {};
}
std::array<double,4> PktRenderer::floor_bounds3d() const {
    if(background_.id && bg_width_>0 && bg_height_>0)return {0,0,bg_width_/100,-bg_height_/100};
    double extent=12;
    for(const auto& item:scene_items3d())extent=std::max(extent,std::max(std::abs(item.transform.position[0])+item.transform.scale[0],std::abs(item.transform.position[1])+item.transform.scale[1])+3);
    extent=std::min(extent,1000000.);return {-extent,extent,extent,-extent};
}
void PktRenderer::draw_floor3d(double extent) {
    auto& draw=scene_draw_;
    std::string selected=project_?project_->floor_texture(scene_location_key()):"physical";
    bool physical=selected=="physical" && background_.id;
    floor_texture3d_=physical?background_:material_texture3d(selected=="physical"?"concrete":selected);
    auto bounds=floor_bounds3d();
    draw.lighting(false);draw.texture(0);
    if(physical)draw.color(.055f,.075f,.105f);else draw.color(.38f,.43f,.49f);
    floor_quad(draw,bounds,-.01);
    if(floor_texture3d_.id) {
        bool tiled=(physical && bg_tiled_) || selected=="concrete" || selected=="wood" || selected=="metal" || (selected=="physical" && !background_.id);
        double width=bounds[2]-bounds[0],height=bounds[1]-bounds[3];
        double u=tiled?width:1,v=tiled?height:1;
        if(physical && tiled){u=width*100/background_.width;v=height*100/background_.height;}
        draw.texture(floor_texture3d_.id);
        draw.color(1,1,1,1);floor_quad(draw,bounds,-.004,u,v);draw.texture(0);
    }
    // Keep the usual map image unobstructed. The empty physical workspace
    // retains a small grid on its neutral fallback material.
    if(selected=="physical" && !background_.id) {
        draw.color(.28f,.33f,.39f);double step=std::max(1.,std::pow(10.,std::floor(std::log10(extent/20))));
        draw.mesh(Primitive::Lines);for(double n=-extent;n<=extent;n+=step){draw.vertex(n,-extent,-.002);draw.vertex(n,extent,-.002);draw.vertex(-extent,n,-.002);draw.vertex(extent,n,-.002);}draw.submit();
    }
    draw.lighting(true);
}
void PktRenderer::draw_floor_selector3d() {
    ImGui::SetNextWindowPos({240,150});
    ImGui::Begin("##3d-floor",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings);
    std::string selected=project_?project_->floor_texture(scene_location_key()):"physical";
    std::string label=material_label(selected)?material_label(selected):std::filesystem::path(selected).filename().string();
    ImGui::TextUnformatted("Base plane");ImGui::SameLine();ImGui::SetNextItemWidth(230);ImGui::BeginDisabled(!project_);
    if(ImGui::BeginCombo("##floor-texture",label.c_str())) {
        for(const char* texture:{"physical","concrete","wood","metal"})if(ImGui::Selectable(material_label(texture),selected==texture))project_->set_floor_texture(scene_location_key(),texture);
        for(const auto& texture:project_->physical_scene().textures)if(ImGui::Selectable(std::filesystem::path(texture.first).filename().string().c_str(),selected==texture.first))project_->set_floor_texture(scene_location_key(),texture.first);
        ImGui::EndCombo();
    }
    ImGui::SameLine();if(ImGui::Button("Import PNG..."))choose_png(EditorState::FloorPNG,scene_location_key());
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Floor choices are saved for this physical location. Custom PNGs are bundled in .ptre projects.");
    ImGui::End();
}
}
