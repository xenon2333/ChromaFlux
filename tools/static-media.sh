#!/usr/bin/env bash
set -euo pipefail
[[ ${MSYSTEM:-} == UCRT64 ]] || { echo 'Run in MSYS2 UCRT64' >&2; exit 1; }
cd "$(dirname "$0")/.."
mkdir -p build/static/prefix build/mpv
cd build
prefix=$(cygpath -m "$PWD/static/prefix")
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig"
fetch() {
  local path=$1 digest=$2 url=$3
  if ! echo "$digest  $path" | sha256sum -c --status -; then
    curl -fsSL --retry 3 "$url" -o "$path.tmp"
    echo "$digest  $path.tmp" | sha256sum -c -
    mv "$path.tmp" "$path"
  fi
}
fetch ffmpeg-9.1.tar.xz 1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433 https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz
if [[ ! -f static/ffmpeg-9.1/ffbuild/config.mak || ../tools/static-media.sh -nt static/ffmpeg-9.1/ffbuild/config.mak ]]; then
  tar -xJf ffmpeg-9.1.tar.xz -C static
  (cd static/ffmpeg-9.1 && ./configure --prefix="$prefix" --enable-static --disable-shared \
    --disable-doc --disable-programs --disable-network --disable-debug --disable-autodetect \
    --disable-everything --disable-avdevice --enable-protocol=file,pipe --enable-zlib --enable-libdav1d \
    --enable-demuxer=mov,matroska,avi,flv,mpegts,mpegps,h264,hevc,ivf,gif,apng,image2,image2pipe,image_png_pipe,image_jpeg_pipe,image_bmp_pipe,image_webp_pipe,webp_anim \
    --enable-decoder=h264,hevc,vp8,vp9,libdav1d,av1,mpeg1video,mpeg2video,mpeg4,flv,h263,msmpeg4v3,wmv3,vc1,mjpeg,png,bmp,webp,gif,apng,rawvideo \
    --enable-parser=h264,hevc,vp8,vp9,av1,mpegvideo,mpeg4video,mjpeg,png,bmp,webp,gif,vc1 \
    --enable-d3d11va --enable-hwaccel=h264_d3d11va,hevc_d3d11va,vp9_d3d11va,av1_d3d11va,mpeg2_d3d11va,vc1_d3d11va \
    --enable-hwaccel=h264_d3d11va2,hevc_d3d11va2,vp9_d3d11va2,av1_d3d11va2,mpeg2_d3d11va2,vc1_d3d11va2 \
    --enable-filter=scale,format,buffer,buffersink,null,transpose,hflip,vflip,crop,setsar,yadif,bwdif,aresample,aformat,anull \
    --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,extract_extradata,av1_frame_merge,vp9_superframe_split)
fi
make -C static/ffmpeg-9.1 -j"${JOBS:-10}" install
for feature in H264_D3D11VA_HWACCEL H264_D3D11VA2_HWACCEL H264_DECODER MOV_DEMUXER IMAGE_{PNG,JPEG,BMP,WEBP}_PIPE_DEMUXER; do
  grep -q "^#define CONFIG_${feature} 1" static/ffmpeg-9.1/config_components.h || { echo "Missing $feature" >&2; exit 1; }
done
fetch libplacebo.tar.gz 3bf5d72786682c194387c33d563872f6bfe202a9816f9dde6535a31a9b2e0d74 https://code.videolan.org/videolan/libplacebo/-/archive/v7.387.0/libplacebo-v7.387.0.tar.gz
tar -xzf libplacebo.tar.gz
meson setup static/placebo libplacebo-v7.387.0 --prefix="$prefix" --buildtype=release --wrap-mode=nodownload \
  -Dauto_features=disabled -Ddefault_library=static -Ddemos=false
meson install -C static/placebo
fetch mpv/mpv-0.42.0.tar.gz bcfebbfa2b65a6d88dc97ea18117831072373e38b5785a2afb874ed4df5070dd https://codeload.github.com/mpv-player/mpv/tar.gz/refs/tags/v0.42.0
tar -xzf mpv/mpv-0.42.0.tar.gz -C static
meson setup static/mpv static/mpv-0.42.0 --prefix="$prefix" --buildtype=release --wrap-mode=nodownload \
  -Ddefault_library=static -Dauto_features=disabled -Dlibmpv=true -Dcplayer=false -Dwin32-threads=enabled \
  -Dgl=disabled -Dd3d11=enabled -Dshaderc=enabled -Dspirv-cross=enabled -Dd3d-hwaccel=enabled -Dlua=disabled
meson install -C static/mpv
