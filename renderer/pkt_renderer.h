// pkt_renderer.h — OpenGL (GLFW) renderer + Dear ImGui UI for the simulator.
//
// Spec tasks 3 + 5 + 6: logical/physical scene views (zoom/pan/selection/
// minimap) and the simulator UI (reset / full-speed / follow-packet slow mode
// with packet type + content log, send packet host→host, inspect MAC tables /
// NAT table / ARP cache / packet contents).
//
// Split: raw GL (compatibility profile, immediate mode) draws the scene
// geometry, textured PNGs, labels, minimap and packet animations;
// the panels (sidebar, sim control, packet log, send, inspect) are ordinary
// ImGui windows on top.

#pragma once

#include "pkt_sim.h"
#include "pkt_textures.h"
#include "pkt_editor_state.h"

#include <string>

struct GLFWwindow;

namespace pkt {

struct Snapshot; // from pkt_reader.h

class PktRenderer {
public:
    PktRenderer();
    ~PktRenderer();
    PktRenderer(const PktRenderer&) = delete;
    PktRenderer& operator=(const PktRenderer&) = delete;

    // GLFW window + ImGui context. Returns false on failure.
    bool init(const std::string& title, int width, int height);
    void shutdown();
    bool should_close() const;
    void swap(); // call once per frame after frame()

    // Scene data: sim network (topology) + snapshot (positions, physical).
    // Device i in `net` corresponds to snapshot device i.
    void set_scene(const SimNetwork& net, const Snapshot& snap, const std::string& source = "", bool reload_assets = true);
    void set_project(NetworkProject& project);
    void choose_file(bool save = false);
    void set_place_tool(DeviceTemplate type);
    void set_cable_tool(CableKind type);

    // Simulation pacing (spec task 5).
    enum class Mode { FullSpeed, Follow, Paused };
    void set_mode(Mode m) { mode_ = m; }
    Mode mode() const { return mode_; }

    // One frame: advance the sim per mode, draw scene + UI.
    void frame(Simulator& sim, double elapsed_seconds = -1);

    int selected_device() const { return selected_; } // -1 = none
    void select(int device);
    void center_on(int device);
    void fit_scene();

    // test hooks (used by pkt_app --pick-test / --y-orient-test)
    bool device_screen_pos(int dev, double& x, double& y) const;
    void debug_click(double x, double y);
    void debug_move(double x, double y);
    void debug_drag(double x0, double y0, double x1, double y1);
    // dump the current (unswapped) framebuffer as a 24-bit BMP
    bool grab_frame_bmp(const std::string& path) const;

    // views
    bool physical_view() const { return physical_; }
    void set_physical_view(bool on);
    void enter_location(int node);
    int location() const { return location_; }
    void enter_cluster(int cluster);
    int cluster() const { return cluster_; }
    void set_hop_seconds(float seconds) { hop_seconds_ = seconds < 0.05f ? 0.05f : (seconds > 30 ? 30 : seconds); }
    void step_once() { single_step_ = true; mode_ = Mode::Paused; }
    size_t texture_count() const { return textures_.count(); }
    size_t active_packets() const { return flights_.size(); }
    size_t wire_count() const { return wires_.size(); }
    bool background_loaded() const { return background_.id != 0; }
    bool container_screen_pos(int node, double& x, double& y) const;

private:
    struct DevicePos {
        double x = 0, y = 0;
        bool valid = false;
    };

    NetworkProject* project_=nullptr;
    EditorState editor_;
    void sync_project(Simulator& sim);
    void draw_editor_menu();
    void draw_editor_palette();
    void draw_editor_dialogs();
    void draw_editor_properties();
    void request_editor_action(EditorState::Action action);
    void perform_editor_action();
    void save_editor_project();
    void finish_editor_save(const std::string& path);
    void editor_click(double x,double y);
    void editor_message(const std::string& message,bool error=false);
    const std::vector<ProjectPort>& editor_ports(int device);
    GLFWwindow* win_ = nullptr;
    const SimNetwork* net_ = nullptr;
    const Snapshot* snap_ = nullptr;
    Simulator* display_sim_ = nullptr;
    std::vector<DevicePos> pos_, logical_pos_;
    struct Wire { int a=-1,b=-1,sim_link=-1; std::string type,from_port,to_port; };
    std::vector<Wire> wires_;
    struct Place { int node=-1; DevicePos p; std::string label; };
    std::vector<Place> places_;
    std::vector<int> device_place_;
    int location_ = -1, cluster_ = 0;
    Textures textures_;
    Texture background_;
    double bg_width_=0, bg_height_=0;
    bool bg_tiled_=false;
    std::string asset_dir_, source_dir_;
    std::vector<std::string> asset_diagnostics_;
    Texture scene_texture(const std::string& path);
    void rebuild_view();
    void draw_text_gl(double x, double y, const std::string& text, float r=0.85f, float g=0.9f, float b=1.f);
    void draw_packets_gl();
    void advance(Simulator& sim, double dt);
    struct Flight { int from=-1, to=-1; size_t event=0; double age=0, duration=1; };
    std::vector<Flight> flights_;
    size_t seen_events_=0;
    uint64_t seen_generation_=0;
    double last_frame_=0, step_credit_=0;
    float hop_seconds_=1.2f;
    bool single_step_=false;
    int pick_place(double x, double y) const;

    // camera (world -> screen: (w - offset) * scale + viewport_center)
    double scale_ = 1.0, off_x_ = 0.0, off_y_ = 0.0;
    double fit_min_x_ = 0, fit_min_y_ = 0, fit_max_x_ = 1, fit_max_y_ = 1;

    int selected_ = -1;
    int hover_ = -1;
    bool physical_ = false;

    Mode mode_ = Mode::FullSpeed;

    // mouse state for pan / click-pick
    bool mouse_down_ = false;
    double mouse_x_ = 0, mouse_y_ = 0;
    double last_mouse_x_ = 0, last_mouse_y_ = 0;
    double down_x_ = 0, down_y_ = 0;
    bool moved_ = false;

    // packet log view state
    bool log_follow_ = true;
    int log_sel_ = -1; // index into sim.events() of the selected row

    // scene geometry
    void draw_scene_gl();
    // imgui
    void draw_overlay(Simulator& sim); // navigation controls
    void draw_top_bar(Simulator& sim);
    void draw_sidebar(Simulator& sim);
    void draw_packet_log(Simulator& sim);
    void draw_send_packet(Simulator& sim);
    void draw_inspect(Simulator& sim);
    void draw_physical_view(Simulator& sim);

    // helpers
    void to_screen(double wx, double wy, double& sx, double& sy) const;
    void to_world(double sx, double sy, double& wx, double& wy) const;
    int pick_device(double sx, double sy) const;
    void on_mouse_button(int button, int action);
    void on_mouse_move(double x, double y);
    void on_scroll(double yoff);
    void on_resize(int w, int h);
    void on_key(int key, int scancode, int action);
};

} // namespace pkt
