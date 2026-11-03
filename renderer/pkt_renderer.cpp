// pkt_renderer.cpp — see pkt_renderer.h.
#include "pkt_renderer.h"

#include "pkt_reader.h"
#include "pkt_palette.h"

#include <GLFW/glfw3.h>
#include "pkt_gl.h"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include "pkt_imgui_backend.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <filesystem>
#include <cstdlib>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace pkt {

namespace {

struct RoleColor {
    float r, g, b;
};
RoleColor role_color(Role role) {
    switch (role) {
        case Role::Host: return {0.30f, 0.75f, 0.35f};
        case Role::Switch: return {0.25f, 0.55f, 0.95f};
        case Role::Router: return {0.95f, 0.60f, 0.20f};
        case Role::AccessPoint: return {0.70f, 0.45f, 0.90f};
        default: return {0.55f, 0.55f, 0.55f};
    }
}
const char* role_name(Role role) {
    switch (role) {
        case Role::Host: return "host";
        case Role::Switch: return "switch";
        case Role::Router: return "router";
        case Role::AccessPoint: return "AP";
        default: return "other";
    }
}

std::string abbrev(const std::string& s, size_t n) {
    return s.size() <= n ? s : s.substr(0, n - 1) + "…";
}

} // namespace

PktRenderer::PktRenderer() = default;

PktRenderer::~PktRenderer() { shutdown(); }

bool PktRenderer::init(const std::string& title, int width, int height) {
    glfwSetErrorCallback([](int code,const char* message) {
        std::fprintf(stderr,"GLFW error %d: %s\n",code,message);
    });
    if (!glfwInit()) return false;
    glfwDefaultWindowHints();
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);
    glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT,GLFW_TRUE);
    glfwWindowHint(GLFW_SAMPLES,4);
    glfwWindowHint(GLFW_DEPTH_BITS,24);
    win_ = glfwCreateWindow(width, height, title.c_str(), nullptr, nullptr);
    if (!win_) { glfwTerminate(); return false; }
    glfwMakeContextCurrent(win_);
    auto close_window=[&] { glfwDestroyWindow(win_);win_=nullptr;glfwTerminate(); };
    if(!load_gl()){close_window();return false;}
    GLint major=0,minor=0,profile=0;
    glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);
    glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
    if(major<3 || (major==3 && minor<3) || !(profile&GL_CONTEXT_CORE_PROFILE_BIT)) {
        std::fprintf(stderr,"OpenGL 3.3 Core is required (received %s).\n",glGetString(GL_VERSION));
        close_window();return false;
    }
    if(!scene_draw_.init()){close_window();return false;}
    glfwSetWindowSizeLimits(win_,1280,720,GLFW_DONT_CARE,GLFW_DONT_CARE);
    glfwSwapInterval(1); // vsync

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    if(!ImGui_ImplGlfw_InitForOpenGL(win_, true)) {
        ImGui::DestroyContext();scene_draw_.shutdown();close_window();return false;
    }
    if(!imgui_gl::init()) {
        ImGui_ImplGlfw_Shutdown();ImGui::DestroyContext();scene_draw_.shutdown();close_window();return false;
    }
    if(!imgui_gl::create_fonts_texture()) { shutdown();return false; }
    io.IniFilename = nullptr;
    ImGui::GetStyle().WindowRounding = 5;
    if(const char* path=std::getenv("PKT_ASSET_DIR"))asset_dir_=path;
    else {
        std::filesystem::path exe;
#ifdef _WIN32
        std::vector<wchar_t> name(512);
        for(;;) {
            DWORD length=GetModuleFileNameW(nullptr,name.data(),DWORD(name.size()));
            if(!length)break;
            if(length<name.size()){exe=std::wstring(name.data(),length);break;}
            name.resize(name.size()*2);
        }
#else
        std::error_code ec;
#if defined(__APPLE__)
        // macOS has no /proc; ask the dynamic loader for the executable path.
        uint32_t length=0;
        _NSGetExecutablePath(nullptr,&length);
        std::vector<char> buffer(length);
        if(_NSGetExecutablePath(buffer.data(),&length)==0)exe=std::filesystem::path(buffer.data());
#else
        exe=std::filesystem::read_symlink("/proc/self/exe",ec);
#endif
#endif
        auto adjacent=exe.parent_path()/"assets";
        asset_dir_=std::filesystem::exists(adjacent)?adjacent.string():PKT_ASSET_DIR;
    }
    device_catalog_.load((std::filesystem::path(asset_dir_)/"devices").string());
    for(const char* icon:{"host","switch","router","ap","other","cloud","power","city","building","room","rack"})
        textures_.file(asset_dir_+"/icons/"+icon+".png");

    glfwSetWindowUserPointer(win_, this);
    glfwSetMouseButtonCallback(win_, [](GLFWwindow* w, int b, int a, int) {
        auto* r = static_cast<PktRenderer*>(glfwGetWindowUserPointer(w));
        r->debug_cursor_ = false; // a real press uses the real cursor
        r->on_mouse_button(b, a);
    });
    glfwSetCursorPosCallback(win_, [](GLFWwindow* w, double x, double y) {
        auto* r = static_cast<PktRenderer*>(glfwGetWindowUserPointer(w));
        r->debug_cursor_ = false;
        r->on_mouse_move(x, y);
    });
    glfwSetScrollCallback(win_, [](GLFWwindow* w, double, double yo) {
        static_cast<PktRenderer*>(glfwGetWindowUserPointer(w))->on_scroll(yo);
    });
    glfwSetFramebufferSizeCallback(win_, [](GLFWwindow* w, int pw, int ph) {
        static_cast<PktRenderer*>(glfwGetWindowUserPointer(w))->on_resize(pw, ph);
    });
    glfwSetWindowCloseCallback(win_,[](GLFWwindow* w){
        auto* r=static_cast<PktRenderer*>(glfwGetWindowUserPointer(w));
        if(r->project_ && r->project_->dirty()){glfwSetWindowShouldClose(w,false);r->request_editor_action(EditorState::Quit);}
    });
    glfwSetKeyCallback(win_, [](GLFWwindow* w, int key, int sc, int action, int) {
        static_cast<PktRenderer*>(glfwGetWindowUserPointer(w))->on_key(key, sc, action);
    });
    return true;
}

