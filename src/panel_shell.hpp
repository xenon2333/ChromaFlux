#pragma once
#include "resource.h"
#include "settings.hpp"
#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <commctrl.h>
#include <wrl/client.h>
#include <set>
#include <thread>
#include <condition_variable>
#include <mutex>

namespace ui {
inline std::wstring chooseFile(HWND owner, bool program = false) {
    Microsoft::WRL::ComPtr<IFileOpenDialog> picker;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&picker))))
        throw std::runtime_error("Cannot open file picker");
    COMDLG_FILTERSPEC filters[]{
        program
            ? COMDLG_FILTERSPEC{L"应用程序", L"*.exe"}
            : COMDLG_FILTERSPEC{L"视频和图片",
                                L"*.mp4;*.mkv;*.mov;*.webm;*.avi;*.flv;*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.webp"},
        {L"所有文件", L"*.*"}};
    picker->SetFileTypes(program ? 1 : 2, filters);
    picker->SetOptions(FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_NOCHANGEDIR);
    Microsoft::WRL::ComPtr<IShellItem> item;
    PWSTR path = nullptr;
    if (FAILED(picker->Show(owner)) || FAILED(picker->GetResult(&item)) ||
        FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        return {};
    std::wstring result(path);
    CoTaskMemFree(path);
    return result;
}

inline void addProcessName(HWND list, const std::wstring& name) {
    LPARAM text = reinterpret_cast<LPARAM>(name.c_str());
    LRESULT index = SendMessage(list, LB_FINDSTRINGEXACT, -1, text);
    if (index == LB_ERR)
        index = SendMessage(list, LB_ADDSTRING, 0, text);
    SendMessage(list, LB_SETCURSEL, index, 0);
}

inline INT_PTR CALLBACK editExclusions(HWND h, UINT msg, WPARAM w, LPARAM l) {
    try {
        HWND list = GetDlgItem(h, IDC_PROCESS_LIST);
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtr(h, DWLP_USER, l);
            const std::wstring* excluded = reinterpret_cast<const std::wstring*>(l);
            std::vector<std::wstring> namesToAdd = excludedNames(*excluded);
            for (size_t i = 0; i < namesToAdd.size(); ++i)
                addProcessName(list, namesToAdd[i]);
            HWND combo = GetDlgItem(h, IDC_PROCESS_NAME);
            SendMessage(combo, CB_LIMITTEXT, 255, 0);
            SendMessage(combo, CB_SETCUEBANNER, 0, reinterpret_cast<LPARAM>(L"输入或选择进程名"));
            std::set<std::wstring> names;
            HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snapshot != INVALID_HANDLE_VALUE) {
                PROCESSENTRY32W p{};
                p.dwSize = sizeof p;
                if (Process32FirstW(snapshot, &p))
                    do {
                        if (p.th32ProcessID > 4)
                            names.insert(p.szExeFile);
                    } while (Process32NextW(snapshot, &p));
                CloseHandle(snapshot);
            }
            for (auto& s : names)
                SendMessage(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
            return TRUE;
        }
        if (msg != WM_COMMAND)
            return FALSE;
        switch (LOWORD(w)) {
        case IDC_ADD_PROCESS:
        case IDC_BROWSE_PROCESS: {
            wchar_t raw[260]{};
            GetDlgItemText(h, IDC_PROCESS_NAME, raw, std::size(raw));
            std::wstring name = LOWORD(w) == IDC_BROWSE_PROCESS
                                    ? std::filesystem::path(chooseFile(h, true)).filename().wstring()
                                    : raw;
            if (name.empty())
                return TRUE;
            if (name.find_first_of(L"<>:\"/\\|?*") != std::wstring::npos) {
                MessageBox(h, L"请输入进程文件名，例如 game.exe。", L"ChromaFlux", MB_ICONWARNING);
                return TRUE;
            }
            addProcessName(list, name);
            SetDlgItemText(h, IDC_PROCESS_NAME, L"");
            return TRUE;
        }
        case IDC_REMOVE_PROCESS:
            SendMessage(list, LB_DELETESTRING, SendMessage(list, LB_GETCURSEL, 0, 0), 0);
            return TRUE;
        case IDOK: {
            std::wstring result;
            for (int i = 0; i < SendMessage(list, LB_GETCOUNT, 0, 0); ++i) {
                std::wstring s(size_t(SendMessage(list, LB_GETTEXTLEN, i, 0)) + 1, L'\0');
                SendMessage(list, LB_GETTEXT, i, reinterpret_cast<LPARAM>(s.data()));
                if (i)
                    result += L"<,>";
                result += s.c_str();
            }
            if (result.size() > 4095) {
                MessageBox(h, L"排除列表过长，请移除部分应用。", L"ChromaFlux", MB_ICONWARNING);
                return TRUE;
            }
            *reinterpret_cast<std::wstring*>(GetWindowLongPtr(h, DWLP_USER)) = result;
            EndDialog(h, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(h, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    } catch (...) {
        EndDialog(h, IDCANCEL);
        return TRUE;
    }
}

constexpr UINT previewReady = WM_APP + 8;
using Bitmap = std::unique_ptr<std::remove_pointer_t<HBITMAP>, decltype(&DeleteObject)>;

// Only the latest selection is queued. No bitmap ownership travels in window messages.
class Preview {
    std::mutex mutex;
    std::condition_variable wake;
    std::wstring requested;
    bool pending = false, exiting = false;
    Bitmap result{nullptr, DeleteObject};
    std::thread worker;

    void run(HWND h) {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(hr))
            return;
        std::unique_lock lock(mutex);
        for (;;) {
            // 唤醒后重新检查条件，防止线程在没有任务时继续执行。
            while (!pending && !exiting) {
                wake.wait(lock);
            }
            if (exiting)
                break;
            auto path = requested;
            pending = false;
            lock.unlock();
            Microsoft::WRL::ComPtr<IShellItemImageFactory> factory;
            HBITMAP image = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory))))
                factory->GetImage({320, 200}, SIIGBF_THUMBNAILONLY, &image);
            factory.Reset();
            lock.lock();
            Bitmap bitmap(image, DeleteObject);
            if (!exiting && requested == path) {
                result = std::move(bitmap);
                PostMessage(h, previewReady, 0, 0);
            }
        }
        lock.unlock();
        CoUninitialize();
    }

  public:
    void request(HWND h, const std::wstring& path) {
        std::lock_guard lock(mutex);
        if (requested == path)
            return;
        requested = path;
        result.reset();
        pending = !path.empty();
        if (pending && !worker.joinable())
            worker = std::thread(&Preview::run, this, h);
        wake.notify_one();
    }

    Bitmap take() {
        std::lock_guard lock(mutex);
        return std::move(result);
    }

    ~Preview() {
        {
            std::lock_guard lock(mutex);
            exiting = true;
        }
        wake.notify_one();
        if (worker.joinable())
            worker.join();
    }
};
} // namespace ui
