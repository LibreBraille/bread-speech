"""Exercise the recipes' maintainer scripts. Set NLS_AUDIO_RECIPES to the recipe directory."""
from pathlib import Path
import os
import hashlib
import subprocess
import sys
import tempfile
import unittest

BASE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BASE / 'integration'))
import stage


@unittest.skipUnless(stage.recipes(), 'set NLS_AUDIO_RECIPES to the recipe directory')
class LifecycleTests(unittest.TestCase):
    def setUp(self):
        self.work = tempfile.TemporaryDirectory()
        self.addCleanup(self.work.cleanup)
        self.root = Path(self.work.name)
        self.env = dict(os.environ, NLS_AUDIO_ROOT=str(self.root))
        for directory in ['etc', 'opt/bin', 'opt/etc', 'opt/lib/nls-audio', 'opt/lib/bread-speech-common', 'usr/bin', 'run/nls-speech']:
            (self.root / directory).mkdir(parents=True, exist_ok=True)
        for name in ['opt/bin/nls-audio', 'opt/bin/nls-speech', 'opt/bin/bread-native-speech', 'opt/bin/enhanced-speech-settings',
                     'opt/lib/bread-speech-common/providers',
                     'opt/lib/nls-audio/control', 'opt/lib/nls-audio/pulse-config']:
            self.executable(name, 'echo "$0 $*" >> "$NLS_AUDIO_ROOT/calls"')
        self.executable('usr/bin/amixer', 'echo "  : values=38,38"')

    def executable(self, name, body):
        path = self.root / name
        path.write_text('#!/bin/sh\n' + body + '\n')
        path.chmod(0o755)

    def run_script(self, name, script, *args, env=None):
        lifecycle = stage.lifecycle(name)
        self.assertIn(script, lifecycle, 'package lifecycle hook is missing')
        content = lifecycle[script][0]
        result = subprocess.run(['sh', '-s', '--', *args], input=content,
                                env=env or self.env, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        return result

    def test_upgrade_does_not_disable_and_configure_marks_reboot_once(self):
        for name in ['nls-audio', 'nls-speech']:
            calls = self.root / 'calls'
            before = calls.read_bytes() if calls.exists() else b''
            self.run_script(name, 'prerm', 'upgrade')
            self.assertEqual(calls.read_bytes() if calls.exists() else b'', before)
            self.run_script(name, 'postinst', 'configure')
            self.run_script(name, 'postinst', 'configure')
        self.assertTrue((self.root / 'run/reboot-required').is_file())
        self.assertEqual((self.root / 'run/reboot-required.pkgs').read_text().splitlines(),
                         ['nls-audio', 'nls-speech'])
        self.assertNotIn('disable', (self.root / 'calls').read_text())

    def test_configure_refreshes_the_provider_list_before_speech_starts(self):
        self.run_script('nls-speech', 'postinst', 'configure')
        calls = (self.root / 'calls').read_text().splitlines()
        refresh = str(self.root / 'opt/lib/bread-speech-common/providers') + ' refresh'
        self.assertEqual(calls.count(refresh), 1)
        self.assertLess(calls.index(refresh), calls.index(str(self.root / 'opt/bin/nls-speech') + ' configure fresh'))

    def test_native_configure_refreshes_the_providers_before_enabling(self):
        self.run_script('bread-native-speech', 'postinst', 'configure')
        calls = (self.root / 'calls').read_text().splitlines()
        refresh = str(self.root / 'opt/lib/bread-speech-common/providers') + ' refresh'
        enable = str(self.root / 'opt/bin/bread-native-speech') + ' enable'
        self.assertEqual(calls.count(refresh), 1)
        self.assertEqual(calls.count(enable), 1)
        self.assertLess(calls.index(refresh), calls.index(enable))
        self.assertTrue((self.root / 'run/reboot-required').is_file())
        self.assertEqual((self.root / 'run/reboot-required.pkgs').read_text().splitlines(), ['bread-native-speech'])

    def test_native_preinstall_disables_the_old_settings_helper(self):
        for action in ('install', 'upgrade'):
            self.run_script('bread-native-speech', 'preinst', action)
        self.assertEqual((self.root / 'calls').read_text().splitlines(),
                         [str(self.root / 'opt/bin/enhanced-speech-settings') + ' disable'] * 2)

    def test_removal_preserves_preferences(self):
        config = self.root / 'opt/etc/nls-audio.conf'
        config.write_text('enabled=0\nrate=190\nvolume=38\nkeyboard_echo=0\n')
        for name in ['nls-speech', 'nls-audio']:
            self.run_script(name, 'prerm', 'remove')
        self.assertEqual(config.read_text(), 'enabled=0\nrate=190\nvolume=38\nkeyboard_echo=0\n')

    def test_preinstall_disables_old_settings_helper_without_changing_preferences(self):
        config = self.root / 'opt/etc/nls-audio.conf'
        config.write_text('enabled=0\nrate=190\nvolume=38\nkeyboard_echo=0\n')
        for action in ('install', 'upgrade'):
            self.run_script('nls-speech', 'preinst', action)
        self.assertEqual((self.root / 'calls').read_text().splitlines(),
                         [str(self.root / 'opt/bin/enhanced-speech-settings') + ' disable'] * 2)
        self.assertEqual(config.read_text(), 'enabled=0\nrate=190\nvolume=38\nkeyboard_echo=0\n')
        self.assertFalse((self.root / 'run/reboot-required').exists())
        (self.root / 'opt/bin/enhanced-speech-settings').unlink()
        self.run_script('nls-speech', 'preinst', 'install')

    def test_preinstall_propagates_failed_cleanup_and_skips_offline_roots(self):
        self.executable('opt/bin/enhanced-speech-settings', 'exit 39')
        lifecycle = stage.lifecycle('nls-speech')
        self.assertIn('preinst', lifecycle, 'package preinstall hook is missing')
        content = lifecycle['preinst'][0]
        result = subprocess.run(['sh', '-s', '--', 'upgrade'], input=content,
                                env=self.env, capture_output=True)
        self.assertEqual(result.returncode, 39)
        for variable in ('IPKG_INSTROOT', 'OPKG_INSTROOT'):
            self.run_script('nls-speech', 'preinst', 'upgrade',
                            env=dict(self.env, **{variable: str(self.root)}))

    def test_offline_install_never_touches_running_system(self):
        for name in ['nls-audio', 'nls-speech', 'bread-native-speech']:
            for script in stage.lifecycle(name):
                self.run_script(name, script, env=dict(self.env, IPKG_INSTROOT=str(self.root)))
        self.assertFalse((self.root / 'calls').exists())
        self.assertFalse((self.root / 'opt/etc/nls-audio.conf').exists())
        self.assertFalse((self.root / 'run/reboot-required').exists())


if __name__ == '__main__':
    unittest.main()
