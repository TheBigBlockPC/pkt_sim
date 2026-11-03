#include "pkt_renderer.h"
#include <GLFW/glfw3.h>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <unistd.h>
using namespace pkt;
namespace fs=std::filesystem;
using Json=nlohmann::json;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static PFNGLBUFFERDATAPROC original_upload;
static PFNGLDELETEBUFFERSPROC original_delete;
static size_t geometry_uploads=0,deleted_geometry=0;
static std::set<GLuint> geometry_buffers;
static void APIENTRY upload(GLenum target,GLsizeiptr size,const void* data,GLenum usage){
    original_upload(target,size,data,usage);
    if(target==GL_ARRAY_BUFFER && size>1000000){++geometry_uploads;GLint id=0;glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&id);geometry_buffers.insert(GLuint(id));check(usage==GL_STATIC_DRAW,"imported model used a streaming GPU buffer");}
}
static void APIENTRY remove_buffers(GLsizei n,const GLuint* ids){for(int i=0;i<n;++i)if(geometry_buffers.erase(ids[i]))++deleted_geometry;original_delete(n,ids);}
static void frames(PktRenderer& r,Simulator& sim,int count=2){while(count--){r.frame(sim,0);r.swap();}}
static std::array<uint8_t,4> pixel(PktRenderer& r,Simulator& sim,const std::string& id){r.frame(sim,0);double x,y;check(r.cube_screen_pos(id,x,y),"model not projected");std::array<uint8_t,4> out{};glReadPixels(int(x),949-int(y),1,1,GL_RGBA,GL_UNSIGNED_BYTE,out.data());r.swap();return out;}
static bool similar(const std::array<uint8_t,4>& a,const std::array<uint8_t,4>& b){for(int i=0;i<3;++i)if(std::abs(int(a[i])-b[i])>3)return false;return true;}
static void u32(std::string& out,uint32_t n){for(int i=0;i<4;++i)out+=char(n>>(i*8));}
static void real(std::string& out,float v){uint32_t n;std::memcpy(&n,&v,4);u32(out,n);}
static std::string read(const fs::path& path){std::ifstream in(path,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
static std::string fixture(const std::string& image){constexpr int side=128;std::string bin;for(int y=0;y<side;++y)for(int x=0;x<side;++x){float u=float(x)/(side-1),v=float(y)/(side-1);for(float f:{u*2-1,v*2-1,0.f,u,v})real(bin,f);}size_t indices=bin.size(),count=6*(side-1)*(side-1);for(int y=0;y<side-1;++y)for(int x=0;x<side-1;++x){uint32_t a=y*side+x,b=a+1,c=a+side,d=c+1;for(auto i:{a,b,d,a,d,c})u32(bin,i);}size_t image_at=bin.size();bin+=image;
    Json j={{"asset",{{"version","2.0"}}},{"buffers",{{{"byteLength",bin.size()}}}},{"scene",0},{"scenes",{{{"nodes",{0}}}}},{"nodes",{{{"mesh",0}}}},
        {"bufferViews",{{{"buffer",0},{"byteLength",indices},{"byteStride",20}},{{"buffer",0},{"byteOffset",indices},{"byteLength",count*4}},{{"buffer",0},{"byteOffset",image_at},{"byteLength",image.size()}}}},
        {"accessors",{{{"bufferView",0},{"componentType",5126},{"count",side*side},{"type","VEC3"}},{{"bufferView",0},{"byteOffset",12},{"componentType",5126},{"count",side*side},{"type","VEC2"}},{{"bufferView",1},{"componentType",5125},{"count",count},{"type","SCALAR"}}}},
        {"textures",{{{"source",0}}}},{"images",{{{"bufferView",2},{"mimeType","image/png"}}}},{"materials",{{{"doubleSided",true},{"pbrMetallicRoughness",{{"baseColorTexture",{{"index",0}}}}}}}},
        {"meshes",{{{"primitives",{{{"attributes",{{"POSITION",0},{"TEXCOORD_0",1}}},{"indices",2},{"material",0}}}}}}}};
    auto json=j.dump();while(json.size()%4)json+=' ';while(bin.size()%4)bin+='\0';std::string out;u32(out,0x46546c67);u32(out,2);u32(out,28+json.size()+bin.size());u32(out,json.size());u32(out,0x4e4f534a);out+=json;u32(out,bin.size());u32(out,0x004e4942);return out+bin;
}
int main(int argc,char** argv){char pattern[]="/tmp/pkt-model-gpu-XXXXXX";auto directory=mkdtemp(pattern);try{
    check(directory && argc>1,"missing temporary directory/source path");fs::path dir=directory;
    auto source=dir/"mesh.glb";{std::ofstream out(source,std::ios::binary);out<<fixture(read(fs::path(argv[1])/"assets/textures/wood.png"));}
    NetworkProject project;Transform3D t;auto id=project.import_scene_model("native:lab",t,source.string());auto other=project.add_scene_cube("native:lab",t);auto second=project.physical_scene().cubes[1];second.model=project.physical_scene().cubes[0].model;second.transform.position={3,0,1};project.update_scene_cube(second);
    Simulator sim(project.snapshot());PktRenderer r;check(r.init("Model GPU cache regression",1600,950),"GL init failed");glfwSwapInterval(0);r.set_scene(sim.net(),project.snapshot());r.set_project(project);r.set_mode(PktRenderer::Mode::Paused);r.set_3d_view(true);
    original_upload=glBufferData;original_delete=glDeleteBuffers;glBufferData=upload;glDeleteBuffers=remove_buffers;
    frames(r,sim,3);check(geometry_uploads==1 && geometry_buffers.size()==1,"shared model instances did not reuse a resident GPU mesh");auto original=pixel(r,sim,id);
    auto cube=project.physical_scene().cubes[0];cube.transform.rotation[2]=15;project.update_scene_cube(cube);frames(r,sim);project.undo();frames(r,sim);check(geometry_uploads==1,"transform/undo rebuilt immutable geometry");
    Camera3D camera;camera.eye={4,-7,4};camera.yaw=2.03;camera.pitch=-.4;r.debug_camera3d(camera);frames(r,sim);r.fit_scene();frames(r,sim);check(geometry_uploads==1,"camera movement reuploaded geometry");
    project.set_model_texture(id,-1,0,"metal");frames(r,sim);auto changed=pixel(r,sim,id);check(!similar(changed,original),"cached mesh material override did not change pixels");project.undo();frames(r,sim);check(similar(pixel(r,sim,id),original),"original texture was lost on undo");check(geometry_uploads==1,"material changes rebuilt GPU geometry");
    project.import_background(true,"native:lab",(fs::path(argv[1])/"assets/textures/concrete.png").string());frames(r,sim);check(similar(pixel(r,sim,id),original),"asset reload left a stale original texture handle");check(geometry_uploads==1,"background asset reload rebuilt geometry");
    r.set_physical_view(false);frames(r,sim);r.set_3d_view(true);frames(r,sim);check(geometry_uploads==1,"view switches rebuilt GPU geometry");
    project.create();frames(r,sim);check(geometry_buffers.empty() && deleted_geometry==1,"expired model GPU buffers were not freed");
    auto replacement=project.import_scene_model("native:lab",t,source.string());frames(r,sim);r.set_3d_view(true);frames(r,sim);check(geometry_uploads==2,"new model used stale cached geometry");
    r.shutdown();check(geometry_buffers.empty() && deleted_geometry==2,"GPU meshes survived renderer shutdown");glBufferData=original_upload;glDeleteBuffers=original_delete;
    check(r.init("Recreated model GPU context",1600,950),"GL context recreation failed");glfwSwapInterval(0);r.set_scene(sim.net(),project.snapshot());r.set_project(project);r.set_3d_view(true);frames(r,sim);check(glGetError()==GL_NO_ERROR,"cached mesh used old context buffers");r.shutdown();fs::remove_all(dir);std::cout<<"resident model GPU cache regression OK\n";return 0;
}catch(const std::exception& e){if(original_upload)glBufferData=original_upload;if(original_delete)glDeleteBuffers=original_delete;std::cerr<<e.what()<<'\n';if(directory)fs::remove_all(directory);return 1;}}
