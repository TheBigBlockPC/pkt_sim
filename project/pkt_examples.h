#pragma once
#include <string>
#include <vector>

namespace pkt {
struct ExampleInfo {
    std::string id,title,description;
    std::vector<std::string> steps;
    std::string source,target; // suggested packet endpoints
    bool physical_3d=false;
};
const std::vector<ExampleInfo>& project_examples();
const ExampleInfo& project_example(const std::string& id);
}
