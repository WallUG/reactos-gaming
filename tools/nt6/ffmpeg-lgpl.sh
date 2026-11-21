#!/bin/sh
set -eu

VERSION=8.1.1
SHA256=b6863adde98898f42602017462871b5f6333e65aec803fdd7a6308639c52edf3
URL=https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz

if [ $# -lt 2 ]; then
    echo "usage: $0 <work dir> <output dir> [cross prefix]" >&2
    exit 2
fi
WORK=$(realpath -m "$1")
OUT=$(realpath -m "$2")
CROSS=${3:-i686-w64-mingw32-}

mkdir -p "$WORK/dl" "$WORK/src" "$WORK/build" "$OUT"
TARBALL="$WORK/dl/ffmpeg-$VERSION.tar.xz"
[ -f "$TARBALL" ] || curl -sSfL -o "$TARBALL" "$URL"
echo "$SHA256  $TARBALL" | sha256sum -c -

SRC="$WORK/src/ffmpeg-$VERSION"
[ -d "$SRC" ] || tar -xJf "$TARBALL" -C "$WORK/src"

cd "$WORK/build"
"$SRC/configure" \
    --prefix="$WORK/install" \
    --target-os=mingw32 \
    --arch=x86 \
    --enable-cross-compile \
    --cross-prefix="$CROSS" \
    --disable-gpl \
    --disable-version3 \
    --disable-nonfree \
    --enable-shared \
    --disable-static \
    --disable-programs \
    --disable-doc \
    --disable-avdevice \
    --disable-avfilter \
    --disable-network \
    --disable-autodetect \
    --disable-encoders \
    --disable-muxers \
    --disable-debug \
    --enable-w32threads \
    --extra-ldflags=-static-libgcc \
    > "$WORK/configure.out" 2>&1 || { tail -30 "$WORK/configure.out"; exit 1; }

grep -q '^License: LGPL version 2.1 or later$' "$WORK/configure.out"
grep -q '^#define CONFIG_GPL 0$' config.h
grep -q '^#define CONFIG_VERSION3 0$' config.h
grep -q '^#define CONFIG_NONFREE 0$' config.h

make -j"$(nproc)" > "$WORK/make.out" 2>&1 || { tail -30 "$WORK/make.out"; exit 1; }
make install > "$WORK/install.out" 2>&1

for dll in "$WORK/install/bin/"*.dll; do
    "${CROSS}strip" -o "$OUT/$(basename "$dll")" "$dll"
done
cp "$SRC/COPYING.LGPLv2.1" "$OUT/"
ls -l "$OUT"
