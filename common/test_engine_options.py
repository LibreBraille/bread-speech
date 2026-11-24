"""Engine-defined settings use bounded metadata and literal argv values."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest

BASE = Path(__file__).resolve().parent
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testenv import AUDIO, INCLUDE
SCHEMA = (
    "settings\t1\n"
    "setting\tenabled\tbool\tEnabled\t0\t\t\t\t\n"
    "setting\tgain\tint\tGain\t0\t-12\t12\t1\t\n"
    "setting\tpitch\tint\tPitch override\t\t1\t24000\t1\t\n"
    "setting\tmode\tchoice\tMode\twarm\t\t\t\t\n"
    "choice\tmode\twarm\tWarm\n"
    "choice\tmode\tbright\tBright\n"
    "setting\tdictionary\tfile\tDictionary\t\t\t\t\t4096\n"
)


class EngineOptionsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory(prefix="engine-options-build-")
        cls.addClassCleanup(cls.build.cleanup)
        cls.helper = Path(cls.build.name) / "providers"
        subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-I", str(AUDIO),
                        str(BASE / "providers.c"), "-o", str(cls.helper)], check=True)

    def setUp(self):
        self.work = tempfile.TemporaryDirectory(prefix="engine-options-")
        self.addCleanup(self.work.cleanup)
        self.root = Path(self.work.name)
        manifests = self.root / "opt/share/nls-speech/synthesizers"
        manifests.mkdir(parents=True)
        provider = self.root / "opt/lib/example/provider"
        provider.parent.mkdir(parents=True)
        provider.write_text("""#!/usr/bin/python3
from pathlib import Path
import json,os,sys,time
r=Path(os.environ['NLS_AUDIO_ROOT']); args=sys.argv[1:]
if args==['schema']:
 if (r/'slow').exists():time.sleep(10)
 if (r/'legacy').exists():sys.exit(2)
 sys.stdout.buffer.write((r/'schema').read_bytes());sys.exit(0)
values=json.loads((r/'values').read_text())
if args==['option-values']:
 if (r/'bulk-override').exists():sys.stdout.buffer.write((r/'bulk-override').read_bytes());sys.exit(0)
 print('values\\t1')
 for key,value in values.items():print('value\\t'+key+'\\t'+value)
 sys.exit(0)
if len(args)==2 and args[0]=='option-get':
 print(values.get(args[1],''));sys.exit(0)
if len(args)==3 and args[0]=='option-set':
 with (r/'calls').open('a') as log:log.write(json.dumps(args)+'\\n')
 if (r/'fail-set').exists():sys.exit(1)
 values[args[1]]=args[2];(r/'values').write_text(json.dumps(values));sys.exit(0)
