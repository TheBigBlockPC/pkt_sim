// Core-only Khronos declarations. GLFW must not include legacy GL headers.
#pragma once
#include <GL/glcorearb.h>

namespace pkt {
#if defined(_WIN32)
#if defined(PKT_RENDERER_BUILD)
#define PKT_GL_API __declspec(dllexport)
#else
#define PKT_GL_API __declspec(dllimport)
#endif
#else
#define PKT_GL_API
#endif
// Windows exports only old GL from opengl32.dll; load all driver entry points.
#define PKT_GL(type, name) extern PKT_GL_API type name;
#include "pkt_gl_functions.inc"
#undef PKT_GL
bool load_gl();
#undef PKT_GL_API
}
