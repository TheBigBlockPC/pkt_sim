#include "pkt_project.h"
#include "../third_party/json.hpp"
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace pkt;
namespace fs=std::filesystem;
static void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class F>static void rejects(F f){try{f();}catch(const std::exception&){return;}throw std::runtime_error("invalid PLY accepted");}
static std::string read(const fs::path& path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static void write(const fs::path& path,const std::string& bytes){std::ofstream(path,std::ios::binary)<<bytes;}
static void integer(std::string& out,uint64_t value,int width,bool big){for(int i=0;i<width;++i)out+=char(value>>(8*(big?width-1-i:i)));}
static void floating(std::string& out,float value,bool big){uint32_t bits;std::memcpy(&bits,&value,4);integer(out,bits,4,big);}
static double area(const ModelPart& part){double sum=0;for(size_t i=0;i<part.vertices.size();i+=3){const auto& a=part.vertices[i].position;const auto& b=part.vertices[i+1].position;const auto& c=part.vertices[i+2].position;sum+=std::abs((b[0]-a[0])*(c[2]-a[2])-(b[2]-a[2])*(c[0]-a[0]))/2;}return sum;}
int main(int argc,char** argv){auto dir=fs::temp_directory_path()/"pkt-ply-import-regression";
    try {
        check(argc>2,"source and device paths required");fs::remove_all(dir);fs::create_directories(dir);
        const std::string header="ply\nformat ascii 1.0\ncomment arbitrary property order\nelement vertex 5\nproperty uchar blue\nproperty float y\nproperty float x\nproperty uchar red\nproperty float z\nproperty uchar green\nproperty float nx\nproperty float ny\nproperty float nz\nproperty float s\nproperty float t\nproperty list uchar short ignored\nelement edge 1\nproperty int vertex1\nproperty int vertex2\nelement face 1\nproperty uchar red\nproperty uchar green\nproperty uchar blue\nproperty list uchar int vertex_indices\nend_header\n";
        const std::string ascii=header+"0 0 0 255 0 0 0 0 1 0 0 2 -2 3\n0 0 2 0 0 255 0 0 1 1 0 0\n255 1 2 0 0 0 0 0 1 1 1 0\n0 .5 1 255 0 255 0 0 1 .5 .5 0\n255 1 0 255 0 0 0 0 1 0 1 0\n0 1\n255 128 0 5 0 1 2 3 4\n";
        write(dir/"concave.PLY",ascii);auto model=import_model3d_file((dir/"concave.PLY").string());check(model->parts.size()==1 && model->parts[0].vertices.size()==9 && std::abs(area(model->parts[0])-1.5)<1e-9,"PLY concave polygon/property ordering failed");
        check(model->size[0]==2 && model->size[2]==1 && model->parts[0].vertices[0].normal[1]<-.99,"PLY normals or coordinates failed");
        check(std::abs(model->parts[0].vertices[0].color[1]-128.f/255)<1e-6,"PLY face colors failed");
        auto decoded=decode_model3d(encode_model3d(*model));check(decoded->parts[0].vertices[0].color==model->parts[0].vertices[0].color,"PLY color persistence failed");
        for(bool big:{false,true}) {
            std::string binary=std::string("ply\r\nformat ")+(big?"binary_big_endian":"binary_little_endian")+" 1.0\r\nelement face 1\r\nproperty list uint8 int32 vertex_index\r\nelement vertex 3\r\nproperty float32 x\r\nproperty float32 y\r\nproperty float32 z\r\nproperty uint8 red\r\nproperty uint8 green\r\nproperty uint8 blue\r\nproperty uint8 alpha\r\nproperty float32 u\r\nproperty float32 v\r\nend_header\r\n";
            integer(binary,3,1,big);for(int i=0;i<3;++i)integer(binary,i,4,big);
            for(int i=0;i<3;++i){floating(binary,i==1?2:0,big);floating(binary,i==2?1:0,big);floating(binary,0,big);for(int c=0;c<3;++c)integer(binary,c==i?255:0,1,big);integer(binary,128,1,big);floating(binary,i==1?1:0,big);floating(binary,i==2?1:0,big);}
            auto source=dir/(big?"big.ply":"little.ply");write(source,binary);auto mesh=import_model3d_file(source.string());const auto& vertices=mesh->parts[0].vertices;
            check(vertices.size()==3 && mesh->size[0]==2 && mesh->size[2]==1 && vertices[1].color[1]==1 && vertices[2].uv[1]==0 && std::abs(vertices[0].color[3]-128.f/255)<1e-6,"binary PLY byte order/colors/UVs failed");
            binary.pop_back();write(dir/"bad.ply",binary);rejects([&]{import_model3d_file((dir/"bad.ply").string());});
        }
        const std::string textured="ply\nformat ascii 1.0\ncomment TextureFile texture.png\nelement vertex 3\nproperty float x\nproperty float y\nproperty float z\nelement face 1\nproperty list uchar int vertex_indices\nproperty list uchar float texcoord\nproperty int texnumber\nend_header\n0 0 0\n1 0 0\n0 1 0\n3 0 1 2 6 0 0 1 0 0 1 0\n";
        auto png=read(fs::path(argv[1])/"assets/textures/wood.png");write(dir/"texture.png",png);write(dir/"textured.ply",textured);auto mesh=import_model3d_file((dir/"textured.ply").string());check(mesh->parts[0].image==png && mesh->parts[0].vertices[1].uv[0]==1,"PLY face UV/texture import failed");
        const std::string plain="ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\nproperty float z\nelement face 1\nproperty list uchar int vertex_indices\nend_header\n0 0 0\n1 0 0\n0 1 0\n3 0 1 2\n";
        auto bad=[&](std::string text){write(dir/"bad.ply",text);rejects([&]{import_model3d_file((dir/"bad.ply").string());});};
        auto replace=[](std::string text,const std::string& a,const std::string& b){auto at=text.find(a);check(at!=text.npos,"invalid test replacement");text.replace(at,a.size(),b);return text;};
        bad(replace(plain,"3 0 1 2","3 0 1 9"));bad(replace(plain,"3 0 1 2","-1"));bad(replace(plain,"3 0 1 2","255"));bad(replace(plain,"vertex 3","vertex 1000001"));bad(replace(plain,"property float x","property float y"));bad(replace(plain,"0 0 0\n1","nan 0 0\n1"));bad(replace(plain,"ascii 1.0","ascii 2.0"));bad(replace(plain,"list uchar int","list float int"));bad(replace(plain,"element face 1","element face 0"));bad("ply\nformat ascii 1.0\n");
        bad(replace(textured,"TextureFile texture.png","TextureFile ../texture.png"));bad(replace(textured,"6 0 0 1 0 0 1 0","4 0 0 1 0 0"));
        NetworkProject project;auto device=project.add_device(DeviceTemplate::PC,100,100);auto sim_revision=project.simulation_revision();Transform3D t;
        auto id=project.import_scene_model("native:lab",t,(dir/"concave.PLY").string());project.import_device_model(device,(dir/"textured.ply").string());project.import_model_texture(id,-1,0,(dir/"texture.png").string());
        project.undo();check(project.physical_scene().cubes[0].textures.empty(),"PLY material undo failed");project.redo();check(project.physical_scene().cubes[0].textures.size()==1 && project.simulation_revision()==sim_revision,"PLY redo reset simulation");
        project.save((dir/"models.ptre").string());fs::remove(dir/"concave.PLY");fs::remove(dir/"textured.ply");fs::remove(dir/"texture.png");NetworkProject restored;restored.open((dir/"models.ptre").string());check(restored.device_model(device)->parts[0].image==png && restored.scene_model(restored.physical_scene().cubes[0])->parts[0].vertices[0].color==model->parts[0].vertices[0].color,"PLY project portability failed");
        auto files=decode_zip(read(fs::path(argv[2])/"cisco-2960-24tt-l.ptdev"));auto hardware=nlohmann::json::parse(files.at("hardware.json"));hardware["physical"]["model"]="assets/body.ply";files["hardware.json"]=hardware.dump();files["assets/body.ply"]=textured;files["assets/texture.png"]=png;
        auto package=encode_zip(files);auto descriptor=decode_device_descriptor({package.begin(),package.end()});check(descriptor->model3d && descriptor->model3d->parts[0].image==png,"packaged PLY model failed");
        NetworkProject packaged;auto d=packaged.add_device(descriptor,100,100);packaged.save((dir/"device.ptre").string());restored.open((dir/"device.ptre").string());check(restored.device_model(d)->parts[0].image==png,"packaged PLY model portability failed");
        fs::remove_all(dir);std::cout<<"PLY import regression OK\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';fs::remove_all(dir);return 1;}
}
