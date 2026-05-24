// RME Vulkan toolchain probe.
//
// Validates the full chain before investing in the real viewport:
//   - MSVC compiles against the Vulkan SDK headers
//   - links vulkan-1.lib
//   - the loader + ICD are reachable at runtime
//   - at least one Vulkan-capable physical device exists
//
// Build (from an MSVC x64 dev environment):
//   cl /std:c++20 /EHsc /I "%VULKAN_SDK%\Include" vk_probe.cpp ^
//      /link /LIBPATH:"%VULKAN_SDK%\Lib" vulkan-1.lib

#include <vulkan/vulkan.h>
#include <cstdio>
#include <vector>

int main() {
    VkApplicationInfo app{};
    app.sType              = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName   = "RME vk_probe";
    app.applicationVersion = VK_MAKE_VERSION(0, 5, 0);
    app.pEngineName        = "RollingMesh Engine";
    app.engineVersion      = VK_MAKE_VERSION(0, 5, 0);
    app.apiVersion         = VK_API_VERSION_1_3;

    VkInstanceCreateInfo ci{};
    ci.sType            = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;

    VkInstance instance = VK_NULL_HANDLE;
    VkResult r = vkCreateInstance(&ci, nullptr, &instance);
    if (r != VK_SUCCESS) {
        std::printf("[FAIL] vkCreateInstance returned %d\n", int(r));
        return 1;
    }
    std::printf("[OK] VkInstance created (Vulkan 1.3 requested)\n");

    uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance, &count, nullptr);
    if (count == 0) {
        std::printf("[FAIL] no Vulkan physical devices found\n");
        vkDestroyInstance(instance, nullptr);
        return 2;
    }

    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance, &count, devices.data());

    std::printf("[OK] %u physical device(s):\n", count);
    for (uint32_t i = 0; i < count; ++i) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(devices[i], &props);
        const char* type = "Other";
        switch (props.deviceType) {
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: type = "iGPU";    break;
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   type = "dGPU";    break;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    type = "vGPU";    break;
            case VK_PHYSICAL_DEVICE_TYPE_CPU:            type = "CPU";     break;
            default: break;
        }
        std::printf("    [%u] %-6s  API %u.%u.%u  %s\n",
                    i, type,
                    VK_VERSION_MAJOR(props.apiVersion),
                    VK_VERSION_MINOR(props.apiVersion),
                    VK_VERSION_PATCH(props.apiVersion),
                    props.deviceName);
    }

    vkDestroyInstance(instance, nullptr);
    std::printf("[OK] probe complete — toolchain validated\n");
    return 0;
}
