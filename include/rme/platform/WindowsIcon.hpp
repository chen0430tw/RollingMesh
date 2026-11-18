#pragma once
#include <windows.h>

namespace rme::platform {
// Shared resource handles belong to Windows and must not be destroyed.
inline void setWindowIcon(HWND window) {
    const auto instance = GetModuleHandleW(nullptr);
    const auto load = [&](int width, int height) {
        return reinterpret_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101),
            IMAGE_ICON, width, height, LR_SHARED));
    };
    if (auto icon = load(GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON)))
        SendMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
    if (auto icon = load(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON)))
        SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
}
} // namespace rme::platform
