#pragma once
#include "pkt_zip.h"
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace pkt {
struct ModelVertex {
    std::array<double,3> position{}, normal{};
    std::array<double,2> uv{};
    std::array<float,4> color{1,1,1,1};
};
struct ModelPart {
    std::string name, image; // encoded PNG/JPEG bytes, independent of source files
    std::array<float,4> color{1,1,1,1};
    bool double_sided=false;
    std::vector<ModelVertex> vertices; // triangle list
};
struct Model3D {
    std::array<double,3> size{}; // centred bounds in metres, Z up
    std::vector<ModelPart> parts;
};
// Dependencies resolve relative to the source member, never via network URLs.
using ModelResolver=std::function<std::string(const std::string&)>;
std::string model_dependency(const std::string& source,const std::string& relative);
std::shared_ptr<const Model3D> import_model3d(const std::string& name,const ModelResolver& resolve);
std::shared_ptr<const Model3D> import_model3d_file(const std::string& path);
// Self-contained internal mesh archive, with no references to original files.
std::string encode_model3d(const Model3D& model);
std::shared_ptr<const Model3D> decode_model3d(const std::string& bytes);
}
