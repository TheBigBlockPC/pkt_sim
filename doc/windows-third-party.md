# Third-party software in the Windows bundle

- Dear ImGui: MIT, https://github.com/ocornut/imgui
- tinyxml2: zlib, https://github.com/leethomason/tinyxml2
- stb_image: MIT or public domain, https://github.com/nothings/stb
- GLFW: zlib, https://www.glfw.org/
- Khronos OpenGL/EGL headers: MIT, https://github.com/KhronosGroup/OpenGL-Registry
- zlib: zlib, https://zlib.net/
- Libgcrypt: LGPL 2.1 or later (library), https://gnupg.org/software/libgcrypt/
- Libgpg-error: LGPL 2.1 or later (library), https://gnupg.org/software/libgpg-error/
- Lua 5.4.9: MIT, https://www.lua.org/ (compiled into the project engine)
- nlohmann/json 3.11.3: MIT, https://github.com/nlohmann/json
- NanoSVG: zlib, https://github.com/memononen/nanosvg
- libwebp: BSD, https://chromium.googlesource.com/webm/libwebp

The DLLs are separate shared libraries and may be replaced with compatible
versions. MSYS2 package recipes and source retrieval instructions are available
at https://github.com/msys2/MINGW-packages (mingw-w64-glfw, mingw-w64-zlib,
mingw-w64-libgcrypt, mingw-w64-libgpg-error). Original license texts are included
in this directory when provided by the dependency installation.

Compiler runtime depends on the toolchain used: MSYS2 GCC uses libstdc++,
libgcc and winpthreads (GCC runtime exception / MinGW-w64 licenses).
LLVM-MinGW uses libc++, libunwind and winpthreads (Apache 2.0 with LLVM
exception / MIT / MinGW-w64 licenses). See the compiler distribution's notices
and https://github.com/mstorsjo/llvm-mingw for source and build instructions.
