call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
set "VSLANG=1033"
set "VULKAN_SDK=C:\VulkanSDK\1.4.350.0"
set "PATH=%VULKAN_SDK%\Bin;%PATH%"
cd /d D:\RollingMesh
"C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -S . -B build_msvc -G Ninja -DCMAKE_MAKE_PROGRAM="C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe" -DCMAKE_BUILD_TYPE=Release
echo CONFIG_EXIT=%errorlevel%
if errorlevel 1 exit /b 1
"C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" --build build_msvc
echo BUILD_EXIT=%errorlevel%
if errorlevel 1 exit /b 1
