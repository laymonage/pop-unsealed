#!/bin/bash
# Builds the small ffmpeg.exe of the release: only what tools/audio.py needs (XMA -> PCM -> Ogg Vorbis), plain C without code for
# special processors, so that every computer gets the same files. Linux or WSL with no compiler needed: bash, make, curl, tar, xz.
# Usage: build.sh WORK_DIR OUT_DIR     (nothing is installed; WORK_DIR takes about 1.5 GB)
# OUT_DIR/ffmpeg-source.tar gets the sources: their licence wants them offered beside the program.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1" "$2"; work=$(cd "$1" && pwd); out=$(cd "$2" && pwd)
mkdir -p "$work/dl"; cd "$work/dl"
get() {  # sha256 url
  local f=${2##*/}
  [ -f "$f" ] || curl -fsSL -o "$f" "$2"
  echo "$1  $f" | sha256sum -c --quiet
  [ -d "$work/${f%.tar.xz}" ] || tar -xf "$f" -C "$work"
}
T=llvm-mingw-20261215-ucrt-ubuntu-22.04-x86_64
get 7f4e94c4c3a22644d55d161c15c3c0cb4aae2373a83af87e460bb8c0af7058be https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/$T.tar.xz
get 5c8253428e181840cd20d41f3ca16557a9cc04bad4a3d04cce84808677fa1061 https://downloads.xiph.org/releases/ogg/libogg-1.3.6.tar.xz
get b33cc4934322bcbf6efcbacf49e3ca01aadbea4114ec9589d1b1e9d20f72954b https://downloads.xiph.org/releases/vorbis/libvorbis-1.3.7.tar.xz
get 8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz
export PATH="$work/$T/bin:/usr/bin:/bin"
H=x86_64-w64-mingw32 P="$work/prefix" J=$(( $(nproc) / 2 + 1 ))
# the same bytes every time: no time stamps, no folder names. Setup converts again when ffmpeg.exe is another one.
export SOURCE_DATE_EPOCH=1767225600 LC_ALL=C TZ=UTC
export CFLAGS="-O2 -ffp-contract=off -ffile-prefix-map=$work=."
if [ ! -f "$P/lib/libvorbisenc.a" ]; then
  (cd "$work/libogg-1.3.6" && ./configure --host=$H --prefix="$P" --disable-shared -q && make -s -j$J install)
  (cd "$work/libvorbis-1.3.7" && sed -i 's/-mno-ieee-fp//g' configure && ./configure --host=$H --prefix="$P" --disable-shared --with-ogg="$P" -q && make -s -j$J install)
fi
# stands in for pkg-config, which ffmpeg's configure wants for libvorbis
printf '#!/bin/sh\ncase "$*" in *--cflags*) echo "-I%s/include";; *--libs*) echo "-L%s/lib -lvorbisenc -lvorbis -logg -lm";; *version*) echo 1.3.7;; esac\n' "$P" "$P" > "$work/pkg-config"
chmod +x "$work/pkg-config"
mkdir -p "$work/build"; cd "$work/build"
flags=(--arch=x86_64 --target-os=mingw32 --cross-prefix=$H- --enable-cross-compile --cc=$H-clang --pkg-config="$work/pkg-config"
  --disable-everything --disable-autodetect --disable-network --disable-doc --disable-ffprobe --disable-ffplay --disable-asm
  --disable-debug --enable-small --enable-static --disable-shared --enable-libvorbis
  --enable-decoder=xma1,xma2,atrac3,pcm_s16le --enable-encoder=libvorbis,pcm_s16le --enable-demuxer=wav,pcm_s16le --enable-muxer=ogg,pcm_s16le
  --enable-parser=xma --enable-protocol=pipe,file --enable-filter=aresample,aformat,anull,atrim
  --extra-cflags="-I$P/include -ffp-contract=off -ffile-prefix-map=$work=." --extra-ldflags="-L$P/lib -static -Wl,--no-insert-timestamp" --extra-libs="-lvorbisenc -lvorbis -logg -lm")
[ -f ffbuild/config.mak ] || "$work/ffmpeg-9.0.2/configure" "${flags[@]}" || { tail -30 ffbuild/config.log; exit 1; }
sed -i 's/^#define FFMPEG_CONFIGURATION .*/#define FFMPEG_CONFIGURATION "see tools\/ffmpeg\/build.sh of pop-unsealed"/' config.h
make -s -j$J ffmpeg.exe
$H-strip -o "$out/ffmpeg.exe" ffmpeg.exe
cp "$work/ffmpeg-9.0.2/COPYING.LGPLv2.1" "$out/ffmpeg-LICENSE.txt"
cp "$work/libvorbis-1.3.7/COPYING" "$out/libvorbis-LICENSE.txt"
cp "$work/libogg-1.3.6/COPYING" "$out/libogg-LICENSE.txt"
cp "$(find "$work/$T" -name 'COPYING.MinGW-w64-runtime*' | head -1)" "$out/mingw-w64-runtime-LICENSE.txt"
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=2026-01-01 -cf "$out/ffmpeg-source.tar" -C "$here" build.sh \
  -C "$work/dl" libogg-1.3.6.tar.xz libvorbis-1.3.7.tar.xz ffmpeg-9.0.2.tar.xz
ls -l "$out/ffmpeg.exe"
