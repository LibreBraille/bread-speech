from pathlib import Path
import hashlib
import os
import subprocess
import sys
import tempfile
import unittest

BASE = Path(__file__).resolve().parent
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testenv import AUDIO, INCLUDE


class SpeechCliTests(unittest.TestCase):
    def setUp(self):
        self.work = tempfile.TemporaryDirectory(prefix='nls-cli-')
        self.addCleanup(self.work.cleanup)
        self.root = Path(self.work.name)
        for directory in ['etc', 'opt/bin', 'opt/lib/nls-audio', 'opt/lib/nls-speech', 'usr/bin', 'run/nls-audio']:
            (self.root / directory).mkdir(parents=True)
        (self.root / 'etc/sw-versions').write_text('NLS_eReader 3.0.1_build3486\n')
        self.script = self.root / 'opt/bin/nls-speech'
        self.script.write_bytes((BASE / 'nls-speech').read_bytes().replace(b'@VERSION@', b'test'))
        self.script.chmod(0o755)
        self.control = self.root / 'opt/lib/nls-audio/control'
        subprocess.run(['gcc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                        str(AUDIO / 'control.c'), '-o', str(self.control)], check=True)
        audio = self.root / 'opt/bin/nls-audio'
        audio.write_text('#!/bin/sh\necho "$1" >> "$NLS_AUDIO_ROOT/audio-calls"\nexit 0\n')
        audio.chmod(0o755)
        engine = self.root / 'usr/bin/espeak'
        engine.write_text('#!/bin/sh\ncat\n'); engine.chmod(0o755)
        self.adapter = self.root / 'opt/lib/nls-speech/adapter-test.so'
        self.adapter.write_bytes(b'verified fixture')
        digest = hashlib.sha256(self.adapter.read_bytes()).hexdigest()
        (self.adapter.parent / 'SHA256SUMS').write_text(digest + '  opt/lib/nls-speech/adapter-test.so\n')
        self.env = dict(os.environ, NLS_AUDIO_ROOT=str(self.root))

    def cli(self, *args, check=True):
        return subprocess.run([str(self.script), *map(str, args)], env=self.env,
                              text=True, capture_output=True, check=check)

    def test_31_supports_configuration_and_verified_capture(self):
        (self.root / 'etc/sw-versions').write_text('NLS_eReader 3.1.0_build4432\n')
        self.cli('configure', 'fresh')
        self.assertEqual(self.cli('settings', 'get', 'enabled').stdout, '1\n')
        self.assertEqual(self.cli('preload').stdout, str(self.adapter) + '\n')

    def test_other_firmware_rejects_activation_and_allows_cleanup(self):
        for profile in ('Braille_Reader 2.6.0_build5120', 'NLS_eReader 3.1.0_build4433'):
            with self.subTest(profile=profile):
                (self.root / 'etc/sw-versions').write_text(profile + '\n')
                self.assertNotEqual(self.cli('enable', check=False).returncode, 0)
                self.cli('disable')
                self.cli('stop')

    def test_settings_get_set_bare_integer_and_invalid_values_fail(self):
        self.assertEqual(self.cli('settings', 'get', 'rate').stdout, '145\n')
        self.cli('settings', 'set', 'rate', 210)
        self.assertEqual(self.cli('settings', 'get', 'rate').stdout, '210\n')
        self.assertNotEqual(self.cli('settings', 'set', 'rate', 0, check=False).returncode, 0)
        self.assertEqual(self.cli('settings', 'get', 'rate').stdout, '210\n')

    def test_disabled_preload_remains_verified_and_toggles_do_not_restart_audio(self):
        (self.root / 'run/nls-audio/worker.pid').write_text(str(os.getpid()))
        self.cli('disable')
        self.assertEqual(self.cli('settings', 'get', 'enabled').stdout, '0\n')
        self.assertEqual(self.cli('preload').stdout, str(self.adapter) + '\n')
        self.cli('enable')
        self.assertEqual(self.cli('settings', 'get', 'enabled').stdout, '1\n')
        self.assertTrue(all(x == 'check' for x in (self.root / 'audio-calls').read_text().splitlines()))
        self.adapter.write_bytes(b'corrupt')
        self.assertNotEqual(self.cli('preload', check=False).returncode, 0)

    def test_configure_imports_legacy_disabled_and_volume_without_full_check(self):
        mixer = self.root / 'usr/bin/amixer'
        mixer.write_text('#!/bin/sh\necho "  : values=46,46"\n'); mixer.chmod(0o755)
        rate = self.root / 'run/nls-speech/rate'
        rate.parent.mkdir(parents=True); rate.write_text('220\n')
        self.cli('configure', 'upgrade')
        self.assertEqual(self.cli('settings', 'get', 'enabled').stdout, '0\n')
        self.assertEqual(self.cli('settings', 'get', 'volume').stdout, '46\n')
        self.assertEqual(self.cli('settings', 'get', 'rate').stdout, '220\n')
        self.cli('configure', 'fresh')
        self.assertEqual(self.cli('settings', 'get', 'enabled').stdout, '0\n')
        self.assertFalse((self.root / 'audio-calls').exists())

    def test_fresh_configure_enables_speech_with_default_volume(self):
        self.cli('configure', 'fresh')
        self.assertEqual(self.cli('settings', 'get', 'enabled').stdout, '1\n')
        self.assertEqual(self.cli('settings', 'get', 'volume').stdout, '32\n')

    def test_legacy_boot_hook_does_not_overwrite_saved_speech_state(self):
        self.cli('disable');self.cli('start')
        self.assertEqual(self.cli('settings','get','enabled').stdout,'0\n')
        self.cli('enable');self.cli('stop')
        self.assertEqual(self.cli('settings','get','enabled').stdout,'1\n')
