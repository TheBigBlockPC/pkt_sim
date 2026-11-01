#pragma once
#include "pkt_reader.h"
#include "pkt_scene_data.h"
#include <vector>
namespace pkt {
constexpr int rack_capacity=42;
constexpr double rack_unit_height=.04445, rack_bottom=.1;
constexpr double rack_top=rack_bottom+rack_capacity*rack_unit_height;
constexpr double rack_map_unit=32;
int rack_container(const Snapshot& snapshot,int device);
int rack_device_units(const Device& device);
double rack_unit_center(int slot,int units);
int rack_slot_at_height(double height,int units);
std::vector<int> rack_layout(const Snapshot& snapshot);
int available_rack_slot(const Snapshot& snapshot,int rack,int units,int desired);
Transform3D rack_transform(const Snapshot& snapshot,int device,const std::vector<int>& slots);
Transform3D constrain_rack_transform(const Snapshot& snapshot,int device,const Transform3D& requested);
void apply_rack_layout(Snapshot& snapshot,const std::vector<int>& slots,int rack);
}
