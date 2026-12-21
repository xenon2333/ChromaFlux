#pragma once
#include "desktop.hpp"

inline constexpr wchar_t panelClass[] = L"ChromaFlux.Manager.v1";
inline constexpr wchar_t renderClass[] = L"ChromaFlux.Render.v1";
inline constexpr UINT showPanel = WM_APP + 1;
inline constexpr UINT quitPanel = WM_APP + 2;
inline constexpr UINT moveRender = WM_APP + 3;
inline constexpr UINT stopRender = WM_APP + 4;
inline constexpr ULONG_PTR changeFile = 0x434601;

// 管理器使用固定名称，渲染器按设备 ID 互斥。持有句柄期间名称有效。
inline Handle lockInstance(std::wstring key) {
    std::replace(key.begin(), key.end(), L'\\', L'_');
    HANDLE h = CreateMutexW(nullptr, FALSE, (L"Local\\ChromaFlux." + key).c_str());
    if (!h)
        throw std::system_error(GetLastError(), std::system_category(), "CreateMutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(h);
        h = nullptr;
    }
    return Handle(h, CloseHandle);
}

// owner 为 0 时查找独立实例。管理器传入自身 PID，只联系自己启动的渲染器。
inline HWND renderer(const std::wstring& id, DWORD owner = 0) {
    auto name = std::to_wstring(owner) + L":" + id;
    return FindWindowExW(HWND_MESSAGE, nullptr, renderClass, name.c_str());
}

inline bool send(HWND target, UINT msg, WPARAM w = 0, LPARAM l = 0) {
    DWORD_PTR result = 0;
    return target && SendMessageTimeoutW(target, msg, w, l, SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &result) &&
           result;
}

inline bool changeWallpaper(HWND target, const std::filesystem::path& file) {
    auto path = std::filesystem::absolute(file).wstring();
    if (path.size() >= 32768 || !std::filesystem::is_regular_file(path))
        return false;
    COPYDATASTRUCT payload{changeFile, DWORD((path.size() + 1) * sizeof(wchar_t)), path.data()};
    return send(target, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&payload));
}

inline int control(const Options& options) {
    if (options.mode == Mode::quit)
        return send(FindWindowW(panelClass, nullptr), quitPanel) ? 0 : 1;
    auto target = renderer(displayAt(options.display).id);
    if (!target)
        throw std::runtime_error("Standalone renderer not found");

    bool ok;
    switch (options.mode) {
    case Mode::set:
        ok = changeWallpaper(target, options.file);
        break;
    case Mode::move:
        ok = send(target, moveRender, options.destination);
        break;
    default:
        ok = send(target, stopRender);
    }
    if (!ok)
        throw std::runtime_error("Command rejected or timed out");
    return 0;
}
