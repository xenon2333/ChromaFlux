#include "desktop.hpp"
#include <dwmapi.h>

namespace {
// 先查图标窗口后面的 WorkerW，找不到时再查 Progman 的子窗口。
BOOL CALLBACK findWorker(HWND top, LPARAM data) {
    if (!FindWindowEx(top, nullptr, L"SHELLDLL_DefView", nullptr))
        return TRUE;
    *reinterpret_cast<HWND*>(data) = FindWindowEx(nullptr, top, L"WorkerW", nullptr);
    return FALSE;
}
} // namespace

Window embed(RECT rect) {
    HWND shell = FindWindow(L"Progman", nullptr);
    if (!shell)
        throw std::runtime_error("Progman unavailable");
    SendMessageTimeout(shell, 0x052c, 0xd, 1, SMTO_ABORTIFHUNG, 1000, nullptr);
    HWND host = nullptr;
    EnumWindows(findWorker, reinterpret_cast<LPARAM>(&host));
    // Newer Explorer versions place WorkerW inside Progman.
    const bool layered = !host;
    if (layered)
        host = FindWindowEx(shell, nullptr, L"WorkerW", nullptr);
    if (!host)
        throw std::runtime_error("WorkerW unavailable");
    ShowWindowAsync(host, SW_SHOWNOACTIVATE);
    POINT origin{rect.left, rect.top};
    if (!ScreenToClient(host, &origin))
        throw std::runtime_error("Cannot map monitor coordinates");
    Window window(CreateWindowEx(layered ? WS_EX_LAYERED : 0, L"STATIC", L"ChromaFlux Render",
                                 WS_CHILD | WS_CLIPCHILDREN, origin.x, origin.y, rect.right - rect.left,
                                 rect.bottom - rect.top, host, nullptr, GetModuleHandle(nullptr), nullptr),
                  DestroyWindow);
    if (!window)
        throw std::system_error(GetLastError(), std::system_category(), "CreateWindowEx");
    if (layered && !SetLayeredWindowAttributes(window.get(), 0, 255, LWA_ALPHA))
        throw std::system_error(GetLastError(), std::system_category(), "SetLayeredWindowAttributes");
    ShowWindow(window.get(), SW_SHOWNOACTIVATE);
    return window;
}

namespace {
// EnumWindows 遇到第一个覆盖工作区的窗口就停止，包括排除列表中的窗口。
struct Coverage {
    RECT work;
    const std::vector<std::wstring>& exclude;
    bool covered = false;
};

bool excluded(HWND hwnd, const std::vector<std::wstring>& names) {
    if (names.empty())
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return false;
    wchar_t path[32768];
    DWORD size = std::size(path);
    bool ok = QueryFullProcessImageName(process, 0, path, &size);
    CloseHandle(process);
    if (!ok)
        return false;
    auto name = wcsrchr(path, L'\\');
    for (const auto& item : names)
        if (!_wcsicmp(name ? name + 1 : path, item.c_str()))
            return true;
    return false;
}

BOOL CALLBACK inspect(HWND hwnd, LPARAM data) {
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd))
        return TRUE;
    wchar_t cls[128]{};
    GetClassName(hwnd, cls, std::size(cls));
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW"))
        return FALSE;
    DWORD cloaked = 0;
    DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked)
        return TRUE;
    RECT bounds{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof bounds)) &&
        !GetWindowRect(hwnd, &bounds))
        return TRUE;
    auto& state = *reinterpret_cast<Coverage*>(data);
    if (!covers(bounds, state.work))
        return TRUE;
    state.covered = !excluded(hwnd, state.exclude);
    return FALSE;
}

} // namespace

bool shouldPause(RECT work, const Options& options) {
    HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop)
        return true;
    wchar_t name[128]{};
    DWORD bytes = 0;
    bool active =
        GetUserObjectInformation(desktop, UOI_NAME, name, sizeof name, &bytes) && !_wcsicmp(name, L"Default");
    CloseDesktop(desktop);
    if (!active)
        return true;
    Coverage state{work, options.exclude};
    EnumWindows(inspect, reinterpret_cast<LPARAM>(&state));
    return state.covered;
}
