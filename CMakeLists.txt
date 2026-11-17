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
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(RME_SHADER_WARMUP_INITIAL_JOBS 6 CACHE STRING "Initial DXC precompile budget")
    set(RME_SHADER_WARMUP_MIN_JOBS 1 CACHE STRING "Minimum DXC precompile budget")
    set(RME_SHADER_WARMUP_DECAY_ROUNDS 2 CACHE STRING "Inverse-curve decay rounds")
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS rme_shader_precompile=1)
    set(RME_SHADER_PRECOMPILE "${CMAKE_CURRENT_SOURCE_DIR}/tools/shader_precompile.py")
    set(RME_SHADER_MANIFEST "${CMAKE_BINARY_DIR}/rhi_precompile.json")
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${RME_SHADER_PRECOMPILE}"
        --emit-manifest "${RME_SHADER_MANIFEST}" --source-dir "${CMAKE_CURRENT_SOURCE_DIR}/shaders/rhi"
        --output-dir "${RME_RHI_SHADER_DIR}" --dxc "${RME_DXC}" --vulkan-dxc "${Vulkan_INCLUDE_DIR}/../Bin/dxc.exe"
        --list-outputs OUTPUT_VARIABLE RME_RHI_BINARIES OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE shader_manifest_status)
    if(NOT shader_manifest_status EQUAL 0)
        message(FATAL_ERROR "Cannot generate shader precompile manifest")
    endif()
    file(GLOB_RECURSE shader_dependencies CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/rhi/*.hlsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/rhi/*.hlsli")
    add_custom_command(OUTPUT ${RME_RHI_BINARIES}
        COMMAND "${Python3_EXECUTABLE}" "${RME_SHADER_PRECOMPILE}" --manifest "${RME_SHADER_MANIFEST}"
            --cache "${CMAKE_CURRENT_SOURCE_DIR}/out/shader_cache"
            --initial-jobs "${RME_SHADER_WARMUP_INITIAL_JOBS}" --min-jobs "${RME_SHADER_WARMUP_MIN_JOBS}"
            --decay-rounds "${RME_SHADER_WARMUP_DECAY_ROUNDS}"
            --report "${CMAKE_BINARY_DIR}/rhi_precompile_report.json" --depfile "${CMAKE_BINARY_DIR}/rhi_precompile.d"
        DEPENDS ${shader_dependencies} "${RME_SHADER_PRECOMPILE}" "${RME_SHADER_MANIFEST}"
        DEPFILE "${CMAKE_BINARY_DIR}/rhi_precompile.d" JOB_POOL rme_shader_precompile
        COMMENT "Precompile RHI shaders with inverse DXC budget" VERBATIM)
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

include(cmake/Skeleton.cmake)

include(cmake/Mono.cmake)

add_library(rme_surface STATIC src/physics/TriangleSurface.cpp src/physics/ElasticSurface.cpp)
target_include_directories(rme_surface PUBLIC include)
if(TARGET rhi_viewer)
    target_link_libraries(rhi_viewer PRIVATE rme_surface)
endif()
if(TARGET rme_mmd_model)
    target_link_libraries(rme_mmd_model PRIVATE rme_surface)
endif()

if(TARGET rme_rhi AND TARGET rme_rhi_shaders)
    add_library(rme_particles STATIC src/particles/Sparks.cpp)
    target_include_directories(rme_particles PUBLIC include)
    target_link_libraries(rme_particles PUBLIC rme_rhi rme_core rme_surface)
    foreach(viewer rhi_viewer mmd_viewer)
      if(TARGET ${viewer})
        target_link_libraries(${viewer} PRIVATE rme_particles)
        target_compile_definitions(${viewer} PRIVATE RME_HAS_PARTICLES=1)
      endif()
    endforeach()
endif()

if(TARGET rme_particles)
    add_executable(test_sparks tests/test_sparks.cpp)
    target_link_libraries(test_sparks PRIVATE rme_particles)
    target_compile_definitions(test_sparks PRIVATE RME_RHI_SHADER_DIR="${RME_RHI_SHADER_DIR}")
    add_dependencies(test_sparks rme_rhi_shaders)
    add_test(NAME test_sparks_vulkan COMMAND test_sparks vulkan)
    add_test(NAME test_sparks_d3d12 COMMAND test_sparks d3d12)
    set_tests_properties(test_sparks_vulkan test_sparks_d3d12 PROPERTIES RESOURCE_LOCK gpu LABELS gpu)
endif()

add_executable(test_triangle_surface tests/test_triangle_surface.cpp)
target_link_libraries(test_triangle_surface PRIVATE rme_surface)
add_test(NAME test_triangle_surface COMMAND test_triangle_surface)

if(TARGET rme_particles AND TARGET rme_mmd_model)
    add_executable(test_mesh_particles tests/test_mesh_particles.cpp)
    target_link_libraries(test_mesh_particles PRIVATE rme_particles rme_mmd_model)
    target_compile_definitions(test_mesh_particles PRIVATE RME_RHI_SHADER_DIR="${RME_RHI_SHADER_DIR}" RME_MMD_FIXTURE_DIR="${CMAKE_BINARY_DIR}/mmd_test_data")
    add_dependencies(test_mesh_particles rme_rhi_shaders)
    add_test(NAME test_mesh_particles_vulkan COMMAND test_mesh_particles vulkan)
    add_test(NAME test_mesh_particles_d3d12 COMMAND test_mesh_particles d3d12)
    set_tests_properties(test_mesh_particles_vulkan test_mesh_particles_d3d12 PROPERTIES FIXTURES_REQUIRED mmd_fixtures RESOURCE_LOCK gpu LABELS gpu)
endif()

if(TARGET rme_mmd_model)
    add_executable(surface_probe tools/surface_probe.cpp)
    target_link_libraries(surface_probe PRIVATE rme_surface rme_mmd_model)
endif()

add_executable(test_elastic_surface tests/test_elastic_surface.cpp)
target_link_libraries(test_elastic_surface PRIVATE rme_surface)
add_test(NAME test_elastic_surface COMMAND test_elastic_surface)

if(TARGET rme_mmd_model)
 add_executable(elastic_probe tools/elastic_probe.cpp)
 target_link_libraries(elastic_probe PRIVATE rme_mmd_model)
endif()

if(TARGET rme_mmd_model)
 add_executable(test_mmd_elastic tests/test_mmd_elastic.cpp)
 target_link_libraries(test_mmd_elastic PRIVATE rme_mmd_model)
 target_compile_definitions(test_mmd_elastic PRIVATE RME_MMD_FIXTURE_DIR="${CMAKE_BINARY_DIR}/mmd_test_data")
 add_test(NAME test_mmd_elastic COMMAND test_mmd_elastic)
 set_tests_properties(test_mmd_elastic PROPERTIES FIXTURES_REQUIRED mmd_fixtures)
endif()

add_library(rme_preview_camera STATIC src/platform/OrbitCamera.cpp)
target_include_directories(rme_preview_camera PUBLIC include)
if(WIN32 AND TARGET rme_rhi)
 add_library(rme_preview STATIC src/platform/PreviewWindow.cpp)
 target_include_directories(rme_preview PUBLIC include)
 target_link_libraries(rme_preview PUBLIC rme_rhi rme_preview_camera user32 comctl32)
 target_compile_options(rme_preview PRIVATE /utf-8)
 foreach(viewer rhi_viewer mmd_viewer)
  if(TARGET ${viewer})
   target_link_libraries(${viewer} PRIVATE rme_preview)
  endif()
 endforeach()
endif()

add_executable(test_preview_camera tests/test_preview_camera.cpp)
target_link_libraries(test_preview_camera PRIVATE rme_preview_camera)
add_test(NAME test_preview_camera COMMAND test_preview_camera)
if(WIN32 AND TARGET rme_rhi_shaders)
 add_executable(test_presentation tests/test_presentation.cpp)
 target_link_libraries(test_presentation PRIVATE rme_rhi user32)
 target_compile_definitions(test_presentation PRIVATE RME_RHI_SHADER_DIR="${RME_RHI_SHADER_DIR}")
 add_dependencies(test_presentation rme_rhi_shaders)
 add_test(NAME test_presentation_vulkan COMMAND test_presentation vulkan)
 add_test(NAME test_presentation_d3d12 COMMAND test_presentation d3d12)
 set_tests_properties(test_presentation_vulkan test_presentation_d3d12 PROPERTIES RESOURCE_LOCK gpu LABELS gpu)
endif()

add_library(rme_gamepad STATIC src/input/Gamepad.cpp)
target_include_directories(rme_gamepad PUBLIC include)
target_link_libraries(rme_core PRIVATE rme_gamepad)
target_link_libraries(rme_preview_camera PUBLIC rme_gamepad)
if(WIN32)
 target_link_libraries(rme_gamepad PRIVATE kernel32)
endif()

add_executable(gamepad_probe tools/gamepad_probe.cpp)
target_link_libraries(gamepad_probe PRIVATE rme_gamepad)

add_executable(test_gamepad tests/test_gamepad.cpp)
target_link_libraries(test_gamepad PRIVATE rme_gamepad rme_preview_camera rme_core)
add_test(NAME test_gamepad COMMAND test_gamepad)

if(Python3_Interpreter_FOUND AND RME_DXC AND Vulkan_FOUND)
 add_test(NAME test_shader_precompile COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_shader_precompile.py")
endif()

# Independent UDP overlay topology / path diagnostics (no GPU required).
if(Python3_Interpreter_FOUND)
 add_test(NAME test_network_diag COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_network_diag.py")
 set_tests_properties(test_network_diag PROPERTIES TIMEOUT 60 LABELS "network;cpu")
endif()

# Minimal native Windows TCP client/server. No ENet dependency.
if(WIN32)
 add_library(rme_tcp STATIC src/net/TcpLink.cpp)
 target_include_directories(rme_tcp PUBLIC include)
 target_link_libraries(rme_tcp PRIVATE ws2_32)
 add_executable(rme_server tools/net_peer.cpp)
 target_compile_definitions(rme_server PRIVATE RME_NET_SERVER=1)
 add_executable(rme_client tools/net_peer.cpp)
 foreach(peer rme_tcp rme_server rme_client)
  if(MSVC)
   target_compile_options(${peer} PRIVATE /utf-8 /W4)
  endif()
 endforeach()
 target_link_libraries(rme_server PRIVATE rme_tcp)
 target_link_libraries(rme_client PRIVATE rme_tcp)
 if(Python3_Interpreter_FOUND)
  add_test(NAME test_winsock COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_winsock.py"
   --server $<TARGET_FILE:rme_server> --client $<TARGET_FILE:rme_client>)
  set_tests_properties(test_winsock PROPERTIES TIMEOUT 60 LABELS "network;cpu")
 endif()
endif()

# ENet game-state replication; TCP demo remains a separate minimal transport.
enable_language(C)
# Preserve the correctly decoded MSVC dependency prefix when enabling C late.
if(MSVC AND CMAKE_CXX_CL_SHOWINCLUDES_PREFIX)
 set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_CXX_CL_SHOWINCLUDES_PREFIX}")
endif()
add_library(rme_enet STATIC third_party/enet/callbacks.c third_party/enet/compress.c
 third_party/enet/host.c third_party/enet/list.c third_party/enet/packet.c
 third_party/enet/peer.c third_party/enet/protocol.c third_party/enet/unix.c third_party/enet/win32.c)
target_include_directories(rme_enet SYSTEM PUBLIC third_party/enet/include)
if(WIN32)
 target_link_libraries(rme_enet PRIVATE ws2_32 winmm)
endif()
add_library(rme_network STATIC src/net/Network.cpp src/net/Protocol.cpp)
target_include_directories(rme_network PUBLIC include)
target_link_libraries(rme_network PUBLIC rme_core PRIVATE rme_enet)
if(MSVC)
 target_compile_options(rme_network PRIVATE /utf-8 /W4)
endif()
add_executable(test_network tests/test_network.cpp)
target_link_libraries(test_network PRIVATE rme_network)
add_test(NAME test_network COMMAND test_network)
set_tests_properties(test_network PROPERTIES TIMEOUT 30 LABELS "network;cpu")
if(WIN32)
 add_executable(enet_server tools/enet_peer.cpp)
 target_compile_definitions(enet_server PRIVATE RME_ENET_SERVER=1)
 add_executable(enet_client tools/enet_peer.cpp)
 foreach(peer enet_server enet_client)
  target_link_libraries(${peer} PRIVATE rme_network)
  target_compile_definitions(${peer} PRIVATE RME_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
 endforeach()
endif()
if(TARGET rhi_viewer)
 target_link_libraries(rhi_viewer PRIVATE rme_network)
endif()

# CPU asset streaming with render-thread residency/upload admission.
find_package(Threads REQUIRED)
add_library(rme_stream STATIC src/runtime/AssetStream.cpp src/runtime/AssetLoad.cpp)
target_include_directories(rme_stream PUBLIC include)
target_link_libraries(rme_stream PUBLIC rme_core Threads::Threads)
if(TARGET rhi_viewer)
 target_link_libraries(rhi_viewer PRIVATE rme_stream)
endif()

add_executable(test_asset_stream tests/test_asset_stream.cpp)
target_link_libraries(test_asset_stream PRIVATE rme_stream)
add_test(NAME test_asset_stream COMMAND test_asset_stream)
set_tests_properties(test_asset_stream PROPERTIES TIMEOUT 20 LABELS "stream;cpu")

# Shared monotonic/world time, network calibration and spatial update cadence.
target_sources(rme_core PRIVATE src/runtime/WorldClock.cpp)

add_executable(test_world_clock tests/test_world_clock.cpp)
target_link_libraries(test_world_clock PRIVATE rme_stream)
add_test(NAME test_world_clock COMMAND test_world_clock)
set_tests_properties(test_world_clock PROPERTIES TIMEOUT 15 LABELS "clock;cpu")

if(WIN32)
 add_library(rme_gui STATIC src/platform/ControlGui.cpp src/editor/EditorProject.cpp src/editor/EditorAssets.cpp src/editor/Placement.cpp src/editor/ProjectDocument.cpp src/render/ParticleField.cpp)
 target_include_directories(rme_gui PUBLIC include)
 target_link_libraries(rme_gui PRIVATE rme_rhi rme_surface rme_stream user32 gdi32 comctl32 comdlg32 advapi32 shell32)
 if(MSVC)
  target_compile_options(rme_gui PRIVATE /utf-8 /W4)
 endif()
 if(TARGET rhi_viewer)
  target_link_libraries(rhi_viewer PRIVATE rme_gui)
 endif()
endif()

if(WIN32)
 add_executable(test_gui tests/test_gui.cpp)
 target_link_libraries(test_gui PRIVATE rme_gui rme_stream user32)
 if(MSVC)
  target_compile_options(test_gui PRIVATE /utf-8)
 endif()
 add_test(NAME test_gui COMMAND test_gui)
 set_tests_properties(test_gui PROPERTIES TIMEOUT 15 LABELS "gui;cpu")
endif()

if(WIN32)
 add_executable(test_editor tests/test_editor.cpp)
 target_link_libraries(test_editor PRIVATE rme_gui)
 if(MSVC)
  target_compile_options(test_editor PRIVATE /utf-8)
 endif()
 add_test(NAME test_editor COMMAND test_editor)
 set_tests_properties(test_editor PROPERTIES TIMEOUT 20 LABELS editor)
endif()

if(WIN32)
 add_executable(test_placement tests/test_placement.cpp)
 target_link_libraries(test_placement PRIVATE rme_gui)
 if(MSVC)
  target_compile_options(test_placement PRIVATE /utf-8)
 endif()
 add_test(NAME test_placement COMMAND test_placement)
 set_tests_properties(test_placement PROPERTIES TIMEOUT 20 LABELS editor)
endif()

if(WIN32)
 add_executable(test_spectrum_physics tests/test_spectrum_physics.cpp)
 target_link_libraries(test_spectrum_physics PRIVATE rme_gui)
 add_test(NAME test_spectrum_physics COMMAND test_spectrum_physics)
 set_tests_properties(test_spectrum_physics PROPERTIES TIMEOUT 20 LABELS editor)
 add_executable(test_project tests/test_project.cpp)
 target_link_libraries(test_project PRIVATE rme_gui)
 if(MSVC)
  target_compile_options(test_project PRIVATE /utf-8)
 endif()
 add_test(NAME test_project COMMAND test_project)
 set_tests_properties(test_project PROPERTIES TIMEOUT 20 LABELS editor)
endif()
