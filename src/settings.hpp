#pragma once
#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>
#include <nlohmann/json.hpp>
#include <vector>

struct Wallpaper {
    bool enabled = false;
    std::wstring path;

    bool operator==(const Wallpaper& other) const { return enabled == other.enabled && path == other.path; }
};

typedef std::map<std::wstring, Wallpaper> WallpaperMap;

struct Settings {
    bool startup = false;
    bool silent = false;
    std::wstring excluded;
    WallpaperMap screens;

    bool hasEnabledWallpaper() const {
        for (WallpaperMap::const_iterator it = screens.begin(); it != screens.end(); ++it) {
            if (it->second.enabled)
                return true;
        }
        return false;
    }

    bool operator==(const Settings& other) const {
        return startup == other.startup && silent == other.silent && excluded == other.excluded &&
               screens == other.screens;
    }

    bool operator!=(const Settings& other) const { return !(*this == other); }
};

inline std::string utf8(const std::wstring& text) {
    std::u8string bytes = std::filesystem::path(text).u8string();
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

inline std::wstring wide(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end())).wstring();
}

inline std::vector<std::wstring> excludedNames(const std::wstring& raw) {
    std::vector<std::wstring> names;
    for (size_t pos = 0; pos < raw.size();) {
        size_t end = raw.find(L"<,>", pos);
        if (end != pos)
            names.push_back(raw.substr(pos, end - pos));
        if (end == std::wstring::npos)
            break;
        pos = end + 3;
    }
    return names;
}

inline std::wstring portablePath(const std::filesystem::path& path, const std::filesystem::path& base) {
    std::filesystem::path relative = path.lexically_relative(base);
    if (relative.empty() || *relative.begin() == L"..")
        return path.wstring();
    return relative.wstring();
}

inline Settings resolvedSettings(Settings settings, const std::filesystem::path& base) {
    for (WallpaperMap::iterator it = settings.screens.begin(); it != settings.screens.end(); ++it) {
        Wallpaper& screen = it->second;
        if (!screen.path.empty())
            screen.path = (base / screen.path).lexically_normal().wstring();
    }
    return settings;
}

inline std::string serialize(const Settings& data) {
    nlohmann::json root = nlohmann::json::object();
    root["startup"] = data.startup;
    root["silent"] = data.silent;

    root["excluded"] = nlohmann::json::array();
    std::vector<std::wstring> names = excludedNames(data.excluded);
    for (size_t i = 0; i < names.size(); ++i) {
        root["excluded"].push_back(utf8(names[i]));
    }

    root["screens"] = nlohmann::json::object();
    for (WallpaperMap::const_iterator it = data.screens.begin(); it != data.screens.end(); ++it) {
        const std::wstring& id = it->first;
        const Wallpaper& wallpaper = it->second;
        nlohmann::json& screen = root["screens"][utf8(id)];
        screen["enabled"] = wallpaper.enabled;
        screen["path"] = utf8(wallpaper.path);
    }
    return root.dump(2) + "\n";
}

inline Settings deserialize(const std::string& source) {
    try {
        const nlohmann::json root = nlohmann::json::parse(source);
        Settings data;
        data.startup = root.value("startup", false);
        data.silent = root.value("silent", false);
        if (root.contains("excluded") && root.at("excluded").is_array()) {
            const nlohmann::json& entries = root.at("excluded");
            for (size_t i = 0; i < entries.size(); ++i) {
                std::wstring name = wide(entries[i].get<std::string>());
                if (name.empty() || name.find(L"<,>") != std::wstring::npos)
                    throw std::invalid_argument("Invalid process name");
                if (!data.excluded.empty())
                    data.excluded += L"<,>";
                data.excluded += name;
            }
        } else
            data.excluded = wide(root.value("excluded", std::string{}));
        if (data.excluded.size() > 4095 || data.excluded.find_first_of(L"\"\\/") != std::wstring::npos ||
            data.excluded.find(L'\0') != std::wstring::npos)
            throw std::invalid_argument("Invalid excluded processes in settings.json");
        if (root.contains("screens")) {
            // get_ref 同时检查类型。误写成数组时由 JSON 库报告原始错误。
            typedef nlohmann::json::object_t JsonObject;
            const JsonObject& screens = root.at("screens").get_ref<const JsonObject&>();
            for (JsonObject::const_iterator it = screens.begin(); it != screens.end(); ++it) {
                const std::string& id = it->first;
                const nlohmann::json& value = it->second;
                std::string path = value.value("path", std::string());
                if (id.empty() || id.find('\0') != std::string::npos || path.find('\0') != std::string::npos)
                    throw std::invalid_argument("Invalid screen in settings.json");
                Wallpaper wallpaper;
                wallpaper.enabled = value.value("enabled", false);
                wallpaper.path = wide(path);
                data.screens.insert(std::make_pair(wide(id), wallpaper));
            }
        }
        return data;
    } catch (const nlohmann::json::exception& e) {
        throw std::invalid_argument(std::string("Invalid settings.json\n") + e.what());
    }
}
