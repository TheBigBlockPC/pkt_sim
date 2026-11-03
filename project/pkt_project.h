#pragma once
#include "pkt_reader.h"
#include "pkt_zip.h"
#include "pkt_scene_data.h"
#include "pkt_rack.h"
#include "pkt_device_descriptor.h"
#include "pkt_examples.h"
#include <cstdint>
#include <string>
#include <vector>

namespace pkt {
// Version 1, human-readable XML. Embedded resources and imported source XML
// travel with the project; PKT/PKA import never writes over the source file.
std::string encode_project(const Document& document, const std::string& name);
Document decode_project(const std::string& xml, std::string* name = nullptr);
std::string encode_ptre(const Document& document, const std::string& name,
                        const ProjectFiles& retained = {});
Document decode_ptre(const std::string& bytes, std::string* name = nullptr,
                     ProjectFiles* retained = nullptr);

enum class DeviceTemplate { PC, Laptop, Server, Switch, Router, AccessPoint };
enum class CableKind { Straight, CrossOver, Fiber, SerialDCE, SerialDTE, Console, Coax };
const char* device_template_name(DeviceTemplate type);
const char* cable_name(CableKind type);
struct ProjectPort { int index; std::string name, kind; bool occupied; };

class NetworkProject {
public:
    NetworkProject();
    void create(const std::string& name = "Untitled network");
    void open(const std::string& path); // transactional: errors leave the project untouched
    void save(const std::string& path); // same-directory temporary + atomic rename
    void load_example(const std::string& id,const DeviceCatalog& catalog);
    bool is_example() const { return !example_id_.empty(); }
    const std::string& example_id() const { return example_id_; }
    Document& document() { return document_; }
    const Document& document() const { return document_; }
    const Snapshot& snapshot() const { return document_.snapshots.at(0); }
    const std::string& path() const { return path_; }
    const std::string& asset_source() const { return asset_source_; }
    const std::string& name() const { return name_; }
    bool dirty() const { return dirty_; }
    uint64_t revision() const { return revision_; }
    uint64_t simulation_revision() const { return simulation_revision_; }
    uint64_t asset_revision() const { return asset_revision_; }
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    void undo();
    void redo();
    int add_device(DeviceTemplate type, double x, double y,
                   const std::string& cluster = "root", int physical_container = -1);
    int add_device(std::shared_ptr<const DeviceDescriptor> descriptor,double x,double y,
                   const std::string& cluster = "root",int physical_container = -1);
    void device_action(int device,const std::string& action,const std::string& target="");
    std::string device_command(int device,const std::string& command) const;
    void remove_device(int device);
    void move_device(int device, double x, double y, bool physical);
    std::vector<ProjectPort> ports(int device) const;
    bool port_accepts(int device, int port, CableKind cable) const;
    int connect(int from, int from_port, int to, int to_port, CableKind cable);
    void disconnect(int link);
    void update_device(int device, const std::string& name, bool powered,
                       const std::string& ssid, const std::vector<std::string>& config);
    void update_port(int device, int port, const Port& settings);
    Port configured_port(int device, int port) const;
    std::vector<std::string> configuration_issues(int device) const;
    void add_static_route(int device, const std::string& network, const std::string& mask,
                          const std::string& next_hop, const std::string& interface = "");
    const PhysicalScene& physical_scene() const { return scene_; }
    std::string add_scene_cube(const std::string& location, const Transform3D& transform);
    void update_scene_cube(const SceneCube& cube);
    void remove_scene_cube(const std::string& id);
    Transform3D constrain_device_transform(int device, const Transform3D& transform) const;
    void transform_device(int device, const Transform3D& transform);
    std::string import_scene_model(const std::string& location,const Transform3D& transform,const std::string& path);
    void import_device_model(int device,const std::string& path);
    void clear_device_model(int device);
    // Empty target addresses the device index; other targets are scene object IDs.
    void import_model_texture(const std::string& target,int device,size_t part,const std::string& png_path);
    void set_model_texture(const std::string& target,int device,size_t part,const std::string& texture);
    std::shared_ptr<const Model3D> scene_model(const ModelBinding& binding) const;
    std::shared_ptr<const Model3D> device_model(int device) const;
    ModelBinding device_model_binding(int device) const;
    void import_scene_texture(const std::string& cube, const std::string& png_path);
    std::string floor_texture(const std::string& location) const;
    void set_floor_texture(const std::string& location,const std::string& texture);
    void import_floor_texture(const std::string& location,const std::string& png_path);
    // Backgrounds belong to a logical cluster (empty ID for an unclustered
    // workspace) or a physical node UUID, and travel in either native format.
    void import_background(bool physical,const std::string& container,const std::string& png_path);
    void clear_background(bool physical,const std::string& container);
    void set_background_tiled(bool physical,const std::string& container,bool tiled);
private:
    Document document_;
    std::string name_, path_, asset_source_, example_id_;
    ProjectFiles package_files_;
    bool dirty_ = false;
    uint64_t revision_ = 0, simulation_revision_=0, asset_revision_=0;
    PhysicalScene scene_;
    struct History { Snapshot snapshot; PhysicalScene scene; bool simulation=true, assets=false; };
    std::vector<History> undo_, redo_;
    std::string next_scene_texture_key() const;
    std::string next_scene_model_key() const;
    void checkpoint(bool simulation=true,bool assets=false);
    void changed(bool simulation=true,bool assets=false);
    int insert_device(Device device,double x,double y,const std::string& cluster,int container);
};
}
