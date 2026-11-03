# Third-party software in the Windows bundle

- Dear ImGui: MIT, https://github.com/ocornut/imgui
- tinyxml2: zlib, https://github.com/leethomason/tinyxml2
- stb_image: MIT or public domain, https://github.com/nothings/stb
- GLFW: zlib, https://www.glfw.org/
- Khronos OpenGL/EGL headers: MIT, https://github.com/KhronosGroup/OpenGL-Registry
- zlib: zlib, https://zlib.net/
- Crypto++: Boost Software License 1.0, https://www.cryptopp.com/ (statically linked)
- Lua 5.4.9: MIT, https://www.lua.org/ (compiled into the project engine)
- nlohmann/json 3.11.3: MIT, https://github.com/nlohmann/json
- NanoSVG: zlib, https://github.com/memononen/nanosvg
- libwebp: BSD, https://chromium.googlesource.com/webm/libwebp

The native Windows build uses MSVC and vcpkg's x64-windows libraries. Dependency
recipes and source download URLs are recorded in the pinned vcpkg registry:
https://github.com/microsoft/vcpkg/tree/ef7dbf94b9198bc58f45951adcf1f041fcbc5ea0/ports
Original dependency copyright/license texts are included in this directory.
The Microsoft Visual C++ redistributable DLLs are included app-locally under
the Visual Studio license: https://visualstudio.microsoft.com/license-terms/

Alternative MinGW cross-builds use that compiler distribution's runtime and
licenses. Builds explicitly selecting PKT_USE_CRYPTOPP=OFF instead use Libgcrypt
(LGPL 2.1 or later) and Libgpg-error (LGPL 2.1 or later), with notices from
their dependency prefix: https://gnupg.org/software/libgcrypt/ and
https://gnupg.org/software/libgpg-error/.
