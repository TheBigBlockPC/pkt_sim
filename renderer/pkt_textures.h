#pragma once
#include <map>
#include <string>
#include <vector>
#include <cstdint>
namespace pkt {
struct Texture { unsigned id=0; int width=0, height=0; };
// Owns GL textures; clear while the context is still current.
class Textures {
public:
    Texture load(const std::string& key, const std::vector<uint8_t>& bytes);
    Texture file(const std::string& path);
    Texture get(const std::string& key) const;
    void clear();
    size_t count() const;
private:
    std::map<std::string, Texture> textures_;
};
}
