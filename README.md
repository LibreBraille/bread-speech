# bread-speech

Sources for the Bread OS speech packages, built by the Openbread recipes in
`packages/`. There are two packages, one per firmware family: `nls-speech` for
the NLS eReader and `bread-native-speech` for the Braille Reader. Each carries
the shared provider helper and the Speech settings page, built from `common/`
and `settings/`. The installed paths keep the names
`/opt/lib/bread-speech-common` and `/opt/lib/enhanced-speech-settings`. Headset audio and the volume buttons are in the separate
`nls-audio` repository, which also owns four files the speech packages build
from: `capture.cpp`, `control.c`, `headphones.h` and `preferences.h`. The
recipes fetch both tarballs; the build scripts and tests take the nls-audio
tree as an argument or as `NLS_AUDIO_SRC` (default: `../nls-audio`).

| Directory | Package | Contents |
| --- | --- | --- |
| `common/` | part of `nls-speech` and `bread-native-speech` | provider helper (`providers.c`), eSpeak provider and registration |
| `nls-speech/` | `nls-speech` | `nls-speech` service script, `synthesize`, `normalize.c`, `audioclient.cpp` (the firmware's speech calls on 3.1.0), `speech.keys` |
| `settings/` | part of `nls-speech` and `bread-native-speech` | Speech page in Settings (`settings.cpp`), a plugin of the Settings host in `bread-menuext`, and its registration |
| `native/` | `bread-native-speech` | speech backend for the Braille Reader 2.6.0 audio server (`adapter.c`, `renderer.c`, `registry.cpp`, `metadata.cpp`, service scripts) |
| `launcher/` | | `loader.c` and `managed-launcher`, used by `native/` |
| `include/` | (shared) | `catalog.h`, `bounded-command.h`, `native-protocol.h`, and `bread-settings.h`, a copy of the Settings host interface from bread-sdk |
| `integration/` | | tests that need files from several packages |

## nls-speech

On 3.1.0 the firmware decides what to say, as on the readers that speak: the
adapter reports text-to-speech as available and answers the firmware's audio
client calls (`audioclient.cpp`). Phrases go to the nls-audio worker's
priority queues, and book read-aloud uses an emulated speech buffer. The
firmware's speech settings apply, including the Speech page, Speak Menu and
the speech toggle. Before the apps start, `nls-speech prepare` gives the menu
voice and the language profile a voice in the system language, which 3.1.0
requires to turn on menu speech and to read books aloud. On 3.0.1, whose
firmware has no speech, the adapter captures what the screen shows and speaks
it the way the firmware would.

## Build

Each backend package is built from several scripts: `nls-speech` from
`nls-speech/build.sh`, and `bread-native-speech` from `native/build.sh`, and
both also from `common/build.sh` and `settings/build.sh`. SYSROOT holds the Debian 9 (stretch) armhf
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