void PktRenderer::shutdown() {
    if (!win_) return;
    glfwMakeContextCurrent(win_);
    clear_model_gpu();textures_.clear();
    scene_draw_.shutdown();
    imgui_gl::shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(win_);
    win_ = nullptr;
    glfwTerminate();
}

bool PktRenderer::should_close() const { return win_ && glfwWindowShouldClose(win_); }
void PktRenderer::swap() {
    if (win_) glfwSwapBuffers(win_);
}

void PktRenderer::set_scene(const SimNetwork& net, const Snapshot& snap, const std::string& source,bool reload_assets) {
    cluster_=0;selected_=hover_=-1;log_sel_=-1;
    if(reload_assets){
    invalidate_model_textures();textures_.clear();asset_diagnostics_.clear();
    for(const char* icon:{"host","switch","router","ap","other","cloud","power","city","building","room","rack"})
        textures_.file(asset_dir_+"/icons/"+icon+".png");
    }
    source_dir_=source.empty()?".":std::filesystem::absolute(source).parent_path().string();
    net_ = &net;
    snap_ = &snap;
    pos_.resize(net.devices.size());
    for (size_t i = 0; i < net.devices.size(); ++i) {
        DevicePos p;
        if (i < snap.devices.size() && snap.devices[i].position) {
            p.x = snap.devices[i].position->first;
            p.y = snap.devices[i].position->second;
            p.valid = true;
        } else {
            p.x = (i % 8) * 130.0;
            p.y = (i / 8) * 95.0;
            p.valid = true;
        }
        pos_[i] = p;
    }
    wires_.clear();
    for(const auto& link:snap.links)if(link.resolved())
        wires_.push_back({link.source,link.target,-1,link.kind+" "+link.cable_type,link.from_port,link.to_port});
    for(size_t i=0;i<net.links.size();++i) {
        const auto& link=net.links[i];int a=link.a/1000,b=link.b/1000;
        const auto& ap=net.devices[a].ifaces[link.a%1000].name;
        const auto& bp=net.devices[b].ifaces[link.b%1000].name;
        auto w=std::find_if(wires_.begin(),wires_.end(),[&](const Wire& w){
            return (w.a==a && w.b==b && w.from_port==ap && w.to_port==bp) ||
                   (w.a==b && w.b==a && w.from_port==bp && w.to_port==ap);
        });
        if(w!=wires_.end())w->sim_link=int(i);
        else wires_.push_back({a,b,int(i),link.type,ap,bp});
    }
    logical_pos_=pos_;
    if(reload_assets){
    for(size_t i=0;i<snap.images.size();++i) {
        auto t=textures_.load("embedded:"+std::to_string(i),snap.images[i].bytes);
        if(!t.id)asset_diagnostics_.push_back("Cannot decode embedded image: "+snap.images[i].path);
    }
    if(!snap.logical_background_bytes.empty())textures_.load("logical-background",snap.logical_background_bytes);
    for(size_t i=0;i<snap.clusters.size();++i)if(!snap.clusters[i].background_bytes.empty())textures_.load("cluster:"+std::to_string(i),snap.clusters[i].background_bytes);
    }
    location_=snap.physical.roots.empty()?-2:snap.physical.roots[0];
    seen_events_=0;seen_generation_=0;flights_.clear();last_frame_=glfwGetTime();
    rebuild_view();
}

void PktRenderer::fit_scene() {
    double mnx = 1e18, mny = 1e18, mxx = -1e18, mxy = -1e18;
    auto bounds = [&](double x,double y){mnx=std::min(mnx,x);mny=std::min(mny,y);mxx=std::max(mxx,x);mxy=std::max(mxy,y);};
    for(auto& p:pos_)if(p.valid)bounds(p.x,p.y);
    for(auto& p:places_)bounds(p.p.x,p.p.y);
    if(background_.id && !bg_tiled_){bounds(0,0);bounds(bg_width_,bg_height_);}
    if(mnx>mxx){mnx=mny=0;mxx=800;mxy=500;}
    if(mxx-mnx<100){mnx-=60;mxx+=60;}if(mxy-mny<100){mny-=60;mxy+=60;}
    fit_min_x_=mnx;fit_min_y_=mny;fit_max_x_=mxx;fit_max_y_=mxy;
    int vw=1600,vh=950;if(win_)glfwGetWindowSize(win_,&vw,&vh);
    scale_=std::clamp(std::min(std::max(100,vw-775)/(mxx-mnx),std::max(100,vh-430)/(mxy-mny)),0.005,4.0);
    off_x_=(mnx+mxx)/2;off_y_=(mny+mxy)/2;
    if(view_3d())fit_scene3d();
}

void PktRenderer::select(int device) {
    cube_selection_.clear();
    if(snap_ && device>=0 && device<int(snap_->devices.size()) && rack_container(*snap_,device)>=0)gizmo_mode_=GizmoMode::Move;
    selected_ = device >= 0 && net_ && device < (int)net_->devices.size() ? device : -1;
}

void PktRenderer::center_on(int device) {
    if (device < 0 || device >= (int)pos_.size()) return;
    if(!physical_ && snap_ && (!pos_[device].valid || device_place_[device]>=0))
        for(size_t i=0;i<snap_->clusters.size();++i)if(snap_->clusters[i].id==snap_->devices[device].cluster){enter_cluster(int(i));break;}
    if(physical_ && (!pos_[device].valid || device_place_[device]>=0) && snap_) {
        int n=snap_->physical.placements[device].node_index;
        if(n<0)enter_location(-2);
        else enter_location(snap_->physical.nodes[n].device_indices.empty()?n:snap_->physical.nodes[n].parent);
    }
    off_x_ = pos_[device].x;
    off_y_ = pos_[device].y;
    if(view_3d()) {auto t=device_transform3d(device,device_size3d(device));camera3d_.eye=vec(t.position)-camera3d_.forward()*3;}
}

