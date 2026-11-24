"""Native Settings extension through real ELF interposition and typed C++ callbacks."""
from pathlib import Path
import hashlib
import os
import subprocess
import tempfile
import unittest
import json
import time
import signal
import ctypes

BASE = Path(__file__).resolve().parent
INCLUDE = BASE.parent / "include"


class NativeSettings(unittest.TestCase):
    toolkit31 = False
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory(prefix='enhanced-settings-ui-')
        cls.addClassCleanup(cls.work.cleanup)
        cls.root = Path(cls.work.name)
        cls.cli = cls.root / 'control'
        cls.cli.write_text('''#!/usr/bin/python3
import os,sys,json
assert not os.environ.get('LD_PRELOAD')
assert not os.environ.get('LD_LIBRARY_PATH')
p=os.environ['UI_VALUES']; values=json.load(open(p))
args=sys.argv[1:]
with open(os.environ['UI_CALLS'],'a') as log: log.write(' '.join(args)+'\\n')
if args[0]=='get': print(values[args[1]])
elif args[0]=='set':
 if os.environ.get('UI_FAIL')==args[1]: sys.exit(3)
 values[args[1]]=int(args[2]); json.dump(values,open(p,'w'))
else: sys.exit(4)
''')
        cls.cli.chmod(0o755)
        cls.providers = cls.root / 'providers'
        cls.providers.write_text('''#!/usr/bin/python3
import os,sys,json,signal,subprocess,time
assert not os.environ.get('LD_PRELOAD')
assert not os.environ.get('LD_LIBRARY_PATH')
p=os.environ['UI_CATALOG']; d=json.load(open(p)); a=sys.argv[1:]
with open(os.environ['UI_CALLS'],'a') as log: log.write('provider '+' '.join(a)+'\\n')
if a==['list'] and os.environ.get('UI_TIMEOUT'):
 mode=os.environ['UI_TIMEOUT']; state=os.environ['UI_TIMEOUT_STATE']
 if mode=='ignore':
  signal.signal(signal.SIGTERM,signal.SIG_IGN)
  json.dump([os.getpid()],open(state,'w'))
 else:
  child=subprocess.Popen([sys.executable,'-c','import time; time.sleep(30)'],start_new_session=True,
                         stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
  def cleanup(signum,frame):
   os.killpg(child.pid,signal.SIGTERM); child.wait(timeout=.2)
   open(state+'.clean','w').write('reaped')
   sys.exit(124)
  signal.signal(signal.SIGTERM,cleanup)
  json.dump([os.getpid(),child.pid],open(state,'w'))
 time.sleep(30)
if a==['list']:
 if os.environ.get('UI_BAD_CATALOG'): print('malformed'); sys.exit(0)
 rows=d['providers'][:]
 if os.environ.get('UI_NEW_PROVIDER'): rows.append(dict(id='new',label='New provider',voices=[['new-default','New voice']]))
 for row in rows: print(row['id']+'\\t'+row['label'])
elif a==['voices']:
 if os.environ.get('UI_VOICES_FAIL_AFTER_SET') and d['synthesizer']=='second': sys.exit(4)
 row=next(r for r in d['providers'] if r['id']==d['synthesizer'])
 for ident,label in row['voices']: print(ident+'\\t'+label)
elif a[0]=='schema':
 if os.environ.get('UI_SCHEMA_FILE'): sys.stdout.write(open(os.environ['UI_SCHEMA_FILE']).read()); sys.exit(0)
 if os.environ.get('UI_SCHEMA_TIMEOUT'): time.sleep(30)
 if os.environ.get('UI_BAD_SCHEMA'): print('settings\\t99'); sys.exit(0)
 if not os.environ.get('UI_ENGINE_OPTIONS'): sys.exit(2)
 print('settings\\t1')
 rows=[
  ['setting','boost','bool','Boost','0','','','',''],
  ['setting','mode','choice','Mode','normal','','','',''],
  ['choice','mode','normal','Normal'], ['choice','mode','clear','Clear'],
  ['setting','pitch','int','Pitch','','1','3','1',''],
  ['setting','hz','int','Exact frequency','100','1','100000','1',''],
  ['setting','note','text','Name','','','','','256'],
  ['setting','dictionary','file','Dictionary','','','','','4096']]
 case=os.environ.get('UI_SCHEMA_CASE')
 if case=='clear_defaults': rows[6][4]='Initial name'; rows[7][4]='/stock/dictionary.txt'
 if case=='empty_choice': rows[1][4]=''; rows[2][2]=''; rows[2][3]='Engine default'; rows[3][2]='voice value '+chr(0x2603)
 if case=='undeclared_empty': rows[1][4]=''
 if case=='empty_bool': rows[0][4]=''
 if case in ('int_min','int_max'):
  rows[5][4]='-9223372036854775808' if case=='int_min' else '9223372036854775807'; rows[5][5]='-9223372036854775808'; rows[5][6]='9223372036854775807'
 if case=='duplicate': rows.append(rows[0])
 if case=='range': rows[4][4]='4'
 if case=='overflow': rows[4][5]='-999999999999999999999999'
 if case=='identifier': rows[0][1]='../bad'
 if case=='columns': rows[0].pop()
 if case=='label': rows[0][3]='x'*256
 if case=='nul': rows[0][3]='bad'+chr(0)
 if case=='many': rows=[['setting','key'+str(i),'bool','Flag','0','','','',''] for i in range(65)]
 if case=='choices': rows[4:4]=[['choice','mode','v'+str(i),'Value'] for i in range(511)]
 for r in rows: print('\\t'.join(r))
 if case=='utf8': sys.stdout.flush(); sys.stdout.buffer.write(bytes([255,10]))
elif a[0]=='option-values':
 if os.environ.get('UI_OPTION_VALUES_FILE'): sys.stdout.write(open(os.environ['UI_OPTION_VALUES_FILE']).read()); sys.exit(0)
 defaults=dict(boost='0',mode='normal',pitch='',hz='100',note='',dictionary='')
 if os.environ.get('UI_SCHEMA_CASE')=='clear_defaults': defaults['note']='Initial name'; defaults['dictionary']='/stock/dictionary.txt'
 if os.environ.get('UI_SCHEMA_CASE')=='empty_choice': defaults['mode']=''
 if os.environ.get('UI_SCHEMA_CASE')=='empty_bool_value': defaults['boost']=''
 if os.environ.get('UI_SCHEMA_CASE') in ('int_min','int_max'): defaults['hz']='-9223372036854775808' if os.environ['UI_SCHEMA_CASE']=='int_min' else '9223372036854775807'
 print('values\\t1')
 for key,value in defaults.items():
  if os.environ.get('UI_BAD_VALUES')=='missing' and key=='note': continue
  if os.environ.get('UI_BAD_VALUES')=='invalid' and key=='boost': value='2'
  print('value\\t'+key+'\\t'+d.get('options',{}).get(a[1],{}).get(key,value))
 if os.environ.get('UI_BAD_VALUES')=='duplicate': print('value\\tboost\\t0')
elif a[0]=='option-get':
 defaults=dict(boost='0',mode='normal',pitch='',hz='100',note='',dictionary='')
 if os.environ.get('UI_SCHEMA_CASE')=='clear_defaults': defaults['note']='Initial name'; defaults['dictionary']='/stock/dictionary.txt'
 if os.environ.get('UI_SCHEMA_CASE')=='empty_choice': defaults['mode']=''
 if os.environ.get('UI_SCHEMA_CASE')=='empty_bool_value': defaults['boost']=''
 if os.environ.get('UI_SCHEMA_CASE') in ('int_min','int_max'): defaults['hz']='-9223372036854775808' if os.environ['UI_SCHEMA_CASE']=='int_min' else '9223372036854775807'
 print(d.get('options',{}).get(a[1],{}).get(a[2],defaults[a[2]]))
elif a[0]=='option-set':
 if os.environ.get('UI_OPTION_FAIL')==a[2]: sys.exit(3)
 d.setdefault('options',{}).setdefault(a[1],{})[a[2]]=a[3]
 if os.environ.get('UI_COUPLED_OPTIONS') and a[2]=='mode': d['options'][a[1]].update(pitch='2',hz='54321')
 json.dump(d,open(p,'w'))
elif a[0]=='get': print(d[a[1]])
elif a[0]=='set':
 if os.environ.get('UI_PROVIDER_FAIL')==a[1]: sys.exit(3)
 if a[1]=='synthesizer':
  row=next(r for r in d['providers'] if r['id']==a[2]); d['synthesizer']=a[2]; d['voice']=row['voices'][0][0]
 else:
  row=next(r for r in d['providers'] if r['id']==d['synthesizer'])
  assert a[2] in [v[0] for v in row['voices']]; d['voice']=a[2]
 json.dump(d,open(p,'w'))
else: sys.exit(4)
''')
        cls.providers.chmod(0o755)
        subprocess.run(['g++', '-std=c++17', '-shared', '-fPIC', '-O2',
                        *(['-DFIXTURE_NLS31'] if cls.toolkit31 else []),
                        str(BASE / 'fixture.cpp'), '-Wl,-soname,libBaseApp.so',
                        '-o', str(cls.root / 'libBaseApp.so')], check=True)
        (cls.root / 'libhwcommon.so').symlink_to('libBaseApp.so')
        (cls.root / 'libaudioclient.so').symlink_to('libBaseApp.so')
        subprocess.run(['g++', '-std=c++17', str(BASE / 'driver.cpp'),
                        '-L' + str(cls.root), '-Wl,-rpath,' + str(cls.root), '-lBaseApp',
                        '-o', str(cls.root / 'driver')], check=True)

    def setUp(self):
        self.values = self.root / 'values.json'
        self.values.write_text('{"enabled":1,"rate":145,"volume":32,"keyboard_echo":1}')
        self.calls = self.root / 'calls'; self.calls.write_text('')
        self.catalog = self.root / 'catalog.json'
        self.catalog.write_text(json.dumps(dict(synthesizer='first', voice='en', providers=[
            dict(id='first', label='First synth', voices=[['en','English'],['es','Español']]),
            dict(id='second', label='Second synth', voices=[['default','Default voice'],['other','Other voice']])
        ])))

    def run_ui(self, mode, program='SystemSettings', bad_fingerprint=False, bad_native_library=None,
               menu_patch=False, unknown_menu_patch=False, **extra):
        source = BASE / 'settings.cpp'
        self.assertTrue(source.exists(), 'Native Speech submenu has not been implemented')
        digest = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
        pins = {'EXECUTABLE': '0' * 64 if bad_fingerprint else digest(self.root / 'driver'),
                'BASEAPP': digest(self.root / 'libBaseApp.so'),
                'HWCOMMON': digest(self.root / 'libBaseApp.so')}
        if menu_patch:
            pins['BASEAPP_MENUS'] = '1' * 64 if unknown_menu_patch else pins['BASEAPP']
            pins['BASEAPP'] = '0' * 64
        cmd = ['g++', '-std=c++17', '-shared', '-fPIC', '-fno-rtti', '-O2', '-Wall', '-Wextra', '-Werror']
        prefix = 'NLS31_SETTINGS' if self.toolkit31 else 'NLS_SETTINGS'
        cmd += [f'-D{prefix}_{name}_SHA256="{value}"' for name, value in pins.items()]
        if bad_native_library:
            cmd += [f'-U{prefix}_{bad_native_library}_SHA256', f'-D{prefix}_{bad_native_library}_SHA256="'+'0'*64+'"']
        if mode.startswith('native_'):
            cmd += ['-UNLS_SETTINGS_EXECUTABLE_SHA256', '-DNLS_SETTINGS_EXECUTABLE_SHA256="'+'0'*64+'"']
            cmd += [f'-DBRAILLE_SETTINGS_{name}_SHA256="{value}"' for name,value in pins.items()]
            cmd += [f'-DBRAILLE_SETTINGS_AUDIOCLIENT_SHA256="{digest(self.root / "libBaseApp.so")}"']
            if bad_native_library:
                cmd += [f'-UBRAILLE_SETTINGS_{bad_native_library}_SHA256',f'-DBRAILLE_SETTINGS_{bad_native_library}_SHA256="'+ '0'*64+'"']
        cmd += ['-I', str(INCLUDE), f'-DNLS_SETTINGS_CONTROL="{self.cli}"', f'-DNLS_SETTINGS_PROVIDERS="{self.providers}"', str(source), '-ldl',
                '-o', str(self.root / 'settings.so')]
        subprocess.run(cmd, check=True)
        env = dict(os.environ, LD_PRELOAD=str(self.root / 'settings.so'), LD_LIBRARY_PATH=str(self.root),
                   UI_VALUES=str(self.values), UI_CALLS=str(self.calls), UI_CATALOG=str(self.catalog), **extra)
        start=time.monotonic()
        p = subprocess.run([program, mode], executable=str(self.root / 'driver'), env=env,
                           capture_output=True, timeout=10)
        self.elapsed=time.monotonic()-start
        self.assertEqual(p.returncode, 0, p.stdout.decode() + p.stderr.decode())
        return p.stdout.decode()

    def test_engine_bulk_readback_refreshes_inactive_siblings(self):
        self.run_ui('engine_bulk_refresh',UI_ENGINE_OPTIONS='1',UI_COUPLED_OPTIONS='1')

    def test_engine_text_file_clear_nonempty_defaults(self):
        self.run_ui('engine_clear',UI_ENGINE_OPTIONS='1',UI_SCHEMA_CASE='clear_defaults')
        self.assertEqual(json.loads(self.catalog.read_text())['options']['first'],dict(note='',dictionary=''))

    def test_engine_explicit_empty_choice_and_unicode_value(self):
        self.run_ui('engine_empty_choice',UI_ENGINE_OPTIONS='1',UI_SCHEMA_CASE='empty_choice')
        self.assertEqual(json.loads(self.catalog.read_text())['options']['first']['mode'],'')

    def test_engine_undeclared_empty_choice_and_bool_are_rejected(self):
        for case in ['undeclared_empty','empty_bool','empty_bool_value']:
            with self.subTest(case=case): self.run_ui('engine_absent',UI_ENGINE_OPTIONS='1',UI_SCHEMA_CASE=case)

    def test_engine_full_signed_integer_bounds(self):
        for case in ['int_min','int_max']:
            with self.subTest(case=case): self.run_ui('engine_full',UI_ENGINE_OPTIONS='1',UI_SCHEMA_CASE=case,UI_ENGINE_COUNT='6')

    def test_engine_full_schema(self):
        schema=self.root/'full-schema';values=self.root/'full-values'
        schema.write_text('settings\t1\n'+''.join('setting\tkey'+str(i)+'\tbool\tFlag '+str(i)+'\t0\t\t\t\t\n' for i in range(64)))
        values.write_text('values\t1\n'+''.join('value\tkey'+str(i)+'\t0\n' for i in range(64)))
        self.run_ui('engine_full',UI_SCHEMA_FILE=str(schema),UI_OPTION_VALUES_FILE=str(values),UI_ENGINE_COUNT='64')

    def test_engine_options_controls_and_editors(self):
        self.run_ui('engine_options', UI_ENGINE_OPTIONS='1')
        options=json.loads(self.catalog.read_text())['options']['first']
        self.assertEqual(options, dict(boost='1',mode='clear',pitch='',hz='54321',note='Custom voice',dictionary='/mnt/user/My dictionary.txt'))

    def test_engine_options_failures_restore_values(self):
        self.run_ui('engine_failure', UI_ENGINE_OPTIONS='1', UI_OPTION_FAIL='mode')

    def test_engine_optional_schema_keeps_common_controls(self):
        for env in [{},{'UI_BAD_SCHEMA':'1'},{'UI_SCHEMA_TIMEOUT':'1'}]:
            self.run_ui('engine_absent', **env)

    def test_engine_schema_and_values_are_validated_before_building(self):
        for case in ['duplicate','range','overflow','identifier','columns','label','nul','many','choices','utf8']:
            with self.subTest(case=case): self.run_ui('engine_absent', UI_ENGINE_OPTIONS='1', UI_SCHEMA_CASE=case)
        for case in ['missing','duplicate','invalid']:
            with self.subTest(values=case): self.run_ui('engine_absent', UI_ENGINE_OPTIONS='1', UI_BAD_VALUES=case)

    def test_engine_invalid_numeric_save_and_persistence_failure(self):
        self.run_ui('engine_editor_failure', UI_ENGINE_OPTIONS='1', UI_OPTION_FAIL='hz')

    def test_engine_switch_rebuilds_on_next_open(self):
        self.run_ui('engine_switch', UI_ENGINE_OPTIONS='1')

    def test_native_engine_options(self):
        catalog=self.root/'native-catalog'
        catalog.write_text('first\tFirst engine\talpha\tAlpha\ten-US\t/unused\n')
        self.run_ui('native_engine', UI_ENGINE_OPTIONS='1', UI_NATIVE_EXTERNAL='1', BREAD_SPEECH_CATALOG=str(catalog))

    def test_exact_root_gets_one_speech_action_and_native_child_back(self):
        self.assertIn('PASS root', self.run_ui('root'))
        self.assertNotIn('set ', self.calls.read_text())

    def test_native_action_is_retained_and_backend_read_does_not_change_preferences(self):
        self.assertIn('PASS native_root', self.run_ui('native_root'))
        self.assertNotIn('native set ',self.calls.read_text())

    def test_native_rate_and_all_stock_speech_options_commit(self):
        self.assertIn('PASS native_controls',self.run_ui('native_controls'))
        self.assertNotIn('provider ',self.calls.read_text())
        self.assertIn('native rate 14',self.calls.read_text())

    def test_native_menu_speech_language_requirement_is_preserved(self):
        self.assertIn('PASS native_menu_blocked',self.run_ui('native_menu_blocked'))

    def test_native_voice_name_and_locale_commit_together(self):
        self.assertIn('PASS native_voice',self.run_ui('native_voice'))

    def test_native_provider_choices_follow_registered_server_voices(self):
        catalog = self.root / 'native-catalog'
        catalog.write_text('first\tFirst engine\talpha\tAlpha\ten-US\t/unused\n'
                           'first\tFirst engine\tbeta\tBeta\tde-DE\t/unused\n'
                           'second\tSecond engine\talpha\tOther\tfr-FR\t/unused\n')
        self.assertIn('PASS native_external', self.run_ui('native_external',
            BREAD_SPEECH_CATALOG=str(catalog), UI_NATIVE_EXTERNAL='1'))
        catalog.write_text('')
        self.assertIn('PASS native_removed_provider', self.run_ui('native_removed_provider',
            BREAD_SPEECH_CATALOG=str(catalog), UI_NATIVE_EXTERNAL='1'))

    def test_native_voice_xml_entities_decode_and_are_escaped_on_write(self):
        self.assertIn('PASS native_voice_entities',self.run_ui('native_voice_entities'))
        self.assertIn('A &amp; B',self.calls.read_text())

    def test_native_empty_default_locale_preserves_preferences_and_uses_matching_voice(self):
        self.assertIn('PASS native_empty_locale',self.run_ui('native_empty_locale'))

    def test_native_profile_requires_program_and_all_fingerprints(self):
        self.assertIn('PASS native_guard',self.run_ui('native_guard',program='appmenu'))
        self.assertIn('PASS native_guard',self.run_ui('native_guard',bad_fingerprint=True))
        for library in ['BASEAPP','HWCOMMON','AUDIOCLIENT']:
            with self.subTest(library=library):self.assertIn('PASS native_guard',self.run_ui('native_guard',bad_native_library=library))

    def test_native_failures_restore_controls(self):
        for mode,key in [('native_failure','rate'),('native_toggle_failure','TTSStatus'),('native_voice_failure','PrimaryTtsVoice'),('native_toggle_exception','throw'),('native_voice_exception','throw')]:
            with self.subTest(key=key):self.assertIn('PASS '+mode,self.run_ui(mode,UI_NATIVE_FAIL=key))

    def test_native_both_activation_overloads_and_lifecycle(self):
        for mode in ['native_shared','native_lifecycle']:
            with self.subTest(mode=mode):self.assertIn('PASS '+mode,self.run_ui(mode))

    def test_native_invalid_settings_and_voice_catalogue_fail_closed(self):
        for key in ['get','voices','rate_get']:
            with self.subTest(key=key):self.assertIn('PASS native_unavailable',self.run_ui('native_unavailable',UI_NATIVE_FAIL=key))

    def test_typed_controls_commit_and_current_values_do_not_commit_during_build(self):
        self.assertIn('PASS controls', self.run_ui('controls'))
        self.assertEqual(json.loads(self.values.read_text()),
                         dict(enabled=0, rate=200, volume=32, keyboard_echo=0))
        self.assertEqual([v for v in self.calls.read_text().splitlines() if v.startswith('set ')],
                         ['set rate 80', 'set rate 263', 'set rate 450', 'set rate 200', 'set keyboard_echo 0', 'set enabled 0'])

    def test_commit_failure_restores_value_and_shows_native_error(self):
        self.assertIn('PASS failure', self.run_ui('failure', UI_FAIL='rate'))

    def test_clear_and_destruction_release_submenu_and_allow_rebuild(self):
        self.assertIn('PASS lifecycle', self.run_ui('lifecycle'))

    def test_other_program_or_wrong_executable_fingerprint_stays_native(self):
        self.assertIn('PASS untouched', self.run_ui('untouched', program='appmenu'))
        self.assertIn('PASS untouched', self.run_ui('untouched', bad_fingerprint=True))

    def test_exact_menu_patch_uses_the_same_native_settings_profile(self):
        self.run_ui('root', menu_patch=True)
        self.run_ui('untouched', menu_patch=True, bad_fingerprint=True)
        self.run_ui('untouched', menu_patch=True, bad_native_library='HWCOMMON')
        self.run_ui('untouched', menu_patch=True, unknown_menu_patch=True)

    def test_exact_menu_patch_uses_the_same_braille_settings_profile(self):
        self.run_ui('native_root', menu_patch=True)
        self.run_ui('native_guard', menu_patch=True, bad_native_library='HWCOMMON')
        self.run_ui('native_guard', menu_patch=True, unknown_menu_patch=True)

    def test_shared_add_returns_shared_reference_and_indexed_add_keeps_native_abi(self):
        self.assertIn('PASS shared', self.run_ui('shared'))

    def test_provider_change_refreshes_inactive_voice_and_string_values_commit(self):
        self.assertIn('PASS providers', self.run_ui('providers'))
        values=json.loads(self.catalog.read_text())
        self.assertEqual((values['synthesizer'], values['voice']), ('second','other'))

    def test_provider_failure_restores_selection_and_reports_error(self):
        self.assertIn('PASS provider_failure', self.run_ui('provider_failure', UI_PROVIDER_FAIL='synthesizer'))

    def test_voice_failure_restores_effective_selection(self):
        self.assertIn('PASS voice_failure', self.run_ui('voice_failure', UI_PROVIDER_FAIL='voice'))

    def test_voice_refresh_failure_removes_stale_provider_values(self):
        self.assertIn('PASS voice_unavailable', self.run_ui('voice_unavailable', UI_VOICES_FAIL_AFTER_SET='1'))

    def test_catalogue_reloads_on_each_opening(self):
        self.assertIn('PASS catalog_reopen', self.run_ui('catalog_reopen'))

    def test_large_voice_catalogue_exceeds_old_command_buffer(self):
        data=json.loads(self.catalog.read_text())
        data['providers'][0]['voices'] += [[f'voice-{i}',f'Installed voice {i}'] for i in range(510)]
        self.catalog.write_text(json.dumps(data))
        self.assertIn('PASS large_catalog', self.run_ui('large_catalog'))

    def test_malformed_oversized_and_too_many_catalogue_rows_do_not_open(self):
        self.assertIn('PASS unavailable', self.run_ui('unavailable', UI_BAD_CATALOG='1'))
        data=json.loads(self.catalog.read_text())
        data['providers'][0]['label']='x'*65536
        self.catalog.write_text(json.dumps(data))
        self.assertIn('PASS unavailable', self.run_ui('unavailable'))
        data['providers'][0]['label']='First synth'
        data['providers'][0]['voices'] += [[f'voice-{i}',f'Voice {i}'] for i in range(511)]
        self.catalog.write_text(json.dumps(data))
        self.assertIn('PASS unavailable', self.run_ui('unavailable'))

    def test_timeout_allows_term_cleanup_and_reaps_helper_and_detached_catalogue(self):
        # Adopt a leaked grandchild on a failing implementation so the test can
        # always kill/reap it, rather than leave an orphan in the host environment.
        libc=ctypes.CDLL(None); previous=ctypes.c_int()
        self.assertEqual(libc.prctl(37,ctypes.byref(previous),0,0,0),0)
        self.assertEqual(libc.prctl(36,1,0,0,0),0)
        state=self.root/'timeout-state'
        state.unlink(missing_ok=True); Path(str(state)+'.clean').unlink(missing_ok=True)
        try:
            self.assertIn('PASS unavailable',self.run_ui('unavailable',UI_TIMEOUT='cleanup',UI_TIMEOUT_STATE=str(state)))
            self.assertEqual(Path(str(state)+'.clean').read_text(),'reaped')
            self.assertLess(self.elapsed,4.5)
            for pid in json.loads(state.read_text()):
                with self.assertRaises(ProcessLookupError): os.kill(pid,0)
        finally:
            if state.exists():
                for pid in json.loads(state.read_text()):
                    try: os.kill(pid,signal.SIGKILL)
                    except ProcessLookupError: pass
                    try: os.waitpid(pid,0)
                    except ChildProcessError: pass
            libc.prctl(36,previous.value,0,0,0)

    def test_timeout_escalates_when_helper_ignores_term(self):
        state=self.root/'ignored-timeout-state';state.unlink(missing_ok=True)
        self.assertIn('PASS unavailable',self.run_ui('unavailable',UI_TIMEOUT='ignore',UI_TIMEOUT_STATE=str(state)))
        self.assertGreaterEqual(self.elapsed,3.2)
        self.assertLess(self.elapsed,4.5)
        for pid in json.loads(state.read_text()):
            with self.assertRaises(ProcessLookupError): os.kill(pid,0)


