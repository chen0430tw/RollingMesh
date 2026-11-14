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
    src/render/FrameGraph.cpp
    src/debug/Image.cpp
    src/debug/ImageDiff.cpp
    src/debug/DebugRasterizer.cpp
    src/debug/BitmapFont.cpp
    src/geometry/ProceduralMesh.cpp
    src/geometry/Meshlet.cpp
    src/geometry/ObjLoader.cpp
    src/asset/AssetImport.cpp
    src/asset/GltfLoader.cpp
    src/runtime/DPA.cpp
    src/math/Camera.cpp
    src/scene/Scene.cpp
    src/scene/SceneFile.cpp
    src/io/AtomicFile.cpp
    src/game/SaveGame.cpp
    src/audio/Audio.cpp
    src/game/PlayerController.cpp
    src/game/Level.cpp
    src/physics/Collision.cpp
)

target_include_directories(rme_core PUBLIC include)
target_link_libraries(rme_core PRIVATE rme_simplemath)
if(WIN32)
    target_link_libraries(rme_core PRIVATE ole32)
endif()
if(MSVC)
    target_compile_options(rme_core PUBLIC /utf-8)
    target_compile_options(rme_simplemath PRIVATE /utf-8)
endif()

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

enable_testing()
add_executable(test_runtime tests/test_runtime.cpp)
target_link_libraries(test_runtime PRIVATE rme_core)
add_executable(test_animation tests/test_animation.cpp)
target_link_libraries(test_animation PRIVATE rme_core)
add_executable(test_scene_save tests/test_scene_save.cpp)
target_link_libraries(test_scene_save PRIVATE rme_core)
add_executable(test_audio tests/test_audio.cpp)
target_link_libraries(test_audio PRIVATE rme_core)
add_executable(test_framegraph tests/test_framegraph.cpp)
target_link_libraries(test_framegraph PRIVATE rme_core)
foreach(test_name test_framegraph test_audio test_scene_save test_tpsr_cpu test_meshlet_kreflect test_collision test_level test_runtime test_animation)
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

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
                    sky.frag outline.vert outline.frag skin.vert skin.frag
                    ao_depth.frag ao_depth_ms.frag ao.frag ao_blur.frag
                    fullscreen.vert bloom_bright.frag bloom_blur.frag composite.frag
                    cube_mesh.task cube_mesh.mesh cube_mesh.frag)
    set(RME_SPV_OUTPUTS)
    foreach(s ${RME_SHADERS})
        add_custom_command(
            OUTPUT  ${RME_SPV_DIR}/${s}.spv
            COMMAND ${Vulkan_GLSLC_EXECUTABLE} --target-env=vulkan1.3
                    ${RME_SHADER_SRC}/${s} -o ${RME_SPV_DIR}/${s}.spv
            DEPENDS ${RME_SHADER_SRC}/${s} ${RME_SHADER_SRC}/ao_depth_body.glsl
            COMMENT "glslc ${s}")
        list(APPEND RME_SPV_OUTPUTS ${RME_SPV_DIR}/${s}.spv)
    endforeach()
    add_custom_target(rme_shaders DEPENDS ${RME_SPV_OUTPUTS})

    add_executable(vk_viewport vulkan/vk_viewport.cpp vulkan/renderer_frame.cpp vulkan/vulkan_rhi.cpp vulkan/renderer_ao.cpp vulkan/runtime_session.cpp
                   vulkan/renderer_skin.cpp vulkan/platform_input.cpp vulkan/gpu_upload.cpp
                   vulkan/viewer_moat.cpp)
    add_dependencies(vk_viewport rme_shaders)
    target_link_libraries(vk_viewport PRIVATE rme_core rme_simplemath Vulkan::Vulkan)
    if(MSVC)
        target_compile_options(vk_viewport PRIVATE /utf-8)
        target_link_libraries(vk_viewport PRIVATE user32 gdi32)
    endif()
    add_executable(test_vulkan_rhi tests/test_vulkan_rhi.cpp vulkan/vulkan_rhi.cpp)
    target_link_libraries(test_vulkan_rhi PRIVATE rme_core rme_simplemath Vulkan::Vulkan)
    add_test(NAME test_vulkan_rhi COMMAND test_vulkan_rhi)
    message(STATUS "vk_viewport enabled (Vulkan ${Vulkan_VERSION}, glslc found)")
