#pragma once
#include "pkt_reader.h"
#include "pkt_zip.h"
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
enum class CableKind { Straight, CrossOver, Fiber, SerialDCE, SerialDTE, Console };
const char* device_template_name(DeviceTemplate type);
const char* cable_name(CableKind type);
struct ProjectPort { int index; std::string name, kind; bool occupied; };

class NetworkProject {
public:
    NetworkProject();
    void create(const std::string& name = "Untitled network");
    void open(const std::string& path); // transactional: errors leave the project untouched
    void save(const std::string& path); // same-directory temporary + atomic rename
    Document& document() { return document_; }
    const Document& document() const { return document_; }
    const Snapshot& snapshot() const { return document_.snapshots.at(0); }
    const std::string& path() const { return path_; }
    const std::string& asset_source() const { return asset_source_; }
    const std::string& name() const { return name_; }
    bool dirty() const { return dirty_; }
    uint64_t revision() const { return revision_; }
    uint64_t simulation_revision() const { return simulation_revision_; }
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    void undo();
    void redo();
    int add_device(DeviceTemplate type, double x, double y,
                   const std::string& cluster = "root", int physical_container = -1);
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
private:
    Document document_;
    std::string name_, path_, asset_source_;
    ProjectFiles package_files_;
    bool dirty_ = false;
    uint64_t revision_ = 0, simulation_revision_=0;
    std::vector<Snapshot> undo_, redo_;
    void checkpoint();
    void changed(bool simulation=true);
};
}
