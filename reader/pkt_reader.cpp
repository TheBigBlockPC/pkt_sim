// pkt_reader.cpp — PKT/PKA reader: profile decode, byte transforms, Twofish-EAX,
// zlib decompression, safe XML parse, and the derived simulation model.
//
// Faithful port of pkt_viewer/parser.py + crypto.py + physical.py, built from the
// PTRE/ behavioral specs. The authoritative decompressed payload is retained
// verbatim; the model is a derived view. Stage SHA-256 hashes are computed and
// exposed so the port can be verified against the documented vectors.

#include "pkt_reader.h"
#include "pkt_device_config.h"
#include "pkt_crypto.h"

#include "tinyxml2.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <random>
#include <set>
#include <unordered_map>

using namespace tinyxml2;

namespace {

// ---------------------------------------------------------------- SHA-256 ----
struct SHA256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint64_t len = 0;
    uint8_t buf[64];
    size_t buf_len = 0;

    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    void transform(const uint8_t* c) {
        static const uint32_t K[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t(c[i * 4]) << 24) | (uint32_t(c[i * 4 + 1]) << 16) |
                   (uint32_t(c[i * 4 + 2]) << 8) | uint32_t(c[i * 4 + 3]);
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], cc = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
            uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += cc; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    void update(const uint8_t* data, size_t n) {
        len += n;
        while (n) {
            size_t take = std::min(n, size_t(64) - buf_len);
            std::memcpy(buf + buf_len, data, take);
            buf_len += take; data += take; n -= take;
            if (buf_len == 64) { transform(buf); buf_len = 0; }
        }
    }

    std::array<uint8_t, 32> final() {
        uint64_t bitlen = len * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (buf_len != 56) update(&zero, 1);
        uint8_t lenb[8];
        for (int i = 0; i < 8; ++i) lenb[i] = uint8_t((bitlen >> (56 - 8 * i)) & 0xff);
        update(lenb, 8);
        std::array<uint8_t, 32> out{};
        for (int i = 0; i < 8; ++i) {
            out[i * 4] = uint8_t(h[i] >> 24); out[i * 4 + 1] = uint8_t(h[i] >> 16);
            out[i * 4 + 2] = uint8_t(h[i] >> 8); out[i * 4 + 3] = uint8_t(h[i]);
        }
        return out;
    }
};

std::string sha256_hex(const uint8_t* data, size_t n) {
    SHA256 s;
    s.update(data, n);
    auto d = s.final();
    static const char* hx = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (uint8_t b : d) { out.push_back(hx[b >> 4]); out.push_back(hx[b & 15]); }
    return out;
}

// ------------------------------------------------------------- byte transforms
// Modern outer transform: envelope[i] = data[N-1-i] ^ low8(N * (1-i)).
std::vector<uint8_t> outer_transform(const std::vector<uint8_t>& data) {
    size_t N = data.size();
    std::vector<uint8_t> env(N);
    uint8_t n_low = uint8_t(N & 0xFF);
    for (size_t i = 0; i < N; ++i) {
        int64_t t = 1 - int64_t(i);
        uint8_t mask = uint8_t((n_low * uint8_t(t & 0xFF)) & 0xFF);
        env[i] = data[N - 1 - i] ^ mask;
    }
    return env;
}

// Inner / legacy in-place transform: out[i] = data[i] ^ low8(L - i).
std::vector<uint8_t> inner_transform(const std::vector<uint8_t>& data) {
    size_t L = data.size();
    std::vector<uint8_t> out(L);
    for (size_t i = 0; i < L; ++i)
        out[i] = data[i] ^ uint8_t((L - i) & 0xFF);
    return out;
}

// ------------------------------------------------------------------- zlib ----
// Inflate a zlib-wrapped DEFLATE stream (windowBits=15 verifies the ADLER32
// checksum). `size` is the declared decompressed length (already <= max_bytes).
std::vector<uint8_t> inflate_zlib(const uint8_t* in, size_t inlen, uint32_t size) {
    z_stream s{};
    if (inflateInit2(&s, 15) != Z_OK)
        throw pkt::DecodeError("zlib inflateInit failed");
    std::vector<uint8_t> out;
    out.reserve(std::min<size_t>(size, size_t(1) << 20));
    std::vector<uint8_t> chunk(64 * 1024);
    size_t ipos = 0;
    bool done = false;
    while (ipos < inlen && !done) {
        s.next_in = const_cast<Bytef*>(in + ipos);
        s.avail_in = static_cast<unsigned int>(inlen - ipos);
        s.next_out = chunk.data();
        s.avail_out = static_cast<unsigned int>(chunk.size());
        int r = inflate(&s, 0);
        size_t produced = chunk.size() - s.avail_out;
        ipos = inlen - s.avail_in;
        out.insert(out.end(), chunk.begin(), chunk.begin() + produced);
        if (out.size() > size) {
            inflateEnd(&s);
            throw pkt::DecodeError("Decompressed output exceeds its declared size.");
        }
        if (r == Z_STREAM_END)
            done = true;
        else if (r == Z_BUF_ERROR && produced == 0) {
            inflateEnd(&s);
            throw pkt::DecodeError("Compressed document is truncated or exceeds its declared size.");
        } else if (r != Z_OK) {
            inflateEnd(&s);
            throw pkt::DecodeError("zlib inflate error.");
        }
    }
    inflateEnd(&s);
    if (!done)
        throw pkt::DecodeError("Compressed document is truncated or exceeds its declared size.");
    if (out.size() != size)
        throw pkt::DecodeError("Decompressed size mismatch.");
    if (ipos != inlen)
        throw pkt::DecodeError("Unexpected data after the compressed document.");
    return out;
}

std::vector<uint8_t> decompress_compressed(const std::vector<uint8_t>& compressed,
                                           unsigned long long max_bytes) {
    if (compressed.size() < 6)
        throw pkt::DecodeError("Compressed document is too short.");
    uint32_t size = uint32_t(compressed[0]) << 24 | uint32_t(compressed[1]) << 16 |
                    uint32_t(compressed[2]) << 8 | uint32_t(compressed[3]);
    if (size > max_bytes)
        throw pkt::DecodeError("Declared payload exceeds the " + std::to_string(max_bytes) + "-byte limit.");
    return inflate_zlib(compressed.data() + 4, compressed.size() - 4, size);
}

