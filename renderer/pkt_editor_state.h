#pragma once
#include "pkt_project.h"
#include "pkt_device_config.h"
#include <limits>
#include <map>
namespace pkt {
struct EditorState {
    enum Tool { Select, Place, Connect } tool=Select;
    enum Action { None, New, Open, Quit, Example } pending=None;
    bool examples_next=false;
    std::string selected_example="lan-services";
    DeviceTemplate device=DeviceTemplate::PC;
    std::string descriptor_id;
    std::map<std::string,std::string> terminal_inputs,terminal_outputs;
    CableKind cable=CableKind::Straight;
    uint64_t bound_revision=std::numeric_limits<uint64_t>::max(), bound_simulation=0, bound_assets=0, cache_revision=0;
    bool fit=true,reload_assets=true;
    std::string selection, title, status="Choose a device to place, or open a network.";
    bool error=false;
    int drag_device=-1, source=-1, target=-1, source_port=-1,target_port=-1;
    bool cable_popup=false,properties=false;
    bool chooser_next=false,save_mode=false,show_all=false,chooser_done=false;
    enum FilePurpose { Network, CubePNG, FloorPNG, LogicalBackground, PhysicalBackground, SceneModel, DeviceModel, ModelPNG } file_purpose=Network;
    std::string file_target;
    int model_device=-1;
    size_t model_part=0;
    Transform3D model_spawn;
    bool unsaved_next=false;
    std::string directory,directory_input,filename,replace_path;
    std::map<int,std::vector<ProjectPort>> cached_ports;
    std::string property_ref;
    uint64_t property_revision=0;
    int property_port=-1;
    std::string device_name,ssid,config;
    bool powered=true;
    Port port;
    DeviceConfiguration saved_configuration;
    int saved_interface=0;
    bool show_startup=false;
    std::string startup_configuration;
    std::vector<std::string> configuration_issues;
    std::string route_network="0.0.0.0",route_mask="0.0.0.0",route_next_hop,route_interface;
    double last_device_click=-1;
    int last_clicked_device=-1;
};
}
