"""Exercise the native engine boundary with real renderer processes."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

BASE = Path(__file__).resolve().parent


class AdapterTests(unittest.TestCase):
    def test_native_engine_protocol(self):
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            program = root / 'test-adapter'
            qemu=shlex.split(os.environ.get('QEMU_ARM',''))
            arm=bool(qemu)
            sanitize=['-fsanitize=address,undefined','-fno-omit-frame-pointer'] if os.environ.get('BREAD_SPEECH_SANITIZE')=='1' else []
            subprocess.run([('arm-linux-gnueabihf-gcc' if arm else 'gcc'), *(['-static'] if arm else []),
                            *sanitize,
                            '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-I', str(BASE.parent / 'include'),
                            str(BASE / 'test-adapter.c'), '-pthread', '-ldl', '-o', str(program)], check=True)
            catalog = root / 'catalog'
            catalog.write_text('first\tFirst engine\talpha\tAlpha\ten-US\t/unused\n'
                               'first\tFirst engine\tbeta\tBeta\tde-DE\t/unused\n'
                               'second\tSecond engine\talpha\tAnother\tfr-FR\t/unused\n')
            renderer = root / 'renderer'
            renderer.write_text('''#!/usr/bin/python3
import os,sys,time
assert sys.argv[1:3]==['first','alpha']
assert sys.argv[3] in ['80','180','270','450']
assert not os.environ.get('LD_PRELOAD')
assert not os.environ.get('LD_LIBRARY_PATH')
assert os.environ['BREAD_SPEECH_RUN']==os.environ['NLS_AUDIO_ROOT']+'/run/nls-speech'
assert 'NLS_SPEECH_RUN' not in os.environ
text=sys.stdin.buffer.read()
with open(os.environ['RENDER_LOG'],'a') as log:log.write(text.hex()+' '+sys.argv[3]+'\\n')
if text==b'fail': sys.exit(3)
if text==b'hang':
 open(os.environ['CHILD_PID'],'w').write(str(os.getpid()))
 time.sleep(60)
os.write(1,b'PCM!'*(25*len(text) if text.startswith(b'paced ') else 1))
if text==b'partial': sys.exit(3)
if text==b'eof':
 os.close(1)
 open(os.environ['CHILD_PID'],'w').write(str(os.getpid()))
 time.sleep(.1)
''')
            renderer.chmod(0o755)
            command=qemu+[str(program)]
            result = subprocess.run(command, env=dict(os.environ,
                BREAD_SPEECH_CATALOG=str(catalog), BREAD_SPEECH_RENDERER=str(renderer),
                NLS_AUDIO_ROOT=str(root), BREAD_SPEECH_RUN='/untrusted', NLS_SPEECH_RUN='/wrong-backend',
                CHILD_PID=str(root/'child.pid'), RENDER_LOG=str(root/'render.log')),
                capture_output=True, text=True, timeout=15)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS', result.stdout)
            log=(root/'render.log').read_text()
            self.assertIn(b'h i '.hex()+' 450',log)
            self.assertIn(b'C:\\a\\b'.hex()+' 450',log)
            # Word tracking still sends the engine whole phrases.
            self.assertEqual(log.count(b'paced words spread over one phrase'.hex()+' 450'),2)


if __name__ == '__main__':
    unittest.main()
