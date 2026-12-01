"""Exercise braille echo translation through the stock gdbus CLI boundary."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

BASE = Path(__file__).resolve().parent

class Normalize(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory(); cls.addClassCleanup(cls.work.cleanup)
        cls.root = Path(cls.work.name); cls.binary = cls.root / 'normalize'
        source = BASE / 'normalize.c'
        assert source.exists(), 'Missing braille echo normalizer'
        subprocess.run(['gcc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-I' + str(BASE.parent / 'include'), str(source), '-o', str(cls.binary)], check=True)
        cls.bus = cls.root / 'gdbus'
        cls.bus.write_text("""#!/bin/sh
case "$*" in
*getGrade1TranslatorForPreferredEntry*) printf '%s\\n' "${TEST_INFO:-((1, 'en', false, 'English UEB Duxbury grade 1'),)}";;
*backW*) printf '%s\\n' "$@" > "$TEST_ARGS"; printf '%s\\n' "$TEST_RESULT";;
esac
""")
        cls.bus.chmod(0o755)

    def run_text(self, text, result="((false, 0, [0, 1], [true, true], [uint32 97], [uint32 10241], 'English UEB Duxbury grade 1'),)", **extra):
        args = self.root / 'args'; args.unlink(missing_ok=True)
        env = dict(os.environ, NLS_SPEECH_GDBUS=str(self.bus), TEST_ARGS=str(args), TEST_RESULT=result, **extra)
        p = subprocess.run([str(self.binary)], input=text.encode(), capture_output=True, env=env, timeout=3)
        self.assertEqual(p.returncode, 0, p.stderr)
        return p.stdout.decode(), args.read_text() if args.exists() else None

    def test_plain_prompts_and_unicode_are_unchanged_without_bus_calls(self):
        for text in ('create file', 'caf\u00e9', '\U0001f600', '\u28fffolder', 'x' * 5000):
            output, args = self.run_text(text)
            self.assertEqual(output, text); self.assertIsNone(args)

    def test_braille_uses_active_translator_and_translated_array(self):
        output, args = self.run_text('\u2801')
        self.assertEqual(output, 'a')
        self.assertIn('English UEB Duxbury grade 1\n', args)
        self.assertIn('[uint32 10241]\n', args)

    def test_empty_translation_never_echoes_original_braille_array(self):
        output, _ = self.run_text('\u2801', "((false, 0, [], [], @au [], [uint32 10241], 'ID'),)")
        self.assertEqual(output, 'dot 1')

    def test_translation_preserves_nonascii_and_multiple_characters(self):
        output, _ = self.run_text('\u2801', "((false, 0, [9], [], [uint32 233, 97], [uint32 10241], 'ID'),)")
        self.assertEqual(output, '\u00e9a')

    def test_malformed_reply_falls_back_to_dot_description(self):
        output, _ = self.run_text('\u28c1', 'malformed')
        self.assertEqual(output, 'dots 1 7 8')

    def test_blank_cell_is_announced_as_space(self):
        output, args = self.run_text('\u2800')
        self.assertEqual(output, 'space'); self.assertIsNone(args)

    def test_translator_id_quotes_remain_one_argument(self):
        output, args = self.run_text('\u2801', TEST_INFO="((1, 'en', false, 'Reader\\\'s table'),)")
        self.assertEqual(output, 'a'); self.assertIn("Reader's table\n", args)

    def test_firmware_pauses_become_spaces_or_punctuation_and_trail_silently(self):
        for text, expected in (
                ('user settings\\pau=100\\\\pau=300\\', 'user settings'),
                ('speech settings\\pau=100\\: \\pau=100\\ on\\pau=100\\\\pau=300\\', 'speech settings :   on'),
                ('one\\pau=300\\two', 'one, two'),
                ('one.\\pau=600\\two', 'one. two'),
                ('one\\pau=600\\two', 'one. two'),
                ('bad\\pau=x\\tag', 'bad\\pau=x\\tag')):
            output, args = self.run_text(text)
            self.assertEqual(output, expected); self.assertIsNone(args)

    def test_spelled_text_becomes_separate_letters(self):
        output, _ = self.run_text('file \\rms=1\\ab c\\rms=0\\ saved')
        self.assertEqual(output, 'file a b c   saved')

if __name__ == '__main__': unittest.main()
