> [!Info]
> 注意，该分支为 aardio 版的 C++ 移植版本，目前仅为 Alpha。
> 全部代码由 AI 完成，暂未经人工审查。

# ChromaFlux

Windows 10/11 x64 动态壁纸。发行版包含 `ChromaFlux.exe` 和 `libmpv.dll` 两个文件，放在同一目录即可使用。控制面板、守护进程、独立渲染和命令行共用一个 EXE，每个启用的显示器使用独立进程。

## 使用

双击打开控制面板。点击显示器示意图后选择本地视频或图片，也可直接将文件拖到目标显示器上。Windows Shell 能提取缩略图时会显示预览。点击“应用”保存并生效。壁纸设置旁的“…”菜单提供重置选项。暂停排除列表支持输入进程名、选择运行中的进程或浏览 EXE 文件。

关闭窗口会隐藏到托盘。单击托盘图标切换面板，右键可打开配置目录或退出。退出程序会关闭管理器及其启动的渲染器。独立实例由命令行控制。

设置使用 UTF-8 编码的 `settings.json`。启动时优先读取 `ChromaFlux.exe` 同目录下的文件，点击“应用”会写回同一位置。要启用便携模式，请退出程序，在 EXE 旁创建内容为 `{}` 的 `settings.json`，或复制已有的 JSON 配置，然后重新启动。程序目录需要有写入权限。通过快捷方式启动时，配置位置仍以 EXE 所在目录为准。

便携模式下，选择 EXE 所在目录及其子目录中的壁纸会保存为相对路径，其他位置保留绝对路径。手写相对路径以配置文件所在目录为基准。`excluded` 保存为进程名数组，例如 `["game.exe", "player.exe"]`，兼容早期使用 `<,>` 分隔的字符串。

没有便携配置时，使用 `%LOCALAPPDATA%\ChromaFlux\settings.json`。若该文件也不存在，程序使用默认设置。

开启登录启动后会登记当前用户 `Run` 项 `ChromaFluxCpp`，移动 EXE 后请重新应用设置。默认不启用登录启动。

主屏编号为 0，副屏按 Windows 枚举顺序编号。已配置壁纸按显示器设备接口路径保存，无法获得时使用系统显示名称。换接口、重装驱动或远程桌面会话可能改变设备标识。断开显示器后停止对应画面，重新连接时按标识恢复。管理器不会接管独立实例。

## 替换播放库

完全退出 ChromaFlux 后，将可信来源的 x64 完整版 mpv DLL 及其所需依赖放在 EXE 旁。程序按 `libmpv.dll`、`libmpv-2.dll`、`mpv-2.dll` 顺序使用第一个存在的文件。使用其他文件名时请移走优先级更高的旧库。加载失败会报告错误，不会跳过损坏的文件。

执行 `start "" /wait ChromaFlux.exe --check-mpv` 可检查加载和必需导出，成功返回 0。所需函数见 `src/mpv.def`。不限定发行来源、精简选项或 API 版本号。导出存在无法保证 ABI、D3D11 和编解码器兼容，实际能力取决于所用 DLL。

## 命令行

在 EXE 所在目录执行。下列命令分别展示不同操作。

```cmd
ChromaFlux.exe -silence
ChromaFlux.exe -quit
ChromaFlux.exe -standalone -display 0 -filepath "D:\Wallpaper\demo.mp4" -exclude "a.exe<,>b.exe" --diagnostics
ChromaFlux.exe -display 0 -set "D:\Wallpaper\new.png"
ChromaFlux.exe -display 0 -moveto 1
ChromaFlux.exe -display 1 -stop
```

`-silence` 隐藏管理器面板，`-quit` 退出管理器。`-set`、`-moveto` 和 `-stop` 仅控制独立实例，省略 `-display` 时默认主屏。目标屏已占用时移动会失败。换片成功返回表示命令已接收，媒体由 mpv 异步打开。`--diagnostics` 每 500 毫秒报告进度、暂停、图形后端、解码方式及丢帧。GUI 程序需要阻塞等待时，可在 CMD 中用 `start "" /wait ChromaFlux.exe ...`。

播放使用 D3D11、自动硬解、静音、填充裁剪及循环。单个可见窗口覆盖工作区或离开默认输入桌面时自动暂停。排除名单按进程文件名匹配。精简构建面向本地文件，涵盖 MP4、MOV、MKV、WebM、AVI、FLV 等常见容器和 H.264、HEVC、VP8/9、AV1 等编码，以及 PNG、JPEG、BMP、GIF、WebP。实际支持取决于容器内编码。未启用网络协议、音频解码或 Lua。

## 从源码构建

需要 CMake 3.24+ 和已更新的 MSYS2 UCRT64，并在 UCRT64 中安装构建依赖：

```bash
pacman -S --needed curl tar make diffutils mingw-w64-ucrt-x86_64-{gcc,meson,ninja,pkgconf,nasm,python-jinja,vulkan-headers,libass,dav1d,zlib,shaderc,spirv-cross}
```

首次配置时 CMake 用 curl 下载并校验 nlohmann/json 3.12.0 单头文件，不引入额外的运行时 DLL。在 Windows CMD 项目根目录执行，`MSYS2_ROOT` 指向自己的 MSYS2 安装，脚本只在自身进程范围内调整 PATH：

```cmd
set MSYS2_ROOT=D:\Portable\Development\msys64
tools\build.cmd
```

产物为 `build\bundle\dist` 下的 `ChromaFlux.exe` 和 `libmpv.dll`，两者的导入表只剩 Windows 系统组件，可整目录拷走。

没有现成 `libmpv.dll` 时，`tools\build.cmd` 会调用 `tools/static-media.sh` 校验并构建 FFmpeg 9.1、libplacebo 7.387.0 和 mpv v0.42.0，再按 `src/mpv.def` 的导出表链接成单一 DLL。只需要 EXE 时，自备任意 x64 mpv DLL，执行 `cmake -S . -B build\app -G Ninja -DCMAKE_BUILD_TYPE=Release` 与 `cmake --build build\app`，把 DLL 放到 `build\app` 即可。

## 许可证

本项目以 GPL-3.0 发布，完整条款见 [LICENSE](LICENSE)。

`libmpv.dll` 不随源码仓库分发；发行版本中的该文件由 mpv、FFmpeg、libplacebo、dav1d、libass、shaderc、freetype 等第三方组件静态链接而成，各自仍遵循原有许可证。分发含该 DLL 的版本时，需一并提供这些组件的版权声明、许可证文本和对应的源码获取方式。
