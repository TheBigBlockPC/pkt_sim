#include "pkt_rack.h"
#include "pkt_device_descriptor.h"
#include "pkt_device_config.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <stdexcept>
namespace pkt {
int rack_container(const Snapshot& s,int dev) {
    if(dev<0 || dev>=int(s.physical.placements.size()))return -1;
    int n=s.physical.placements[dev].node_index;
    for(size_t depth=0;n>=0 && n<int(s.physical.nodes.size()) && depth<s.physical.nodes.size();++depth){if(s.physical.nodes[n].kind=="4")return n;n=s.physical.nodes[n].parent;}
    return -1;
}
int rack_device_units(const Device& d){if(d.descriptor && d.descriptor->rack_units>0)return d.descriptor->rack_units;return device_family(d.kind,d.model)==DeviceFamily::Host?5:2;}
double rack_unit_center(int slot,int units){return rack_top-(slot-1+units*.5)*rack_unit_height;}
int rack_slot_at_height(double z,int units){return std::clamp(int(std::round(std::clamp((rack_top-z)/rack_unit_height-units*.5+1,-1000000.,1000000.))),1,rack_capacity-units+1);}
namespace {
using Occupied=std::array<bool,rack_capacity>;
bool free(const Occupied& used,int slot,int units){if(slot<1 || slot+units-1>rack_capacity)return false;for(int i=slot-1;i<slot-1+units;++i)if(used[i])return false;return true;}
int nearest(const Occupied& used,int desired,int units){for(int d=0;d<rack_capacity;++d){if(free(used,desired-d,units))return desired-d;if(d && free(used,desired+d,units))return desired+d;}return 0;}
void occupy(Occupied& used,int slot,int units){for(int i=slot-1;i<std::min(rack_capacity,slot-1+units);++i)if(i>=0)used[i]=true;}
}
std::vector<int> rack_layout(const Snapshot& s) {
    std::vector<int> slots(s.devices.size());std::map<int,Occupied> used;
    for(size_t d=0;d<s.devices.size();++d) {
        int rack=rack_container(s,int(d));if(rack<0)continue;
        int n=s.physical.placements[d].node_index,units=rack_device_units(s.devices[d]);
        int desired=std::clamp(s.physical.nodes[n].slot,1,rack_capacity-units+1);
        int slot=nearest(used[rack],desired,units);
        // Overfull imported inventories remain bounded; editing them requires
        // free units. Never invent positions outside the physical rack.
        slots[d]=slot?slot:desired;occupy(used[rack],slots[d],units);
    }
    return slots;
}
int available_rack_slot(const Snapshot& s,int rack,int units,int desired) {
    auto slots=rack_layout(s);Occupied used{};
    for(size_t d=0;d<s.devices.size();++d)if(rack_container(s,int(d))==rack)occupy(used,slots[d],rack_device_units(s.devices[d]));
    return nearest(used,std::clamp(desired,1,rack_capacity-units+1),units);
}
Transform3D rack_transform(const Snapshot& s,int dev,const std::vector<int>& slots) {
    Transform3D t;t.position[2]=rack_unit_center(slots[dev],rack_device_units(s.devices[dev]));return t;
}
Transform3D constrain_rack_transform(const Snapshot& s,int dev,const Transform3D& requested) {
    int rack=rack_container(s,dev);if(rack<0)return requested;
    auto slots=rack_layout(s);int units=rack_device_units(s.devices[dev]);
    int desired=rack_slot_at_height(requested.position[2],units);
    if(desired==slots[dev])return rack_transform(s,dev,slots);
    Occupied used{};
    for(size_t d=0;d<s.devices.size();++d)if(int(d)!=dev && rack_container(s,int(d))==rack)occupy(used,slots[d],rack_device_units(s.devices[d]));
    int slot=nearest(used,desired,units);if(!slot)throw std::runtime_error("No free rack units for this component");
    Transform3D t;t.position[2]=rack_unit_center(slot,units);return t;
}
void apply_rack_layout(Snapshot& s,const std::vector<int>& slots,int rack) {
    for(size_t d=0;d<s.devices.size();++d)if(rack_container(s,int(d))==rack) {
        int n=s.physical.placements[d].node_index;if(n==rack)continue;
        s.physical.nodes[n].slot=slots[d];s.physical.nodes[n].position={{double(slots[d]),0}};
        s.devices[d].physical_position={{160,70+(slots[d]-1)*rack_map_unit}};
    }
}
}
