#pragma once
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>

namespace pkt_test {
inline std::filesystem::path temporary_directory(const char* prefix) {
    std::random_device random;
    for(int attempt=0;attempt<100;++attempt) {
        auto path=std::filesystem::temp_directory_path()/(prefix+std::to_string(random()));
        if(std::filesystem::create_directory(path))return path;
    }
    throw std::runtime_error("Cannot create a test directory");
}
}