// --------------------------------------------------------------- XML helpers --
std::string make_sentinel() {
    static const char* hx = "0123456789abcdef";
    std::random_device rd;
    std::string s;
    s.reserve(16);
    for (int i = 0; i < 16; ++i)
        s.push_back(hx[rd() & 15]);
    return s;
}

std::string restore_0x03(std::string s, const std::string& sentinel) {
    if (sentinel.empty() || s.find(sentinel) == std::string::npos)
        return s;
    std::string out;
    out.reserve(s.size());
    size_t pos = 0;
    while (pos < s.size()) {
        size_t found = s.find(sentinel, pos);
        if (found == std::string::npos) { out += s.substr(pos); break; }
        out += s.substr(pos, found - pos);
        out.push_back('\x03');
        pos = found + sentinel.size();
    }
    return out;
}

bool has_bytes(const std::vector<uint8_t>& hay, const char* needle) {
    size_t nl = std::strlen(needle);
    if (nl == 0 || hay.size() < nl)
        return false;
    for (size_t i = 0; i + nl <= hay.size(); ++i)
        if (hay[i] == uint8_t(needle[0]) && std::equal(needle + 1, needle + nl, hay.data() + i + 1))
            return true;
    return false;
}

void parse_xml(const std::vector<uint8_t>& payload, XMLDocument& doc,
               std::string& sentinel, std::vector<std::string>& diags) {
    bool has_0x03 = std::find(payload.begin(), payload.end(), uint8_t(0x03)) != payload.end();
    bool utf16_bom = payload.size() >= 2 &&
                     ((payload[0] == 0xFF && payload[1] == 0xFE) ||
                      (payload[0] == 0xFE && payload[1] == 0xFF));
    std::vector<uint8_t> derived;
    if (has_0x03 && !utf16_bom) {
        sentinel = make_sentinel();
        derived.reserve(payload.size() + 64);
        for (uint8_t b : payload) {
            if (b == 0x03)
                derived.insert(derived.end(), sentinel.begin(), sentinel.end());
            else
                derived.push_back(b);
        }
        diags.push_back("Preserved XML-incompatible 0x03 banner delimiters in the derived tree; "
                        "original payload is unchanged.");
    } else {
        derived = payload;
    }
    // Reject DTD / entity declarations (no external resource expansion).
    if (has_bytes(derived, "<!DOCTYPE") || has_bytes(derived, "<!ENTITY"))
        throw pkt::DecodeError("XML document type / entity declarations are not allowed.");
    // Element count + nesting bounds (upper bounds; '<' in text only overcounts).
    int depth = 0, maxdepth = 0;
    long elements = 0;
    for (uint8_t b : derived) {
        if (b == '<') { ++depth; if (depth > maxdepth) maxdepth = depth; ++elements; }
        else if (b == '>' && depth > 0) --depth;
    }
    if (elements > 1000000)
        throw pkt::DecodeError("XML exceeds the element count limit.");
    if (maxdepth > 512)
        throw pkt::DecodeError("XML exceeds the nesting limit.");

    XMLError err = doc.Parse(reinterpret_cast<const char*>(derived.data()), derived.size());
    if (err != XML_SUCCESS)
        throw pkt::DecodeError(std::string("Invalid XML document: ") + doc.ErrorStr());
    const XMLElement* root = doc.RootElement();
    if (!root)
        throw pkt::DecodeError("Invalid XML document: no root element.");
    static const std::set<std::string> ROOTS = {
        "PACKETTRACER", "PACKETTRACER5", "PACKETTRACER_ACTIVITY", "PACKETTRACER5_ACTIVITY"};
    if (!ROOTS.count(root->Name()))
        throw pkt::DecodeError("Unsupported document root: '" + std::string(root->Name()) + "'.");
}

// First child element matching a slash-separated path (ElementTree .find).
const XMLElement* find_path(const XMLElement* node, const std::string& path) {
    if (!node)
        return nullptr;
    const XMLElement* cur = node;
    size_t start = 0;
    for (size_t i = 0; i <= path.size(); ++i) {
        bool at_end = (i == path.size());
        bool at_sep = !at_end && path[i] == '/';
        if (!at_end && !at_sep)
            continue;
        if (start < i) {
            std::string seg = path.substr(start, i - start);
            cur = cur ? cur->FirstChildElement(seg.c_str()) : nullptr;
            if (!cur)
                return nullptr;
        }
        start = i + 1;
    }
    return cur;
}

std::string text_of(const XMLElement* node, const std::string& path) {
    const XMLElement* e = find_path(node, path);
    const char* t = e ? e->GetText() : nullptr;
    return t ? std::string(t) : std::string();
}

// Returns `def` when the element has no text (ET .text is None), else the text.
std::string extract(const XMLElement* node, const std::string& path,
                    const std::string& sentinel, const std::string& def = "") {
    const XMLElement* e = find_path(node, path);
    const char* t = e ? e->GetText() : nullptr;
    std::string s = t ? std::string(t) : def;
    return restore_0x03(s, sentinel);
}

std::string line_text(const XMLElement* line, const std::string& sentinel) {
    const char* t = line ? line->GetText() : nullptr;
    return restore_0x03(t ? std::string(t) : std::string(), sentinel);
}

std::optional<std::pair<double, double>> parse_position(const XMLElement* node,
                                                        const std::string& xp,
                                                        const std::string& yp) {
    const XMLElement* xe = find_path(node, xp);
    const XMLElement* ye = find_path(node, yp);
    if (!xe || !ye || !xe->GetText() || !ye->GetText())
        return std::nullopt;
    double x = 0, y = 0;
    try {
        x = std::stod(xe->GetText());
        y = std::stod(ye->GetText());
    } catch (...) {
        return std::nullopt;
    }
    if (!std::isfinite(x) || !std::isfinite(y))
        return std::nullopt;
    return std::make_pair(x, y);
}

// Indexed source path like /PACKETTRACER5/NETWORK/DEVICES/DEVICE[3].
std::string path_of(const XMLElement* e) {
    std::vector<std::string> segs;
    const XMLElement* n = e;
    while (n) {
        const char* name = n->Name();
        int idx = 1;
        const XMLElement* sib = n;
        while ((sib = sib->PreviousSiblingElement(name)) != nullptr)
            ++idx;
        segs.push_back(std::string(name) + "[" + std::to_string(idx) + "]");
        const XMLNode* parent = n->Parent();
        n = parent ? parent->ToElement() : nullptr;
    }
    std::reverse(segs.begin(), segs.end());
    std::string out;
    for (const auto& s : segs) { out += '/'; out += s; }
    return out;
}

