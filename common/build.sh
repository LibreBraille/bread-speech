#!/bin/sh
# Build the provider helper for the reader (static ARM executable).
#
#   sh common/build.sh NLS_AUDIO OUT
#
# NLS_AUDIO  source tree of the nls-audio repository (it owns preferences.h)
# OUT        output directory; receives `providers`
#
# Needs Debian arm-linux-gnueabihf-gcc 14.
set -eu
usage='usage: sh common/build.sh NLS_AUDIO OUT'
here=$(cd "$(dirname "$0")" && pwd)
audio=$(cd "${1:?$usage}" && pwd)
mkdir -p "${2:?$usage}"
out=$(cd "$2" && pwd)
cd "$here"
arm-linux-gnueabihf-gcc -std=gnu11 -O2 -static -Wall -Wextra -Werror \
    -mcpu=cortex-a5 -mfpu=vfpv3-d16 -mfloat-abi=hard -I "$audio" \
    providers.c -o "$out/providers"
