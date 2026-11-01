#include "pkt_scene_data.h"
#include <tinyxml2.h>
#include <cmath>
#include <set>
#include <stdexcept>

namespace pkt {
namespace {
void require(bool ok){if(!ok)throw std::runtime_error("Invalid physical 3D scene");}
void write_transform(tinyxml2::XMLElement* e,const Transform3D& t) {
    validate_transform(t);
    const char* keys[]={"x","y","z","rx","ry","rz","sx","sy","sz"};
    for(int i=0;i<9;++i)e->SetAttribute(keys[i],i<3?t.position[i]:i<6?t.rotation[i-3]:t.scale[i-6]);
}
Transform3D read_transform(const tinyxml2::XMLElement* e) {
    Transform3D t;const char* keys[]={"x","y","z","rx","ry","rz","sx","sy","sz"};
    for(int i=0;i<9;++i){double& v=i<3?t.position[i]:i<6?t.rotation[i-3]:t.scale[i-6];require(e->QueryDoubleAttribute(keys[i],&v)==tinyxml2::XML_SUCCESS);}
    validate_transform(t);return t;
}
std::string attr(const tinyxml2::XMLElement* e,const char* key){auto p=e->Attribute(key);require(p);return p;}
}
void validate_transform(const Transform3D& t) {
    for(auto v:t.position)require(std::isfinite(v) && std::abs(v)<=1000000);
    for(auto v:t.rotation)require(std::isfinite(v) && std::abs(v)<=360000);
    for(auto v:t.scale)require(std::isfinite(v) && v>=.01 && v<=10000);
}
std::string encode_physical_scene(const PhysicalScene& scene) {
    tinyxml2::XMLDocument xml;auto root=xml.NewElement("PHYSICAL_SCENE");root->SetAttribute("version",1);xml.InsertEndChild(root);
    for(const auto& c:scene.cubes){auto e=xml.NewElement("cube");e->SetAttribute("id",c.id.c_str());e->SetAttribute("location",c.location.c_str());e->SetAttribute("name",c.name.c_str());e->SetAttribute("texture",c.texture.c_str());write_transform(e,c.transform);root->InsertEndChild(e);}
    for(const auto& d:scene.devices){auto e=xml.NewElement("device");e->SetAttribute("ref",d.first.c_str());write_transform(e,d.second);root->InsertEndChild(e);}
    for(const auto& floor:scene.floors){auto e=xml.NewElement("floor");e->SetAttribute("location",floor.first.c_str());e->SetAttribute("texture",floor.second.c_str());root->InsertEndChild(e);}
    tinyxml2::XMLPrinter printer;xml.Print(&printer);return printer.CStr();
}
PhysicalScene decode_physical_scene(const std::string& text) {
    require(text.size()<=8*1024*1024 && text.find("<!DOCTYPE")==std::string::npos && text.find("<!ENTITY")==std::string::npos);
    tinyxml2::XMLDocument xml;require(xml.Parse(text.data(),text.size())==tinyxml2::XML_SUCCESS);
    auto root=xml.RootElement();require(root && std::string(root->Name())=="PHYSICAL_SCENE" && root->IntAttribute("version")==1);
    PhysicalScene scene;std::set<std::string> ids;
    for(auto e=root->FirstChildElement();e;e=e->NextSiblingElement()) {
        require(scene.cubes.size()+scene.devices.size()+scene.floors.size()<10000);
        if(std::string(e->Name())=="cube") {
            SceneCube c;c.id=attr(e,"id");c.location=attr(e,"location");c.name=attr(e,"name");c.texture=attr(e,"texture");c.transform=read_transform(e);
            require(!c.id.empty() && ids.insert(c.id).second);
            require(c.texture=="concrete" || c.texture=="wood" || c.texture=="metal" || c.texture.rfind("assets/textures/",0)==0);
            scene.cubes.push_back(std::move(c));
        }else if(std::string(e->Name())=="device")require(scene.devices.emplace(attr(e,"ref"),read_transform(e)).second);
        else if(std::string(e->Name())=="floor") {
            auto location=attr(e,"location"),texture=attr(e,"texture");
            require(texture=="physical" || texture=="concrete" || texture=="wood" || texture=="metal" || texture.rfind("assets/textures/",0)==0);
            require(scene.floors.emplace(location,texture).second);
        }else require(false);
    }
    return scene;
}
}
