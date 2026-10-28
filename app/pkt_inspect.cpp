// pkt_inspect — CLI verification/inspection harness for libpkt_reader.so.
//
// Exercises the reader through the C ABI (proving the shared object works
// standalone) and, with --devices, walks the pkt:: C++ model for a listing.
// The stage SHA-256 hashes let the port be checked against the documented
// PTRE vectors (see PTRE/file-format.md).

#include "pkt_reader.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static void print_verify(const char* path, pkt_reader_t h, long snapshot) {
    printf("file        : %s\n", path);
    printf("profile     : %s\n", pkt_reader_profile(h));
    printf("root        : %s\n", pkt_reader_root_tag(h));
    printf("snapshots   : %ld\n", pkt_reader_snapshot_count(h));
    printf("input  sha  : %s\n", pkt_reader_input_sha256(h));
    printf("envlp  sha  : %s\n", pkt_reader_envelope_sha256(h));
    printf("plain  sha  : %s\n", pkt_reader_plaintext_sha256(h));
    printf("comp   sha  : %s\n", pkt_reader_compressed_sha256(h));
    printf("payload sha : %s\n", pkt_reader_payload_sha256(h));
    printf("[snapshot %ld] devices=%ld links=%ld resolved=%ld ports=%ld running_config=%ld\n",
           snapshot, pkt_reader_device_count(h, snapshot), pkt_reader_link_count(h, snapshot),
           pkt_reader_resolved_link_count(h, snapshot), pkt_reader_port_count(h, snapshot),
           pkt_reader_running_config_count(h, snapshot));
}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: pkt_inspect <file.pkt|file.pka> [--snapshot N] [--devices]\n");
        return 2;
    }
    std::string path = argv[1];
    long snapshot = 0;
    bool show_devices = false;
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--snapshot") && i + 1 < argc)
            snapshot = atol(argv[++i]);
        else if (!strcmp(argv[i], "--devices"))
            show_devices = true;
    }

    pkt_reader_t h = pkt_reader_load(path.c_str(), 0);
    if (!h) {
        fprintf(stderr, "error: %s\n", pkt_reader_last_error());
        return 1;
    }
    print_verify(path.c_str(), h, snapshot);

    if (show_devices) {
        auto* doc = static_cast<pkt::Document*>(h);
        if (snapshot < 0 || snapshot >= (long)doc->snapshots.size()) {
            fprintf(stderr, "no such snapshot %ld\n", snapshot);
            pkt_reader_free(h);
            return 1;
        }
        const pkt::Snapshot& sn = doc->snapshots[snapshot];
        printf("\ndevices:\n");
        for (const auto& d : sn.devices) {
            printf("  [%2d] %-26s %-18s model=%-16s ports=%-3zu", d.index, d.name.c_str(),
                   d.kind.c_str(), d.model.c_str(), d.ports.size());
            if (d.position)
                printf("  pos=(%.1f, %.1f)", d.position->first, d.position->second);
            printf("\n");
        }
        printf("\nlinks:\n");
        for (const auto& l : sn.links) {
            const char* src = l.source >= 0 ? sn.devices[l.source].name.c_str() : "?";
            const char* dst = l.target >= 0 ? sn.devices[l.target].name.c_str() : "?";
            printf("  link[%2d] %-18s -> %-18s  %s/%s  %s\n", l.index, src, dst,
                   l.from_port.c_str(), l.to_port.c_str(),
                   l.resolved() ? "ok" : "UNRESOLVED");
        }
    }
    pkt_reader_free(h);
    return 0;
}
