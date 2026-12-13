cmake_minimum_required(VERSION 3.20)

project(Nearlighter
    VERSION 0.1.0
    LANGUAGES CXX
)

option(NEARLIGHTER_BUILD_GUI "Build the interactive OpenGL preview" OFF)

# =============================================================
# 1. Basic Settings
# =============================================================

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Choose the build type." FORCE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(link_or_copy)
include(target_config)

# Enable LTO/IPO for Release builds when the toolchain supports it.
include(CheckIPOSupported)
check_ipo_supported(RESULT IPO_SUPPORTED OUTPUT IPO_ERROR)
if(IPO_SUPPORTED)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
    message(STATUS "LTO/IPO is enabled for Release build.")
else()
    message(WARNING "LTO/IPO is not supported: ${IPO_ERROR}")
endif()

# Compile options for different platform
if(UNIX AND NOT MINGW)
    # 1. Unix-like is the primary development target.
    message(STATUS "Building on Unix-like platform.")
    set(NEARLIGHTER_WARNING_FLAGS         -Wall -Wextra)
    set(NEARLIGHTER_DEBUG_FLAGS           -O0)
    set(NEARLIGHTER_RELEASE_FLAGS         -march=native -funroll-loops)
    set(NEARLIGHTER_RELWITHDEBINFO_FLAGS  -march=native)
elseif(MINGW)
    # 2. MinGW is the preferred Windows toolchain when possible.
    message(STATUS "Building on Windows MinGW.")
    set(NEARLIGHTER_WARNING_FLAGS         -Wall -Wextra)
    set(NEARLIGHTER_DEBUG_FLAGS           -O0 -g)
    set(NEARLIGHTER_RELEASE_FLAGS         -march=native -funroll-loops -static)
    set(NEARLIGHTER_RELWITHDEBINFO_FLAGS  -march=native -static)
elseif(MSVC)
    # 3. MSVC is supported, but not the primary tuning target.
    message(STATUS "Building on Windows MSVC.")
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    set(NEARLIGHTER_WARNING_FLAGS         /W4 /permissive-)
    set(NEARLIGHTER_DEBUG_FLAGS           /Od /Zi)
    set(NEARLIGHTER_RELEASE_FLAGS         /Oi /Ot /GL)
    set(NEARLIGHTER_RELWITHDEBINFO_FLAGS  /Oi /Ot)
else()
    message(STATUS "Building on an unknown platform; using conservative flags.")
    set(NEARLIGHTER_WARNING_FLAGS         -Wall -Wextra)
    set(NEARLIGHTER_DEBUG_FLAGS           -O0)
    set(NEARLIGHTER_RELEASE_FLAGS)
    set(NEARLIGHTER_RELWITHDEBINFO_FLAGS)
endif()

set(NEARLIGHTER_BUILD_OPTIONS
    COMMON ${NEARLIGHTER_WARNING_FLAGS}
    DEBUG ${NEARLIGHTER_DEBUG_FLAGS}
    RELEASE ${NEARLIGHTER_RELEASE_FLAGS}
    RELWITHDEBINFO ${NEARLIGHTER_RELWITHDEBINFO_FLAGS}
    DEBUG_DEFINITIONS DEBUG
)

# =============================================================
# 2. Third-party Dependencies
# =============================================================

# --- stb (commit: 31c1ad374564, branch snapshot: master) ---
add_library(stb INTERFACE)
target_include_directories(stb INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty"
)

# --- argparse (version: 3.2.0, commit: 3eda91b2e1ce) ---
add_subdirectory(thirdparty/argparse)

# --- nlohmann/json (version: 3.12.0-develop, commit: 3565f40229515411177c196ec912a06307802ed6) ---
set(JSON_BuildTests OFF CACHE INTERNAL "Disable nlohmann/json tests")
set(JSON_Install OFF CACHE INTERNAL "Disable nlohmann/json install rules")
add_subdirectory(thirdparty/json)

