cmake_minimum_required(VERSION 3.18)
project(pkt_sim C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(WIN32)
    # Export the C++ engine interfaces as well as the reader's C ABI.
    set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
endif()
if(MSVC)
    add_compile_options(/utf-8)
endif()
if(APPLE)
    # Apple deprecates OpenGL, including the supported 3.3 Core renderer.
    add_compile_definitions(GL_SILENCE_DEPRECATION=)
endif()
function(pkt_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

# Keep executables, DLLs and assets together with multi-config generators too.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<0:>")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

find_package(ZLIB REQUIRED)
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)

# Package the editable catalog on every build so removed devices cannot leave
# stale archives. The target is also a dependency of direct pkt_app builds.
set(PKT_DEVICE_ASSET_DIR "${CMAKE_BINARY_DIR}/bin/assets/devices")
file(GLOB _device_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/devices/*/manifest.json")
set(PKT_DEVICE_PACKAGES)
foreach(manifest IN LISTS _device_sources)
    get_filename_component(directory "${manifest}" DIRECTORY)
    get_filename_component(identifier "${directory}" NAME)
    list(APPEND PKT_DEVICE_PACKAGES "${PKT_DEVICE_ASSET_DIR}/${identifier}.ptdev")
endforeach()
add_custom_target(pkt_device_assets ALL
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/package_devices.py"
        --output "${PKT_DEVICE_ASSET_DIR}" --prune
    BYPRODUCTS ${PKT_DEVICE_PACKAGES}
    COMMENT "Validating and packaging device assets" VERBATIM)

# Lua is built in: portable releases never depend on a host Lua installation.
file(GLOB _lua_core CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/third_party/lua/*.c")
list(FILTER _lua_core EXCLUDE REGEX "/(liolib|loslib|loadlib|linit|ldblib)\\.c$")
add_library(pkt_lua STATIC ${_lua_core})
set_target_properties(pkt_lua PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(pkt_lua PUBLIC third_party/lua)
if(UNIX)
    target_link_libraries(pkt_lua PUBLIC m)
endif()

# ------------------------------------------------------------------ tinyxml2
if(WIN32)
    # Both the reader and project engine use XML. Share one Windows DLL so its
    # exported symbols are never linked a second time from a static archive.
    add_library(tinyxml2 SHARED third_party/tinyxml2/tinyxml2.cpp)
    target_compile_definitions(tinyxml2 PRIVATE TINYXML2_EXPORT INTERFACE TINYXML2_IMPORT)
else()
    add_library(tinyxml2 STATIC third_party/tinyxml2/tinyxml2.cpp)
endif()
target_include_directories(tinyxml2 PUBLIC third_party/tinyxml2)
set_target_properties(tinyxml2 PROPERTIES POSITION_INDEPENDENT_CODE ON)

# ------------------------------------------------------- libpkt_reader (.so)
# Reader shared object: decode (3 profiles, Twofish-EAX, zlib) + derived model.
option(PKT_USE_CRYPTOPP "Use Crypto++ for Twofish/EAX instead of runtime-loaded Libgcrypt" ${WIN32})
if(PKT_USE_CRYPTOPP)
    find_package(cryptopp CONFIG REQUIRED)
    set(PKT_CRYPTO_SOURCE reader/pkt_crypto_cryptopp.cpp)
else()
    set(PKT_CRYPTO_SOURCE reader/pkt_crypto.cpp)
endif()
add_library(pkt_reader SHARED
    reader/pkt_reader.cpp
    reader/pkt_device_config.cpp
    ${PKT_CRYPTO_SOURCE}
)
target_include_directories(pkt_reader PUBLIC reader)
target_link_libraries(pkt_reader PRIVATE tinyxml2 ZLIB::ZLIB ${CMAKE_DL_LIBS})
if(PKT_USE_CRYPTOPP)
    target_compile_definitions(pkt_reader PUBLIC PKT_USE_CRYPTOPP)
    target_link_libraries(pkt_reader PRIVATE cryptopp::cryptopp)
endif()
pkt_enable_warnings(pkt_reader)

# -------------------------------------------------------------- pkt_inspect
add_executable(pkt_inspect app/pkt_inspect.cpp)
target_link_libraries(pkt_inspect PRIVATE pkt_reader)
target_include_directories(pkt_inspect PRIVATE reader)

# ------------------------------------------------- libpkt_sim (simulator)
# Deterministic event-based 7-layer simulator. Uses the reader's model types
# (shared saved-configuration interpretation provided by pkt_reader).
add_library(pkt_sim SHARED
    sim/pkt_sim.cpp
    sim/pkt_l2.cpp
)
target_include_directories(pkt_sim PUBLIC sim reader)
target_link_libraries(pkt_sim PUBLIC pkt_reader)
pkt_enable_warnings(pkt_sim)

# --------------------------------------------------------- pkt_sim_test
add_executable(pkt_sim_test app/pkt_sim_test.cpp)
target_link_libraries(pkt_sim_test PRIVATE pkt_sim pkt_reader)

# --------------------------------------------------------- native projects
add_library(pkt_project STATIC project/pkt_project.cpp project/pkt_project_format.cpp project/pkt_configuration.cpp project/pkt_ptre.cpp project/pkt_zip.cpp project/pkt_scene_data.cpp project/pkt_model3d.cpp project/pkt_rack.cpp project/pkt_device_descriptor.cpp project/pkt_examples.cpp)
set_target_properties(pkt_project PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(pkt_project PUBLIC project)
target_link_libraries(pkt_project PUBLIC pkt_reader pkt_sim PRIVATE tinyxml2 ZLIB::ZLIB pkt_lua)
pkt_enable_warnings(pkt_project)
if(WIN32)
    target_link_libraries(pkt_project PRIVATE ws2_32)
endif()

# ------------------------------------------------------------------ imgui ---
if(WIN32)
    # The renderer and its consumers must share ImGui's current context.
    # A static copy in each DLL/executable gives consumers an empty context.
    set(_pkt_imgui_type SHARED)
else()
    set(_pkt_imgui_type STATIC)
endif()
add_library(imgui ${_pkt_imgui_type}
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/misc/cpp/imgui_stdlib.cpp
    third_party/imgui/backends/imgui_impl_glfw.cpp)
target_sources(imgui PRIVATE third_party/imgui/backends/imgui_impl_opengl3.cpp)
target_compile_definitions(imgui PUBLIC GLFW_INCLUDE_NONE)
target_include_directories(imgui PUBLIC third_party/imgui third_party/imgui/backends)
set_target_properties(imgui PROPERTIES POSITION_INDEPENDENT_CODE ON)

# ------------------------------------------------- libpkt_renderer (.so)
# OpenGL 3.3 Core scene + Dear ImGui panels on all platforms.
find_package(glfw3 REQUIRED)
find_package(OpenGL REQUIRED)
# Prefer an imported target: static WebP also needs its transitive libraries.
find_package(WebP CONFIG QUIET)
if(NOT TARGET WebP::webp)
    find_path(WEBP_INCLUDE_DIR webp/decode.h REQUIRED)
    find_library(WEBP_LIBRARY NAMES webp REQUIRED)
    add_library(WebP::webp UNKNOWN IMPORTED)
    set_target_properties(WebP::webp PROPERTIES
        IMPORTED_LOCATION "${WEBP_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${WEBP_INCLUDE_DIR}")
endif()
target_link_libraries(imgui PUBLIC glfw OpenGL::GL)

add_library(pkt_renderer SHARED
    renderer/pkt_gl.cpp
    renderer/pkt_scene_draw.cpp
    renderer/pkt_renderer.cpp
    renderer/pkt_editor.cpp
    renderer/pkt_scene.cpp
    renderer/pkt_textures.cpp
    renderer/pkt_scene3d.cpp
    renderer/pkt_physical_connections.cpp
    renderer/pkt_gizmos.cpp
    renderer/pkt_floor.cpp
    renderer/pkt_device_ui.cpp
)
target_include_directories(pkt_renderer PUBLIC renderer third_party/opengl)
target_compile_definitions(pkt_renderer PRIVATE PKT_RENDERER_BUILD)
target_link_libraries(pkt_renderer PUBLIC pkt_sim pkt_reader pkt_project imgui glfw OpenGL::GL)
target_link_libraries(pkt_renderer PRIVATE WebP::webp)
pkt_enable_warnings(pkt_renderer)

# --------------------------------------------------------------- pkt_app ---
add_executable(pkt_app app/pkt_app.cpp)
target_link_libraries(pkt_app PRIVATE pkt_renderer pkt_reader pkt_sim)
add_dependencies(pkt_app pkt_device_assets)

# Keep editable PNG artwork alongside the executable; source fallback supports dev runs.
file(COPY assets DESTINATION "${CMAKE_BINARY_DIR}/bin")
target_compile_definitions(pkt_renderer PRIVATE PKT_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")

if(WIN32)
    include(cmake/WindowsBundle.cmake)
endif()

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
