#include "pkt_textures.h"
#include "pkt_gl.h"
#include <fstream>
#include <iterator>
#include <cmath>
#include <algorithm>
#include <memory>
#include <webp/decode.h>
#define NANOSVG_IMPLEMENTATION
#include "../third_party/nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "../third_party/nanosvgrast.h"
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb_image.h"
namespace pkt {
Texture Textures::get(const std::string& key) const {
    auto i=textures_.find(key); return i==textures_.end()?Texture{}:i->second;
}
Texture Textures::load(const std::string& key, const std::vector<uint8_t>& bytes) {
    auto i=textures_.find(key); if(i!=textures_.end())return i->second;
    Texture t; int channels=0;
    if(bytes.empty() || bytes.size()>32*1024*1024){textures_[key]={};return {};}
    std::vector<uint8_t> rgba;
    unsigned char* pixels=nullptr;
    bool webp=bytes.size()>=12 && std::string(bytes.begin(),bytes.begin()+4)=="RIFF" && std::string(bytes.begin()+8,bytes.begin()+12)=="WEBP";
    bool svg=bytes.size()<=1024*1024 && std::string(bytes.begin(),bytes.begin()+std::min<size_t>(bytes.size(),1024)).find("<svg")!=std::string::npos;
    auto valid=[&]{return t.width>0 && t.height>0 && t.width<=8192 && t.height<=8192 && int64_t(t.width)*t.height<=16*1024*1024;};
    if(svg) {
        std::vector<char> source(bytes.begin(),bytes.end());source.push_back(0);
        std::unique_ptr<NSVGimage,decltype(&nsvgDelete)> image(nsvgParse(source.data(),"px",96),nsvgDelete);
        if(!image || !std::isfinite(image->width) || !std::isfinite(image->height) || image->width<=0 || image->height<=0 || image->width>8192 || image->height>8192){textures_[key]={};return {};}
        const float scale=std::min(1.f,2048.f/std::max(image->width,image->height));
        t.width=int(std::ceil(image->width*scale));t.height=int(std::ceil(image->height*scale));
        if(!valid()){textures_[key]={};return {};}
        rgba.resize(size_t(t.width)*t.height*4);
        std::unique_ptr<NSVGrasterizer,decltype(&nsvgDeleteRasterizer)> rasterizer(nsvgCreateRasterizer(),nsvgDeleteRasterizer);
        if(!rasterizer){textures_[key]={};return {};}
        nsvgRasterize(rasterizer.get(),image.get(),0,0,scale,rgba.data(),t.width,t.height,t.width*4);pixels=rgba.data();
    }else if(webp) {
        if(!WebPGetInfo(bytes.data(),bytes.size(),&t.width,&t.height) || !valid()){textures_[key]={};return {};}
        rgba.resize(size_t(t.width)*t.height*4);
        pixels=WebPDecodeRGBAInto(bytes.data(),bytes.size(),rgba.data(),rgba.size(),t.width*4);
    }else {
        if(!stbi_info_from_memory(bytes.data(),int(bytes.size()),&t.width,&t.height,&channels) || !valid()){textures_[key]={};return {};}
        pixels=stbi_load_from_memory(bytes.data(),int(bytes.size()),&t.width,&t.height,&channels,4);
    }
    if(!pixels){textures_[key]={};return {};}
    glGenTextures(1,&t.id); glBindTexture(GL_TEXTURE_2D,t.id);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,t.width,t.height,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    if(rgba.empty())stbi_image_free(pixels);
    textures_[key]=t;return t;
}
Texture Textures::file(const std::string& path) {
    auto i=textures_.find(path);if(i!=textures_.end())return i->second;
    std::ifstream f(path,std::ios::binary|std::ios::ate);
    if(!f || f.tellg()>32*1024*1024 || f.tellg()<0){textures_[path]={};return {};}
    f.seekg(0); std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)),{});return load(path,b);
}
void Textures::clear(){for(auto& p:textures_)if(p.second.id)glDeleteTextures(1,&p.second.id);textures_.clear();}
size_t Textures::count() const {size_t n=0;for(auto& p:textures_)if(p.second.id)++n;return n;}
}