if(NEARLIGHTER_BUILD_GUI)
    find_package(OpenGL REQUIRED)
    find_package(Threads REQUIRED)

    # --- GLFW (version: 3.4.0, branch: master, tag: 3.4, commit: 7b6aead9fb88) ---
    # Prefer X11 by default on Linux, including WSLg.
    set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "Build GLFW's Wayland backend")
    set(GLFW_BUILD_DOCS OFF)
    set(GLFW_INSTALL OFF)
    add_subdirectory(thirdparty/glfw EXCLUDE_FROM_ALL)

    # --- Dear ImGui (version: 1.93.1, branch: master, tag: v1.93.1, commit: 1ddd7ee13d12) ---
    # This release has no top-level CMakeLists.txt. Build the core, std::string
    # helpers and the two selected backends. OpenGL 3 includes its own loader.
    add_library(nearlighter_imgui STATIC
        thirdparty/imgui/imgui.cpp
        thirdparty/imgui/imgui_draw.cpp
        thirdparty/imgui/imgui_tables.cpp
        thirdparty/imgui/imgui_widgets.cpp
        thirdparty/imgui/misc/cpp/imgui_stdlib.cpp
        thirdparty/imgui/backends/imgui_impl_glfw.cpp
        thirdparty/imgui/backends/imgui_impl_opengl3.cpp
    )
    target_include_directories(nearlighter_imgui PUBLIC thirdparty/imgui)
    target_link_libraries(nearlighter_imgui PUBLIC glfw OpenGL::GL PRIVATE ${CMAKE_DL_LIBS})
endif()


# =============================================================
# 3. Source Code Organization
# =============================================================

## ----- 3.1 Nearligter Core -----

set(CORE_SOURCES
    src/nearlighter/accel/bvh.cpp
    src/nearlighter/base/image.cpp
    src/nearlighter/base/interval.cpp

    # ----- Math -----
    src/nearlighter/math/mat4.cpp

    # ----- Rendering -----
    src/nearlighter/render/camera.cpp
    src/nearlighter/render/hit/surface_record.cpp
    src/nearlighter/render/hit/medium_record.cpp
    src/nearlighter/render/hit/hit_record.cpp
    src/nearlighter/render/hit/surface_intersection.cpp
    src/nearlighter/render/hit/exponential_free_flight.cpp
    src/nearlighter/render/film.cpp
    src/nearlighter/render/light_sampler.cpp
    src/nearlighter/render/path_integrator.cpp
    src/nearlighter/render/renderer.cpp

    # ----- Sampling -----
    src/nearlighter/sampling/sampler.cpp
    src/nearlighter/sampling/pdf.cpp

    # ----- Scene -----
    src/nearlighter/scene/light/area_light.cpp
    src/nearlighter/scene/light/environment_light.cpp
    src/nearlighter/scene/object/instance.cpp
    src/nearlighter/scene/object/linear_aggregate.cpp
    src/nearlighter/scene/object/primitive.cpp
    src/nearlighter/scene/scene.cpp

    # ----- Geometry -----
    src/nearlighter/geometry/aabb.cpp
    src/nearlighter/geometry/onb.cpp
    src/nearlighter/geometry/transform.cpp
    src/nearlighter/shape/box.cpp
    src/nearlighter/shape/mesh.cpp
    src/nearlighter/shape/quad.cpp
    src/nearlighter/shape/sphere.cpp
    src/nearlighter/shape/triangle.cpp

    # ----- Material -----
    src/nearlighter/material/surface/dielectric.cpp
    src/nearlighter/material/surface/emissive.cpp
    src/nearlighter/material/surface/lambertian.cpp
    src/nearlighter/material/surface/metal.cpp
    src/nearlighter/material/surface/bsdf.cpp
    src/nearlighter/material/medium/homogeneous.cpp
    src/nearlighter/material/medium/isotropic.cpp
    src/nearlighter/material/medium/phase_response.cpp

    # ----- Texture -----
    src/nearlighter/texture/checker_texture.cpp
    src/nearlighter/texture/image_texture.cpp
    src/nearlighter/texture/noise_texture.cpp
    src/nearlighter/texture/perlin.cpp
    src/nearlighter/texture/solid_texture.cpp
)

add_library(nearlighter_core STATIC ${CORE_SOURCES})
target_set_output_directory(
    nearlighter_core ARCHIVE "${CMAKE_BINARY_DIR}/lib"
)

