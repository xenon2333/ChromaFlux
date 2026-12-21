#pragma once
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

enum class Mode { panel, silent, standalone, managed, stop, move, set, quit };

struct Options {
    Mode mode = Mode::panel;
    int display = -1;
    int destination = -1;
    std::filesystem::path file;
    std::vector<std::wstring> exclude;
    bool diagnostics = false;
    unsigned long owner = 0;
    std::wstring device;
};

inline int number(const std::wstring& value) {
    if (value.empty() || value.find_first_not_of(L"0123456789") != std::wstring::npos)
        throw std::invalid_argument("Expected a non-negative integer");
    return std::stoi(value);
}

inline void selectMode(Options& options, Mode mode) {
    if (options.mode != Mode::panel)
        throw std::invalid_argument("Conflicting commands");
    options.mode = mode;
}

// index 通过引用传入，读完后指向刚刚取出的值。
inline const std::wstring& nextArgument(const std::vector<std::wstring>& args, size_t& index) {
    ++index;
    if (index >= args.size() || args[index].empty())
        throw std::invalid_argument("Missing argument value");
    return args[index];
}

inline Options parse(const std::vector<std::wstring>& args) {
    Options result;
    bool hasFile = false;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::wstring& key = args[i];
        if (key == L"--diagnostics")
            result.diagnostics = true;
        else if (key == L"-standalone")
            selectMode(result, Mode::standalone);
        else if (key == L"-silence")
            selectMode(result, Mode::silent);
        else if (key == L"-stop")
            selectMode(result, Mode::stop);
        else if (key == L"-quit")
            selectMode(result, Mode::quit);
        else if (key == L"--managed") {
            selectMode(result, Mode::managed);
            result.owner = number(nextArgument(args, i));
            result.device = nextArgument(args, i);
            if (!result.owner)
                throw std::invalid_argument("Missing owner");
        } else if (key == L"-moveto") {
            selectMode(result, Mode::move);
            result.destination = number(nextArgument(args, i));
        } else if (key == L"-display") {
            if (result.display >= 0)
                throw std::invalid_argument("Duplicate display");
            result.display = number(nextArgument(args, i));
        } else if (key == L"-filepath" || key == L"-set") {
            if (hasFile)
                throw std::invalid_argument("Duplicate file");
            hasFile = true;
            if (key == L"-set")
                selectMode(result, Mode::set);
            result.file = nextArgument(args, i);
        } else if (key == L"-exclude") {
            const std::wstring& names = nextArgument(args, i);
            for (size_t start = 0; start < names.size();) {
                size_t end = names.find(L"<,>", start);
                if (end != start)
                    result.exclude.push_back(names.substr(start, end - start));
                if (end == std::wstring::npos)
                    break;
                start = end + 3;
            }
        } else
            throw std::invalid_argument("Unknown option");
    }
    bool render = result.mode == Mode::standalone || result.mode == Mode::managed;
    bool control = result.mode == Mode::move || result.mode == Mode::set || result.mode == Mode::stop;
    if (control && result.display < 0)
        result.display = 0;

    const char* invalid = "Invalid arguments, see --help";
    if (render) {
        if (result.display < 0 || !hasFile)
            throw std::invalid_argument(invalid);
    } else {
        if (result.diagnostics || !result.exclude.empty())
            throw std::invalid_argument(invalid);
        if (hasFile && result.mode != Mode::set)
            throw std::invalid_argument(invalid);
        if (!control && result.display >= 0)
            throw std::invalid_argument(invalid);
    }
    return result;
}

template <class Rect> bool covers(const Rect& window, const Rect& work) {
    return window.left <= work.left && window.top <= work.top && window.right >= work.right &&
           window.bottom >= work.bottom;
}