else()
    message(STATUS "vk_viewport skipped (need Windows + Vulkan SDK + glslc)")
endif()

# Owned RHI: graphics/compute, resources, command recording and submission.
if(WIN32)
    add_library(rme_rhi STATIC src/rhi/D3D12Device.cpp)
    target_include_directories(rme_rhi PUBLIC include)
    if(Vulkan_FOUND)
        target_sources(rme_rhi PRIVATE src/rhi/VulkanDevice.cpp)
        target_link_libraries(rme_rhi PUBLIC Vulkan::Vulkan)
    endif()
    target_compile_options(rme_rhi PRIVATE /utf-8)
    target_link_libraries(rme_rhi PUBLIC d3d12 dxgi dxguid)
endif()

if(WIN32 AND Vulkan_FOUND)
    find_program(RME_DXC dxc HINTS "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64" NO_DEFAULT_PATH REQUIRED)
    set(RME_RHI_SHADER_DIR "${CMAKE_BINARY_DIR}/rhi_shaders")
    file(MAKE_DIRECTORY "${RME_RHI_SHADER_DIR}")
    set(RME_RHI_BINARIES)
    foreach(shader scene fullscreen tonemap compute live2d blend mmd)
        if(shader STREQUAL "tonemap")
            set(source fullscreen)
            set(defines -D TONEMAP=1)
        else()
            set(source ${shader})
            set(defines)
        endif()
        if(shader STREQUAL "compute")
            set(stages cs)
        else()
            set(stages vs ps)
        endif()
        foreach(stage ${stages})
            if(stage STREQUAL "vs")
                set(entry VSMain)
                set(flip -fvk-invert-y)
            elseif(stage STREQUAL "ps")
                set(entry PSMain)
                set(flip)
            else()
                set(entry CSMain)
                set(flip)
            endif()
            foreach(backend vk dx)
                if(backend STREQUAL "vk")
                    set(compiler "${Vulkan_INCLUDE_DIR}/../Bin/dxc.exe")
                    set(options -spirv -fspv-target-env=vulkan1.3 -D RME_VULKAN=1 ${flip})
                else()
                    set(compiler "${RME_DXC}")
                    set(options)
                endif()
                set(output "${RME_RHI_SHADER_DIR}/${shader}.${stage}.${backend}")
                add_custom_command(OUTPUT "${output}" COMMAND "${compiler}" -T ${stage}_6_0 -E ${entry} ${defines} ${options} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/rhi/${source}.hlsl" -Fo "${output}" DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/rhi/${source}.hlsl" VERBATIM)
                list(APPEND RME_RHI_BINARIES "${output}")
            endforeach()
        endforeach()
    endforeach()
    add_custom_target(rme_rhi_shaders DEPENDS ${RME_RHI_BINARIES})
endif()

if(WIN32 AND Vulkan_FOUND)
    add_executable(test_render_device tests/test_render_device.cpp)
    target_link_libraries(test_render_device PRIVATE rme_rhi rme_core)
    target_compile_definitions(test_render_device PRIVATE RME_RHI_SHADER_DIR="${RME_RHI_SHADER_DIR}")
    add_dependencies(test_render_device rme_rhi_shaders)
    option(RME_GPU_TESTS "Register display/GPU-dependent integration tests" OFF)
    if(RME_GPU_TESTS)
        add_test(NAME test_rhi_vulkan COMMAND test_render_device vulkan)
        add_test(NAME test_rhi_d3d12 COMMAND test_render_device d3d12)
        set_tests_properties(test_rhi_vulkan test_rhi_d3d12 PROPERTIES RUN_SERIAL TRUE)
    endif()
endif()

if(WIN32 AND Vulkan_FOUND)
    add_executable(rhi_viewer examples/rhi_viewer.cpp)
    target_link_libraries(rhi_viewer PRIVATE rme_rhi rme_core)
    target_compile_definitions(rhi_viewer PRIVATE RME_RHI_SHADER_DIR="${RME_RHI_SHADER_DIR}" RME_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_dependencies(rhi_viewer rme_rhi_shaders)
endif()

include(cmake/Live2D.cmake)

include(cmake/MMD.cmake)