if args==['voices']:print('v1\\tExample voice');sys.exit(0)
sys.exit(2)
""")
        provider.chmod(0o755)
        (manifests / "example.conf").write_text(
            "name=Example\ncommand=/opt/lib/example/provider\ndefault_voice=v1\n")
        (self.root / "schema").write_text(SCHEMA)
        (self.root / "values").write_text(json.dumps(
            dict(enabled="0", gain="0", pitch="", mode="warm", dictionary="")))
        self.env = dict(os.environ, NLS_AUDIO_ROOT=str(self.root))

    def call(self, *args):
        return subprocess.run([str(self.helper), *args], env=self.env,
                              capture_output=True, text=True, timeout=5)

    def test_schema_is_optional_and_does_not_require_the_ui(self):
        result = self.call("schema", "example")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, SCHEMA)
        self.assertFalse((self.root / "opt/lib/enhanced-speech-settings").exists())
        (self.root / "legacy").touch()
        result = self.call("schema", "example")
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, "settings\t1\n")

    def test_roundtrip_preserves_empty_values_and_literal_paths(self):
        for key, value in [("gain", "-3"), ("mode", "bright"), ("pitch", ""),
                           ("dictionary", "/tmp/words with spaces;$(touch nope).dic")]:
            with self.subTest(key=key):
                result = self.call("option-set", "example", key, value)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.call("option-get", "example", key).stdout, value + "\n")
        self.assertFalse((self.root / "nope").exists())

    def test_invalid_values_are_rejected_before_the_provider_set(self):
        for key, value in [("unknown", "x"), ("gain", "13"), ("gain", "nan"),
                           ("gain", "9223372036854775808"), ("enabled", "2"),
                           ("mode", "missing"), ("pitch", "0"), ("dictionary", "a\nb")]:
            with self.subTest(key=key, value=value):
                self.assertNotEqual(self.call("option-set", "example", key, value).returncode, 0)
        self.assertFalse((self.root / "calls").exists())

    def test_schema_is_validated_as_a_whole(self):
        invalid = [
            SCHEMA + "setting\tgain\tbool\tDuplicate\t1\t\t\t\t\n",
            SCHEMA.replace("\t-12\t12\t1\t", "\t5\t-5\t1\t"),
            SCHEMA.replace("choice\tmode\twarm\tWarm\n", ""),
            SCHEMA + "choice\tabsent\tx\tOrphan\n",
            SCHEMA.replace("setting\tenabled\tbool", "setting\tenabled\tunknown"),
            SCHEMA + "extra\tunexpected\n",
            SCHEMA.replace("\t-12\t12\t1\t", "\t-12\t12\t5\t"),
        ]
        for schema in invalid:
            with self.subTest(schema=schema):
                (self.root / "schema").write_text(schema)
                self.assertNotEqual(self.call("schema", "example").returncode, 0)
        (self.root / "schema").write_bytes(b"settings\t1\n\xff")
        self.assertNotEqual(self.call("schema", "example").returncode, 0)

    def test_failed_set_preserves_value_and_invalid_provider_readback_fails(self):
        (self.root / "fail-set").touch()
        self.assertNotEqual(self.call("option-set", "example", "gain", "2").returncode, 0)
        self.assertEqual(self.call("option-get", "example", "gain").stdout, "0\n")
        (self.root / "values").write_text(json.dumps(dict(gain="invalid")))
        self.assertNotEqual(self.call("option-get", "example", "gain").returncode, 0)

    def test_schema_timeout_is_bounded(self):
        (self.root / "slow").touch()
        start = time.monotonic()
        self.assertNotEqual(self.call("schema", "example").returncode, 0)
        self.assertLess(time.monotonic() - start, 3.5)

    def test_bulk_values_include_empty_and_signed_values(self):
        result = self.call("option-values", "example")
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = result.stdout.splitlines()
        self.assertEqual(lines.pop(0), "values\t1")
        values = {line.split("\t")[1]: line.split("\t")[2] for line in lines}
        self.assertEqual(values, json.loads((self.root / "values").read_text()))

    def test_incomplete_duplicate_or_invalid_bulk_values_are_rejected(self):
        for data in [
            "values\t1\nvalue\tgain\t0\n",
            "values\t1\nvalue\tunknown\tx\n",
            "values\t1\nvalue\tgain\t0\nvalue\tgain\t0\n",
            "values\t1\nvalue\tgain\t100\n",
        ]:
            with self.subTest(data=data):
                (self.root / "bulk-override").write_text(data)
                self.assertNotEqual(self.call("option-values", "example").returncode, 0)

    def test_choice_values_are_literal_utf8_and_empty_text_can_override_a_default(self):
        schema = SCHEMA.replace("choice\tmode\tbright\tBright\n",
                                "choice\tmode\t東京 voice;$(echo nope)\tCustom\nchoice\tmode\t\tDefault\n")
        schema = schema.replace("setting\tdictionary\tfile\tDictionary\t\t",
                                "setting\tdictionary\tfile\tDictionary\t/default.dic\t")
        (self.root / "schema").write_text(schema)
        for key, value in [("mode", "東京 voice;$(echo nope)"), ("mode", ""), ("dictionary", "")]:
            with self.subTest(key=key, value=value):
                self.assertEqual(self.call("option-set", "example", key, value).returncode, 0)
                self.assertEqual(self.call("option-get", "example", key).stdout, value + "\n")


if __name__ == "__main__":
    unittest.main()
