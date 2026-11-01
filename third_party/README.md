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
