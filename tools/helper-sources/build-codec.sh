#!/usr/bin/env bash
# Build standalone minimal Win32 GPL helper from the pinned source archive.
# Run in the neutral working directory; use a fresh source-only directory.
set -euo pipefail
export PATH=/mingw32/bin:/usr/bin:/bin
ROOT="$PWD"
test ! -e prefix
echo '464beb5e7bf0c311e68b45ae2f04e9cc2af88851abb4082231742a74d97b524c *ffmpeg-8.1.2.tar.xz' | sha256sum -c -
tar -xf x264-c24e06c.tar.gz
tar -xf ffmpeg-8.1.2.tar.xz
mkdir prefix ffmpeg-build
cd x264
./configure --host=i686-w64-mingw32 --prefix="$ROOT/prefix" --enable-static --disable-cli --disable-asm --disable-opencl > "$ROOT/x264-config.log" 2>&1
make -j5 > "$ROOT/x264-build.log" 2>&1
make install > "$ROOT/x264-install.log" 2>&1
cd "$ROOT/ffmpeg-build"
export PKG_CONFIG_PATH="$ROOT/prefix/lib/pkgconfig"
../ffmpeg-8.1.2/configure \
 --prefix="$ROOT/prefix" --target-os=mingw32 --cc=gcc \
 --disable-shared --enable-static --disable-doc --disable-debug \
 --disable-x86asm --disable-autodetect --disable-network --disable-everything \
 --disable-ffplay --disable-ffprobe --enable-ffmpeg --enable-gpl --enable-libx264 \
 --enable-avcodec --enable-avformat --enable-avfilter --enable-avutil \
 --enable-swscale --enable-swresample --enable-protocol=file --enable-demuxer=avi \
 --enable-decoder=msrle --enable-decoder=pcm_s16le --enable-encoder=libx264 \
 --enable-encoder=aac --enable-muxer=mp4 --enable-filter=scale \
 --enable-filter=format --enable-filter=aresample --enable-filter=anull \
 --enable-filter=null --pkg-config-flags=--static \
 --extra-cflags="-I$ROOT/prefix/include" --extra-ldflags="-L$ROOT/prefix/lib" > "$ROOT/ffmpeg-config.log" 2>&1
make -j5 > "$ROOT/ffmpeg-build.log" 2>&1
strip ffmpeg.exe
sha256sum ffmpeg.exe
objdump -p ffmpeg.exe | grep 'DLL Name:'
./ffmpeg.exe -hide_banner -encoders | grep -E 'libx264| aac'
