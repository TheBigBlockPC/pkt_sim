// pkt_renderer.h — OpenGL (GLFW) renderer + Dear ImGui UI for the simulator.
//
// Spec tasks 3 + 5 + 6: logical/physical scene views (zoom/pan/selection/
// minimap) and the simulator UI (reset / full-speed / follow-packet slow mode
// with packet type + content log, send packet host→host, inspect MAC tables /
// NAT table / ARP cache / packet contents).
//
// Split: OpenGL 3.3 Core meshes and GLSL shaders draw the scene
// geometry, textured PNGs, labels, minimap and packet animations;
// the panels (sidebar, sim control, packet log, send, inspect) are ordinary
// ImGui windows on top.

#pragma once

#include "pkt_sim.h"
#include "pkt_textures.h"
#include "pkt_editor_state.h"
#include "pkt_3d_math.h"
#include "pkt_scene_draw.h"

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
    void choose_example();
    void set_place_tool(DeviceTemplate type);
    void set_place_device(const std::string& descriptor_id);
    const DeviceCatalog& device_catalog() const { return device_catalog_; }
    bool debug_descriptor_control(const std::string& id,double& x,double& y) const;
    std::string debug_descriptor_output(const std::string& id) const;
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
    void debug_mouse_button(int button, bool pressed);
    void debug_key(int key);
    void debug_move(double x, double y);
    void debug_drag(double x0, double y0, double x1, double y1, int button = 0);
    // dump the current (unswapped) framebuffer as a 24-bit BMP
    bool grab_frame_bmp(const std::string& path) const;

    // views
    bool physical_view() const { return physical_; }
    bool view_3d() const { return physical_ && view3d_; }
    void set_3d_view(bool on);
    bool cube_screen_pos(const std::string& id, double& x, double& y) const;
    const std::string& selected_cube() const { return cube_selection_; }
    enum class GizmoMode { Move, Rotate, Scale };
    void set_gizmo_mode(GizmoMode mode);
    bool gizmo_handle_screen_pos(int handle, double& x, double& y) const;
    std::vector<Vec3> debug_wire_path3d(int from, int to, const std::string& from_port = {}) const;
    bool debug_device_transform3d(int device, Transform3D& transform) const;
    bool debug_world_screen3d(Vec3 point,double& x,double& y) const { return view_3d() && screen3d(point,x,y); }
    bool debug_port_anchor3d(int device,const std::string& port,Vec3& anchor) const;
    size_t wireless_association_count3d() const;
    void debug_camera3d(const Camera3D& camera) { camera3d_=camera; }
    bool debug_culling3d() const { return culled_world3d_; }
    Texture debug_floor_texture3d() const { return floor_texture3d_; }
    std::array<double,4> floor_bounds3d() const;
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
    DeviceCatalog device_catalog_;
    std::map<std::string,std::array<double,4>> descriptor_control_rects_;
    void draw_descriptor_ui(const Device& device);
    Texture descriptor_texture(const DeviceDescriptor& descriptor,const std::string& path);
    void sync_project(Simulator& sim);
    void draw_editor_menu();
    void draw_editor_palette();
    void draw_editor_dialogs();
    void choose_png(EditorState::FilePurpose purpose,const std::string& target);
    void draw_background_selector();
    void draw_editor_properties();
    void request_editor_action(EditorState::Action action);
    void perform_editor_action();
    void save_editor_project();
    void finish_editor_save(const std::string& path);
    void editor_click(double x,double y);
    void editor_message(const std::string& message,bool error=false);
    const std::vector<ProjectPort>& editor_ports(int device);
    GLFWwindow* win_ = nullptr;
    SceneDraw scene_draw_;
    const SimNetwork* net_ = nullptr;
    const Snapshot* snap_ = nullptr;
    Simulator* display_sim_ = nullptr;
    std::vector<DevicePos> pos_, logical_pos_;
    struct Wire { int a=-1,b=-1,sim_link=-1; std::string type,from_port,to_port; };
    std::vector<Wire> wires_;
    struct Place { int node=-1; DevicePos p; std::string label; bool portal=false; };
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
    void add_physical_portals();
    int physical_container(int device) const;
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
    bool view3d_=false, camera_look_=false, camera_pan_=false, camera_orbit_=false;
    Camera3D camera3d_;
    std::string cube_selection_;
    struct Item3D { int device=-1,place=-1; std::string cube; Transform3D transform; Vec3 size; bool portal=false; };
    std::vector<Item3D> scene_items3d() const;
    Transform3D device_transform3d(int device, Vec3 size) const;
    Vec3 rack_origin3d(int device) const;
    void store_device_transform3d(int device, Transform3D transform);
    Transform3D constrain_item_transform3d(const Item3D& item,Transform3D transform) const;
    Vec3 device_size3d(int device) const;
    std::string scene_location_key() const;
    void draw_scene3d();
    void draw_scene3d_tools();
    void draw_floor_selector3d();
    void draw_model3d(std::shared_ptr<const Model3D> model,const ModelBinding& binding,Vec3 size);
    struct ModelPartGPU {SceneDraw::MeshHandle mesh=0;Texture texture;bool texture_ready=false;};
    struct ModelGPU {std::weak_ptr<const Model3D> owner;std::vector<ModelPartGPU> parts;};
    std::map<const Model3D*,ModelGPU> model_gpu_;
    void clear_model_gpu();
    void prune_model_gpu();
    void invalidate_model_textures();
    std::map<std::string,Texture> material_gpu_;
    uint64_t material_revision_=~uint64_t(0);
    Texture material_texture3d(const std::string& name);
    void draw_floor3d(double extent);
    Texture floor_texture3d_;
    bool culled_world3d_=false;
    void fit_scene3d();
    void move_camera3d(double dt);
    bool mouse_button3d(int button,int action,double x,double y);
    void mouse_move3d(double x,double y);
    bool screen3d(Vec3 point,double& x,double& y) const;
    Vec3 ray3d(double x,double y) const;
    int pick3d(double x,double y) const;
    bool ground3d(double x,double y,double z,Vec3& hit) const;
    bool drag3d_=false;
    Item3D drag_item3d_;
    Vec3 drag_start3d_;
    bool rack_body_drag_=false;
    double rack_drag_parameter_=0;
    Transform3D rack_drag_original_;
    Transform3D transform_draft3d_;
    std::string draft_key3d_, cube_name_draft3d_;
    uint64_t draft_revision3d_=~uint64_t(0);
    int rack_slot_draft_=1;
    struct PortVisual3D { Vec3 center; double width=0,height=0; bool radio=false; Vec3 outward{0,-1,0}; };
    std::vector<PortVisual3D> port_layout3d(int device,Vec3 size) const;
    bool wireless_wire3d(const Wire& wire) const;
    bool radio_endpoint3d(const std::vector<Item3D>& items,int device,Vec3& point) const;
    struct CablePath3D { int wire=-1; std::vector<Vec3> points; };
    mutable bool cable_cache_valid3d_=false;
    mutable std::vector<Item3D> cable_items3d_;
    mutable std::vector<CablePath3D> cable_cache3d_;
    const std::vector<CablePath3D>& cable_paths3d(const std::vector<Item3D>& items) const;
    bool cable_endpoint3d(const std::vector<Item3D>& items,int device,const std::string& port,Vec3& anchor,Vec3& outward) const;
    GizmoMode gizmo_mode_=GizmoMode::Move;
    bool gizmo_drag_=false,gizmo_snap_=false;
    int gizmo_axis_=-1;
    Transform3D gizmo_original_;
    Vec3 gizmo_pivot_,gizmo_direction_,gizmo_start_hit_;
    double gizmo_length_=1,gizmo_start_parameter_=0,gizmo_last_angle_=0,gizmo_angle_=0;
    bool selected_item3d(Item3D& item) const;
    double gizmo_size3d(Vec3 pivot) const;
    Vec3 gizmo_direction3d(const Item3D& item,int axis) const;
    std::vector<Vec3> gizmo_path3d(const Item3D& item,int handle) const;
    int pick_gizmo3d(double x,double y) const;
    bool begin_gizmo3d(int handle,double x,double y);
    void drag_gizmo3d(double x,double y);
    void draw_gizmo3d();
    void draw_gizmo_toolbar3d();

    Mode mode_ = Mode::FullSpeed;

    // mouse state for pan / click-pick
    bool mouse_down_ = false;
    double mouse_x_ = 0, mouse_y_ = 0;
    double last_mouse_x_ = 0, last_mouse_y_ = 0;
    double down_x_ = 0, down_y_ = 0;
    bool moved_ = false;

    // Synthetic cursor for the debug hooks: macOS refuses to warp the cursor
    // unless the window is key, so glfwGetCursorPos would report the real
    // pointer instead of the requested position.
    bool debug_cursor_ = false;
    double debug_cursor_x_ = 0, debug_cursor_y_ = 0;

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