# Core sources are compiled once and shared by applications and tests.
# Third-party details remain private unless a public header requires them.
target_include_directories(nearlighter_core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_apply_build_options(
    nearlighter_core ${NEARLIGHTER_BUILD_OPTIONS}
)
message(STATUS "Target [nearlighter_core] configured.")


## ----- 3.2 Nearligter I/O -----

add_library(nearlighter_io STATIC
    src/nearlighter/io/console_io.cpp
    src/nearlighter/io/image_io.cpp
    src/nearlighter/io/mesh_io.cpp
    src/nearlighter/io/scene_loader.cpp
    src/nearlighter/scene/builtin_generator.cpp
)
target_set_output_directory(
    nearlighter_io ARCHIVE "${CMAKE_BINARY_DIR}/lib"
)
target_include_directories(nearlighter_io
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(nearlighter_io
    PUBLIC nearlighter_core
    PRIVATE
        nlohmann_json::nlohmann_json
        stb
)
target_apply_build_options(
    nearlighter_io ${NEARLIGHTER_BUILD_OPTIONS}
)
message(STATUS "Target [nearlighter_io] configured.")


## ----- 3.3 Nearligter Full SDK -----

# Complete SDK facade. 
# This target carries usage requirements only
add_library(nearlighter_sdk INTERFACE)
target_link_libraries(nearlighter_sdk INTERFACE nearlighter_io)
add_library(Nearlighter::Nearlighter ALIAS nearlighter_sdk)


# =============================================================
# 4. Application Build
# =============================================================

# --- CLI Version ---
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
    add_executable(Nearlighter-CLI
        src/main.cpp
    )

    target_link_libraries(Nearlighter-CLI PRIVATE
        argparse::argparse
        Nearlighter::Nearlighter
    )

    target_set_output_directory(
        Nearlighter-CLI RUNTIME "${CMAKE_BINARY_DIR}"
    )
    target_apply_build_options(Nearlighter-CLI ${NEARLIGHTER_BUILD_OPTIONS})
    add_custom_target(cli DEPENDS Nearlighter-CLI)
    message(STATUS "Target [Nearlighter-CLI] configured.")
endif()

# --- GUI Version ---
if(NEARLIGHTER_BUILD_GUI)
    add_executable(Nearlighter-GUI src/main_gui.cpp src/gui/render_worker.cpp)
    target_link_libraries(Nearlighter-GUI PRIVATE
        Nearlighter::Nearlighter nearlighter_imgui Threads::Threads
    )
    target_set_output_directory(Nearlighter-GUI RUNTIME "${CMAKE_BINARY_DIR}")
    target_apply_build_options(Nearlighter-GUI ${NEARLIGHTER_BUILD_OPTIONS})
    add_custom_target(gui DEPENDS Nearlighter-GUI)
    message(STATUS "Target [Nearlighter-GUI] configured.")
endif()

# =============================================================
# 5. Unit Tests
# =============================================================

include(CTest)

if(BUILD_TESTING)
    set(NEARLIGHTER_TEST_RUNTIME_DIRECTORY "${CMAKE_BINARY_DIR}/ctest")

    # --- Geometry Tests ---
    add_executable(nearlighter_geometry_tests
        tests/geometry_tests.cpp
    )
    target_link_libraries(nearlighter_geometry_tests PRIVATE
        nearlighter_core
    )
    target_apply_build_options(
        nearlighter_geometry_tests ${NEARLIGHTER_BUILD_OPTIONS}
    )
    target_set_output_directory(
        nearlighter_geometry_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}"
    )
    add_test(
        NAME nearlighter.geometry
        COMMAND nearlighter_geometry_tests
    )

    # --- Hit Record Tests ---
    add_executable(nearlighter_hit_tests
        tests/hit_tests.cpp
    )
    target_link_libraries(nearlighter_hit_tests PRIVATE
        nearlighter_core
    )
    target_apply_build_options(
        nearlighter_hit_tests ${NEARLIGHTER_BUILD_OPTIONS}
    )
    target_set_output_directory(
        nearlighter_hit_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}"
    )
    add_test(
        NAME nearlighter.hit
        COMMAND nearlighter_hit_tests
    )

    # --- BSDF Tests ---
    add_executable(nearlighter_bsdf_tests
        tests/bsdf_tests.cpp
    )
    target_link_libraries(nearlighter_bsdf_tests PRIVATE
        nearlighter_core
    )
    target_apply_build_options(
        nearlighter_bsdf_tests ${NEARLIGHTER_BUILD_OPTIONS}
    )
    target_set_output_directory(
        nearlighter_bsdf_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}"
    )
    add_test(
        NAME nearlighter.bsdf
        COMMAND nearlighter_bsdf_tests
    )

    # --- Render Core Tests ---
    add_executable(nearlighter_render_core_tests
        tests/render_core_tests.cpp
    )
    target_link_libraries(nearlighter_render_core_tests PRIVATE
        nearlighter_core
    )
    target_apply_build_options(
        nearlighter_render_core_tests ${NEARLIGHTER_BUILD_OPTIONS}
    )
    target_set_output_directory(
        nearlighter_render_core_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}"
    )
    add_test(
        NAME nearlighter.render_core
        COMMAND nearlighter_render_core_tests
    )

    # --- Assembled Scene Tests ---
    add_executable(nearlighter_scene_tests tests/scene_tests.cpp)
    target_link_libraries(nearlighter_scene_tests PRIVATE nearlighter_core)
    target_apply_build_options(nearlighter_scene_tests ${NEARLIGHTER_BUILD_OPTIONS})
    target_set_output_directory(nearlighter_scene_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}")
    add_test(NAME nearlighter.scene COMMAND nearlighter_scene_tests)

    # --- Accel BVH Tests ---
    add_executable(nearlighter_bvh_tests
        tests/bvh_tests.cpp
    )
    target_link_libraries(nearlighter_bvh_tests PRIVATE
        nearlighter_core
    )
    target_apply_build_options(
        nearlighter_bvh_tests ${NEARLIGHTER_BUILD_OPTIONS}
    )
    target_set_output_directory(
        nearlighter_bvh_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}"
    )
    add_test(
        NAME nearlighter.bvh
        COMMAND nearlighter_bvh_tests
    )

    # --- Deterministic Sampler Tests ---
    add_executable(nearlighter_sampler_tests
        tests/sampler_tests.cpp
    )
    target_link_libraries(nearlighter_sampler_tests PRIVATE
        nearlighter_core
    )
    target_apply_build_options(
        nearlighter_sampler_tests ${NEARLIGHTER_BUILD_OPTIONS}
    )
    target_set_output_directory(
        nearlighter_sampler_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}"
    )
    add_test(
        NAME nearlighter.sampler
        COMMAND nearlighter_sampler_tests
    )

    # --- In-memory Renderer Smoke Tests ---
    add_executable(nearlighter_renderer_smoke_tests
        tests/renderer_smoke_tests.cpp
    )
    target_link_libraries(nearlighter_renderer_smoke_tests PRIVATE
        nearlighter_core
    )
    target_apply_build_options(
        nearlighter_renderer_smoke_tests ${NEARLIGHTER_BUILD_OPTIONS}
    )
    target_set_output_directory(
        nearlighter_renderer_smoke_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}"
    )
    add_test(
        NAME nearlighter.renderer_smoke
        COMMAND nearlighter_renderer_smoke_tests
    )

    # --- GUI render thread, no window or OpenGL context needed ---
    if(NEARLIGHTER_BUILD_GUI)
        add_executable(nearlighter_render_worker_tests tests/render_worker_tests.cpp src/gui/render_worker.cpp)
        target_include_directories(nearlighter_render_worker_tests PRIVATE src)
        target_link_libraries(nearlighter_render_worker_tests PRIVATE nearlighter_core Threads::Threads)
        target_apply_build_options(nearlighter_render_worker_tests ${NEARLIGHTER_BUILD_OPTIONS})
        target_set_output_directory(nearlighter_render_worker_tests RUNTIME
            "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}")
        add_test(NAME nearlighter.render_worker COMMAND nearlighter_render_worker_tests)
        set_tests_properties(nearlighter.render_worker PROPERTIES TIMEOUT 10)
    endif()

    # --- Scene I/O Contracts ---
    add_executable(nearlighter_scene_loader_tests tests/scene_loader_tests.cpp)
    target_link_libraries(nearlighter_scene_loader_tests PRIVATE nearlighter_io)
    target_apply_build_options(nearlighter_scene_loader_tests ${NEARLIGHTER_BUILD_OPTIONS})
    target_set_output_directory(nearlighter_scene_loader_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}")
    add_test(NAME nearlighter.scene_loader COMMAND nearlighter_scene_loader_tests)

    # --- Mesh I/O Tests ---
    add_executable(nearlighter_mesh_io_tests
        tests/mesh_io_tests.cpp
    )
    target_link_libraries(nearlighter_mesh_io_tests PRIVATE
        nearlighter_io
    )
    target_apply_build_options(
        nearlighter_mesh_io_tests ${NEARLIGHTER_BUILD_OPTIONS}
    )
    target_set_output_directory(
        nearlighter_mesh_io_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}"
    )
    add_test(
        NAME nearlighter.mesh_io
        COMMAND nearlighter_mesh_io_tests
    )

    # --- Medium Tests ---
    add_executable(nearlighter_medium_tests
        tests/medium_tests.cpp
    )
    target_link_libraries(nearlighter_medium_tests PRIVATE
        nearlighter_core
    )
    target_apply_build_options(
        nearlighter_medium_tests ${NEARLIGHTER_BUILD_OPTIONS}
    )
    target_set_output_directory(
        nearlighter_medium_tests RUNTIME
        "${NEARLIGHTER_TEST_RUNTIME_DIRECTORY}"
    )
    add_test(
        NAME nearlighter.medium
        COMMAND nearlighter_medium_tests
    )

    message(STATUS "Nearlighter tests configured.")
endif()


# =============================================================
# 6. Runtime Assets
# =============================================================

if(TARGET Nearlighter-CLI OR TARGET Nearlighter-GUI)
    link_or_copy_directory(
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "${CMAKE_BINARY_DIR}/assets"
    )
endif()
