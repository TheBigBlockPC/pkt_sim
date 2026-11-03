#include "pkt_model3d.h"
#include "../third_party/json.hpp"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <limits>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb_image.h"
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

namespace pkt {
namespace {
using Json=nlohmann::json;
using V=std::array<double,3>;
using M=std::array<double,16>;
void need(bool ok,const std::string& message){if(!ok)throw std::runtime_error("3D model: "+message);}
Json parse_json(const std::string& bytes) {
    return Json::parse(bytes,[](int depth,Json::parse_event_t,Json&){need(depth<=64,"JSON nesting limit exceeded");return true;});
}
void validate_image(const std::string& bytes) {
    if(bytes.empty())return;
    int w=0,h=0,c=0;
    need(bytes.size()<=32*1024*1024 && stbi_info_from_memory(reinterpret_cast<const unsigned char*>(bytes.data()),int(bytes.size()),&w,&h,&c) && w>0 && h>0 && w<=8192 && h<=8192 && uint64_t(w)*h<=16*1024*1024,"invalid PNG/JPEG or image dimensions exceed limits");
    auto pixels=stbi_load_from_memory(reinterpret_cast<const unsigned char*>(bytes.data()),int(bytes.size()),&w,&h,&c,4);
    need(pixels,"cannot decode model texture");stbi_image_free(pixels);
}
V sub(V a,V b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
V cross(V a,V b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
V unit(V v){double l=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);for(auto& x:v)x/=std::max(l,1e-20);return v;}
V zup(V v){return {v[0],-v[2],v[1]};}
M identity(){return {1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};}
M multiply(const M& a,const M& b){M r{};for(int c=0;c<4;++c)for(int row=0;row<4;++row)for(int k=0;k<4;++k)r[c*4+row]+=a[k*4+row]*b[c*4+k];return r;}
V point(const M& m,V v){V r{};for(int i=0;i<3;++i)r[i]=m[i]*v[0]+m[4+i]*v[1]+m[8+i]*v[2]+m[12+i];return r;}
double determinant(const M& m){return m[0]*(m[5]*m[10]-m[9]*m[6])-m[4]*(m[1]*m[10]-m[9]*m[2])+m[8]*(m[1]*m[6]-m[5]*m[2]);}
V normal(const M& m,V v){auto a=cross({m[4],m[5],m[6]},{m[8],m[9],m[10]}),b=cross({m[8],m[9],m[10]},{m[0],m[1],m[2]}),c=cross({m[0],m[1],m[2]},{m[4],m[5],m[6]});V r{};for(int i=0;i<3;++i)r[i]=(a[i]*v[0]+b[i]*v[1]+c[i]*v[2])*(determinant(m)<0?-1:1);return unit(r);}
uint32_t u32(const std::string& s,size_t p){need(p<=s.size() && s.size()-p>=4,"truncated binary data");return uint8_t(s[p])|(uint32_t(uint8_t(s[p+1]))<<8)|(uint32_t(uint8_t(s[p+2]))<<16)|(uint32_t(uint8_t(s[p+3]))<<24);}
void finish(Model3D& model,bool center) {
    need(!model.parts.empty(),"empty model");
    std::set<std::string> checked_images;
    V lo{1e30,1e30,1e30},hi{-1e30,-1e30,-1e30};
    for(auto& part:model.parts){need(!part.vertices.empty() && part.vertices.size()%3==0,"invalid triangle list");
        if(checked_images.insert(part.image).second)validate_image(part.image);
        for(float c:part.color)need(std::isfinite(c) && c>=0 && c<=1,"invalid material color");
        for(auto& v:part.vertices){for(float c:v.color)need(std::isfinite(c) && c>=0 && c<=1,"invalid vertex color");for(int i=0;i<3;++i){need(std::isfinite(v.position[i]) && std::abs(v.position[i])<=1e6 && std::isfinite(v.normal[i]),"invalid vertex");lo[i]=std::min(lo[i],v.position[i]);hi[i]=std::max(hi[i],v.position[i]);}for(double uv:v.uv)need(std::isfinite(uv) && std::abs(uv)<=1e6,"invalid texture coordinate");}
        for(size_t i=0;i<part.vertices.size();i+=3){auto n=unit(cross(sub(part.vertices[i+1].position,part.vertices[i].position),sub(part.vertices[i+2].position,part.vertices[i].position)));for(int j=0;j<3;++j){auto& v=part.vertices[i+j];if(v.normal==V{})v.normal=n;}}
    }
    for(int i=0;i<3;++i){model.size[i]=std::max(.001,hi[i]-lo[i]);if(center)for(auto& part:model.parts)for(auto& v:part.vertices)v.position[i]-=(hi[i]+lo[i])*.5;}
}
std::string trim(std::string s){auto start=s.find_first_not_of(" \t\r\n");return start==s.npos?"":s.substr(start,s.find_last_not_of(" \t\r\n")-start+1);}
void append_polygon(ModelPart& part,std::vector<ModelVertex> face) {
    need(face.size()>=3,"polygon has fewer than three vertices");
    need(face.size()-2<=(part.vertices.max_size()-part.vertices.size())/3,"polygon exceeds addressable vertex storage");
    // Triangulate planar polygons with ear clipping, including concave faces.
    V n{};for(size_t i=0;i<face.size();++i){const auto& a=face[i].position;const auto& b=face[(i+1)%face.size()].position;n[0]+=(a[1]-b[1])*(a[2]+b[2]);n[1]+=(a[2]-b[2])*(a[0]+b[0]);n[2]+=(a[0]-b[0])*(a[1]+b[1]);}int drop=0;for(int i=1;i<3;++i)if(std::abs(n[i])>std::abs(n[drop]))drop=i;
    auto area=[&](const ModelVertex& a,const ModelVertex& b,const ModelVertex& c){int x=(drop+1)%3,y=(drop+2)%3;return (b.position[x]-a.position[x])*(c.position[y]-a.position[y])-(b.position[y]-a.position[y])*(c.position[x]-a.position[x]);};
    double winding=0;for(size_t i=1;i+1<face.size();++i)winding+=area(face[0],face[i],face[i+1]);double sign=winding<0?-1:1;
    while(face.size()>3){bool clipped=false;for(size_t i=0;i<face.size();++i){size_t a=(i+face.size()-1)%face.size(),c=(i+1)%face.size();if(area(face[a],face[i],face[c])*sign<=1e-14)continue;bool inside=false;
        for(size_t j=0;j<face.size();++j)if(j!=a && j!=i && j!=c && area(face[a],face[i],face[j])*sign>=0 && area(face[i],face[c],face[j])*sign>=0 && area(face[c],face[a],face[j])*sign>=0){inside=true;break;}
        if(!inside){part.vertices.insert(part.vertices.end(),{face[a],face[i],face[c]});face.erase(face.begin()+i);clipped=true;break;}}
        need(clipped,"cannot triangulate polygon");}
    part.vertices.insert(part.vertices.end(),face.begin(),face.end());
}
std::shared_ptr<Model3D> obj(const std::string& name,const ModelResolver& resolve) {
    auto model=std::make_shared<Model3D>();std::vector<V> positions,normals;std::vector<std::array<double,2>> uvs;
    std::map<std::string,ModelPart> materials;std::string group="Model",mat;ModelPart* part=nullptr;
    auto libraries=[&](const std::string& file){std::string key;auto text=resolve(file);std::istringstream in(text);std::string line;
        while(std::getline(in,line)){auto comment=line.find('#');if(comment!=line.npos)line.resize(comment);std::istringstream row(line);std::string op;row>>op;std::string rest;std::getline(row,rest);rest=trim(rest);
            if(op=="newmtl"){key=rest;materials[key].name=key;}
            else if(!key.empty() && op=="Kd"){std::istringstream rgb(rest);need(bool(rgb>>materials[key].color[0]>>materials[key].color[1]>>materials[key].color[2]),"invalid MTL color");}
            else if(!key.empty() && op=="map_Kd"){need(!rest.empty() && rest[0]!='-',"MTL map_Kd options are unsupported");materials[key].image=resolve(model_dependency(file,rest));}
        }};
    std::istringstream in(resolve(name));std::string line;
    auto index=[](const std::string& token,size_t size){need(!token.empty(),"missing OBJ index");size_t used=0;long n=std::stol(token,&used);need(used==token.size() && n!=0,"invalid OBJ index");long i=n>0?n-1:long(size)+n;need(i>=0 && size_t(i)<size,"OBJ index out of bounds");return size_t(i);};
    while(std::getline(in,line)){auto comment=line.find('#');if(comment!=line.npos)line.resize(comment);std::istringstream row(line);std::string op;row>>op;
        if(op=="v" || op=="vn"){V v;need(bool(row>>v[0]>>v[1]>>v[2]),"invalid OBJ vector");(op=="v"?positions:normals).push_back(zup(v));}
        else if(op=="vt"){std::array<double,2> v;need(bool(row>>v[0]>>v[1]),"invalid OBJ UV");v[1]=1-v[1];uvs.push_back(v);}
        else if(op=="mtllib"){std::string file;while(row>>file)libraries(model_dependency(name,file));}
        else if(op=="usemtl" || op=="g" || op=="o"){std::string rest;std::getline(row,rest);(op=="usemtl"?mat:group)=trim(rest);part=nullptr;}
        else if(op=="f") {
            if(!part){model->parts.push_back(materials.count(mat)?materials.at(mat):ModelPart{});part=&model->parts.back();part->name=group+(mat.empty()?"":" / "+mat);}
            std::vector<ModelVertex> face;std::string token;
            while(row>>token){auto a=token.find('/'),b=a==token.npos?token.npos:token.find('/',a+1);ModelVertex v;v.position=positions.at(index(token.substr(0,a),positions.size()));
                if(a!=token.npos){auto uv=token.substr(a+1,b==token.npos?token.npos:b-a-1);if(!uv.empty())v.uv=uvs.at(index(uv,uvs.size()));if(b!=token.npos)v.normal=unit(normals.at(index(token.substr(b+1),normals.size())));}face.push_back(v);}
            append_polygon(*part,std::move(face));
        }
    }
    finish(*model,true);return model;
}
// PLY 1.0 stores a schema in its header; property order is not fixed.
struct PlyType {
    int width=0;
    bool floating=false, signed_value=false;
};
PlyType ply_type(const std::string& name) {
    if(name=="char" || name=="int8")return {1,false,true};
    if(name=="uchar" || name=="uint8")return {1,false,false};
    if(name=="short" || name=="int16")return {2,false,true};
    if(name=="ushort" || name=="uint16")return {2,false,false};
    if(name=="int" || name=="int32")return {4,false,true};
    if(name=="uint" || name=="uint32")return {4,false,false};
    if(name=="float" || name=="float32")return {4,true,true};
    if(name=="double" || name=="float64")return {8,true,true};
    throw std::runtime_error("3D model: unsupported PLY property type: "+name);
}
struct PlyProperty {
    std::string name;
    PlyType value, count;
};
struct PlyElement {
    std::string name;
    size_t count=0;
    std::vector<PlyProperty> properties;
};
class PlyReader {
    const std::string bytes;
    size_t offset=0;
    std::istringstream ascii;
    enum Encoding { Unset, Ascii, Little, Big } encoding=Unset;
    std::vector<PlyElement> elements;
    std::vector<std::string> textures;

    std::string line() {
        need(offset<bytes.size(),"truncated PLY header");
        auto end=bytes.find('\n',offset);
        need(end!=std::string::npos,"unterminated PLY header");
        auto result=bytes.substr(offset,end-offset);offset=end+1;
        if(!result.empty() && result.back()=='\r')result.pop_back();
        return result;
    }
    double scalar(PlyType type) {
        double value=0;
        if(encoding==Ascii) {
            std::string token;need(bool(ascii>>token) && token.size()<=128,"truncated PLY data");
            size_t used=0;
            if(type.floating)value=std::stod(token,&used);
            else if(type.signed_value)value=double(std::stoll(token,&used));
            else {need(token.front()!='-',"negative unsigned PLY value");value=double(std::stoull(token,&used));}
            need(used==token.size(),"invalid PLY number");
        }else {
            need(offset<=bytes.size() && size_t(type.width)<=bytes.size()-offset,"truncated binary PLY data");
            uint64_t raw=0;
            for(int i=0;i<type.width;++i){int shift=encoding==Little?i:type.width-1-i;raw|=uint64_t(uint8_t(bytes[offset++]))<<(8*shift);}
            if(type.floating) {
                if(type.width==4){auto bits=uint32_t(raw);float f;std::memcpy(&f,&bits,4);value=f;}
                else std::memcpy(&value,&raw,8);
            }else {
                value=double(raw);
                if(type.signed_value && (raw&(uint64_t(1)<<(type.width*8-1))))value-=std::ldexp(1.,type.width*8);
            }
        }
        need(std::isfinite(value),"nonfinite PLY property");
        if(!type.floating) {
            double high=std::ldexp(1.,type.width*8-(type.signed_value?1:0));
            need(value>=(type.signed_value?-high:0) && value<high,"PLY integer out of range");
        }else if(type.width==4)need(std::abs(value)<=std::numeric_limits<float>::max(),"PLY float out of range");
        return value;
    }
    static bool has(const PlyElement& e,const std::string& name,bool list=false) {
        for(const auto& p:e.properties)if(p.name==name)return bool(p.count.width)==list;
        return false;
    }
    static void schema(const PlyElement& e) {
        if(e.name=="vertex") {
            for(const char* p:{"x","y","z"})need(has(e,p),"PLY vertices need scalar x/y/z properties");
            int normals=int(has(e,"nx"))+int(has(e,"ny"))+int(has(e,"nz"));need(normals==0 || normals==3,"incomplete PLY normals");
            for(const auto& pair:std::vector<std::pair<std::string,std::string>>{{"u","v"},{"s","t"},{"texture_u","texture_v"}})
                need(has(e,pair.first)==has(e,pair.second),"incomplete PLY texture coordinates");
        }else if(e.name=="face") {
            bool indices=false;
            for(const auto& p:e.properties)if(p.name=="vertex_indices" || p.name=="vertex_index") {
                need(!indices && p.count.width && !p.value.floating,"invalid PLY face indices");indices=true;
            }
            need(indices,"PLY faces need a vertex_indices list");
        }
        if(e.name=="vertex" || e.name=="face") {
            int colors=int(has(e,"red"))+int(has(e,"green"))+int(has(e,"blue"));
            need(colors==0 || colors==3,"incomplete PLY RGB color");
        }
    }
    static float color(double value,PlyType type) {
        double maximum=type.floating?1: type.signed_value?255:std::ldexp(1.,type.width*8)-1;
        need(value>=0 && value<=maximum,"PLY color out of range");return float(value/maximum);
    }
public:
    explicit PlyReader(std::string data):bytes(std::move(data)){}
    std::shared_ptr<Model3D> load(const std::string& name,const ModelResolver& resolve) {
        need(line()=="ply","invalid PLY signature");
        std::set<std::string> names;
        for(;;) {
            auto text=line();std::istringstream row(text);std::string op;row>>op;
            if(op=="end_header")break;
            if(op=="comment") {
                std::string key;row>>key;
                if(key=="TextureFile"){std::string file;std::getline(row,file);file=trim(file);need(!file.empty(),"invalid PLY texture declaration");textures.push_back(file);}
            }else if(op=="obj_info")continue;
            else if(op=="format") {
                std::string format,version,extra;need(bool(row>>format>>version) && !(row>>extra) && version=="1.0" && encoding==Unset,"invalid PLY format declaration");
                encoding=format=="ascii"?Ascii:format=="binary_little_endian"?Little:format=="binary_big_endian"?Big:Unset;
                need(encoding!=Unset,"unsupported PLY encoding");
            }else if(op=="element") {
                std::string element,token,extra;need(bool(row>>element>>token) && !(row>>extra) && !token.empty() && token.front()!='-',"invalid PLY element declaration");
                size_t used=0;auto count=std::stoull(token,&used);
                need(used==token.size() && count<=std::numeric_limits<size_t>::max() && names.insert(element).second,"invalid PLY element count");
                elements.push_back({element,size_t(count),{}});
            }else if(op=="property") {
                need(!elements.empty(),"PLY property has no element");
                std::string type,property,extra;need(bool(row>>type),"missing PLY property type");PlyProperty p;
                if(type=="list") {std::string count_type;need(bool(row>>count_type>>type>>property),"invalid PLY list property");p.count=ply_type(count_type);need(!p.count.floating,"PLY list counts must be integers");}
                else need(bool(row>>property),"missing PLY property name");
                need(!(row>>extra),"invalid PLY property declaration");p.name=property;p.value=ply_type(type);
                for(const auto& previous:elements.back().properties)need(previous.name!=p.name,"duplicate PLY property");
                elements.back().properties.push_back(p);
            }else need(false,"unknown PLY header directive: "+op);
        }
        need(encoding!=Unset && names.count("vertex") && names.count("face"),"PLY polygon meshes require vertices and faces; point clouds are unsupported");
        for(const auto& e:elements){schema(e);need(!e.properties.empty() || e.count==0,"PLY element has no properties");}
        if(encoding==Ascii)ascii.str(bytes.substr(offset));
        std::vector<ModelVertex> vertices;
        struct Face {std::vector<size_t> indices;std::vector<double> uv;int texture=-1;std::array<float,4> color{1,1,1,1};bool colored=false;};
        std::vector<Face> faces;
        for(const auto& e:elements)for(size_t record=0;record<e.count;++record) {
            ModelVertex vertex;Face face;face.texture=textures.empty()?-1:0;
            for(const auto& p:e.properties) {
                bool indices=e.name=="face" && (p.name=="vertex_indices" || p.name=="vertex_index");
                bool texcoords=e.name=="face" && p.name=="texcoord";
                if(p.count.width) {
                    auto n=scalar(p.count);need(n>=0 && static_cast<long double>(n)<=std::numeric_limits<size_t>::max(),"invalid PLY list count");
                    if(indices)need(n>=3,"invalid PLY face size");
                    for(size_t i=0;i<size_t(n);++i){auto value=scalar(p.value);if(indices){need(value>=0 && static_cast<long double>(value)<=std::numeric_limits<size_t>::max(),"invalid PLY vertex index");face.indices.push_back(size_t(value));}else if(texcoords)face.uv.push_back(value);}
                    continue;
                }
                double value=scalar(p.value);
                if(e.name=="vertex") {
                    if(p.name=="x")vertex.position[0]=value;else if(p.name=="y")vertex.position[1]=value;else if(p.name=="z")vertex.position[2]=value;
                    else if(p.name=="nx")vertex.normal[0]=value;else if(p.name=="ny")vertex.normal[1]=value;else if(p.name=="nz")vertex.normal[2]=value;
                    else if(p.name=="u" || p.name=="s" || p.name=="texture_u")vertex.uv[0]=value;
                    else if(p.name=="v" || p.name=="t" || p.name=="texture_v")vertex.uv[1]=value;
                }
                int channel=p.name=="red"?0:p.name=="green"?1:p.name=="blue"?2:p.name=="alpha"?3:-1;
                if(channel>=0 && (e.name=="vertex" || e.name=="face")) {
                    (e.name=="vertex"?vertex.color:face.color)[channel]=color(value,p.value);if(e.name=="face")face.colored=true;
                }
                if(e.name=="face" && p.name=="texnumber"){need(!p.value.floating && value>=-1 && value<double(textures.size()),"invalid PLY texture index");face.texture=int(value);}
            }
            if(e.name=="vertex") {vertex.position=zup(vertex.position);vertex.normal=zup(unit(vertex.normal));vertex.uv[1]=1-vertex.uv[1];vertices.push_back(vertex);}
            else if(e.name=="face") {
                need(face.indices.size()>=3 && (face.uv.empty() || (face.indices.size()<=face.uv.max_size()/2 && face.uv.size()==face.indices.size()*2)),"invalid PLY face/UV list");
                faces.push_back(std::move(face));
            }
        }
        need(!vertices.empty() && !faces.empty(),"PLY polygon meshes require vertices and faces; point clouds are unsupported");
        auto model=std::make_shared<Model3D>();std::map<int,size_t> parts;
        bool vertex_uv=false;for(const auto& e:elements)if(e.name=="vertex")vertex_uv=has(e,"u") || has(e,"s") || has(e,"texture_u");
        for(const auto& face:faces) {
            auto found=parts.find(face.texture);
            if(found==parts.end()) {
                ModelPart part;part.name=std::filesystem::path(name).stem().string();
                if(face.texture>=0){part.name+=" / "+textures.at(face.texture);part.image=resolve(model_dependency(name,textures.at(face.texture)));}
                parts[face.texture]=model->parts.size();model->parts.push_back(std::move(part));
            }
            need(face.texture<0 || vertex_uv || !face.uv.empty(),"textured PLY face has no UV coordinates");
            std::vector<ModelVertex> polygon;
            for(size_t i=0;i<face.indices.size();++i) {
                need(face.indices[i]<vertices.size(),"PLY vertex index out of bounds");auto v=vertices[face.indices[i]];
                if(!face.uv.empty())v.uv={face.uv[i*2],1-face.uv[i*2+1]};
                if(face.colored)v.color=face.color;
                polygon.push_back(v);
            }
            append_polygon(model->parts.at(parts.at(face.texture)),std::move(polygon));
        }
        finish(*model,true);return model;
    }
};
class Glb {
    Json j;std::string bin,name;ModelResolver resolve;std::shared_ptr<Model3D> result=std::make_shared<Model3D>();
    const Json& item(const char* key,int i)const{const auto& a=j.at(key);need(a.is_array() && i>=0 && size_t(i)<a.size(),std::string("bad ")+key+" index");return a.at(i);}
    static size_t size_field(const Json& object,const char* key,size_t fallback=0) {
        auto it=object.find(key);if(it==object.end())return fallback;
        need(it->is_number_integer() && (it->is_number_unsigned() || it->get<int64_t>()>=0),std::string("GLB ")+key+" must be a nonnegative integer");
        auto value=it->get<uint64_t>();need(value<=std::numeric_limits<size_t>::max(),std::string("GLB ")+key+" is too large");return size_t(value);
    }
    struct BufferRange {size_t offset=0,length=0;};
    BufferRange range(int i)const {
        const auto& v=item("bufferViews",i);need(v.at("buffer")==0,"only embedded GLB buffers are supported");
        size_t offset=size_field(v,"byteOffset"),length=size_field(v,"byteLength");
        need(offset<=bin.size() && length<=bin.size()-offset,"GLB buffer view "+std::to_string(i)+" out of bounds (offset "+std::to_string(offset)+", length "+std::to_string(length)+", buffer bytes "+std::to_string(bin.size())+")");
        return {offset,length};
    }
    std::string view(int i)const{auto r=range(i);return bin.substr(r.offset,r.length);}
    struct Accessor {
        const std::string* bytes=nullptr;
        size_t count=0,offset=0,stride=0;
        int type=0,width=0,components=0,id=-1;
        bool normalized=false;
        bool empty()const{return count==0;}
        size_t size()const{return count;}
        std::array<double,3> operator[](size_t n)const {
            if(n>=count)need(false,"GLB accessor index out of bounds");
            std::array<double,3> result{};
            for(int c=0;c<components;++c) {
                size_t p=offset+n*stride+c*width;uint32_t raw=0;
                for(int k=0;k<width;++k)raw|=uint32_t(uint8_t((*bytes)[p+k]))<<(8*k);
                double value=raw;
                if(type==5126){float f;std::memcpy(&f,&raw,4);value=f;}
                else if(type==5120)value=int8_t(raw);else if(type==5122)value=int16_t(raw);
                if(normalized)value=type==5120?std::max(-1.,value/127):type==5122?std::max(-1.,value/32767):value/(type==5121?255:65535);
                if(!std::isfinite(value))need(false,"nonfinite value in GLB accessor "+std::to_string(id));
                result[c]=value;
            }
            return result;
        }
    };
    Accessor accessor(int i,int components)const {
        const auto& a=item("accessors",i);auto label="GLB accessor "+std::to_string(i);
        need(!a.contains("sparse"),"sparse accessors are unsupported");
        need(a.at("type")== (components==1?"SCALAR":components==2?"VEC2":"VEC3"),label+" type mismatch");
        int type=a.at("componentType");int width=type==5126 || type==5125?4:type==5123 || type==5122?2:type==5121 || type==5120?1:0;
        need(width,label+" has an unsupported component type");
        int view_index=a.at("bufferView");const auto& v=item("bufferViews",view_index);auto r=range(view_index);
        size_t count=size_field(a,"count"),offset=size_field(a,"byteOffset"),element=size_t(width*components),stride=size_field(v,"byteStride",element);
        need(count>0,label+" count must be positive");
        need(stride>=element && stride<=252,label+" has an invalid byteStride "+std::to_string(stride));
        // Validate the last element, not count * stride: final padding is optional.
        // Accessor counts are validated against actual buffer storage.
        bool fits=offset<=r.length && element<=r.length-offset && (count-1)<=(r.length-offset-element)/stride;
        need(fits,label+" out of bounds in buffer view "+std::to_string(view_index)+" (count "+std::to_string(count)+", byte offset "+std::to_string(offset)+", stride "+std::to_string(stride)+", element bytes "+std::to_string(element)+", view bytes "+std::to_string(r.length)+")");
        bool normalized=a.value("normalized",false);need(!normalized || (type!=5126 && type!=5125),label+" has invalid normalization");
        return {&bin,count,r.offset+offset,stride,type,width,components,i,normalized};
    }
    std::string image(int index)const{const auto& im=item("images",index);if(im.contains("bufferView"))return view(im.at("bufferView"));need(im.contains("uri"),"image has no data");return resolve(model_dependency(name,im.at("uri")));}
    void mesh(int index,const M& world,const std::string& node) {
        const auto& mesh=item("meshes",index);
        for(const auto& p:mesh.at("primitives")) {
            need(!p.contains("targets"),"morph targets are unsupported");int mode=p.value("mode",4);need(mode>=4 && mode<=6,"only triangle primitives are supported");
            const auto& attrs=p.at("attributes");need(attrs.contains("POSITION") && !attrs.contains("JOINTS_0"),"missing positions or unsupported skinning");
            need(item("accessors",attrs.at("POSITION")).at("componentType")==5126,"positions must be float");auto pos=accessor(attrs.at("POSITION"),3);
            auto norms=attrs.contains("NORMAL")?accessor(attrs.at("NORMAL"),3):Accessor{};
            auto uv=attrs.contains("TEXCOORD_0")?accessor(attrs.at("TEXCOORD_0"),2):Accessor{};
            need((norms.empty() || norms.size()==pos.size()) && (uv.empty() || uv.size()==pos.size()),"attribute count mismatch");
            Accessor index_data;
            if(p.contains("indices")){
                const auto& a=item("accessors",p.at("indices"));int type=a.at("componentType");
                need((type==5121 || type==5123 || type==5125) && !a.value("normalized",false),"invalid index type");index_data=accessor(p.at("indices"),1);
            }
            size_t index_count=index_data.empty()?pos.size():index_data.size();
            need(index_count>=3 && (mode!=4 || index_count%3==0),"incomplete triangles");
            size_t triangles=mode==4?index_count/3:index_count-2;

            auto vertex_index=[&](size_t n){
                size_t index=index_data.empty()?n:size_t(index_data[n][0]);
                if(index>=pos.size())need(false,"GLB mesh vertex index "+std::to_string(index)+" out of bounds for "+std::to_string(pos.size())+" positions");
                return index;
            };
            ModelPart part;need(triangles<=part.vertices.max_size()/3,"GLB geometry exceeds addressable vertex storage");part.vertices.reserve(triangles*3);part.name=node+" / "+mesh.value("name",std::string("Mesh"))+" / "+std::to_string(result->parts.size());
            if(p.contains("material")){const auto& mat=item("materials",p.at("material"));part.name+=" / "+mat.value("name",std::string("Material"));part.double_sided=mat.value("doubleSided",false);
                auto material=mat.value("pbrMetallicRoughness",Json::object());if(material.contains("baseColorFactor"))part.color=material.at("baseColorFactor").get<std::array<float,4>>();
                if(material.contains("baseColorTexture")){const auto& tex=material.at("baseColorTexture");need(tex.value("texCoord",0)==0 && !tex.contains("extensions"),"only untransformed TEXCOORD_0 textures are supported");need(!uv.empty(),"textured primitive has no UVs");part.image=image(item("textures",tex.at("index")).at("source"));}}
            for(size_t t=0;t<triangles;++t){size_t ids[3];if(mode==4){ids[0]=vertex_index(t*3);ids[1]=vertex_index(t*3+1);ids[2]=vertex_index(t*3+2);}else if(mode==5){ids[0]=vertex_index(t+(t%2));ids[1]=vertex_index(t+1-(t%2));ids[2]=vertex_index(t+2);}else {ids[0]=vertex_index(0);ids[1]=vertex_index(t+1);ids[2]=vertex_index(t+2);}
                if(determinant(world)<0)std::swap(ids[1],ids[2]);
                for(auto i:ids){ModelVertex v;auto position=pos[i];v.position=zup(point(world,position));if(!norms.empty())v.normal=zup(normal(world,norms[i]));if(!uv.empty()){auto coord=uv[i];v.uv={coord[0],coord[1]};}part.vertices.push_back(v);}}
            result->parts.push_back(std::move(part));
        }
    }
    std::set<int> visited;
    void node(int index,const M& parent,int depth) {
        need(depth<64 && visited.insert(index).second,"cyclic or shared scene node");const auto& n=item("nodes",index);need(!n.contains("skin"),"skinning is unsupported");M local=identity();
        if(n.contains("matrix")){local=n.at("matrix").get<M>();need(!n.contains("translation") && !n.contains("rotation") && !n.contains("scale"),"matrix and TRS cannot be combined");}
        else {auto t=n.value("translation",V{}),s=n.value("scale",V{1,1,1});auto q=n.value("rotation",std::array<double,4>{0,0,0,1});double x=q[0],y=q[1],z=q[2],w=q[3];need(std::abs(x*x+y*y+z*z+w*w-1)<.001,"invalid node quaternion");
            local={ (1-2*y*y-2*z*z)*s[0],(2*x*y+2*z*w)*s[0],(2*x*z-2*y*w)*s[0],0,(2*x*y-2*z*w)*s[1],(1-2*x*x-2*z*z)*s[1],(2*y*z+2*x*w)*s[1],0,(2*x*z+2*y*w)*s[2],(2*y*z-2*x*w)*s[2],(1-2*x*x-2*y*y)*s[2],0,t[0],t[1],t[2],1};}
        for(double v:local)need(std::isfinite(v),"nonfinite node transform");
        need(local[3]==0 && local[7]==0 && local[11]==0 && local[15]==1,"node matrix is not affine");
        auto world=multiply(parent,local);need(std::isfinite(determinant(world)) && std::abs(determinant(world))>1e-15,"singular node transform");if(n.contains("mesh"))mesh(n.at("mesh"),world,n.value("name",std::string("Node ")+std::to_string(index)));
        for(const auto& child:n.value("children",Json::array()))node(child,world,depth+1);
    }
public:
    Glb(const std::string& source,const ModelResolver& resolver):name(source),resolve(resolver){}
    std::shared_ptr<Model3D> load() {
        auto bytes=resolve(name);need(bytes.size()>=20 && u32(bytes,0)==0x46546c67 && u32(bytes,4)==2 && u32(bytes,8)==bytes.size(),"invalid GLB 2 header");
        size_t at=12;bool json=false,binary=false;
        while(at<bytes.size()){need(bytes.size()-at>=8,"truncated GLB chunk");auto length=u32(bytes,at),type=u32(bytes,at+4);at+=8;need(length%4==0 && length<=bytes.size()-at,"invalid GLB chunk length");
            if(type==0x4e4f534a){need(!json && at==20,"invalid JSON chunk order");j=parse_json(bytes.substr(at,length));json=true;}
            else if(type==0x004e4942){need(json && !binary,"invalid BIN chunk order");bin=bytes.substr(at,length);binary=true;}
            at+=length;}
        need(json && j.at("asset").at("version")=="2.0","unsupported glTF version");need(j.value("extensionsRequired",Json::array()).empty(),"required glTF extensions are unsupported");
        need(!j.contains("skins") && !j.contains("animations"),"animated/skinned models are unsupported; export a static mesh");
        const auto& buffers=j.at("buffers");need(buffers.size()==1 && !buffers[0].contains("uri"),"GLB must use one embedded buffer");size_t n=buffers[0].at("byteLength");need(n<=bin.size() && bin.size()-n<=3,"invalid buffer length");bin.resize(n);
        const auto& scene=item("scenes",j.value("scene",0));for(const auto& i:scene.at("nodes"))node(i,identity(),0);
        finish(*result,true);return result;
    }
};
}
std::string model_dependency(const std::string& source,const std::string& relative) {
    need(!relative.empty() && relative.front()!='/' && relative.find_first_of("\\:%\0",0,4)==std::string::npos,"unsafe or unsupported dependency path");
    for(unsigned char c:relative)need(c>=32,"invalid dependency path");
    for(const auto& p:std::filesystem::path(relative))need(p!=".." && p!=".","dependency must stay within its source directory");
    return (std::filesystem::path(source).parent_path()/relative).generic_string();
}
std::shared_ptr<const Model3D> import_model3d(const std::string& name,const ModelResolver& resolve) {
    auto ext=std::filesystem::path(name).extension().string();std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return char(std::tolower(c));});
    if(ext==".obj")return obj(name,resolve);
    if(ext==".ply")return PlyReader(resolve(name)).load(name,resolve);
    if(ext==".glb")return Glb(name,resolve).load();
    throw std::runtime_error("Choose a .glb, .obj or .ply model");
}
std::shared_ptr<const Model3D> import_model3d_file(const std::string& path) {
    auto root=std::filesystem::canonical(std::filesystem::path(path).parent_path().empty()?".":std::filesystem::path(path).parent_path());
    return import_model3d(std::filesystem::path(path).filename().string(),[&](const std::string& name){auto file=std::filesystem::canonical(root/name);auto relative=file.lexically_relative(root);need(!relative.empty() && *relative.begin()!="..","dependency escapes source directory");std::ifstream in(file,std::ios::binary|std::ios::ate);need(bool(in) && in.tellg()>=0 && uint64_t(in.tellg())<=std::string{}.max_size(),"cannot read model asset or file exceeds addressable storage: "+name);std::string bytes(size_t(in.tellg()),'\0');in.seekg(0);need(bytes.empty() || bool(in.read(bytes.data(),bytes.size())),"failed reading model asset");return bytes;});
}
std::string encode_model3d(const Model3D& model) {
    ProjectFiles files;Json j={{"version",1},{"parts",Json::array()}};size_t n=0;
    for(const auto& part:model.parts){Json p={{"name",part.name},{"color",part.color},{"double_sided",part.double_sided},{"vertices",Json::array()}};
        if(!part.image.empty()){auto key="image-"+std::to_string(n);files[key]=part.image;p["image"]=key;}
        for(const auto& v:part.vertices){Json a={v.position[0],v.position[1],v.position[2],v.normal[0],v.normal[1],v.normal[2],v.uv[0],v.uv[1]};
            if(v.color!=std::array<float,4>{1,1,1,1})for(float c:v.color)a.push_back(c);
            p["vertices"].push_back(std::move(a));}
        j["parts"].push_back(std::move(p));++n;}
    files["mesh.json"]=j.dump();return encode_zip(files,std::numeric_limits<size_t>::max());
}
std::shared_ptr<const Model3D> decode_model3d(const std::string& bytes) {
    auto files=decode_zip(bytes,std::numeric_limits<size_t>::max());need(files.count("mesh.json"),"missing mesh data");auto j=parse_json(files.at("mesh.json"));need(j.at("version")==1,"unsupported internal model version");auto model=std::make_shared<Model3D>();
    need(j.at("parts").is_array(),"invalid model parts");
    for(const auto& p:j.at("parts")){ModelPart part;part.name=p.at("name");part.color=p.at("color").get<std::array<float,4>>();part.double_sided=p.at("double_sided");
        if(p.contains("image")){auto key=p.at("image").get<std::string>();need(files.count(key),"missing model image");part.image=files.at(key);}
        need(p.at("vertices").is_array(),"invalid vertices");part.vertices.reserve(p.at("vertices").size());
        for(const auto& v:p.at("vertices")){need(v.is_array() && (v.size()==8 || v.size()==12),"invalid vertex record");
            ModelVertex vertex;for(int i=0;i<3;++i){vertex.position[i]=v.at(i).get<double>();vertex.normal[i]=v.at(i+3).get<double>();}for(int i=0;i<2;++i)vertex.uv[i]=v.at(i+6).get<double>();
            if(v.size()==12)for(int i=0;i<4;++i)vertex.color[i]=v.at(i+8).get<float>();
            part.vertices.push_back(vertex);}model->parts.push_back(std::move(part));}
    finish(*model,true);return model;
}
}
