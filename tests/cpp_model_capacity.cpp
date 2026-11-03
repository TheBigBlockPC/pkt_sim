#include "pkt_project.h"
#include "../third_party/json.hpp"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace pkt;
using Json=nlohmann::json;
namespace fs=std::filesystem;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static void write(const fs::path& path,const std::string& bytes){std::ofstream out(path,std::ios::binary);out.write(bytes.data(),std::streamsize(bytes.size()));check(bool(out),"fixture write failed");}
static std::string read(const fs::path& path){std::ifstream in(path,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
static void u32(std::string& out,uint32_t n){for(int i=0;i<4;++i)out+=char(n>>(8*i));}
static void real(std::string& out,float value){uint32_t n;std::memcpy(&n,&value,4);u32(out,n);}
static std::string glb(size_t count,bool padding=false){
    std::string bin;for(const auto& p:std::vector<std::array<float,3>>{{.1234567f,.2345678f,.3456789f},{1.2345678f,.4567891f,.5678912f},{.3456789f,1.5678912f,.7891234f}})for(float v:p)real(bin,v);
    auto indices=bin.size();for(size_t i=0;i<count;++i)bin+=char(i%3);
    if(padding)bin.resize(65*1024*1024,'\0');
    Json j={{"asset",{{"version","2.0"}}},{"buffers",{{{"byteLength",bin.size()}}}},{"scene",0},{"scenes",{{{"nodes",{0}}}}},{"nodes",{{{"mesh",0}}}},
        {"bufferViews",{{{"buffer",0},{"byteLength",36}},{{"buffer",0},{"byteOffset",indices},{"byteLength",count}}}},
        {"accessors",{{{"bufferView",0},{"componentType",5126},{"count",3},{"type","VEC3"}},{{"bufferView",1},{"componentType",5121},{"count",count},{"type","SCALAR"}}}},
        {"meshes",{{{"primitives",{{{"attributes",{{"POSITION",0}}},{"indices",1}}}}}}}};
    auto json=j.dump();while(json.size()%4)json+=' ';while(bin.size()%4)bin+='\0';std::string out;u32(out,0x46546c67);u32(out,2);u32(out,28+json.size()+bin.size());u32(out,json.size());u32(out,0x4e4f534a);out+=json;u32(out,bin.size());u32(out,0x004e4942);return out+bin;
}
int main(){auto dir=fs::temp_directory_path()/"pkt-model-capacity";
    try {
        fs::remove_all(dir);fs::create_directories(dir);constexpr size_t expanded=1000002,faces=expanded/3;
        // A large source file is valid even when most of its BIN chunk is unused.
        write(dir/"padded.glb",glb(3,true));auto padded=import_model3d_file((dir/"padded.glb").string());check(padded->parts[0].vertices.size()==3,"source data above 64 MiB rejected");fs::remove(dir/"padded.glb");
        write(dir/"large.glb",glb(expanded));NetworkProject project;Transform3D transform;
        auto id=project.import_scene_model("native:lab",transform,(dir/"large.glb").string());auto model=project.scene_model(project.physical_scene().cubes[0]);
        check(model->parts[0].vertices.size()==expanded,"GLB rendered vertex cap remains");auto encoded=encode_model3d(*model);
        {auto files=decode_zip(encoded,std::numeric_limits<size_t>::max());check(files.at("mesh.json").size()>64*1024*1024,"fixture did not cross the saved-model byte cap");}
        auto restored=decode_model3d(encoded);check(restored->parts[0].vertices.size()==expanded,"large model decode rejected");restored.reset();encoded.clear();
        project.save((dir/"large.ptre").string());fs::remove(dir/"large.glb");NetworkProject copy;copy.open((dir/"large.ptre").string());check(copy.scene_model(copy.physical_scene().cubes[0])->parts[0].vertices.size()==expanded,"large PTRE model roundtrip failed");
        project.remove_scene_cube(id);project.create();copy.create();model.reset();
        std::string obj="v 0 0 0\nv 1 0 0\nv 0 1 0\n";for(size_t i=0;i<faces;++i)obj+="f 1 2 3\n";
        write(dir/"large.obj",obj);{auto mesh=import_model3d_file((dir/"large.obj").string());check(mesh->parts[0].vertices.size()==expanded,"OBJ triangle cap remains");}
        std::string ply="ply\nformat binary_little_endian 1.0\nelement vertex 3\nproperty float x\nproperty float y\nproperty float z\nelement face "+std::to_string(faces)+"\nproperty list uchar int vertex_indices\nend_header\n";
        for(auto p:std::vector<std::array<float,3>>{{0,0,0},{1,0,0},{0,1,0}})for(float v:p)real(ply,v);
        for(size_t i=0;i<faces;++i){ply+=char(3);u32(ply,0);u32(ply,1);u32(ply,2);}
        write(dir/"large.ply",ply);{auto mesh=import_model3d_file((dir/"large.ply").string());check(mesh->parts[0].vertices.size()==expanded,"PLY triangle cap remains");}
        // High source indices must be compared with actual vertex count.
        constexpr size_t source_vertices=1000003;ply="ply\nformat binary_little_endian 1.0\nelement vertex "+std::to_string(source_vertices)+"\nproperty float x\nproperty float y\nproperty float z\nelement face 1\nproperty list uchar int vertex_indices\nend_header\n";
        for(size_t i=0;i<source_vertices;++i){real(ply,float(i%3));real(ply,float(i%2));real(ply,0);}ply+=char(3);u32(ply,1000000);u32(ply,1000001);u32(ply,1000002);
        write(dir/"indices.ply",ply);{auto mesh=import_model3d_file((dir/"indices.ply").string());check(mesh->parts[0].vertices.size()==3,"PLY source vertex/index cap remains");}
        obj="v 0 0 0\nv 1 0 0\nv 0 1 0\n";for(int i=0;i<4097;++i)obj+="g part-"+std::to_string(i)+"\nf 1 2 3\n";write(dir/"parts.obj",obj);
        auto parts=project.import_scene_model("native:lab",transform,(dir/"parts.obj").string());project.set_model_texture(parts,-1,4096,"wood");project.save((dir/"parts.ptre").string());copy.open((dir/"parts.ptre").string());
        check(copy.scene_model(copy.physical_scene().cubes[0])->parts.size()==4097 && copy.physical_scene().cubes[0].textures.at(4096)=="wood","part count/index cap remains on reopen");
        // ZIP callers can choose an explicit byte budget without a hidden 512 MiB clamp.
        auto small=encode_zip({{"data",std::string(4096,'x')}},std::numeric_limits<size_t>::max());check(decode_zip(small,std::numeric_limits<size_t>::max()).at("data").size()==4096,"unbounded ZIP roundtrip failed");
        bool rejected=false;try{decode_zip(small,256);}catch(const std::exception&){rejected=true;}check(rejected,"explicit ZIP caller budget was ignored");
        fs::remove_all(dir);std::cout<<"large model capacity regression OK\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';fs::remove_all(dir);return 1;}
}
