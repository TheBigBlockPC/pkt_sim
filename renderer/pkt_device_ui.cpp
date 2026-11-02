#include "pkt_renderer.h"
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <functional>
#include <cstdint>

namespace pkt {
bool PktRenderer::debug_descriptor_control(const std::string& id,double& x,double& y) const {
    auto found=descriptor_control_rects_.find(id);if(found==descriptor_control_rects_.end())return false;
    x=(found->second[0]+found->second[2])/2;y=(found->second[1]+found->second[3])/2;return true;
}
std::string PktRenderer::debug_descriptor_output(const std::string& id) const {
    if(!snap_ || selected_<0 || selected_>=int(snap_->devices.size()))return {};
    auto found=editor_.terminal_outputs.find(snap_->devices[selected_].ref_id+":"+id);
    return found==editor_.terminal_outputs.end()?"":found->second;
}
Texture PktRenderer::descriptor_texture(const DeviceDescriptor& descriptor,const std::string& path) {
    const auto& text=descriptor.files.at(path);
    const std::string key="ptdev:"+descriptor.id+":"+descriptor.version+":"+path+":"+std::to_string(std::hash<std::string>{}(text));
    return textures_.load(key,std::vector<uint8_t>(text.begin(),text.end()));
}
void PktRenderer::draw_descriptor_ui(const Device& device) {
    descriptor_control_rects_.clear();
    auto record=[&](const std::string& id){const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();descriptor_control_rects_[id]={a.x,a.y,b.x,b.y};};
    // Hold the immutable definition across a model transaction initiated below.
    auto definition=device.descriptor;const auto& d=*definition;
    const auto state=descriptor_state(device);
    ImGui::TextWrapped("%s",d.description.c_str());
    auto enabled=[&](const DescriptorJson& control){return control.value("enabled_when",std::string("always"))!="powered" || state.at("powered").get<bool>();};
    auto perform=[&](const std::string& action,const std::string& target="") {
        try{project_->device_action(selected_,action,target);editor_message("Device interaction applied.");}
        catch(const std::exception& error){editor_message(error.what(),true);}
    };
    bool changed=false;
    for(const auto& control:d.layout.at("controls")) {
        const auto id=control.at("id").get<std::string>(),type=control.at("type").get<std::string>(),label=control.at("label").get<std::string>();
        ImGui::PushID(id.c_str());
        if(type=="indicator") {
            DescriptorJson::json_pointer pointer(control.at("bind").get<std::string>());
            bool on=state.contains(pointer) && state.at(pointer).is_boolean() && state.at(pointer).get<bool>();
            ImGui::Text("%s: %s",label.c_str(),control.at(on?"on_text":"off_text").get_ref<const std::string&>().c_str());
        }else if(type=="button") {
            ImGui::BeginDisabled(!enabled(control));
            if(ImGui::Button(label.c_str())){perform(control.at("action").get<std::string>());changed=true;}
            record(id);
            ImGui::EndDisabled();
        }else if(type=="terminal") {
            const auto key=device.ref_id+":"+id;
            auto& input=editor_.terminal_inputs[key];auto& output=editor_.terminal_outputs[key];
            ImGui::SeparatorText(label.c_str());
            if(!output.empty()) {
                ImGui::BeginChild("terminal-output",{0,130},ImGuiChildFlags_Borders);
                ImGui::TextUnformatted(output.c_str());ImGui::EndChild();
            }
            ImGui::SetNextItemWidth(-95);
            bool submit=ImGui::InputTextWithHint("##input",control.at("placeholder").get_ref<const std::string&>().c_str(),&input,ImGuiInputTextFlags_EnterReturnsTrue);
            record("input:"+id);
            ImGui::SameLine();submit=ImGui::Button("Run") || submit;
            record("run:"+id);
            if(submit && !input.empty()) {
                try{output+="> "+input+"\n"+project_->device_command(selected_,input)+"\n";input.clear();if(output.size()>65536)output.erase(0,output.size()-65536);}
                catch(const std::exception& error){editor_message(error.what(),true);}
            }
        }
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",control.at("description").get_ref<const std::string&>().c_str());
        ImGui::PopID();
        if(changed)return; // model references have changed; finish on the next frame
    }
    ImGui::Separator();
    if(ImGui::BeginTabBar("Panels")) {
        for(const auto& view:d.layout.at("views")) {
            bool open=ImGui::BeginTabItem(view.at("label").get_ref<const std::string&>().c_str());record("panel:"+view.at("panel").get<std::string>());
            if(!open)continue;
            auto texture=descriptor_texture(d,view.at("background").get<std::string>());
            const float width=std::max(100.f,ImGui::GetContentRegionAvail().x);
            // Keep upright modem panels usable without stretching rack panels.
            const float ratio=texture.id?float(texture.height)/texture.width:.25f;
            const float height=std::clamp(width*ratio,100.f,300.f),panel_width=ratio>1?height/ratio:width;
            const auto origin=ImGui::GetCursorScreenPos();
            ImGui::Dummy({width,height});
            if(texture.id)ImGui::GetWindowDrawList()->AddImage((ImTextureID)(intptr_t)texture.id,origin,{origin.x+panel_width,origin.y+height});
            for(const auto& port:d.ports)if(port.panel==view.at("panel")) {
                float x=origin.x+float(port.u)*panel_width,y=origin.y+float(port.v)*height;
                auto draw=ImGui::GetWindowDrawList();
                bool up=state.at("ports").at(port.id).at("admin_up").get<bool>();
                draw->AddRect({x-10,y-8},{x+10,y+8},up?IM_COL32(120,230,180,255):IM_COL32(245,110,90,255),2,0,2);
                std::string short_name=port.id;
                for(const auto& prefix:std::vector<std::pair<std::string,std::string>>{{"FastEthernet","Fa"},{"GigabitEthernet","Gi"}})
                    if(short_name.rfind(prefix.first,0)==0)short_name.replace(0,prefix.first.size(),prefix.second);
                const auto label_size=ImGui::GetFont()->CalcTextSizeA(9,1000,0,short_name.c_str());
                draw->AddText(ImGui::GetFont(),9,{x-label_size.x/2,y+10},IM_COL32(225,237,245,255),short_name.c_str());
                ImGui::SetCursorScreenPos({x-12,y-10});ImGui::PushID(port.id.c_str());
                bool active=view.contains("port_interaction") && enabled(view.at("port_interaction"));
                ImGui::BeginDisabled(!active);
                bool clicked=ImGui::InvisibleButton("socket",{24,20});
                record("port:"+port.id);
                ImGui::EndDisabled();
                if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::BeginTooltip();ImGui::Text("%s | %s | %s",port.id.c_str(),port.medium.c_str(),port.connector.c_str());
                    ImGui::Text("Administrative state: %s",up?"enabled":"disabled");
                    if(view.contains("port_interaction"))ImGui::TextWrapped("%s",view.at("port_interaction").at("description").get_ref<const std::string&>().c_str());
                    ImGui::EndTooltip();
                }
                ImGui::PopID();
                if(clicked && active){perform(view.at("port_interaction").at("action").get<std::string>(),port.id);changed=true;break;}
            }
            ImGui::SetCursorScreenPos({origin.x,origin.y+height+8});
            ImGui::EndTabItem();
            if(changed)break;
        }
        ImGui::EndTabBar();
    }
    ImGui::TextDisabled("%s | package %s | %d rack units",d.manufacturer.c_str(),d.version.c_str(),d.rack_units);
    if(ImGui::CollapsingHeader("Hardware specifications")) {
        if(ImGui::BeginTable("hardware",2,ImGuiTableFlags_RowBg|ImGuiTableFlags_Borders)) {
            const auto& specs=d.hardware.at("specifications");
            for(auto i=specs.begin();i!=specs.end();++i) {
                auto label=i.key();std::replace(label.begin(),label.end(),'_',' ');
                auto value=i.value().is_boolean()?(i.value().get<bool>()?std::string("Yes"):std::string("No")):
                    i.value().is_string()?i.value().get<std::string>():i.value().is_array() && i.value().empty()?std::string("None"):i.value().dump();
                ImGui::TableNextRow();ImGui::TableNextColumn();ImGui::TextUnformatted(label.c_str());
                ImGui::TableNextColumn();ImGui::TextUnformatted(value.c_str());
            }
            ImGui::EndTable();
        }
        ImGui::TextWrapped("%s",d.hardware.at("physical").at("geometry_notes").get_ref<const std::string&>().c_str());
    }
}
}
