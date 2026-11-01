#pragma once
#include <array>
#include <map>
#include <string>
#include <vector>

namespace pkt {
// Physical scene units are metres; imported X/Y coordinates map at 100:1.
// Z is up. Euler angles are degrees, applied X, then Y, then Z.
struct Transform3D {
    std::array<double,3> position{0,0,0}, rotation{0,0,0}, scale{1,1,1};
};
struct SceneCube {
    std::string id, location, name="Cube", texture="concrete";
    Transform3D transform;
};
struct PhysicalScene {
    std::vector<SceneCube> cubes;
    std::map<std::string,std::string> floors; // location UUID -> material (default: physical)
    std::map<std::string,Transform3D> devices; // saved device reference ID
    std::map<std::string,std::string> textures; // archive path -> PNG bytes
};
void validate_transform(const Transform3D& transform);
std::string encode_physical_scene(const PhysicalScene& scene);
PhysicalScene decode_physical_scene(const std::string& xml);
}