bool PktRenderer::device_screen_pos(int dev, double& x, double& y) const {
    if (!net_ || dev < 0 || dev >= (int)pos_.size() || !pos_[dev].valid) return false;
    if(view_3d())return screen3d(vec(device_transform3d(dev,device_size3d(dev)).position),x,y);
    to_screen(pos_[dev].x, pos_[dev].y, x, y);
    return true;
}

void PktRenderer::debug_move(double x,double y) {
    if(!win_)return;
    debug_cursor_=true;debug_cursor_x_=x;debug_cursor_y_=y;
    glfwSetCursorPos(win_,x,y);glfwPollEvents();on_mouse_move(x,y);
}
void PktRenderer::debug_drag(double x0,double y0,double x1,double y1,int button) {
    debug_move(x0,y0);on_mouse_button(button,GLFW_PRESS);
    debug_move(x1,y1);on_mouse_button(button,GLFW_RELEASE);
}
void PktRenderer::debug_mouse_button(int button,bool pressed){on_mouse_button(button,pressed?GLFW_PRESS:GLFW_RELEASE);}
void PktRenderer::debug_key(int key){on_key(key,0,GLFW_PRESS);on_key(key,0,GLFW_RELEASE);}
void PktRenderer::debug_click(double x, double y) {
    if (!win_) return;
    debug_cursor_=true;debug_cursor_x_=x;debug_cursor_y_=y;
    glfwSetCursorPos(win_, x, y);
    // Wait until the X server acknowledges the warp (headless Xvfb can lag),
    // so on_mouse_button's glfwGetCursorPos reads the requested position.
    for (int i = 0; i < 200; ++i) {
        glfwPollEvents();
        double cx = 0, cy = 0;
        glfwGetCursorPos(win_, &cx, &cy);
        if (std::fabs(cx - x) < 0.5 && std::fabs(cy - y) < 0.5) break;
    }
    on_mouse_move(x, y);
    on_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS);
    on_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE);
}

