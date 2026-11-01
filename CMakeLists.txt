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
    reader/pkt_device_config.cpp
    reader/pkt_crypto.cpp
)
target_include_directories(pkt_reader PUBLIC reader)
target_link_libraries(pkt_reader PRIVATE tinyxml2 ZLIB::ZLIB ${CMAKE_DL_LIBS})
target_compile_options(pkt_reader PRIVATE -Wall -Wextra)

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
target_compile_options(pkt_sim PRIVATE -Wall -Wextra)

# --------------------------------------------------------- pkt_sim_test
add_executable(pkt_sim_test app/pkt_sim_test.cpp)
target_link_libraries(pkt_sim_test PRIVATE pkt_sim pkt_reader)

include(CTest)
if(BUILD_TESTING)
    add_executable(pkt_sim_regression tests/cpp_sim_regression.cpp)
    target_link_libraries(pkt_sim_regression PRIVATE pkt_sim pkt_reader)
    add_test(NAME sim_regression COMMAND pkt_sim_regression)
    foreach(fixture "enterprise-network.pkt" "4 Campus network design.pkt" "4 Campus network design2.pkt" "ptre_test.pkt")
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${fixture}")
            string(MAKE_C_IDENTIFIER "sim_${fixture}" fixture_test_name)
            add_test(NAME "${fixture_test_name}" COMMAND pkt_sim_test "${CMAKE_CURRENT_SOURCE_DIR}/${fixture}")
        endif()
    endforeach()
endif()

