#include "app.hpp"
#include "resource.h"
#include "manager.hpp"
#include "player.hpp"
#include "panel_shell.hpp"
#include "panel_draw.hpp"
#include <windowsx.h>
#include <shellapi.h>

namespace {
using namespace ui;
namespace fs = std::filesystem;
constexpr UINT trayMessage = WM_APP + 9;
constexpr UINT pickScreen = WM_APP + 11;

struct Panel {
    HWND hwnd{};
    const fs::path configPath = settingsPath();
    const bool portable = configPath.parent_path() == fs::path(executable()).parent_path();
    // 编辑只改 draft。应用成功后更新 saved，并把路径解析为绝对路径交给 active。
    Settings saved = readSettings(configPath);
    Settings draft = saved;
    Settings active = resolvedSettings(saved, configPath.parent_path());
    Supervisor supervisor;
    std::vector<Screen> screens;
    size_t current = 0;
    Theme theme;
    Canvas canvas;
    Preview preview;
    Bitmap image{nullptr, DeleteObject};
    std::wstring previewPath, status;
    std::string playerError;
    NOTIFYICONDATAW tray{};
    const UINT explorerRestart = RegisterWindowMessage(L"TaskbarCreated");
    float scale = 1;
    HWND hot{};

    int px(float v) const { return int(v * scale + .5f); }

    HWND child(int id) const { return GetDlgItem(hwnd, id); }

    std::wstring selection() const { return current < screens.size() ? screens[current].id : L""; }

    Wallpaper wallpaper() const {
        WallpaperMap::const_iterator it = draft.screens.find(selection());
        return it == draft.screens.end() ? Wallpaper{} : it->second;
    }

    void repaint() { RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN); }

    void update() {
        for (int id : {IDC_MONITORS, IDC_ENABLED, IDC_OPTIONS, IDC_WALLPAPER})
            EnableWindow(child(id), !screens.empty());
        EnableWindow(child(IDC_SILENT), draft.startup);
        Wallpaper item = wallpaper();
        auto path = IsWindowVisible(hwnd) && !item.path.empty()
                        ? (configPath.parent_path() / item.path).lexically_normal().wstring()
                        : L"";
        if (path != previewPath) {
            image.reset();
            previewPath = path;
            preview.request(hwnd, path);
        }
        auto caption = L"显示器 " + std::to_wstring(current) + (item.enabled ? L"，已启用" : L"，已关闭");
        SetWindowText(child(IDC_MONITORS), caption.c_str());
        SetWindowText(child(IDC_WALLPAPER), item.path.empty() ? L"选择壁纸文件" : item.path.c_str());
        repaint();
    }

    bool sameLayout(const std::vector<Screen>& next) const {
        if (next.size() != screens.size())
            return false;
        for (size_t i = 0; i < screens.size(); ++i) {
            if (next[i].id != screens[i].id)
                return false;
            if (!EqualRect(&next[i].bounds, &screens[i].bounds))
                return false;
        }
        return true;
    }

    void refresh() {
        std::vector<Screen> next = displays();
        if (sameLayout(next))
            return;
        std::wstring id = selection();
        screens.swap(next);
        current = 0;
        for (size_t i = 0; i < screens.size(); ++i)
            if (screens[i].id == id)
                current = i;
        update();
    }

    void place(int id, int left, int top, int width, int height) {
        int x = px(left);
        int y = px(top);
        MoveWindow(child(id), x, y, px(left + width) - x, px(top + height) - y, FALSE);
    }

