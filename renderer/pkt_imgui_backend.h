// pkt_imgui_backend.h — Dear ImGui renderer backend selection.
//
// The scene renderer is written against the OpenGL fixed-function pipeline.
// macOS has no compatibility profile: a 3.2+ core context silently disables
// glBegin/glMatrixMode/... (GL_INVALID_OPERATION), and a legacy 2.1 context has
// no GLSL 150 for ImGui's OpenGL3 backend. So macOS runs the legacy 2.1
// context plus ImGui's fixed-function OpenGL2 backend; Linux and Windows keep
// the OpenGL3 backend.
#pragma once

#include "imgui.h"

#if defined(__APPLE__)
#include "imgui_impl_opengl2.h"
#else
#include "imgui_impl_opengl3.h"
#endif

namespace pkt {
namespace imgui_gl {

inline void init() {
#if defined(__APPLE__)
    ImGui_ImplOpenGL2_Init();
#else
    ImGui_ImplOpenGL3_Init("#version 150");
#endif
}

inline void create_fonts_texture() {
#if defined(__APPLE__)
    ImGui_ImplOpenGL2_CreateFontsTexture();
#else
    ImGui_ImplOpenGL3_CreateFontsTexture();
#endif
}

inline void shutdown() {
#if defined(__APPLE__)
    ImGui_ImplOpenGL2_Shutdown();
#else
    ImGui_ImplOpenGL3_Shutdown();
#endif
}

inline void new_frame() {
#if defined(__APPLE__)
    ImGui_ImplOpenGL2_NewFrame();
#else
    ImGui_ImplOpenGL3_NewFrame();
#endif
}

inline void render_draw_data(ImDrawData* data) {
#if defined(__APPLE__)
    ImGui_ImplOpenGL2_RenderDrawData(data);
#else
    ImGui_ImplOpenGL3_RenderDrawData(data);
#endif
}

} // namespace imgui_gl
} // namespace pkt
