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
        # Take the first checkout whose header has the current light API
        # (vera_set_daylight), so a stale side checkout does not shadow an up to date
        # one. Failing that, take the first checkout found.
        set(_vera_fallback "")
        foreach(_cand
            "${CMAKE_CURRENT_SOURCE_DIR}/../vera"
            "${CMAKE_CURRENT_SOURCE_DIR}/../vera/.deps/voxels/src"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vera"
        )
            if(EXISTS "${_cand}/include/vera/vera.h")
                if(NOT _vera_fallback)
                    get_filename_component(_vera_fallback "${_cand}" REALPATH)
                endif()
                file(STRINGS "${_cand}/include/vera/vera.h" _cand_current REGEX "vera_set_daylight")
                if(_cand_current)
                    get_filename_component(VERA_SRC_DIR "${_cand}" REALPATH)
                    break()
                endif()
            endif()
        endforeach()
        if(NOT VERA_SRC_DIR)
            set(VERA_SRC_DIR "${_vera_fallback}")
        endif()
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
# Look the library up on every configure, so a build directory made against one Vera
# picks up another when the detected or given paths change.
unset(VERA_LIB CACHE)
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

# EnTT (entity component system), header only. Auto-fetched unless ENTT_DIR points at a checkout.
set(ENTT_DIR "" CACHE PATH "Optional path to an existing EnTT checkout (auto-fetched if unset)")
if(NOT ENTT_DIR OR NOT EXISTS "${ENTT_DIR}/src/entt/entt.hpp")
    include(FetchContent)
    FetchContent_Declare(
        entt
        GIT_REPOSITORY https://github.com/skypjack/entt.git
        GIT_TAG        v3.15.0
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  cmake-do-not-configure
    )
    FetchContent_MakeAvailable(entt)
    set(ENTT_DIR "${entt_SOURCE_DIR}")
endif()

# ImGuizmo (viewport move/rotate/scale gizmos). Auto-fetched unless IMGUIZMO_DIR is set.
set(IMGUIZMO_DIR "" CACHE PATH "Optional path to an existing ImGuizmo checkout (auto-fetched if unset)")
if(NOT IMGUIZMO_DIR OR NOT EXISTS "${IMGUIZMO_DIR}/src/ImGuizmo.h")
    include(FetchContent)
    FetchContent_Declare(
        imguizmo
        GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
        GIT_TAG        5b473bc30438dc128520b90b688745bca85c4a91
        SOURCE_SUBDIR  cmake-do-not-configure
    )
    FetchContent_MakeAvailable(imguizmo)
    set(IMGUIZMO_DIR "${imguizmo_SOURCE_DIR}")
endif()
add_library(engine_imguizmo STATIC "${IMGUIZMO_DIR}/src/ImGuizmo.cpp")
target_include_directories(engine_imguizmo PUBLIC "${IMGUIZMO_DIR}/src")
target_link_libraries(engine_imguizmo PUBLIC engine_imgui)

# Optional engine modules. Biome graphs generate voxel worlds, so biome needs voxel.
option(VERA_ENGINE_MODULE_SCENE "Build the mesh scene module (packs, glTF, OpenUSD, actors, cameras)" ON)
option(VERA_ENGINE_MODULE_VOXEL "Build the procedural voxel world module" ON)
option(VERA_ENGINE_MODULE_ASSETS "Build the asset import module (needs the scene module)" ON)
option(VERA_ENGINE_MODULE_OBJECTS "Build the game object module (ECS, hierarchy, inspector, gizmos)" ON)
option(VERA_ENGINE_MODULE_BIOME "Build the biome node graph module and editor (needs voxel)" ON)
if(VERA_ENGINE_MODULE_BIOME AND NOT VERA_ENGINE_MODULE_VOXEL)
    message(FATAL_ERROR "VERA_ENGINE_MODULE_BIOME requires VERA_ENGINE_MODULE_VOXEL=ON")
endif()

# Engine base: project manifest and image output. Pure C++23, no window or GPU deps.
add_library(engine_base STATIC
    src/core/project_config.cpp
    src/core/json.cpp
    src/core/image_io.cpp
    src/core/asset_import.cpp
)
# Where the asset importer finds Vera's converter (tools/assets.py) at run time.
target_compile_definitions(engine_base PRIVATE VERA_ENGINE_VERA_SRC_DIR="${VERA_SRC_DIR}"
    VERA_ENGINE_TOOLS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tools")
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

# Game objects: entity component system with hierarchy and transforms (no UI or GPU deps)
add_library(engine_objects STATIC src/objects/object_world.cpp)
target_include_directories(engine_objects PUBLIC "${ENTT_DIR}/src")
target_link_libraries(engine_objects PUBLIC engine_base glm::glm)
target_compile_options(engine_objects PRIVATE -Wall -Wextra)

# Core non-destructive biome node graph library (pure C++23, no UI/SDL deps)
add_library(biome_graph STATIC
    src/graph/biome_graph.cpp
    src/graph/biome_compiler.cpp
    src/graph/biome_json.cpp
)
target_link_libraries(biome_graph PUBLIC engine_base vera::vera Threads::Threads)
target_compile_options(biome_graph PRIVATE -Wall -Wextra)

# Newer Vera builds can light voxel worlds, keep daylight alongside point lights and
# report the route camera. Use those calls when this Vera has them.
file(STRINGS "${VERA_SRC_DIR}/include/vera/vera.h" _vera_light_env REGEX "vera_set_daylight")
if(_vera_light_env)
    set(VERA_HAS_LIGHT_ENVIRONMENT ON)
    message(STATUS "Vera: point lights with daylight, voxel lights and route camera available")
else()
    set(VERA_HAS_LIGHT_ENVIRONMENT OFF)
    message(WARNING "Vera at ${VERA_SRC_DIR} is an older build: point lights replace daylight in "
        "mesh scenes, do not work in voxel worlds, and need --point-lights. Update Vera, or pass "
        "-DVERA_SRC_DIR and -DVERA_BUILD_DIR for a current one.")
endif()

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
if(VERA_ENGINE_MODULE_ASSETS AND VERA_ENGINE_MODULE_SCENE)
    target_sources(vera-engine PRIVATE src/modules/assets/assets_module.cpp)
    target_compile_definitions(vera-engine PRIVATE VERA_ENGINE_MODULE_ASSETS)
endif()
if(VERA_ENGINE_MODULE_OBJECTS)
    target_sources(vera-engine PRIVATE src/modules/objects/objects_module.cpp src/modules/objects/objects_editor.cpp)
    target_link_libraries(vera-engine PRIVATE engine_objects engine_imguizmo)
    target_compile_definitions(vera-engine PRIVATE VERA_ENGINE_MODULE_OBJECTS)
endif()
if(VERA_HAS_LIGHT_ENVIRONMENT)
    target_compile_definitions(vera-engine PRIVATE VERA_ENGINE_HAS_LIGHT_ENVIRONMENT)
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

    add_executable(object-world-test tests/object_world_test.cpp)
    target_link_libraries(object-world-test PRIVATE engine_objects)
    add_test(NAME object-world COMMAND object-world-test)

    add_executable(engine-vera-test tests/engine_vera_test.cpp)
    target_link_libraries(engine-vera-test PRIVATE biome_graph vera::vera)
    set_target_properties(engine-vera-test PROPERTIES BUILD_RPATH "${VERA_LIB_DIR}")
    add_test(NAME engine-vera COMMAND engine-vera-test)
endif()
