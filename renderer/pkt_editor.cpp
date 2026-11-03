#include "pkt_renderer.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <filesystem>
#include <sstream>

namespace pkt {
namespace {
namespace fs=std::filesystem;
std::string lower(std::string s){for(char& c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
std::vector<std::string> lines(const std::string& text){std::istringstream in(text);std::string line;std::vector<std::string> result;while(std::getline(in,line))result.push_back(line);return result;}
std::string join(const std::vector<std::string>& lines){std::string out;for(auto& line:lines)out+=line+"\n";return out;}
}
void PktRenderer::editor_message(const std::string& message,bool error){editor_.status=message;editor_.error=error;}
void PktRenderer::set_project(NetworkProject& project){
    material_gpu_.clear();material_revision_=~uint64_t(0);
    project_=&project;
    bool bound=snap_==&project.snapshot() && net_;
    editor_.bound_revision=bound?project.revision():~uint64_t(0);
    editor_.bound_simulation=bound?project.simulation_revision():0;
    editor_.bound_assets=bound?project.asset_revision():0;
    editor_.fit=editor_.reload_assets=!bound;
}
void PktRenderer::sync_project(Simulator& sim) {
    if(!project_)return;
    std::string title="pkt_sim - "+project_->name()+(project_->dirty()?" *":"")+" - "+(project_->is_example()?"Example copy":project_->path().empty()?"New project":project_->path());
    if(title!=editor_.title){glfwSetWindowTitle(win_,title.c_str());editor_.title=title;}
    if(editor_.bound_revision==project_->revision())return;
    std::string selection=editor_.selection;
    if(selection.empty() && net_ && selected_>=0 && selected_<int(net_->devices.size())) {
        // Existing simulator names remain valid across model edits/removals.
        for(const auto& d:project_->snapshot().devices)if(d.name==net_->devices[selected_].name){selection=d.ref_id;break;}
    }
    bool reset=editor_.bound_simulation!=project_->simulation_revision();
    double x=off_x_,y=off_y_,scale=scale_;int location=location_,cluster=cluster_;bool physical=physical_;
    auto camera=camera3d_;auto cube_selection=cube_selection_;
    auto flights=std::move(flights_);size_t seen=seen_events_;uint64_t generation=seen_generation_;
    if(reset){editor_.source=editor_.target=-1;sim.build_from(project_->snapshot());sim.start_dhcp_clients();}
    if(editor_.fit){set_3d_view(false);physical_=false;cube_selection_.clear();draft_key3d_.clear();editor_.terminal_inputs.clear();editor_.terminal_outputs.clear();}
    set_scene(sim.net(),project_->snapshot(),project_->asset_source(),editor_.reload_assets || editor_.bound_assets!=project_->asset_revision());
    if(editor_.fit && project_->is_example() && project_example(project_->example_id()).physical_3d)set_3d_view(true);
    if(!editor_.fit) {
        if(physical && (location==-2 || (location>=0 && location<int(snap_->physical.nodes.size()))))enter_location(location);
        else if(!physical && cluster>=0 && cluster<int(snap_->clusters.size()))enter_cluster(cluster);
        off_x_=x;off_y_=y;scale_=scale;camera3d_=camera;cube_selection_=cube_selection;
    }
    if(!reset){flights_=std::move(flights);seen_events_=seen;seen_generation_=generation;}
    for(auto& d:snap_->devices)if(d.ref_id==selection){selected_=d.index;break;}
    editor_.selection.clear();editor_.bound_revision=project_->revision();editor_.bound_simulation=project_->simulation_revision();
    editor_.bound_assets=project_->asset_revision();
    editor_.fit=false;editor_.reload_assets=false;editor_.cached_ports.clear();editor_.cache_revision=project_->revision();
}
const std::vector<ProjectPort>& PktRenderer::editor_ports(int dev) {
    if(editor_.cache_revision!=project_->revision()){editor_.cached_ports.clear();editor_.cache_revision=project_->revision();}
    auto i=editor_.cached_ports.find(dev);if(i==editor_.cached_ports.end())i=editor_.cached_ports.emplace(dev,project_->ports(dev)).first;
    return i->second;
}
void PktRenderer::set_place_tool(DeviceTemplate type){editor_.descriptor_id.clear();editor_.tool=EditorState::Place;editor_.device=type;editor_.source=-1;editor_message("Click the canvas to place a "+std::string(device_template_name(type))+". Esc cancels.");}
void PktRenderer::set_place_device(const std::string& id){
    auto found=std::find_if(device_catalog_.devices.begin(),device_catalog_.devices.end(),[&](const auto& d){return d->id==id;});
    if(found==device_catalog_.devices.end()){editor_message("Device is not available in the catalog",true);return;}
    editor_.tool=EditorState::Place;editor_.descriptor_id=id;editor_.source=-1;
    editor_message("Click the canvas to place "+(*found)->model+". Esc cancels.");
}
void PktRenderer::set_cable_tool(CableKind type){editor_.tool=EditorState::Connect;editor_.cable=type;editor_.source=editor_.target=-1;editor_message("Connect: click the first device, then the second. Esc cancels.");}
void PktRenderer::editor_click(double x,double y) {
    try {
        if(editor_.tool==EditorState::Place) {
            double wx,wy;to_world(x,y,wx,wy);std::string cluster="root";
            if(!snap_->clusters.empty())cluster=snap_->clusters[cluster_].id;
            int dev=-1;
            if(editor_.descriptor_id.empty())dev=project_->add_device(editor_.device,wx,wy,cluster,physical_?location_:-1);
            else {
                auto found=std::find_if(device_catalog_.devices.begin(),device_catalog_.devices.end(),[&](const auto& d){return d->id==editor_.descriptor_id;});
                if(found==device_catalog_.devices.end())throw std::runtime_error("Device is no longer available");
                dev=project_->add_device(*found,wx,wy,cluster,physical_?location_:-1);
            }
            editor_.selection=project_->snapshot().devices[dev].ref_id;
            editor_message("Device added. Place another, or press Esc to select and drag.");
        }else if(editor_.tool==EditorState::Connect) {
            int dev=pick_device(x,y);if(dev<0)return;
            if(editor_.source<0){editor_.source=dev;editor_message("Now click the second device.");}
            else if(editor_.source!=dev){editor_.target=dev;editor_.source_port=editor_.target_port=-1;editor_.cable_popup=true;}
        }
    }catch(const std::exception& e){editor_message(e.what(),true);}
}
void PktRenderer::choose_file(bool save) {
    editor_.error=false;
    editor_.file_purpose=EditorState::Network;editor_.file_target.clear();
    editor_.save_mode=save;editor_.chooser_next=true;editor_.chooser_done=false;
    auto base=project_->path().empty()?fs::current_path():fs::path(project_->path()).parent_path();
    editor_.directory=editor_.directory_input=base.string();
    auto ext=lower(fs::path(project_->path()).extension().string());
    bool scene_data=!project_->physical_scene().cubes.empty() || !project_->physical_scene().devices.empty() || !project_->physical_scene().floors.empty() || !project_->physical_scene().device_models.empty();
    editor_.filename=save?(project_->path().empty()?"network.ptre":fs::path(project_->path()).stem().string()+(ext==".netsim" && !scene_data?".netsim":".ptre")):"";
    editor_.replace_path.clear();
}
void PktRenderer::choose_example(){editor_.examples_next=true;}
void PktRenderer::choose_png(EditorState::FilePurpose purpose,const std::string& target) {
    editor_.file_purpose=purpose;editor_.file_target=target;
    editor_.save_mode=false;editor_.show_all=false;editor_.error=false;
    editor_.chooser_next=true;editor_.chooser_done=false;editor_.filename.clear();
    if(editor_.directory.empty())editor_.directory=(project_->path().empty()?fs::current_path():fs::path(project_->path()).parent_path()).string();
    editor_.directory_input=editor_.directory;
}
void PktRenderer::draw_background_selector() {
    if(!project_)return;
    ImGui::SameLine();ImGui::BeginDisabled(physical_ && location_<0);
    if(ImGui::SmallButton("Background..."))ImGui::OpenPopup("View background");
    ImGui::EndDisabled();
    if(ImGui::BeginPopup("View background")) {
        std::string target,path;bool tiled=false,has_image=false;
        if(physical_) {
            const auto& node=snap_->physical.nodes.at(location_);target=node.uuid;path=node.background;tiled=node.tiled;
            ImGui::Text("Background: %s",node.name.c_str());has_image=!path.empty();
        }else if(!snap_->clusters.empty()) {
            const auto& cluster=snap_->clusters.at(cluster_);target=cluster.id;path=cluster.background;tiled=cluster.tiled;
            ImGui::Text("Background: %s",cluster.name.c_str());has_image=!path.empty() || !cluster.background_bytes.empty();
        }else {
            path=snap_->logical_background;tiled=snap_->logical_background_tiled;
            ImGui::TextUnformatted("Logical workspace background");has_image=!path.empty() || !snap_->logical_background_bytes.empty();
        }
        ImGui::TextDisabled("%s",path.empty()?(has_image?"Embedded image":"No image"):fs::path(path).filename().string().c_str());
        if(ImGui::Button("Choose PNG...")) {
            choose_png(physical_?EditorState::PhysicalBackground:EditorState::LogicalBackground,target);ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();ImGui::BeginDisabled(!has_image);
        if(ImGui::Button("Remove")){project_->clear_background(physical_,target);editor_message("Background removed.");ImGui::CloseCurrentPopup();}
        if(ImGui::Checkbox("Tile image",&tiled))project_->set_background_tiled(physical_,target,tiled);
        ImGui::EndDisabled();
        if(physical_)ImGui::TextUnformatted("The default 3D base plane uses this image too.");
        ImGui::EndPopup();
    }
}
void PktRenderer::request_editor_action(EditorState::Action action) {
    editor_.pending=action;
    if(project_->dirty())editor_.unsaved_next=true;else perform_editor_action();
}
void PktRenderer::perform_editor_action() {
    auto action=editor_.pending;editor_.pending=EditorState::None;
    if(action==EditorState::New){project_->create();editor_.fit=editor_.reload_assets=true;editor_.tool=EditorState::Select;editor_.properties=false;editor_message("New network. Add devices from the palette.");}
    else if(action==EditorState::Open)choose_file(false);
    else if(action==EditorState::Quit)glfwSetWindowShouldClose(win_,true);
    else if(action==EditorState::Example) {
        try {
            project_->load_example(editor_.selected_example,device_catalog_);editor_.fit=editor_.reload_assets=true;
            editor_.tool=EditorState::Select;editor_.properties=false;editor_.selection.clear();
            editor_message(project_example(project_->example_id()).steps.front());
        }catch(const std::exception& error){editor_message(error.what(),true);}
    }
}
void PktRenderer::finish_editor_save(const std::string& path) {
    project_->save(path);editor_.chooser_done=true;editor_message("Saved "+project_->path());perform_editor_action();
}
void PktRenderer::save_editor_project() {
    try {
        auto ext=lower(fs::path(project_->path()).extension().string());
        bool needs_package=ext==".netsim" && (!project_->physical_scene().cubes.empty() || !project_->physical_scene().devices.empty() || !project_->physical_scene().floors.empty());
        if(!needs_package && !project_->path().empty() && (ext==".netsim" || ext==".ptre"))finish_editor_save(project_->path());
        else choose_file(true);
    }catch(const std::exception& e){editor_message(e.what(),true);}
}
void PktRenderer::draw_editor_menu() {
    if(ImGui::Button("File"))ImGui::OpenPopup("##file-menu");
    if(ImGui::BeginPopup("##file-menu")) {
        if(ImGui::MenuItem("New network","Ctrl+N"))request_editor_action(EditorState::New);
        if(ImGui::MenuItem("Open / Import...","Ctrl+O"))request_editor_action(EditorState::Open);
        if(ImGui::MenuItem("Load example..."))choose_example();
        if(ImGui::MenuItem("Save","Ctrl+S"))save_editor_project();
        if(ImGui::MenuItem("Save as...","Ctrl+Shift+S"))choose_file(true);
        ImGui::Separator();if(ImGui::MenuItem("Quit"))request_editor_action(EditorState::Quit);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if(ImGui::Button("Edit"))ImGui::OpenPopup("##edit-menu");
    if(ImGui::BeginPopup("##edit-menu")) {
        if(ImGui::MenuItem("Undo","Ctrl+Z",false,project_->can_undo()))project_->undo();
        if(ImGui::MenuItem("Redo","Ctrl+Y",false,project_->can_redo()))project_->redo();
        if(ImGui::MenuItem("Properties",nullptr,false,selected_>=0))editor_.properties=true;
        if(ImGui::MenuItem("Delete selected device","Delete",false,selected_>=0))project_->remove_device(selected_);
        ImGui::EndPopup();
    }
    ImGui::SameLine();if(ImGui::Button("Examples..."))choose_example();
}
void PktRenderer::draw_editor_palette() {
    if(project_->is_example()) {
        const auto& example=project_example(project_->example_id());
        ImGui::SeparatorText("Example copy");ImGui::TextWrapped("%s",example.title.c_str());
        ImGui::TextWrapped("Edit freely. Save to your own file; reloading restores the original example.");
        for(const auto& step:example.steps){ImGui::Bullet();ImGui::SameLine();ImGui::TextWrapped("%s",step.c_str());}
        if(ImGui::Button("Save example copy...",{-1,0}))choose_file(true);
        if(ImGui::Button("Load another example...",{-1,0}))choose_example();
        ImGui::Separator();
    }
    if(!ImGui::CollapsingHeader("Create & connect",ImGuiTreeNodeFlags_DefaultOpen))return;
    for(int i=0;i<6;++i){ImGui::PushID(i);if(ImGui::Button(device_template_name(DeviceTemplate(i)),{98,23}))set_place_tool(DeviceTemplate(i));if(i%2==0)ImGui::SameLine();ImGui::PopID();}
    int cable=int(editor_.cable);const char* cables[]={"Copper straight-through","Copper crossover","Fiber","Serial DCE","Serial DTE","Console","Coaxial"};
    ImGui::SetNextItemWidth(-1);if(ImGui::Combo("##cable-type",&cable,cables,7)){editor_.cable=CableKind(cable);if(editor_.tool==EditorState::Connect)set_cable_tool(editor_.cable);}
    if(ImGui::Button("Connect",{98,23}))set_cable_tool(editor_.cable);
    ImGui::SameLine();
    if(ImGui::Button("Select / move",{98,23})){editor_.tool=EditorState::Select;editor_.source=-1;editor_message("Drag a device to move it. Drag empty canvas to pan.");}
    ImGui::BeginDisabled(selected_<0);
    if(ImGui::Button("Properties",{98,23}))editor_.properties=true;
    ImGui::SameLine();
    if(ImGui::Button("Delete",{98,23})){project_->remove_device(selected_);editor_.properties=false;}
    ImGui::EndDisabled();
    std::string catalog_label="Device catalog...";
    for(const auto& device:device_catalog_.devices)if(device->id==editor_.descriptor_id)catalog_label=device->model;
    ImGui::SetNextItemWidth(-1);
    if(ImGui::BeginCombo("##device-catalog",catalog_label.c_str())) {
        for(const auto& device:device_catalog_.devices) {
            if(ImGui::Selectable(device->model.c_str(),editor_.descriptor_id==device->id))set_place_device(device->id);
            ImGui::SetItemTooltip("%s",device->description.c_str());
        }
        ImGui::EndCombo();
    }
    if(!device_catalog_.diagnostics.empty() && ImGui::TreeNode("Device catalog warnings")) {
        for(const auto& warning:device_catalog_.diagnostics)ImGui::TextWrapped("%s",warning.c_str());
        ImGui::TreePop();
    }
    if(ImGui::TreeNode("Cables")) {
        for(size_t i=0;i<project_->snapshot().links.size();++i) {
            const auto& l=project_->snapshot().links[i];ImGui::PushID(int(i));
            std::string title=l.resolved()?project_->snapshot().devices[l.source].name+" - "+project_->snapshot().devices[l.target].name:"Unresolved cable";
            ImGui::TextUnformatted(title.c_str());ImGui::SetItemTooltip("%s / %s\n%s",l.from_port.c_str(),l.to_port.c_str(),l.cable_type.c_str());
            if(ImGui::SmallButton("Remove")){project_->disconnect(int(i));ImGui::PopID();break;}
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
    ImGui::TextDisabled("Topology edits reset traffic.");ImGui::Separator();
}
void PktRenderer::draw_editor_properties() {
    if(!editor_.properties || selected_<0 || selected_>=int(project_->snapshot().devices.size()))return;
    const auto& d=project_->snapshot().devices[selected_];
    if(editor_.property_ref!=d.ref_id || editor_.property_revision!=project_->revision()) {
        bool changed=editor_.property_ref!=d.ref_id;
        editor_.device_name=d.name;editor_.ssid=d.ssid;editor_.config=join(d.running_config);editor_.powered=d.power!="false" && d.power!="0";
        editor_.configuration_issues=project_->configuration_issues(selected_);
        editor_.saved_configuration=device_configuration(d);editor_.startup_configuration=join(d.startup_config);
        if(changed)editor_.saved_interface=0;
        if(changed){editor_.property_port=0;editor_.route_interface.clear();editor_.route_next_hop.clear();}
        if(!d.ports.empty()) {
            editor_.property_port=std::clamp(editor_.property_port,0,int(d.ports.size())-1);
            editor_.port=project_->configured_port(selected_,editor_.property_port);
        }
        editor_.property_ref=d.ref_id;editor_.property_revision=project_->revision();
    }
    ImGui::SetNextWindowSize({660,720},ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x/2-330,90},ImGuiCond_FirstUseEver);
    if(!ImGui::Begin("Device properties",&editor_.properties)){ImGui::End();return;}
    ImGui::Text("%s  |  %s",d.name.c_str(),d.model.c_str());
    ImGui::TextDisabled("Apply settings to restart traffic. Ctrl+S saves the project.");
    if(ImGui::BeginTabBar("Configuration tabs")) {
        if(d.descriptor && ImGui::BeginTabItem("Device")) {
            draw_descriptor_ui(d);ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("General")) {
            ImGui::InputText("Name",&editor_.device_name);ImGui::Checkbox("Powered on",&editor_.powered);
            ImGui::InputText("Wireless SSID",&editor_.ssid);
            if(ImGui::Button("Apply device settings")) {
                try{project_->update_device(selected_,editor_.device_name,editor_.powered,editor_.ssid,d.running_config);editor_.selection=d.ref_id;editor_message("Device settings applied.");}
                catch(const std::exception& e){editor_message(e.what(),true);}
            }
            ImGui::SeparatorText("Configuration checks");
            if(editor_.configuration_issues.empty())ImGui::TextWrapped("No addressing or interface warnings detected.");
            for(const auto& issue:editor_.configuration_issues){ImGui::PushStyleColor(ImGuiCol_Text,{1.f,.73f,.32f,1.f});ImGui::TextWrapped("%s",issue.c_str());ImGui::PopStyleColor();}
            if(net_->devices[selected_].role==Role::Router) {
                ImGui::SeparatorText("Router setup");
                ImGui::TextWrapped("Assign an IPv4 address and subnet mask to each connected interface. Use a different subnet on each side. Set each host's gateway to the router address on its own subnet. Connected networks route automatically; add static routes for networks beyond another router.");
            }
            ImGui::Text("Imported family: %s",family_name(editor_.saved_configuration.family));
            if(!project_->snapshot().import_diagnostics.empty() && ImGui::CollapsingHeader("Import mapping notes"))for(const auto& note:project_->snapshot().import_diagnostics)ImGui::TextWrapped("%s",note.c_str());
            ImGui::TextWrapped("Packet Tracer .pkt/.pka imports keep their IOS commands, device identities and assets. Save edited networks as .ptre or .netsim; exporting Packet Tracer files is not supported.");
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Interfaces")) {
            const auto& ports=editor_ports(selected_);
            if(ImGui::BeginTable("Interface overview",4,ImGuiTableFlags_Borders|ImGuiTableFlags_RowBg|ImGuiTableFlags_ScrollY,{0,160})) {
                ImGui::TableSetupColumn("Interface");ImGui::TableSetupColumn("IPv4 / prefix");ImGui::TableSetupColumn("Admin");ImGui::TableSetupColumn("Link");ImGui::TableHeadersRow();
                for(const auto& live:net_->devices[selected_].ifaces) {
                    ImGui::TableNextRow();ImGui::TableNextColumn();
                    if(live.index<int(d.ports.size())) {
                        if(ImGui::Selectable(live.name.c_str(),live.index==editor_.property_port,ImGuiSelectableFlags_SpanAllColumns)){editor_.property_port=live.index;editor_.port=project_->configured_port(selected_,live.index);}
                    } else ImGui::TextUnformatted(live.name.c_str());
                    ImGui::TableNextColumn();ImGui::Text("%s",live.ip.is_zero()?"unassigned":(live.ip.str()+"/"+std::to_string(live.prefix)).c_str());
                    ImGui::TableNextColumn();ImGui::TextUnformatted(live.admin_up?"enabled":"disabled");
                    ImGui::TableNextColumn();ImGui::TextUnformatted(live.up && live.peer>=0 && net_->devices[live.peer/1000].ifaces[live.peer%1000].up?"up":"down");
                }
                ImGui::EndTable();
            }
            if(!ports.empty()) {
                ImGui::SeparatorText(editor_.port.name.c_str());
                bool management=editor_.port.kind=="eConsole" || editor_.port.kind=="eRS232" || editor_.port.kind=="eAuxiliary" || editor_.port.kind=="eUSB";
                bool up=editor_.port.power!="false" && editor_.port.power!="0";
                if(ImGui::Checkbox("Port enabled",&up))editor_.port.power=up?"true":"false";
                ImGui::BeginDisabled(management);
                if(ImGui::Checkbox("Obtain address using DHCP",&editor_.port.dhcp_enabled) && editor_.port.dhcp_enabled)editor_.port.ip.clear();
                ImGui::BeginDisabled(editor_.port.dhcp_enabled);
                ImGui::InputText("IPv4 address",&editor_.port.ip);ImGui::InputText("Subnet mask",&editor_.port.subnet);ImGui::EndDisabled();
                if(net_->devices[selected_].role==Role::Host || net_->devices[selected_].home_router)ImGui::InputText("Gateway",&editor_.port.gateway);
                ImGui::InputText("DNS",&editor_.port.dns);ImGui::EndDisabled();
                if(management)ImGui::TextDisabled("Management port: no IP forwarding.");
                if(ImGui::Button("Apply port settings")) {
                    try{project_->update_port(selected_,editor_.property_port,editor_.port);editor_message("Port settings applied; simulation restarted.");}
                    catch(const std::exception& e){editor_message(e.what(),true);}
                }
                ImGui::InputText("MAC address",&editor_.port.mac);
                ImGui::TextDisabled("Use Apply port settings after changing the MAC address.");
                if(editor_.port.mac.empty())ImGui::TextWrapped("No MAC was recorded. The simulator uses a generated fallback; it is not a Packet Tracer address.");
                ImGui::TextWrapped("The table shows current addresses, including DHCP leases and IOS subinterfaces. Edit subinterfaces in the IOS tab. Fields show saved configuration. IOS commands and form changes use the same interface settings.");
            }
            ImGui::EndTabItem();
        }
        if(net_->devices[selected_].role==Role::Router && ImGui::BeginTabItem("Routing")) {
            ImGui::TextWrapped("Connected routes install when the interface is enabled and cabled. Static routes need a reachable next hop or an outgoing interface.");
            if(ImGui::BeginTable("Installed routes",4,ImGuiTableFlags_Borders|ImGuiTableFlags_RowBg|ImGuiTableFlags_ScrollY,{0,165})) {
                ImGui::TableSetupColumn("Network");ImGui::TableSetupColumn("Next hop");ImGui::TableSetupColumn("Interface");ImGui::TableSetupColumn("Source");ImGui::TableHeadersRow();
                const auto& device=net_->devices[selected_];
                for(const auto& route:device.routes) {
                    ImGui::TableNextRow();ImGui::TableNextColumn();ImGui::Text("%s/%u",Ipv4Addr{route.prefix.net.v & route.prefix.mask().v}.str().c_str(),unsigned(route.prefix.bits));
                    ImGui::TableNextColumn();ImGui::TextUnformatted(route.next_hop.is_zero()?"on-link":route.next_hop.str().c_str());
                    ImGui::TableNextColumn();ImGui::TextUnformatted(device.ifaces[route.out_iface%1000].name.c_str());
                    ImGui::TableNextColumn();ImGui::TextUnformatted(route.distance==0?"connected":route.distance==120?"RIP (simplified)":"static");
                }
                ImGui::EndTable();
            }
            ImGui::InputText("Destination network",&editor_.route_network);ImGui::InputText("Route mask",&editor_.route_mask);ImGui::InputText("Next hop",&editor_.route_next_hop);
            if(ImGui::BeginCombo("Outgoing interface",editor_.route_interface.empty()?"Resolve via next hop":editor_.route_interface.c_str())) {
                if(ImGui::Selectable("Resolve via next hop",editor_.route_interface.empty()))editor_.route_interface.clear();
                for(const auto& p:net_->devices[selected_].ifaces)if(p.name.find("Console")==std::string::npos && ImGui::Selectable(p.name.c_str(),editor_.route_interface==p.name))editor_.route_interface=p.name;
                ImGui::EndCombo();
            }
            if(ImGui::Button("Add static route")) {
                try{project_->add_static_route(selected_,editor_.route_network,editor_.route_mask,editor_.route_next_hop,editor_.route_interface);editor_message("Static route saved. Unreachable next hops remain uninstalled.");}
                catch(const std::exception& e){editor_message(e.what(),true);}
            }
            ImGui::SeparatorText("Configured static routes");
            for(size_t i=0;i<d.running_config.size();++i)if(d.running_config[i].rfind("ip route ",0)==0) {
                ImGui::PushID(int(i));
                if(ImGui::SmallButton("Remove")) {
                    auto config=d.running_config;config.erase(config.begin()+i);
                    try{project_->update_device(selected_,d.name,d.power!="false" && d.power!="0",d.ssid,config);editor_message("Static route removed.");}catch(const std::exception& e){editor_message(e.what(),true);}
                    ImGui::PopID();break;
                }
                ImGui::SameLine();ImGui::TextWrapped("%s",d.running_config[i].c_str());ImGui::PopID();
            }
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("IOS configuration")) {
            ImGui::TextWrapped("Edit a running configuration or paste configuration commands. Supported: interface addresses, shutdown/no shutdown, VLANs/trunks, dot1Q subinterfaces, static routes, DHCP pools and NAT. Other commands are preserved; this is not a full IOS emulator.");
            ImGui::InputTextMultiline("##running-config",&editor_.config,{-1,360});
            if(ImGui::Button("Apply running configuration")) {
                try{project_->update_device(selected_,d.name,d.power!="false" && d.power!="0",d.ssid,lines(editor_.config));editor_message("Running configuration applied.");}
                catch(const std::exception& e){editor_message(e.what(),true);}
            }
            ImGui::Checkbox("Show saved startup configuration",&editor_.show_startup);
            if(editor_.show_startup)ImGui::InputTextMultiline("##startup",&editor_.startup_configuration,{-1,160},ImGuiInputTextFlags_ReadOnly);
            ImGui::TextWrapped("Example:\ninterface GigabitEthernet0/0\n ip address 192.168.1.1 255.255.255.0\n no shutdown\n!\nip route 10.0.0.0 255.0.0.0 192.168.1.2");
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Saved settings")) {
            ImGui::TextWrapped("Saved configuration from the file and IOS commands. This view does not run DHCP or generate replacement addresses. Live packet behavior is approximate.");
            auto& saved=editor_.saved_configuration;
            if(ImGui::BeginTable("Saved interfaces",4,ImGuiTableFlags_Borders|ImGuiTableFlags_RowBg|ImGuiTableFlags_ScrollY,{0,175})) {
                ImGui::TableSetupColumn("Interface");ImGui::TableSetupColumn("Primary IPv4");ImGui::TableSetupColumn("Saved MAC");ImGui::TableSetupColumn("VLAN / mode");ImGui::TableHeadersRow();
                for(size_t i=0;i<saved.interfaces.size();++i) {
                    const auto& iface=saved.interfaces[i];ImGui::TableNextRow();ImGui::TableNextColumn();
                    if(ImGui::Selectable(iface.name.c_str(),int(i)==editor_.saved_interface,ImGuiSelectableFlags_SpanAllColumns))editor_.saved_interface=int(i);
                    ImGui::TableNextColumn();ImGui::TextUnformatted(iface.addresses.empty()?"unassigned":iface.addresses[0].address.c_str());
                    ImGui::TableNextColumn();ImGui::TextUnformatted(iface.mac.empty()?"not recorded":iface.mac.c_str());
                    ImGui::TableNextColumn();if(iface.encapsulation_vlan)ImGui::Text("dot1Q %d",iface.encapsulation_vlan);else if(!iface.switchport_mode.empty())ImGui::Text("%s / %d",iface.switchport_mode.c_str(),iface.access_vlan);
                }
                ImGui::EndTable();
            }
            if(!saved.interfaces.empty()) {
                editor_.saved_interface=std::clamp(editor_.saved_interface,0,int(saved.interfaces.size())-1);const auto& iface=saved.interfaces[editor_.saved_interface];
                ImGui::TextWrapped("%s | %s | %s",iface.name.c_str(),iface.port_index<0?"logical interface":"hardware port",iface.enabled?"enabled":"administratively disabled");
                ImGui::TextWrapped("Mapping: %s | MAC source: %s",iface.name_source.empty()?"native":iface.name_source.c_str(),iface.mac_source.c_str());
                if(!iface.bia.empty())ImGui::Text("Burned-in address: %s",iface.bia.c_str());
                if(!iface.ipv4_source.empty())ImGui::Text("IPv4 source: %s",iface.ipv4_source.c_str());
                if(!iface.description.empty())ImGui::TextWrapped("Description: %s",iface.description.c_str());
                for(const auto& address:iface.addresses)ImGui::Text("IPv4: %s  mask %s%s",address.address.c_str(),address.mask.empty()?"not recorded":address.mask.c_str(),address.secondary?" (secondary)":" (primary)");
                for(const auto& address:iface.ipv6_addresses)ImGui::TextWrapped("IPv6: %s",address.c_str());
                if(!iface.ipv6_link_local.empty())ImGui::TextWrapped("IPv6 link-local: %s",iface.ipv6_link_local.c_str());
                if(!iface.gateway.empty() || !iface.dns.empty())ImGui::Text("Gateway: %s | DNS: %s",iface.gateway.c_str(),iface.dns.c_str());
                if(iface.dhcp)ImGui::TextUnformatted(iface.saved_lease?"IPv4 mode: DHCP (lease restored from saved server table)":"IPv4 mode: DHCP");
                if(!iface.switchport_mode.empty())ImGui::TextWrapped("Mode: %s | access VLAN %d | voice VLAN %d | native VLAN %d | allowed VLANs %s",iface.switchport_mode.c_str(),iface.access_vlan,iface.voice_vlan,iface.native_vlan,iface.allowed_vlans.c_str());
            }
            if(ImGui::BeginTable("Saved VLAN database",3,ImGuiTableFlags_Borders|ImGuiTableFlags_RowBg|ImGuiTableFlags_ScrollY,{0,115})) {
                ImGui::TableSetupColumn("VLAN ID");ImGui::TableSetupColumn("Name");ImGui::TableSetupColumn("Source / RSPAN");ImGui::TableHeadersRow();
                for(const auto& vlan:saved.vlans){ImGui::TableNextRow();ImGui::TableNextColumn();ImGui::Text("%d",vlan.id);ImGui::TableNextColumn();ImGui::TextUnformatted(vlan.name.c_str());ImGui::TableNextColumn();ImGui::Text("%s%s",vlan.source.c_str(),vlan.rspan?" / RSPAN":"");}
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    if(!editor_.status.empty())ImGui::TextWrapped("%s",editor_.status.c_str());
    ImGui::End();
}
void PktRenderer::draw_editor_dialogs() {
    if(editor_.examples_next){ImGui::OpenPopup("Built-in examples");editor_.examples_next=false;}
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),ImGuiCond_Appearing,{.5f,.5f});
    ImGui::SetNextWindowSize({630,0},ImGuiCond_Appearing);
    if(ImGui::BeginPopupModal("Built-in examples",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Load a fresh, editable copy generated in memory. Experiment freely and save to your own file. Reloading always restores the original example.");
        ImGui::Separator();
        for(const auto& example:project_examples())if(ImGui::Selectable(example.title.c_str(),editor_.selected_example==example.id,ImGuiSelectableFlags_NoAutoClosePopups))editor_.selected_example=example.id;
        const auto& selected=project_example(editor_.selected_example);
        ImGui::Separator();ImGui::TextWrapped("%s",selected.description.c_str());
        for(const auto& step:selected.steps){ImGui::Bullet();ImGui::SameLine();ImGui::TextWrapped("%s",step.c_str());}
        ImGui::Separator();
        if(ImGui::Button("Load example",{140,0})){ImGui::CloseCurrentPopup();request_editor_action(EditorState::Example);}
        ImGui::SameLine();if(ImGui::Button("Cancel",{100,0}))ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if(editor_.unsaved_next){ImGui::OpenPopup("Unsaved changes");editor_.unsaved_next=false;}
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),ImGuiCond_Appearing,{.5f,.5f});
    if(ImGui::BeginPopupModal("Unsaved changes",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Save your changes before continuing?");
        if(ImGui::Button("Save",{100,0})){ImGui::CloseCurrentPopup();save_editor_project();}
        ImGui::SameLine();if(ImGui::Button("Discard",{100,0})){ImGui::CloseCurrentPopup();perform_editor_action();}
        ImGui::SameLine();if(ImGui::Button("Cancel",{100,0})){editor_.pending=EditorState::None;ImGui::CloseCurrentPopup();}
        ImGui::EndPopup();
    }
    bool model=editor_.file_purpose==EditorState::SceneModel || editor_.file_purpose==EditorState::DeviceModel;
    bool png=editor_.file_purpose!=EditorState::Network && !model;
    const char* chooser=model?"3D models":png?"PNG images":"Network files";
    if(editor_.chooser_next){ImGui::OpenPopup(chooser);editor_.chooser_next=false;}
    ImGui::SetNextWindowSize({800,570},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),ImGuiCond_Appearing,{.5f,.5f});
    if(ImGui::BeginPopupModal(chooser,nullptr,ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::TextUnformatted(model?"Import a static GLB, OBJ or PLY model":png?"Choose a PNG image for this background or material":editor_.save_mode?"Save project (.ptre / .netsim)":"Open .ptre / .netsim or import .pkt / .pka");
        auto navigate=[&](const fs::path& path){std::error_code ec;auto full=fs::absolute(path,ec);if(ec || !fs::is_directory(full,ec)){editor_message("Directory not found",true);return;}editor_.directory=editor_.directory_input=full.lexically_normal().string();};
        if(ImGui::Button("Up"))navigate(fs::path(editor_.directory).parent_path());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-55);bool go=ImGui::InputText("##directory",&editor_.directory_input,ImGuiInputTextFlags_EnterReturnsTrue);ImGui::SameLine();if(ImGui::Button("Go") || go)navigate(editor_.directory_input);
        ImGui::Checkbox("Show all files",&editor_.show_all);
        ImGui::BeginChild("##files",{0,-110},ImGuiChildFlags_Borders);
        std::error_code error;std::vector<fs::directory_entry> entries;
        for(fs::directory_iterator it(editor_.directory,error),end;!error && it!=end;it.increment(error)) {
            std::error_code ec;bool directory=it->is_directory(ec);if(!directory && !it->is_regular_file(ec))continue;
            auto ext=lower(it->path().extension().string());
            if(directory || editor_.show_all || (model?(ext==".glb" || ext==".obj" || ext==".ply"):png?ext==".png":ext==".ptre" || ext==".netsim" || (!editor_.save_mode && (ext==".pkt" || ext==".pka"))))entries.push_back(*it);
        }
        std::sort(entries.begin(),entries.end(),[](const auto& a,const auto& b){std::error_code ec;bool ad=a.is_directory(ec),bd=b.is_directory(ec);return ad!=bd?ad:lower(a.path().filename().string())<lower(b.path().filename().string());});
        if(error)ImGui::TextWrapped("%s",error.message().c_str());
        bool submit=false;
        for(auto& entry:entries) {
            std::error_code ec;bool dir=entry.is_directory(ec);std::string name=entry.path().filename().string();
            if(ImGui::Selectable(((dir?"[Folder] ":"         ")+name).c_str(),editor_.filename==name,ImGuiSelectableFlags_AllowDoubleClick)) {
                if(dir){navigate(entry.path());break;}
                editor_.filename=name;if(ImGui::IsMouseDoubleClicked(0))submit=true;
            }
        }
        ImGui::EndChild();
        ImGui::SetNextItemWidth(-1);submit|=ImGui::InputText("##filename",&editor_.filename,ImGuiInputTextFlags_EnterReturnsTrue);
        if(editor_.error)ImGui::TextWrapped("%s",editor_.status.c_str());else ImGui::TextDisabled("%s",model?"Models and their textures are bundled in .ptre projects.":png?"PNG images are embedded in the saved project.":editor_.save_mode?"Resources are embedded; PKT source files remain intact.":"Double-click a file to open it.");
        ImGui::BeginDisabled(editor_.filename.empty());if(ImGui::Button(editor_.save_mode?"Save":"Open",{100,0}))submit=true;ImGui::EndDisabled();
        ImGui::SameLine();if(ImGui::Button("Cancel",{100,0})){if(!png && !model)editor_.pending=EditorState::None;ImGui::CloseCurrentPopup();}
        if(submit && !editor_.filename.empty()) {
            try {
                auto path=fs::path(editor_.directory)/editor_.filename;
                if(fs::is_directory(path))navigate(path);
                else if(model) {
                    if(editor_.file_purpose==EditorState::SceneModel){cube_selection_=project_->import_scene_model(editor_.file_target,editor_.model_spawn,path.string());selected_=-1;}
                    else {
                        int d=editor_.model_device;
                        if(d<0 || d>=int(project_->snapshot().devices.size()) || project_->snapshot().devices[d].ref_id!=editor_.file_target)throw std::runtime_error("Device no longer exists");
                        project_->import_device_model(d,path.string());
                    }
                    editor_.chooser_done=true;editor_message("Imported "+path.filename().string());
                }
                else if(png) {
                    if(lower(path.extension().string())!=".png")throw std::runtime_error("Choose a .png image.");
                    if(!textures_.file(path.string()).id)throw std::runtime_error("Cannot decode this PNG image.");
                    switch(editor_.file_purpose) {
                        case EditorState::ModelPNG:project_->import_model_texture(editor_.file_target,editor_.model_device,editor_.model_part,path.string());break;
                        case EditorState::CubePNG:project_->import_scene_texture(editor_.file_target,path.string());break;
                        case EditorState::FloorPNG:project_->import_floor_texture(editor_.file_target,path.string());break;
                        case EditorState::LogicalBackground:project_->import_background(false,editor_.file_target,path.string());break;
                        case EditorState::PhysicalBackground:project_->import_background(true,editor_.file_target,path.string());break;
                        default:break;
                    }
                    editor_.chooser_done=true;editor_message("Imported "+path.filename().string());
                }
                else if(editor_.save_mode) {
                    if(path.extension().empty())path+=".ptre";
                    auto ext=lower(path.extension().string());
                    if(ext!=".ptre" && ext!=".netsim")throw std::runtime_error("Use the .ptre or .netsim extension for native projects.");
                    if(fs::exists(path)){editor_.replace_path=path.string();ImGui::OpenPopup("Replace project?");}
                    else finish_editor_save(path.string());
                }else {
                    project_->open(path.string());editor_.fit=editor_.reload_assets=true;editor_.tool=EditorState::Select;editor_.properties=false;
                    editor_.chooser_done=true;editor_message("Opened "+path.filename().string());
                }
            }catch(const std::exception& e){editor_message(e.what(),true);}
        }
        ImGui::SetNextWindowSizeConstraints({440,0},{600,900});
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),ImGuiCond_Appearing,{.5f,.5f});
        if(ImGui::BeginPopupModal("Replace project?",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("Replace %s?",editor_.replace_path.c_str());
            if(ImGui::Button("Replace")){try{finish_editor_save(editor_.replace_path);ImGui::CloseCurrentPopup();}catch(const std::exception& e){editor_message(e.what(),true);}}
            ImGui::SameLine();if(ImGui::Button("Cancel"))ImGui::CloseCurrentPopup();ImGui::EndPopup();
        }
        if(editor_.chooser_done){editor_.chooser_done=false;ImGui::CloseCurrentPopup();}
        ImGui::EndPopup();
    }
    if(editor_.cable_popup){ImGui::OpenPopup("Connect devices");editor_.cable_popup=false;}
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),ImGuiCond_Appearing,{.5f,.5f});
    if(ImGui::BeginPopupModal("Connect devices",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        bool valid=editor_.source>=0 && editor_.target>=0 && editor_.source<int(project_->snapshot().devices.size()) && editor_.target<int(project_->snapshot().devices.size());
        if(valid) {
            ImGui::Text("%s",cable_name(editor_.cable));
            auto choose=[&](const char* label,int dev,int& port){
                const auto& ports=editor_ports(dev);std::vector<int> allowed;
                for(auto& p:ports)if(!p.occupied && project_->port_accepts(dev,p.index,editor_.cable))allowed.push_back(p.index);
                if(std::find(allowed.begin(),allowed.end(),port)==allowed.end())port=allowed.empty()?-1:allowed[0];
                ImGui::Text("%s: %s",label,project_->snapshot().devices[dev].name.c_str());
                if(ImGui::BeginCombo(label,port<0?"No compatible free port":ports[port].name.c_str())) {
                    for(int p:allowed)if(ImGui::Selectable(ports[p].name.c_str(),port==p))port=p;
                    ImGui::EndCombo();
                }
            };
            choose("From port",editor_.source,editor_.source_port);choose("To port",editor_.target,editor_.target_port);
            ImGui::BeginDisabled(editor_.source_port<0 || editor_.target_port<0);
            if(ImGui::Button("Connect",{110,0})) {
                try{project_->connect(editor_.source,editor_.source_port,editor_.target,editor_.target_port,editor_.cable);editor_.source=editor_.target=-1;editor_message("Cable connected. Click two devices to connect another.");ImGui::CloseCurrentPopup();}
                catch(const std::exception& e){editor_message(e.what(),true);}
            }ImGui::EndDisabled();ImGui::SameLine();
        }else ImGui::TextUnformatted("An endpoint no longer exists.");
        if(ImGui::Button("Cancel",{110,0})){editor_.source=editor_.target=-1;ImGui::CloseCurrentPopup();}
        if(editor_.error)ImGui::TextWrapped("%s",editor_.status.c_str());
        ImGui::EndPopup();
    }
}
}
