# C++ port (spec_cpp.md)

A C++17 implementation of the Packet Tracer reader and the scaffolding for the
simulator/renderer described in `spec_cpp.md`. Each component is a shared object
(`.so`): `libpkt_reader.so` (done, verified), and planned `libpkt_renderer.so`
and `libpkt_sim.so`.

## Status

| Component | File | State |
| --- | --- | --- |
| Reader (decode + model) | `libpkt_reader.so` | **Done — byte-exact, verified** |
| Inspect harness | `pkt_inspect` | Done |
| Class plan (renderer + sim) | `doc/` | planned |
| Renderer (OpenGL, logical + physical) | `libpkt_renderer.so` | planned |
| Simulator (deterministic, 7-layer) | `libpkt_sim.so` | planned |
| Sim UI (reset / speed / follow-packet, send packet, MAC/NAT/packet inspection) | — | planned |

## Build

Requires g++, CMake, zlib, and **Libgcrypt 1.8+** (runtime `libgcrypt.so.20`;
the reader `dlopen`s it — no dev package needed). GLFW/OpenGL are only needed for
the renderer.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Outputs: `build/lib/libpkt_reader.so` and `build/bin/pkt_inspect`.

## Reader

`libpkt_reader.so` is a faithful port of `pkt_viewer/` (parser, crypto, physical),
built from the behavioral specs in `PTRE/`. It decodes the three profiles
(plain / modern / legacy), applies the documented byte transforms, authenticates
modern files with Twofish-128/EAX (via Libgcrypt), decompresses the zlib payload,
and derives a simulation-oriented model:

- `Document` → `Snapshot[]` → `Device[]` (name/kind/model/ref-id/position/
  ports/running+startup config/SSID), `Link[]` (both ordered cable `PORT`s,
  resolved endpoints), `Note[]`, and the physical `PhysicalWorkspace` (UUID-path
  placement joins).
- The authoritative decompressed payload is retained verbatim (lossless); the
  model is a derived view.
- Stage SHA-256 hashes (input / envelope / plaintext / compressed / payload) are
  computed and exposed for verification.

Two interfaces:
- **C ABI** (`extern "C"`, `pkt_reader_*`) — loadable standalone from C/Python
  (ctypes) or other tools.
- **C++ model** (`pkt::Document` …) — the in-build interface for the renderer
  and simulator shared objects.

## Verify

```sh
python3 tests/cpp_reader_crosscheck.py
./build/bin/pkt_inspect enterprise-network.pkt            # stage hashes + counts
./build/bin/pkt_inspect "4 Campus network design.pkt" --devices
```

`cpp_reader_crosscheck.py` asserts the documented PTRE stage-hash vectors
(`PTRE/file-format.md`) and field-by-field parity between the C++ model and the
Python model on all supplied fixtures. All pass.

## Reader C ABI (summary)

```c
pkt_reader_t pkt_reader_load(const char* path, unsigned long long max_bytes);
void  pkt_reader_free(pkt_reader_t);
const char* pkt_reader_profile(pkt_reader_t);         // "plain"/"modern"/"legacy"
const char* pkt_reader_root_tag(pkt_reader_t);
const char* pkt_reader_<stage>_sha256(pkt_reader_t);  // input/envelope/plaintext/compressed/payload
long  pkt_reader_device_count(pkt_reader_t, long snapshot);
long  pkt_reader_link_count(pkt_reader_t, long snapshot);
long  pkt_reader_resolved_link_count(pkt_reader_t, long snapshot);
long  pkt_reader_port_count(pkt_reader_t, long snapshot);
long  pkt_reader_running_config_count(pkt_reader_t, long snapshot);
char* pkt_reader_dump(pkt_reader_t, long snapshot);   // tab-separated model dump
void  pkt_reader_free_string(char*);
```
