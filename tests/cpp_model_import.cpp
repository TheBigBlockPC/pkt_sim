#include "pkt_project.h"
#include "../third_party/json.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <cmath>
#include <cstring>
using namespace pkt;
namespace fs=std::filesystem;
using Json=nlohmann::json;
static void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class F>void rejects(F f){try{f();}catch(const std::exception&){return;}throw std::runtime_error("invalid input accepted");}
static std::string read(const fs::path& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static void write(const fs::path& p,const std::string& s){std::ofstream(p,std::ios::binary)<<s;}
static void append(std::string& s,uint32_t v){for(int i=0;i<4;++i)s+=char(v>>(i*8));}
static std::string glb(Json j,std::string bin){j["buffers"]={{{"byteLength",bin.size()}}};auto json=j.dump();while(json.size()%4)json+=' ';while(bin.size()%4)bin+='\0';std::string out;append(out,0x46546c67);append(out,2);append(out,28+json.size()+bin.size());append(out,json.size());append(out,0x4e4f534a);out+=json;append(out,bin.size());append(out,0x004e4942);out+=bin;return out;}
int main(int argc,char** argv){fs::path dir=fs::temp_directory_path()/"pkt-model-import-regression";
    try{check(argc>2,"source and device asset paths required");fs::remove_all(dir);fs::create_directories(dir);
        auto png=read(fs::path(argv[1])/"assets/textures/wood.png");write(dir/"part.png",png);
        const std::string obj="mtllib parts.mtl\nv 0 0 0\nv 2 0 0\nv 2 1 0\nv 1 .5 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt .5 .5\nvt 0 1\ng case\nusemtl wood\nf -5/1 -4/2 -3/3 -2/4 -1/5\ng cover\nusemtl blue\nf 1/1 2/2 4/4\n";
        write(dir/"parts.mtl","newmtl wood\nKd 1 1 1\nmap_Kd part.png # diffuse image\nnewmtl blue\nKd 0 0 1\n");write(dir/"desk.obj",obj);
        auto model=import_model3d_file((dir/"desk.obj").string());check(model->parts.size()==2 && model->parts[0].vertices.size()==9,"OBJ groups/concave faces failed");check(model->parts[0].image==png && model->parts[1].color[2]==1,"OBJ materials lost");check(model->size[0]==2 && model->size[2]==1,"OBJ coordinates incorrect");
        auto canonical=decode_model3d(encode_model3d(*model));check(canonical->parts[0].image==png && canonical->parts[1].vertices.size()==3,"internal mesh roundtrip failed");
        // Interleaved GLB positions + UVs, embedded image, indexed mesh, nested mirrored TRS.
        std::string bin;for(auto v:std::vector<std::array<float,5>>{{0,0,0,0,0},{1,0,0,1,0},{0,1,0,0,1}})for(float f:v){uint32_t raw;std::memcpy(&raw,&f,4);append(bin,raw);}bin+=std::string("\0\0\1\0\2\0",6);while(bin.size()%4)bin+='\0';auto image_at=bin.size();bin+=png;
        Json j={{"asset",{{"version","2.0"}}},{"scene",0},{"scenes",{{{"nodes",{0}}}}},{"nodes",{{{"translation",{2,3,4}},{"children",{1}}},{{"mesh",0},{"scale",{-2,1,1}}}}},
            {"bufferViews",{{{"buffer",0},{"byteOffset",0},{"byteLength",60},{"byteStride",20}},{{"buffer",0},{"byteOffset",60},{"byteLength",6}},{{"buffer",0},{"byteOffset",image_at},{"byteLength",png.size()}}}},
            {"accessors",{{{"bufferView",0},{"componentType",5126},{"count",3},{"type","VEC3"}},{{"bufferView",0},{"byteOffset",12},{"componentType",5126},{"count",3},{"type","VEC2"}},{{"bufferView",1},{"componentType",5123},{"count",3},{"type","SCALAR"}}}},
            {"images",{{{"bufferView",2},{"mimeType","image/png"}}}},{"textures",{{{"source",0}}}},
            {"materials",{{{"name","shell"},{"doubleSided",true},{"pbrMetallicRoughness",{{"baseColorTexture",{{"index",0}}},{"baseColorFactor",{.5,.7,1.,1.}}}}}}},
            {"meshes",{{{"name","Body"},{"primitives",{{{"attributes",{{"POSITION",0},{"TEXCOORD_0",1}}},{"indices",2},{"material",0}}}}}}}};
        write(dir/"desk.glb",glb(j,bin));auto binary=import_model3d_file((dir/"desk.glb").string());check(binary->parts.size()==1 && binary->parts[0].image==png && binary->size[0]==2 && binary->size[2]==1,"GLB geometry/materials failed");
        auto& v=binary->parts[0].vertices;check(v[0].normal[1]<-.99,"GLB mirrored winding/normal conversion failed");
        auto invalid=j;invalid["accessors"][0]["count"]=900000;write(dir/"bad.glb",glb(invalid,bin));rejects([&]{import_model3d_file((dir/"bad.glb").string());});
        invalid=j;invalid["nodes"][1]["children"]={0};write(dir/"bad.glb",glb(invalid,bin));rejects([&]{import_model3d_file((dir/"bad.glb").string());});
        invalid=j;invalid["extensionsRequired"]={"KHR_draco_mesh_compression"};write(dir/"bad.glb",glb(invalid,bin));rejects([&]{import_model3d_file((dir/"bad.glb").string());});
        rejects([&]{model_dependency("model.obj","../escape.png");});rejects([&]{model_dependency("model.obj","https://host/file.png");});
        write(dir/"bad.obj","mtllib missing.mtl\nv 0 0 0\n");rejects([&]{import_model3d_file((dir/"bad.obj").string());});write(dir/"bad.obj","v 0 0 0\nf 1 2 3\n");rejects([&]{import_model3d_file((dir/"bad.obj").string());});
        NetworkProject project;int pc=project.add_device(DeviceTemplate::PC,100,100);auto simulation_revision=project.simulation_revision();Transform3D t;t.position={4,-2,0};auto id=project.import_scene_model("native:lab",t,(dir/"desk.obj").string());
        project.import_device_model(pc,(dir/"desk.glb").string());project.import_model_texture(id,-1,1,(dir/"part.png").string());project.import_model_texture("",pc,0,(dir/"part.png").string());
        auto texture=project.physical_scene().cubes[0].textures.at(1);project.undo();check(project.device_model_binding(pc).textures.empty(),"material undo failed");project.redo();check(project.device_model_binding(pc).textures.size()==1,"material redo failed");
        check(project.simulation_revision()==simulation_revision,"model edit reset simulation");auto before=project.revision();rejects([&]{project.import_model_texture(id,-1,9,(dir/"part.png").string());});check(project.revision()==before,"invalid edit changed project");
        rejects([&]{project.save((dir/"lossy.netsim").string());});project.save((dir/"scene.ptre").string());fs::remove(dir/"desk.obj");fs::remove(dir/"desk.glb");fs::remove(dir/"parts.mtl");fs::remove(dir/"part.png");
        NetworkProject reopened;reopened.open((dir/"scene.ptre").string());check(reopened.scene_model(reopened.physical_scene().cubes[0])->parts.size()==2 && reopened.device_model(pc)->parts[0].image==png && reopened.physical_scene().textures.at(texture)==png,"portable project roundtrip failed");
        auto files=decode_zip(read(dir/"scene.ptre"));auto key=reopened.physical_scene().cubes[0].model;files.erase(key);write(dir/"broken.ptre",encode_zip(files));before=reopened.revision();rejects([&]{reopened.open((dir/"broken.ptre").string());});check(reopened.revision()==before,"failed open changed project");
        // Packaged device models load only from archive entries, then travel with instances.
        auto package=decode_zip(read(fs::path(argv[2])/"cisco-2960-24tt-l.ptdev"));auto hardware=Json::parse(package.at("hardware.json"));hardware["physical"]["model"]="assets/body.obj";package["hardware.json"]=hardware.dump();package["assets/body.obj"]="v 0 0 0\nv 1 0 0\nv 0 1 1\nf 1 2 3\n";
        auto bytes=encode_zip(package);auto descriptor=decode_device_descriptor({bytes.begin(),bytes.end()});check(descriptor->model3d && descriptor->model3d->parts.size()==1,"packaged device model not loaded");
        NetworkProject packaged;int d=packaged.add_device(descriptor,100,100);packaged.set_model_texture("",d,0,"wood");packaged.save((dir/"device.ptre").string());NetworkProject copy;copy.open((dir/"device.ptre").string());check(copy.device_model(d) && copy.snapshot().devices[d].descriptor && copy.device_model_binding(d).textures.at(0)=="wood","device model depends on catalog");
        package.erase("assets/body.obj");bytes=encode_zip(package);rejects([&]{decode_device_descriptor({bytes.begin(),bytes.end()});});
        hardware["physical"]["model"]="assets/body.glb";package["hardware.json"]=hardware.dump();package["assets/body.glb"]=glb(j,bin);bytes=encode_zip(package);
        auto glb_descriptor=decode_device_descriptor({bytes.begin(),bytes.end()});check(glb_descriptor->model3d && glb_descriptor->model3d->parts[0].image==png,"packaged GLB body failed");
        fs::remove_all(dir);std::cout<<"model import regression OK\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';fs::remove_all(dir);return 1;}
}