std::string split_and_strip(const std::string& raw, char sep) {
    // caller splits; helper just strips one token
    (void)sep;
    size_t a = raw.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return "";
    size_t b = raw.find_last_not_of(" \t\r\n");
    return raw.substr(a, b - a + 1);
}

std::vector<std::string> split_comma(const std::string& raw) {
    std::vector<std::string> parts;
    std::string cur;
    for (char c : raw) {
        if (c == ',') { parts.push_back(split_and_strip(cur, ',')); cur.clear(); }
        else
            cur.push_back(c);
    }
    parts.push_back(split_and_strip(cur, ','));
    return parts;
}

std::string path_key(const std::vector<std::string>& p) {
    std::string k;
    for (const auto& s : p) { k += s; k.push_back('\x01'); }
    return k;
}

std::string ssid_of(const XMLElement* engine, const std::string& sentinel) {
    if (!engine)
        return "";
    std::string s = extract(engine, "WIRELESS_SERVER/WIRELESS_COMMON/SSID", sentinel);
    if (s.empty())
        s = extract(engine, "WIRELESS_CLIENT/WIRELESS_COMMON/SSID", sentinel);
    return s;
}

void collect_ports(const XMLElement* engine, const std::string& sentinel,
                   std::vector<pkt::Port>& ports) {
    std::vector<const XMLElement*> hardware;
    for (const XMLElement* m = engine->FirstChildElement("MODULE"); m;
         m = m->NextSiblingElement("MODULE"))
        hardware.push_back(m);
    if (hardware.empty())
        return;
    struct Frame { const XMLElement* el; std::string parent_tag; };
    std::vector<Frame> pending;
    for (auto it = hardware.rbegin(); it != hardware.rend(); ++it)
        pending.push_back({*it, "ENGINE"});
    while (!pending.empty()) {
        Frame f = pending.back();
        pending.pop_back();
        std::string tag = f.el->Name();
        if (tag == "PORT" && f.parent_tag == "MODULE") {
            pkt::Port p;
            p.kind = extract(f.el, "TYPE", sentinel);
            p.name=extract(f.el,"NAME",sentinel);
            if(p.name.empty())p.name=extract(f.el,"INTERFACE_NAME",sentinel);
            if(!p.name.empty())p.name_source="saved name";
            const auto* module=f.el->Parent()?f.el->Parent()->ToElement():nullptr;
            if(module)p.module_model=extract(module,"MODEL",sentinel);
            p.module_port_index=0;
            for(auto* sibling=f.el->PreviousSiblingElement("PORT");sibling;sibling=sibling->PreviousSiblingElement("PORT"))if(pkt::interface_type(extract(sibling,"TYPE",sentinel))==pkt::interface_type(p.kind))++p.module_port_index;
            for(auto* ancestor=module;ancestor;ancestor=ancestor->Parent()?ancestor->Parent()->ToElement():nullptr)if(std::string(ancestor->Name())=="SLOT" || std::string(ancestor->Name())=="SUB_SLOT") {
                int slot=0;for(auto* sibling=ancestor->PreviousSiblingElement(ancestor->Name());sibling;sibling=sibling->PreviousSiblingElement(ancestor->Name()))++slot;
                p.hardware_slots.push_back(slot);
            }
            std::reverse(p.hardware_slots.begin(),p.hardware_slots.end());
            p.bia=extract(f.el,"BIA",sentinel);p.description=extract(f.el,"DESCRIPTION",sentinel);
            p.speed=extract(f.el,"SPEED",sentinel);p.duplex=extract(f.el,"FULLDUPLEX",sentinel);
            p.ipv6_link_local=extract(f.el,"IPV6_LINK_LOCAL",sentinel);
            if(const auto* addresses=f.el->FirstChildElement("IPV6_ADDRESSES"))
                for(const auto* address=addresses->FirstChildElement();address;address=address->NextSiblingElement()) {
                    auto value=extract(address,"ADDRESS",sentinel);
                    if(value.empty())value=line_text(address,sentinel);
                    auto prefix=extract(address,"PREFIX",sentinel);if(prefix.empty())prefix=extract(address,"PREFIX_LENGTH",sentinel);
                    if(!prefix.empty() && value.find('/')==value.npos)value+="/"+prefix;
                    if(!value.empty())p.ipv6_addresses.push_back(value);
                }
            p.ip = extract(f.el, "IP", sentinel);
            p.subnet = extract(f.el, "SUBNET", sentinel);
            p.gateway = extract(f.el, "PORT_GATEWAY", sentinel);
            p.dns = extract(f.el, "PORT_DNS", sentinel);
            p.mac = extract(f.el, "MACADDRESS", sentinel);
            p.power = extract(f.el, "POWER", sentinel);
            std::string dhcp = extract(f.el, "PORT_DHCP_ENABLE", sentinel);
            p.dhcp_enabled = dhcp == "true" || dhcp == "1";
            p.source_path = path_of(f.el);
            ports.push_back(std::move(p));
        } else {
            std::vector<const XMLElement*> kids;
            for (const XMLElement* c = f.el->FirstChildElement(); c; c = c->NextSiblingElement()) {
                std::string ct = c->Name();
                if (ct == "MODULE" || ct == "SLOT" || ct == "SUB_SLOT" || ct == "PORT")
                    kids.push_back(c);
            }
            for (auto it = kids.rbegin(); it != kids.rend(); ++it)
                pending.push_back({*it, tag});
        }
    }
}

