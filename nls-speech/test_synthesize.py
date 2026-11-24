from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testenv import AUDIO, INCLUDE


class BackendTests(unittest.TestCase):
    def test_registered_voice_receives_normalized_text_and_rate_announcements(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            control, providers = root / 'control', root / 'providers'
            for source, output in [(AUDIO / 'control.c', control), (ROOT.parent / 'common/providers.c', providers)]:
                subprocess.run(['gcc', '-O2', '-I', str(AUDIO), str(source), '-o', str(output)], check=True)
            executable = root / 'opt/lib/test-speech/provider'
            executable.parent.mkdir(parents=True)
            executable.write_text('''#!/bin/sh
case "$1" in
 voices) printf 'first\\tFirst voice\\nsecond\\tSecond voice\\n';;
 synthesize) printf '%s\\n' "$@" > "$NLS_AUDIO_ROOT/selected-arguments"; cat;;
 *) exit 2;;
esac
''')
            executable.chmod(0o755)
            manifests = root / 'opt/share/nls-speech/synthesizers'
            manifests.mkdir(parents=True)
            (manifests / 'test.conf').write_text('name=Test speech\ncommand=/opt/lib/test-speech/provider\ndefault_voice=first\n')
            normalizer = root / 'normalizer'
            normalizer.write_text('#!/bin/sh\nsed "s/BRAILLE/a/g"\n')
            normalizer.chmod(0o755)
            env = dict(os.environ, NLS_AUDIO_ROOT=directory, NLS_AUDIO_CONTROL=str(control),
                       NLS_SPEECH_PROVIDERS=str(providers), NLS_SPEECH_NORMALIZER=str(normalizer))
            for command in [[str(control), 'set', 'rate', '205'],
                            [str(providers), 'set', 'synthesizer', 'test'],
                            [str(providers), 'set', 'voice', 'second']]:
                subprocess.run(command, env=env, check=True)
            text = 'BRAILLE; $(touch unexpected)'
            result = subprocess.run(['sh', str(ROOT / 'synthesize'), 'say'], env=env,
                                    input=text, text=True, capture_output=True, check=True)
            self.assertEqual(result.stdout, 'a; $(touch unexpected)')
            self.assertEqual((root / 'selected-arguments').read_text(), 'synthesize\nsecond\n205\n')
            result = subprocess.run(['sh', str(ROOT / 'synthesize'), 'announce-rate'], env=env,
                                    capture_output=True, text=True, check=True)
            self.assertEqual(result.stdout, 'Rate 34 percent')
            self.assertEqual((root / 'selected-arguments').read_text(), 'synthesize\nsecond\n205\n')

    def test_rate_persists_quietly_and_text_uses_stdin(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            engine = root / 'engine'
            engine.write_text('#!/bin/sh\nprintf "%s\\n" "$@" > "$NLS_TEST_ARGS"\ncat\n')
            engine.chmod(0o755)
            helper = root / 'control'
            subprocess.run(['gcc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                            str(AUDIO / 'control.c'), '-o', str(helper)], check=True)
            providers = root / 'providers'
            providers.write_text('''#!/bin/sh
test "$1" = render || exit 9
exec "$NLS_SPEECH_ESPEAK" --stdin --stdout -v selected-voice -s "$2" -a 40 -b 1
''')
            providers.chmod(0o755)
            env = dict(os.environ, NLS_AUDIO_ROOT=directory, NLS_AUDIO_CONTROL=str(helper),
                       NLS_SPEECH_PROVIDERS=str(providers),
                       NLS_SPEECH_RUN=str(root / 'run/nls-speech'),
                       NLS_SPEECH_ESPEAK=str(engine), NLS_TEST_ARGS=str(root / 'args'))
            def run(*args, text=''):
                return subprocess.run(['sh', str(ROOT / 'synthesize'), *args],
                                      input=text, text=True, capture_output=True, env=env, check=True)
            self.assertEqual(run('rate-up', '--quiet').stdout, '')
            rate_file = root / 'run/nls-speech/rate'
            self.assertEqual(rate_file.read_text().strip(), '160')
            persisted = subprocess.check_output([str(helper), 'get', 'rate'], env=env)
            self.assertEqual(persisted, b'160\n', 'Shortcut rate did not persist across reboot')
            self.assertFalse((root / 'args').exists())
            text = 'café; $(touch unexpected)'
            self.assertEqual(run('say', text=text).stdout, text)
            self.assertIn('-v\nselected-voice\n', (root / 'args').read_text())
            self.assertIn('-s\n160\n', (root / 'args').read_text())
            self.assertEqual(run('rate-down').stdout, 'Rate 18 percent')
            self.assertEqual(run('announce-rate').stdout, 'Rate 18 percent')
            self.assertEqual(rate_file.read_text().strip(), '145')
            subprocess.run([str(helper), 'set', 'rate', '450'], env=env, check=True)
            run('rate-up', '--quiet')
            self.assertEqual(rate_file.read_text().strip(), '450')
            rate_file.write_text('80\n')
            run('say', text='persisted')
            self.assertIn('-s\n450\n', (root / 'args').read_text())
            subprocess.run([str(helper), 'set', 'rate', '80'], env=env, check=True)
            run('rate-down', '--quiet')
            self.assertEqual(rate_file.read_text().strip(), '80')
