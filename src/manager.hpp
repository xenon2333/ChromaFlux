#pragma once
#include "ipc.hpp"
#include "settings.hpp"
#include <fstream>
#include <shlobj.h>

inline std::wstring executable() {
    wchar_t path[32768];
    DWORD size = GetModuleFileNameW(nullptr, path, std::size(path));
    if (!size || size >= std::size(path))
        throw std::runtime_error("Cannot locate ChromaFlux");
    return {path, size};
}

inline std::filesystem::path settingsPath() {
    std::filesystem::path portable = std::filesystem::path(executable()).parent_path() / L"settings.json";
    if (std::filesystem::exists(portable))
        return portable;
    wchar_t dir[MAX_PATH];
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, dir)))
        throw std::runtime_error("Cannot locate LocalAppData");
    return std::filesystem::path(dir) / L"ChromaFlux" / L"settings.json";
}

inline Settings readSettings(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path))
        return {};
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot open settings");
    std::string source(std::istreambuf_iterator<char>(input), {});
    return deserialize(source);
}

inline void writeSettings(const std::filesystem::path& path, const Settings& data) {
    std::filesystem::create_directories(path.parent_path());
    std::filesystem::path tmp = path.wstring() + L".tmp." + std::to_wstring(GetCurrentProcessId());
    std::ofstream file(tmp, std::ios::binary);
    file << serialize(data);
    file.close();
    if (!file ||
        !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        throw std::runtime_error("Cannot save settings");
    }
}

inline void setStartup(const Settings& data) {
    const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    std::wstring command = L"\"" + executable() + L"\"";
    if (data.silent)
        command += L" -silence";
    LSTATUS status;
    if (data.startup) {
        DWORD bytes = DWORD((command.size() + 1) * sizeof(wchar_t));
        status = RegSetKeyValueW(HKEY_CURRENT_USER, key, L"ChromaFluxCpp", REG_SZ, command.c_str(), bytes);
    } else {
        status = RegDeleteKeyValueW(HKEY_CURRENT_USER, key, L"ChromaFluxCpp");
    }
    if (status && (data.startup || status != ERROR_FILE_NOT_FOUND))
        throw std::system_error(status, std::system_category(), "Cannot update login settings");
}

// 每个设备 ID 对应一个子进程记录。显示器序号可能随热插拔改变。
class Supervisor {
    struct Child {
        Handle process{nullptr, CloseHandle};
        std::wstring file, excluded;
        ULONGLONG started = 0, retry = 0;
        unsigned failures = 0;
    };

    typedef std::map<std::wstring, Child> ChildMap;
    ChildMap children;

    static HWND endpoint(const std::wstring& id, const Child& child) {
        HWND target = renderer(id, GetCurrentProcessId());
        DWORD pid = 0;
        if (target)
            GetWindowThreadProcessId(target, &pid);
        return pid && pid == GetProcessId(child.process.get()) ? target : nullptr;
    }

    static void start(Child& child, size_t index, const std::wstring& id, const std::wstring& file,
                      const std::wstring& excluded) {
        std::wstring exe = executable();
        std::wstring command = L"\"" + exe + L"\" --managed " + std::to_wstring(GetCurrentProcessId());
        command += L" \"" + id + L"\"";
        command += L" -display " + std::to_wstring(index);
        command += L" -filepath \"" + file + L"\"";
        if (!excluded.empty())
            command += L" -exclude \"" + excluded + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof startup;
        PROCESS_INFORMATION info{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                            nullptr, &startup, &info)) {
            child.retry = GetTickCount64() + 30000;
            return;
        }
        CloseHandle(info.hThread);
        child.process.reset(info.hProcess);
        child.started = GetTickCount64();
        child.file = file;
        child.excluded = excluded;
    }

    static void requestStop(const std::wstring& id, const Child& child) {
        HWND target = endpoint(id, child);
        if (target)
            PostMessage(target, stopRender, 0, 0);
    }

  public:
    ~Supervisor() {
        for (ChildMap::iterator it = children.begin(); it != children.end(); ++it) {
            requestStop(it->first, it->second);
        }
    }

    // 定时器、显示器变化和用户应用设置都会触发同步。
    void sync(const Settings& data, const std::vector<Screen>& screens, bool applied = false) {
        ULONGLONG now = GetTickCount64();
        for (size_t i = 0; i < screens.size(); ++i) {
            const std::wstring& id = screens[i].id;
            if (data.screens.find(id) != data.screens.end())
                children.try_emplace(id);
        }

        for (ChildMap::iterator it = children.begin(); it != children.end(); ++it) {
            const std::wstring& id = it->first;
            Child& child = it->second;
            size_t index = screenIndex(screens, id);
            WallpaperMap::const_iterator config = data.screens.find(id);
            bool wanted = false;
            if (index < screens.size() && config != data.screens.end() && config->second.enabled) {
                std::error_code error;
                wanted = std::filesystem::is_regular_file(config->second.path, error);
            }

            if (child.process && WaitForSingleObject(child.process.get(), 0) == WAIT_OBJECT_0) {
                DWORD code = 0;
                GetExitCodeProcess(child.process.get(), &code);
                child.process.reset();
                if (code && now - child.started < 15000) {
                    child.failures = std::min(5u, child.failures + 1);
                    child.retry = now + (1000u << child.failures);
                } else
                    child.failures = 0;
            }
            if (applied) {
                child.failures = 0;
                child.retry = 0;
            }
            if (!wanted || child.excluded != data.excluded) {
                if (child.process) {
                    requestStop(id, child);
                    continue;
                }
                if (!wanted)
                    continue;
            }
            const std::wstring& file = config->second.path;
            if (!child.process) {
                if (now >= child.retry && !renderer(id))
                    start(child, index, id, file, data.excluded);
            } else if (child.file != file && changeWallpaper(endpoint(id, child), file))
                child.file = file;
        }
    }
};
