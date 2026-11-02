// pkt_reader.h — C++ model + C ABI for the PKT/PKA reader shared object.
//
// The reader is a faithful port of the Python implementation in pkt_viewer/,
// built from the behavioral specs in PTRE/. It decodes the three input profiles
// (plain / modern / legacy), decompresses the payload, and derives a
// simulation-oriented model (devices, links, ports, configs, physical placement).
// The authoritative decompressed payload bytes are retained verbatim for
// losslessness; the model is a derived view.
//
// The C ABI (extern "C") makes libpkt_reader.so loadable standalone (via dlopen
// or from C / Python / other languages). The pkt:: C++ model is the primary
// in-build interface for the renderer and simulator shared objects.

#pragma once

#include <cstddef>
#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

typedef void* pkt_reader_t;

#define PKT_READER_DEFAULT_MAX_BYTES (512ull * 1024ull * 1024ull)

// Load a .pkt/.pka file. Returns NULL on error; call pkt_reader_last_error()
// for the message. max_bytes bounds both the input and the decompressed output.
pkt_reader_t pkt_reader_load(const char* path, unsigned long long max_bytes);

// Decode from an in-memory buffer (same profile selection as load).
// Returns 0 on success and stores the handle in *out, or nonzero on error.
int pkt_reader_load_bytes(const unsigned char* data, size_t len,
                          unsigned long long max_bytes, pkt_reader_t* out);

void pkt_reader_free(pkt_reader_t h);

// Thread-local description of the most recent failure ("" if none).
const char* pkt_reader_last_error(void);

// --- Document-level facts ---
const char* pkt_reader_profile(pkt_reader_t h);        // "plain" / "modern" / "legacy"
const char* pkt_reader_root_tag(pkt_reader_t h);       // e.g. PACKETTRACER5
long        pkt_reader_snapshot_count(pkt_reader_t h);

// --- Stage hashes (lowercase hex, "" when not applicable to the profile) ---
const char* pkt_reader_input_sha256(pkt_reader_t h);        // raw file bytes
const char* pkt_reader_envelope_sha256(pkt_reader_t h);     // after outer transform (modern)
const char* pkt_reader_plaintext_sha256(pkt_reader_t h);    // after Twofish-EAX (modern)
const char* pkt_reader_compressed_sha256(pkt_reader_t h);   // after inner transform
const char* pkt_reader_payload_sha256(pkt_reader_t h);      // decompressed XML

// --- Derived model counts for a snapshot index (0 = first network) ---
long pkt_reader_device_count(pkt_reader_t h, long snapshot);
long pkt_reader_link_count(pkt_reader_t h, long snapshot);
long pkt_reader_resolved_link_count(pkt_reader_t h, long snapshot);
long pkt_reader_port_count(pkt_reader_t h, long snapshot);
long pkt_reader_running_config_count(pkt_reader_t h, long snapshot);

// Tab-separated model dump for a snapshot (verification / debugging).
// Caller frees the result with pkt_reader_free_string.
char* pkt_reader_dump(pkt_reader_t h, long snapshot);
void pkt_reader_free_string(char* s);

#ifdef __cplusplus
} // extern "C"
#endif

#ifdef __cplusplus
#include <optional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pkt {
struct DeviceDescriptor;

// A hardware port object (MODULE/SLOT/.../PORT). Only explicit saved fields are
// kept; named interfaces retain the evidence used to map hardware to IOS.
struct Port {
    std::string name;
    std::string name_source, module_model, bia, description, speed, duplex;
    std::vector<int> hardware_slots;
    int module_port_index=-1;
    std::string ipv6_link_local;
    std::vector<std::string> ipv6_addresses;
    std::string lease_ip, lease_mask, lease_gateway, lease_dns, lease_server;
    std::string source_path;
    std::string kind; // PORT/TYPE (e.g. eCopperGigabitEthernet)
    std::string ip;   // PORT/IP
    std::string subnet, gateway, dns, mac, power;
    bool dhcp_enabled = false;
};

struct DhcpPoolConfig {
    std::string network, mask, start, end, gateway, dns;
};

struct VlanConfig {
    int id=1;
    std::string name, source="saved database";
    bool rspan=false;
};
struct DhcpLeaseConfig {
    std::string ip, mac, host_port, lease_time, mask, gateway, dns;
};