    // 布局和绘制使用同一套逻辑坐标，命中测试通过 px 转成客户区像素。
    void layout(RECT* suggested = nullptr) {
        MONITORINFO monitor{};
        monitor.cbSize = sizeof monitor;
        GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
        RECT work = monitor.rcWork;
        UINT dpi = GetDpiForWindow(hwnd);
        RECT frame{};
        AdjustWindowRectExForDpi(&frame, GetWindowLong(hwnd, GWL_STYLE), FALSE,
                                 GetWindowLong(hwnd, GWL_EXSTYLE), dpi);
        int dx = frame.right - frame.left, dy = frame.bottom - frame.top;
        scale = std::min(
            {dpi / 96.f, (work.right - work.left - dx) / 568.f, (work.bottom - work.top - dy) / 566.f});
        int width = px(568) + dx, height = px(566) + dy;
        int x = suggested ? suggested->left : (work.left + work.right - width) / 2;
        int y = suggested ? suggested->top : (work.top + work.bottom - height) / 2;
        SetWindowPos(hwnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        place(IDC_MONITORS, 22, 42, 524, 124);
        place(IDC_OPTIONS, 506, 171, 40, 30);
        place(IDC_ENABLED, 22, 206, 524, 44);
        place(IDC_WALLPAPER, 22, 254, 524, 76);
        place(IDC_STARTUP, 22, 368, 524, 44);
        place(IDC_SILENT, 22, 416, 524, 44);
        place(IDC_EXCLUSIONS, 22, 464, 524, 44);
        place(IDM_EXIT, 22, 520, 90, 34);
        place(IDCANCEL, 358, 520, 90, 34);
        place(IDOK, 456, 520, 90, 34);
        repaint();
    }

    Box monitorBox(size_t i) const {
        RECT all = screens.front().bounds;
        for (auto& s : screens)
            UnionRect(&all, &all, &s.bounds);
        auto b = screens[i].bounds;
        float ratio = std::min(490.f / (all.right - all.left), 88.f / (all.bottom - all.top));
        float x = 262 - (all.left + all.right) * ratio / 2, y = 52 - (all.top + all.bottom) * ratio / 2;
        return {x + b.left * ratio + 2, y + b.top * ratio + 2, x + b.right * ratio - 2,
                y + b.bottom * ratio - 2};
    }

    void pick(POINT pt) {
        for (size_t i = 0; i < screens.size(); ++i) {
            auto b = monitorBox(i);
            if (pt.x >= px(b.left) && pt.x <= px(b.right) && pt.y >= px(b.top) && pt.y <= px(b.bottom)) {
                current = i;
                update();
                return;
            }
        }
    }

    void drawMap() {
        auto& t = theme;
        if (screens.empty()) {
            canvas.text(L"未检测到显示器", {0, 0, 524, 124}, t.muted, Canvas::Body, true);
            return;
        }
        for (size_t i = 0; i < screens.size(); ++i) {
            auto b = monitorBox(i);
            bool selected = i == current;
            canvas.rect(b, 5, selected ? mix(t.card, t.accent, .14f) : t.bg, selected ? t.accent : t.edge,
                        selected ? 2 : 1);
            if (selected && image) {
                canvas.image(image.get(), {b.left + 3, b.top + 3, b.right - 3, b.bottom - 3});
                float x = (b.left + b.right) / 2, y = (b.top + b.bottom) / 2;
                canvas.rect({x - 15, y - 15, x + 15, y + 15}, 15, t.accent, t.accent, 0);
            }
            canvas.text(std::to_wstring(i), b, selected && image ? t.onAccent : t.ink, Canvas::Heading, true);
        }
        auto b = screens[current].bounds;
        std::wstring label = current ? L"副显示器" : L"主显示器";
        label += L"  ·  " + std::to_wstring(b.right - b.left) + L" × " + std::to_wstring(b.bottom - b.top);
        canvas.text(label, {0, 96, 524, 122}, t.muted, Canvas::Small, true);
    }

    void draw(const DRAWITEMSTRUCT& d) {
        int id = d.CtlID;
        auto& t = theme;
        auto& c = canvas;
        float w = d.rcItem.right / scale, h = d.rcItem.bottom / scale, y = h / 2;
        bool disabled = d.itemState & ODS_DISABLED, pressed = d.itemState & ODS_SELECTED;
        bool hover = hot == d.hwndItem && !disabled;
        Color fill = mix(t.card, t.ink, pressed ? .09f : hover ? .035f : 0.f);
        Color ink = disabled ? mix(t.ink, t.bg, .55f) : t.ink;
        bool primary = id == IDOK;
        if (primary)
            fill = mix(t.accent, t.onAccent, pressed ? .20f : hover ? .10f : 0.f);
        bool focus = (d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT);
        c.begin(d.hDC, d.rcItem, scale, t.bg);
        c.rect({1, 1, w - 1, h - 1}, h > 40 ? 7 : 5, fill,
               focus     ? t.ink
               : primary ? t.accent
                         : t.edge,
               focus ? 2 : 1);
        if (id == IDC_MONITORS)
            drawMap();
        else if (id == IDC_WALLPAPER) {
            auto path = fs::path(wallpaper().path);
            Box thumb{14, 11, 110, h - 11};
            if (image)
                c.image(image.get(), thumb);
            else {
                c.rect(thumb, 4, mix(t.card, t.accent, .085f), t.edge, 0);
                c.text(L"\ue91b", thumb, t.accent, Canvas::Icon, true);
            }
            c.text(path.empty() ? L"选择视频或图片" : path.filename().wstring(), {124, 13, w - 112, 38}, ink,
                   Canvas::Bold);
            c.text(path.empty() ? L"也可以将文件拖到显示器上" : path.wstring(), {124, 38, w - 112, 61},
                   t.muted, Canvas::Small);
            c.rect({w - 102, y - 15, w - 16, y + 15}, 4, t.card, t.edge);
            c.text(path.empty() ? L"选择文件" : L"更换壁纸", {w - 102, 0, w - 16, h}, ink, Canvas::Body,
                   true);
        } else if (id == IDC_ENABLED || id == IDC_STARTUP || id == IDC_SILENT || id == IDC_EXCLUSIONS) {
            const wchar_t* icon;
            const wchar_t* label;
            bool on = false;
            if (id == IDC_ENABLED) {
                icon = L"\ue7f4";
                label = L"启用选中屏幕壁纸";
                on = wallpaper().enabled;
            } else if (id == IDC_STARTUP) {
                icon = L"\ue7e8";
                label = L"登录时自动启动";
                on = draft.startup;
            } else if (id == IDC_SILENT) {
                icon = L"\ue890";
                label = L"自动启动时隐藏面板";
                on = draft.silent;
            } else {
                icon = L"\ue769";
                label = L"暂停排除列表";
            }
            c.text(icon, {14, 0, 38, h}, ink, Canvas::Icon, true);
            c.text(label, {50, 0, w - 140, h}, ink);
            if (id == IDC_EXCLUSIONS) {
                c.text(std::to_wstring(excludedNames(draft.excluded).size()) + L" 个应用",
                       {w - 120, 0, w - 39, h}, t.muted, Canvas::Small, true);
                c.text(L"\ue76c", {w - 39, 0, w - 12, h}, ink, Canvas::Icon, true);
            } else {
                Color color = on ? t.accent : t.muted;
                if (disabled)
                    color = ink;
                c.text(on ? L"开" : L"关", {w - 90, 0, w - 64, h}, disabled ? ink : t.muted, Canvas::Small,
                       true);
                c.rect({w - 56, y - 10, w - 16, y + 10}, 10, on ? color : fill, color);
                float x = w - (on ? 26 : 46);
                c.rect({x - 6, y - 6, x + 6, y + 6}, 6, on ? t.onAccent : color, color, 0);
            }
        } else {
            const wchar_t* label = L"\ue712";
            if (id == IDOK)
                label = L"应用";
            else if (id == IDCANCEL)
                label = L"隐藏";
            else if (id == IDM_EXIT)
                label = L"退出程序";
            c.text(label, {0, 0, w, h}, primary ? t.onAccent : ink,
                   id == IDC_OPTIONS ? Canvas::Icon : Canvas::Body, true);
        }
        c.end(d.hwndItem);
    }

    void paint() {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT r{};
        GetClientRect(hwnd, &r);
        try {
            canvas.begin(dc, r, scale, theme.bg);
            canvas.text(L"显示器", {23, 2, 200, 42}, theme.ink, Canvas::Heading);
            canvas.text(portable ? L"便携模式" : L"用户配置", {489, 2, 545, 42}, theme.muted, Canvas::Small,
                        true);
            canvas.text(L"壁纸设置", {23, 166, 320, 206}, theme.ink, Canvas::Bold);
            canvas.text(L"常规设置", {23, 330, 320, 368}, theme.ink, Canvas::Bold);
            auto message = status.empty() && draft != saved ? L"有未应用的更改" : status;
            if (!playerError.empty())
                message = L"播放库不可用，请检查 DLL 后应用";
            canvas.text(message, {124, 520, 350, 554}, theme.muted, Canvas::Small);
            canvas.end(hwnd);
        } catch (...) {
            EndPaint(hwnd, &ps);
            throw;
        }
        EndPaint(hwnd, &ps);
    }

    void setFile(const std::wstring& id, const fs::path& file) {
        if (id.empty() || file.empty())
            return;
        if (!fs::is_regular_file(file))
            throw std::invalid_argument("Select a local media file");
        draft.screens[id] = {true, portable ? portablePath(file, configPath.parent_path()) : file.wstring()};
        status.clear();
        update();
    }

    // 先校验文件和播放库。写入配置后若更新启动项失败，尝试写回旧配置。
    void apply() {
        Settings next = resolvedSettings(draft, configPath.parent_path());
        bool needsPlayer = false;
        for (size_t i = 0; i < screens.size(); ++i) {
            WallpaperMap::const_iterator it = next.screens.find(screens[i].id);
            if (it == next.screens.end() || !it->second.enabled)
                continue;
            if (!fs::is_regular_file(it->second.path)) {
                current = i;
                update();
                MessageBox(hwnd, L"请为当前显示器选择有效的壁纸文件。", L"ChromaFlux", MB_ICONWARNING);
                return;
            }
            needsPlayer = true;
        }
        if (needsPlayer) {
            MpvApi check;
        }
        writeSettings(configPath, draft);
        try {
            if (draft.startup || saved.startup)
                setStartup(draft);
        } catch (...) {
            writeSettings(configPath, saved);
            throw;
        }
        saved = draft;
        active = std::move(next);
        playerError.clear();
        supervisor.sync(active, screens, true);
        status = L"设置已保存";
        update();
    }

    void addTray() {
        tray.cbSize = sizeof tray;
        tray.hWnd = hwnd;
        tray.uID = 1;
        tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        tray.uCallbackMessage = trayMessage;
        tray.hIcon = LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_CHROMAFLUX));
        wcscpy_s(tray.szTip, L"ChromaFlux");
        Shell_NotifyIconW(NIM_ADD, &tray);
    }

    void menu(bool fromTray) {
        POINT p{};
        HMENU m = CreatePopupMenu();
        if (fromTray) {
            GetCursorPos(&p);
            AppendMenu(m, MF_STRING, IDM_SHOW_PANEL, L"打开控制面板");
            AppendMenu(m, MF_STRING, IDM_OPEN_CONFIG, L"打开配置目录");
            AppendMenu(m, MF_SEPARATOR, 0, nullptr);
            AppendMenu(m, MF_STRING, IDM_EXIT, L"退出程序");
        } else {
            RECT r{};
            GetWindowRect(child(IDC_OPTIONS), &r);
            p = {r.right, r.bottom};
            AppendMenu(m, MF_STRING, IDM_RESET_SCREEN, L"重置此屏");
            AppendMenu(m, MF_STRING, IDM_RESET_ALL, L"重置所有显示器…");
            AppendMenu(m, MF_STRING, IDM_OPEN_CONFIG, L"打开配置目录");
        }
        SetForegroundWindow(hwnd);
        auto result =
            TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        PostMessage(hwnd, WM_NULL, 0, 0);
        if (result)
            command(result);
    }

    void show(bool visible) {
        if (visible) {
            ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
        } else {
            ShowWindow(hwnd, SW_HIDE);
            canvas.release();
        }
        update();
    }

    void command(int id) {
        status.clear();
        switch (id) {
        case IDC_MONITORS:
            if (!screens.empty())
                current = (current + 1) % screens.size();
            break;
        case IDC_ENABLED:
            if (!screens.empty())
                draft.screens[selection()].enabled = !wallpaper().enabled;
            break;
        case IDC_OPTIONS:
            menu(false);
            return;
        case IDM_RESET_ALL:
            if (MessageBox(hwnd, L"重置所有屏幕的壁纸设置？", L"ChromaFlux", MB_YESNO | MB_ICONQUESTION) ==
                IDYES)
                draft.screens.clear();
            break;
        case IDC_WALLPAPER: {
            auto target = selection();
            setFile(target, chooseFile(hwnd));
            return;
        }
        case IDC_EXCLUSIONS:
            DialogBoxParam(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDD_EXCLUSIONS), hwnd, editExclusions,
                           reinterpret_cast<LPARAM>(&draft.excluded));
            break;
        case IDC_STARTUP:
            draft.startup = !draft.startup;
            break;
        case IDC_SILENT:
            if (draft.startup)
                draft.silent = !draft.silent;
            break;
        case IDM_EXIT:
            PostQuitMessage(0);
            return;
        case IDM_SHOW_PANEL:
            show(true);
            return;
        case IDM_OPEN_CONFIG:
            fs::create_directories(configPath.parent_path());
            ShellExecute(hwnd, L"open", configPath.parent_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        case IDM_RESET_SCREEN:
            draft.screens.erase(selection());
            break;
        case IDOK:
            apply();
            return;
        case IDCANCEL:
            show(false);
            return;
        default:
            return;
        }
        update();
    }

    static LRESULT CALLBACK button(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
        auto& p = *reinterpret_cast<Panel*>(data);
        if (msg == WM_MOUSEMOVE && p.hot != h) {
            p.hot = h;
            TRACKMOUSEEVENT event{sizeof event, TME_LEAVE, h, 0};
            TrackMouseEvent(&event);
            InvalidateRect(h, nullptr, FALSE);
        } else if (msg == WM_MOUSELEAVE) {
            if (p.hot == h)
                p.hot = nullptr;
            InvalidateRect(h, nullptr, FALSE);
        } else if (GetDlgCtrlID(h) == IDC_MONITORS && (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK)) {
            SetFocus(h);
            SendMessage(p.hwnd, pickScreen, 0, l);
            return 0;
        }
        return DefSubclassProc(h, msg, w, l);
    }

    // WM_INITDIALOG 保存 runManager 栈上的 Panel 指针，窗口先于 Panel 销毁。
    static INT_PTR CALLBACK dialog(HWND h, UINT msg, WPARAM w, LPARAM l) {
        try {
            if (msg == WM_INITDIALOG) {
                SetWindowLongPtr(h, DWLP_USER, l);
                return TRUE;
            }
            Panel* p = reinterpret_cast<Panel*>(GetWindowLongPtr(h, DWLP_USER));
            if (!p || !p->hwnd)
                return FALSE;
            if (msg == p->explorerRestart && msg) {
                p->addTray();
                return TRUE;
            }
            switch (msg) {
            case WM_PAINT:
                p->paint();
                return TRUE;
            case WM_ERASEBKGND:
                return TRUE;
            case WM_DRAWITEM:
                p->draw(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
                return TRUE;
            case WM_SETTINGCHANGE:
            case WM_THEMECHANGED:
            case WM_DWMCOLORIZATIONCOLORCHANGED:
                p->theme.update(h);
                p->repaint();
                return FALSE;
            case WM_DPICHANGED:
                p->layout(reinterpret_cast<RECT*>(l));
                return TRUE;
            case pickScreen:
                p->pick({GET_X_LPARAM(l), GET_Y_LPARAM(l)});
                return TRUE;
            case WM_DROPFILES: {
                auto drop = reinterpret_cast<HDROP>(w);
                POINT pt{};
                DragQueryPoint(drop, &pt);
                MapWindowPoints(h, p->child(IDC_MONITORS), &pt, 1);
                wchar_t path[32768]{};
                DragQueryFile(drop, 0, path, std::size(path));
                DragFinish(drop);
                p->pick(pt);
                p->setFile(p->selection(), path);
                return TRUE;
            }
            case previewReady:
                if (auto result = p->preview.take()) {
                    p->image = std::move(result);
                    p->repaint();
                }
                return TRUE;
            case trayMessage:
                if (l == WM_LBUTTONUP)
                    p->show(!IsWindowVisible(h) || IsIconic(h));
                if (l == WM_RBUTTONUP)
                    p->menu(true);
                return TRUE;
            case WM_CLOSE:
                p->show(false);
                return TRUE;
            case WM_COMMAND:
                p->command(LOWORD(w));
                return TRUE;
            case WM_TIMER:
            case WM_DISPLAYCHANGE:
                p->refresh();
                p->supervisor.sync(p->active, p->screens);
                return TRUE;
            case showPanel:
                p->show(true);
                return TRUE;
            case quitPanel:
                SetWindowLongPtr(h, DWLP_MSGRESULT, TRUE);
                PostQuitMessage(0);
                return TRUE;
            case WM_DESTROY:
                Shell_NotifyIconW(NIM_DELETE, &p->tray);
                return FALSE;
            }
            return FALSE;
        } catch (const std::exception& e) {
            MessageBoxA(h, e.what(), "ChromaFlux", MB_ICONERROR);
            return TRUE;
        }
    }
};
} // namespace

