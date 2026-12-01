# bread-speech

Sources for the Bread OS speech packages, built by the Openbread recipes in
`packages/`. Headset audio and the volume buttons are in the separate
`nls-audio` repository, which also owns four files the speech packages build
from: `capture.cpp`, `control.c`, `headphones.h` and `preferences.h`. The
recipes fetch both tarballs; the build scripts and tests take the nls-audio
tree as an argument or as `NLS_AUDIO_SRC` (default: `../nls-audio`).

| Directory | Package | Contents |
| --- | --- | --- |
| `common/` | `bread-speech-common` | provider helper (`providers.c`), eSpeak provider and registration |
| `nls-speech/` | `nls-speech` | `nls-speech` service script, `synthesize`, `normalize.c` |
| `settings/` | `enhanced-speech-settings` | Speech page in Settings (`settings.cpp`), a plugin of the Settings host in `bread-menuext`, and its registration |
| `native/` | `bread-native-speech` | speech backend for the Braille Reader 2.6.0 audio server (`adapter.c`, `renderer.c`, `registry.cpp`, `metadata.cpp`, service scripts) |
| `launcher/` | | `loader.c` and `managed-launcher`, used by `native/` |
| `include/` | (shared) | `catalog.h`, `bounded-command.h`, `native-protocol.h`, and `bread-settings.h`, a copy of the Settings host interface from bread-sdk |
| `integration/` | | tests that need files from several packages |

## Build

Each package has one script. SYSROOT holds the Debian 9 (stretch) armhf
`libc6`, `libstdc++6` and `libgcc1` packages unpacked with `dpkg-deb -x`; they
are older than the reader's libraries. NLS_AUDIO is the nls-audio source tree.
With `arm-linux-gnueabihf-gcc/g++` 14 installed:

    sh common/build.sh NLS_AUDIO OUT
    sh nls-speech/build.sh SYSROOT NLS_AUDIO OUT
    sh settings/build.sh SYSROOT NLS_AUDIO OUT
    sh native/build.sh SYSROOT OUT ADAPTER_VERSION

ADAPTER_VERSION (0.6-4) is the version in the adapter file names. The files
`nls-speech/nls-speech` and `launcher/managed-launcher` contain `@VERSION@`, which the recipes replace with it.

## Test

On Linux with `gcc`, `g++` and Python 3, with nls-audio checked out beside this
repository:

    python3 -m unittest discover -s common
    python3 -m unittest discover -s nls-speech
    python3 -m unittest discover -s settings
    python3 -m unittest discover -s native
    python3 -m unittest discover -s integration

Optional environment: `NLS_AUDIO_SRC` (the nls-audio tree),
`NLS_SPEECH_BUILD_OUTPUT` (an ARM build, for the library version checks),
`NLS_AUDIO_RECIPES` (the directory with the recipe directories, for the
maintainer script tests), `NLS_AUDIO_QEMU_ARM` (a `qemu-arm-static` for the
launcher test), `QEMU_ARM`, `BREAD_SPEECH_SANITIZE=1` (native adapter test).

## License

MIT, see LICENSE.
