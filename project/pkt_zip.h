#pragma once
#include <map>
#include <string>

namespace pkt {
// ZIP32, stored/deflated entries. Contents stay in memory; never extract paths.
using ProjectFiles = std::map<std::string, std::string>;
ProjectFiles decode_zip(const std::string& bytes);
std::string encode_zip(const ProjectFiles& files);
}
