#include "pkt_gl.h"
#include <GLFW/glfw3.h>
#include <cstdio>

namespace pkt {
#define PKT_GL(type, name) type name = nullptr;
#include "pkt_gl_functions.inc"
#undef PKT_GL

bool load_gl() {
    bool ok = true;
#define PKT_GL(type, name) \
    name = reinterpret_cast<type>(glfwGetProcAddress(#name)); \
    if (!name) { std::fprintf(stderr, "OpenGL 3.3: missing %s\n", #name); ok = false; }
#include "pkt_gl_functions.inc"
#undef PKT_GL
    return ok;
}
}