// Image payloads are base64-encoded file bytes, sometimes a Qt qCompress blob.
std::vector<uint8_t> image_bytes(const std::string& text) {
    static const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<uint8_t> out;
    unsigned acc = 0; int bits = 0;
    size_t start = text.rfind("base64,"); start = start == std::string::npos ? 0 : start + 7;
    for (size_t i = start; i < text.size(); ++i) {
        unsigned char c = text[i];
        if (std::isspace(c)) continue;
        if (c == '=') break;
        auto n = alphabet.find(c);
        if (n == std::string::npos) return {};
        acc = (acc << 6) | unsigned(n); bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back(uint8_t(acc >> bits)); }
        if (out.size() > 32 * 1024 * 1024) return {};
    }
    if (out.size() > 6 && out[4] == 0x78) {
        size_t n = (size_t(out[0]) << 24) | (size_t(out[1]) << 16) | (size_t(out[2]) << 8) | out[3];
        if (n > 0 && n <= 32 * 1024 * 1024) {
            std::vector<uint8_t> raw(n); uLongf len = n;
            if (uncompress(raw.data(), &len, out.data()+4, out.size()-4) == Z_OK) { raw.resize(len); return raw; }
        }
    }
    return out;
}

void build_snapshot(const XMLElement* root, const std::string& role, const std::string& path,
                    pkt::Snapshot& snap, const std::string& sentinel) {
    snap.role = role;
    snap.version = extract(root, "VERSION", sentinel);
    snap.source_path = path;
    const XMLElement* bank = root->FirstChildElement("PIXMAPBANK");
    for (auto* im = bank ? bank->FirstChildElement("IMAGE") : nullptr; im; im = im->NextSiblingElement("IMAGE")) {
        auto bytes = image_bytes(extract(im, "IMAGE_CONTENT", sentinel));
        if (!bytes.empty()) snap.images.push_back({extract(im, "IMAGE_PATH", sentinel), std::move(bytes)});
    }
    const XMLElement* cluster = find_path(root, "CLUSTERS/ROOTCLUSTER");
    snap.logical_background = extract(cluster, "CLUSTER_BG_IMAGE", sentinel);
    snap.logical_background_tiled = extract(cluster, "TILED_BG", sentinel) == "true";
    snap.logical_background_bytes = image_bytes(extract(cluster, "CLUSTER_EMBEDDED_BG_IMAGE", sentinel));
    std::function<void(const XMLElement*,int)> read_cluster = [&](const XMLElement* el,int parent) {
        if(!el)return;
        pkt::LogicalCluster c;
        c.id=extract(el,"CLUSTERID",sentinel);c.name=extract(el,"NAME",sentinel);
        c.background=extract(el,"CLUSTER_BG_IMAGE",sentinel);
        c.background_bytes=image_bytes(extract(el,"CLUSTER_EMBEDDED_BG_IMAGE",sentinel));
        c.tiled=extract(el,"TILED_BG",sentinel)=="true";c.parent=parent;c.position=parse_position(el,"X","Y");
        int n=int(snap.clusters.size());snap.clusters.push_back(std::move(c));
        for(auto* child=el->FirstChildElement("CLUSTER");child;child=child->NextSiblingElement("CLUSTER"))read_cluster(child,n);
    };
    read_cluster(cluster,-1);

    std::unordered_map<std::string, std::vector<int>> ids; // SAVE_REF_ID -> device indices
    std::vector<std::string> device_phys;                  // raw WORKSPACE/PHYSICAL per device

    const XMLElement* network = root->FirstChildElement("NETWORK");
    const XMLElement* devices_el = network ? network->FirstChildElement("DEVICES") : nullptr;
    int i = 0;
    if (devices_el) {
        for (const XMLElement* node = devices_el->FirstChildElement("DEVICE"); node;
             node = node->NextSiblingElement("DEVICE")) {
            pkt::Device d;
            d.index = i;
            const XMLElement* engine = node->FirstChildElement("ENGINE");
            if (engine)
                collect_ports(engine, sentinel, d.ports);
            d.ref_id = extract(engine, "SAVE_REF_ID", sentinel);
            d.name = extract(engine, "NAME", sentinel, "Device " + std::to_string(i + 1));
            d.kind = extract(engine, "TYPE", sentinel, "Unknown");
            const XMLElement* kind_node = engine ? engine->FirstChildElement("TYPE") : nullptr;
            const char* model = kind_node ? kind_node->Attribute("model") : nullptr;
            d.model = model ? model : "";
            d.system_name = extract(engine, "SYS_NAME", sentinel);
            d.power = extract(engine, "POWER", sentinel);
            d.position = parse_position(node, "WORKSPACE/LOGICAL/X", "WORKSPACE/LOGICAL/Y");
            d.physical_position = parse_position(node, "WORKSPACE/PHYSICAL_CPUR/X", "WORKSPACE/PHYSICAL_CPUR/Y");
            d.logical_icon = extract(node, "WORKSPACE/LOGICAL/CUSTOM_IMAGE_LOGICAL", sentinel);
            d.physical_icon = extract(node, "WORKSPACE/LOGICAL/CUSTOM_IMAGE_PHYSICAL", sentinel);
            d.cluster = extract(node, "WORKSPACE/LOGICAL/DEVCLUSTERID", sentinel);
            d.source_path = path_of(node);
            const XMLElement* rc = find_path(node, "ENGINE/RUNNINGCONFIG");
            if (rc)
                for (const XMLElement* line = rc->FirstChildElement("LINE"); line;
                     line = line->NextSiblingElement("LINE"))
                    d.running_config.push_back(line_text(line, sentinel));
            const XMLElement* sc = find_path(node, "ENGINE/STARTUPCONFIG");
            if (sc)
                for (const XMLElement* line = sc->FirstChildElement("LINE"); line;
                     line = line->NextSiblingElement("LINE"))
                    d.startup_config.push_back(line_text(line, sentinel));
            d.ssid = ssid_of(engine, sentinel);
            d.gateway = extract(engine, "GATEWAY", sentinel);
            d.dns=extract(engine,"DNS_CLIENT/SERVER_IP",sentinel);
            d.base_mac=extract(engine,"BUILD_IN_ADDR",sentinel);
            if(const auto* vlans=engine?engine->FirstChildElement("VLANS"):nullptr)
                for(const auto* el=vlans->FirstChildElement("VLAN");el;el=el->NextSiblingElement("VLAN")) {
                    pkt::VlanConfig vlan;vlan.id=el->IntAttribute("number",0);
                    if(const char* name=el->Attribute("name"))vlan.name=name;
                    vlan.rspan=el->IntAttribute("rspan",0)!=0;
                    if(vlan.id>0 && vlan.id<=4094)d.vlans.push_back(std::move(vlan));
                }
            d.lan_ip = extract(engine, "LAN_IP_ADDRESS", sentinel);
            d.lan_subnet = extract(engine, "LAN_SUBNET_MASK", sentinel);
            d.internet_ip = extract(engine, "INTERNET_IP_ADDRESS", sentinel);
            d.internet_subnet = extract(engine, "INTERNET_SUBNET_MASK", sentinel);
            d.internet_gateway = extract(engine, "DEFAULT_GATEWAY", sentinel);
            auto enabled = [&](const char* path) -> std::optional<bool> {
                std::string s = extract(engine, path, sentinel);
                if (s.empty()) return std::nullopt;
                return s == "1" || s == "true";
            };
            d.dns_enabled = enabled("DNS_SERVER/ENABLED");
            d.http_enabled = enabled("HTTP_SERVER/ENABLED");
            d.dhcp_server_enabled=enabled("DHCP_SERVER/ENABLED");
            if (find_path(engine,"DHCP_SERVER/POOLS")) {
                const XMLElement* pools = find_path(engine, "DHCP_SERVER/POOLS");
                for (const XMLElement* pool = pools ? pools->FirstChildElement("POOL") : nullptr;
                     pool; pool = pool->NextSiblingElement("POOL")) {
                    pkt::DhcpPoolConfig p;
                    p.network = extract(pool, "NETWORK", sentinel);
                    p.mask = extract(pool, "MASK", sentinel);
                    p.start = extract(pool, "START_IP", sentinel);
                    p.end = extract(pool, "END_IP", sentinel);
                    p.gateway = extract(pool, "DEFAULT_ROUTER", sentinel);
                    p.dns = extract(pool, "DNS_SERVER", sentinel);
                    if(const auto* leases=pool->FirstChildElement("DHCP_POOL_LEASES"))
                        for(const auto* lease=leases->FirstChildElement("DHCP_POOL_LEASE");lease;lease=lease->NextSiblingElement("DHCP_POOL_LEASE")) {
                            pkt::DhcpLeaseConfig saved;saved.ip=extract(lease,"IP_ADDRESS",sentinel);saved.mac=extract(lease,"MAC_ADDRESS",sentinel);
                            saved.host_port=extract(lease,"HOST_PORT",sentinel);saved.lease_time=extract(lease,"LEASE_TIME",sentinel);saved.mask=p.mask;saved.gateway=p.gateway;saved.dns=p.dns;d.dhcp_leases.push_back(std::move(saved));
                        }
                    d.dhcp_pools.push_back(std::move(p));
                }
            }

            pkt::map_device_interfaces(d,snap.import_diagnostics);
            if (d.position == std::nullopt)
                snap.diagnostics.push_back(d.name +
                                           ": missing/invalid saved logical coordinates; using a "
                                           "display fallback.");
            if (!d.ref_id.empty())
                ids[d.ref_id].push_back(d.index);
            else
                snap.diagnostics.push_back(d.name +
                                           ": no SAVE_REF_ID; endpoints cannot resolve to this "
                                           "device.");
            device_phys.push_back(text_of(node, "WORKSPACE/PHYSICAL"));
            snap.devices.push_back(std::move(d));
            ++i;
        }
    }
    for (const auto& kv : ids)
        if (kv.second.size() > 1)
            snap.diagnostics.push_back("Ambiguous duplicate device reference: " + kv.first + ".");

    const XMLElement* links_el = network ? network->FirstChildElement("LINKS") : nullptr;
    if (links_el) {
        int li = 0;
        for (const XMLElement* node = links_el->FirstChildElement("LINK"); node;
             node = node->NextSiblingElement("LINK")) {
            pkt::Link l;
            l.index = li;
            l.kind = extract(node, "TYPE", sentinel);
            l.source_path = path_of(node);
            const XMLElement* cable = node->FirstChildElement("CABLE");
            l.cable_type = cable ? extract(cable, "TYPE", sentinel) : "";
            l.from_ref = cable ? extract(cable, "FROM", sentinel) : "";
            l.to_ref = cable ? extract(cable, "TO", sentinel) : "";
            l.functional = cable ? extract(cable, "FUNCTIONAL", sentinel) : "";
            std::vector<std::string> endpoints;
            std::vector<const XMLElement*> port_els;
            if (cable) {
                for (const XMLElement* c = cable->FirstChildElement(); c; c = c->NextSiblingElement()) {
                    std::string tag = c->Name();
                    if (tag == "FROM" || tag == "TO" || tag == "PORT")
                        endpoints.push_back(tag);
                }
                for (const XMLElement* p = cable->FirstChildElement("PORT"); p;
                     p = p->NextSiblingElement("PORT"))
                    port_els.push_back(p);
            }
            l.recognized = endpoints.size() == 4 && endpoints[0] == "FROM" &&
                           endpoints[1] == "PORT" && endpoints[2] == "TO" && endpoints[3] == "PORT";
            if (l.recognized) {
                l.from_port = port_els.size() >= 1 ? line_text(port_els[0], sentinel) : "";
                l.to_port = port_els.size() >= 2 ? line_text(port_els[1], sentinel) : "";
                auto it = ids.find(l.from_ref);
                if (it != ids.end() && it->second.size() == 1)
                    l.source = it->second[0];
                auto it2 = ids.find(l.to_ref);
                if (it2 != ids.end() && it2->second.size() == 1)
                    l.target = it2->second[0];
            }
            if (!l.resolved())
                snap.diagnostics.push_back("Link " + std::to_string(li + 1) +
                                           ": unrecognized cable structure or unresolved endpoint; "
                                           "retained in XML.");
            snap.links.push_back(std::move(l));
            ++li;
        }
    }

    pkt::reconcile_cable_interfaces(snap);
    pkt::restore_saved_dhcp_leases(snap);
    // Notes
    const XMLElement* phys_ws = root->FirstChildElement("PHYSICALWORKSPACE");
    if (phys_ws) {
        const XMLElement* notes_el = phys_ws->FirstChildElement("NOTES");
        if (notes_el) {
            for (const XMLElement* node = notes_el->FirstChildElement("NOTE"); node;
                 node = node->NextSiblingElement("NOTE")) {
                auto pos = parse_position(node, "X", "Y");
                if (pos) {
                    pkt::Note n;
                    n.text = extract(node, "TEXT", sentinel);
                    n.position = *pos;
                    n.cluster = extract(node, "NOTECLUSTERID", sentinel);
                    n.source_path = path_of(node);
                    snap.notes.push_back(std::move(n));
                }
            }
        }
    }

    // Physical workspace (UUID-path placement joins).
    pkt::PhysicalWorkspace& pw = snap.physical;
    std::unordered_map<std::string, std::vector<int>> by_path;
    std::function<void(const XMLElement*, int, const std::vector<std::string>&)> visit =
        [&](const XMLElement* el, int parent, const std::vector<std::string>& upath) {
            int idx = int(pw.nodes.size());
            pkt::PhysicalNode pn;
            pn.index = idx;
            pn.name = extract(el, "NAME", sentinel, "Unnamed location");
            pn.kind = extract(el, "TYPE", sentinel);
            pn.uuid = extract(el, "UUID_STR", sentinel);
            pn.uuid_path = upath;
            pn.uuid_path.push_back(pn.uuid);
            pn.source_path = path_of(el);
            pn.position = parse_position(el, "X", "Y");
            pn.background = extract(el, "PATH", sentinel);
            auto number = [&](const char* key, double fallback) {
                std::string v = extract(el, key, sentinel);
                char* end = nullptr; double n = std::strtod(v.c_str(), &end);
                return !v.empty() && end && *end == 0 && std::isfinite(n) ? n : fallback;
            };
            pn.width = number("W", 0); pn.height = number("H", 0);
            pn.sx = number("SX", 1); pn.sy = number("SY", 1);
            pn.slot = int(number("SLOT", 0)); pn.subslot = int(number("SUB_SLOT", 0));
            pn.tiled = extract(el, "BG_TILED", sentinel) == "true";
            pn.parent = parent;
            pw.nodes.push_back(pn);
            bool all_nonempty = true;
            for (const auto& u : pn.uuid_path)
                if (u.empty()) { all_nonempty = false; break; }
            if (all_nonempty)
                by_path[path_key(pn.uuid_path)].push_back(idx);
            if (parent < 0)
                pw.roots.push_back(idx);
            else
                pw.nodes[parent].children.push_back(idx);
            const XMLElement* children_el = el->FirstChildElement("CHILDREN");
            if (children_el)
                for (const XMLElement* c = children_el->FirstChildElement("NODE"); c;
                     c = c->NextSiblingElement("NODE"))
                    visit(c, idx, pn.uuid_path);
        };
    if (phys_ws)
        for (const XMLElement* node = phys_ws->FirstChildElement("NODE"); node;
             node = node->NextSiblingElement("NODE"))
            visit(node, -1, {});

    for (size_t di = 0; di < snap.devices.size(); ++di) {
        std::vector<std::string> uuid_path =
            device_phys[di].empty() ? std::vector<std::string>() : split_comma(device_phys[di]);
        pkt::PhysicalPlacement pl;
        pl.device_index = int(di);
        pl.uuid_path = uuid_path;
        auto it = by_path.find(path_key(uuid_path));
        std::vector<int> candidates = (it != by_path.end()) ? it->second : std::vector<int>();
        if (candidates.size() == 1) {
            pl.node_index = candidates[0];
            pw.nodes[candidates[0]].device_indices.push_back(int(di));
        } else {
            std::string reason;
            if (uuid_path.empty())
                reason = "No saved physical UUID path";
            else if (candidates.size() > 1)
                reason = "Ambiguous physical UUID path";
            else
                reason = "Saved physical UUID path does not resolve";
            pl.reason = reason;
            if (!pw.nodes.empty() || !uuid_path.empty())
                pw.diagnostics.push_back(snap.devices[di].name + ": " + reason + ".");
        }
        pw.placements.push_back(std::move(pl));
    }
}

