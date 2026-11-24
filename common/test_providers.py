"""Package-installed synthesizer discovery and persistent selection contract."""
from pathlib import Path
import io
import json
import os
import shlex
import signal
import subprocess
import sys
import tempfile
import time
import unittest
import wave

BASE = Path(__file__).resolve().parent
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testenv import AUDIO, INCLUDE


class ProvidersTests(unittest.TestCase):
    def setUp(self):
        self.work = tempfile.TemporaryDirectory(prefix='nls-providers-')
        self.addCleanup(self.work.cleanup)
        self.root = Path(self.work.name)
        self.assertTrue((BASE / 'providers.c').exists(), 'Provider discovery helper is missing')
        self.helper = self.root / 'providers'
        self.control = self.root / 'control'
        for source, output in [(BASE / 'providers.c', self.helper), (AUDIO / 'control.c', self.control)]:
            subprocess.run(['gcc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-I', str(AUDIO), str(source), '-o', str(output)], check=True)
        self.manifests = self.root / 'opt/share/nls-speech/synthesizers'
        self.manifests.mkdir(parents=True)
        self.config = self.root / 'opt/etc/nls-audio.conf'
        self.engine = self.root / 'engine'
        self.engine.write_text('''#!/usr/bin/python3
from pathlib import Path
import io,json,os,sys,wave
root=Path(os.environ['NLS_AUDIO_ROOT'])
if sys.argv[1:] == ['--voices']:
 print((root/'languages').read_text(),end=''); sys.exit(0)
if sys.argv[1:] == ['--voices=variant']:
 print((root/'variants').read_text(),end=''); sys.exit(0)
text=sys.stdin.read()
(root/'rendered').write_text(json.dumps({'argv':sys.argv[1:],'text':text,'group':os.getpgrp(),'loader':os.environ.get('LD_LIBRARY_PATH')}))
out=io.BytesIO()
with wave.open(out,'wb') as wav:
 wav.setparams((1,2,22050,0,'NONE','not compressed')); wav.writeframes(b'\\0\\0'*10)
sys.stdout.buffer.write(out.getvalue())
''')
        self.engine.chmod(0o755)
        for target, source in [('languages', 'espeak-voices.txt'), ('variants', 'espeak-variants.txt')]:
            (self.root / target).write_bytes((BASE / 'fixtures' / source).read_bytes())
        espeak = self.root / 'opt/lib/bread-speech-common/espeak-provider'
        espeak.parent.mkdir(parents=True)
        espeak.write_bytes((BASE / 'providers/espeak-provider').read_bytes()); espeak.chmod(0o755)
        (self.manifests / 'espeak.conf').write_bytes((BASE / 'providers/espeak.conf').read_bytes())
        self.env = dict(os.environ, NLS_AUDIO_ROOT=str(self.root), NLS_SPEECH_ESPEAK=str(self.engine),
                        LD_LIBRARY_PATH='/absent/provider-loader-fixture')

    def run_helper(self, *args, check=True, text=''):
        return subprocess.run([str(self.helper), *map(str, args)], env=self.env,
                              input=text.encode(), capture_output=True, check=check, timeout=8)

    def plugin(self, name='plugin', catalog='alpha\tAlpha Voice\nbeta\tBeta Voice\n', body=None, extra='',
               default='alpha'):
        command = self.root / ('opt/lib/' + name)
        command.parent.mkdir(parents=True, exist_ok=True)
        if body is None:
            body = '#!/bin/sh\nif [ "$1" = voices ]; then printf "%s" ' + shlex.quote(catalog) + '; else\n' + \
                   'exec "$NLS_SPEECH_ESPEAK" -v "$2" -s "$3"\nfi\n'
        command.write_text(body); command.chmod(0o755)
        (self.manifests / (name + '.conf')).write_text(
            'name=Plugin Synthesizer\ncommand=/opt/lib/' + name + '\ndefault_voice=' + default + '\n' + extra)
        return command

    def get(self, field):
        return self.run_helper('get', field).stdout.decode().strip()

    def test_canonical_registration_overrides_legacy_without_duplicate_ids(self):
        self.plugin()
        canonical = self.root / 'opt/share/bread-speech/synthesizers'
        canonical.mkdir(parents=True)
        old = self.manifests / 'plugin.conf'
        (canonical / old.name).write_text(old.read_text().replace('name=Plugin Synthesizer', 'name=New Plugin'))
        self.assertEqual(self.run_helper('list').stdout, b'espeak\teSpeak\nplugin\tNew Plugin\n')
        old.unlink()
        self.assertEqual(self.run_helper('voices', 'plugin').stdout, b'alpha\tAlpha Voice\nbeta\tBeta Voice\n')
        (canonical / 'plugin.conf').unlink()
        self.assertEqual(self.run_helper('list').stdout, b'espeak\teSpeak\n')

    def test_common_default_survives_without_settings_registration(self):
        default = self.root / 'opt/lib/bread-speech-common/espeak.conf'
        default.write_bytes((BASE / 'providers/espeak.conf').read_bytes())
        (self.manifests / 'espeak.conf').write_text(
            (BASE / 'providers/espeak.conf').read_text().replace('name=eSpeak', 'name=Registered eSpeak'))
        self.assertEqual(self.run_helper('list').stdout, b'espeak\tRegistered eSpeak\n')
        (self.manifests / 'espeak.conf').unlink()
        self.manifests.rmdir()
        self.assertEqual(self.run_helper('list').stdout, b'espeak\teSpeak\n')
        self.assertEqual(self.get('voice'), 'en-us')
        with wave.open(io.BytesIO(self.run_helper('render', '180', text='Default speech').stdout)) as wav:
            self.assertEqual(wav.getframerate(), 22050)

    def test_stock_catalog_discovers_languages_and_native_variants(self):
        self.assertEqual(self.run_helper('list').stdout, b'espeak\teSpeak\n')
        voices = self.run_helper('voices', 'espeak').stdout.decode().splitlines()
        self.assertTrue(any(line.startswith('en-us\t') for line in voices))
        self.assertTrue(any(line.startswith('en-us+f1\t') for line in voices))
        self.assertGreaterEqual(len(voices), 30)
        self.assertEqual((self.get('synthesizer'), self.get('voice')), ('espeak', 'en-us'))
        catalog=self.run_helper('catalog').stdout.decode().splitlines()
        german=next(line.split('\t') for line in catalog if line.split('\t')[2]=='de')
        self.assertEqual(german[4],'de')

    def test_plugin_selection_voice_render_and_uninstall_fallback_preserve_numeric_preferences(self):
        self.plugin()
        subprocess.run([str(self.control), 'set', 'rate', '230'], env=self.env, check=True)
        self.run_helper('set', 'synthesizer', 'plugin')
        self.assertEqual((self.get('synthesizer'), self.get('voice')), ('plugin', 'alpha'))
        self.run_helper('set', 'voice', 'beta')
        result = self.run_helper('render', '230', text='normalized text')
        with wave.open(io.BytesIO(result.stdout)) as wav:
            self.assertEqual(wav.getframerate(), 22050)
        rendered = json.loads((self.root / 'rendered').read_text())
        self.assertEqual(rendered['argv'], ['-v', 'beta', '-s', '230'])
        self.assertEqual(rendered['text'], 'normalized text')
        self.assertEqual(rendered['group'], os.getpgrp())
        self.assertIsNone(rendered['loader'])
        (self.manifests / 'plugin.conf').unlink()
        self.assertEqual((self.get('synthesizer'), self.get('voice')), ('espeak', 'en-us'))
        self.assertIn('rate=230\n', self.config.read_text())

    def test_removed_selected_voice_falls_back_without_resetting_selection(self):
        command = self.plugin()
        self.run_helper('set', 'synthesizer', 'plugin')
        self.run_helper('set', 'voice', 'beta')
        original = self.config.read_bytes()
        command.write_text('#!/bin/sh\nprintf "alpha\\tAlpha Voice\\n"\n'); command.chmod(0o755)
        self.assertEqual((self.get('synthesizer'), self.get('voice')), ('espeak', 'en-us'))
        self.assertEqual(self.config.read_bytes(), original)

    def test_reselecting_current_synthesizer_preserves_voice_and_changes_pick_default(self):
        self.run_helper('set', 'voice', 'en-us+f1')
        self.run_helper('set', 'synthesizer', 'espeak')
        self.assertEqual(self.get('voice'), 'en-us+f1')
        command = self.plugin()
        self.run_helper('set', 'synthesizer', 'plugin')
        self.assertEqual(self.get('voice'), 'alpha')
        self.run_helper('set', 'voice', 'beta')
        self.run_helper('set', 'synthesizer', 'plugin')
        self.assertEqual(self.get('voice'), 'beta')
        command.write_text('#!/bin/sh\nprintf "alpha\\tAlpha Voice\\n"\n'); command.chmod(0o755)
        self.run_helper('set', 'synthesizer', 'plugin')
        self.assertEqual(self.get('voice'), 'alpha')

    def test_catalog_lists_working_providers_with_voice_languages_and_commands(self):
        self.plugin('alpha', 'alpha\tAlpha Voice\nbeta\tBeta Voice\tde-DE\n')
        self.plugin('french', 'alpha\tAlpha Voice\n', extra='language=fr-FR\n')
        self.plugin('regions', 'en-GB\tBritish\nalpha\tAlpha Voice\tit-it\n', default='en-GB')
        self.plugin('broken', '')
        (self.manifests / 'espeak.conf').unlink()
        rows = [line.split('\t') for line in self.run_helper('catalog').stdout.decode().splitlines()]
        self.assertEqual(rows, [
            ['alpha', 'Plugin Synthesizer', 'alpha', 'Alpha Voice', 'en-US', '/opt/lib/alpha'],
            ['alpha', 'Plugin Synthesizer', 'beta', 'Beta Voice', 'de-DE', '/opt/lib/alpha'],
            ['french', 'Plugin Synthesizer', 'alpha', 'Alpha Voice', 'fr-FR', '/opt/lib/french'],
            ['regions', 'Plugin Synthesizer', 'alpha', 'Alpha Voice', 'it-IT', '/opt/lib/regions'],
            ['regions', 'Plugin Synthesizer', 'en-GB', 'British', 'en-GB', '/opt/lib/regions']])
        # Two-column voices output is unchanged for existing menus.
        self.assertEqual(self.run_helper('voices', 'alpha').stdout, b'alpha\tAlpha Voice\nbeta\tBeta Voice\n')

    def test_explicit_synthesis_uses_channel_voice_without_changing_preferences(self):
        self.plugin()
        self.run_helper('set', 'synthesizer', 'espeak')
        before = self.config.read_bytes()
        result = self.run_helper('synthesize', 'plugin', 'beta', '230', text='native channel')
        self.assertTrue(result.stdout.startswith(b'RIFF'))
        rendered = json.loads((self.root / 'rendered').read_text())
        self.assertEqual(rendered['argv'], ['-v', 'beta', '-s', '230'])
        self.assertEqual(rendered['text'], 'native channel')
        self.assertEqual(self.config.read_bytes(), before)
        for args in [('missing', 'beta', '230'), ('plugin', 'missing', '230'),
                     ('plugin', 'beta', '79'), ('plugin', 'beta', '451')]:
            self.assertNotEqual(self.run_helper('synthesize', *args, check=False).returncode, 0)

    def test_invalid_voice_or_manifest_languages_are_rejected(self):
        self.plugin('badvoice', 'alpha\tAlpha Voice\tnot a tag\n')
        self.plugin('extra', 'alpha\tAlpha Voice\ten-US\tsurplus\n')
        self.plugin('badmanifest', extra='language=english\n')
        self.plugin('twice', extra='language=en-US\nlanguage=en-GB\n')
        for name in ['badvoice', 'extra']:
            self.assertNotEqual(self.run_helper('voices', name, check=False).returncode, 0)
        listed = self.run_helper('list').stdout
        self.assertNotIn(b'badmanifest\t', listed)
        self.assertNotIn(b'twice\t', listed)
        catalog = self.run_helper('catalog').stdout.decode()
        self.assertNotIn('badvoice\t', catalog)
        self.assertIn('espeak\teSpeak\ten-us\t', catalog)

    def test_invalid_setters_leave_config_byte_for_byte_unchanged(self):
        self.run_helper('set', 'synthesizer', 'espeak')
        original = self.config.read_bytes()
        for field, value in [('synthesizer', '../bad'), ('synthesizer', 'missing'),
                             ('voice', 'missing'), ('voice', 'a\tbad'), ('voice', 'x' * 65), ('unknown', 'x')]:
            self.assertNotEqual(self.run_helper('set', field, value, check=False).returncode, 0)
            self.assertEqual(self.config.read_bytes(), original)

    def test_broken_duplicate_empty_and_oversized_catalogs_are_rejected(self):
        self.plugin('duplicate', 'alpha\tA\nalpha\tB\n')
        self.plugin('empty', '')
        self.plugin('bad-id', '../alpha\tInvalid\n')
        self.plugin('oversized', body='#!/bin/sh\nhead -c 70000 /dev/zero\n')
        (self.manifests / 'bad-manifest.conf').write_text('name=Broken\nname=Duplicate\ncommand=/bin/sh\ndefault_voice=alpha\n')
        listed = self.run_helper('list').stdout
        self.assertNotIn(b'bad-manifest\t', listed)
        for name in ['duplicate', 'empty', 'bad-id', 'oversized']:
            self.assertNotEqual(self.run_helper('voices', name, check=False).returncode, 0)

    def test_list_does_not_execute_provider_catalogs(self):
        self.plugin('slow', body='#!/bin/sh\necho called > "$NLS_AUDIO_ROOT/catalog-called"\nsleep 20\n')
        started = time.monotonic()
        listed = self.run_helper('list').stdout
        self.assertLess(time.monotonic() - started, 1)
        self.assertIn(b'slow\tPlugin Synthesizer\n', listed)
        self.assertFalse((self.root / 'catalog-called').exists())

    def test_render_uses_catalog_cache_until_provider_changes(self):
        command = self.plugin(body='''#!/bin/sh
if [ "$1" = voices ]; then
 echo called >> "$NLS_AUDIO_ROOT/catalog-calls"
 printf 'alpha\\tAlpha Voice\\n'
else exec "$NLS_SPEECH_ESPEAK" -v "$2" -s "$3"; fi
''')
        self.run_helper('set', 'synthesizer', 'plugin')
        calls = self.root / 'catalog-calls'
        self.assertEqual(len(calls.read_text().splitlines()), 1)
        for _ in range(3):
            self.run_helper('render', 145, text='a')
        self.assertEqual(len(calls.read_text().splitlines()), 1)
        command.write_text(command.read_text() + '# new provider revision\n')
        self.run_helper('render', 145, text='b')
        self.assertEqual(len(calls.read_text().splitlines()), 2)

    def test_voice_data_package_refresh_invalidates_cache_without_executable_change(self):
        self.plugin(body='#!/bin/sh\nif [ "$1" = voices ]; then cat "$NLS_AUDIO_ROOT/catalog-data";\nelse exec "$NLS_SPEECH_ESPEAK" -v "$2" -s "$3"; fi\n')
        data = self.root / 'catalog-data'
        data.write_text('alpha\tAlpha Voice\nbeta\tBeta Voice\n')
        self.run_helper('set', 'synthesizer', 'plugin')
        self.run_helper('set', 'voice', 'beta')
        original = self.config.read_bytes()
        data.write_text('alpha\tAlpha Voice\n')
        self.run_helper('refresh', 'plugin')
        self.run_helper('render', 145, text='after voice uninstall')
        rendered = json.loads((self.root / 'rendered').read_text())
        self.assertIn('en-us', rendered['argv'])
        self.assertEqual(self.config.read_bytes(), original)

    def test_failed_catalog_is_negatively_cached_for_render_but_menu_can_retry(self):
        self.plugin('slow', body='#!/bin/sh\necho called >> "$NLS_AUDIO_ROOT/catalog-calls"\nsleep 20\n')
        self.config.parent.mkdir(parents=True)
        self.config.write_text('synthesizer=slow\nvoice=alpha\n')
        self.run_helper('render', 145, text='first fallback')
        started = time.monotonic()
        self.run_helper('render', 145, text='fast fallback')
        self.assertLess(time.monotonic() - started, 1)
        calls = self.root / 'catalog-calls'
        self.assertEqual(len(calls.read_text().splitlines()), 1)
        self.assertNotEqual(self.run_helper('voices', 'slow', check=False).returncode, 0)
        self.assertEqual(len(calls.read_text().splitlines()), 2)

    def test_nul_manifest_and_more_than_512_voices_are_rejected(self):
        self.plugin('nul')
        (self.manifests / 'nul.conf').write_bytes(b'name=Hidden\0invalid\ncommand=/opt/lib/nul\ndefault_voice=alpha\n')
        self.assertNotIn(b'nul\t', self.run_helper('list').stdout)
        self.plugin('many', 'alpha\tAlpha\n' + ''.join('v%d\tVoice\n' % i for i in range(512)))
        self.assertNotEqual(self.run_helper('voices', 'many', check=False).returncode, 0)

    def test_catalog_timeout_kills_process_group_and_other_providers_still_work(self):
        self.plugin('slow', body='#!/bin/sh\nsleep 20 &\necho $! > "$NLS_AUDIO_ROOT/listing-child"\nwait\n')
        started = time.monotonic()
        self.assertNotEqual(self.run_helper('voices', 'slow', check=False).returncode, 0)
        self.assertLess(time.monotonic() - started, 4)
        pid = int((self.root / 'listing-child').read_text())
        self.assertFalse(Path('/proc/%d/exe' % pid).exists(), 'Timed-out listing descendant survived')

    def test_cold_render_cancellation_kills_detached_catalog_descendants(self):
        self.plugin('slow', body='#!/bin/sh\nsleep 20 &\necho "$$ $!" > "$NLS_AUDIO_ROOT/listing-pids"\nwait\nprintf "alpha\\tAlpha Voice\\n"\n')
        self.config.parent.mkdir(parents=True)
        self.config.write_text('synthesizer=slow\nvoice=alpha\n')
        process = subprocess.Popen([str(self.helper), 'render', '145'], env=self.env,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, start_new_session=True)
        pids = self.root / 'listing-pids'
        try:
            deadline = time.monotonic() + 2
            while not pids.exists() and time.monotonic() < deadline:
                time.sleep(0.01)
            self.assertTrue(pids.exists(), 'Cold rendering did not start catalog discovery')
            os.killpg(process.pid, signal.SIGTERM)
            process.communicate(timeout=3)
            self.assertEqual(process.returncode, -signal.SIGTERM)
            for pid in map(int, pids.read_text().split()):
                self.assertFalse(Path('/proc/%d/exe' % pid).exists(), 'Cancelled rendering leaked catalog process')
        finally:
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGKILL); process.communicate(timeout=2)
            if pids.exists():
                try: os.killpg(int(pids.read_text().split()[0]), signal.SIGKILL)
                except ProcessLookupError: pass

    def test_selection_and_numeric_updates_share_lock_without_lost_keys(self):
        self.plugin()
        self.config.parent.mkdir(parents=True)
        self.config.write_text('# custom\nfuture_key=retained\n')
        commands = [[str(self.helper), 'set', 'synthesizer', 'plugin'] if i % 2 else
                    [str(self.control), 'adjust', 'rate', '1'] for i in range(20)]
        processes = [subprocess.Popen(command, env=self.env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                     for command in commands]
        for process in processes:
            out, err = process.communicate(timeout=8)
            self.assertEqual(process.returncode, 0, err)
        self.assertEqual(subprocess.check_output([str(self.control), 'get', 'rate'], env=self.env), b'155\n')
        self.assertEqual((self.get('synthesizer'), self.get('voice')), ('plugin', 'alpha'))
        self.assertIn('future_key=retained\n', self.config.read_text())