struct Device {
    int index = 0;
    std::string ref_id;       // ENGINE/SAVE_REF_ID (cable join key)
    std::string name;         // ENGINE/NAME
    std::string kind;         // ENGINE/TYPE text (Router, Switch, Pc, ...)
    std::string model;        // ENGINE/TYPE @model (2911, 2960-24TT, ...)
    std::string system_name;  // ENGINE/SYS_NAME
    std::string power;        // ENGINE/POWER
    // Explicit native descriptor attachment; imported PKT scripts remain inert.
    std::vector<uint8_t> descriptor_package;
    std::string descriptor_state;
    std::shared_ptr<const DeviceDescriptor> descriptor;
    std::optional<std::pair<double, double>> position; // WORKSPACE/LOGICAL X/Y
    std::optional<std::pair<double, double>> physical_position; // CPUR scene coordinates
    std::string logical_icon, physical_icon; // keys into Snapshot::images
    std::string cluster;      // WORKSPACE/LOGICAL/DEVCLUSTERID
    std::string source_path;
    std::vector<Port> ports;
    std::vector<std::string> running_config; // ENGINE/RUNNINGCONFIG/LINE (ordered)
    std::vector<std::string> startup_config; // ENGINE/STARTUPCONFIG/LINE (ordered)
    std::string ssid;         // saved wireless SSID (server or client)
    std::string gateway;
    std::string dns, base_mac;
    std::vector<VlanConfig> vlans; // ENGINE/VLANS is distinct from IOS text
    std::string lan_ip, lan_subnet, internet_ip, internet_subnet, internet_gateway;
    std::vector<DhcpPoolConfig> dhcp_pools; // saved pools, including disabled servers
    std::vector<DhcpLeaseConfig> dhcp_leases;
    std::optional<bool> dhcp_server_enabled;
    std::optional<bool> dns_enabled, http_enabled;
};

struct Link {
    int index = 0;
    std::string kind;         // LINK/TYPE (eCopper)
    std::string cable_type;   // CABLE/TYPE (eStraightThrough / eCrossOver)
    std::string from_ref;     // CABLE/FROM (SAVE_REF_ID)
    std::string to_ref;       // CABLE/TO
    std::string from_port;    // first CABLE/PORT (source interface label)
    std::string to_port;      // second CABLE/PORT (destination interface label)
    std::string functional;   // CABLE/FUNCTIONAL
    std::string source_path;
    bool recognized = false;  // endpoint structure matched FROM/PORT/TO/PORT
    int source = -1;          // device index (-1 unresolved)
    int target = -1;
    bool resolved() const { return recognized && source >= 0 && target >= 0; }
};

struct Note {
    std::string text;
    std::pair<double, double> position{0.0, 0.0};
    std::string cluster;
    std::string source_path;
};

struct PhysicalNode {
    int index = 0;
    std::string name;
    std::string kind;        // NODE/TYPE
    std::string uuid;        // NODE/UUID_STR
    std::vector<std::string> uuid_path;
    std::string source_path;
    std::optional<std::pair<double, double>> position;
    std::string background;
    double width = 0, height = 0, sx = 1, sy = 1;
    bool tiled = false;
    int slot = 0, subslot = 0;
    int parent = -1;
    std::vector<int> children;
    std::vector<int> device_indices;
};

struct PhysicalPlacement {
    int device_index = 0;
    std::vector<std::string> uuid_path;
    int node_index = -1; // -1 unresolved
    std::string reason;
};

struct PhysicalWorkspace {
    std::vector<PhysicalNode> nodes;
    std::vector<int> roots;
    std::vector<PhysicalPlacement> placements; // indexed by device index
    std::vector<std::string> diagnostics;
};

struct LogicalCluster {
    std::string id, name, background;
    std::vector<uint8_t> background_bytes;
    std::optional<std::pair<double,double>> position;
    bool tiled = false;
    int parent = -1;
};

struct EmbeddedImage {
    std::string path;
    std::vector<uint8_t> bytes;
};

struct Snapshot {
    std::string role;        // "User / current", "Initial / reset", ...
    std::string version;
    std::string source_path;
    std::vector<Device> devices;
    std::vector<Link> links;
    std::vector<Note> notes;
    std::vector<std::string> diagnostics;
    std::vector<std::string> import_diagnostics; // uncertain interface mappings
    PhysicalWorkspace physical;
    std::vector<EmbeddedImage> images;
    std::vector<LogicalCluster> clusters;
    std::string logical_background;
    bool logical_background_tiled = false;
    std::vector<uint8_t> logical_background_bytes;
};

struct Document {
    std::vector<uint8_t> payload; // authoritative decompressed bytes
    std::string profile;          // plain / modern / legacy
    std::string source;
    std::string root_tag;
    std::string version;
    std::vector<Snapshot> snapshots;
    std::vector<std::string> diagnostics;

    // Verification stage hashes ("" when not applicable).
    std::string input_sha256;
    std::string envelope_sha256;
    std::string plaintext_sha256;
    std::string compressed_sha256;
    std::string payload_sha256;

    bool authenticated() const { return profile == "modern"; }
};

class DecodeError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

Document load(const std::string& path, unsigned long long max_bytes = PKT_READER_DEFAULT_MAX_BYTES);
Document decode(const std::vector<uint8_t>& data, const std::string& source = "",
                unsigned long long max_bytes = PKT_READER_DEFAULT_MAX_BYTES);

} // namespace pkt
#endif
