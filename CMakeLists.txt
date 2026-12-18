cmake_minimum_required(VERSION 3.24)
project(vera-engine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(VERA_SRC_DIR "/run/media/tremor/meow/vera/.deps/voxels/src" CACHE PATH "Path to Vera voxels source directory")
set(VERA_BUILD_DIR "/run/media/tremor/meow/vera/.deps/voxels/build" CACHE PATH "Path to Vera voxels build directory")
set(IMGUI_DIR "/run/media/tremor/meow/vera/.deps/imgui" CACHE PATH "Path to Dear ImGui directory")

find_package(Vulkan REQUIRED)
find_package(SDL3 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(Threads REQUIRED)

# Imported shared library for Vera (pure renderer, no SDL/ImGui deps)
find_library(VERA_LIB NAMES vera PATHS "${VERA_BUILD_DIR}" NO_DEFAULT_PATH REQUIRED)
add_library(vera::vera SHARED IMPORTED)
set_target_properties(vera::vera PROPERTIES
    IMPORTED_LOCATION "${VERA_LIB}"
    INTERFACE_INCLUDE_DIRECTORIES "${VERA_SRC_DIR}/include"
)

# Dear ImGui static library (built in engine, keeping libvera.so pure)
if(NOT EXISTS "${IMGUI_DIR}/imgui.h")
    message(FATAL_ERROR "Dear ImGui not found at IMGUI_DIR=${IMGUI_DIR}")
endif()
add_library(engine_imgui STATIC
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_sdl3.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_vulkan.cpp"
)
target_include_directories(engine_imgui PUBLIC "${IMGUI_DIR}" "${IMGUI_DIR}/backends")
target_link_libraries(engine_imgui PUBLIC SDL3::SDL3 Vulkan::Vulkan)

# Core non-destructive biome node graph library (pure C++23, no UI/SDL deps)
add_library(biome_graph STATIC
    src/graph/biome_graph.cpp
    src/graph/biome_compiler.cpp
    src/graph/biome_json.cpp
)
target_include_directories(biome_graph PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(biome_graph PUBLIC vera::vera Threads::Threads)
target_compile_options(biome_graph PRIVATE -Wall -Wextra)

# Interactive Engine + Node Graph Editor executable
add_executable(vera-engine
    src/main.cpp
    src/editor/node_editor.cpp
)
target_include_directories(vera-engine PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(vera-engine PRIVATE biome_graph vera::vera engine_imgui SDL3::SDL3 Vulkan::Vulkan glm::glm Threads::Threads)
set_target_properties(vera-engine PROPERTIES
    BUILD_RPATH "${VERA_BUILD_DIR}"
    INSTALL_RPATH "${VERA_BUILD_DIR}"
)
target_compile_options(vera-engine PRIVATE -Wall -Wextra)

# Automated tests
include(CTest)
if(BUILD_TESTING)
    add_executable(biome-graph-test tests/biome_graph_test.cpp)
    target_link_libraries(biome-graph-test PRIVATE biome_graph)
    set_target_properties(biome-graph-test PROPERTIES BUILD_RPATH "${VERA_BUILD_DIR}")
    add_test(NAME biome-graph COMMAND biome-graph-test)

    add_executable(engine-vera-test tests/engine_vera_test.cpp)
    target_link_libraries(engine-vera-test PRIVATE biome_graph vera::vera)
    set_target_properties(engine-vera-test PROPERTIES BUILD_RPATH "${VERA_BUILD_DIR}")
    add_test(NAME engine-vera COMMAND engine-vera-test)
endif()
