#include "pkt_renderer.h"
#include "pkt_device_config.h"
#include "pkt_palette.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <functional>

namespace pkt {
namespace {
constexpr double pi=3.141592653589793;
void vertex(SceneDraw& draw,Vec3 p){draw.vertex(p.x,p.y,p.z);}
void normal(SceneDraw& draw,Vec3 p){draw.normal(p.x,p.y,p.z);}
void material(SceneDraw& draw,float r,float g,float b){draw.color(r,g,b);}
void box(SceneDraw& draw,Vec3 size,Vec3 at={},Texture texture={}) {
    double x=size.x/2,y=size.y/2,z=size.z/2;
    Vec3 v[]={{-x,-y,-z},{x,-y,-z},{x,y,-z},{-x,y,-z},{-x,-y,z},{x,-y,z},{x,y,z},{-x,y,z}};
    int faces[][4]={{0,3,2,1},{4,5,6,7},{0,1,5,4},{1,2,6,5},{2,3,7,6},{3,0,4,7}};
    Vec3 ns[]={{0,0,-1},{0,0,1},{0,-1,0},{1,0,0},{0,1,0},{-1,0,0}};
    draw.texture(texture.id);
    draw.mesh(Primitive::Quads);
    for(int f=0;f<6;++f){normal(draw,ns[f]);for(int j=0;j<4;++j){draw.uv(j==1 || j==2,j>=2);vertex(draw,v[faces[f][j]]+at);}}
    draw.submit();draw.texture(0);
}
// Chamfered chassis catches the key light along edges with a small mesh.
void chassis(SceneDraw& draw,Vec3 size,Texture texture) {
    double x=size.x/2,y=size.y/2,z=size.z/2,b=std::min({x,y,z})*.22;
    Vec3 ring[]={{-x+b,-y,0},{x-b,-y,0},{x,-y+b,0},{x,y-b,0},{x-b,y,0},{-x+b,y,0},{-x,y-b,0},{-x,-y+b,0}};
    draw.texture(texture.id);
    draw.mesh(Primitive::Quads);
    for(int i=0;i<8;++i){auto a=ring[i],c=ring[(i+1)%8];auto n=unit(cross(c-a,{0,0,1}));normal(draw,n);
        for(auto v:{a+Vec3{0,0,-z+b},c+Vec3{0,0,-z+b},c+Vec3{0,0,z-b},a+Vec3{0,0,z-b}}){draw.uv(v.x/size.x+.5,v.z/size.z+.5);vertex(draw,v);}
        for(double sign:{-1.,1.}) {
            Vec3 aa{a.x*(1-b/x),a.y*(1-b/y),sign*z},cc{c.x*(1-b/x),c.y*(1-b/y),sign*z};normal(draw,unit(n+Vec3{0,0,sign}));
            std::array<Vec3,4> bevel{a+Vec3{0,0,sign*(z-b)},c+Vec3{0,0,sign*(z-b)},cc,aa};
            if(sign<0)std::reverse(bevel.begin(),bevel.end());
            for(auto v:bevel){draw.uv(v.x/size.x+.5,v.y/size.y+.5);vertex(draw,v);}
        }
    }
    draw.submit();
    for(double sign:{-1.,1.}){normal(draw,{0,0,sign});draw.mesh(Primitive::TriangleFan);draw.uv(.5,.5);vertex(draw,{0,0,sign*z});for(int i=0;i<=8;++i){auto a=ring[(sign>0?i:8-i)%8];draw.uv(a.x/size.x+.5,a.y/size.y+.5);vertex(draw,{a.x*(1-b/x),a.y*(1-b/y),sign*z});}draw.submit();}
    draw.texture(0);
}
void transform(SceneDraw& draw,const Transform3D& t) {
    draw.translate(t.position[0],t.position[1],t.position[2]);
    for(int i=2;i>=0;--i)draw.rotate(t.rotation[i],i==0,i==1,i==2);
    draw.scale(t.scale[0],t.scale[1],t.scale[2]);
}
void tube(SceneDraw& draw,Vec3 a,Vec3 b,double radius) {
    auto direction=unit(b-a),u=unit(cross(direction,std::abs(direction.z)>.9?Vec3{1,0,0}:Vec3{0,0,1})),v=cross(direction,u);
    draw.mesh(Primitive::QuadStrip);
    for(int i=0;i<=8;++i){double angle=i*2*pi/8;auto n=u*std::cos(angle)+v*std::sin(angle);normal(draw,n);vertex(draw,b+n*radius);vertex(draw,a+n*radius);}draw.submit();
}
// A single connected sweep shares each ring between adjacent segments.
// Capped ends and connector plugs remove cracks at bends and socket seams.
void cable_mesh(SceneDraw& draw,const std::vector<Vec3>& input,double radius) {
    std::vector<Vec3> path;for(auto p:input)if(path.empty() || length(p-path.back())>1e-8)path.push_back(p);
    if(path.size()<2)return;
    struct Ring { Vec3 center,u,v; };std::vector<Ring> rings;Vec3 previous;
    for(size_t n=0;n<path.size();++n) {
        auto tangent=unit(path[std::min(n+1,path.size()-1)]-path[n?n-1:0]);
        auto u=n?previous-tangent*dot(previous,tangent):cross(tangent,std::abs(tangent.z)>.9?Vec3{1,0,0}:Vec3{0,0,1});
        if(length(u)<1e-6)u=cross(tangent,std::abs(tangent.z)>.9?Vec3{1,0,0}:Vec3{0,0,1});
        u=unit(u);previous=u;rings.push_back({path[n],u,cross(tangent,u)});
    }
    draw.mesh(Primitive::Triangles);
    auto rim=[&](size_t n,int i){double a=i*2*pi/8;const auto& ring=rings[n];auto radial=ring.u*std::cos(a)+ring.v*std::sin(a);normal(draw,radial);vertex(draw,ring.center+radial*radius);};
    for(size_t n=1;n<rings.size();++n)for(int i=0;i<8;++i) {
        rim(n,i);rim(n-1,i);rim(n-1,i+1);
        rim(n,i);rim(n-1,i+1);rim(n,i+1);
    }
    draw.submit();
    for(size_t end:{size_t(0),rings.size()-1}) {
        const auto& ring=rings[end];normal(draw,unit(end?path.back()-path[path.size()-2]:path[0]-path[1]));
        draw.mesh(Primitive::TriangleFan);vertex(draw,ring.center);for(int n=0;n<=8;++n){double a=(end?1:-1)*n*2*pi/8;vertex(draw,ring.center+(ring.u*std::cos(a)+ring.v*std::sin(a))*radius);}draw.submit();
    }
}
void connector(SceneDraw& draw,Vec3 anchor,Vec3 outward,double scale=1) {
    auto u=unit(cross(outward,std::abs(outward.z)>.9?Vec3{1,0,0}:Vec3{0,0,1})),v=cross(u,outward);
    auto p=anchor+outward*(.006*scale);
    draw.push_model();draw.multiply_model(Mat4{{u.x,u.y,u.z,0,outward.x,outward.y,outward.z,0,v.x,v.y,v.z,0,p.x,p.y,p.z,1}});material(draw,.55f,.62f,.69f);box(draw,{.010*scale,.016*scale,.006*scale});draw.pop_model();
}
void outline(SceneDraw& draw,Vec3 size) {
    draw.lighting(false);material(draw,1,.78f,.3f);draw.line_width(2);
    for(int i=0;i<2;++i){draw.mesh(Primitive::LineLoop);for(auto p:{Vec3{-size.x/2,-size.y/2,(i-.5)*size.z},Vec3{size.x/2,-size.y/2,(i-.5)*size.z},Vec3{size.x/2,size.y/2,(i-.5)*size.z},Vec3{-size.x/2,size.y/2,(i-.5)*size.z}})vertex(draw,p);draw.submit();}
    draw.mesh(Primitive::Lines);for(int i=0;i<4;++i){double x=(i&1?1:-1)*size.x/2,y=(i&2?1:-1)*size.y/2;vertex(draw,{x,y,-size.z/2});vertex(draw,{x,y,size.z/2});}draw.submit();draw.line_width(1);draw.lighting(true);
}
}
std::string PktRenderer::scene_location_key() const {
    return snap_ && location_>=0?snap_->physical.nodes[location_].uuid:"unplaced";
}
void PktRenderer::set_3d_view(bool on) {
    if(on && !physical_)set_physical_view(true);
    if(view3d_==on)return;
    if(!on){camera_look_=camera_pan_=camera_orbit_=false;glfwSetInputMode(win_,GLFW_CURSOR,GLFW_CURSOR_NORMAL);}
    view3d_=on;cube_selection_.clear();mouse_down_=drag3d_=gizmo_drag_=false;
    if(on){fit_scene3d();if(project_)editor_message("3D physical view: RMB + WASD/QE to fly. Select equipment or add a cube below.");}
}
Vec3 PktRenderer::device_size3d(int dev) const {
    const auto& d=snap_->devices[dev];auto family=device_family(d.kind,d.model);
    if(d.descriptor)return {d.descriptor->size[0],d.descriptor->size[1],d.descriptor->size[2]};
    if(rack_container(*snap_,dev)>=0)return {.483,.38,rack_device_units(d)*rack_unit_height-.004};
    if(family==DeviceFamily::Switch || family==DeviceFamily::MultilayerSwitch)return {.49,.30,.07};
    if(family==DeviceFamily::Router || family==DeviceFamily::Firewall)return {.43,.30,.10};
    if(family==DeviceFamily::AccessPoint || family==DeviceFamily::HomeRouter)return {.26,.22,.28};
    if(family==DeviceFamily::Host){if(d.kind.find("Server")!=std::string::npos)return {.28,.42,.65};if(d.kind.find("Laptop")!=std::string::npos)return {.35,.25,.25};return {.50,.30,.52};}
    return {.3,.24,.28};
}
Transform3D PktRenderer::device_transform3d(int dev,Vec3 size) const {
    if(rack_container(*snap_,dev)>=0) {
        auto t=rack_transform(*snap_,dev,rack_layout(*snap_));auto origin=rack_origin3d(dev);
        t.position[0]+=origin.x;t.position[1]+=origin.y;return t;
    }
    if(project_){auto i=project_->physical_scene().devices.find(snap_->devices[dev].ref_id);if(i!=project_->physical_scene().devices.end())return i->second;}
    Transform3D t;t.position={pos_[dev].x/100,-pos_[dev].y/100,size.z/2};return t;
}
Vec3 PktRenderer::rack_origin3d(int dev) const {
    int rack=rack_container(*snap_,dev);if(rack<0)return {};
    if(location_==rack)return {1.6,-1,0};
    return {pos_[dev].x/100,-pos_[dev].y/100,0};
}
Transform3D PktRenderer::constrain_item_transform3d(const Item3D& item,Transform3D t) const {
    if(item.device<0 || rack_container(*snap_,item.device)<0)return t;
    auto origin=rack_origin3d(item.device);t.position[0]-=origin.x;t.position[1]-=origin.y;
    try{t=project_?project_->constrain_device_transform(item.device,t):constrain_rack_transform(*snap_,item.device,t);}
    catch(const std::exception&){t=rack_transform(*snap_,item.device,rack_layout(*snap_));}
    t.position[0]+=origin.x;t.position[1]+=origin.y;return t;
}
bool PktRenderer::debug_device_transform3d(int dev,Transform3D& t) const {
    for(const auto& item:scene_items3d())if(item.device==dev){t=item.transform;return true;}
    return false;
}
void PktRenderer::store_device_transform3d(int dev,Transform3D t) {
    auto origin=rack_origin3d(dev);t.position[0]-=origin.x;t.position[1]-=origin.y;
    project_->transform_device(dev,t);
}
std::vector<PktRenderer::Item3D> PktRenderer::scene_items3d() const {
    std::vector<Item3D> items;if(!snap_)return items;
    for(size_t i=0;i<pos_.size();++i)if(pos_[i].valid) {
        // Devices inside non-rack containers remain collapsed at this level.
        int p=device_place_[i];if(p>=0 && (places_[p].portal || snap_->physical.nodes[places_[p].node].kind!="4"))continue;
        Item3D item;item.device=int(i);item.size=device_size3d(int(i));item.transform=device_transform3d(int(i),item.size);items.push_back(item);
    }
    // Containers keep their saved map positions. External destinations form
    // a row beside the local equipment so default rack views do not hide one
    // destination marker behind another along the camera's viewing direction.
    for(const auto& p:places_)if(!p.portal) {
        Item3D item;item.place=p.node;bool rack=snap_->physical.nodes[p.node].kind=="4";
        item.size=rack?Vec3{.65,.65,2.1}:Vec3{1.3,1,.65};item.transform.position={p.p.x/100,-p.p.y/100,item.size.z/2};items.push_back(item);
    }
    double right=location_>=0 && snap_->physical.nodes[location_].kind=="4"?1.925:0,front=-1;bool any=false;
    for(const auto& item:items){right=std::max(right,item.transform.position[0]+item.size.x*item.transform.scale[0]/2);front=any?std::min(front,item.transform.position[1]):item.transform.position[1];any=true;}
    int portal_index=0;
    for(const auto& p:places_)if(p.portal) {
        Item3D item;item.place=p.node;item.portal=true;item.size={.6,.10,.6};
        item.transform.position={right+1.1+portal_index*1.1,front-.8,.3};++portal_index;items.push_back(item);
    }
    if(project_)for(const auto& cube:project_->physical_scene().cubes)if(cube.location==scene_location_key()) {
        Item3D item;item.cube=cube.id;auto model=project_->scene_model(cube);item.size=model?vec(model->size):Vec3{1,1,1};item.transform=cube.transform;items.push_back(item);
    }
    if(drag3d_)for(auto& i:items)if((i.device>=0 && i.device==drag_item3d_.device) || (!i.cube.empty() && i.cube==drag_item3d_.cube))i.transform=constrain_item_transform3d(i,drag_item3d_.transform);
    return items;
}
bool PktRenderer::screen3d(Vec3 p,double& x,double& y) const {
    int w,h;glfwGetWindowSize(win_,&w,&h);return camera3d_.project(p,225,78,w-655,h-268,x,y);
}
Vec3 PktRenderer::ray3d(double x,double y) const {int w,h;glfwGetWindowSize(win_,&w,&h);return camera3d_.ray(x,y,225,78,w-655,h-268);}
bool PktRenderer::ground3d(double x,double y,double z,Vec3& hit) const {
    auto ray=ray3d(x,y);if(std::abs(ray.z)<1e-6)return false;double t=(z-camera3d_.eye.z)/ray.z;
    if(t<=0 || t>100000)return false;
    hit=camera3d_.eye+ray*t;return true;
}
int PktRenderer::pick3d(double x,double y) const {
    auto items=scene_items3d();auto ray=ray3d(x,y);double nearest=1e12;int picked=-1;
    for(size_t i=0;i<items.size();++i) {
        const auto& item=items[i];double t=ray_box(camera3d_.eye,ray,item.transform,item.size);
        // A rack is an open frame; allow clicks to reach the equipment inside.
        if(item.place>=0 && !item.portal && snap_->physical.nodes[item.place].kind=="4") {
            t=-1;
            for(double side:{-.29,.29}){auto post=item.transform;post.position[0]+=side;double hit=ray_box(camera3d_.eye,ray,post,{.055,.65,2.1});if(hit>=0 && (t<0 || hit<t))t=hit;}
        }
        if(t>=0 && t<nearest){nearest=t;picked=int(i);}
    }
    return picked;
}
bool PktRenderer::cube_screen_pos(const std::string& id,double& x,double& y) const {
    for(const auto& item:scene_items3d())if(item.cube==id)return screen3d(vec(item.transform.position),x,y);
    return false;
}
void PktRenderer::fit_scene3d() {
    Vec3 lo{1e12,1e12,0},hi{-1e12,-1e12,2};
    for(const auto& i:scene_items3d()) {
        auto p=vec(i.transform.position);double radius=std::sqrt(i.size.x*i.size.x*i.transform.scale[0]*i.transform.scale[0]+i.size.y*i.size.y*i.transform.scale[1]*i.transform.scale[1]+i.size.z*i.size.z*i.transform.scale[2]*i.transform.scale[2])*.5;
        lo.x=std::min(lo.x,p.x-radius);lo.y=std::min(lo.y,p.y-radius);lo.z=std::min(lo.z,p.z-radius);
        hi.x=std::max(hi.x,p.x+radius);hi.y=std::max(hi.y,p.y+radius);hi.z=std::max(hi.z,p.z+radius);
    }
    if(lo.x>hi.x){lo={0,-5,0};hi={8,0,2};}
    if(background_.id && bg_width_>0 && bg_height_>0){lo.x=std::min(lo.x,0.);lo.y=std::min(lo.y,-bg_height_/100);hi.x=std::max(hi.x,bg_width_/100);hi.y=std::max(hi.y,0.);}
    auto center=(lo+hi)*.5;int w,h;glfwGetWindowSize(win_,&w,&h);double aspect=double(w-655)/(h-268);
    double radius=std::max(1.,std::sqrt(dot(hi-lo,hi-lo))*.5),distance=radius/std::sin(std::atan(std::tan(pi/6)*std::min(1.,aspect)))*1.15;
    camera3d_.yaw=pi/2;camera3d_.pitch=location_>=0 && snap_->physical.nodes[location_].kind=="4"?-.15:-.62;camera3d_.eye=center-camera3d_.forward()*distance;camera3d_.speed=std::max(2.,radius*.7);
}
void PktRenderer::move_camera3d(double dt) {
    if(!view_3d() || !camera_look_ || ImGui::GetIO().WantTextInput)return;
    auto key=[&](int k){return glfwGetKey(win_,k)==GLFW_PRESS?1.:0.;};
    double speed=camera3d_.speed*dt*(key(GLFW_KEY_LEFT_SHIFT)?3:1);
    camera3d_.eye=camera3d_.eye+(camera3d_.forward()*(key(GLFW_KEY_W)-key(GLFW_KEY_S))+camera3d_.right()*(key(GLFW_KEY_D)-key(GLFW_KEY_A))+Vec3{0,0,key(GLFW_KEY_E)-key(GLFW_KEY_Q)})*speed;
}
bool PktRenderer::mouse_button3d(int button,int action,double x,double y) {
    int w,h;glfwGetWindowSize(win_,&w,&h);bool canvas=x>=225 && x<w-430 && y>=78 && y<h-190;
    if(action==GLFW_PRESS && (!canvas || ImGui::GetIO().WantCaptureMouse))return true;
    if(button==GLFW_MOUSE_BUTTON_RIGHT){camera_look_=action==GLFW_PRESS;last_mouse_x_=x;last_mouse_y_=y;glfwSetInputMode(win_,GLFW_CURSOR,camera_look_?GLFW_CURSOR_DISABLED:GLFW_CURSOR_NORMAL);return true;}
    if(button==GLFW_MOUSE_BUTTON_MIDDLE){camera_pan_=action==GLFW_PRESS;last_mouse_x_=x;last_mouse_y_=y;return true;}
    if(button!=GLFW_MOUSE_BUTTON_LEFT)return true;
    if(action==GLFW_PRESS) {
        last_mouse_x_=down_x_=x;last_mouse_y_=down_y_=y;moved_=false;
        camera_orbit_=glfwGetKey(win_,GLFW_KEY_LEFT_ALT)==GLFW_PRESS;
        if(camera_orbit_)return true;
        mouse_down_=true;
        if(project_ && editor_.tool!=EditorState::Select)return true;
        int handle=pick_gizmo3d(x,y);if(handle>=0 && begin_gizmo3d(handle,x,y))return true;
        auto items=scene_items3d();int index=pick3d(x,y);selected_=-1;cube_selection_.clear();
        if(index>=0){auto item=items[index];selected_=item.device;cube_selection_=item.cube;
            if(item.device>=0 && rack_container(*snap_,item.device)>=0)gizmo_mode_=GizmoMode::Move;
            rack_body_drag_=item.device>=0 && rack_container(*snap_,item.device)>=0;
            bool can_drag=rack_body_drag_?ray_axis_parameter(camera3d_.eye,ray3d(x,y),vec(item.transform.position),{0,0,1},rack_drag_parameter_):ground3d(x,y,item.transform.position[2],drag_start3d_);
            if(project_ && (item.device>=0 || !item.cube.empty()) && can_drag){drag_item3d_=item;rack_drag_original_=item.transform;drag3d_=true;}}
    }else if(action==GLFW_RELEASE) {
        bool pressed=mouse_down_,was_gizmo=gizmo_drag_;mouse_down_=false;camera_orbit_=false;
        if(drag3d_) {
            drag3d_=false;gizmo_drag_=false;
            if(moved_ && project_)try {
                if(drag_item3d_.device>=0)store_device_transform3d(drag_item3d_.device,drag_item3d_.transform);
                else {for(auto c:project_->physical_scene().cubes)if(c.id==drag_item3d_.cube){c.transform=drag_item3d_.transform;project_->update_scene_cube(c);break;}}
            }catch(const std::exception& e){editor_message(e.what(),true);}
        }
        if(pressed && !moved_ && !was_gizmo) {
            if(project_ && editor_.tool!=EditorState::Select){editor_click(x,y);return true;}
            auto items=scene_items3d();int index=pick3d(x,y);
            if(index>=0 && items[index].place!=-1)enter_location(items[index].place);
            if(selected_>=0 && project_){double now=glfwGetTime();if(editor_.last_clicked_device==selected_ && now-editor_.last_device_click<.4)editor_.properties=true;editor_.last_clicked_device=selected_;editor_.last_device_click=now;}
        }
    }
    return true;
}
void PktRenderer::mouse_move3d(double x,double y) {
    double dx=x-last_mouse_x_,dy=y-last_mouse_y_;last_mouse_x_=x;last_mouse_y_=y;
    if(camera_look_ || camera_orbit_) {
        Vec3 pivot=camera3d_.eye+camera3d_.forward()*5;
        camera3d_.yaw-=dx*.004;camera3d_.pitch=std::clamp(camera3d_.pitch-dy*.004,-1.53,1.53);
        if(camera_orbit_)camera3d_.eye=pivot-camera3d_.forward()*5;
    }else if(camera_pan_)camera3d_.eye=camera3d_.eye+(camera3d_.right()*(-dx)+camera3d_.up()*dy)*(camera3d_.speed*.002);
    else if(mouse_down_ && std::abs(x-down_x_)+std::abs(y-down_y_)>4) {
        moved_=true;
        if(gizmo_drag_)drag_gizmo3d(x,y);
        else if(drag3d_ && rack_body_drag_) {
            double parameter;
            if(ray_axis_parameter(camera3d_.eye,ray3d(x,y),vec(rack_drag_original_.position),{0,0,1},parameter)) {
                auto t=rack_drag_original_;t.position[2]+=parameter-rack_drag_parameter_;
                drag_item3d_.transform=constrain_item_transform3d(drag_item3d_,t);
            }
        }
        else if(drag3d_) {Vec3 hit;if(ground3d(x,y,drag_item3d_.transform.position[2],hit)){
            auto delta=hit-drag_start3d_;drag_item3d_.transform.position[0]+=delta.x;drag_item3d_.transform.position[1]+=delta.y;drag_start3d_=hit;
        }}
    }
    if(!mouse_down_){auto items=scene_items3d();int picked=pick3d(x,y);hover_=picked>=0?items[picked].device:-1;}
}

void PktRenderer::draw_scene3d() {
    auto& draw=scene_draw_;
    int fw,fh,w,h;glfwGetFramebufferSize(win_,&fw,&fh);glfwGetWindowSize(win_,&w,&h);
    if(fw<=0 || fh<=0 || w<=0 || h<=0)return;
    glViewport(0,0,fw,fh);glClearColor(.055f,.075f,.105f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    int left=int(225.*fw/w),bottom=int(190.*fh/h),width=int((w-655.)*fw/w),height=int((h-268.)*fh/h);
    if(width<=0 || height<=0)return;
    glViewport(left,bottom,width,height);glEnable(GL_SCISSOR_TEST);glScissor(left,bottom,width,height);
    double near_plane=.03,far_plane=200000,k=std::tan(pi/6)*near_plane;
    auto r=camera3d_.right(),u=camera3d_.up(),f=camera3d_.forward(),eye=camera3d_.eye;
    Mat4 view{{r.x,u.x,-f.x,0,r.y,u.y,-f.y,0,r.z,u.z,-f.z,0,-dot(r,eye),-dot(u,eye),dot(f,eye),1}};
    draw.start(Mat4::frustum(-k*width/height,k*width/height,-k,k,near_plane,far_plane),view);
    glFrontFace(GL_CCW);glCullFace(GL_BACK);glEnable(GL_CULL_FACE);culled_world3d_=glIsEnabled(GL_CULL_FACE)==GL_TRUE;
    glEnable(GL_DEPTH_TEST);draw.lighting(true);
    glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    auto items=scene_items3d();double extent=12;
    for(const auto& item:items)extent=std::max(extent,std::max(std::abs(item.transform.position[0])+item.transform.scale[0],std::abs(item.transform.position[1])+item.transform.scale[1])+3);
    extent=std::min(extent,1000000.);
    draw_floor3d(extent);
    draw.lighting(false);
    // Soft inexpensive contact shadows, independent of mesh detail.
    glDepthMask(GL_FALSE);
    for(const auto& item:items){auto p=vec(item.transform.position);double rx=item.size.x*item.transform.scale[0]*.7,ry=item.size.y*item.transform.scale[1]*.7;
        draw.mesh(Primitive::TriangleFan);draw.color(0,0,0,.28f);vertex(draw,{p.x,p.y,.003});draw.color(0,0,0,0);for(int n=0;n<=24;++n)vertex(draw,{p.x+rx*std::cos(n*2*pi/24),p.y+ry*std::sin(n*2*pi/24),.003});draw.submit();}
    glDepthMask(GL_TRUE);draw.lighting(true);
    const auto& cable_paths=cable_paths3d(items);
    for(const auto& path:cable_paths) {
        const auto& wire=wires_[path.wire];
        bool up=true;if(wire.sim_link>=0){const auto& l=net_->links[wire.sim_link];up=net_->devices[l.a/1000].ifaces[l.a%1000].up && net_->devices[l.b/1000].ifaces[l.b%1000].up;}
        std::array<float,3> color;
        if(!up)color={1.f,.25f,.28f};else if(wire.type.find("Fiber")!=std::string::npos)color={.2f,1.f,.68f};else if(wire.type.find("Console")!=std::string::npos)color={.3f,.85f,1.f};else if(wire.type.find("erial")!=std::string::npos)color={.5f,.95f,.3f};else color={.26f,.60f,1.f};
        bool focused=(selected_>=0 && (wire.a==selected_ || wire.b==selected_)) || (hover_>=0 && (wire.a==hover_ || wire.b==hover_));
        // Screen-space jackets stay readable over both bright floors and dark
        // chassis. The color core writes depth so a farther cable cannot paint
        // across a nearer one, irrespective of topology/draw order. Real tubes take
        // over close up, retaining round, lit geometry and exact socket ends.
        draw.lighting(false);glDepthMask(GL_FALSE);draw.line_width(focused?5.f:4.f);
        if(focused)material(draw,1.f,.76f,.24f);else material(draw,.025f,.045f,.075f);
        draw.mesh(Primitive::LineStrip);
        for(auto p:path.points)vertex(draw,p);
        draw.submit();
        glDepthMask(GL_TRUE);draw.color(color.data());draw.line_width(focused?3.f:2.4f);draw.mesh(Primitive::LineStrip);
        for(auto p:path.points)vertex(draw,p);
        draw.submit();draw.line_width(1);draw.lighting(true);
        cable_mesh(draw,path.points,.003);

        for(const auto& endpoint:{std::make_pair(wire.a,wire.from_port),std::make_pair(wire.b,wire.to_port)}) {
            Vec3 anchor,outward;if(!cable_endpoint3d(items,endpoint.first,endpoint.second,anchor,outward))continue;
            double scale=1;for(const auto& item:items)if(item.device==endpoint.first)scale=std::min({item.transform.scale[0],item.transform.scale[1],item.transform.scale[2]});
            connector(draw,anchor,outward,scale);
        }
    }
    Texture metal=textures_.file(asset_dir_+"/textures/metal.png");
    for(const auto& item:items) {
        draw.push_model();transform(draw,item.transform);auto size=item.size;
        if(!item.cube.empty()) {
            for(const auto& c:project_->physical_scene().cubes)if(c.id==item.cube){
                if(auto model=project_->scene_model(c))draw_model3d(model,c,size);
                else {material(draw,.9f,.9f,.9f);box(draw,size,{},material_texture3d(c.texture));}break;
            }
        }else if(item.place!=-1) {
            if(item.portal) {
                material(draw,.40f,.27f,.60f);box(draw,size,{},metal);
                material(draw,.8f,.68f,1);tube(draw,{-.19,-.06,0},{.19,-.06,0},.013);
                tube(draw,{.19,-.06,0},{.09,-.06,.09},.013);tube(draw,{.19,-.06,0},{.09,-.06,-.09},.013);
            }else if(snap_->physical.nodes[item.place].kind=="4") {
                material(draw,.26f,.32f,.39f);for(double side:{-.29,.29})for(double back:{-.29,.29})box(draw,{.045,.045,2.1},{side,back,0},metal);
                box(draw,{.65,.65,.06},{0,0,-1.02},metal);box(draw,{.65,.65,.06},{0,0,1.02},metal);
                material(draw,.55f,.58f,.6f);for(int n=0;n<42;++n)for(double side:{-.29,.29})box(draw,{.025,.009,.008},{side,-.316,rack_unit_center(n+1,1)-1.05});
            }else {
                material(draw,.35f,.49f,.62f);box(draw,size,{},metal);material(draw,.12f,.21f,.3f);
                for(int n=0;n<4;++n)box(draw,{.18,.015,.22},{-.43+n*.28,-size.y/2-.01,.06});
                material(draw,.25f,.3f,.36f);box(draw,{size.x+ .08,size.y+.08,.08},{0,0,size.z/2+.04});
            }
        }else {
            const auto& d=snap_->devices[item.device];auto family=device_family(d.kind,d.model);
            bool server=d.kind.find("Server")!=std::string::npos,laptop=d.kind.find("Laptop")!=std::string::npos && rack_container(*snap_,item.device)<0;
            bool host=family==DeviceFamily::Host && size.z>.3 && !server && rack_container(*snap_,item.device)<0;
            auto custom=project_?project_->device_model(item.device):(d.descriptor?d.descriptor->model3d:nullptr);
            if(custom)draw_model3d(custom,project_?project_->device_model_binding(item.device):ModelBinding{},size);
            else {
            if(host) {
                material(draw,.17f,.21f,.26f);box(draw,{.32,.08,.24},{-.06,0,.1},metal);material(draw,.08f,.28f,.4f);box(draw,{.28,.008,.19},{-.06,-.045,.1});
                material(draw,.35f,.39f,.44f);box(draw,{.025,.05,.18},{-.06,0,-.10});box(draw,{.24,.19,.025},{-.06,0,-.24});box(draw,{.12,.26,.36},{.18,.01,-.08},metal);
            }else if(laptop) {
                material(draw,.26f,.30f,.35f);box(draw,{size.x,size.y,.025},{0,0,-size.z/2+.0125},metal);
                material(draw,.10f,.16f,.21f);draw.push_model();draw.translate(0,size.y*.43,0);chassis(draw,{size.x,.025,size.z*.9},metal);draw.pop_model();
                material(draw,.08f,.4f,.55f);box(draw,{size.x*.88,.004,size.z*.75},{0,size.y*.43-.017,.005});
            }else {
                material(draw,family==DeviceFamily::Router?.44f:.34f,.44f,.54f);chassis(draw,size,metal);
                material(draw,.33f,.39f,.44f);box(draw,{size.x*.97,.012,size.z*.83},{0,-size.y/2-.005,0});
                // Narrow slots on the top panel add scale without heavy meshes.
                material(draw,.06f,.09f,.12f);for(int n=0;n<9;++n)box(draw,{.004,size.y*.3,.002},{-size.x*.34+n*size.x*.045,size.y*.15,size.z/2+.001});
                if(server){material(draw,.08f,.10f,.13f);for(int drive=0;drive<4;++drive)box(draw,{size.x*.8,.013,.035},{0,-size.y/2-.012,size.z*.3-drive*.055});}
            }
            // Every saved hardware port gets its own socket; kind controls shape/color.
            if(d.descriptor) {
                for(const char* panel:{"front","rear"}) {
                    const auto texture=descriptor_texture(*d.descriptor,d.descriptor->hardware.at("physical").at("panels").at(panel).get<std::string>());
                    if(!texture.id)continue;
                    const bool front=std::string(panel)=="front";double y=(front?-1:1)*(size.y/2+.0061),x=size.x/2,z=size.z/2;
                    draw.texture(texture.id);material(draw,1,1,1);
                    draw.mesh(Primitive::Quads);draw.normal(0,front?-1:1,0);
                    if(front){draw.uv(0,1);draw.vertex(-x,y,-z);draw.uv(1,1);draw.vertex(x,y,-z);draw.uv(1,0);draw.vertex(x,y,z);draw.uv(0,0);draw.vertex(-x,y,z);}
                    else {draw.uv(0,1);draw.vertex(x,y,-z);draw.uv(1,1);draw.vertex(-x,y,-z);draw.uv(1,0);draw.vertex(-x,y,z);draw.uv(0,0);draw.vertex(x,y,z);}
                    draw.submit();draw.texture(0);
                }
            }
            }
            const auto& ports=d.ports;auto layout=port_layout3d(item.device,size);
            for(size_t n=0;n<ports.size();++n) {
                const auto& port=ports[n];const auto& visual=layout[n];auto p=visual.center;double pw=visual.width,ph=visual.height;
                bool fiber=port.kind.find("Fiber")!=std::string::npos,serial=port.kind.find("Serial")!=std::string::npos,usb=port.kind.find("USB")!=std::string::npos;
                if(visual.radio){material(draw,.14f,.17f,.2f);tube(draw,{p.x,p.y,size.z/2},p,.007);continue;}
                if(fiber)material(draw,.18f,.7f,.67f);else if(serial)material(draw,.4f,.7f,.8f);else if(usb)material(draw,.6f,.63f,.66f);else material(draw,.06f,.08f,.10f);
                Vec3 socket_size{pw,.013,ph};
                if(std::abs(visual.outward.x)>.5)socket_size={.013,pw,ph};
                if(std::abs(visual.outward.z)>.5)socket_size={pw,ph,.013};
                box(draw,socket_size,p);
                if(!fiber && !serial && !usb){material(draw,.7f,.56f,.27f);box(draw,{pw*.6,.003,ph*.12},p+visual.outward*.008+Vec3{0,0,ph*.25});}
                bool off=d.power=="false" || port.power=="false";
                material(draw,off?.45f:.3f,off?.12f:.9f,.2f);box(draw,{.004,.005,.004},p+visual.outward*.01+Vec3{pw*.48,0,ph*.45});
            }
            if(item.device==selected_ || item.device==hover_)outline(draw,size*1.08);
        }
        if(!item.cube.empty() && item.cube==cube_selection_)outline(draw,size*1.01);
        draw.pop_model();
    }
    // A rack-level view retains the open frame around its equipment.
    if(location_>=0 && snap_->physical.nodes[location_].kind=="4") {
        material(draw,.26f,.32f,.39f);for(double side:{1.31,1.89})for(double back:{-1.29,-.71})box(draw,{.045,.045,2.1},{side,back,1.05},metal);
        box(draw,{.65,.65,.06},{1.6,-1,.03},metal);box(draw,{.65,.65,.06},{1.6,-1,2.07},metal);
        material(draw,.55f,.58f,.6f);for(int n=1;n<=rack_capacity;++n)for(double side:{1.31,1.89})box(draw,{.018,.01,.006},{side,-1.316,rack_unit_center(n,1)});
    }
    if(display_sim_)for(const auto& flight:flights_) {
        auto color=packet_color(display_sim_->events()[flight.event]);material(draw,color.r,color.g,color.b);
        if(flight.from==flight.to){auto item=std::find_if(items.begin(),items.end(),[&](const Item3D& i){return i.device==flight.from;});if(item!=items.end())box(draw,{.045,.035,.035},vec(item->transform.position));continue;}
        bool airborne=false;
        for(const auto& wire:wires_)if(wireless_wire3d(wire) && ((wire.a==flight.from && wire.b==flight.to) || (wire.b==flight.from && wire.a==flight.to))) {
            Vec3 a,b;bool source=radio_endpoint3d(items,flight.from,a),target=radio_endpoint3d(items,flight.to,b);
            double t=std::clamp(flight.age/flight.duration,0.,1.);
            if(source && target){auto p=a*(1-t)+b*t;p.z+=.15*std::sin(t*pi);box(draw,{.04,.03,.03},p);}
            else if(source || target)box(draw,{.04,.03,.03},source?a:b);
            airborne=true;break;
        }
        if(airborne)continue;
        for(const auto& path:cable_paths) {
            const auto& wire=wires_[path.wire];bool forward=wire.a==flight.from && wire.b==flight.to,reverse=wire.b==flight.from && wire.a==flight.to;
            if(!forward && !reverse)continue;
            const auto& event=display_sim_->events()[flight.event];
            if(wire.sim_link>=0 && event.from_iface>=0){const auto& link=net_->links[wire.sim_link];if(link.a!=event.from_iface && link.b!=event.from_iface)continue;}
            double t=std::clamp(flight.age/flight.duration,0.,1.);box(draw,{.045,.035,.035},path_point(path.points,forward?t:1-t));break;
        }
    }
    draw.lighting(false);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);
    glViewport(0,0,fw,fh);draw.start(Mat4::ortho(0,w,h,0,-1,1));
    std::vector<std::array<double,4>> label_bounds;
    for(const auto& item:items) {
        auto p=vec(item.transform.position);p.z+=item.size.z*item.transform.scale[2]/2+.08;double x,y;
        if(!screen3d(p,x,y) || x<225 || x>w-430 || y<78 || y>h-190)continue;
        std::string label;
        if(item.device>=0)label=snap_->devices[item.device].name;
        else if(item.place!=-1){for(const auto& place:places_)if(place.node==item.place){label=place.label;break;}}
        else for(const auto& c:project_->physical_scene().cubes)if(c.id==item.cube){label=c.name;break;}
        double tw=ImGui::CalcTextSize(label.c_str()).x;std::array<double,4> bounds{x-tw/2-3,y-1,x+tw/2+3,y+14};
        bool priority=(item.device>=0 && (item.device==selected_ || item.device==hover_)) || (!item.cube.empty() && item.cube==cube_selection_);
        bool overlap=std::any_of(label_bounds.begin(),label_bounds.end(),[&](const auto& b){return bounds[0]<b[2] && bounds[2]>b[0] && bounds[1]<b[3] && bounds[3]>b[1];});
        if(overlap && !priority)continue;
        label_bounds.push_back(bounds);
        draw.color(.035f,.05f,.07f,.7f);draw.mesh(Primitive::Quads);draw.vertex(bounds[0],bounds[1]);draw.vertex(bounds[2],bounds[1]);draw.vertex(bounds[2],bounds[3]);draw.vertex(bounds[0],bounds[3]);draw.submit();
        draw_text_gl(x-tw/2,y,label);
    }
    if(location_>=0 && snap_->physical.nodes[location_].kind=="4")for(int slot=1;slot<=rack_capacity;++slot)if(slot==1 || slot%5==0 || slot==rack_capacity) {
        double x,y;if(screen3d({1.23,-1.34,rack_unit_center(slot,1)},x,y))draw_text_gl(x-25,y-6,"U"+std::to_string(slot),.62f,.71f,.82f);
    }
    // Wi-Fi is indicated by radio glyphs. There is no persistent cable mesh
    // or socket connector between associated radios in a physical scene.
    for(const auto& item:items)if(item.device>=0) {
        Vec3 antenna;if(!radio_endpoint3d(items,item.device,antenna))continue;double x,y;
        if(!screen3d(antenna,x,y))continue;
        draw.color(.3f,.8f,1);draw.point_size(3);draw.mesh(Primitive::Points);draw.vertex(x,y);draw.submit();draw.point_size(1);
        draw.line_width(1.5f);for(double radius:{5.,9.,13.}){draw.mesh(Primitive::LineStrip);for(int n=0;n<=20;++n){double a=-pi*.85+pi*.7*n/20;draw.vertex(x+radius*std::cos(a),y+radius*std::sin(a));}draw.submit();}draw.line_width(1);
    }
    draw_gizmo3d();
    // Camera-relative axis compass. Z always represents world up.
    Vec3 axes[]={{1,0,0},{0,1,0},{0,0,1}};const char* labels[]={"X","Y","Z"};
    float colors[][3]={{1,.4f,.4f},{.4f,1,.55f},{.4f,.7f,1}};
    for(int i=0;i<3;++i){double x=270+dot(axes[i],camera3d_.right())*24,y=123-dot(axes[i],camera3d_.up())*24;
        draw.color(colors[i]);draw.line_width(2);draw.mesh(Primitive::Lines);draw.vertex(270,123);draw.vertex(x,y);draw.submit();draw_text_gl(x+3,y-6,labels[i],colors[i][0],colors[i][1],colors[i][2]);}draw.line_width(1);
    draw_text_gl(240,h-214,"RMB + WASD/QE: fly   Shift: fast   MMB: pan   Alt+LMB: orbit   Wheel: dolly",.8f,.87f,.94f);
    glDisable(GL_SCISSOR_TEST);
}

void PktRenderer::clear_model_gpu() {
    for(const auto& entry:model_gpu_)for(const auto& part:entry.second.parts)scene_draw_.delete_mesh(part.mesh);
    model_gpu_.clear();material_gpu_.clear();material_revision_=~uint64_t(0);
}
void PktRenderer::invalidate_model_textures() {
    material_gpu_.clear();material_revision_=~uint64_t(0);
    for(auto& entry:model_gpu_)for(auto& part:entry.second.parts){part.texture={};part.texture_ready=false;}
}
void PktRenderer::prune_model_gpu() {
    for(auto it=model_gpu_.begin();it!=model_gpu_.end();) {
        if(it->second.owner.expired()){
            for(const auto& part:it->second.parts)scene_draw_.delete_mesh(part.mesh);
            it=model_gpu_.erase(it);
        }else ++it;
    }
}
void PktRenderer::draw_model3d(std::shared_ptr<const Model3D> model,const ModelBinding& binding,Vec3 size) {
    auto& draw=scene_draw_;auto found=model_gpu_.find(model.get());
    if(found==model_gpu_.end()) {
        found=model_gpu_.try_emplace(model.get()).first;auto& gpu=found->second;gpu.owner=model;
        try {
            for(const auto& part:model->parts) {
                // Immutable model data is converted and uploaded only once.
                std::vector<SceneDraw::Vertex> vertices;vertices.reserve(part.vertices.size());
                for(const auto& v:part.vertices){SceneDraw::Vertex out;
                    for(int i=0;i<3;++i){out.position[i]=float(v.position[i]);out.normal[i]=float(v.normal[i]);}
                    for(int i=0;i<4;++i)out.color[i]=part.color[i]*v.color[i];
                    out.uv={float(v.uv[0]),float(v.uv[1])};vertices.push_back(out);
                }
                gpu.parts.push_back({});auto& p=gpu.parts.back();p.mesh=draw.upload_mesh(vertices);
            }
        }catch(...){for(const auto& part:gpu.parts)draw.delete_mesh(part.mesh);model_gpu_.erase(found);throw;}
    }
    draw.push_model();draw.scale(size.x/model->size[0],size.y/model->size[1],size.z/model->size[2]);
    for(size_t i=0;i<model->parts.size();++i){const auto& part=model->parts[i];auto& gpu=found->second.parts[i];
        if(!gpu.texture_ready){
            if(!part.image.empty())gpu.texture=textures_.load("model-image:"+std::to_string(std::hash<std::string>{}(part.image)),{part.image.begin(),part.image.end()});
            gpu.texture_ready=true;
        }
        auto override=binding.textures.find(i);
        auto texture=override==binding.textures.end()?gpu.texture:material_texture3d(override->second);
        if(part.double_sided)glDisable(GL_CULL_FACE);
        draw.texture(texture.id);draw.draw_mesh(gpu.mesh);draw.texture(0);
        if(part.double_sided)glEnable(GL_CULL_FACE);
    }
    draw.pop_model();
}
void PktRenderer::draw_scene3d_tools() {
    ImGuiIO& io=ImGui::GetIO();ImGui::SetNextWindowPos({225,io.DisplaySize.y-190});ImGui::SetNextWindowSize({io.DisplaySize.x-655,190});
    ImGui::Begin("Physical scene objects",nullptr,ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize);
    if(!project_){ImGui::TextUnformatted("Open a project to edit physical objects.");ImGui::End();return;}
    try {
        if(ImGui::Button("Add cube")) {
            Transform3D t;Vec3 p;double x=(225+io.DisplaySize.x-430)/2,y=(78+io.DisplaySize.y-190)/2;
            if(ground3d(x,y,0,p))t.position={p.x,p.y,.5};else t.position={camera3d_.eye.x,camera3d_.eye.y,.5};
            cube_selection_=project_->add_scene_cube(scene_location_key(),t);selected_=-1;editor_.tool=EditorState::Select;
        }
        ImGui::SameLine();if(ImGui::Button("Import model...")) {
            Vec3 p;Transform3D t;double x=(225+io.DisplaySize.x-430)/2,y=(78+io.DisplaySize.y-190)/2;
            if(ground3d(x,y,0,p))t.position={p.x,p.y,0};else t.position={camera3d_.eye.x,camera3d_.eye.y,0};
            editor_.model_spawn=t;choose_png(EditorState::SceneModel,scene_location_key());
        }
        ImGui::SameLine();ImGui::SetNextItemWidth(150);
        if(ImGui::BeginCombo("##sceneobjects",cube_selection_.empty()?"Scene objects":cube_selection_.c_str())) {
            for(const auto& c:project_->physical_scene().cubes)if(c.location==scene_location_key())if(ImGui::Selectable((c.name+"##"+c.id).c_str(),c.id==cube_selection_)){cube_selection_=c.id;selected_=-1;}
            ImGui::EndCombo();
        }
        SceneCube cube;bool found=false;
        for(const auto& c:project_->physical_scene().cubes)if(c.id==cube_selection_){cube=c;found=true;break;}
        bool device=!found && selected_>=0 && selected_<int(pos_.size()) && pos_[selected_].valid;
        bool mounted=device && rack_container(*snap_,selected_)>=0;
        std::string key=found?cube.id:device?snap_->devices[selected_].ref_id:"";
        if(key.empty()){ImGui::TextWrapped("Select equipment or a scene object, then drag the Move, Rotate or Scale handles. Ctrl snaps; Esc cancels. Z is up; positions are in metres.");ImGui::End();return;}
        if(draft_key3d_!=key || draft_revision3d_!=project_->revision()) {
            transform_draft3d_=found?cube.transform:device_transform3d(selected_,device_size3d(selected_));cube_name_draft3d_=cube.name;if(mounted)rack_slot_draft_=rack_layout(*snap_)[selected_];draft_key3d_=key;draft_revision3d_=project_->revision();
        }
        ImGui::SameLine();ImGui::TextUnformatted(found?cube.name.c_str():snap_->devices[selected_].name.c_str());
        ImGui::PushItemWidth(std::max(160.f,io.DisplaySize.x-910));
        if(mounted) {
            int units=rack_device_units(snap_->devices[selected_]);
            ImGui::DragInt("Rack unit",&rack_slot_draft_,1,1,rack_capacity-units+1);
            rack_slot_draft_=std::clamp(rack_slot_draft_,1,rack_capacity-units+1);
            transform_draft3d_.position[2]=rack_unit_center(rack_slot_draft_,units);
            ImGui::TextDisabled("%dU component in a %dU rack",units,rack_capacity);
            ImGui::TextDisabled("Mount position, orientation and size are locked.");ImGui::PopItemWidth();
        }else {
        ImGui::DragScalarN("Position (XYZ)",ImGuiDataType_Double,transform_draft3d_.position.data(),3,.01f,nullptr,nullptr,"%.3f");
        ImGui::DragScalarN("Rotation (XYZ)",ImGuiDataType_Double,transform_draft3d_.rotation.data(),3,1,nullptr,nullptr,"%.1f");
        ImGui::DragScalarN("Scale (XYZ)",ImGuiDataType_Double,transform_draft3d_.scale.data(),3,.01f,nullptr,nullptr,"%.3f");ImGui::PopItemWidth();
        }
        if(ImGui::Button("Apply transform")){if(found){cube.transform=transform_draft3d_;project_->update_scene_cube(cube);}else store_device_transform3d(selected_,transform_draft3d_);}
        if(found) {
            ImGui::SameLine();if(ImGui::Button(cube.model.empty()?"Delete cube":"Delete model")){project_->remove_scene_cube(cube.id);cube_selection_.clear();ImGui::End();return;}
            ImGui::SameLine();if(ImGui::Button("Materials..."))ImGui::OpenPopup("Cube material");
            if(ImGui::BeginPopup("Cube material")) {
                ImGui::InputText("Name",&cube_name_draft3d_);if(ImGui::Button("Rename")){cube.name=cube_name_draft3d_;project_->update_scene_cube(cube);}
                if(cube.model.empty()) {
                for(const char* texture:{"concrete","wood","metal"}){ImGui::SameLine();if(ImGui::Button(texture)){cube.texture=texture;project_->update_scene_cube(cube);}}
                if(ImGui::Button("Import PNG...")){choose_png(EditorState::CubePNG,cube.id);ImGui::CloseCurrentPopup();}
                }
                ImGui::TextWrapped("Custom PNG images are bundled when saving as .ptre.");ImGui::EndPopup();
            }
        }
        if(device) {
            ImGui::SameLine();if(ImGui::Button("Custom model...")){editor_.model_device=selected_;choose_png(EditorState::DeviceModel,key);}
            if(project_->physical_scene().device_models.count(key)){ImGui::SameLine();if(ImGui::Button("Reset model"))project_->clear_device_model(selected_);}
        }
        auto model=found?project_->scene_model(cube):device?project_->device_model(selected_):nullptr;
        if(model) {
            ImGui::SameLine();if(ImGui::Button("Part textures..."))ImGui::OpenPopup("Model parts");
            if(ImGui::BeginPopup("Model parts")) {
                ImGui::TextWrapped("Choose a part to change its texture. Original colors and UVs are preserved.");
                ImGui::BeginChild("##modelparts",{420,230});
                for(size_t i=0;i<model->parts.size();++i){ImGui::PushID(int(i));ImGui::TextWrapped("%s",model->parts[i].name.c_str());
                    if(ImGui::Button("Import PNG...")){editor_.model_device=device?selected_:-1;editor_.model_part=i;choose_png(EditorState::ModelPNG,found?cube.id:"");ImGui::CloseCurrentPopup();}
                    ImGui::SameLine();if(ImGui::Button("Original"))project_->set_model_texture(found?cube.id:"",device?selected_:-1,i,"");
                    for(const char* texture:{"wood","metal","concrete"}){ImGui::SameLine();if(ImGui::Button(texture))project_->set_model_texture(found?cube.id:"",device?selected_:-1,i,texture);}
                    ImGui::Separator();ImGui::PopID();
                }
                ImGui::EndChild();ImGui::EndPopup();
            }
        }
    }catch(const std::exception& e){editor_message(e.what(),true);}
    ImGui::End();
}
}
