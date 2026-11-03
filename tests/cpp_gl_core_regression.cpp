#include "pkt_renderer.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

using namespace pkt;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static std::array<unsigned char,4> pixel(int x=128,int y=128) {
    std::array<unsigned char,4> rgba{};glReadPixels(x,y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());return rgba;
}
static void clear(){glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);}
static void quad(SceneDraw& draw,double z=-2,double half=.6) {
    draw.mesh(Primitive::Quads);
    draw.vertex(-half,-half,z);draw.vertex(half,-half,z);draw.vertex(half,half,z);draw.vertex(-half,half,z);draw.submit();
}
static void same(const std::array<unsigned char,4>& a,const std::array<unsigned char,4>& b,const char* why) {
    for(int c=0;c<4;++c)check(std::abs(int(a[c])-b[c])<=2,why);
}
int main() {
    try {
        PktRenderer renderer;check(renderer.init("OpenGL Core regression",1280,720),"renderer initialization failed");
        GLint major=0,minor=0,profile=0,flags=0;
        glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);
        glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);glGetIntegerv(GL_CONTEXT_FLAGS,&flags);
        check(major>3 || (major==3 && minor>=3),"context is older than OpenGL 3.3");
        check(profile&GL_CONTEXT_CORE_PROFILE_BIT,"context is not Core");
        check(flags&GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT,"context is not forward compatible");
        check(std::strcmp(ImGui::GetIO().BackendRendererName,"imgui_impl_opengl3")==0,"incorrect ImGui backend");
        std::printf("OpenGL %s, GLSL %s\n",glGetString(GL_VERSION),glGetString(GL_SHADING_LANGUAGE_VERSION));
        SceneDraw draw;check(draw.init(),"scene shader initialization failed");
        glViewport(0,0,256,256);glDisable(GL_BLEND);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glDisable(GL_SCISSOR_TEST);
        auto projection=Mat4::ortho(-1,1,-1,1,.1,10);
        auto start=[&](bool lit) {clear();draw.start(projection);draw.lighting(lit);draw.color(.4f,.5f,.6f);};

        start(false);quad(draw);auto flat=pixel();
        same(flat,{102,128,153,255},"unlit scene colors changed");
        start(false);draw.normal(0,0,-1);quad(draw);same(flat,pixel(),"unlit map responds to lighting");
        start(true);draw.normal(0,0,1);quad(draw);auto front=pixel();
        start(true);draw.normal(0,0,-1);quad(draw);auto back=pixel();
        check(front[0]>back[0]+50 && front[1]>back[1]+50,"directional shader lighting does not respond to normals");
        check(back[0]>25 && back[1]>35 && back[2]>55,"ambient illumination was lost");

        // Compare a rotated, nonuniformly scaled mesh with explicitly transformed
        // normals. A plain model matrix (rather than inverse-transpose) fails.
        start(true);draw.push_model();draw.translate(0,0,-2);draw.rotate(35,0,1,0);draw.scale(2,1,.5);
        draw.normal(1,0,1);quad(draw,0,.25);auto scaled=pixel();draw.pop_model();
        start(true);auto n=rotate3({.5,0,2},{0,35,0});draw.normal(n.x,n.y,n.z);quad(draw);
        same(scaled,pixel(),"normal matrix does not handle rotation and nonuniform scale");

        start(true);draw.normal(1,0,1);quad(draw);auto world_light=pixel();
        clear();draw.start(projection,Mat4{{0,1,0,0, -1,0,0,0, 0,0,1,0, 0,0,0,1}});
        draw.lighting(true);draw.color(.4f,.5f,.6f);draw.normal(1,0,1);quad(draw);
        same(world_light,pixel(),"directional light moves with the camera");

        GLuint texture=0;glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_2D,texture);
        const unsigned char texel[]={64,128,192,255};
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,texel);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        start(false);draw.color(1,1,1);draw.texture(texture);quad(draw);
        same(pixel(),{64,128,192,255},"unlit texture sampling changed");glDeleteTextures(1,&texture);

        // Wide strokes are screen-space triangles, valid even on macOS's
        // forward-compatible context where native wide lines are unavailable.
        clear();draw.start(Mat4::ortho(-1,1,-1,1,-1,1));draw.color(0,0,1);draw.line_width(6);
        draw.mesh(Primitive::Lines);draw.vertex(-.75,0);draw.vertex(.75,0);draw.submit();
        check(pixel(128,126)[2]>240 && pixel(128,130)[2]>240 && pixel(128,123)[2]==0,"wide line has incorrect pixel coverage");
        clear();draw.start(Mat4::frustum(-.1,.1,-.1,.1,.1,10));draw.color(0,1,0);draw.line_width(6);
        draw.mesh(Primitive::Lines);draw.vertex(-.5,0,1);draw.vertex(.5,0,-2);draw.submit();
        check(pixel(128,128)[1]>240 && pixel(128,120)[1]==0,"line crossing the near plane was clipped incorrectly");
        clear();draw.start(Mat4::ortho(-1,1,-1,1,-1,1));draw.color(1,0,0);draw.point_size(6);
        draw.mesh(Primitive::Points);draw.vertex(0,0);draw.submit();
        check(pixel(126,126)[0]>240 && pixel(123,123)[0]==0,"point marker has incorrect pixel coverage");
        draw.finish();draw.shutdown();check(draw.init(),"scene renderer cannot recreate GPU resources");
        start(false);quad(draw);same(flat,pixel(),"recreated shaders render differently");draw.finish();draw.shutdown();
        check(glGetError()==GL_NO_ERROR,"OpenGL error in core mesh or lighting renderer");
        renderer.shutdown();renderer.shutdown();
        check(renderer.init("Recreated OpenGL Core renderer",1280,720),"renderer cannot recreate its context");
        NetworkProject project;Simulator sim(project.snapshot());renderer.set_scene(sim.net(),project.snapshot());renderer.frame(sim,0);
        check(glGetError()==GL_NO_ERROR,"OpenGL error after context recreation and ImGui rendering");renderer.shutdown();
        std::puts("PASS OpenGL Core context, GLSL lighting, normal transforms, textures, wide strokes, near clipping and resource recreation");
    }catch(const std::exception& error){std::fprintf(stderr,"FAIL: %s\n",error.what());return 1;}
}
