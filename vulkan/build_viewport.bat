@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
set SDK=C:\VulkanSDK\1.4.350.0
cd /d D:\RollingMesh\vulkan

echo === compiling shaders (glslc) ===
"%SDK%\Bin\glslc.exe" shaders/cube.vert -o shaders/cube.vert.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/cube.frag -o shaders/cube.frag.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/hud.vert -o shaders/hud.vert.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/hud.frag -o shaders/hud.frag.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/shadow.vert -o shaders/shadow.vert.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/fullscreen.vert -o shaders/fullscreen.vert.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/sky.frag -o shaders/sky.frag.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/outline.vert -o shaders/outline.vert.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/outline.frag -o shaders/outline.frag.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/skin.vert -o shaders/skin.vert.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/skin.frag -o shaders/skin.frag.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/bloom_bright.frag -o shaders/bloom_bright.frag.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/bloom_blur.frag -o shaders/bloom_blur.frag.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" shaders/composite.frag -o shaders/composite.frag.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" --target-env=vulkan1.3 shaders/cube_mesh.task -o shaders/cube_mesh.task.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" --target-env=vulkan1.3 shaders/cube_mesh.mesh -o shaders/cube_mesh.mesh.spv
if errorlevel 1 goto :err
"%SDK%\Bin\glslc.exe" --target-env=vulkan1.3 shaders/cube_mesh.frag -o shaders/cube_mesh.frag.spv
if errorlevel 1 goto :err
for %%s in (ao_depth.frag ao_depth_ms.frag ao.frag ao_blur.frag) do (
 "%SDK%\Bin\glslc.exe" shaders/%%s -o shaders/%%s.spv
 if errorlevel 1 goto :err
)
echo shaders OK

echo === compiling viewport (MSVC) ===
REM Release by default; RME_BUILD_DEBUG=1 selects unoptimized debug symbols.
set RME_CXX_FLAGS=/O2 /DNDEBUG
if "%RME_BUILD_DEBUG%"=="1" set RME_CXX_FLAGS=/Od /Zi
cl /nologo /std:c++20 /EHsc /utf-8 %RME_CXX_FLAGS% ^
   /I "%SDK%\Include" ^
   /I "D:\RollingMesh\include" ^
   /I "D:\RollingMesh\third_party\directxmath\Inc" ^
   /I "D:\RollingMesh\third_party\directxmath\Src" ^
   vk_viewport.cpp ^
   renderer_frame.cpp ^
   vulkan_rhi.cpp ^
   "D:\RollingMesh\src\render\FrameGraph.cpp" ^
   renderer_ao.cpp ^
   runtime_session.cpp ^
   platform_input.cpp ^
   gpu_upload.cpp ^
   renderer_skin.cpp ^
   viewer_moat.cpp ^
   "D:\RollingMesh\src\math\Camera.cpp" ^
   "D:\RollingMesh\src\geometry\ProceduralMesh.cpp" ^
   "D:\RollingMesh\src\geometry\Meshlet.cpp" ^
   "D:\RollingMesh\src\debug\Image.cpp" ^
   "D:\RollingMesh\src\debug\BitmapFont.cpp" ^
   "D:\RollingMesh\src\game\PlayerController.cpp" ^
   "D:\RollingMesh\src\input\Gamepad.cpp" ^
   "D:\RollingMesh\src\game\Level.cpp" ^
   "D:\RollingMesh\src\scene\SceneFile.cpp" ^
   "D:\RollingMesh\src\io\AtomicFile.cpp" ^
   "D:\RollingMesh\src\game\SaveGame.cpp" ^
   "D:\RollingMesh\src\audio\Audio.cpp" ^
   "D:\RollingMesh\src\asset\AssetImport.cpp" ^
   "D:\RollingMesh\src\asset\GltfLoader.cpp" ^
   "D:\RollingMesh\src\geometry\ObjLoader.cpp" ^
   "D:\RollingMesh\src\physics\Collision.cpp" ^
   "D:\RollingMesh\third_party\directxmath\Src\SimpleMath.cpp" ^
   /Fe:vk_viewport.exe ^
   /link /LIBPATH:"%SDK%\Lib" vulkan-1.lib user32.lib gdi32.lib ole32.lib
if errorlevel 1 goto :err
echo BUILD_EXIT=0
goto :eof
:err
echo BUILD_FAILED
exit /b 1
