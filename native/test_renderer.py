"""Provider WAV conversion at the actual subprocess boundary."""
from pathlib import Path
import io
import os
import struct
import subprocess
import tempfile
import unittest
import wave

BASE = Path(__file__).resolve().parent


class RendererTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.work.cleanup)
        cls.root = Path(cls.work.name)
        cls.program = cls.root / 'renderer'
        subprocess.run(['gcc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                        str(BASE / 'renderer.c'), '-o', str(cls.program)], check=True)
        cls.provider = cls.root / 'providers'
        cls.provider.write_text('''#!/usr/bin/python3
import os,sys
assert sys.argv[1:]==['synthesize','engine','person','180']
assert not os.environ.get('LD_PRELOAD')
assert not os.environ.get('LD_LIBRARY_PATH')
assert sys.stdin.buffer.read()==b'Hello'
with open(os.environ['WAV'], 'rb') as f:
 while byte:=f.read(int(os.environ.get('FRAGMENT','4096'))):
  os.write(1,byte)
sys.exit(int(os.environ.get('PROVIDER_EXIT','0')))
''')
        cls.provider.chmod(0o755)

    def convert(self, data, **extra):
        wav = self.root / 'input.wav'
        wav.write_bytes(data)
        return subprocess.run([str(self.program), 'engine', 'person', '180'], input=b'Hello',
                              env=dict(os.environ, BREAD_SPEECH_PROVIDERS=str(self.provider),
                                       WAV=str(wav), **extra), capture_output=True, timeout=3)

    @staticmethod
    def wav(rate=22050, channels=1, frames=100, width=2):
        output = io.BytesIO()
        with wave.open(output, 'wb') as wav:
            wav.setparams((channels, width, rate, 0, 'NONE', 'not compressed'))
            wav.writeframes((struct.pack('<h', 1000) * channels if width==2 else b'\x80'*channels) * frames)
        return output.getvalue()

    def test_pcm_resampling_and_stereo_downmix(self):
        for rate in [8000, 11025, 16000, 22050, 44100, 48000]:
            for channels in [1, 2]:
                with self.subTest(rate=rate, channels=channels):
                    result = self.convert(self.wav(rate, channels, rate // 100))
                    self.assertEqual(result.returncode, 0, result.stderr)
                    frames = ((rate // 100) * 22050 + rate - 1) // rate
                    self.assertEqual(len(result.stdout), frames * 2)
                    self.assertEqual(set(struct.unpack('<%dh' % frames, result.stdout)), {1000})

    def test_streaming_placeholder_sizes_and_fragmented_headers(self):
        data = bytearray(self.wav())
        data[4:8] = struct.pack('<I', 0x7ffff024)
        data[40:44] = struct.pack('<I', 0x7ffff000)
        result = self.convert(data, FRAGMENT='1')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, struct.pack('<h', 1000) * 100)

    def test_unknown_chunks_and_odd_padding(self):
        data = self.wav()
        data = data[:12] + b'JUNK' + struct.pack('<I', 3) + b'abc\0' + data[12:]
        result = self.convert(data)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(len(result.stdout), 200)

    def test_rejects_unsupported_empty_and_truncated_audio(self):
        for data in [b'', b'RIFF', self.wav(width=1), self.wav()[:-1]]:
            with self.subTest(size=len(data)):
                self.assertNotEqual(self.convert(data).returncode, 0)
        self.assertNotEqual(self.convert(self.wav(), PROVIDER_EXIT='3').returncode, 0)

    def test_valid_zero_sample_wave_is_silent_success(self):
        result=self.convert(self.wav(frames=0))
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(result.stdout,b'')

    def test_chunks_after_declared_audio_do_not_break_the_provider_pipe(self):
        result=self.convert(self.wav()+b'LIST'+struct.pack('<I',65536)+bytes(65536))
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(result.stdout,struct.pack('<h',1000)*100)


if __name__ == '__main__':
    unittest.main()
