@echo off
setlocal
cd /d "%~dp0.." || exit /b 1
if not defined MSYS2_ROOT set "MSYS2_ROOT=D:\Portable\Development\msys64"
if not exist "%MSYS2_ROOT%\usr\bin\bash.exe" (
  echo Set MSYS2_ROOT to the MSYS2 installation directory.
  exit /b 1
)
set "PATH=%MSYS2_ROOT%\ucrt64\bin;%PATH%"
set "out=build\bundle"
set "mpv_include=%CD%\build\static\prefix\include"
set "mpv_dll="
if not "%~1"=="" if /i not "%~1"=="rebuild-mpv" (
  echo Usage: tools\build.cmd [rebuild-mpv]
  exit /b 1
)
if "%~1"=="" (
  if exist prebuilt\libmpv.dll if exist prebuilt\include\mpv\client.h (
    set "mpv_include=%CD%\prebuilt\include"
    set "mpv_dll=%CD%\prebuilt\libmpv.dll"
  )
)
if not defined mpv_dll (
  set "MSYSTEM=UCRT64"
  set "MSYS2_PATH_TYPE=minimal"
  set "CHERE_INVOKING=1"
  "%MSYS2_ROOT%\usr\bin\bash.exe" -lc "bash tools/static-media.sh" || exit /b 1
)
cmake -S . -B %out% -G Ninja -DCMAKE_BUILD_TYPE=Release -DCHROMA_BUNDLE_MPV=ON "-DUCRT_PREFIX=%MSYS2_ROOT%\ucrt64" "-DMPV_INCLUDE_DIR=%mpv_include%" "-DMPV_PREBUILT_DLL:FILEPATH=%mpv_dll%" "-DCMAKE_CXX_COMPILER=%MSYS2_ROOT%\ucrt64\bin\g++.exe" || exit /b 1
cmake --build %out% || exit /b 1
ctest --test-dir %out% --output-on-failure || exit /b 1
if not defined mpv_dll (
  if not exist prebuilt\include\mpv mkdir prebuilt\include\mpv
  copy /y "%mpv_include%\mpv\client.h" prebuilt\include\mpv\client.h >nul || exit /b 1
  copy /y "%out%\dist\libmpv.dll" prebuilt\libmpv.dll >nul || exit /b 1
)
echo Output: %out%\dist
