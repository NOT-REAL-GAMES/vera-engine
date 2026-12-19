cmake_minimum_required(VERSION 3.24)
project(vera-engine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Portable discovery of Vera source & build directories
set(VERA_SRC_DIR "" CACHE PATH "Path to Vera source directory (voxels branch)")
set(VERA_BUILD_DIR "" CACHE PATH "Path to Vera build directory containing libvera")
set(IMGUI_DIR "" CACHE PATH "Optional path to existing Dear ImGui checkout (auto-fetched if unset)")

if(NOT VERA_SRC_DIR)
    if(DEFINED ENV{VERA_SRC_DIR} AND EXISTS "$ENV{VERA_SRC_DIR}/include/vera/vera.h")
        set(VERA_SRC_DIR "$ENV{VERA_SRC_DIR}")
    else()
        foreach(_cand
            "${CMAKE_CURRENT_SOURCE_DIR}/../vera/.deps/voxels/src"
            "${CMAKE_CURRENT_SOURCE_DIR}/../vera"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vera"
        )
            if(EXISTS "${_cand}/include/vera/vera.h")
                get_filename_component(VERA_SRC_DIR "${_cand}" REALPATH)
                break()
            endif()
        endforeach()
    endif()
endif()

if(NOT VERA_SRC_DIR OR NOT EXISTS "${VERA_SRC_DIR}/include/vera/vera.h")
    message(FATAL_ERROR
        "Could not locate Vera headers (include/vera/vera.h).\n"
        "Pass -DVERA_SRC_DIR=/path/to/vera (checked out on the voxels branch / PR #11).")
endif()

if(NOT VERA_BUILD_DIR)
    if(DEFINED ENV{VERA_BUILD_DIR} AND EXISTS "$ENV{VERA_BUILD_DIR}")
        set(VERA_BUILD_DIR "$ENV{VERA_BUILD_DIR}")
    else()
        foreach(_cand
            "${VERA_SRC_DIR}/../build"
            "${VERA_SRC_DIR}/build"
            "${VERA_SRC_DIR}/build-release"
            "${CMAKE_CURRENT_SOURCE_DIR}/../vera/build"
            # Merun umbrella layout: <Merun>/extern/vera-engine + <Merun>/build/vera
            "${CMAKE_CURRENT_SOURCE_DIR}/../../build/vera"
            "${CMAKE_BINARY_DIR}/../vera"
        )
            if(EXISTS "${_cand}")
                get_filename_component(_real "${_cand}" REALPATH)
                find_library(_probe_vera NAMES vera PATHS "${_real}" "${_real}/Release" NO_DEFAULT_PATH)
                if(_probe_vera)
                    set(VERA_BUILD_DIR "${_real}")
                    unset(_probe_vera CACHE)
                    break()
                endif()
                unset(_probe_vera CACHE)
            endif()
        endforeach()
    endif()
endif()

find_package(Vulkan REQUIRED)
find_package(SDL3 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(Threads REQUIRED)

# Imported shared library for Vera (pure renderer, no SDL/ImGui deps)
find_library(VERA_LIB NAMES vera PATHS "${VERA_BUILD_DIR}" "${VERA_BUILD_DIR}/Release" NO_DEFAULT_PATH)
if(NOT VERA_LIB)
    message(FATAL_ERROR
        "Could not find libvera in VERA_BUILD_DIR='${VERA_BUILD_DIR}'.\n"
        "Build Vera (voxels branch) first, then pass:\n"
        "  -DVERA_SRC_DIR=/path/to/vera -DVERA_BUILD_DIR=/path/to/vera/build")
endif()
get_filename_component(VERA_LIB_DIR "${VERA_LIB}" DIRECTORY)

add_library(vera::vera SHARED IMPORTED)
set_target_properties(vera::vera PROPERTIES
    IMPORTED_LOCATION "${VERA_LIB}"
    INTERFACE_INCLUDE_DIRECTORIES "${VERA_SRC_DIR}/include"
)

# Dear ImGui static library (auto-discovered or fetched cleanly via FetchContent)
if(NOT IMGUI_DIR)
    foreach(_cand
        "${VERA_SRC_DIR}/.deps/imgui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../vera/.deps/imgui"
        "${CMAKE_CURRENT_SOURCE_DIR}/.deps/imgui"
    )
        if(EXISTS "${_cand}/imgui.h")
            get_filename_component(IMGUI_DIR "${_cand}" REALPATH)
            break()
        endif()
    endforeach()
endif()

if(NOT IMGUI_DIR OR NOT EXISTS "${IMGUI_DIR}/imgui.h")
    include(FetchContent)
    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG        v1.92.9b
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(imgui)
    set(IMGUI_DIR "${imgui_SOURCE_DIR}")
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

# Optional engine modules. Biome graphs generate voxel worlds, so biome needs voxel.
option(VERA_ENGINE_MODULE_SCENE "Build the mesh scene module (packs, glTF, OpenUSD, actors, cameras)" ON)
option(VERA_ENGINE_MODULE_VOXEL "Build the procedural voxel world module" ON)
option(VERA_ENGINE_MODULE_BIOME "Build the biome node graph module and editor (needs voxel)" ON)
if(VERA_ENGINE_MODULE_BIOME AND NOT VERA_ENGINE_MODULE_VOXEL)
    message(FATAL_ERROR "VERA_ENGINE_MODULE_BIOME requires VERA_ENGINE_MODULE_VOXEL=ON")
endif()

# Engine base: project manifest and image output. Pure C++23, no window or GPU deps.
add_library(engine_base STATIC
    src/core/project_config.cpp
    src/core/image_io.cpp
)
target_include_directories(engine_base PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(engine_base PRIVATE -Wall -Wextra)

# Engine core: application shell, module interface, window, swapchain, camera and
# ImGui overlay. General purpose, with no voxel or biome knowledge.
add_library(engine_core STATIC
    src/core/app.cpp
    src/core/window.cpp
    src/core/swapchain.cpp
)
target_link_libraries(engine_core PUBLIC engine_base vera::vera engine_imgui SDL3::SDL3 Vulkan::Vulkan glm::glm Threads::Threads)
target_compile_options(engine_core PRIVATE -Wall -Wextra)

# Core non-destructive biome node graph library (pure C++23, no UI/SDL deps)
add_library(biome_graph STATIC
    src/graph/biome_graph.cpp
    src/graph/biome_compiler.cpp
    src/graph/biome_json.cpp
)
target_link_libraries(biome_graph PUBLIC engine_base vera::vera Threads::Threads)
target_compile_options(biome_graph PRIVATE -Wall -Wextra)

# Stock engine executable: the core plus the modules enabled above
add_executable(vera-engine src/main.cpp)
target_link_libraries(vera-engine PRIVATE engine_core)
if(VERA_ENGINE_MODULE_SCENE)
    target_sources(vera-engine PRIVATE src/modules/scene/scene_module.cpp)
    target_compile_definitions(vera-engine PRIVATE VERA_ENGINE_MODULE_SCENE)
endif()
if(VERA_ENGINE_MODULE_VOXEL)
    target_sources(vera-engine PRIVATE src/modules/voxel/voxel_module.cpp)
    target_compile_definitions(vera-engine PRIVATE VERA_ENGINE_MODULE_VOXEL)
endif()
if(VERA_ENGINE_MODULE_BIOME)
    target_sources(vera-engine PRIVATE src/modules/biome/biome_module.cpp src/editor/node_editor.cpp)
    target_link_libraries(vera-engine PRIVATE biome_graph)
    target_compile_definitions(vera-engine PRIVATE VERA_ENGINE_MODULE_BIOME)
endif()
set_target_properties(vera-engine PROPERTIES
    BUILD_RPATH "${VERA_LIB_DIR}"
    INSTALL_RPATH "${VERA_LIB_DIR}"
)
target_compile_options(vera-engine PRIVATE -Wall -Wextra)

# Automated tests
include(CTest)
if(BUILD_TESTING)
    add_executable(biome-graph-test tests/biome_graph_test.cpp)
    target_link_libraries(biome-graph-test PRIVATE biome_graph)
    set_target_properties(biome-graph-test PROPERTIES BUILD_RPATH "${VERA_LIB_DIR}")
    add_test(NAME biome-graph COMMAND biome-graph-test)

    add_executable(engine-vera-test tests/engine_vera_test.cpp)
    target_link_libraries(engine-vera-test PRIVATE biome_graph vera::vera)
    set_target_properties(engine-vera-test PROPERTIES BUILD_RPATH "${VERA_LIB_DIR}")
    add_test(NAME engine-vera COMMAND engine-vera-test)
endif()
