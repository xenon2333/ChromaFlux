#pragma once
#include "core.hpp"
#include <windows.h>
#include <algorithm>
#include <memory>
#include <system_error>

// 独占句柄离开作用域时调用对应的 Win32 释放函数。get() 只借用句柄。
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
using Window = std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)>;

struct Screen {
    RECT bounds, work;
    std::wstring id;
};

inline BOOL CALLBACK collectScreen(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
    auto& screens = *reinterpret_cast<std::vector<Screen>*>(data);
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(monitor, &info))
        return FALSE;
    DISPLAY_DEVICEW device{};
    device.cb = sizeof device;
    EnumDisplayDevicesW(info.szDevice, 0, &device, EDD_GET_DEVICE_INTERFACE_NAME);
    Screen screen{info.rcMonitor, info.rcWork, device.DeviceID[0] ? device.DeviceID : info.szDevice};
    if (info.dwFlags & MONITORINFOF_PRIMARY)
        screens.insert(screens.begin(), screen);
    else
        screens.push_back(screen);
    return TRUE;
}

inline std::vector<Screen> displays() {
    std::vector<Screen> result;
    if (!EnumDisplayMonitors(nullptr, nullptr, collectScreen, reinterpret_cast<LPARAM>(&result)))
        result.clear();
    return result;
}

// 找不到设备时返回列表长度，调用方在访问数组前检查这个值。
inline size_t screenIndex(const std::vector<Screen>& screens, const std::wstring& id) {
    for (size_t i = 0; i < screens.size(); ++i) {
        if (screens[i].id == id)
            return i;
    }
    return screens.size();
}

inline Screen displayAt(int index) {
    auto list = displays();
    if (index < 0 || size_t(index) >= list.size())
        throw std::runtime_error("Display unavailable");
    return list[index];
}

Window embed(RECT rect);
bool shouldPause(RECT work, const Options& options);
