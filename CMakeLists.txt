cmake_minimum_required(VERSION 3.16)
project(pkt_sim CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

find_package(ZLIB REQUIRED)

# ------------------------------------------------------------------ tinyxml2
add_library(tinyxml2 STATIC third_party/tinyxml2/tinyxml2.cpp)
target_include_directories(tinyxml2 PUBLIC third_party/tinyxml2)
set_target_properties(tinyxml2 PROPERTIES POSITION_INDEPENDENT_CODE ON)

# ------------------------------------------------------- libpkt_reader (.so)
# Reader shared object: decode (3 profiles, Twofish-EAX, zlib) + derived model.
add_library(pkt_reader SHARED
    reader/pkt_reader.cpp
    reader/pkt_crypto.cpp
)
target_include_directories(pkt_reader PUBLIC reader)
target_link_libraries(pkt_reader PRIVATE tinyxml2 ZLIB::ZLIB ${CMAKE_DL_LIBS})
target_compile_options(pkt_reader PRIVATE -Wall -Wextra)

# -------------------------------------------------------------- pkt_inspect
add_executable(pkt_inspect app/pkt_inspect.cpp)
target_link_libraries(pkt_inspect PRIVATE pkt_reader)
target_include_directories(pkt_inspect PRIVATE reader)
