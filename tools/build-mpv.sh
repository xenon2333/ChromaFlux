#!/usr/bin/env bash
set -euo pipefail
[[ ${MSYSTEM:-} == UCRT64 ]] || { echo 'Run in MSYS2 UCRT64' >&2; exit 1; }
cd "$(dirname "$0")/.."
mkdir -p build/mpv
cd build/mpv
version=0.42.0
archive=mpv-$version.tar.gz
digest=bcfebbfa2b65a6d88dc97ea18117831072373e38b5785a2afb874ed4df5070dd
if ! echo "$digest  $archive" | sha256sum -c --status -; then
  curl -fsSL --retry 3 "https://codeload.github.com/mpv-player/mpv/tar.gz/refs/tags/v$version" -o "$archive.tmp"
  echo "$digest  $archive.tmp" | sha256sum -c -
  mv "$archive.tmp" "$archive"
fi
tar -xzf "$archive"
meson setup out "mpv-$version" --buildtype=release --wrap-mode=nodownload \
  -Ddefault_library=shared -Dlibmpv=true -Dcplayer=false -Dd3d11=enabled \
  -Dd3d-hwaccel=enabled -Dlua=disabled
meson compile -C out
cp out/libmpv-2.dll ../
# Walk the PE dependency tree, copying only UCRT64 packages, never Windows DLLs.
declare -A seen=()
system32=$(cygpath -u "$SYSTEMROOT/System32")
queue=(../libmpv-2.dll)
while ((${#queue[@]})); do
  binary=${queue[0]}
  queue=("${queue[@]:1}")
  imports=$(objdump -p "$binary" | awk '/DLL Name:/ {print $3}')
  for name in $imports; do
    [[ ${seen[${name,,}]+yes} ]] && continue
    if [[ ! -f "$MINGW_PREFIX/bin/$name" ]]; then
      case ${name,,} in api-ms-*|ext-ms-*) continue ;; esac
      [[ -f "$system32/$name" ]] && continue
      echo "Missing $name required by $binary" >&2
      exit 1
    fi
    seen[${name,,}]=1
    cp "$MINGW_PREFIX/bin/$name" ../
    queue+=("../$name")
  done
done
