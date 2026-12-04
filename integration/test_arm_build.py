"""The ARM adapters import only what the reader's libraries provide.

Set NLS_SPEECH_BUILD_OUTPUT to the directory the build scripts wrote to. The
test checks the adapters found there and skips if there are none.
"""
from pathlib import Path
import os
import re
import subprocess
import unittest

BUILD = Path(os.environ.get('NLS_SPEECH_BUILD_OUTPUT', 'dist'))
LIMITS = {'GLIBC': (2, 26), 'GLIBCXX': (3, 4, 24), 'CXXABI': (1, 3, 11)}
ADAPTERS = ['nls-audio-capture.so', 'enhanced-speech-settings.so']
# The speech adapter's queue-event thread needs libpthread (separate before glibc 2.34).
LIBRARIES = {'libstdc++.so.6', 'libdl.so.2', 'libc.so.6', 'libgcc_s.so.1'}
EXTRA = {'nls-audio-capture.so': {'libpthread.so.0'}}


@unittest.skipUnless(any((BUILD / name).exists() for name in ADAPTERS),
                     'no ARM adapter in NLS_SPEECH_BUILD_OUTPUT')
class ArmBuildTests(unittest.TestCase):
    def test_adapters_stay_inside_the_reader_library_versions(self):
        for name in ADAPTERS:
            path = BUILD / name
            if not path.exists():
                continue
            with self.subTest(name=name):
                output = subprocess.check_output(
                    ['arm-linux-gnueabihf-readelf', '-d', '-V', '--wide', str(path)], text=True)
                self.assertEqual(set(re.findall(r'Shared library: \[([^]]+)\]', output)),
                                 LIBRARIES | EXTRA.get(name, set()))
                self.assertNotRegex(output, r'RPATH|RUNPATH|GLIBC_PRIVATE|__isoc23')
                for family, version in re.findall(r'(GLIBCXX|GLIBC|CXXABI)_([0-9.]+)', output):
                    self.assertLessEqual(tuple(map(int, version.split('.'))), LIMITS[family],
                                         family + '_' + version)


if __name__ == '__main__':
    unittest.main()
