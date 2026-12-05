"""Run the installed service against an isolated filesystem and real worker."""
from pathlib import Path
import hashlib
import os
import subprocess
import sys
import tempfile
import unittest

BASE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BASE))
sys.path.insert(0, str(BASE / 'integration'))
from testenv import AUDIO
import stage


class StagedFilesTests(unittest.TestCase):
    def test_menu_profiles_ship_complete_pins_for_the_known_patches(self):
        # Speech settings is a plugin of the Settings host, which carries the
        # Settings pins; nls-audio still pins the libraries it wraps.
        profiles = [
            ('firmware', 'f1737d8912db4367c478fbb0eda4045f41b524323eade9c18f21dc1f83853bc0',
             'e4ed258f7be7d2753ed50a99827f7042c1f5e8bbcc1566c24a7c153c9fdd7a8e'),
            ('firmware-3.1', 'fd34a7ccc11acac71ecfca48266ca39b1f6a008c7a9c575bd12986c743740e22',
             '2bf9889b13c798bdab92a2107a6789d7383eb990a83580820e8d8e7c93b14b2e')]
        for audio, original_hash, menu_hash in profiles:
            with self.subTest(profile=audio):
                files = stage.payload('nls-audio')
                stock = (AUDIO / (audio + '.sha256')).read_bytes()
                self.assertIn(original_hash.encode(), stock)
                alternate = stock.replace(original_hash.encode(), menu_hash.encode())
                path = f'opt/lib/nls-audio/{audio}-menus.sha256'
                self.assertIn(path, files.keys())
                self.assertEqual(files[path][0], alternate)

    def test_settings_ships_a_plugin_registration_and_no_launcher(self):
        for package in ('nls-speech', 'bread-native-speech'):
            with self.subTest(package=package):
                files = stage.payload(package)
                conf = files['opt/etc/bread-menu/settings.d/enhanced-speech-settings.conf']
                self.assertEqual(conf[1], 0o644)
                self.assertIn(b'type=plugin\n', conf[0])
                self.assertIn(b'library=/opt/lib/enhanced-speech-settings/enhanced-speech-settings.so\n', conf[0])
                self.assertIn('opt/lib/enhanced-speech-settings/enhanced-speech-settings.so', files)
                for gone in ('opt/bin/enhanced-speech-settings', 'opt/lib/enhanced-speech-settings/launcher',
                             'opt/lib/enhanced-speech-settings/boot-hook'):
                    self.assertNotIn(gone, files)

    def test_both_backends_ship_the_same_provider_helper_and_settings_files(self):
        shared = {path for path, _, _ in stage.SHARED}
        for package in ('nls-speech', 'bread-native-speech'):
            with self.subTest(package=package):
                self.assertTrue(shared <= set(stage.payload(package)))
        self.assertIn('opt/lib/bread-speech-common/providers', shared)


