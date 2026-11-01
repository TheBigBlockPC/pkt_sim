#include "pkt_textures.h"
#include <GL/gl.h>
#include <fstream>
#include <iterator>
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
    if(bytes.empty() || bytes.size()>32*1024*1024 ||
       !stbi_info_from_memory(bytes.data(),int(bytes.size()),&t.width,&t.height,&channels) ||
       t.width<=0 || t.height<=0 || t.width>8192 || t.height>8192 ||
       int64_t(t.width)*t.height>16*1024*1024) { textures_[key]={}; return {}; }
    auto* pixels=stbi_load_from_memory(bytes.data(),int(bytes.size()),&t.width,&t.height,&channels,4);
    if(!pixels){textures_[key]={};return {};}
    glGenTextures(1,&t.id); glBindTexture(GL_TEXTURE_2D,t.id);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,t.width,t.height,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    stbi_image_free(pixels);textures_[key]=t;return t;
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