bool PktRenderer::grab_frame_bmp(const std::string& path) const {
    if (!win_) return false;
    int vw = 0, vh = 0;
    glfwGetFramebufferSize(win_, &vw, &vh);
    if (vw <= 0 || vh <= 0) return false;
    std::vector<unsigned char> px((size_t)vw * vh * 3);
    glPixelStorei(GL_PACK_ALIGNMENT,1);
    glReadPixels(0, 0, vw, vh, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    // BMP stores BGR, OpenGL readback is RGB.
    for(size_t i=0;i<px.size();i+=3)std::swap(px[i],px[i+2]);
    // 24-bit BMP, rows bottom-up, padded to 4 bytes
    const int row = (vw * 3 + 3) & ~3;
    std::vector<unsigned char> hdr(54, 0);
    hdr[0] = 'B'; hdr[1] = 'M';
    auto w32 = [&](int off, unsigned v) {
        for (int i = 0; i < 4; ++i) hdr[off + i] = (unsigned char)(v >> (8 * i));
    };
    auto w16 = [&](int off, unsigned v) {
        for (int i = 0; i < 2; ++i) hdr[off + i] = (unsigned char)(v >> (8 * i));
    };
    w32(2, 54 + row * vh);
    w32(10, 54);
    w32(14, 40);
    w32(18, (unsigned)vw);
    w32(22, (unsigned)vh);
    w16(26, 1);
    w16(28, 24);
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write((const char*)hdr.data(), hdr.size());
    std::string pad(row - vw * 3, '\0');
    // BMP rows are bottom-up; GL row 0 is the bottom of the screen
    for (int y = 0; y < vh; ++y) {
        f.write((const char*)px.data() + (size_t)y * vw * 3, vw * 3);
        if (!pad.empty()) f.write(pad.data(), pad.size());
    }
    return (bool)f;
}

void PktRenderer::to_screen(double wx, double wy, double& sx, double& sy) const {
    int vw = 1200, vh = 800;
    if (win_) glfwGetWindowSize(win_, &vw, &vh);
    sx = (wx - off_x_) * scale_ + (225 + vw - 430) / 2.0;
    sy = (wy - off_y_) * scale_ + (78 + vh - 190) / 2.0; // .pkt world coords are Y-down
}

void PktRenderer::to_world(double sx, double sy, double& wx, double& wy) const {
    if(view_3d()){Vec3 p;if(ground3d(sx,sy,0,p)){wx=p.x*100;wy=-p.y*100;}else {wx=camera3d_.eye.x*100;wy=-camera3d_.eye.y*100;}return;}
    int vw = 1200, vh = 800;
    if (win_) glfwGetWindowSize(win_, &vw, &vh);
    wx = (sx - (225 + vw - 430) / 2.0) / scale_ + off_x_;
    wy = (sy - (78 + vh - 190) / 2.0) / scale_ + off_y_;
}

int PktRenderer::pick_device(double sx, double sy) const {
    if (!net_ || pos_.empty()) return -1;
    if(view_3d()){auto items=scene_items3d();int picked=pick3d(sx,sy);return picked<0?-1:items[picked].device;}
    int best = -1;
    double best_d = 20.0; // px radius
    for (int i = 0; i < (int)pos_.size(); ++i) {
        if(!pos_[i].valid || device_place_[i]>=0)continue;
        double px, py;
        to_screen(pos_[i].x, pos_[i].y, px, py);
        double d = std::sqrt((px - sx) * (px - sx) + (py - sy) * (py - sy));
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

// Note: these callbacks replaced the ImGui backend's own (GLFW allows one per
// event), so every one of them chains to the backend's public callback first —
// otherwise no widget ever receives mouse/keyboard input.
void PktRenderer::on_mouse_button(int button, int action) {
    if (!win_) return;
    ImGui_ImplGlfw_MouseButtonCallback(win_, button, action, 0);
    double x = 0, y = 0;
    if (debug_cursor_) { x = debug_cursor_x_; y = debug_cursor_y_; }
    else glfwGetCursorPos(win_, &x, &y);
    if(view_3d()){mouse_button3d(button,action,x,y);return;}
    if (button != GLFW_MOUSE_BUTTON_LEFT && button != GLFW_MOUSE_BUTTON_MIDDLE) return;
    if (action == GLFW_PRESS) {
        editor_.drag_device=project_ && editor_.tool==EditorState::Select && !ImGui::GetIO().WantCaptureMouse?pick_device(x,y):-1;
        if(editor_.drag_device>=0)select(editor_.drag_device);
        // start panning only for presses that didn't land on an ImGui panel
        int width,height;glfwGetWindowSize(win_,&width,&height);
        mouse_down_ = (button == GLFW_MOUSE_BUTTON_LEFT) && x>=225 && x<width-430 && y>=78 && y<height-190 &&
                      !ImGui::GetIO().WantCaptureMouse;
        last_mouse_x_ = down_x_ = x;
        last_mouse_y_ = down_y_ = y;
        moved_ = false;
    } else if (action == GLFW_RELEASE && button == GLFW_MOUSE_BUTTON_LEFT) {
        bool scene_press=mouse_down_;
        mouse_down_ = false;
        if(scene_press && moved_ && editor_.drag_device>=0 && project_) {
            int dev=editor_.drag_device;
            try{project_->move_device(dev,pos_[dev].x,pos_[dev].y,physical_);}catch(const std::exception& e){editor_message(e.what(),true);}
        }
        editor_.drag_device=-1;
        if (scene_press && !moved_ && !ImGui::GetIO().WantCaptureMouse) {
            if(project_ && editor_.tool!=EditorState::Select){editor_click(x,y);return;}
            int node=pick_place(x,y);
            if(node!=-1){if(physical_)enter_location(node);else enter_cluster(node);}
            else {
                int device=pick_device(x,y);select(device);
                if(project_ && device>=0) {
                    double now=glfwGetTime();
                    if(editor_.last_clicked_device==device && now-editor_.last_device_click<.4)editor_.properties=true;
                    editor_.last_clicked_device=device;editor_.last_device_click=now;
                }
            }
        }
    }
}

void PktRenderer::on_mouse_move(double x, double y) {
    if (win_) ImGui_ImplGlfw_CursorPosCallback(win_, x, y);
    mouse_x_ = x;
    mouse_y_ = y;
    if(view_3d()){mouse_move3d(x,y);return;}
    if (mouse_down_) {
        double dx = x - last_mouse_x_;
        double dy = y - last_mouse_y_;
        if (std::fabs(x - down_x_) + std::fabs(y - down_y_) > 4.0) moved_ = true;
        if (moved_) {
            if(editor_.drag_device>=0){pos_[editor_.drag_device].x+=dx/scale_;pos_[editor_.drag_device].y+=dy/scale_;}
            else {off_x_ -= dx / scale_;off_y_ -= dy / scale_;} // world Y is down, like screen Y
        }
        last_mouse_x_ = x;
        last_mouse_y_ = y;
    }
    if (!mouse_down_) hover_ = pick_device(x, y);
}

void PktRenderer::on_scroll(double yoff) {
    if (yoff == 0) return;
    if (win_) ImGui_ImplGlfw_ScrollCallback(win_, 0.0, yoff);
    if (ImGui::GetIO().WantCaptureMouse) return; // over a panel: let the list scroll
    if(view_3d()){camera3d_.eye=camera3d_.eye+camera3d_.forward()*(yoff*camera3d_.speed*.18);return;}
    int vw = 1200, vh = 800;
    if (win_) glfwGetWindowSize(win_, &vw, &vh);
    double wx, wy;
    to_world(mouse_x_, mouse_y_, wx, wy);
    double f = yoff > 0 ? 1.15 : 1.0 / 1.15;
    scale_ = std::max(0.005, std::min(8.0, scale_ * f));
    // keep the world point under the cursor fixed on screen
    off_x_ = wx - (mouse_x_ - (225 + vw - 430) / 2.0) / scale_;
    off_y_ = wy - (mouse_y_ - (78 + vh - 190) / 2.0) / scale_;
}

void PktRenderer::on_resize(int, int) { /* viewport set in frame() */ }

void PktRenderer::on_key(int key, int scancode, int action) {
    if (win_) ImGui_ImplGlfw_KeyCallback(win_, key, scancode, action, 0);
    if (action != GLFW_PRESS || ImGui::GetIO().WantCaptureKeyboard) return; // typing
    bool control=glfwGetKey(win_,GLFW_KEY_LEFT_CONTROL)==GLFW_PRESS || glfwGetKey(win_,GLFW_KEY_RIGHT_CONTROL)==GLFW_PRESS;
    if(project_ && control){
        if(drag3d_ && (key==GLFW_KEY_Z || key==GLFW_KEY_Y || key==GLFW_KEY_N || key==GLFW_KEY_O))drag3d_=gizmo_drag_=mouse_down_=false;
        if(key==GLFW_KEY_O)request_editor_action(EditorState::Open);
        else if(key==GLFW_KEY_N)request_editor_action(EditorState::New);
        else if(key==GLFW_KEY_S){if(glfwGetKey(win_,GLFW_KEY_LEFT_SHIFT)==GLFW_PRESS)choose_file(true);else save_editor_project();}
        else if(key==GLFW_KEY_Z)project_->undo();
        else if(key==GLFW_KEY_Y)project_->redo();
        return;
    }
    if(view_3d() && camera_look_ && (key==GLFW_KEY_W || key==GLFW_KEY_A || key==GLFW_KEY_S || key==GLFW_KEY_D || key==GLFW_KEY_Q || key==GLFW_KEY_E))return;
    if(view_3d() && key==GLFW_KEY_ESCAPE && drag3d_){drag3d_=gizmo_drag_=mouse_down_=false;return;}
    if(view_3d() && !camera_look_ && !drag3d_){
        if(key==GLFW_KEY_G){set_gizmo_mode(GizmoMode::Move);return;}
        if(key==GLFW_KEY_R){set_gizmo_mode(GizmoMode::Rotate);return;}
        if(key==GLFW_KEY_S){set_gizmo_mode(GizmoMode::Scale);return;}
    }
    if(view_3d() && key==GLFW_KEY_ESCAPE){cube_selection_.clear();selected_=-1;drag3d_=gizmo_drag_=false;mouse_down_=false;editor_.tool=EditorState::Select;return;}
    if(view_3d() && key==GLFW_KEY_DELETE && drag3d_)drag3d_=gizmo_drag_=mouse_down_=false;
    if(view_3d() && project_ && key==GLFW_KEY_DELETE && !cube_selection_.empty()){project_->remove_scene_cube(cube_selection_);cube_selection_.clear();return;}
    if(physical_ && key==GLFW_KEY_V){set_3d_view(!view3d_);return;}
    if(project_ && key==GLFW_KEY_ESCAPE){editor_.tool=EditorState::Select;editor_.source=-1;return;}
    if(project_ && key==GLFW_KEY_DELETE && selected_>=0){project_->remove_device(selected_);return;}
    if (key == GLFW_KEY_F) fit_scene();
    else if (key == GLFW_KEY_P) set_physical_view(!physical_);
    else if(key==GLFW_KEY_SPACE)mode_=mode_==Mode::Paused?Mode::Follow:Mode::Paused;
    else if(key==GLFW_KEY_RIGHT)step_once();
    else if(key==GLFW_KEY_BACKSPACE && !physical_ && !snap_->clusters.empty()){int p=snap_->clusters[cluster_].parent;if(p>=0)enter_cluster(p);}
    else if(key==GLFW_KEY_BACKSPACE && physical_ && location_>=0){int p=snap_->physical.nodes[location_].parent;if(p>=0)enter_location(p);}
}

// ------------------------------------------------------------------- frame ---
void PktRenderer::frame(Simulator& sim, double elapsed_seconds) {
    sync_project(sim);
    glfwPollEvents();
    sync_project(sim);
    if (should_close()) return;

    prune_model_gpu();
    display_sim_=&sim;
    double now=glfwGetTime(),dt=std::clamp(now-last_frame_,0.0,0.25);last_frame_=now;
    advance(sim,elapsed_seconds>=0?elapsed_seconds:dt);

    imgui_gl::new_frame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    move_camera3d(dt);
    draw_scene_gl();
    scene_draw_.finish();
    draw_overlay(sim);
    draw_top_bar(sim);
    draw_sidebar(sim);
    draw_packet_log(sim);
    draw_send_packet(sim);
    draw_inspect(sim);
    if(project_){draw_editor_properties();draw_editor_dialogs();}


    ImGui::Render();
    imgui_gl::render_draw_data(ImGui::GetDrawData());

}

// --------------------------------------------------------------- overlays ---
void PktRenderer::draw_overlay(Simulator&) {
    if(!net_)return;
    ImGuiIO& io=ImGui::GetIO();
    ImGui::SetNextWindowPos({225,34});ImGui::SetNextWindowSize({io.DisplaySize.x-655,44});
    ImGui::Begin("##navigation",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize);
    if(physical_){
        if(location_>=0){
            std::vector<int> path;for(int n=location_;n>=0;n=snap_->physical.nodes[n].parent)path.push_back(n);
            for(auto i=path.rbegin();i!=path.rend();++i){if(i!=path.rbegin())ImGui::SameLine();
                ImGui::PushID(*i);if(ImGui::SmallButton(snap_->physical.nodes[*i].name.c_str()))enter_location(*i);ImGui::PopID();}
        }else ImGui::TextUnformatted("Unplaced devices");
    }else {
        if(snap_->clusters.empty())ImGui::TextUnformatted("Logical workspace");
        else {std::vector<int> path;for(int n=cluster_;n>=0;n=snap_->clusters[n].parent)path.push_back(n);
            for(auto i=path.rbegin();i!=path.rend();++i){if(i!=path.rbegin())ImGui::SameLine();ImGui::PushID(*i);
                if(ImGui::SmallButton(snap_->clusters[*i].name.c_str()))enter_cluster(*i);
                ImGui::PopID();}}
    }
    ImGui::SameLine();if(ImGui::SmallButton("Fit [F]"))fit_scene();
    if(physical_){ImGui::SameLine();if(ImGui::SmallButton(view3d_?"3D [V]":"2D [V]"))set_3d_view(!view3d_);}
    draw_background_selector();
    if(project_){
        ImGui::TextColored(editor_.error?ImVec4(1,.45f,.4f,1):ImVec4(.65f,.82f,.95f,1),"%s",editor_.status.c_str());
    }
    ImGui::End();
    if(view_3d()){draw_gizmo_toolbar3d();draw_floor_selector3d();}
}

void PktRenderer::draw_top_bar(Simulator& sim) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({(float)io.DisplaySize.x, 34});
    ImGui::Begin("##topbar", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                 ImGuiWindowFlags_NoScrollbar);
    // NOTE: ImGui::SameLine(x) is an offset from the line START, not spacing —
    // spacing goes in the second arg: SameLine(0, x).
    ImGui::AlignTextToFramePadding();
    if(project_){draw_editor_menu();ImGui::SameLine();}
    ImGui::TextUnformatted("pkt_sim");
    ImGui::SameLine(0, 12);
    if(ImGui::Button(mode_==Mode::Paused?"Play":"Pause"))mode_=mode_==Mode::Paused?Mode::Follow:Mode::Paused;
    ImGui::SameLine();if(ImGui::Button("Step"))step_once();
    ImGui::SameLine();if(ImGui::Button(mode_==Mode::FullSpeed?"Full speed":"Follow"))mode_=mode_==Mode::FullSpeed?Mode::Follow:Mode::FullSpeed;
    ImGui::SameLine();ImGui::SetNextItemWidth(180);
    ImGui::SliderFloat("seconds / hop",&hop_seconds_,.05f,30.f,"%.2f s",ImGuiSliderFlags_Logarithmic);
    ImGui::SameLine(0, 12);
    if (ImGui::Button("Reset")) {
        sim.reset();
        sim.start_dhcp_clients();
        log_sel_ = -1;
        flights_.clear();seen_events_=0;step_credit_=0;
    }
    ImGui::SameLine(0, 12);
    if (ImGui::Button(physical_ ? "Physical" : "Logical")) set_physical_view(!physical_);
    char fps[48];std::snprintf(fps,sizeof(fps),"%.1f FPS",io.Framerate);
    const float fps_x=ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x-ImGui::CalcTextSize(fps).x;
    // Reserve the right edge so long simulation statistics cannot hide the FPS.
    auto bar=ImGui::GetWindowPos();
    ImGui::PushClipRect(bar,{bar.x+fps_x-ImGui::GetStyle().ItemSpacing.x,bar.y+ImGui::GetWindowHeight()},true);
    ImGui::SameLine(0, 12);
    ImGui::TextColored(ImVec4(0.6f, 0.85f, 0.6f, 1), "t=%lld µs  pkts=%llu  ev=%zu  active=%zu",
                       (long long)sim.now(), (unsigned long long)sim.packet_count(),
                       sim.events().size(),flights_.size());
    if (sim.idle()) {
        ImGui::SameLine(0, 4);
        ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1), "(idle)");
    }
    // keep the hint on the bar only when it still fits (narrow windows)
    const char* help = "F=fit  P=physical  drag=pan  wheel=zoom";
    float help_w = ImGui::CalcTextSize(help).x;
    if (fps_x - ImGui::GetCursorPosX() > help_w + 20) {
        ImGui::SameLine(0, 12);
        ImGui::TextDisabled("%s", help);
    }
    ImGui::PopClipRect();
    ImGui::SameLine(fps_x);ImGui::TextUnformatted(fps);
    ImGui::SetItemTooltip("Frame time: %.2f ms",io.Framerate>0?1000.f/io.Framerate:0.f);
    ImGui::End();
}