class ServiceTests(unittest.TestCase):
    def setUp(self):
        self.work = tempfile.TemporaryDirectory(prefix='nls-package-')
        self.addCleanup(self.work.cleanup)
        self.root = Path(self.work.name)
        for name, (content, mode) in {**stage.payload('nls-audio'), **stage.payload('nls-speech')}.items():
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
            path.chmod(mode)
        self.lib = self.root / 'opt/lib/nls-audio'
        self.adapter = next(self.lib.glob('adapter-*.so'))
        self.speech_adapter = next((self.root / 'opt/lib/nls-speech').glob('adapter-*.so'))
        subprocess.run(['gcc', '-O2', str(AUDIO / 'listen.c'), '-o', str(self.lib / 'worker')], check=True)
        subprocess.run(['gcc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', str(AUDIO / 'control.c'),
                        '-o', str(self.lib / 'control')], check=True)
        subprocess.run(['gcc', '-O2', '-I' + str(BASE / 'include'), str(BASE / 'nls-speech/normalize.c'), '-o', str(self.root / 'opt/lib/nls-speech/normalize')], check=True)
        subprocess.run(['g++', '-shared', '-fPIC', str(AUDIO / 'capture.cpp'), '-ldl',
                        '-DNLS_AUDIO_ONLY', '-o', str(self.adapter)], check=True)
        self.apps = self.root / 'etc/init.d/S62apps'
        self.apps.parent.mkdir(parents=True, exist_ok=True)
        (self.root / 'etc/sw-versions').write_text('NLS_eReader 3.0.1_build3486\n')
        self.apps.write_text('#!/bin/sh\nprintf "%s\\n" "$LD_PRELOAD" "$NLS_AUDIO_CAPTURE_PROMPTS"\nbasename "$0"\n')
        self.apps.chmod(0o755)
        self.original = self.apps.read_bytes()
        # The supported Pulse config is synthetic, like the UI firmware pins.
        pulse = self.root / 'etc/pulse/default.pa'
        pulse.parent.mkdir(parents=True)
        pulse.write_text('load-module module-alsa-card device_id=0 use_ucm=true fragment_size=16384\n')
        (self.root / 'proc/self').mkdir(parents=True)
        (self.root / 'proc/self/mountinfo').write_text('')
        pulse_helper = self.lib / 'pulse-config'
        pulse_helper.write_bytes(pulse_helper.read_bytes().replace(
            b'd86747bf9ef1bfae8676e8c26237d1dc4f276124bbb7dce04b59b63e031d5234',
            hashlib.sha256(pulse.read_bytes()).hexdigest().encode()))
        for name in ['usr/lib/libBaseApp.so', 'usr/lib/libhwcommon.so', 'usr/lib/libInputHandler.so']:
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b'fixture UI library')
        paths = ['etc/init.d/S62apps', 'usr/lib/libBaseApp.so', 'usr/lib/libhwcommon.so', 'usr/lib/libInputHandler.so']
        (self.lib / 'firmware.sha256').write_text(''.join(
            hashlib.sha256((self.root / name).read_bytes()).hexdigest() + '  ' + name + '\n'
            for name in paths))
        self.bin = self.root / 'usr/bin'
        self.bin.mkdir(parents=True, exist_ok=True)
        for command, body in {
            'mount': 'test "$1" = --bind || exit 2; [ -e "$3.orig" ] || cp "$3" "$3.orig"; cp "$2" "$3"; '
                     'echo "1 1 0:1 / $3 rw" >> "$NLS_AUDIO_ROOT/proc/self/mountinfo"; '
                     'echo mounted >> "$NLS_AUDIO_ROOT/mount-log"',
            'umount': 'mv "$1.orig" "$1"; grep -vF " $1 " "$NLS_AUDIO_ROOT/proc/self/mountinfo" > "$1.info"; '
                      'mv "$1.info" "$NLS_AUDIO_ROOT/proc/self/mountinfo"',
            'amixer': '''case "$*" in
*'name=Headphone Volume'*) value=$(cat "$NLS_AUDIO_ROOT/current-volume" 2>/dev/null || echo 57,57);;
*'name=Headphone Switch'*) value=off,off;;
*'name=Mixout Left DAC Left Switch'*) value=off;;
*'name=Mixout Right DAC Right Switch'*) value=off;;
*) echo 'Unknown mixer control' >&2; exit 1;; esac
case "$*" in
*cget*) echo "  : values=$value";;
*) printf '%s\\n' "$*" >> "$NLS_AUDIO_ROOT/mixer-log";; esac''',
            'espeak': 'cat',
            'aplay': 'cat >/dev/null',
        }.items():
            path = self.bin / command
            path.write_text('#!/bin/sh\n' + body + '\n')
            path.chmod(0o755)
        self.input = self.root / 'input'
        os.mkfifo(self.input)
        self.input_fd = os.open(self.input, os.O_RDWR | os.O_NONBLOCK)
        self.addCleanup(os.close, self.input_fd)
        self.env = dict(os.environ, NLS_AUDIO_ROOT=str(self.root),
                        NLS_AUDIO_INPUT=str(self.input), PATH=str(self.bin) + ':' + os.environ['PATH'])
        (self.root / 'opt/lib/nls-speech/firmware.sha256').write_bytes((self.lib / 'firmware.sha256').read_bytes())
        self.rehash()
        self.addCleanup(lambda: self.run_service('stop', check=False))

    def rehash(self):
        for lib in [self.lib, self.root / 'opt/lib/nls-speech']:
            paths = [x for x in lib.rglob('*') if x.is_file() and x.name != 'SHA256SUMS']
            paths.append(self.root / 'opt/bin' / lib.name)
            (lib / 'SHA256SUMS').write_text(''.join(hashlib.sha256(x.read_bytes()).hexdigest() + '  ' + str(x.relative_to(self.root)) + '\n' for x in sorted(paths)))

    def run_service(self, action, check=True):
        return subprocess.run([str(self.root / 'opt/bin/nls-audio'), action],
                              env=self.env, capture_output=True, text=True, timeout=6, check=check)

    def test_preload_query_requires_running_verified_audio(self):
        self.assertNotEqual(self.run_service('preload', check=False).returncode, 0)
        self.run_service('start')
        result = self.run_service('preload', check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.strip(), str(self.adapter))
        self.adapter.write_bytes(b'changed adapter')
        self.assertNotEqual(self.run_service('preload', check=False).returncode, 0)

    def speech_preload(self):
        return subprocess.run([str(self.root / 'opt/bin/nls-speech'), 'preload'],
                              env=self.env, capture_output=True, text=True, timeout=6)

    def test_app_launches_reuse_the_full_check_until_the_install_changes(self):
        self.run_service('start')
        # Each launch hashed every file; now one full check serves them.
        (self.root / 'opt/lib/nls-audio/boundary.wav').write_bytes(b'changed after the check')
        for preload in (lambda: self.run_service('preload', check=False), self.speech_preload):
            result = preload()
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn(': OK', result.stderr)
        self.assertNotEqual(self.run_service('check', check=False).returncode, 0)
        # An upgrade brings a new checksum list: launches check fully again.
        self.rehash()
        result = self.run_service('preload', check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(': OK', result.stderr)
        sums = self.root / 'opt/lib/nls-speech/SHA256SUMS'
        sums.write_text(sums.read_text().replace('  opt/lib/nls-speech/normalize', '  opt/lib/nls-speech/normalize\n' + '0' * 64 + '  opt/lib/nls-speech/synthesize'))
        self.assertNotEqual(self.speech_preload().returncode, 0)

    def test_stop_forgets_the_full_check(self):
        self.run_service('start')
        self.run_service('stop')
        self.assertFalse((self.root / 'run/nls-audio/verified').exists())

    def test_start_stop_keeps_original_apps_and_restores_audio(self):
        self.run_service('start')
        result = subprocess.run([str(self.apps), 'start'], env=self.env,
                                capture_output=True, text=True, check=True)
        chain = str(self.speech_adapter) + ':' + str(self.adapter)
        self.assertEqual(result.stdout.splitlines(), [chain, '1', 'S62apps'])
        # A restart from a running app inherits the chain: each adapter stays once, others follow.
        restarted = subprocess.run([str(self.apps), 'restart'], env=dict(self.env, LD_PRELOAD=chain + ':/other.so'),
                                   capture_output=True, text=True, check=True)
        self.assertEqual(restarted.stdout.splitlines()[0], chain + ':/other.so')
        self.run_service('start')
        self.assertEqual((self.root / 'mount-log').read_text().splitlines(), ['mounted'])
        self.run_service('stop')
        self.assertEqual(self.apps.read_bytes(), self.original)
        self.assertFalse((self.root / 'run/nls-audio/capture.sock').exists())
        mixer = (self.root / 'mixer-log').read_text()
        self.assertIn('cset name=Headphone Volume 57,57', mixer)
        self.assertIn('cset name=Mixout Left DAC Left Switch off', mixer)

    KEYMAP = ('<keymaps>\n\t<model id="_Default">\n\t\t<context id="baker">\n\t\t</context>\n\t</model>\n'
              '\t<model id="_NLSBR20">\n\t\t<context id="baker">\n'
              '\t\t\t<command id="Home" shortcut="Dots1239" label="Space+L" />\n\t\t</context>\n\t</model>\n</keymaps>\n')

    def keymap_fixture(self, command):
        live = self.root / 'etc/keymapping/keymap_baker.xml'
        live.parent.mkdir(parents=True, exist_ok=True)
        live.write_text(self.KEYMAP)
        (self.lib / 'keymaps.sha256').write_text(
            '3.0.1 ' + hashlib.sha256(live.read_bytes()).hexdigest() + ' keymap_baker.xml\n')
        (self.lib / 'keys/speech.keys').write_text('3.0.1\tbaker\tbaker\t0\t' + command + '\n'
                                                     '3.1.0\tbaker\tbaker\t0\t<command id="Other" shortcut="Dots19" />\n')
        self.rehash()
        return live

    def test_keys_are_added_to_the_stock_keymap_until_stop(self):
        live = self.keymap_fixture('<command id="ToggleTTS" shortcut="Previous+Dots9" label="Previous+Space" />')
        self.run_service('start')
        text = live.read_text()
        self.assertIn('\t\t\t<command id="ToggleTTS" shortcut="Previous+Dots9" label="Previous+Space" />\n\t\t</context>\n\t</model>\n</keymaps>', text)
        self.assertEqual(text.count('ToggleTTS'), 1)
        self.assertNotIn('Other', text)
        self.run_service('stop')
        self.assertEqual(live.read_text(), self.KEYMAP)

    def test_keys_that_clash_leave_the_keymap_stock(self):
        live = self.keymap_fixture('<command id="ToggleTTS" shortcut="Dots1239" label="Space+L" />')
        self.run_service('start')
        self.assertEqual(live.read_text(), self.KEYMAP)
        self.assertTrue((self.root / 'run/nls-audio/capture.sock').exists())

    def test_an_unknown_keymap_stays_stock(self):
        live = self.keymap_fixture('<command id="ToggleTTS" shortcut="Previous+Dots9" />')
        live.write_text(self.KEYMAP.replace('Home', 'Changed'))
        self.run_service('start')
        self.assertNotIn('ToggleTTS', live.read_text())

    def speech(self, action):
        return subprocess.run([str(self.root / 'opt/bin/nls-speech'), action], env=self.env,
                              capture_output=True, text=True, timeout=10, check=True)

    def test_invalid_enabled_speech_is_omitted_without_disabling_audio(self):
        marker = self.root / 'opt/etc/nls-speech.enabled'
        marker.parent.mkdir(parents=True, exist_ok=True)
        marker.touch()
        self.speech_adapter.write_bytes(b'corrupt')
        self.run_service('start')
        self.assertIn('Audio running', self.run_service('status').stdout)
        self.assertNotIn('nls-speech/adapter', self.apps.read_text())

    def test_restart_preserves_muted_volume(self):
        self.run_service('start')
        (self.root / 'current-volume').write_text('0,0')
        self.run_service('restart')
        lines = (self.root / 'mixer-log').read_text().splitlines()
        self.assertEqual([x for x in lines if 'cset name=Headphone Volume ' in x][-1], '-q -c 0 cset name=Headphone Volume 0,0')
        self.assertEqual([x for x in lines if 'cset name=Headphone Switch ' in x][-1], '-q -c 0 cset name=Headphone Switch off,off')

    def test_standalone_audio_needs_no_espeak(self):
        (self.bin / 'espeak').unlink()
        self.run_service('start')
        self.assertIn('Audio running', self.run_service('status').stdout)

    def test_speech_toggle_preserves_audio_hook_baseline_and_volume(self):
        self.run_service('enable')
        self.run_service('start')
        baseline = (self.root / 'run/nls-audio/volume').read_bytes()
        worker = (self.root / 'run/nls-audio/worker.pid').read_bytes()
        self.speech('enable')
        self.assertIn(str(self.speech_adapter) + ':' + str(self.adapter), self.apps.read_text())
        self.speech('disable')
        self.assertIn('Audio running', self.run_service('status').stdout)
        self.assertTrue((self.root / 'etc/init.d/S61nls-audio').exists())
        self.assertEqual((self.root / 'run/nls-audio/volume').read_bytes(), baseline)
        self.assertEqual((self.root / 'run/nls-audio/worker.pid').read_bytes(), worker)
        lines = (self.root / 'mixer-log').read_text().splitlines()
        self.assertEqual(sum('cset name=Headphone Volume 32,32' in x for x in lines), 1)
        self.assertEqual(sum('cset name=Headphone Volume 57,57' in x for x in lines), 0)
        for name in stage.payload('nls-speech'):
            (self.root / name).unlink()
        self.run_service('check')
        self.assertIn('Audio running', self.run_service('status').stdout)

    def test_start_uses_persistent_volume_and_loads_adapter_while_speech_disabled(self):
        control = self.lib / 'control'
        for key, value in [('volume', '43'), ('enabled', '0')]:
            subprocess.run([str(control), 'set', key, value], env=self.env, check=True)
        self.run_service('start')
        self.assertIn('cset name=Headphone Volume 43,43', (self.root / 'mixer-log').read_text())
        self.assertIn(str(self.speech_adapter), self.apps.read_text())

    def test_optional_settings_package_adapter_is_added_to_app_startup(self):
        service = self.root / 'opt/bin/enhanced-speech-settings'
        settings = self.root / 'opt/lib/enhanced-speech-settings/adapter.so'
        service.write_text('#!/bin/sh\nprintf "%s\\n" "$NLS_AUDIO_ROOT/opt/lib/enhanced-speech-settings/adapter.so"\n')
        service.chmod(0o755)
        self.run_service('start')
        self.assertIn(str(self.speech_adapter) + ':' + str(self.adapter) + ':' + str(settings), self.apps.read_text())

    def test_entware_symlink_worker_is_recognized(self):
        opt = self.root / 'opt'
        opt.rename(self.root / 'user-storage')
        opt.symlink_to('user-storage')
        self.run_service('start')
        self.assertIn('Audio running', self.run_service('status').stdout)
        self.run_service('stop')
        self.assertFalse((self.root / 'run/nls-audio/capture.sock').exists())

    def test_restart_stops_running_worker_after_atomic_package_replacement(self):
        self.run_service('start')
        pid_file = self.root / 'run/nls-audio/worker.pid'
        old_pid = int(pid_file.read_text())
        self.addCleanup(lambda: subprocess.run(['kill', str(old_pid)], capture_output=True))
        worker = self.lib / 'worker'
        replacement = self.lib / 'worker.new'
        replacement.write_bytes(worker.read_bytes())
        replacement.chmod(0o755)
        replacement.replace(worker)
        self.assertIn('Audio running', self.run_service('status').stdout)
        self.run_service('restart')
        new_pid = int(pid_file.read_text())
        self.assertNotEqual(old_pid, new_pid)
        self.assertFalse(Path('/proc/%d/exe' % old_pid).exists(), 'Replaced old worker is still running')
        self.assertEqual(os.readlink('/proc/%d/exe' % new_pid), str(worker))
        self.assertIn('Audio running', self.run_service('status').stdout)

    def test_31_selects_its_firmware_pins(self):
        (self.root / 'etc/sw-versions').write_text('NLS_eReader 3.1.0_build4432\n')
        pins = self.lib / 'firmware-3.1.sha256'
        pins.write_text('0' * 64 + '  usr/lib/libBaseApp.so\n')
        self.rehash()
        self.assertNotEqual(self.run_service('check', check=False).returncode, 0)
        pins.write_bytes((self.lib / 'firmware.sha256').read_bytes())
        self.rehash()
        self.run_service('check')
        (self.root / 'usr/lib/libBaseApp.so').write_bytes(b'changed 3.1 library')
        self.assertNotEqual(self.run_service('check', check=False).returncode, 0)
        self.assertEqual(self.apps.read_bytes(), self.original)

    def test_31_rejects_unknown_pulse_config_before_changing_audio_or_apps(self):
        (self.root / 'etc/sw-versions').write_text('NLS_eReader 3.1.0_build4432\n')
        (self.lib / 'firmware-3.1.sha256').write_bytes((self.lib / 'firmware.sha256').read_bytes())
        (self.root / 'etc/pulse/default.pa').write_text('unrecognized vendor configuration\n')
        self.rehash()
        self.assertNotEqual(self.run_service('check', check=False).returncode, 0)
        self.assertNotEqual(self.run_service('start', check=False).returncode, 0)
        self.assertFalse((self.root / 'mixer-log').exists())
        self.assertFalse((self.root / 'mount-log').exists())
        self.assertEqual(self.apps.read_bytes(), self.original)

    def prepare_pulse_start(self):
        (self.root / 'etc/sw-versions').write_text('NLS_eReader 3.1.0_build4432\n')
        (self.lib / 'firmware-3.1.sha256').write_bytes((self.lib / 'firmware.sha256').read_bytes())
        self.rehash()
        (self.bin / 'mount').write_text('''#!/bin/sh
test "$1" = --bind || exit 2
case "$3" in
*/etc/pulse/default.pa)
 mv "$3" "$3.covered" && ln "$2" "$3" || exit 1
 printf '1 0 0:1 / %s rw - tmpfs tmpfs rw\\n' "$3" > "$NLS_AUDIO_ROOT/proc/self/mountinfo"
 echo pulse >> "$NLS_AUDIO_ROOT/mount-log";;
*) cp "$2" "$3"; echo apps >> "$NLS_AUDIO_ROOT/mount-log";;
esac
''')
        (self.bin / 'umount').write_text('''#!/bin/sh
case "$1" in
*/etc/pulse/default.pa)
 rm "$1" && mv "$1.covered" "$1" || exit 1
 : > "$NLS_AUDIO_ROOT/proc/self/mountinfo";;
*) cp "$NLS_AUDIO_ROOT/run/nls-audio/stock/S62apps" "$1";;
esac
''')

    def profile(self, voice, language):
        config = self.root / 'mnt/profile/userprofile/globalConfig.xml'
        config.parent.mkdir(parents=True, exist_ok=True)
        config.write_text('<?xml version="1.0" encoding="utf-8"?>\n<GlobalConfiguration>\n'
                          '\t<Setting name="MenuSpeak">0</Setting>\n\t%s\n'
                          '\t<Setting name="PrimaryTtsVoice">Sharona</Setting>\n'
                          '\t<Setting name="SystemLanguage">%s</Setting>\n</GlobalConfiguration>\n' % (voice, language))
        return config

    def prepare_speech(self):
        return subprocess.run([str(self.root / 'opt/bin/nls-speech'), 'prepare'],
                              env=self.env, capture_output=True, text=True, timeout=6, check=True)

    def test_31_start_gives_the_menu_voice_the_system_language(self):
        self.prepare_pulse_start()
        config = self.profile('<Setting name="PrimaryTtsLocale"/>', 'fr_CA')
        expected = config.read_text().replace('<Setting name="PrimaryTtsLocale"/>',
                                              '<Setting name="PrimaryTtsLocale">fr_CA</Setting>')
        self.run_service('start')
        self.assertEqual(config.read_text(), expected)
        self.assertEqual(sorted(x.name for x in config.parent.iterdir()), ['globalConfig.xml'])

    def test_31_a_menu_voice_in_another_language_follows_the_system(self):
        self.prepare_pulse_start()
        config = self.profile('<Setting name="PrimaryTtsLocale">de_DE</Setting>', 'en_US')
        self.prepare_speech()
        self.assertIn('\t<Setting name="PrimaryTtsLocale">en_US</Setting>\n', config.read_text())

    def test_31_a_menu_voice_in_the_system_language_stays(self):
        self.prepare_pulse_start()
        config = self.profile('<Setting name="PrimaryTtsLocale">en_GB</Setting>', 'en_US')
        before = config.read_bytes(), config.stat().st_ino
        self.prepare_speech()
        self.assertEqual((config.read_bytes(), config.stat().st_ino), before)

    def language_profiles(self, voice=''):
        path = self.root / 'mnt/profile/userprofile/global_languageprofile.xml'
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('<?xml version="1.0" encoding="utf-8"?>\n<LanguageProfile version="0.3">\n'
                        '    <CurrentProfile>1</CurrentProfile>\n    <Profile>\n        <Nickname>Default</Nickname>\n'
                        + voice + '        <Braille>\n            <InputBrailleGrade>2</InputBrailleGrade>\n'
                        '        </Braille>\n    </Profile>\n</LanguageProfile>\n')
        return path

    def test_31_a_language_profile_without_a_voice_gets_one_in_the_system_language(self):
        self.prepare_pulse_start()
        self.profile('<Setting name="PrimaryTtsLocale"/>', 'fr_CA')
        profiles = self.language_profiles()
        self.run_service('start')
        text = profiles.read_text()
        self.assertIn('        <TTS>\n            <Type>Acapela</Type>\n            <Name>Sharona</Name>\n'
                      '            <Language>fr_CA</Language>\n            <Rate>0</Rate>\n        </TTS>\n'
                      '        <Braille>\n', text)
        self.assertEqual(text.count('<TTS>'), 1)

    def test_31_a_language_profile_with_a_voice_stays(self):
        self.prepare_pulse_start()
        self.profile('<Setting name="PrimaryTtsLocale">en_US</Setting>', 'en_US')
        profiles = self.language_profiles('        <TTS>\n            <Name>Will</Name>\n        </TTS>\n')
        before = profiles.read_bytes(), profiles.stat().st_ino
        self.prepare_speech()
        self.assertEqual((profiles.read_bytes(), profiles.stat().st_ino), before)

    def test_301_leaves_the_profile_alone(self):
        config = self.profile('<Setting name="PrimaryTtsLocale"/>', 'en_US')
        profiles = self.language_profiles()
        before = config.read_bytes(), profiles.read_bytes()
        self.prepare_speech()
        self.assertEqual((config.read_bytes(), profiles.read_bytes()), before)

    def test_31_start_binds_pulse_before_apps_and_stop_restores_stock(self):
        self.prepare_pulse_start()
        pulse = self.root / 'etc/pulse/default.pa'
        stock = pulse.read_bytes()
        original_inode = pulse.stat().st_ino
        self.run_service('start')
        self.assertEqual(pulse.read_text(),
                         'load-module module-alsa-card device_id=0 use_ucm=true fragments=4 fragment_size=2048\n')
        self.assertEqual((self.root / 'mount-log').read_text().splitlines(), ['pulse', 'apps'])
        self.run_service('check')
        self.run_service('stop')
        self.assertEqual(pulse.read_bytes(), stock)
        self.assertEqual(pulse.stat().st_ino, original_inode)
        self.assertEqual(self.apps.read_bytes(), self.original)

    def worker_environment(self):
        pid = int((self.root / 'run/nls-audio/worker.pid').read_text())
        return dict(x.split('=', 1) for x in Path('/proc/%d/environ' % pid).read_bytes().decode().split('\0') if '=' in x)

    def test_31_leaves_the_volume_to_the_firmware_audio_server(self):
        self.prepare_pulse_start()
        (self.root / 'current-volume').write_text('0,0')
        self.run_service('start')
        mixer = (self.root / 'mixer-log').read_text()
        self.assertNotIn('cset name=Headphone Volume', mixer)
        self.assertIn('cset name=Headphone Switch on,on', mixer)
        self.assertEqual(self.worker_environment().get('NLS_AUDIO_FIRMWARE_VOLUME'), '1')

    def test_301_worker_keeps_the_volume(self):
        self.run_service('start')
        self.assertIn('cset name=Headphone Volume 32,32', (self.root / 'mixer-log').read_text())
        self.assertEqual(self.worker_environment().get('NLS_AUDIO_FIRMWARE_VOLUME'), '0')

    def test_31_worker_start_failure_rolls_back_pulse_binding(self):
        self.prepare_pulse_start()
        worker = self.lib / 'worker'
        worker.write_text('#!/bin/sh\nexit 7\n')
        self.rehash()
        self.assertNotEqual(self.run_service('start', check=False).returncode, 0)
        self.assertEqual((self.root / 'mount-log').read_text().splitlines(), ['pulse'])
        self.assertEqual((self.root / 'etc/pulse/default.pa').read_text(),
                         'load-module module-alsa-card device_id=0 use_ucm=true fragment_size=16384\n')
        self.assertFalse((self.root / 'run/nls-audio/pulse/mounted').exists())

    def test_audio_upgrade_replaces_the_previous_managed_buffer_configuration(self):
        self.prepare_pulse_start()
        helper = self.lib / 'pulse-config'
        current = helper.read_bytes()
        helper.write_bytes(current.replace(b'fragments=4 fragment_size=2048',
                                           b'fragments=3 fragment_size=1024'))
        self.rehash()
        self.run_service('start')
        target = self.root / 'etc/pulse/default.pa'
        self.assertIn('fragments=3 fragment_size=1024', target.read_text())
        helper.write_bytes(current)
        self.rehash()
        postinst = stage.lifecycle('nls-audio').get('postinst')
        if postinst is None:
            self.skipTest('set NLS_AUDIO_RECIPES to the recipe directory to run the postinst script')
        result = subprocess.run(['sh', '-s', '--', 'configure'],
                                input=postinst[0],
                                env=self.env, capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('fragments=4 fragment_size=2048', target.read_text())
        self.assertIn('Audio running', self.run_service('status').stdout)

    def test_known_menu_patch_selects_complete_profile_and_unknown_changes_fail(self):
        base = self.root / 'usr/lib/libBaseApp.so'
        stock = base.read_bytes()
        for version, name in [('3.0.1_build3486', 'firmware'), ('3.1.0_build4432', 'firmware-3.1')]:
            with self.subTest(version=version):
                base.write_bytes(stock)
                (self.root / 'etc/sw-versions').write_text('NLS_eReader ' + version + '\n')
                pins = (self.lib / 'firmware.sha256').read_text()
                (self.lib / (name + '.sha256')).write_text(pins)
                patched = b'known menu patch ' + version.encode()
                alternate = pins.replace(hashlib.sha256(stock).hexdigest(), hashlib.sha256(patched).hexdigest(), 1)
                (self.lib / (name + '-menus.sha256')).write_text(alternate)
                self.rehash()
                base.write_bytes(patched)
                result = self.run_service('check', check=False)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                other = self.root / 'usr/lib/libInputHandler.so'
                original = other.read_bytes()
                other.write_bytes(b'unknown input change')
                self.assertNotEqual(self.run_service('check', check=False).returncode, 0)
                other.write_bytes(original)
                base.write_bytes(patched + b'unknown change')
                self.assertNotEqual(self.run_service('check', check=False).returncode, 0)

    def test_modified_firmware_never_changes_startup_or_audio(self):
        (self.root / 'usr/lib/libBaseApp.so').write_bytes(b'different firmware')
        self.assertNotEqual(self.run_service('start', check=False).returncode, 0)
        self.assertEqual(self.apps.read_bytes(), self.original)
        self.assertFalse((self.root / 'mixer-log').exists())

    def test_damaged_package_never_changes_startup_or_audio(self):
        self.adapter.write_bytes(b'damaged')
        self.assertNotEqual(self.run_service('start', check=False).returncode, 0)
        self.assertFalse((self.root / 'mixer-log').exists())
        self.assertEqual(self.apps.read_bytes(), self.original)

    def test_wrapper_write_failure_stops_worker_and_restores_audio(self):
        run = self.root / 'run/nls-audio'
        (run / 'apps-wrapper').mkdir(parents=True)
        self.assertNotEqual(self.run_service('start', check=False).returncode, 0)
        self.assertIn('Audio stopped', self.run_service('status').stdout)
        self.assertFalse((run / 'capture.sock').exists())
        self.assertIn('cset name=Headphone Volume 57,57',
                      (self.root / 'mixer-log').read_text())
        self.assertEqual(self.apps.read_bytes(), self.original)

    def test_enable_disable_preserves_unrelated_hook(self):
        hook = self.root / 'etc/init.d/S61nls-audio'
        self.run_service('enable')
        self.assertTrue(hook.exists())
        self.run_service('disable')
        self.assertFalse(hook.exists())
        hook.write_text('unrelated startup script')
        self.assertNotEqual(self.run_service('enable', check=False).returncode, 0)
        self.assertEqual(hook.read_text(), 'unrelated startup script')


if __name__ == '__main__':
    unittest.main()
