# Vendored dependencies

Dear ImGui **1.91.9b** is included as a minimal source subset: core files,
the GLFW/OpenGL3 backends, the OpenGL loader, and the `std::string` adapter.
Keep `imgui/LICENSE.txt` with these sources. Unused upstream examples, other
backends, standalone fonts, documentation and development tooling are excluded
by the root `.gitignore`. If the build starts using another ImGui component,
update that allowlist and vendor its required files together.

`imgui_impl_opengl3_loader.h` and the `imstb_*.h` headers are required source
dependencies. They must be versioned even though some contain generated code;
this project's build does not generate or download them.

The tinyxml2 sources and `stb_image.h` are also required vendored dependencies.
Their licenses are included alongside or within the source files.

The PNG files in `assets/` are runtime artwork. `tools/generate_icons.py` can
regenerate them manually with Pillow, but CMake only copies them into the build.
Keep both the artwork and its generator in version control.

Device packages use these vendored libraries (no downloads occur during builds):

- `lua/`: Lua **5.4.9**, from https://www.lua.org/ftp/lua-5.4.9.tar.gz
  (SHA-256 `2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6`).
  The library sources are included; the standalone interpreter/compiler are
  excluded. `README.html` contains the MIT license. CMake omits the system,
  filesystem, package-loader and debug libraries, and the host exposes only an
  explicit whitelist of pure operations to scripts.
- `json.hpp`: nlohmann/json **3.11.3**, official single header from
  https://github.com/nlohmann/json/tree/v3.11.3/single_include/nlohmann
  (MIT license embedded in the header).
- `nanosvg.h`, `nanosvgrast.h`: NanoSVG commit
  `239e102ec2c691f2902e20ace2ed36ee4a35cfe6`, from
  https://github.com/memononen/nanosvg (zlib license in each header).
  It renders SVG shapes; labels and interactive socket overlays use ImGui.

libwebp is a build dependency for WebP panel textures. Its shared runtime and
license are included by the Windows dependency bundler.
