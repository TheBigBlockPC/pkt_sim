#include "pkt_model3d.h"
#include "../third_party/json.hpp"
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace pkt;
using Json=nlohmann::json;
static void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
static void u32(std::string& bytes,uint32_t value){for(int i=0;i<4;++i)bytes+=char(value>>(8*i));}
static void number(std::string& bytes,size_t at,float value){uint32_t bits;std::memcpy(&bits,&value,4);for(int i=0;i<4;++i)bytes.at(at+i)=char(bits>>(8*i));}
static std::string pack(Json j,std::string binary){j["buffers"]={{{"byteLength",binary.size()}}};auto json=j.dump();while(json.size()%4)json+=' ';while(binary.size()%4)binary+='\0';std::string bytes;u32(bytes,0x46546c67);u32(bytes,2);u32(bytes,28+json.size()+binary.size());u32(bytes,json.size());u32(bytes,0x4e4f534a);bytes+=json;u32(bytes,binary.size());u32(bytes,0x004e4942);return bytes+binary;}
static std::shared_ptr<const Model3D> load(const Json& j,const std::string& binary){auto bytes=pack(j,binary);return import_model3d("test.glb",[&](const std::string&){return bytes;});}
static void rejects(const Json& j,const std::string& binary,const std::string& expected){try{load(j,binary);}catch(const std::exception& e){check(std::string(e.what()).find(expected)!=std::string::npos,e.what());return;}throw std::runtime_error("invalid GLB accepted");}
static Json document(){return {{"asset",{{"version","2.0"}}},{"scene",0},{"scenes",{{{"nodes",{0}}}}},{"nodes",{{{"mesh",0}}}},{"meshes",{{{"primitives",{{{"attributes",{{"POSITION",0}}},{"indices",1}}}}}}}};}
int main(){try {
    // A valid accessor with >1M source positions and one rendered triangle.
    // This used to report "accessor out of bounds" despite fitting its view.
    constexpr size_t count=1000002;auto j=document();std::string binary(count*12,'\0');number(binary,12,2);number(binary,28,1);
    auto indices=binary.size();binary+=std::string("\0\1\2",3);
    j["bufferViews"]={{{"buffer",0},{"byteLength",count*12}},{{"buffer",0},{"byteOffset",indices},{"byteLength",3}}};
    j["accessors"]={{{"bufferView",0},{"componentType",5126},{"type","VEC3"},{"count",count}},{{"bufferView",1},{"componentType",5121},{"type","SCALAR"},{"count",3}}};
    auto large=load(j,binary);check(large->parts[0].vertices.size()==3 && large->size[0]==2 && large->size[2]==1,"large source accessor rejected or decoded incorrectly");
    auto portable=decode_model3d(encode_model3d(*large));check(portable->size==large->size,"large source accessor model did not roundtrip");
    // Indices may refer to the end of a large shared source array.
    binary.resize(indices);size_t tail=(count-3)*12;number(binary,tail+12,2);number(binary,tail+28,1);
    u32(binary,count-3);u32(binary,count-2);u32(binary,count-1);
    j["bufferViews"][1]["byteLength"]=12;j["accessors"][1]["componentType"]=5125;
    auto shared=load(j,binary);check(shared->size[0]==2 && shared->size[2]==1,"large shared-array vertex indices decoded incorrectly");
    // Strips/fans still expand with consistent winding when indexing on demand.
    auto strip=document();std::string square(48,'\0');number(square,12,1);number(square,28,1);number(square,36,1);number(square,40,1);square+=std::string("\0\1\2\3",4);
    strip["bufferViews"]={{{"buffer",0},{"byteLength",48}},{{"buffer",0},{"byteOffset",48},{"byteLength",4}}};
    strip["accessors"]={{{"bufferView",0},{"componentType",5126},{"type","VEC3"},{"count",4}},{{"bufferView",1},{"componentType",5121},{"type","SCALAR"},{"count",4}}};
    for(int mode:{5,6}){strip["meshes"][0]["primitives"][0]["mode"]=mode;if(mode==6){square[50]=3;square[51]=2;}
        auto mesh=load(strip,square);check(mesh->parts[0].vertices.size()==6,"strip/fan expansion failed");for(const auto& vertex:mesh->parts[0].vertices)check(vertex.normal[1]<-.99,"strip/fan winding changed");}
    // Nonzero view AND accessor offsets, stride 32, no final padding.
    j=document();binary.assign(8+4+32*2+12,'\0');number(binary,8+4+32,2);number(binary,8+4+64+4,1);
    indices=binary.size();binary+=std::string("\0\0\1\0\2\0",6);while(binary.size()%4)binary+='\0';size_t uv=binary.size();binary+=std::string("\0\0\0\0\xff\0\0\0\0\xff",10);while(binary.size()%4)binary+='\0';size_t normals=binary.size();binary+=std::string("\0\0\x7f\0\0\0\x7f\0\0\0\x7f",11);
    j["bufferViews"]={{{"buffer",0},{"byteOffset",8},{"byteLength",80},{"byteStride",32}},{{"buffer",0},{"byteOffset",indices},{"byteLength",6}},{{"buffer",0},{"byteOffset",uv},{"byteLength",10},{"byteStride",4}},{{"buffer",0},{"byteOffset",normals},{"byteLength",11},{"byteStride",4}}};
    j["accessors"]={{{"bufferView",0},{"byteOffset",4},{"componentType",5126},{"type","VEC3"},{"count",3}},{{"bufferView",1},{"componentType",5123},{"type","SCALAR"},{"count",3}},{{"bufferView",2},{"componentType",5121},{"normalized",true},{"type","VEC2"},{"count",3}},{{"bufferView",3},{"componentType",5120},{"normalized",true},{"type","VEC3"},{"count",3}}};
    j["meshes"][0]["primitives"][0]["attributes"]["TEXCOORD_0"]=2;j["meshes"][0]["primitives"][0]["attributes"]["NORMAL"]=3;
    auto model=load(j,binary);const auto& v=model->parts[0].vertices;check(model->size[0]==2 && model->size[2]==1 && v[1].uv[0]==1 && v[2].uv[1]==1 && v[0].normal[1]==-1,"offset/stride/normalized attributes decoded incorrectly");
    auto bad=j;bad["accessors"][0]["count"]=4;rejects(bad,binary,"GLB accessor 0 out of bounds in buffer view 0 (count 4, byte offset 4, stride 32, element bytes 12, view bytes 80)");
    bad=j;bad["accessors"][0]["byteOffset"]=81;rejects(bad,binary,"accessor 0 out of bounds");
    bad=j;bad["accessors"][0]["count"]=std::numeric_limits<uint64_t>::max();rejects(bad,binary,"accessor 0 out of bounds");
    bad=j;bad["accessors"][0]["byteOffset"]=-1;rejects(bad,binary,"byteOffset must be a nonnegative integer");
    bad=j;bad["bufferViews"][0]["byteStride"]=0;rejects(bad,binary,"accessor 0 has an invalid byteStride 0");
    bad=j;bad["bufferViews"][0]["byteLength"]=binary.size()+1;rejects(bad,binary,"buffer view 0 out of bounds");
    bad=j;bad["accessors"][1]["normalized"]=true;rejects(bad,binary,"invalid index type");
    binary[indices+4]=3;rejects(j,binary,"vertex index 3 out of bounds for 3 positions");
    std::cout<<"GLB accessor regression OK\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
