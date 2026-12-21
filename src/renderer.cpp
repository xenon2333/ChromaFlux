#include "app.hpp"
#include "ipc.hpp"
#include "player.hpp"
#include <atomic>
#include <iostream>

namespace {
std::atomic_bool stopping{};

BOOL WINAPI interrupt(DWORD signal) {
    if (signal != CTRL_C_EVENT && signal != CTRL_BREAK_EVENT)
        return FALSE;
    stopping = true;
    return TRUE;
}

// 消息窗口在整个渲染循环中有效。Explorer 重启时只重建画面窗口和播放器。
class Renderer {
    Options options;
    Screen screen;
    Handle lock;
    Window view{nullptr, DestroyWindow};
    std::unique_ptr<Player> player;
    bool reload = false;
    bool relocate = false;

    std::wstring title() const { return std::to_wstring(options.owner) + L":" + screen.id; }

    void detach() {
        player.reset();
        view.reset();
    }

    bool refresh() {
        std::vector<Screen> list = displays();
        size_t index = screenIndex(list, screen.id);
        if (index == list.size()) {
            detach();
            return true;
        }
        const Screen& current = list[index];
        if (relocate || !EqualRect(&current.bounds, &screen.bounds) || !IsWindow(view.get()) ||
            !IsWindow(GetParent(view.get()))) {
            detach();
            try {
                view = embed(current.bounds);
            } catch (const std::exception& e) {
                if (options.diagnostics)
                    std::cerr << e.what() << '\n';
                return true;
            }
            player = std::make_unique<Player>(view.get(), options.file.u8string());
            relocate = reload = false;
        } else if (reload) {
            player->loadFile(options.file.u8string());
            reload = false;
        }
        screen = current;
        if (!player->poll())
            return false;
        player->pause(shouldPause(screen.work, options));
        if (options.diagnostics)
            player->report(std::cerr);
        return true;
    }

    static LRESULT CALLBACK dispatch(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
        try {
            Renderer* self = reinterpret_cast<Renderer*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
            if (!self)
                return DefWindowProc(hwnd, message, w, l);
            if (message == stopRender || message == WM_CLOSE) {
                stopping = true;
                return TRUE;
            }
            if (message == moveRender && !self->options.owner) {
                Screen next = displayAt(int(w));
                if (next.id == self->screen.id)
                    return TRUE;
                Handle nextLock = lockInstance(next.id);
                if (!nextLock)
                    return FALSE;
                self->lock = std::move(nextLock);
                self->screen = std::move(next);
                self->relocate = true;
                SetWindowText(hwnd, self->title().c_str());
                return TRUE;
            }
            if (message == WM_COPYDATA && l) {
                const COPYDATASTRUCT& data = *reinterpret_cast<const COPYDATASTRUCT*>(l);
                if (data.dwData != changeFile || !data.lpData || data.cbData < 4 || data.cbData > 65536 ||
                    data.cbData % sizeof(wchar_t))
                    return FALSE;
                std::wstring path(static_cast<wchar_t*>(data.lpData), data.cbData / sizeof(wchar_t));
                if (path.find(L'\0') != path.size() - 1)
                    return FALSE;
                path.pop_back();
                if (!std::filesystem::path(path).is_absolute() || !std::filesystem::is_regular_file(path))
                    return FALSE;
                self->options.file = path;
                self->reload = true;
                return TRUE;
            }
            return DefWindowProc(hwnd, message, w, l);
        } catch (...) {
            return FALSE;
        }
    }

  public:
    explicit Renderer(Options config)
        : options(std::move(config)), screen(displayAt(options.display)), lock(lockInstance(screen.id)) {
        if (!lock)
            throw std::runtime_error("Display lock unavailable");
        if (options.owner && options.device != screen.id)
            throw std::runtime_error("Display layout changed");
    }

    int run() {
        Handle owner(options.owner ? OpenProcess(SYNCHRONIZE, FALSE, options.owner) : nullptr, CloseHandle);
        if (options.owner && !owner)
            return 1;
        WNDCLASS wc{};
        wc.lpfnWndProc = dispatch;
        wc.hInstance = GetModuleHandle(nullptr);
        wc.lpszClassName = renderClass;
        if (!RegisterClass(&wc))
            throw std::runtime_error("Cannot register renderer");
        Window endpoint(CreateWindowEx(0, renderClass, title().c_str(), 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                       wc.hInstance, nullptr),
                        DestroyWindow);
        if (!endpoint || !SetTimer(endpoint.get(), 1, 500, nullptr))
            throw std::runtime_error("Renderer timer failed");
        SetWindowLongPtr(endpoint.get(), GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        SetConsoleCtrlHandler(interrupt, TRUE);
        if (!refresh())
            return 1;
        MSG msg{};
        while (!stopping && GetMessage(&msg, nullptr, 0, 0) > 0) {
            if (msg.hwnd == endpoint.get() && msg.message == WM_TIMER) {
                if (owner && WaitForSingleObject(owner.get(), 0) != WAIT_TIMEOUT)
                    break;
                if (!stopping && !refresh())
                    break;
            } else {
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }
        }
        return 0;
    }
};
} // namespace

int runRenderer(Options options) {
    return Renderer(std::move(options)).run();
}
