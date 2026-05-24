cmake_minimum_required(VERSION 3.20)
project(RME_Refactored_Core_v0_1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --------------------------------------------------------------------------
# Third-party: DirectXMath (header-only) + DirectXTK::SimpleMath (3 files).
# See third_party/directxmath/README.md for rationale and upstream pins.
# --------------------------------------------------------------------------
set(RME_DXMATH_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/directxmath)

add_library(rme_simplemath STATIC
    ${RME_DXMATH_DIR}/Src/SimpleMath.cpp
)
target_include_directories(rme_simplemath PUBLIC
    ${RME_DXMATH_DIR}/Inc
)
target_include_directories(rme_simplemath PRIVATE
    ${RME_DXMATH_DIR}/Src
)

# --------------------------------------------------------------------------
# rme_core: engine library
# --------------------------------------------------------------------------
add_library(rme_core
    src/reflection/TPSR.cpp
    src/debug/Image.cpp
    src/debug/ImageDiff.cpp
    src/debug/DebugRasterizer.cpp
    src/debug/BitmapFont.cpp
    src/geometry/ProceduralMesh.cpp
    src/geometry/Meshlet.cpp
    src/geometry/ObjLoader.cpp
    src/asset/AssetImport.cpp
    src/runtime/DPA.cpp
    src/math/Camera.cpp
    src/scene/Scene.cpp
    src/scene/SceneFile.cpp
    src/game/PlayerController.cpp
    src/game/Level.cpp
    src/physics/Collision.cpp
)

target_include_directories(rme_core PUBLIC include)
target_link_libraries(rme_core PRIVATE rme_simplemath)

# --------------------------------------------------------------------------
# Executables
# --------------------------------------------------------------------------
add_executable(test_tpsr_cpu tests/test_tpsr_cpu.cpp)
target_link_libraries(test_tpsr_cpu PRIVATE rme_core)

add_executable(rme_cube_report examples/cube_shading_report.cpp)
target_link_libraries(rme_cube_report PRIVATE rme_core)

add_executable(rme_dpa_demo examples/dpa_mvdg_near_far.cpp)
target_link_libraries(rme_dpa_demo PRIVATE rme_core)

add_executable(test_meshlet_kreflect tests/test_meshlet_kreflect.cpp)
target_link_libraries(test_meshlet_kreflect PRIVATE rme_core)

add_executable(golden_diff examples/golden_diff.cpp)
target_link_libraries(golden_diff PRIVATE rme_core)

add_executable(obj_asset_demo examples/obj_asset_demo.cpp)
target_link_libraries(obj_asset_demo PRIVATE rme_core)

add_executable(scene_demo examples/scene_demo.cpp)
target_link_libraries(scene_demo PRIVATE rme_core)

add_executable(test_collision tests/test_collision.cpp)
target_link_libraries(test_collision PRIVATE rme_core)

add_executable(test_level tests/test_level.cpp)
target_link_libraries(test_level PRIVATE rme_core)

# --------------------------------------------------------------------------
# vk_viewport: real-time Vulkan viewport (Win32 + VK_EXT_mesh_shader).
# Only built when Vulkan + glslc are found and we are on Windows/MSVC.
# Shaders are compiled to ${CMAKE_BINARY_DIR}/shaders; run the exe from the
# build dir so the relative "shaders/" path resolves.
# --------------------------------------------------------------------------
find_package(Vulkan COMPONENTS glslc QUIET)
if(WIN32 AND Vulkan_FOUND AND Vulkan_GLSLC_EXECUTABLE)
    set(RME_SHADER_SRC ${CMAKE_CURRENT_SOURCE_DIR}/vulkan/shaders)
    set(RME_SPV_DIR    ${CMAKE_BINARY_DIR}/shaders)
    file(MAKE_DIRECTORY ${RME_SPV_DIR})
    set(RME_SHADERS cube.vert cube.frag hud.vert hud.frag shadow.vert
                    fullscreen.vert bloom_bright.frag bloom_blur.frag composite.frag
                    cube_mesh.task cube_mesh.mesh cube_mesh.frag)
    set(RME_SPV_OUTPUTS)
    foreach(s ${RME_SHADERS})
        add_custom_command(
            OUTPUT  ${RME_SPV_DIR}/${s}.spv
            COMMAND ${Vulkan_GLSLC_EXECUTABLE} --target-env=vulkan1.3
                    ${RME_SHADER_SRC}/${s} -o ${RME_SPV_DIR}/${s}.spv
            DEPENDS ${RME_SHADER_SRC}/${s}
            COMMENT "glslc ${s}")
        list(APPEND RME_SPV_OUTPUTS ${RME_SPV_DIR}/${s}.spv)
    endforeach()
    add_custom_target(rme_shaders DEPENDS ${RME_SPV_OUTPUTS})

    add_executable(vk_viewport vulkan/vk_viewport.cpp vulkan/viewer_moat.cpp)
    add_dependencies(vk_viewport rme_shaders)
    target_link_libraries(vk_viewport PRIVATE rme_core rme_simplemath Vulkan::Vulkan)
    if(MSVC)
        target_link_libraries(vk_viewport PRIVATE user32 gdi32)
    endif()
    message(STATUS "vk_viewport enabled (Vulkan ${Vulkan_VERSION}, glslc found)")
else()
    message(STATUS "vk_viewport skipped (need Windows + Vulkan SDK + glslc)")
endif()