void fill_snapshots(pkt::Document& out, XMLDocument& xml, const std::string& sentinel,
                    std::vector<std::string>& diags) {
    const XMLElement* root = xml.RootElement();
    if (!root)
        throw pkt::DecodeError("Empty document.");
    out.root_tag = root->Name();
    out.version = extract(root, "VERSION", sentinel);
    out.diagnostics = std::move(diags);
    static const std::set<std::string> NETWORK_ROOTS = {"PACKETTRACER", "PACKETTRACER5"};
    if (NETWORK_ROOTS.count(out.root_tag)) {
        pkt::Snapshot snap;
        build_snapshot(root, "Network", std::string("/") + out.root_tag, snap, sentinel);
        out.snapshots.push_back(std::move(snap));
    } else {
        int idx = 0;
        std::unordered_map<std::string, int> counts;
        for (const XMLElement* child = root->FirstChildElement(); child;
             child = child->NextSiblingElement()) {
            if (!NETWORK_ROOTS.count(child->Name()))
                continue;
            counts[child->Name()]++;
            std::string role = idx == 0 ? "User / current"
                           : idx == 1 ? "Initial / reset"
                           : idx == 2 ? "Answer / reference"
                                      : ("Snapshot " + std::to_string(idx + 1));
            pkt::Snapshot snap;
            std::string path = std::string("/") + out.root_tag + "/" + child->Name() +
                               "[" + std::to_string(counts[child->Name()]) + "]";
            build_snapshot(child, role, path, snap, sentinel);
            out.snapshots.push_back(std::move(snap));
            ++idx;
        }
        if (out.snapshots.empty())
            out.diagnostics.push_back("Activity has no recognized network snapshots.");
    }
}

} // namespace