class HWLabelSettings(unittest.TestCase):
    toolkit31 = True
    setUpClass = NativeSettings.__dict__['setUpClass']
    setUp = NativeSettings.setUp
    run_ui = NativeSettings.run_ui
    test_menu_profile = NativeSettings.test_exact_menu_patch_uses_the_same_native_settings_profile
    test_engine_bulk_readback = NativeSettings.test_engine_bulk_readback_refreshes_inactive_siblings
    test_engine_clear_defaults = NativeSettings.test_engine_text_file_clear_nonempty_defaults
    test_engine_empty_choice = NativeSettings.test_engine_explicit_empty_choice_and_unicode_value
    test_engine_empty_rejected = NativeSettings.test_engine_undeclared_empty_choice_and_bool_are_rejected
    test_engine_int_bounds = NativeSettings.test_engine_full_signed_integer_bounds
    test_engine_full = NativeSettings.test_engine_full_schema
    test_engine_options = NativeSettings.test_engine_options_controls_and_editors
    test_engine_failures = NativeSettings.test_engine_options_failures_restore_values
    test_engine_optional = NativeSettings.test_engine_optional_schema_keeps_common_controls
    test_engine_switch = NativeSettings.test_engine_switch_rebuilds_on_next_open
    test_engine_editor_failure = NativeSettings.test_engine_invalid_numeric_save_and_persistence_failure
    test_engine_schema = NativeSettings.test_engine_schema_and_values_are_validated_before_building
    test_root = NativeSettings.test_exact_root_gets_one_speech_action_and_native_child_back
    test_controls = NativeSettings.test_typed_controls_commit_and_current_values_do_not_commit_during_build
    test_providers = NativeSettings.test_provider_change_refreshes_inactive_voice_and_string_values_commit
    test_failure = NativeSettings.test_commit_failure_restores_value_and_shows_native_error
    test_lifecycle = NativeSettings.test_clear_and_destruction_release_submenu_and_allow_rebuild

    def test_c2_root_constructor(self):
        self.run_ui('root', UI_CTOR2='1')

    def test_profile_requires_executable_and_both_libraries(self):
        self.run_ui('untouched', program='appmenu')
        self.run_ui('untouched', bad_fingerprint=True)
        for library in ['BASEAPP', 'HWCOMMON']:
            with self.subTest(library=library):
                self.run_ui('untouched', bad_native_library=library)


if __name__ == '__main__':
    unittest.main()
