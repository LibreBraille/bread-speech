#!/bin/sh
# Build the native speech backend for Braille Reader 2.6.
#
#   sh native/build.sh SYSROOT OUT ADAPTER_VERSION
#
# SYSROOT   Debian 9 (stretch) armhf libc6, libstdc++6 and libgcc1, unpacked with
#           dpkg-deb -x. The recipe (openbread packages/bread-native-speech) pins
#           the .deb files by sha256. They are older than the reader's own
#           libraries, so the shared adapter only imports symbols the reader has.
# OUT       Output directory. It receives:
#             native-speech.so  adapter loaded into the native audio server
#             renderer, registry, launcher   static ARM executables
#             managed-launcher  the launcher script with ADAPTER_VERSION filled in
# ADAPTER_VERSION  Version in the adapter file name (native-adapter-VERSION.so)
#           and in the launcher.
#
# Needs Debian arm-linux-gnueabihf-gcc/g++ 14. The static programs link that
# toolchain's own glibc and libstdc++ archives.
set -eu
usage='usage: sh build.sh SYSROOT OUT ADAPTER_VERSION'
here=$(cd "$(dirname "$0")" && pwd)
include=$here/../include
launcher=$here/../launcher
sysroot=$(cd "${1:?$usage}" && pwd)
mkdir -p "${2:?$usage}"
out=$(cd "$2" && pwd)
version=${3:?$usage}

libdir=$sysroot/lib/arm-linux-gnueabihf
cxxdir=$sysroot/usr/lib/arm-linux-gnueabihf
pick() {
    set -- "$1"/$2
    [ -f "$1" ] || { echo "build.sh: missing library $2 in $sysroot" >&2; exit 1; }
    echo "$1"
}
libstdcxx=$(pick "$cxxdir" 'libstdc++.so.6.*')
libdl=$(pick "$libdir" 'libdl-*.so')
libpthread=$(pick "$libdir" 'libpthread-*.so')
libc=$(pick "$libdir" 'libc-*.so')
libgcc_s=$(pick "$libdir" 'libgcc_s.so.1')

map="-ffile-prefix-map=$here=bread-native-speech"
arm='-mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard'
cd "$here"
arm-linux-gnueabihf-gcc -std=gnu11 -O2 -fPIC -D_TIME_BITS=32 -D_FILE_OFFSET_BITS=32     -Wall -Wextra -Werror $arm $map -I "$include"     -c adapter.c -o "$out/adapter.o"
arm-linux-gnueabihf-g++ -std=c++17 -O2 -shared -fPIC -fno-rtti     -D_TIME_BITS=32 -D_FILE_OFFSET_BITS=32 -Wall -Wextra -Werror $arm $map     -nodefaultlibs "$out/adapter.o" metadata.cpp "$libstdcxx"     "$libdl" "$libpthread" "$libc" "$libgcc_s" -lgcc     -Wl,-z,defs -o "$out/native-speech.so"
arm-linux-gnueabihf-gcc -std=gnu11 -O2 -static -Wall -Wextra -Werror $arm $map     renderer.c -o "$out/renderer" -lm
arm-linux-gnueabihf-g++ -std=c++17 -O2 -static -Wall -Wextra -Werror $arm $map -I "$include"     registry.cpp -o "$out/registry"
arm-linux-gnueabihf-gcc -std=gnu11 -O2 -static -Wall -Wextra -Werror $arm $map     "-DNLS_SETTINGS_VERSION=\"$version\"" '-DLAUNCHER_PACKAGE="nls-speech"'     '-DLAUNCHER_LIBRARY="bread-native-speech"' '-DLAUNCHER_EXECUTABLE="audioserver"'     '-DLAUNCHER_ADAPTER="native-adapter-"' "$launcher/loader.c" -o "$out/launcher"
sed "s/@VERSION@/$version/g" "$launcher/managed-launcher" > "$out/managed-launcher"
