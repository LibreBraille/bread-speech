#!/bin/sh
# Build the Settings adapter, its launcher and the preference helper.
#
#   sh settings/build.sh SYSROOT NLS_AUDIO OUT ADAPTER_VERSION
#
# SYSROOT    Debian 9 (stretch) armhf libc6, libstdc++6 and libgcc1 unpacked with
#            dpkg-deb -x (older than the reader's libraries)
# NLS_AUDIO  source tree of the nls-audio repository (control.c, preferences.h)
# OUT        output directory; receives enhanced-speech-settings.so, launcher
#            and control
# ADAPTER_VERSION  version in the adapter file name, compiled into the launcher
#
# Needs Debian arm-linux-gnueabihf-gcc/g++ 14.
set -eu
usage='usage: sh settings/build.sh SYSROOT NLS_AUDIO OUT ADAPTER_VERSION'
here=$(cd "$(dirname "$0")" && pwd)
include=$here/../include
launcher=$here/../launcher
sysroot=$(cd "${1:?$usage}" && pwd)
audio=$(cd "${2:?$usage}" && pwd)
mkdir -p "${3:?$usage}"
out=$(cd "$3" && pwd)
version=${4:?$usage}
pick() {
    set -- "$1"/$2
    [ -f "$1" ] || { echo "build.sh: missing library $2 in $sysroot" >&2; exit 1; }
    echo "$1"
}
libstdcxx=$(pick "$sysroot/usr/lib/arm-linux-gnueabihf" 'libstdc++.so.6.*')
libdl=$(pick "$sysroot/lib/arm-linux-gnueabihf" 'libdl-*.so')
libc=$(pick "$sysroot/lib/arm-linux-gnueabihf" 'libc-*.so')
libgcc_s=$(pick "$sysroot/lib/arm-linux-gnueabihf" 'libgcc_s.so.1')
cd "$here"
arm-linux-gnueabihf-g++ -std=c++17 -O2 -shared -fPIC -fno-rtti \
    -D_TIME_BITS=32 -D_FILE_OFFSET_BITS=32 \
    -Wall -Wextra -Werror -mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard \
    -fno-tree-vectorize -nodefaultlibs -I "$include" settings.cpp \
    "$libstdcxx" "$libdl" "$libc" "$libgcc_s" -lgcc \
    -o "$out/enhanced-speech-settings.so"
arm-linux-gnueabihf-gcc -std=gnu11 -O2 -static -Wall -Wextra -Werror \
    -mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard \
    "$audio/control.c" -o "$out/control"
arm-linux-gnueabihf-gcc -std=gnu11 -O2 -static -Wall -Wextra -Werror \
    -mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard \
    "-DNLS_SETTINGS_VERSION=\"$version\"" "$launcher/loader.c" -o "$out/launcher"
