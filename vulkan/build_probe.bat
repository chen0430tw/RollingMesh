call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cd /d D:\RollingMesh\vulkan
cl /nologo /std:c++20 /EHsc /I "C:\VulkanSDK\1.4.350.0\Include" vk_probe.cpp /Fe:vk_probe.exe /link /LIBPATH:"C:\VulkanSDK\1.4.350.0\Lib" vulkan-1.lib
echo BUILD_EXIT=%errorlevel%
vk_probe.exe
echo RUN_EXIT=%errorlevel%
