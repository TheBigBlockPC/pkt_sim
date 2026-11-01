#include "pkt_renderer.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>

namespace pkt {
namespace {
constexpr double pi=3.141592653589793;
Vec3 axis_vector(int axis){return {axis==0?1.:0.,axis==1?1.:0.,axis==2?1.:0.};}
void ring_basis(Vec3 normal,Vec3& u,Vec3& v){u=unit(cross(normal,std::abs(normal.z)>.9?Vec3{0,1,0}:Vec3{0,0,1}));v=cross(normal,u);}
double segment_distance(double x,double y,double ax,double ay,double bx,double by) {
    double dx=bx-ax,dy=by-ay,length=dx*dx+dy*dy,t=length>1e-8?std::clamp(((x-ax)*dx+(y-ay)*dy)/length,0.,1.):0.;
    return std::hypot(x-ax-dx*t,y-ay-dy*t);
}
bool in_triangle(ImVec2 p,ImVec2 a,ImVec2 b,ImVec2 c) {
    auto side=[](ImVec2 p,ImVec2 a,ImVec2 b){return (p.x-b.x)*(a.y-b.y)-(a.x-b.x)*(p.y-b.y);};
    if(std::abs(side(a,b,c))<4)return false;
    double s=side(p,a,b),t=side(p,b,c),u=side(p,c,a);return !((s<0 || t<0 || u<0) && (s>0 || t>0 || u>0));
}
const int plane_axes[][2]={{0,1},{0,2},{1,2}};
}
void PktRenderer::set_gizmo_mode(GizmoMode mode) {
    if(drag3d_)return;
    if(mode!=GizmoMode::Move && snap_ && selected_>=0 && rack_container(*snap_,selected_)>=0)return;
    gizmo_mode_=mode;
}
bool PktRenderer::selected_item3d(Item3D& selected) const {
    if(!project_ || !view_3d() || editor_.tool!=EditorState::Select)return false;
    for(const auto& item:scene_items3d())if((item.device>=0 && item.device==selected_) || (!item.cube.empty() && item.cube==cube_selection_)){selected=item;return true;}
    return false;
}
double PktRenderer::gizmo_size3d(Vec3 pivot) const {
    if(gizmo_drag_)return gizmo_length_;
    int w,h;glfwGetWindowSize(win_,&w,&h);
    return std::clamp(dot(pivot-camera3d_.eye,camera3d_.forward())*2*std::tan(pi/6)*85/std::max(1,h-268),.04,10000.);
}
Vec3 PktRenderer::gizmo_direction3d(const Item3D& item,int axis) const {
    auto direction=axis_vector(axis);
    if(gizmo_mode_==GizmoMode::Scale)return rotate3(direction,item.transform.rotation);
    if(gizmo_mode_==GizmoMode::Rotate) {
        auto rotation=item.transform.rotation;
        // Axes of Rz * Ry * Rx: each Euler control rotates around the
        // corresponding axis after all rotations to its left in that product.
        for(int i=0;i<=axis;++i)rotation[i]=0;
        return rotate3(direction,rotation);
    }
    return direction;
}
std::vector<Vec3> PktRenderer::gizmo_path3d(const Item3D& item,int handle) const {
    Vec3 pivot=vec(item.transform.position);double size=gizmo_size3d(pivot);
    if(handle<0)return {};
    if(item.device>=0 && rack_container(*snap_,item.device)>=0 && (gizmo_mode_!=GizmoMode::Move || handle!=2))return {};
    if(gizmo_mode_==GizmoMode::Rotate && handle<3) {
        Vec3 u,v;ring_basis(gizmo_direction3d(item,handle),u,v);std::vector<Vec3> points;
        for(int n=0;n<=96;++n){double a=n*2*pi/96;points.push_back(pivot+(u*std::cos(a)+v*std::sin(a))*size);}
        return points;
    }
    if(handle<3){auto axis=gizmo_direction3d(item,handle);return {pivot+axis*(size*.18),pivot+axis*size};}
    if(gizmo_mode_==GizmoMode::Move && handle<6) {
        auto a=axis_vector(plane_axes[handle-3][0]),b=axis_vector(plane_axes[handle-3][1]);
        return {pivot+(a+b)*(size*.23),pivot+a*(size*.43)+b*(size*.23),pivot+(a+b)*(size*.43),pivot+a*(size*.23)+b*(size*.43)};
    }
    return {pivot};
}
int PktRenderer::pick_gizmo3d(double x,double y) const {
    Item3D item;if(!selected_item3d(item))return -1;
    auto pivot=vec(item.transform.position);double px,py;if(!screen3d(pivot,px,py))return -1;
    if(gizmo_mode_==GizmoMode::Scale && std::abs(x-px)<7 && std::abs(y-py)<7)return 3;
    int best=-1;double nearest=8;
    for(int axis=0;axis<3;++axis) {
        auto path=gizmo_path3d(item,axis);if(path.empty())continue;
        if(gizmo_mode_==GizmoMode::Rotate && std::abs(dot(ray3d(x,y),gizmo_direction3d(item,axis)))<.015)continue;
        if(gizmo_mode_!=GizmoMode::Rotate) {
            double ex,ey;if(!screen3d(path.back(),ex,ey) || std::hypot(ex-px,ey-py)<14)continue;
        }
        for(size_t n=1;n<path.size();++n) {
            double ax,ay,bx,by;if(!screen3d(path[n-1],ax,ay) || !screen3d(path[n],bx,by))continue;
            double distance=segment_distance(x,y,ax,ay,bx,by);
            if(distance<nearest){nearest=distance;best=axis;}
        }
    }
    if(best>=0)return best;
    if(gizmo_mode_==GizmoMode::Move)for(int plane=3;plane<6;++plane) {
        auto path=gizmo_path3d(item,plane);if(path.size()!=4)continue;ImVec2 p[4];bool visible=true;
        for(int n=0;n<4;++n){double x,y;if(!screen3d(path[n],x,y)){visible=false;break;}p[n]={float(x),float(y)};}
        if(visible && (in_triangle({float(x),float(y)},p[0],p[1],p[2]) || in_triangle({float(x),float(y)},p[0],p[2],p[3])))return plane;
    }
    return -1;
}
bool PktRenderer::gizmo_handle_screen_pos(int handle,double& x,double& y) const {
    Item3D item;if(!selected_item3d(item))return false;
    auto path=gizmo_path3d(item,handle);if(path.empty())return false;
    // Return an exposed portion of the actual handle, useful to accessibility
    // and interaction tests even where projected rings overlap.
    std::vector<Vec3> candidates;
    if(handle>=3 && gizmo_mode_==GizmoMode::Move)candidates.push_back((path[0]+path[2])*.5);
    else if(path.size()==2)for(double t:{.8,.9,.65,1.})candidates.push_back(path[0]*(1-t)+path[1]*t);
    else candidates=path;
    int w,h;glfwGetWindowSize(win_,&w,&h);
    for(auto point:candidates)if(screen3d(point,x,y) && x>235 && x<w-440 && y>140 && y<h-215 && pick_gizmo3d(x,y)==handle && (gizmo_mode_!=GizmoMode::Rotate || (pick_gizmo3d(x+2,y)==handle && pick_gizmo3d(x-2,y)==handle && pick_gizmo3d(x,y+2)==handle && pick_gizmo3d(x,y-2)==handle)))return true;
    return false;
}
bool PktRenderer::begin_gizmo3d(int handle,double x,double y) {
    Item3D item;if(!selected_item3d(item))return false;
    auto pivot=vec(item.transform.position);Vec3 direction=handle<3?gizmo_direction3d(item,handle):Vec3{};
    double parameter=0;Vec3 hit;
    if(gizmo_mode_==GizmoMode::Rotate) {
        if(!ray_plane(camera3d_.eye,ray3d(x,y),pivot,direction,hit))return false;
        Vec3 u,v;ring_basis(direction,u,v);gizmo_last_angle_=std::atan2(dot(hit-pivot,v),dot(hit-pivot,u));gizmo_angle_=0;
    }else if(handle<3) {
        if(!ray_axis_parameter(camera3d_.eye,ray3d(x,y),pivot,direction,parameter))return false;
    }else if(gizmo_mode_==GizmoMode::Move) {
        direction=cross(axis_vector(plane_axes[handle-3][0]),axis_vector(plane_axes[handle-3][1]));
        if(!ray_plane(camera3d_.eye,ray3d(x,y),pivot,direction,hit))return false;
    }
    gizmo_original_=item.transform;gizmo_pivot_=pivot;gizmo_direction_=direction;gizmo_start_hit_=hit;
    gizmo_start_parameter_=parameter;gizmo_length_=gizmo_size3d(pivot);gizmo_axis_=handle;
    drag_item3d_=item;drag3d_=gizmo_drag_=true;return true;
}
void PktRenderer::drag_gizmo3d(double x,double y) {
    auto t=gizmo_original_;bool mounted=drag_item3d_.device>=0 && rack_container(*snap_,drag_item3d_.device)>=0;bool snap=!mounted && (gizmo_snap_ || ImGui::GetIO().KeyCtrl);
    if(gizmo_mode_==GizmoMode::Rotate) {
        Vec3 hit;if(!ray_plane(camera3d_.eye,ray3d(x,y),gizmo_pivot_,gizmo_direction_,hit))return;
        Vec3 u,v;ring_basis(gizmo_direction_,u,v);double angle=std::atan2(dot(hit-gizmo_pivot_,v),dot(hit-gizmo_pivot_,u));
        gizmo_angle_+=std::remainder(angle-gizmo_last_angle_,2*pi);gizmo_last_angle_=angle;
        double delta=gizmo_angle_*180/pi;if(snap)delta=std::round(delta/15)*15;
        t.rotation[gizmo_axis_]=std::remainder(gizmo_original_.rotation[gizmo_axis_]+delta,360.);
    }else if(gizmo_mode_==GizmoMode::Move) {
        Vec3 delta;
        if(gizmo_axis_<3) {
            double parameter;if(!ray_axis_parameter(camera3d_.eye,ray3d(x,y),gizmo_pivot_,gizmo_direction_,parameter))return;
            double amount=std::clamp(parameter-gizmo_start_parameter_,-100000.,100000.);if(snap)amount=std::round(amount*10)/10;
            delta=gizmo_direction_*amount;
        }else {
            Vec3 hit;if(!ray_plane(camera3d_.eye,ray3d(x,y),gizmo_pivot_,gizmo_direction_,hit))return;
            delta=hit-gizmo_start_hit_;if(snap){delta.x=std::round(delta.x*10)/10;delta.y=std::round(delta.y*10)/10;delta.z=std::round(delta.z*10)/10;}
        }
        auto p=gizmo_pivot_+delta;t.position={std::clamp(p.x,-1000000.,1000000.),std::clamp(p.y,-1000000.,1000000.),std::clamp(p.z,-1000000.,1000000.)};
    }else {
        double factor;
        if(gizmo_axis_==3)factor=std::exp(std::clamp((x-down_x_-(y-down_y_))*.01,-8.,8.));
        else {double parameter;if(!ray_axis_parameter(camera3d_.eye,ray3d(x,y),gizmo_pivot_,gizmo_direction_,parameter))return;factor=std::max(.001,1+(parameter-gizmo_start_parameter_)/gizmo_length_);}
        if(snap)factor=std::max(.1,std::round(factor*10)/10);
        for(int n=0;n<3;++n)if(gizmo_axis_==3 || gizmo_axis_==n)t.scale[n]=std::clamp(t.scale[n]*factor,.01,10000.);
    }
    drag_item3d_.transform=constrain_item_transform3d(drag_item3d_,t);
}
void PktRenderer::draw_gizmo3d() {
    Item3D item;if(!selected_item3d(item))return;
    auto* draw=ImGui::GetBackgroundDrawList();auto& io=ImGui::GetIO();
    draw->PushClipRect({225,78},{io.DisplaySize.x-430,io.DisplaySize.y-190},true);
    ImU32 colors[]={IM_COL32(255,90,85,255),IM_COL32(90,235,125,255),IM_COL32(95,165,255,255)};
    int hovered=gizmo_drag_?gizmo_axis_:io.WantCaptureMouse?-1:pick_gizmo3d(mouse_x_,mouse_y_);
    if(gizmo_mode_==GizmoMode::Move)for(int plane=3;plane<6;++plane) {
        auto path=gizmo_path3d(item,plane);if(path.size()!=4)continue;ImVec2 p[4];bool visible=true;
        for(int n=0;n<4;++n){double x,y;if(!screen3d(path[n],x,y)){visible=false;break;}p[n]={float(x),float(y)};}
        if(visible){auto color=plane==hovered?IM_COL32(255,220,85,120):IM_COL32(180,200,230,45);draw->AddQuadFilled(p[0],p[1],p[2],p[3],color);draw->AddQuad(p[0],p[1],p[2],p[3],plane==hovered?IM_COL32(255,220,85,255):IM_COL32(150,175,200,180));}
    }
    for(int axis=0;axis<3;++axis) {
        auto path=gizmo_path3d(item,axis);if(path.empty())continue;ImU32 color=hovered==axis?IM_COL32(255,225,75,255):colors[axis];
        double px,py,ex,ey;
        if(gizmo_mode_!=GizmoMode::Rotate && screen3d(vec(item.transform.position),px,py) && screen3d(path.back(),ex,ey) && std::hypot(ex-px,ey-py)<14)continue;
        for(size_t n=1;n<path.size();++n) {
            double ax,ay,bx,by;if(screen3d(path[n-1],ax,ay) && screen3d(path[n],bx,by)) {
                draw->AddLine({float(ax),float(ay)},{float(bx),float(by)},IM_COL32(12,18,25,220),5);
                draw->AddLine({float(ax),float(ay)},{float(bx),float(by)},color,hovered==axis?3:2);
            }
        }
        if(gizmo_mode_!=GizmoMode::Rotate && screen3d(path.front(),px,py) && screen3d(path.back(),ex,ey)) {
            if(gizmo_mode_==GizmoMode::Scale)draw->AddRectFilled({float(ex-5),float(ey-5)},{float(ex+5),float(ey+5)},color);
            else {double d=std::max(1.,std::hypot(ex-px,ey-py)),dx=(ex-px)/d,dy=(ey-py)/d;
                draw->AddTriangleFilled({float(ex+dx*4),float(ey+dy*4)},{float(ex-dx*10-dy*5),float(ey-dy*10+dx*5)},{float(ex-dx*10+dy*5),float(ey-dy*10-dx*5)},color);}
            draw->AddText({float(ex+8),float(ey-7)},color,axis==0?"X":axis==1?"Y":"Z");
        }
    }
    if(gizmo_mode_==GizmoMode::Scale) {double x,y;if(screen3d(vec(item.transform.position),x,y))draw->AddRectFilled({float(x-5),float(y-5)},{float(x+5),float(y+5)},hovered==3?IM_COL32(255,225,75,255):IM_COL32(245,245,245,255));}
    draw->PopClipRect();
}
void PktRenderer::draw_gizmo_toolbar3d() {
    ImGui::SetNextWindowPos({320,86});
    ImGui::Begin("##3d-gizmo-tools",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings);
    const char* labels[]={"Move [G]","Rotate [R]","Scale [S]"};
    bool mounted=snap_ && selected_>=0 && rack_container(*snap_,selected_)>=0;
    for(int n=0;n<3;++n){if(n)ImGui::SameLine();ImGui::BeginDisabled(mounted && n!=0);if(ImGui::Selectable(labels[n],int(gizmo_mode_)==n,0,{86,19}))set_gizmo_mode(GizmoMode(n));ImGui::EndDisabled();}
    ImGui::SameLine();ImGui::Checkbox("Snap (Ctrl)",&gizmo_snap_);
    ImGui::SetItemTooltip("Snap movement to 0.1 m, rotation to 15 degrees, and scale factors to 0.1. Hold Ctrl for temporary snapping.");
    if(mounted)ImGui::TextDisabled("Rack mount: vertical movement, automatic unit snap");
    ImGui::End();
}
}