void PktRenderer::draw_sidebar(Simulator& sim) {
    (void)sim;
    if (!net_) return;
    ImGui::SetNextWindowPos({0, 34});
    ImGui::SetNextWindowSize({225, (float)ImGui::GetIO().DisplaySize.y - 34});
    ImGui::Begin("Devices", nullptr,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
    if(physical_)draw_physical_view(sim);
    if(project_)draw_editor_palette();
    // role counts
    int n[5] = {0, 0, 0, 0, 0};
    for (auto& d : net_->devices) n[(int)d.role]++;
    ImGui::TextDisabled("host %d  sw %d  rtr %d  ap %d  other %d", n[0], n[1], n[2], n[3], n[4]);
    ImGui::Separator();
    if (ImGui::BeginChild("##devlist", {0, 0}, 0, ImGuiChildFlags_None)) {
        for (size_t i = 0; i < net_->devices.size(); ++i) {
            const auto& d = net_->devices[i];
            RoleColor c = role_color(d.role);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRectFilled(
                {p.x + 2, p.y + 2}, {p.x + 12, p.y + 12},
                IM_COL32((int)(c.r * 255), (int)(c.g * 255), (int)(c.b * 255), 255));
            ImGui::Dummy({16, 14});
            ImGui::SameLine();
            std::string label = d.name + "##dev" + std::to_string(i);
            if (ImGui::Selectable(label.c_str(), (int)i == selected_)) {
                select((int)i);
                center_on((int)i);
            }
            // IP under the name? keep single line; show first IP in tooltip
            std::string ip;
            for (auto& si : d.ifaces)
                if (!si.ip.is_zero()) { ip = si.ip.str(); break; }
            ImGui::SetItemTooltip("%s (%s) %s", d.name.c_str(), role_name(d.role),
                                  ip.empty() ? (d.dhcp_waiting ? "DHCP pending" : "No IP address") : ip.c_str());
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

void PktRenderer::draw_packet_log(Simulator& sim) {
    ImGuiIO& io = ImGui::GetIO();
    float w = 430;
    float h = io.DisplaySize.y - 34 - 190;
    if (h < 120) h = 120;
    ImGui::SetNextWindowPos({io.DisplaySize.x - w, 34});
    ImGui::SetNextWindowSize({w, h});
    ImGui::Begin("Packet log", nullptr, 0);
    const auto& ev = sim.events();
    ImGui::Checkbox("follow", &log_follow_);
    ImGui::SameLine();
    ImGui::TextDisabled("%zu events", ev.size());
    if (ImGui::BeginChild("##evlist", {0, -50}, 0, ImGuiChildFlags_None)) {
        int n = (int)ev.size();
        int first = std::max(0, n - 400);
        for (int i = first; i < n; ++i) {
            const auto& e = ev[i];
            std::string row = abbrev(e.src, 22) + " → " + abbrev(e.dst, 16);
            bool sel = (i == log_sel_) ||
                       (mode_ == Mode::Follow && log_follow_ && i == n - 1);
            auto color=packet_color(e);ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(color.r,color.g,color.b,1));
            if (ImGui::Selectable((abbrev(e.type, 20) + "  " + row + "##ev" + std::to_string(i)).c_str(),
                                  sel))
                log_sel_ = i;
            ImGui::PopStyleColor();
            if (sel) ImGui::SetItemTooltip("%s\n%s\n\n%s", e.type.c_str(), e.summary.c_str(),
                                           e.detail.c_str());
        }
        if (log_follow_ && n > 0) ImGui::SetScrollHereY(1.0);
    }
    ImGui::EndChild();
    // content of the selected / latest packet (spec: type + content in slow mode)
    int shown = -1;
    if (log_sel_ >= 0 && log_sel_ < (int)ev.size()) shown = log_sel_;
    else if (mode_ == Mode::Follow && !ev.empty()) shown = (int)ev.size() - 1;
    if (shown >= 0) {
        const auto& e = ev[shown];
        ImGui::Separator();
        ImGui::Text("t=%lld µs  %s", (long long)e.time, e.type.c_str());
        ImGui::TextWrapped("%s", e.summary.c_str());
        if (ImGui::BeginChild("##pktcontent", {0, 46}, 0, ImGuiChildFlags_Borders)) {
            ImGui::TextWrapped("%s", e.detail.empty() ? "-" : e.detail.c_str());
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void PktRenderer::draw_send_packet(Simulator& sim) {
    if (!net_) return;
    ImGuiIO& io = ImGui::GetIO();
    float w = 430, h = 190;
    ImGui::SetNextWindowPos({io.DisplaySize.x - w, io.DisplaySize.y - h});
    ImGui::SetNextWindowSize({w, h});
    ImGui::Begin("Send packet", nullptr, 0);

    std::vector<int> hosts;
    for (size_t i = 0; i < net_->devices.size(); ++i)
        if (net_->devices[i].role == Role::Host || net_->devices[i].role == Role::Router) hosts.push_back((int)i);
    static int src_i = 0, dst_i = 1, kind = 0;
    static char payload[128] = "";
    if (hosts.empty()) {
        ImGui::TextDisabled("need at least one host");
        ImGui::End();
        return;
    }
    if (src_i >= (int)hosts.size()) src_i = 0;
    if (dst_i >= (int)hosts.size()) dst_i = std::min(1, (int)hosts.size() - 1);

    ImGui::PushItemWidth(150);
    auto host_combo = [&](const char* label, int* cur) {
        const char* cur_name = sim.net().devices[hosts[*cur]].name.c_str();
        if (ImGui::BeginCombo(label, cur_name)) {
            for (int i = 0; i < (int)hosts.size(); ++i) {
                bool is_sel = (i == *cur);
                if (ImGui::Selectable(sim.net().devices[hosts[i]].name.c_str(), is_sel))
                    *cur = i;
                if (is_sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    };
    host_combo("source", &src_i);
    host_combo("destination", &dst_i);
    static std::string destination_address;
    static int address_device=-1;
    const auto& destination=sim.net().devices[hosts[dst_i]];
    bool valid_address=false;
    for(const auto& port:destination.ifaces)if(port.ip.str()==destination_address && !port.ip.is_zero() && port.up && port.peer>=0)valid_address=true;
    if(address_device!=hosts[dst_i] || !valid_address) {
        destination_address.clear();address_device=hosts[dst_i];
        for(const auto& port:destination.ifaces)if(!port.ip.is_zero() && port.up && port.peer>=0){destination_address=port.ip.str();break;}
    }
    if(kind==0 && ImGui::BeginCombo("target interface",destination_address.empty()?"No active IPv4 address":destination_address.c_str())) {
        for(const auto& port:destination.ifaces)if(!port.ip.is_zero() && port.up && port.peer>=0)
            if(ImGui::Selectable((port.name+"  "+port.ip.str()).c_str(),destination_address==port.ip.str()))destination_address=port.ip.str();
        ImGui::EndCombo();
    }
    const char* kinds[] = {"ICMP (ping)", "UDP", "DNS", "HTTP", "DHCP"};
    ImGui::Combo("layer-7 kind", &kind, kinds, 5);
    if (kind == 4) ImGui::TextDisabled("DHCP assigns an address to the source host.");
    ImGui::PopItemWidth();
    if (kind == 1 || kind == 2) {
        ImGui::InputText("payload (UDP data / DNS name)", payload, sizeof payload);
    }
    if (ImGui::Button("Send", {100, 0})) {
        int s = hosts[src_i], d = hosts[std::min(dst_i, (int)hosts.size() - 1)];
        int sent = 0;
        switch (kind) {
            case 0: sent = sim.send_to_ip(s, Ipv4Addr::from_dotted(destination_address),L7Kind::ICMP); break;
            case 1: sent = sim.send_udp(s, d, 1024, 9999, payload); break;
            case 2: {
                std::string q = payload[0] ? payload : sim.net().devices[d].name;
                sent = sim.send_dns(s, d, q);
                break;
            }
            case 3: sent = sim.send_http(s, d); break;
            case 4: sent = sim.send_dhcp(s); break;
        }
        if (sent > 0 && mode_ != Mode::Follow) {
            // watching a packet makes sense in follow mode
            mode_ = Mode::Follow;
        }
    }
    ImGui::End();
}

void PktRenderer::draw_inspect(Simulator& sim) {
    if (!net_) return;
    if(view_3d()){draw_scene3d_tools();return;}
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x - 225 - 430 - 20, h = 190;
    if (w < 320) w = 320;
    if (h < 120) h = 120;
    ImGui::SetNextWindowPos({225, io.DisplaySize.y - h});
    ImGui::SetNextWindowSize({w, h});
    ImGui::Begin("Inspect", nullptr, 0);
    auto device_combo = [&](const char* label, int* cur, const std::vector<int>& list) {
        const char* cur_name =
            list.empty() ? "?" : sim.net().devices[list[*cur]].name.c_str();
        if (ImGui::BeginCombo(label, cur_name)) {
            for (size_t i = 0; i < list.size(); ++i) {
                bool is_sel = ((int)i == *cur);
                if (ImGui::Selectable(sim.net().devices[list[i]].name.c_str(), is_sel))
                    *cur = (int)i;
                if (is_sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    };
    auto three_col_table = [](const char* id, const char* c1, const char* c2, const char* c3) {
        ImGui::BeginTable(id, 3,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                          ImGuiTableFlags_SizingStretchProp);
        ImGui::TableSetupColumn(c1);
        ImGui::TableSetupColumn(c2);
        ImGui::TableSetupColumn(c3);
        ImGui::TableHeadersRow();
    };
    if (ImGui::BeginTabBar("##insp")) {
        if (ImGui::BeginTabItem("MAC tables")) {
            static int sw_i = 0;
            std::vector<int> sws;
            for (size_t i = 0; i < net_->devices.size(); ++i)
                if (net_->devices[i].role == Role::Switch) sws.push_back((int)i);
            if (sws.empty()) {
                ImGui::TextDisabled("no switches");
            } else {
                if (sw_i >= (int)sws.size()) sw_i = 0;
                device_combo("switch", &sw_i, sws);
                auto mt = sim.switch_mac_table(sws[sw_i]);
                if (mt.empty()) {
                    ImGui::TextDisabled("table empty (send some traffic)");
                } else if (ImGui::BeginChild("##mac", {0, 0}, 0, ImGuiChildFlags_None)) {
                    ImGui::BeginTable("mac_t",4,ImGuiTableFlags_Borders|ImGuiTableFlags_RowBg|ImGuiTableFlags_SizingStretchProp);
                    ImGui::TableSetupColumn("MAC",ImGuiTableColumnFlags_WidthStretch,2.0f);
                    ImGui::TableSetupColumn("VLAN",ImGuiTableColumnFlags_WidthStretch,.5f);
                    ImGui::TableSetupColumn("port",ImGuiTableColumnFlags_WidthStretch,2.0f);
                    ImGui::TableSetupColumn("seen",ImGuiTableColumnFlags_WidthStretch,1.0f);
                    ImGui::TableHeadersRow();
                    for (size_t i = 0; i < mt.size(); ++i) {
                        const auto& e = mt[i];
                        int g = e.iface;
                        std::string port =
                            (g >= 0 && g / 1000 < (int)net_->devices.size())
                                ? net_->devices[g / 1000].ifaces[g % 1000].name
                                : "?";
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(e.mac.str().c_str());
                        ImGui::TableNextColumn();
                        ImGui::Text("%u",e.vlan);
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(port.c_str());
                        ImGui::TableNextColumn();
                        ImGui::Text("%lld us",(long long)e.seen);
                    }
                    ImGui::EndTable();
                    ImGui::EndChild();
                }
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("NAT")) {
            static int rt_i = 0;
            std::vector<int> rts;
            for (size_t i = 0; i < net_->devices.size(); ++i)
                if (net_->devices[i].role == Role::Router) rts.push_back((int)i);
            if (rts.empty()) {
                ImGui::TextDisabled("no routers");
            } else {
                if (rt_i >= (int)rts.size()) rt_i = 0;
                device_combo("router", &rt_i, rts);
                auto nt = sim.nat_table(rts[rt_i]);
                if (nt.empty()) {
                    ImGui::TextDisabled("no NAT entries yet");
                } else if (ImGui::BeginChild("##nat", {0, 0}, 0, ImGuiChildFlags_None)) {
                    three_col_table("nat_t", "inside ip:port", "outside ip:port", "pkts");
                    for (size_t i = 0; i < nt.size(); ++i) {
                        const auto& e = nt[i];
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::Text("%s:%u", e.in_ip.str().c_str(), e.in_port);
                        ImGui::TableNextColumn();
                        ImGui::Text("%s:%u", e.out_ip.str().c_str(), e.out_port);
                        ImGui::TableNextColumn();
                        ImGui::Text("%llu", (unsigned long long)e.packets);
                    }
                    ImGui::EndTable();
                    ImGui::EndChild();
                }
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("ARP cache")) {
            static int dev_i = 0;
            std::vector<int> all;
            for (size_t i = 0; i < net_->devices.size(); ++i) all.push_back((int)i);
            if (dev_i >= (int)all.size()) dev_i = 0;
            device_combo("device", &dev_i, all);
            auto ac = all.empty()?std::vector<SimDevice::ArpEntry>{}:sim.arp_cache(all[dev_i]);
            if (ac.empty()) {
                ImGui::TextDisabled("cache empty");
            } else if (ImGui::BeginChild("##arp", {0, 0}, 0, ImGuiChildFlags_None)) {
                three_col_table("arp_t", "IP", "MAC", "seen");
                for (size_t i = 0; i < ac.size(); ++i) {
                    const auto& e = ac[i];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(e.ip.str().c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(e.mac.str().c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%lld µs", (long long)e.seen);
                }
                ImGui::EndTable();
                ImGui::EndChild();
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void PktRenderer::draw_physical_view(Simulator&) {
    if(!snap_)return;
    const auto& pw=snap_->physical;
    ImGui::TextUnformatted("Locations");
    ImGui::BeginChild("##locations",{0,260},ImGuiChildFlags_Borders);
    std::function<void(int)> node=[&](int n){
        const auto& p=pw.nodes[n];if(!p.device_indices.empty() || p.kind=="6")return;
        ImGui::PushID(n);
        bool open=ImGui::TreeNodeEx("##branch",ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_OpenOnArrow|ImGuiTreeNodeFlags_SpanAvailWidth,"%s",p.name.c_str());
        if(ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())enter_location(n);
        if(open){for(int c:p.children)node(c);ImGui::TreePop();}ImGui::PopID();
    };
    for(int r:pw.roots)node(r);
    if(ImGui::Selectable("Unplaced / unresolved",location_==-2))enter_location(-2);
    ImGui::EndChild();
    if(location_>=0){
        const auto& p=pw.nodes[location_];
        ImGui::TextWrapped("%s",p.name.c_str());
        ImGui::TextDisabled("%zu containers",places_.size());
        if(!p.background.empty()) {
            ImGui::TextWrapped("Background: %s",scene_texture(p.background).id?"saved image loaded":"generic schematic (external image unavailable)");
            ImGui::SetItemTooltip("%s",p.background.c_str());
        }
    }
    if(std::any_of(places_.begin(),places_.end(),[](const Place& p){return p.portal;}) && ImGui::TreeNode("External connections")) {
        for(size_t i=0;i<wires_.size();++i) {
            const auto& wire=wires_[i];int remote=-1;
            if(wire.a>=0 && device_place_[wire.a]>=0 && places_[device_place_[wire.a]].portal)remote=wire.a;
            if(wire.b>=0 && device_place_[wire.b]>=0 && places_[device_place_[wire.b]].portal)remote=wire.b;
            if(remote<0)continue;
            std::string label=net_->devices[wire.a].name+" -> "+net_->devices[wire.b].name+"##external"+std::to_string(i);
            bool clicked=ImGui::Selectable(label.c_str());
            const auto destination=places_[device_place_[remote]];
            ImGui::SetItemTooltip("%s\n%s: %s -> %s: %s\nClick to visit the remote endpoint",destination.label.c_str(),net_->devices[wire.a].name.c_str(),wire.from_port.c_str(),net_->devices[wire.b].name.c_str(),wire.to_port.c_str());
            if(clicked){select(remote);center_on(remote);break;}
        }
        ImGui::TreePop();
    }
    ImGui::TextDisabled("Embedded: %zu  textures: %zu",snap_->images.size(),textures_.count());
    if(!asset_diagnostics_.empty() && ImGui::TreeNode("Image warnings")){for(auto& d:asset_diagnostics_)ImGui::TextWrapped("%s",d.c_str());ImGui::TreePop();}
    ImGui::Separator();
}

} // namespace pkt
