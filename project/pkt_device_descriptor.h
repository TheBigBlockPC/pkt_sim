#pragma once
#include "pkt_reader.h"
#include "pkt_zip.h"
#include "pkt_model3d.h"
#include "../third_party/json.hpp"
#include <array>
#include <memory>

namespace pkt {
using DescriptorJson = nlohmann::json;
struct DescriptorPort {
    std::string id, medium, connector, role, panel, kind;
    double u=0, v=0, speed_mbps=0;
};
struct DeviceDescriptor {
    std::string id, version, manufacturer, model, kind, description, icon;
    std::array<double,3> size{}; // width, depth, height in metres (Z up)
    int rack_units=0;
    std::shared_ptr<const Model3D> model3d;
    ProjectFiles files;
    std::vector<uint8_t> package;
    DescriptorJson identity, hardware, layout;
    std::vector<DescriptorPort> ports;
    std::string startup, cli, interactions;
};
// ZIP contents stay in memory. Both archive and JSON schemas are checked.
std::shared_ptr<const DeviceDescriptor> decode_device_descriptor(const std::vector<uint8_t>& bytes);
struct DeviceCatalog {
    std::vector<std::shared_ptr<const DeviceDescriptor>> devices;
    std::vector<std::string> diagnostics;
    void load(const std::string& directory);
};
// Each callback gets a fresh bounded interpreter and JSON copies of metadata.
// Only returned instance state may affect the saved model.
DescriptorJson descriptor_startup(const DeviceDescriptor& descriptor);
DescriptorJson descriptor_state(const Device& device);
DescriptorJson descriptor_interact(const Device& device,const std::string& action,const std::string& target="");
std::string descriptor_cli(const Device& device,const std::string& command);
void validate_descriptor_state(const DeviceDescriptor& descriptor,const DescriptorJson& state);
void restore_device_descriptor(Device& device);
}
