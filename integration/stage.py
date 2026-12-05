"""Stage package files from the source trees for the host tests.

The packages are built from the Openbread recipes. This module mirrors the
file layout of nls-audio, nls-speech and bread-native-speech for the files that
are not compiled, so the tests can build an isolated root. nls-speech and
bread-native-speech both include the provider helper and the Speech settings
page. A source starting with "audio:" is in the nls-audio tree (NLS_AUDIO_SRC),
any other source is in this repository. Compiled files are placeholders that
the tests replace with host builds. Lifecycle scripts live in the recipes: set
NLS_AUDIO_RECIPES to the directory that holds the recipe directories to test
them.
"""
from pathlib import Path
import os
import sys

BASE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BASE))
from testenv import AUDIO
sys.path.insert(0, str(AUDIO))
import feedback

VERSION = '0.6-4'
PLACEHOLDER = b'host test placeholder\n'
SCRIPTS = ('audio:nls-audio', 'nls-speech/nls-speech',
           'launcher/managed-launcher')

# The provider helper and the Speech settings page ship inside both backends.
SHARED = [
    ('opt/lib/bread-speech-common/providers', None, 0o755),
    ('opt/lib/bread-speech-common/espeak-provider', 'common/providers/espeak-provider', 0o755),
    ('opt/lib/bread-speech-common/espeak.conf', 'common/providers/espeak.conf', 0o644),
    ('opt/lib/enhanced-speech-settings/enhanced-speech-settings.so', None, 0o755),
    ('opt/etc/bread-menu/settings.d/enhanced-speech-settings.conf', 'settings/enhanced-speech-settings.conf', 0o644),
    ('opt/share/nls-speech/synthesizers/espeak.conf', 'common/providers/espeak.conf', 0o644),
    ('opt/lib/enhanced-speech-settings/control', None, 0o755),
    ('opt/lib/enhanced-speech-settings/providers', 'settings/providers-forward', 0o755),
    ('opt/lib/enhanced-speech-settings/espeak-provider', 'settings/espeak-provider-forward', 0o755)]

# (installed path, source or None for a compiled file, mode)
LAYOUT = {
    'nls-audio': [
        ('opt/bin/nls-audio', 'audio:nls-audio', 0o755),
        ('opt/lib/nls-audio/adapter-%s.so' % VERSION, None, 0o755),
        ('opt/lib/nls-audio/firmware.sha256', 'audio:firmware.sha256', 0o644),
        ('opt/lib/nls-audio/firmware-3.1.sha256', 'audio:firmware-3.1.sha256', 0o644),
        ('opt/lib/nls-audio/firmware-menus.sha256', 'audio:firmware-menus.sha256', 0o644),
        ('opt/lib/nls-audio/firmware-3.1-menus.sha256', 'audio:firmware-3.1-menus.sha256', 0o644),
        ('opt/lib/nls-audio/worker', None, 0o755),
        ('opt/lib/nls-audio/pulse', None, 0o755),
        ('opt/lib/nls-audio/alsa', None, 0o755),
        ('opt/lib/nls-audio/control', None, 0o755),
        ('opt/lib/nls-audio/alsa.conf', 'audio:alsa.conf', 0o644),
        ('opt/lib/nls-audio/play', 'audio:play', 0o755),
        ('opt/lib/nls-audio/pulse-config', 'audio:pulse-config', 0o755),
        ('opt/lib/nls-audio/boot-hook', 'audio:boot-hook', 0o755),
        ('opt/lib/nls-audio/keymap.awk', 'audio:keymap.awk', 0o644),
        ('opt/lib/nls-audio/keymaps.sha256', 'audio:keymaps.sha256', 0o644),
        ('opt/lib/nls-audio/keys/audio.keys', 'audio:keys/audio.keys', 0o644)],
    'nls-speech': [
        ('opt/bin/nls-speech', 'nls-speech/nls-speech', 0o755),
        ('opt/lib/nls-speech/adapter-%s.so' % VERSION, None, 0o755),
        ('opt/lib/nls-speech/firmware.sha256', 'audio:firmware.sha256', 0o644),
        ('opt/lib/nls-speech/firmware-3.1.sha256', 'audio:firmware-3.1.sha256', 0o644),
        ('opt/lib/nls-speech/synthesize', 'nls-speech/synthesize', 0o755),
        ('opt/lib/nls-speech/normalize', None, 0o755)] + SHARED,
    'bread-native-speech': [
        ('opt/bin/bread-native-speech', 'native/bread-native-speech', 0o755),
        ('opt/lib/bread-native-speech/native-adapter-%s.so' % VERSION, None, 0o755),
        ('opt/lib/bread-native-speech/renderer', None, 0o755),
        ('opt/lib/bread-native-speech/registry', None, 0o755),
        ('opt/lib/bread-native-speech/launcher', None, 0o755),
        ('opt/lib/bread-native-speech/native-service', 'native/native-service', 0o755),
        ('opt/lib/bread-native-speech/boot-hook', 'native/boot-hook', 0o755),
        ('opt/lib/bread-native-speech/managed-launcher', 'launcher/managed-launcher', 0o644),
        ('opt/lib/bread-native-speech/firmware-braille.sha256', 'native/firmware.sha256', 0o644),
        ('opt/lib/nls-speech/registry', 'native/legacy/registry', 0o755),
        ('opt/lib/nls-speech/renderer', 'native/legacy/renderer', 0o755)] + SHARED,
}


def payload(name):
    """Return {installed path: (content, mode)} for a package."""
    files = {}
    for target, source, mode in LAYOUT[name]:
        if source is None:
            data = PLACEHOLDER
        elif source.startswith('audio:'):
            data = (AUDIO / source[6:]).read_bytes()
        else:
            data = (BASE / source).read_bytes()
        if source in SCRIPTS:
            data = data.replace(b'@VERSION@', VERSION.encode())
        files[target] = (data, mode)
    if name == 'nls-audio':
        files['opt/lib/nls-audio/boundary.wav'] = (feedback.boundary(), 0o644)
        files['opt/lib/nls-audio/step.wav'] = (feedback.step(), 0o644)
    return files


# What breadpkg puts around a recipe's script, so the tests run the shipped text.
HEADER = b'#!/bin/sh\nset -eu\n[ -z "${IPKG_INSTROOT:-${OPKG_INSTROOT:-}}" ] || exit 0\n'


def recipes():
    path = os.environ.get('NLS_AUDIO_RECIPES')
    return Path(path) if path else None


def lifecycle(name):
    """Return {script: (content, mode)} for the recipe's maintainer scripts."""
    scripts = {}
    directory = recipes()
    if directory is None or not (directory / name).is_dir():
        return scripts
    for script in ('preinst', 'postinst', 'prerm'):
        path = directory / name / script
        if not path.exists():
            continue
        body = path.read_bytes().replace(b'\r\n', b'\n')
        if script == 'preinst':
            # breadpkg runs the target guard first and keeps the script as written.
            scripts[script] = (b'#!/bin/sh\n[ -z "${IPKG_INSTROOT:-${OPKG_INSTROOT:-}}" ] || exit 0\n' + body, 0o755)
            continue
        if body.startswith(b'#!'):
            body = body.split(b'\n', 1)[1]
        if script == 'prerm':
            body = b'case "${1:-}" in upgrade) exit 0 ;; esac\n' + body
        scripts[script] = (HEADER + body, 0o755)
    return scripts
