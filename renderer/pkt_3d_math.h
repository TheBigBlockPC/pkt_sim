#pragma once
#include "pkt_scene_data.h"
#include <algorithm>
#include <cmath>
#include <limits>
namespace pkt {
struct Vec3 {
    double x=0,y=0,z=0;
    Vec3 operator+(Vec3 b)const{return {x+b.x,y+b.y,z+b.z};}
    Vec3 operator-(Vec3 b)const{return {x-b.x,y-b.y,z-b.z};}
    Vec3 operator*(double s)const{return {x*s,y*s,z*s};}
};
inline Vec3 vec(const std::array<double,3>& a){return {a[0],a[1],a[2]};}
inline double dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec3 cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline Vec3 unit(Vec3 a){return a*(1/std::max(1e-12,std::sqrt(dot(a,a))));}
inline double length(Vec3 a){return std::sqrt(dot(a,a));}
inline bool ray_plane(Vec3 eye,Vec3 ray,Vec3 pivot,Vec3 normal,Vec3& hit) {
    double denominator=dot(ray,normal);if(std::abs(denominator)<1e-6)return false;
    double t=dot(pivot-eye,normal)/denominator;if(t<=0)return false;
    hit=eye+ray*t;return true;
}
inline bool ray_axis_parameter(Vec3 eye,Vec3 ray,Vec3 pivot,Vec3 axis,double& parameter) {
    double c=dot(ray,axis),denominator=1-c*c;if(denominator<.0001)return false;
    auto offset=eye-pivot;parameter=(dot(axis,offset)-c*dot(ray,offset))/denominator;return std::isfinite(parameter);
}
inline Vec3 path_point(const std::vector<Vec3>& points,double t) {
    if(points.empty())return {};
    double total=0;for(size_t i=1;i<points.size();++i)total+=length(points[i]-points[i-1]);
    double remaining=std::clamp(t,0.,1.)*total;
    for(size_t i=1;i<points.size();++i){double distance=length(points[i]-points[i-1]);if(distance>1e-10 && remaining<=distance)return points[i-1]+(points[i]-points[i-1])*(remaining/distance);remaining-=distance;}
    return points.back();
}
inline Vec3 rotate3(Vec3 p,const std::array<double,3>& degrees,bool inverse=false) {
    for(int k=0;k<3;++k){int i=inverse?2-k:k;double a=degrees[i]*.0174532925199433*(inverse?-1:1),c=std::cos(a),s=std::sin(a);
        if(i==0)p={p.x,c*p.y-s*p.z,s*p.y+c*p.z};
        if(i==1)p={c*p.x+s*p.z,p.y,-s*p.x+c*p.z};
        if(i==2)p={c*p.x-s*p.y,s*p.x+c*p.y,p.z};}
    return p;
}
struct Camera3D {
    Vec3 eye{5,-9,7};double yaw=1.57079632679,pitch=-.55,speed=4;
    Vec3 forward()const{return {std::cos(pitch)*std::cos(yaw),std::cos(pitch)*std::sin(yaw),std::sin(pitch)};}
    Vec3 right()const{return unit(cross(forward(),{0,0,1}));}
    Vec3 up()const{return cross(right(),forward());}
    Vec3 ray(double x,double y,double left,double top,double width,double height)const {
        double k=std::tan(.5235987756);return unit(forward()+right()*((2*(x-left)/width-1)*k*width/height)+up()*((1-2*(y-top)/height)*k));
    }
    bool project(Vec3 p,double left,double top,double width,double height,double& x,double& y)const {
        auto v=p-eye;double z=dot(v,forward());if(z<=.03)return false;double k=std::tan(.5235987756);
        x=left+width*.5+dot(v,right())/z/k*height*.5;y=top+height*.5-dot(v,up())/z/k*height*.5;return true;
    }
};
// Exact ray/rotated-box intersection; same Euler order as the mesh transform.
inline double ray_box(Vec3 origin,Vec3 direction,const Transform3D& t,Vec3 size) {
    auto o=rotate3(origin-vec(t.position),t.rotation,true),d=rotate3(direction,t.rotation,true);
    double ov[]={o.x/t.scale[0],o.y/t.scale[1],o.z/t.scale[2]},dv[]={d.x/t.scale[0],d.y/t.scale[1],d.z/t.scale[2]},sz[]={size.x,size.y,size.z};
    double lo=0,hi=std::numeric_limits<double>::infinity();
    for(int i=0;i<3;++i){if(std::abs(dv[i])<1e-12){if(std::abs(ov[i])>sz[i]/2)return -1;continue;}
        double a=(-sz[i]/2-ov[i])/dv[i],b=(sz[i]/2-ov[i])/dv[i];if(a>b)std::swap(a,b);lo=std::max(lo,a);hi=std::min(hi,b);if(lo>hi)return -1;}
    return lo;
}
}
