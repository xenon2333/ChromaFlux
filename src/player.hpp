#pragma once
#include <windows.h>
#include <mpv/client.h>
#include <bit>
#include <ostream>
#include <memory>
#include <stdexcept>
#include <string>

#include <filesystem>

class MpvApi {
  protected:
    static HMODULE load() {
        wchar_t exe[32768];
        DWORD n = GetModuleFileNameW(nullptr, exe, std::size(exe));
        if (!n || n >= std::size(exe))
            throw std::runtime_error("Cannot locate ChromaFlux");
        std::filesystem::path dir = std::filesystem::path(exe).parent_path();
        const wchar_t* names[] = {L"libmpv.dll", L"libmpv-2.dll", L"mpv-2.dll"};
        for (size_t i = 0; i < std::size(names); ++i) {
            std::filesystem::path path = dir / names[i];
            if (!std::filesystem::exists(path))
                continue;
            HMODULE dll = LoadLibraryExW(path.c_str(), nullptr,
                                         LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!dll)
                throw std::runtime_error("Cannot load " + path.filename().string() +
                                         " or its dependencies (Win32 " + std::to_string(GetLastError()) +
                                         ")");
            return dll;
        }
        throw std::runtime_error("Place libmpv.dll or libmpv-2.dll next to ChromaFlux.exe");
    }

    std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> dll{load(), FreeLibrary};

    // GetProcAddress 返回通用函数指针。这里按接收变量的类型转换，再写回该变量。
    template <class FunctionPointer> void loadFunction(FunctionPointer& function, const char* name) {
        FARPROC proc = GetProcAddress(dll.get(), name);
        if (!proc)
            throw std::runtime_error(std::string("Missing export: ") + name);
        function = std::bit_cast<FunctionPointer>(proc);
    }

    // decltype(&mpv_create) 取 client.h 中声明的函数指针类型，不会调用 mpv_create。
    decltype(&mpv_create) create;
    decltype(&mpv_terminate_destroy) terminate_destroy;
    decltype(&mpv_initialize) initialize;
    decltype(&mpv_set_option_string) set_option_string;
    decltype(&mpv_set_property_string) set_property_string;
    decltype(&mpv_get_property_string) get_property_string;
    decltype(&mpv_free) free;
    decltype(&mpv_command) command;
    decltype(&mpv_wait_event) wait_event;
    decltype(&mpv_error_string) error_string;

  public:
    MpvApi() {
        loadFunction(create, "mpv_create");
        loadFunction(terminate_destroy, "mpv_terminate_destroy");
        loadFunction(initialize, "mpv_initialize");
        loadFunction(set_option_string, "mpv_set_option_string");
        loadFunction(set_property_string, "mpv_set_property_string");
        loadFunction(get_property_string, "mpv_get_property_string");
        loadFunction(free, "mpv_free");
        loadFunction(command, "mpv_command");
        loadFunction(wait_event, "mpv_wait_event");
        loadFunction(error_string, "mpv_error_string");
    }
};

class Player : private MpvApi {
    std::unique_ptr<mpv_handle, decltype(terminate_destroy)> ctx{nullptr, terminate_destroy};
    bool paused = false;

    void check(int code, const char* action) {
        if (code < 0)
            throw std::runtime_error(std::string(action) + ": " + error_string(code));
    }

    void option(const char* key, const char* value) {
        int result = set_option_string(ctx.get(), key, value);
        check(result, key);
    }

  public:
    Player(HWND window, const std::u8string& file) {
        ctx.reset(create());
        if (!ctx)
            throw std::runtime_error("mpv_create failed");
        option("wid", std::to_string(reinterpret_cast<uintptr_t>(window)).c_str());
        option("vo", "gpu");
        option("gpu-api", "d3d11");
        option("hwdec", "auto");
        option("panscan", "1");
        option("aid", "no");
        option("sid", "no");
        int osc = set_option_string(ctx.get(), "osc", "no");
        if (osc != MPV_ERROR_OPTION_NOT_FOUND)
            check(osc, "osc");
        option("input-default-bindings", "no");
        option("loop-file", "inf");
        option("image-display-duration", "inf");
        check(initialize(ctx.get()), "initialize");
        loadFile(file);
    }

    void loadFile(const std::u8string& file) {
        const char* args[]{"loadfile", reinterpret_cast<const char*>(file.c_str()), nullptr};
        check(command(ctx.get(), args), "loadfile");
    }

    void pause(bool value) {
        if (paused == value)
            return;
        check(set_property_string(ctx.get(), "pause", value ? "yes" : "no"), "pause");
        paused = value;
    }

    void report(std::ostream& output) const {
        for (auto name : {"time-pos", "duration", "pause", "current-vo", "current-gpu-context", "display-fps",
                          "estimated-vf-fps", "hwdec-current", "video-format", "width", "height", "aid",
                          "frame-drop-count"}) {
            std::unique_ptr<char, decltype(free)> value(get_property_string(ctx.get(), name), free);
            output << name << '=' << (value ? value.get() : "-") << ' ';
        }
        output << std::endl;
    }

    bool poll() {
        for (;;) {
            mpv_event* event = wait_event(ctx.get(), 0);
            switch (event->event_id) {
            case MPV_EVENT_NONE:
                return true;
            case MPV_EVENT_SHUTDOWN:
                return false;
            case MPV_EVENT_END_FILE: {
                mpv_event_end_file* end = static_cast<mpv_event_end_file*>(event->data);
                if (end->reason == MPV_END_FILE_REASON_ERROR)
                    check(end->error, "playback");
                if (end->reason == MPV_END_FILE_REASON_EOF || end->reason == MPV_END_FILE_REASON_QUIT)
                    return false;
                break;
            }
            default:
                break;
            }
        }
    }
};