namespace pkt {

Document load(const std::string& path, unsigned long long max_bytes) {
    std::ifstream f(path, std::ios::binary);
    if (!f)
        throw DecodeError("Cannot open file: " + path);
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)),
                              std::istreambuf_iterator<char>());
    return decode(data, path, max_bytes);
}

Document decode(const std::vector<uint8_t>& data, const std::string& source,
                unsigned long long max_bytes) {
    if (max_bytes < 1)
        throw std::invalid_argument("max_bytes must be positive");
    if (data.size() > max_bytes)
        throw DecodeError("Input exceeds the " + std::to_string(max_bytes) + "-byte limit.");
    if (data.empty())
        throw DecodeError("The input file is empty.");

    Document out;
    out.source = source;
    out.input_sha256 = sha256_hex(data.data(), data.size());

    auto finish = [&](XMLDocument& xml, const std::string& profile,
                      std::vector<std::string> diags, const std::string& sentinel,
                      std::vector<uint8_t> payload) {
        out.payload = std::move(payload);
        out.profile = profile;
        out.payload_sha256 = sha256_hex(out.payload.data(), out.payload.size());
        fill_snapshots(out, xml, sentinel, diags);
        return out;
    };

    // Plain profile: complete XML document.
    size_t ws = 0;
    while (ws < data.size() && std::isspace(uint8_t(data[ws])))
        ++ws;
    bool plain_candidate = false;
    {
        const uint8_t* p = data.data() + ws;
        size_t n = data.size() - ws;
        if (n > 0 && p[0] == '<')
            plain_candidate = true;
        if (n >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF)
            plain_candidate = true;
        if (n >= 2 && p[0] == 0xFF && p[1] == 0xFE)
            plain_candidate = true;
        if (n >= 2 && p[0] == 0xFE && p[1] == 0xFF)
            plain_candidate = true;
    }
    std::string plain_error, crypto_error;
    if (plain_candidate) {
        try {
            XMLDocument xml;
            std::string sentinel;
            std::vector<std::string> diags;
            parse_xml(data, xml, sentinel, diags);
            return finish(xml, "plain", std::move(diags), sentinel, data);
        } catch (DecodeError& e) {
            plain_error = e.what();
        }
    }
    // Modern profile: outer transform -> Twofish-EAX -> inner transform -> zlib.
    if (data.size() >= 16) {
        std::vector<uint8_t> envelope = outer_transform(data);
        out.envelope_sha256 = sha256_hex(envelope.data(), envelope.size());
        try {
            std::vector<uint8_t> plaintext = TwofishEAX().decrypt(envelope);
            out.plaintext_sha256 = sha256_hex(plaintext.data(), plaintext.size());
            std::vector<uint8_t> compressed = inner_transform(plaintext);
            out.compressed_sha256 = sha256_hex(compressed.data(), compressed.size());
            std::vector<uint8_t> payload = decompress_compressed(compressed, max_bytes);
            XMLDocument xml;
            std::string sentinel;
            std::vector<std::string> diags;
            parse_xml(payload, xml, sentinel, diags);
            return finish(xml, "modern", std::move(diags), sentinel, std::move(payload));
        } catch (AuthenticationError&) {
            // fall through to legacy
        } catch (CryptoUnavailable& e) {
            crypto_error = e.what();
        }
    }
    // Legacy profile: inner transform on the original bytes -> zlib.
    try {
        std::vector<uint8_t> compressed = inner_transform(data);
        out.compressed_sha256 = sha256_hex(compressed.data(), compressed.size());
        std::vector<uint8_t> payload = decompress_compressed(compressed, max_bytes);
        XMLDocument xml;
        std::string sentinel;
        std::vector<std::string> diags;
        parse_xml(payload, xml, sentinel, diags);
        return finish(xml, "legacy", std::move(diags), sentinel, std::move(payload));
    } catch (DecodeError& e) {
        if (!plain_error.empty())
            throw DecodeError(plain_error + " No valid modern or legacy document was found.");
        if (!crypto_error.empty())
            throw DecodeError(crypto_error + " Legacy decoding also failed: " + e.what());
        throw DecodeError(std::string("Not a supported PKT document (modern authentication failed; "
                                      "legacy decoding failed: ") +
                          e.what() + ").");
    }
}

} // namespace pkt

