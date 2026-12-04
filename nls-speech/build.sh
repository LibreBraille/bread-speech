#!/bin/sh
# Build the NLS speech adapter (capture.cpp from nls-audio and audioclient.cpp)
# and the braille echo normalizer.
#
#   sh nls-speech/build.sh SYSROOT NLS_AUDIO OUT
#
# SYSROOT    Debian 9 (stretch) armhf libc6, libstdc++6 and libgcc1 unpacked with
#            dpkg-deb -x (older than the reader's libraries)
# NLS_AUDIO  source tree of the nls-audio repository; the adapter is its
#            capture.cpp, built without -DNLS_AUDIO_ONLY
# OUT        output directory; receives nls-audio-capture.so and normalize
#
# Needs Debian arm-linux-gnueabihf-gcc/g++ 14.
set -eu
usage='usage: sh nls-speech/build.sh SYSROOT NLS_AUDIO OUT'
here=$(cd "$(dirname "$0")" && pwd)
sysroot=$(cd "${1:?$usage}" && pwd)
audio=$(cd "${2:?$usage}" && pwd)
mkdir -p "${3:?$usage}"
out=$(cd "$3" && pwd)
pick() {
    set -- "$1"/$2
    [ -f "$1" ] || { echo "build.sh: missing library $2 in $sysroot" >&2; exit 1; }
    echo "$1"
}
libstdcxx=$(pick "$sysroot/usr/lib/arm-linux-gnueabihf" 'libstdc++.so.6.*')
libdl=$(pick "$sysroot/lib/arm-linux-gnueabihf" 'libdl-*.so')
libc=$(pick "$sysroot/lib/arm-linux-gnueabihf" 'libc-*.so')
libgcc_s=$(pick "$sysroot/lib/arm-linux-gnueabihf" 'libgcc_s.so.1')
libpthread=$(pick "$sysroot/lib/arm-linux-gnueabihf" 'libpthread-*.so')
cd "$here"
arm-linux-gnueabihf-g++ -std=c++17 -O2 -shared -fPIC -fno-rtti \
    -D_TIME_BITS=32 -D_FILE_OFFSET_BITS=32 \
    -Wall -Wextra -Werror -mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard \
    -fno-tree-vectorize -nodefaultlibs -Wl,-z,defs "$audio/capture.cpp" audioclient.cpp \
    "$libstdcxx" "$libdl" "$libpthread" "$libc" "$libgcc_s" -lgcc \
    -o "$out/nls-audio-capture.so"
arm-linux-gnueabihf-gcc -std=gnu11 -O2 -static -Wall -Wextra -Werror \
    -mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard \
    -I../include normalize.c -o "$out/normalize"
