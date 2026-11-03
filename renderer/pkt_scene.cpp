#include "pkt_renderer.h"
#include "pkt_reader.h"
#include "pkt_device_config.h"
#include "pkt_palette.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>

namespace pkt {
namespace {
void quad(SceneDraw& draw,double x,double y,double w,double h) {
    draw.mesh(Primitive::Quads);draw.vertex(x,y);draw.vertex(x+w,y);draw.vertex(x+w,y+h);draw.vertex(x,y+h);draw.submit();
}
void image_quad(SceneDraw& draw,Texture t,double x,double y,double w,double h,double u=1,double v=1) {
    if(!t.id)return;
    draw.texture(t.id);draw.color(1,1,1,1);
    draw.mesh(Primitive::Quads);draw.uv(0,0);draw.vertex(x,y);draw.uv(u,0);draw.vertex(x+w,y);
    draw.uv(u,v);draw.vertex(x+w,y+h);draw.uv(0,v);draw.vertex(x,y+h);draw.submit();draw.texture(0);
}
const char* generic(const SimDevice& device) {
    switch(device_family(device.kind)) {
        case DeviceFamily::Cloud:case DeviceFamily::Modem:return "cloud";
        case DeviceFamily::Power:return "power";
        case DeviceFamily::Router:case DeviceFamily::HomeRouter:case DeviceFamily::Firewall:return "router";
        case DeviceFamily::Switch:case DeviceFamily::MultilayerSwitch:case DeviceFamily::Hub:return "switch";
        case DeviceFamily::AccessPoint:case DeviceFamily::Controller:return "ap";
        case DeviceFamily::Host:return "host";
        default:return "other";
    }
}
const char* location_icon(const std::string& kind) {
    if(kind=="0" || kind=="1")return "city";
    if(kind=="2")return "building";
    if(kind=="4")return "rack";
    return "room";
}
std::string normalize(std::string p){std::replace(p.begin(),p.end(),'\\','/');return p;}
}

Texture PktRenderer::scene_texture(const std::string& path) {
    if(path.empty())return {};
    for(size_t i=0;i<snap_->images.size();++i)
        if(normalize(snap_->images[i].path)==normalize(path))return textures_.get("embedded:"+std::to_string(i));
    // Resolve accompanying files relative to the PKT, including Windows paths copied to Linux.
    auto t=textures_.file((std::filesystem::path(source_dir_)/normalize(path)).string());
    if(t.id)return t;
    t=textures_.file((std::filesystem::path(source_dir_)/std::filesystem::path(normalize(path)).filename()).string());
    return t;
}

void PktRenderer::set_physical_view(bool on) {
    if(physical_==on)return;
    physical_=on;
    if(!on){camera_look_=camera_pan_=camera_orbit_=drag3d_=gizmo_drag_=mouse_down_=false;if(win_)glfwSetInputMode(win_,GLFW_CURSOR,GLFW_CURSOR_NORMAL);}
    if(on && location_<0 && snap_ && !snap_->physical.roots.empty())location_=snap_->physical.roots[0];
    rebuild_view();
}
void PktRenderer::enter_cluster(int cluster) {
    if(!snap_ || cluster<0 || cluster>=int(snap_->clusters.size()))return;
    cluster_=cluster;physical_=false;rebuild_view();
}
void PktRenderer::enter_location(int node) {
    if(!snap_ || node < -2 || node == -1 || node >= int(snap_->physical.nodes.size()))return;
    cube_selection_.clear();drag3d_=gizmo_drag_=mouse_down_=false;
    location_=node; physical_=true; rebuild_view();
}
void PktRenderer::rebuild_view() {
    cable_cache_valid3d_=false;
    if(!snap_ || !net_)return;
    places_.clear();pos_=logical_pos_;device_place_.assign(pos_.size(),-1);
    background_={};bg_width_=bg_height_=0;bg_tiled_=false;
    if(!physical_) {
        if(!snap_->clusters.empty()) {
            const auto& c=snap_->clusters[cluster_];
            background_=textures_.get("cluster:"+std::to_string(cluster_));
            if(!background_.id)background_=scene_texture(c.background);
            bg_tiled_=c.tiled;
            for(size_t i=0;i<snap_->clusters.size();++i)if(snap_->clusters[i].parent==cluster_) {
                auto& child=snap_->clusters[i];auto p=child.position.value_or(std::make_pair(100.,100.));
                places_.push_back({int(i),{p.first,p.second,true},child.name});
            }
            for(size_t i=0;i<pos_.size();++i){
                const auto& d=snap_->devices[i];
                if(d.kind=="Power Distribution Device"){pos_[i].valid=false;continue;}
                int own=-1;for(size_t j=0;j<snap_->clusters.size();++j)if(snap_->clusters[j].id==d.cluster){own=int(j);break;}
                if(own==cluster_ || own<0)continue;
                int branch=own;while(branch>=0 && snap_->clusters[branch].parent!=cluster_)branch=snap_->clusters[branch].parent;
                auto place=std::find_if(places_.begin(),places_.end(),[&](const Place& p){return p.node==branch;});
                if(place!=places_.end()){pos_[i]=place->p;device_place_[i]=int(place-places_.begin());}else pos_[i].valid=false;
            }
        }else {
            background_=textures_.get("logical-background");
            if(!background_.id)background_=scene_texture(snap_->logical_background);
            bg_tiled_=snap_->logical_background_tiled;
            for(size_t i=0;i<pos_.size();++i)if(snap_->devices[i].kind=="Power Distribution Device")pos_[i].valid=false;
        }
        bg_width_=background_.width;bg_height_=background_.height;
        fit_scene();return;
    }
    for(auto& p:pos_)p.valid=false;
    const auto& pw=snap_->physical;
    if(location_>=0 && location_<int(pw.nodes.size())) {
        const auto& loc=pw.nodes[location_];background_=scene_texture(loc.background);bg_tiled_=loc.tiled;
        bool generic_background=!background_.id;
        if(generic_background && !loc.background.empty() && loc.kind!="4") {
            const char* fallback=loc.kind=="0"?"intercity":loc.kind=="1"?"city":loc.kind=="2"?"building":"room";
            background_=textures_.file(asset_dir_+"/backgrounds/"+fallback+".png");
        }
        if(background_.id){bg_width_=!generic_background && loc.width>0 && loc.sx>0 ? loc.width/loc.sx : background_.width;
            bg_height_=!generic_background && loc.height>0 && loc.sy>0 ? loc.height/loc.sy : background_.height;}
        int index=0;
        for(int child:loc.children) {
            const auto& nd=pw.nodes[child];if(!nd.device_indices.empty() || nd.kind=="6")continue;
            DevicePos p; p.valid=true;
            p.x=nd.position?nd.position->first:100+(index%5)*200;
            p.y=nd.position?nd.position->second:100+(index/5)*140;
            // Empty racks often share (0,0); lay them out in rack order.
            if(nd.kind=="4"){p.x=100+index*170;p.y=100;}
            places_.push_back({child,p,nd.name});++index;
        }
    }
    std::set<std::pair<int,int>> used;
    int direct=0;
    auto rack_slots=rack_layout(*snap_);
    for(size_t di=0;di<pos_.size();++di) {
        int node=di<pw.placements.size()?pw.placements[di].node_index:-1;
        if(location_==-2){if(node>=0)continue;auto p=snap_->devices[di].physical_position.value_or(std::make_pair(100+(direct%6)*140.0,80+(direct/6)*100.0));pos_[di]={p.first,p.second,true};++direct;continue;}
        if(node<0 || location_<0)continue;
        int branch=node;
        while(branch>=0 && pw.nodes[branch].parent!=location_ && branch!=location_)branch=pw.nodes[branch].parent;
        if(branch<0)continue;
        auto place=std::find_if(places_.begin(),places_.end(),[&](const Place& p){return p.node==branch;});
        if(place!=places_.end()){pos_[di]=place->p;device_place_[di]=int(place-places_.begin());continue;}
        DevicePos p; p.valid=true;
        const auto& loc=pw.nodes[location_];
        if(loc.kind=="4") {
            // The saved X/slot is a rack unit, rather than a room pixel coordinate.
            int unit=rack_slots[di];
            p.x=160;p.y=70+(std::max(1,unit)-1)*rack_map_unit;
        }else if(snap_->devices[di].physical_position) {
            p.x=snap_->devices[di].physical_position->first;p.y=snap_->devices[di].physical_position->second;
        }else if(pw.nodes[node].position){p.x=pw.nodes[node].position->first;p.y=pw.nodes[node].position->second;}
        else {p.x=100+(direct%6)*140;p.y=80+(direct/6)*100;}
        while(used.count({int(p.x/60),int(p.y/70)}))p.y+=90;
        used.insert({int(p.x/60),int(p.y/70)});pos_[di]=p;++direct;
    }
    add_physical_portals();
    fit_scene();
}
bool PktRenderer::container_screen_pos(int node,double& x,double& y) const {
    if(view_3d()){for(const auto& item:scene_items3d())if(item.place==node)return screen3d(vec(item.transform.position),x,y);return false;}
    for(const auto& p:places_)if(p.node==node){to_screen(p.p.x,p.p.y,x,y);return true;}
    return false;
}
int PktRenderer::pick_place(double x,double y) const {
    if(view_3d()){auto items=scene_items3d();int picked=pick3d(x,y);return picked<0?-1:items[picked].place;}
    for(auto& p:places_){double sx,sy;to_screen(p.p.x,p.p.y,sx,sy);if(std::abs(x-sx)<45 && std::abs(y-sy)<42)return p.node;}
    return -1;
}

void PktRenderer::draw_text_gl(double x,double y,const std::string& text,float r,float g,float b) {
    auto& draw=scene_draw_;
    ImFont* font=ImGui::GetFont(); if(!font)return;
    draw.texture((GLuint)ImGui::GetIO().Fonts->TexID);draw.color(r,g,b,1);
    draw.mesh(Primitive::Quads);
    for(unsigned char ch:text) {
        if(ch=='\n'){y+=font->FontSize;continue;}
        const auto* glyph=font->FindGlyph(ch);if(!glyph)continue;
        const auto& q=*glyph;
        draw.uv(q.U0,q.V0);draw.vertex(x+q.X0,y+q.Y0);
        draw.uv(q.U1,q.V0);draw.vertex(x+q.X1,y+q.Y0);
        draw.uv(q.U1,q.V1);draw.vertex(x+q.X1,y+q.Y1);
        draw.uv(q.U0,q.V1);draw.vertex(x+q.X0,y+q.Y1);x+=q.AdvanceX;
    }
    draw.submit();draw.texture(0);
}

void PktRenderer::advance(Simulator& sim,double dt) {
    if(sim.generation()!=seen_generation_ || sim.events().size()<seen_events_){flights_.clear();seen_events_=0;step_credit_=0;}
    seen_generation_=sim.generation();
    if(mode_!=Mode::Paused || single_step_)for(auto& f:flights_)f.age+=single_step_?f.duration:dt;
    flights_.erase(std::remove_if(flights_.begin(),flights_.end(),[](auto& f){return f.age>=f.duration*1.3;}),flights_.end());
    if(mode_==Mode::FullSpeed)sim.run_for(2000000);
    else if(single_step_){flights_.clear();if(!sim.idle())sim.step();single_step_=false;}
    else if(mode_==Mode::Follow) {
        // Do not advance a receive until the preceding wire animation has arrived.
        bool in_transit=std::any_of(flights_.begin(),flights_.end(),[](const Flight& f){return f.from!=f.to && f.age<f.duration;});
        if(!in_transit && seen_events_==sim.events().size()) {
            step_credit_+=dt;
            if(step_credit_>=0.02) {
                // Equal-time receives are concurrent, independent of the size
                // of the network. Step still processes exactly one event.
                int64_t at=sim.next_event_time();
                for(int n=0;n<4096 && at>=0 && sim.next_event_time()==at;++n)sim.step();
                step_credit_=0;
            }
        }
    }
    const auto& events=sim.events();
    size_t start=mode_==Mode::FullSpeed?std::max(seen_events_,events.size()>512?events.size()-512:size_t(0)):seen_events_;
    for(size_t i=start;i<events.size();++i) {
        const auto& e=events[i];
        if(e.from_iface>=0 && e.to_iface>=0)flights_.push_back({e.from_iface/1000,e.to_iface/1000,i,0,mode_==Mode::FullSpeed?.4:hop_seconds_});
        else if(e.type.rfind("delivered:",0)==0 || e.type.rfind("drop:",0)==0 || e.type.rfind("send:",0)==0) {
            int dev=-1;size_t longest=0;
            for(size_t d=0;d<net_->devices.size();++d){const auto& n=net_->devices[d].name;
                if(n.size()>longest && (e.src==n || e.src.rfind(n+" ",0)==0)){dev=int(d);longest=n.size();}}
            if(dev>=0)flights_.push_back({dev,dev,i,0,mode_==Mode::FullSpeed?.4:hop_seconds_*.5});
        }
    }
    seen_events_=events.size();
    if(mode_==Mode::FullSpeed && flights_.size()>1024)flights_.erase(flights_.begin(),flights_.end()-1024);
}

void PktRenderer::draw_packets_gl() {
    auto& draw=scene_draw_;
    // Event colors are shared with the visible legend, independent of cable colors.
    for(const auto& f:flights_) {
        if(f.from<0 || f.to<0 || f.from>=int(pos_.size()) || f.to>=int(pos_.size()) || !pos_[f.from].valid || !pos_[f.to].valid)continue;
        const auto& e=display_sim_->events()[f.event];auto c=packet_color(e);
        double ax,ay,bx,by;to_screen(pos_[f.from].x,pos_[f.from].y,ax,ay);to_screen(pos_[f.to].x,pos_[f.to].y,bx,by);
        double t=std::clamp(f.age/f.duration,0.0,1.0),x=ax+(bx-ax)*t,y=ay+(by-ay)*t;
        draw.color(c.r,c.g,c.b,.28f);draw.line_width(4);draw.mesh(Primitive::Lines);draw.vertex(ax,ay);draw.vertex(x,y);draw.submit();draw.line_width(1);
        if(t<1 && (ax!=bx || ay!=by)) {
            draw.color(c.r,c.g,c.b);quad(draw,x-8,y-5,16,10);
            draw.color(.08f,.12f,.18f);draw.mesh(Primitive::LineStrip);draw.vertex(x-8,y-5);draw.vertex(x,y+1);draw.vertex(x+8,y-5);draw.submit();
        }
        double cx=t>=1?bx:ax,cy=t>=1?by:ay;
        double radius=25+6*std::sin(t*3.14159);
        draw.color(c.r,c.g,c.b,float(1-.5*t));draw.line_width(2);draw.mesh(Primitive::LineLoop);
        for(int i=0;i<32;++i){double a=i*6.283185/32;draw.vertex(cx+std::cos(a)*radius,cy+std::sin(a)*radius);}draw.submit();draw.line_width(1);
        if(hover_==f.from || hover_==f.to || mode_==Mode::Paused)
            draw_text_gl(x+12,y-20,e.type,c.r,c.g,c.b);
    }
}

void PktRenderer::draw_scene_gl() {
    auto& draw=scene_draw_;
    if(view_3d()){draw_scene3d();return;}
    glDisable(GL_CULL_FACE);
    int fbw,fbh,vw,vh;glfwGetFramebufferSize(win_,&fbw,&fbh);glfwGetWindowSize(win_,&vw,&vh);
    if(fbw<=0 || fbh<=0 || vw<=0 || vh<=0)return;
    glViewport(0,0,fbw,fbh);glClearColor(.055f,.075f,.105f,1);glClear(GL_COLOR_BUFFER_BIT);
    if(!net_)return;
    draw.start(Mat4::ortho(0,vw,vh,0,-1,1));
    glDisable(GL_DEPTH_TEST);glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST);glScissor(int(225.0*fbw/vw),int(190.0*fbh/vh),std::max(0,int((vw-655.0)*fbw/vw)),std::max(0,int((vh-268.0)*fbh/vh)));
    double wx,wy;to_screen(0,0,wx,wy);
    if(background_.id) {
        if(bg_tiled_) {
            double x0,y0,x1,y1;to_world(225,78,x0,y0);to_world(vw-430,vh-190,x1,y1);
            x0=std::floor(x0/background_.width)*background_.width;y0=std::floor(y0/background_.height)*background_.height;
            double sx,sy;to_screen(x0,y0,sx,sy);image_quad(draw,background_,sx,sy,(x1-x0)*scale_,(y1-y0)*scale_,(x1-x0)/background_.width,(y1-y0)/background_.height);
        }else image_quad(draw,background_,wx,wy,bg_width_*scale_,bg_height_*scale_);
    }else {
        draw.color(.17f,.24f,.32f,.45f);double spacing=80*scale_;while(spacing<24)spacing*=2;
        draw.mesh(Primitive::Lines);for(double x=std::fmod(wx,spacing);x<vw;x+=spacing){draw.vertex(x,78);draw.vertex(x,vh-190);}
        for(double y=std::fmod(wy,spacing);y<vh;y+=spacing){draw.vertex(225,y);draw.vertex(vw-430,y);}draw.submit();
    }
    if(physical_ && location_>=0 && snap_->physical.nodes[location_].kind=="4") {
        double x,y;to_screen(160,40,x,y);draw.color(.12f,.18f,.23f);quad(draw,x-105,y-25,210, std::max(300.0,(fit_max_y_-40)*scale_+75));
        draw.color(.4f,.5f,.6f);quad(draw,x-105,y-25,5,std::max(300.0,(fit_max_y_-40)*scale_+75));quad(draw,x+100,y-25,5,std::max(300.0,(fit_max_y_-40)*scale_+75));
    }
    for(const auto& l:wires_) {
        int a=l.a,b=l.b;if(a<0 || b<0 || a>=int(pos_.size()) || b>=int(pos_.size()) || !pos_[a].valid || !pos_[b].valid)continue;
        if(device_place_[a]>=0 && device_place_[a]==device_place_[b])continue;
        double ax,ay,bx,by;to_screen(pos_[a].x,pos_[a].y,ax,ay);to_screen(pos_[b].x,pos_[b].y,bx,by);
        bool up=true;std::string standby;
        if(l.sim_link>=0){const auto& sl=net_->links[l.sim_link];
            const auto& left=net_->devices[sl.a/1000].ifaces[sl.a%1000];
            const auto& right=net_->devices[sl.b/1000].ifaces[sl.b%1000];
            up=left.up && right.up;
            for(auto vlan:left.blocked_vlans)standby+=(standby.empty()?"":",")+std::to_string(vlan);
        }
        bool wireless=l.type.find("ireless")!=std::string::npos;
        if(!up)draw.color(.6f,.22f,.28f);else if(l.type.find("Fiber")!=std::string::npos)draw.color(.25f,.9f,.82f);else if(l.type.find("Console")!=std::string::npos)draw.color(.5f,.75f,1);else if(l.type.find("CrossOver")!=std::string::npos)draw.color(.95f,.65f,.4f);else if(!standby.empty())draw.color(.8f,.6f,.22f);else if(wireless)draw.color(.72f,.59f,.3f);else if(l.type.find("erial")!=std::string::npos)draw.color(.45f,.8f,.56f);else draw.color(.35f,.47f,.6f);
        draw.line_width(1.5f);draw.mesh(Primitive::Lines);
        if(wireless){double len=std::hypot(bx-ax,by-ay);for(double t=0;t<len;t+=16){double t2=std::min(t+8,len);draw.vertex(ax+(bx-ax)*t/len,ay+(by-ay)*t/len);draw.vertex(ax+(bx-ax)*t2/len,ay+(by-ay)*t2/len);}}
        else {draw.vertex(ax,ay);draw.vertex(bx,by);}draw.submit();draw.line_width(1);
        if(hover_==a || hover_==b){draw_text_gl((ax+bx)/2,(ay+by)/2,l.from_port+" - "+l.to_port+(standby.empty()?"":" [standby VLAN "+standby+"]"));}
    }
    for(const auto& p:places_) {
        double x,y;to_screen(p.p.x,p.p.y,x,y);draw.color(p.portal?.23f:.1f,.16f,p.portal?.34f:.23f,.9f);quad(draw,x-48,y-38,96,80);
        image_quad(draw,textures_.get(asset_dir_+"/icons/"+(physical_?(p.portal?"room":location_icon(snap_->physical.nodes[p.node].kind)):"building")+".png"),x-36,y-31,72,48);
        draw_text_gl(x-ImGui::CalcTextSize(p.label.c_str()).x/2,y+21,p.label);
    }
    for(int i=0;i<int(pos_.size());++i) {
        if(!pos_[i].valid || device_place_[i]>=0)continue;
        double x,y;to_screen(pos_[i].x,pos_[i].y,x,y);
        bool selected=i==selected_,hover=i==hover_;
        if(selected || hover){draw.color(selected?1:.5f,selected?.8f:.75f,.4f,.9f);draw.mesh(Primitive::LineLoop);draw.vertex(x-27,y-22);draw.vertex(x+27,y-22);draw.vertex(x+27,y+22);draw.vertex(x-27,y+22);draw.submit();}
        auto custom=scene_texture(physical_?snap_->devices[i].physical_icon:snap_->devices[i].logical_icon);
        if(snap_->devices[i].descriptor)custom=descriptor_texture(*snap_->devices[i].descriptor,snap_->devices[i].descriptor->icon);
        auto t=custom.id?custom:textures_.get(asset_dir_+"/icons/"+generic(net_->devices[i])+".png");
        image_quad(draw,t,x-24,y-18,48,32);
        const auto& name=net_->devices[i].name;double tw=ImGui::CalcTextSize(name.c_str()).x;
        draw.color(.04f,.065f,.095f,.88f);quad(draw,x-tw/2-3,y+19,tw+6,17);
        draw_text_gl(x-tw/2,y+21,name,selected?1:.83f,selected?.88f:.9f,selected?.5f:.97f);
    }
    if(physical_ && std::none_of(pos_.begin(),pos_.end(),[](auto& p){return p.valid;}) && places_.empty())draw_text_gl(260,150,"No saved devices or containers at this location.");
    for(const auto& note:snap_->notes) {
        bool here=!physical_ && (note.cluster.empty() || snap_->clusters.empty() || note.cluster==snap_->clusters[cluster_].id);
        if(physical_ && location_>=0)here=note.cluster==snap_->physical.nodes[location_].uuid;
        if(!here)continue;
        double x,y;to_screen(note.position.first,note.position.second,x,y);
        auto size=ImGui::CalcTextSize(note.text.c_str());draw.color(.05f,.075f,.1f,.85f);quad(draw,x-4,y-3,size.x+8,size.y+6);
        draw_text_gl(x,y,note.text,.95f,.84f,.57f);
    }
    if(project_ && editor_.tool==EditorState::Connect && editor_.source>=0 && editor_.source<int(pos_.size())) {
        double x,y;to_screen(pos_[editor_.source].x,pos_[editor_.source].y,x,y);
        draw.color(.65f,.9f,1,.8f);draw.mesh(Primitive::Lines);draw.vertex(x,y);draw.vertex(mouse_x_,mouse_y_);draw.submit();
    }
    draw_packets_gl();
    // OpenGL minimap with the same world-to-screen orientation as the scene.
    const double mx=240,my=90,mw=150,mh=85;draw.color(.035f,.05f,.075f,.88f);quad(draw,mx,my,mw,mh);
    double ms=std::min((mw-16)/std::max(1.0,fit_max_x_-fit_min_x_),(mh-16)/std::max(1.0,fit_max_y_-fit_min_y_));
    draw.point_size(3);draw.color(.38f,.76f,.95f);draw.mesh(Primitive::Points);
    for(auto& p:pos_)if(p.valid)draw.vertex(mx+8+(p.x-fit_min_x_)*ms,my+8+(p.y-fit_min_y_)*ms);
    for(auto& p:places_)draw.vertex(mx+8+(p.p.x-fit_min_x_)*ms,my+8+(p.p.y-fit_min_y_)*ms);
    draw.submit();draw.point_size(1);
    double left,top,right,bottom;to_world(225,78,left,top);to_world(vw-430,vh-190,right,bottom);
    auto mmx=[&](double x){return std::clamp(mx+8+(x-fit_min_x_)*ms,mx,mx+mw);};
    auto mmy=[&](double y){return std::clamp(my+8+(y-fit_min_y_)*ms,my,my+mh);};
    draw.color(.7f,.83f,1,.6f);draw.mesh(Primitive::LineLoop);
    draw.vertex(mmx(left),mmy(top));draw.vertex(mmx(right),mmy(top));draw.vertex(mmx(right),mmy(bottom));draw.vertex(mmx(left),mmy(bottom));draw.submit();
    // Compact two-line protocol and outcome legend, rendered in the scene.
    double lx=240,ly=vh-230;draw.color(.035f,.05f,.075f,.95f);quad(draw,lx-8,ly-6,std::max(0,vw-680),40);
    const char* names[]={"ARP","DHCP","DNS","ICMP","TCP/HTTP","UDP","Delivered","Dropped"};
    PacketColor colors[]={{1,.74f,.22f},{.77f,.5f,1},{.2f,.94f,.78f},{.2f,.8f,1},{.4f,.58f,1},{1,.5f,.77f},{.35f,1,.56f},{1,.3f,.34f}};
    for(int i=0;i<8;++i){auto c=colors[i];double x=lx+(i%4)*125,y=ly+(i/4)*17;draw.color(c.r,c.g,c.b);quad(draw,x,y+2,8,8);draw_text_gl(x+13,y,names[i],c.r,c.g,c.b);}
    glDisable(GL_SCISSOR_TEST);draw.texture(0);
}
}