// ------------------------------------------------------------- C ABI --------
namespace {
thread_local std::string g_last_error;
}

extern "C" {

pkt_reader_t pkt_reader_load(const char* path, unsigned long long max_bytes) {
    g_last_error.clear();
    if (!path) { g_last_error = "null path"; return nullptr; }
    unsigned long long mb = max_bytes ? max_bytes : PKT_READER_DEFAULT_MAX_BYTES;
    try {
        return new pkt::Document(pkt::load(path, mb));
    } catch (const std::exception& e) {
        g_last_error = e.what();
        return nullptr;
    }
}

int pkt_reader_load_bytes(const unsigned char* data, size_t len, unsigned long long max_bytes,
                          pkt_reader_t* out) {
    g_last_error.clear();
    if (!data || !out) { g_last_error = "null argument"; return -1; }
    unsigned long long mb = max_bytes ? max_bytes : PKT_READER_DEFAULT_MAX_BYTES;
    try {
        std::vector<uint8_t> v(data, data + len);
        *out = new pkt::Document(pkt::decode(v, "", mb));
        return 0;
    } catch (const std::exception& e) {
        g_last_error = e.what();
        return -1;
    }
}

void pkt_reader_free(pkt_reader_t h) {
    if (h)
        delete static_cast<pkt::Document*>(h);
}

const char* pkt_reader_last_error(void) { return g_last_error.c_str(); }

const char* pkt_reader_profile(pkt_reader_t h) {
    return h ? static_cast<pkt::Document*>(h)->profile.c_str() : "";
}
const char* pkt_reader_root_tag(pkt_reader_t h) {
    return h ? static_cast<pkt::Document*>(h)->root_tag.c_str() : "";
}
long pkt_reader_snapshot_count(pkt_reader_t h) {
    return h ? long(static_cast<pkt::Document*>(h)->snapshots.size()) : 0;
}
const char* pkt_reader_input_sha256(pkt_reader_t h) {
    return h ? static_cast<pkt::Document*>(h)->input_sha256.c_str() : "";
}
const char* pkt_reader_envelope_sha256(pkt_reader_t h) {
    return h ? static_cast<pkt::Document*>(h)->envelope_sha256.c_str() : "";
}
const char* pkt_reader_plaintext_sha256(pkt_reader_t h) {
    return h ? static_cast<pkt::Document*>(h)->plaintext_sha256.c_str() : "";
}
const char* pkt_reader_compressed_sha256(pkt_reader_t h) {
    return h ? static_cast<pkt::Document*>(h)->compressed_sha256.c_str() : "";
}
const char* pkt_reader_payload_sha256(pkt_reader_t h) {
    return h ? static_cast<pkt::Document*>(h)->payload_sha256.c_str() : "";
}

static const pkt::Snapshot* snap_at(pkt_reader_t h, long i) {
    if (!h)
        return nullptr;
    auto* d = static_cast<pkt::Document*>(h);
    if (i < 0 || i >= long(d->snapshots.size()))
        return nullptr;
    return &d->snapshots[i];
}

long pkt_reader_device_count(pkt_reader_t h, long s) {
    auto* sn = snap_at(h, s);
    return sn ? long(sn->devices.size()) : 0;
}
long pkt_reader_link_count(pkt_reader_t h, long s) {
    auto* sn = snap_at(h, s);
    return sn ? long(sn->links.size()) : 0;
}
long pkt_reader_resolved_link_count(pkt_reader_t h, long s) {
    auto* sn = snap_at(h, s);
    if (!sn)
        return 0;
    long n = 0;
    for (const auto& l : sn->links)
        if (l.resolved())
            ++n;
    return n;
}
long pkt_reader_port_count(pkt_reader_t h, long s) {
    auto* sn = snap_at(h, s);
    if (!sn)
        return 0;
    long n = 0;
    for (const auto& d : sn->devices)
        n += long(d.ports.size());
    return n;
}
long pkt_reader_running_config_count(pkt_reader_t h, long s) {
    auto* sn = snap_at(h, s);
    if (!sn)
        return 0;
    long n = 0;
    for (const auto& d : sn->devices)
        if (!d.running_config.empty())
            ++n;
    return n;
}

static void append_escaped(std::string& o, const std::string& s) {
    for (char c : s) {
        if (c == '\\')
            o += "\\\\";
        else if (c == '\t')
            o += "\\t";
        else if (c == '\n')
            o += "\\n";
        else if (c == '\r')
            o += "\\r";
        else
            o.push_back(c);
    }
}

char* pkt_reader_dump(pkt_reader_t h, long s) {
    auto* d = h ? static_cast<pkt::Document*>(h) : nullptr;
    if (!d || s < 0 || s >= (long)d->snapshots.size())
        return nullptr;
    const pkt::Snapshot& sn = d->snapshots[s];
    std::string o;
    o += "PROFILE\t" + d->profile + "\n";
    o += "ROOT\t" + d->root_tag + "\n";
    o += "SNAPSHOT\t";
    append_escaped(o, sn.role);
    o += "\t";
    append_escaped(o, sn.version);
    o += "\n";
    for (const auto& dev : sn.devices) {
        o += "DEVICE\t" + std::to_string(dev.index) + "\t";
        append_escaped(o, dev.name); o += "\t";
        append_escaped(o, dev.kind); o += "\t";
        append_escaped(o, dev.model); o += "\t";
        append_escaped(o, dev.ref_id); o += "\t";
        if (dev.position)
            o += std::to_string(dev.position->first) + " " + std::to_string(dev.position->second);
        o += "\tports=" + std::to_string(dev.ports.size()) +
             " rc=" + std::to_string(dev.running_config.size()) +
             " sc=" + std::to_string(dev.startup_config.size()) + "\t";
        append_escaped(o, dev.ssid);
        o += "\n";
    }
    for (const auto& dev : sn.devices)
        for (size_t pi = 0; pi < dev.ports.size(); ++pi) {
            o += "PORT\t" + std::to_string(dev.index) + "\t" + std::to_string(pi) + "\t";
            append_escaped(o, dev.ports[pi].kind); o += "\t";
            append_escaped(o, dev.ports[pi].ip); o += "\n";
        }
    auto record=[&](const std::string& type,const std::vector<std::string>& fields) {
        o+=type;for(const auto& value:fields){o+='\t';append_escaped(o,value);}o+='\n';
    };
    for(const auto& dev:sn.devices) {
        auto id=std::to_string(dev.index);
        record("DEVICECFG",{id,dev.gateway,dev.dns,dev.base_mac});
        for(size_t p=0;p<dev.ports.size();++p) {
            const auto& port=dev.ports[p];
            record("PORTCFG",{id,std::to_string(p),port.subnet,port.gateway,port.dns,port.mac,port.power,port.dhcp_enabled?"1":"0",port.bia,port.description,port.ipv6_link_local});
            record("PORTNAME",{id,std::to_string(p),port.name,port.name_source});
        }
        for(const auto& vlan:dev.vlans)record("VLANCFG",{id,std::to_string(vlan.id),vlan.name,vlan.rspan?"1":"0"});
        for(size_t i=0;i<dev.running_config.size();++i)record("RUNNING",{id,std::to_string(i),dev.running_config[i]});
        for(size_t i=0;i<dev.startup_config.size();++i)record("STARTUP",{id,std::to_string(i),dev.startup_config[i]});
    }
    for (const auto& l : sn.links) {
        o += "LINK\t" + std::to_string(l.index) + "\t" + std::to_string(l.source) + "\t" +
             std::to_string(l.target) + "\t";
        append_escaped(o, l.from_port); o += "\t";
        append_escaped(o, l.to_port); o += "\t";
        append_escaped(o, l.cable_type);
        o += "\t" + std::string(l.recognized ? "1" : "0") + "\t" + std::string(l.resolved() ? "1" : "0") + "\n";
    }
    for (const auto& n : sn.notes) {
        o += "NOTE\t";
        append_escaped(o, n.text);
        o += "\t" + std::to_string(n.position.first) + " " + std::to_string(n.position.second) + "\n";
    }
    for (const auto& n : sn.physical.nodes) {
        o += "PHYS\t" + std::to_string(n.index) + "\t" + std::to_string(n.parent) + "\t";
        append_escaped(o, n.uuid); o += "\t";
        append_escaped(o, n.name); o += "\t";
        append_escaped(o, n.kind); o += "\n";
    }
    for (const auto& p : sn.physical.placements) {
        o += "PLACEMENT\t" + std::to_string(p.device_index) + "\t" + std::to_string(p.node_index) + "\t";
        append_escaped(o, p.reason); o += "\n";
    }
    for (const auto& dg : sn.diagnostics) {
        o += "DIAG\t";
        append_escaped(o, dg); o += "\n";
    }
    for (const auto& dg : sn.physical.diagnostics) {
        o += "PHYS_DIAG\t";
        append_escaped(o, dg); o += "\n";
    }
    char* r = (char*)std::malloc(o.size() + 1);
    if (r)
        std::memcpy(r, o.c_str(), o.size() + 1);
    return r;
}

void pkt_reader_free_string(char* s) { std::free(s); }

} // extern "C"
