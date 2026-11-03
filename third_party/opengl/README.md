# Khronos OpenGL headers

Unmodified Khronos registry headers, vendored so the renderer builds with the
same core API declarations on Linux, Windows and macOS without another loader
dependency. The renderer loads its required entry points through GLFW; it does
not depend on newer functions being exported by the platform OpenGL library.

- `GL/glcorearb.h`: Khronos OpenGL Registry, copyright 2013–2020, MIT.
  https://github.com/KhronosGroup/OpenGL-Registry/blob/main/api/GL/glcorearb.h
- `KHR/khrplatform.h`: Khronos EGL Registry, copyright 2008–2018, MIT-style
  license included in the header.
  https://github.com/KhronosGroup/EGL-Registry/blob/main/api/KHR/khrplatform.h

These copies came from the system development headers. Only OpenGL 3.3 Core
entry points listed in `renderer/pkt_gl_functions.inc` are loaded and used.