# --------------------------------------------------------- native projects
add_library(pkt_project STATIC project/pkt_project.cpp project/pkt_project_format.cpp project/pkt_configuration.cpp project/pkt_ptre.cpp project/pkt_zip.cpp project/pkt_scene_data.cpp project/pkt_rack.cpp)
set_target_properties(pkt_project PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(pkt_project PUBLIC project)
target_link_libraries(pkt_project PUBLIC pkt_reader pkt_sim PRIVATE tinyxml2 ZLIB::ZLIB)
target_compile_options(pkt_project PRIVATE -Wall -Wextra)

# ------------------------------------------------------------------ imgui ---
add_library(imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/misc/cpp/imgui_stdlib.cpp
    third_party/imgui/backends/imgui_impl_glfw.cpp
    third_party/imgui/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC third_party/imgui third_party/imgui/backends)
set_target_properties(imgui PROPERTIES POSITION_INDEPENDENT_CODE ON)

# ------------------------------------------------- libpkt_renderer (.so)
# OpenGL scene (GLFW, compatibility profile) + Dear ImGui panels.
find_package(glfw3 REQUIRED)
find_package(OpenGL REQUIRED)

add_library(pkt_renderer SHARED
    renderer/pkt_renderer.cpp
    renderer/pkt_editor.cpp
    renderer/pkt_scene.cpp
    renderer/pkt_textures.cpp
    renderer/pkt_scene3d.cpp
    renderer/pkt_physical_connections.cpp
    renderer/pkt_gizmos.cpp
    renderer/pkt_floor.cpp
)
target_include_directories(pkt_renderer PUBLIC renderer)
target_link_libraries(pkt_renderer PUBLIC pkt_sim pkt_reader pkt_project imgui glfw OpenGL::GL)
target_compile_options(pkt_renderer PRIVATE -Wall -Wextra)

# --------------------------------------------------------------- pkt_app ---
add_executable(pkt_app app/pkt_app.cpp)
target_link_libraries(pkt_app PRIVATE pkt_renderer pkt_reader pkt_sim)

# Keep editable PNG artwork alongside the executable; source fallback supports dev runs.
file(COPY assets DESTINATION "${CMAKE_BINARY_DIR}/bin")
target_compile_definitions(pkt_renderer PRIVATE PKT_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")

if(BUILD_TESTING)
    add_executable(pkt_renderer_regression tests/cpp_renderer_regression.cpp)
    target_link_libraries(pkt_renderer_regression PRIVATE pkt_renderer)
    find_program(XVFB_RUN xvfb-run)
    if(XVFB_RUN)
        add_test(NAME renderer_regression COMMAND "${XVFB_RUN}" -a $<TARGET_FILE:pkt_renderer_regression> "${CMAKE_CURRENT_SOURCE_DIR}/samples/smart-home.pkt")
        set_tests_properties(renderer_regression PROPERTIES TIMEOUT 60)
    endif()
endif()

if(BUILD_TESTING)
    add_executable(pkt_network_scale tests/cpp_network_scale.cpp)
    target_link_libraries(pkt_network_scale PRIVATE pkt_sim pkt_reader)
    add_test(NAME network_scale COMMAND pkt_network_scale "${CMAKE_CURRENT_SOURCE_DIR}/enterprise-network.pkt" "${CMAKE_CURRENT_SOURCE_DIR}/4 Campus network design.pkt")
    set_tests_properties(network_scale PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING)
    add_executable(pkt_project_regression tests/cpp_project_regression.cpp)
    target_link_libraries(pkt_project_regression PRIVATE pkt_project)
    add_test(NAME project_regression COMMAND pkt_project_regression "${CMAKE_CURRENT_SOURCE_DIR}")
    add_executable(pkt_ptre_regression tests/cpp_ptre_regression.cpp)
    target_link_libraries(pkt_ptre_regression PRIVATE pkt_project)
    add_test(NAME ptre_regression COMMAND pkt_ptre_regression "${CMAKE_CURRENT_SOURCE_DIR}")
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME ptre_crosscheck COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp_ptre_crosscheck.py" $<TARGET_FILE:pkt_ptre_regression> "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endif()

if(BUILD_TESTING AND XVFB_RUN)
    add_executable(pkt_editor_regression tests/cpp_editor_regression.cpp)
    target_link_libraries(pkt_editor_regression PRIVATE pkt_renderer)
    add_test(NAME editor_regression COMMAND "${XVFB_RUN}" -a $<TARGET_FILE:pkt_editor_regression>)
    set_tests_properties(editor_regression PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING)
    add_executable(pkt_configuration_regression tests/cpp_configuration_regression.cpp)
    target_link_libraries(pkt_configuration_regression PRIVATE pkt_project)
    target_compile_definitions(pkt_configuration_regression PRIVATE PKT_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME configuration_regression COMMAND pkt_configuration_regression)
endif()

if(BUILD_TESTING AND XVFB_RUN)
    add_executable(pkt_configuration_ui tests/cpp_configuration_ui.cpp)
    target_link_libraries(pkt_configuration_ui PRIVATE pkt_renderer)
    add_test(NAME configuration_ui COMMAND "${XVFB_RUN}" -a $<TARGET_FILE:pkt_configuration_ui>)
    set_tests_properties(configuration_ui PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING)
    add_executable(pkt_import_fidelity tests/cpp_import_fidelity.cpp)
    target_link_libraries(pkt_import_fidelity PRIVATE pkt_project)
    add_test(NAME import_fidelity COMMAND pkt_import_fidelity "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

if(BUILD_TESTING AND XVFB_RUN)
    add_test(NAME import_ui COMMAND "${XVFB_RUN}" -a $<TARGET_FILE:pkt_configuration_ui> --import "${CMAKE_CURRENT_SOURCE_DIR}/4 Campus network design.pkt")
    set_tests_properties(import_ui PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING AND XVFB_RUN)
    add_executable(pkt_scene3d_regression tests/cpp_scene3d_regression.cpp)
    target_link_libraries(pkt_scene3d_regression PRIVATE pkt_renderer)
    add_test(NAME scene3d_regression COMMAND "${XVFB_RUN}" -a $<TARGET_FILE:pkt_scene3d_regression> "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(scene3d_regression PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING AND XVFB_RUN)
    add_executable(pkt_physical_tools tests/cpp_physical_tools.cpp)
    target_link_libraries(pkt_physical_tools PRIVATE pkt_renderer)
    add_test(NAME physical_tools COMMAND "${XVFB_RUN}" -a $<TARGET_FILE:pkt_physical_tools>)
    set_tests_properties(physical_tools PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING AND XVFB_RUN)
    add_executable(pkt_rack_connections tests/cpp_rack_connections.cpp)
    target_link_libraries(pkt_rack_connections PRIVATE pkt_renderer)
    add_test(NAME rack_connections COMMAND "${XVFB_RUN}" -a $<TARGET_FILE:pkt_rack_connections>)
    set_tests_properties(rack_connections PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING AND XVFB_RUN)
    add_executable(pkt_floor_regression tests/cpp_floor_regression.cpp)
    target_link_libraries(pkt_floor_regression PRIVATE pkt_renderer)
    add_test(NAME floor_regression COMMAND "${XVFB_RUN}" -a $<TARGET_FILE:pkt_floor_regression> "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(floor_regression PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING AND XVFB_RUN)
    add_executable(pkt_background_browser tests/cpp_background_browser.cpp)
    target_link_libraries(pkt_background_browser PRIVATE pkt_renderer)
    add_test(NAME background_browser COMMAND "${XVFB_RUN}" -a $<TARGET_FILE:pkt_background_browser> "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(background_browser PROPERTIES TIMEOUT 60)
endif()