int runManager(bool silent) {
    try {
        auto lock = lockInstance(L"Manager");
        if (!lock) {
            if (silent)
                return 0;
            for (int i = 0; i < 20; ++i) {
                if (auto prev = FindWindow(panelClass, nullptr))
                    return PostMessage(prev, showPanel, 0, 0) ? 0 : 1;
                Sleep(50);
            }
            return 1;
        }
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
            throw std::runtime_error("COM unavailable");

        struct Cleanup {
            ~Cleanup() { CoUninitialize(); }
        } cleanup;

        INITCOMMONCONTROLSEX controls{sizeof controls, ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&controls);
        WNDCLASS wc{};
        wc.hInstance = GetModuleHandle(nullptr);
        wc.lpszClassName = panelClass;
        wc.lpfnWndProc = DefDlgProc;
        wc.cbWndExtra = DLGWINDOWEXTRA;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hIcon = LoadIcon(wc.hInstance, MAKEINTRESOURCE(IDI_CHROMAFLUX));
        if (!RegisterClass(&wc))
            throw std::runtime_error("Cannot register control panel");
        Panel panel;
        Window window(CreateDialogParam(wc.hInstance, MAKEINTRESOURCE(IDD_PANEL), nullptr, Panel::dialog,
                                        reinterpret_cast<LPARAM>(&panel)),
                      DestroyWindow);
        if (!window)
            throw std::system_error(GetLastError(), std::system_category(), "CreateDialog");
        HWND h = panel.hwnd = window.get();
        for (HWND b = GetWindow(h, GW_CHILD); b; b = GetWindow(b, GW_HWNDNEXT))
            SetWindowSubclass(b, Panel::button, 1, reinterpret_cast<DWORD_PTR>(&panel));
        panel.theme.update(h);
        panel.layout();
        panel.refresh();
        panel.addTray();
        DragAcceptFiles(h, TRUE);
        if (panel.active.hasEnabledWallpaper()) {
            try {
                MpvApi check;
            } catch (const std::exception& e) {
                panel.playerError = e.what();
                panel.active.screens.clear();
            }
        }
        panel.supervisor.sync(panel.active, panel.screens);
        if (!SetTimer(h, 1, 3000, nullptr))
            throw std::runtime_error("Manager timer failed");
        panel.show(!silent);
        if (!silent && !panel.playerError.empty())
            MessageBoxA(h, panel.playerError.c_str(), "ChromaFlux", MB_ICONERROR);
        MSG msg{};
        while (GetMessage(&msg, nullptr, 0, 0) > 0) {
            if (IsDialogMessage(h, &msg))
                continue;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        return 0;
    } catch (const std::exception& e) {
        if (!silent)
            MessageBoxA(nullptr, e.what(), "ChromaFlux", MB_ICONERROR);
        return 1;
    }
}
