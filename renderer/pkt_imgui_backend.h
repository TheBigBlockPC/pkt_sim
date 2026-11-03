// Dear ImGui uses OpenGL 3.3 Core / GLSL 330 on every platform.
#pragma once
#include "imgui.h"
#include "imgui_impl_opengl3.h"

namespace pkt {
namespace imgui_gl {
inline bool init() { return ImGui_ImplOpenGL3_Init("#version 330 core"); }
inline bool create_fonts_texture() { return ImGui_ImplOpenGL3_CreateFontsTexture(); }
inline void shutdown() { ImGui_ImplOpenGL3_Shutdown(); }
inline void new_frame() { ImGui_ImplOpenGL3_NewFrame(); }
inline void render_draw_data(ImDrawData* data) { ImGui_ImplOpenGL3_RenderDrawData(data); }
} // namespace imgui_gl
} // namespace pkt
