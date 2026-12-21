#include "app.hpp"
#include "ipc.hpp"
#include "player.hpp"
#include <cstdio>
#include <iostream>
#include <string_view>
#include <utility>

namespace {
void attachConsole() {
    if (!AttachConsole(ATTACH_PARENT_PROCESS))
        return;
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_CHAR)
        freopen("CONOUT$", "w", stdout);
    if (GetFileType(GetStdHandle(STD_ERROR_HANDLE)) == FILE_TYPE_CHAR)
        freopen("CONOUT$", "w", stderr);
}
} // namespace

static int runApplication(int argc, wchar_t** argv) {
    if (argc > 1)
        attachConsole();
    if (argc == 2 && std::wstring_view(argv[1]) == L"--check-mpv") {
        MpvApi api;
        std::cout << "All required mpv entry points found.\n";
        return 0;
    }
    if (argc == 2 && std::wstring_view(argv[1]) == L"--help") {
        std::cout
            << "ChromaFlux [-silence | -quit | --check-mpv]\n"
               "ChromaFlux -standalone -display N -filepath FILE [-exclude \"a.exe<,>b.exe\"] [--diagnostics]\n"
               "ChromaFlux [-display N] -set FILE | -moveto N | -stop\n";
        return 0;
    }

    std::vector<std::wstring> arguments;
    for (int i = 1; i < argc; ++i) {
        arguments.push_back(argv[i]);
    }
    Options options = parse(arguments);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    switch (options.mode) {
    case Mode::panel:
    case Mode::silent:
        return runManager(options.mode == Mode::silent);
    case Mode::standalone:
    case Mode::managed:
        if (!std::filesystem::is_regular_file(options.file))
            throw std::runtime_error("File not found");
        options.file = std::filesystem::absolute(options.file);
        return runRenderer(std::move(options));
    default:
        return control(options);
    }
}

int wmain(int argc, wchar_t** argv) {
    try {
        return runApplication(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "ChromaFlux: " << error.what() << '\n';
        return 1;
    }
}
