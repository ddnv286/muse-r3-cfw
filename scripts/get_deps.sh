#!/bin/sh
# Telecharge, verifie et construit les bibliotheques dans deps/ (LVGL, FFmpeg, Mbed TLS, lwIP, wireguard-lwip).
# Downloads, checks and builds the libraries into deps/.  "get_deps.sh wg": only the two WireGuard ones.
set -eu
cd "$(dirname "$0")/.."; ROOT=$PWD
mkdir -p deps/dl
J=$(nproc 2>/dev/null || echo 4)

fetch() {   # fichier url sha256
    if [ ! -f "deps/dl/$1" ]; then
        # a stalled download is abandoned after 30 s without data, then retried
        n=0
        until if command -v wget >/dev/null; then wget -q --show-progress --read-timeout=30 --tries=1 -O "deps/dl/$1.part" "$2"
              else curl -fL --speed-limit 1000 --speed-time 30 -o "deps/dl/$1.part" "$2"; fi
        do
            n=$((n + 1)); [ $n -lt 5 ] || { echo "download failed: $2" >&2; exit 1; }
            echo "download interrupted, trying again ($n/4)" >&2; sleep 3
        done
        mv "deps/dl/$1.part" "deps/dl/$1"
    fi
    echo "$3  deps/dl/$1" | sha256sum -c - >/dev/null || { echo "bad checksum: deps/dl/$1" >&2; exit 1; }
    echo "ok: $1"
}
unpack() {  # fichier dossier
    rm -rf "$2"; mkdir -p "$2"; tar xf "deps/dl/$1" -C "$2" --strip-components=1
}

wg_libs() {   # compilees avec l'application (app/wg.mk) : rien a construire ici
    fetch lwip.tar.gz https://github.com/lwip-tcpip/lwip/archive/0a0452b2c39bdd91e252aef045c115f88f6ca773.tar.gz \
        72856d557f72911cf6826ef745c23c54822df83a474557823241164a1d1361aa
    fetch wireguard-lwip.tar.gz https://github.com/smartalock/wireguard-lwip/archive/cfba91666590e86bd67842c71cedf9a423be823a.tar.gz \
        cb44505fecf411390b09f2f8058244fa73442b6f57ec39c2cea3358e7c94c4ba
    unpack lwip.tar.gz deps/lwip
    unpack wireguard-lwip.tar.gz deps/wireguard-lwip
    rm -rf deps/build/wgl deps/build/lwip
}
if [ "${1:-}" = wg ]; then wg_libs; exit 0; fi

fetch lvgl-9.2.2.tar.gz https://github.com/lvgl/lvgl/archive/refs/tags/v9.2.2.tar.gz \
    129b4e00e06639fa79d7e8a6cab3c1ecce2445b1a246652ccd34f22e7b17ad6f
fetch ffmpeg-6.1.1.tar.xz https://ffmpeg.org/releases/ffmpeg-6.1.1.tar.xz \
    8684f4b00f94b85461884c3719382f1261f0d9eb3d59640a1f4ac0873616f968
fetch mbedtls-3.6.6.tar.bz2 https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.6/mbedtls-3.6.6.tar.bz2 \
    8fb65fae8dcae5840f793c0a334860a411f884cc537ea290ce1c52bb64ca007a

echo "== LVGL"
unpack lvgl-9.2.2.tar.gz deps/lvgl
patch -d deps/lvgl -p1 < app/patches/lvgl-texte-clair.patch
rm -rf deps/build

echo "== FFmpeg (a few minutes)"
unpack ffmpeg-6.1.1.tar.xz deps/ffmpeg-src
mkdir -p deps/ffmpeg-build
( cd deps/ffmpeg-build
  # --disable-asm : l'asm MIPS de aacsbr ne compile pas avec GCC 14
  ../ffmpeg-src/configure --prefix="$ROOT/deps/ffmpeg" --enable-cross-compile --cross-prefix=mipsel-linux-gnu- \
    --arch=mips --cpu=mips32r2 --target-os=linux --enable-static --disable-shared --disable-everything --disable-programs \
    --disable-doc --disable-network --disable-autodetect --disable-avdevice --disable-avfilter --disable-swscale \
    --enable-swresample --disable-postproc --disable-debug --disable-iconv --disable-zlib --disable-bzlib --disable-lzma \
    --disable-xlib --disable-asm --extra-cflags='-O2 -ffunction-sections -fdata-sections -fno-ident' \
    --enable-protocol=file --enable-demuxer='mov,ogg,aiff,ape,asf,dsf,iff,aac,wav,flac' \
    --enable-decoder='flac,alac,aac,vorbis,opus,wmav1,wmav2,wmapro,ape,pcm_s16le,pcm_s24le,pcm_s32le,pcm_s16be,pcm_s24be,pcm_u8,dsd_lsbf,dsd_msbf,dsd_lsbf_planar,dsd_msbf_planar' \
    --enable-parser='flac,aac,aac_latm,vorbis,opus' >configure.log
  make -j"$J" >make.log 2>&1 && make install >>make.log 2>&1 ) || { tail -20 deps/ffmpeg-build/make.log; exit 1; }

echo "== Mbed TLS"
unpack mbedtls-3.6.6.tar.bz2 deps/mbedtls
# noyau 3.10 sans getrandom() : le repli par defaut (/dev/random) bloque sur le R3
make -C deps/mbedtls/library -j"$J" static CC=mipsel-linux-gnu-gcc AR=mipsel-linux-gnu-ar \
  CFLAGS="-O2 -march=mips32r2 -mhard-float -ffunction-sections -fdata-sections -DMBEDTLS_SSL_OUT_CONTENT_LEN=4096 -DMBEDTLS_PLATFORM_DEV_RANDOM='\"/dev/urandom\"'" >deps/mbedtls.log 2>&1 \
  || { tail -20 deps/mbedtls.log; exit 1; }

echo "== WireGuard"
wg_libs

echo "done. Now: make -C app -j$J"
