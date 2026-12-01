"""Real CLI/launcher tests; mounts are simulated only inside disposable roots."""
from pathlib import Path
import hashlib
import os
import subprocess
import tempfile
import unittest

BASE = Path(__file__).resolve().parent
LAUNCHER = BASE.parent / 'launcher'
# qemu-arm-static that can run the static ARM launcher, if available.
QEMU = os.environ.get('NLS_AUDIO_QEMU_ARM', '')


class LoaderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory(prefix='settings-loader-')
        cls.addClassCleanup(cls.work.cleanup)
        cls.build = Path(cls.work.name)
        source = cls.build / 'stock.c'
        source.write_text('#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <unistd.h>\nint main(int n,char **v){'
                          'if(n>1&&!strcmp(v[1],"wait"))sleep(30);'
                          'for(int i=0;i<n;i++)printf("arg%d=%s\\n",i,v[i]);'
                          'const char *p=getenv("LD_PRELOAD"),*l=getenv("LD_LIBRARY_PATH");'
                          'printf("preload=%s\\nlibrary=%s\\n",p?p:"",l?l:"");'
                          'const char *c=getenv("NLS_AUDIO_CAPTURE_PROMPTS"),*s=getenv("NLS_AUDIO_CAPTURE_SOCKET");'
                          'printf("capture=%s\\nsocket=%s\\n",c?c:"",s?s:"");return 0;}\n')
        subprocess.run(['gcc', str(source), '-o', str(cls.build / 'stock')], check=True)
        source.write_text('void fixture(void) {}\n')
        subprocess.run(['gcc', '-shared', '-fPIC', str(source), '-o', str(cls.build / 'adapter.so')], check=True)
        if (LAUNCHER / 'loader.c').exists():
            subprocess.run(['gcc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-static',
                            '-DNLS_SETTINGS_VERSION="0.4-1"', str(LAUNCHER / 'loader.c'),
                            '-o', str(cls.build / 'launcher')], check=True)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(dir=self.build)
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.lib = self.root / 'opt/lib/enhanced-speech-settings'
        for path in [self.lib, self.root/'opt/bin', self.root/'usr/bin', self.root/'usr/lib',
                     self.root/'etc/init.d', self.root/'proc/self', self.root/'mockbin']:
            path.mkdir(parents=True, exist_ok=True)
        self.script = self.root / 'opt/bin/enhanced-speech-settings'
        # The shared launcher in its default (SystemSettings) configuration; only
        # the audioserver configuration ships (native/), the Settings page is a plugin.
        self.script.write_text('#!/bin/sh\nset -eu\n'
                               '. "${NLS_AUDIO_ROOT:-}/opt/lib/enhanced-speech-settings/managed-launcher"\n')
        self.script.chmod(0o755)
        self.stock = self.root/'usr/bin/SystemSettings'
        self.stock.write_bytes((self.build/'stock').read_bytes()); self.stock.chmod(0o755)
        for name in ['libBaseApp.so', 'libhwcommon.so', 'libaudioclient.so']:
            (self.root/'usr/lib'/name).write_bytes(b'firmware '+name.encode())
        self.adapter = self.lib/'adapter-0.4-1.so'
        self.adapter.write_bytes((self.build/'adapter.so').read_bytes())
        launcher = self.build/'launcher'
        (self.lib/'launcher').write_bytes((launcher if launcher.exists() else self.build/'stock').read_bytes())
        (self.lib/'launcher').chmod(0o755)
        (self.lib/'boot-hook').write_text(
            '#!/bin/sh\nroot=${NLS_AUDIO_ROOT:-}\ncase "${1:-}" in\n    start|stop)\n'
            '        if [ -x "$root/opt/bin/enhanced-speech-settings" ]; then\n'
            '            "$root/opt/bin/enhanced-speech-settings" "$1" || :\n        fi;;\nesac\nexit 0\n')
        (self.lib/'boot-hook').chmod(0o755)
        (self.lib/'managed-launcher').write_text((LAUNCHER/'managed-launcher').read_text().replace('@VERSION@', '0.4-1'))
        self.digest = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
        pins = ''.join(self.digest(self.root/p)+'  '+p+'\n' for p in
                       ['usr/bin/SystemSettings', 'usr/lib/libBaseApp.so', 'usr/lib/libhwcommon.so', 'usr/lib/libaudioclient.so'])
        for profile in ['nls', 'nls-3.1', 'braille']:
            (self.lib/f'firmware-{profile}.sha256').write_text(pins)
        (self.root/'etc/sw-versions').write_text('NLS_eReader    3.0.1_build3486\n')
        (self.root/'proc/self/mountinfo').write_text('')
        self.env = dict(os.environ, NLS_AUDIO_ROOT=str(self.root),
                        PATH=str(self.root/'mockbin')+':'+os.environ['PATH'])
        for name in ['mount', 'umount']:
            tool = self.root/'mockbin'/name
            tool.write_text('''#!/usr/bin/python3
import os,sys,pathlib
r=pathlib.Path(os.environ['NLS_AUDIO_ROOT']); target=r/'usr/bin/SystemSettings'
assert target==pathlib.Path(sys.argv[-1])
original=target.with_name('SystemSettings.mount-original'); info=r/'proc/self/mountinfo'
if pathlib.Path(sys.argv[0]).name=='mount':
 assert sys.argv[1]=='--bind' and pathlib.Path(sys.argv[2]).is_relative_to(r)
 target.rename(original);os.link(sys.argv[2],target)
 info.write_text('1 0 0:0 / '+str(target)+' rw - ext4 /fixture rw\\n')
 if os.environ.get('FAIL_MOUNT'):sys.exit(1)
else:
 if os.environ.get('FAIL_UMOUNT'):sys.exit(1)
 target.unlink();original.rename(target);info.write_text('')
''')
            tool.chmod(0o755)
        self.sums()

    def sums(self):
        (self.lib/'SHA256SUMS').write_text(''.join(
            self.digest(p)+'  '+p.relative_to(self.root).as_posix()+'\n'
            for p in sorted(self.lib.iterdir()) if p.name!='SHA256SUMS'))

    def call(self, action, ok=True, **extra):
        p = subprocess.run([str(self.script), action], env=dict(self.env, **extra),
                           capture_output=True, text=True, timeout=10)
        if ok: self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        else: self.assertNotEqual(p.returncode, 0, p.stdout+p.stderr)
        return p

    def test_both_exact_profiles_and_all_fingerprints_are_required(self):
        for value in ['NLS_eReader 3.0.1_build3486', 'NLS_eReader 3.1.0_build4432', 'Braille_Reader 2.6.0_build5120']:
            (self.root/'etc/sw-versions').write_text(value+'\n'); self.call('check')
        (self.root/'etc/sw-versions').write_text('Braille_Reader 2.6.0_build5121\n');self.call('check',False)
        (self.root/'etc/sw-versions').write_text('Braille_Reader 2.6.0_build5120\n')
        (self.root/'usr/lib/libaudioclient.so').write_bytes(b'changed');self.call('check',False)

    def test_start_stop_preserve_stock_and_are_idempotent(self):
        original=self.stock.read_bytes();self.call('start');self.call('start');self.call('check')
        self.assertEqual(self.stock.read_bytes(),(self.lib/'launcher').read_bytes())
        self.assertEqual((self.root/'run/enhanced-speech-settings/stock/SystemSettings').read_bytes(),original)
        self.call('stop');self.call('stop');self.assertEqual(self.stock.read_bytes(),original)

    def test_known_menu_patch_keeps_all_profile_fingerprints_required(self):
        base = self.root/'usr/lib/libBaseApp.so'; stock = base.read_bytes()
        for version, name in [('NLS_eReader 3.0.1_build3486', 'nls'),
                              ('NLS_eReader 3.1.0_build4432', 'nls-3.1'),
                              ('Braille_Reader 2.6.0_build5120', 'braille')]:
            with self.subTest(profile=name):
                base.write_bytes(stock)
                pins = (self.lib/f'firmware-{name}.sha256').read_text()
                patched = b'known menu patch ' + name.encode()
                alternate = pins.replace(self.digest(base), hashlib.sha256(patched).hexdigest())
                (self.lib/f'firmware-{name}-menus.sha256').write_text(alternate)
                self.sums(); (self.root/'etc/sw-versions').write_text(version+'\n')
                base.write_bytes(patched); self.call('check')
                other = self.root/'usr/lib/libhwcommon.so'; original = other.read_bytes()
                other.write_bytes(b'unknown common change'); self.call('check', False)
                other.write_bytes(original)
                base.write_bytes(patched+b'unknown change'); self.call('check', False)

    def test_actual_launcher_sets_argv_environment_and_deduplicates_adapter(self):
        self.assertTrue((LAUNCHER/'loader.c').exists(), 'native loader is missing')
        self.call('start')
        other=self.lib/'other.so';other.write_bytes((self.build/'adapter.so').read_bytes())
        env=dict(self.env,LD_PRELOAD=str(other)+' '+str(self.lib/'adapter-0.3-5.so')+':'+str(self.adapter)+':'+str(other),LD_LIBRARY_PATH='/bad')
        p=subprocess.run([str(self.stock),'one','two'],env=env,capture_output=True,text=True,timeout=5)
        self.assertEqual(p.returncode,0,p.stderr)
        self.assertIn('arg0=SystemSettings\narg1=one\narg2=two\n',p.stdout)
        self.assertIn('preload='+str(self.adapter)+':'+str(other)+':'+str(other)+'\n',p.stdout)
        self.assertIn('library=\n',p.stdout)
        self.call('stop')

    def test_foreign_mount_wrapper_hook_and_state_symlink_are_preserved(self):
        hook=self.root/'etc/init.d/S61enhanced-speech-settings';hook.write_text('user hook\n')
        self.call('enable',False);self.assertEqual(hook.read_text(),'user hook\n');hook.unlink()
        (self.root/'proc/self/mountinfo').write_text('1 0 0:0 / '+str(self.stock)+' rw - ext4 fixture rw\n')
        self.call('start',False);self.assertEqual(self.stock.read_bytes(),(self.build/'stock').read_bytes())
        (self.root/'proc/self/mountinfo').write_text('');self.stock.write_bytes(b'custom wrapper')
        self.call('start',False);self.assertEqual(self.stock.read_bytes(),b'custom wrapper')
        state=self.root/'run/enhanced-speech-settings';state.rename(state.with_name('saved-state'));state.symlink_to(self.lib)
        self.call('stop',False)

    def test_failed_or_interrupted_start_recovers_managed_binding(self):
        original=self.stock.read_bytes();self.call('start',False,FAIL_MOUNT='1')
        self.assertEqual(self.stock.read_bytes(),original)
        self.call('start');self.call('stop',False,FAIL_UMOUNT='1')
        self.call('start');self.call('stop');self.assertEqual(self.stock.read_bytes(),original)

    def test_foreign_replacement_is_not_unmounted_or_deleted(self):
        self.call('start');self.stock.unlink();self.stock.write_bytes(b'foreign binding')
        self.call('stop',False);self.assertEqual(self.stock.read_bytes(),b'foreign binding')
        self.assertTrue((self.root/'run/enhanced-speech-settings/stock/SystemSettings').exists())

    def test_enable_boot_disable_and_launcher_upgrade(self):
        original=self.stock.read_bytes();self.call('enable');self.call('enable')
        hook=self.root/'etc/init.d/S61enhanced-speech-settings';self.assertTrue(hook.exists())
        self.call('stop');subprocess.run([str(hook),'start'],env=self.env,check=True,capture_output=True)
        self.assertEqual(self.stock.read_bytes(),(self.lib/'launcher').read_bytes())
        # Atomic package replacement gives the new loader a different inode.
        replacement=self.lib/'launcher.new';replacement.write_bytes((self.lib/'launcher').read_bytes()+b'new')
        replacement.chmod(0o755);replacement.replace(self.lib/'launcher');self.sums()
        self.call('start');self.assertEqual(self.stock.read_bytes(),(self.lib/'launcher').read_bytes())
        self.call('disable');self.assertFalse(hook.exists());self.assertEqual(self.stock.read_bytes(),original)

    def test_upgrade_and_restart_preserve_an_executing_stock_snapshot(self):
        self.call('start')
        process=subprocess.Popen([str(self.stock),'wait'],env=self.env,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
        try:
            import time
            time.sleep(.05);self.assertIsNone(process.poll())
            self.call('stop');self.call('start')
            replacement=self.lib/'launcher.new';replacement.write_bytes((self.lib/'launcher').read_bytes()+b'new')
            replacement.chmod(0o755);replacement.replace(self.lib/'launcher');self.sums()
            self.call('start');self.assertIsNone(process.poll());self.call('stop')
        finally:
            process.terminate();process.wait(timeout=2);process.stderr.close()

    def test_dead_process_and_pre_mount_intent_are_recovered(self):
        self.call('start');self.call('stop')
        state=self.root/'run/enhanced-speech-settings'
        (state/'mounted').touch();(state/'lock').mkdir();(state/'lock/pid').write_text('999999999\n')
        self.call('start');self.call('stop')

    def test_all_supplied_firmware_pins_including_braille_services_are_checked(self):
        for name in ['audioserver','baker']:
            path=self.root/'usr/bin'/name;path.write_bytes(b'stock service')
            with (self.lib/'firmware-braille.sha256').open('a') as pin:
                pin.write(self.digest(path)+'  usr/bin/'+name+'\n')
        self.sums();(self.root/'etc/sw-versions').write_text('Braille_Reader 2.6.0_build5120\n')
        self.call('check');(self.root/'usr/bin/baker').write_bytes(b'changed service');self.call('check',False)

    def test_failed_enable_removes_only_its_new_hook(self):
        hook=self.root/'etc/init.d/S61enhanced-speech-settings'
        original=self.stock.read_bytes();self.call('enable',False,FAIL_MOUNT='1')
        self.assertFalse(hook.exists());self.assertEqual(self.stock.read_bytes(),original)
        self.call('enable');self.call('stop')
        self.call('enable',False,FAIL_MOUNT='1');self.assertTrue(hook.exists())
        self.call('disable')

    @unittest.skipUnless(QEMU and Path(QEMU).exists(), 'set NLS_AUDIO_QEMU_ARM to a qemu-arm-static binary')
    def test_static_arm_launcher_runs_under_old_qemu(self):
        binary=self.root/'arm-launcher'
        subprocess.run(['arm-linux-gnueabihf-gcc','-std=c11','-Wall','-Wextra','-Werror','-static',
                        '-mcpu=cortex-a5','-mfpu=vfpv3-d16','-mfloat-abi=hard',
                        '-DNLS_SETTINGS_VERSION="0.4-1"',str(LAUNCHER/'loader.c'),'-o',str(binary)],check=True)
        self.call('start')
        speech=self.root/'opt/lib/nls-speech/adapter-0.4-1.so'
        speech.parent.mkdir(parents=True);speech.write_bytes((self.build/'adapter.so').read_bytes())
        result=subprocess.run([QEMU,'-r','5.10.0',str(binary),'arm'],
                              env=dict(self.env,LD_LIBRARY_PATH='/bad',LD_PRELOAD='/opt/lib/nls-speech/adapter-0.3-5.so'),
                              capture_output=True,text=True,timeout=5)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('arg0=SystemSettings\narg1=arm\n',result.stdout)
        self.assertIn('preload='+str(self.adapter)+':'+str(speech)+'\nlibrary=\n',result.stdout)
        self.call('stop')

    def test_preload_rejects_foreign_mount_despite_identical_stock_bytes(self):
        self.call('start');self.call('stop')
        (self.root/'run/enhanced-speech-settings/mounted').touch()
        (self.root/'proc/self/mountinfo').write_text('1 0 0:0 / '+str(self.stock)+' rw - ext4 foreign rw\n')
        self.call('preload',False)

    def test_nls_launcher_refreshes_optional_stale_capture_paths_and_drops_missing(self):
        self.call('start')
        other=self.lib/'other.so';other.write_bytes((self.build/'adapter.so').read_bytes())
        paths=[self.root/f'opt/lib/{name}/adapter-0.4-1.so' for name in ['nls-speech','nls-audio']]
        inherited=':'.join([str(p.with_name('adapter-0.3-5.so')) for p in paths]+[str(other),str(paths[0])])
        for installed in range(3):
            if installed:
                paths[installed-1].parent.mkdir(parents=True,exist_ok=True)
                paths[installed-1].write_bytes((self.build/'adapter.so').read_bytes())
            result=subprocess.run([str(self.stock)],env=dict(self.env,LD_PRELOAD=inherited),
                                  capture_output=True,text=True,timeout=5)
            self.assertEqual(result.returncode,0,result.stderr)
            expected=':'.join([str(self.adapter),str(other)]+list(map(str,paths[:installed])))
            self.assertIn('preload='+expected+'\n',result.stdout)
        self.call('stop')

    def test_non_nls_profile_drops_nls_adapters_even_when_installed(self):
        (self.root/'etc/sw-versions').write_text('Braille_Reader 2.6.0_build5120\n')
        self.call('start')
        paths=[self.root/f'opt/lib/{name}/adapter-0.4-1.so' for name in ['nls-speech','nls-audio']]
        for path in paths:
            path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes((self.build/'adapter.so').read_bytes())
        for profile in ['Braille_Reader 2.6.0_build5120','NLS_eReader 3.0.1_build3487',
                        'NLS_eReader 3.0.1_build3486 extra']:
            (self.root/'etc/sw-versions').write_text(profile+'\n')
            result=subprocess.run([str(self.stock)],env=dict(self.env,LD_PRELOAD=':'.join(map(str,paths)),
                                  NLS_SETTINGS_PROFILE='nls'),capture_output=True,text=True,timeout=5)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertIn('preload='+str(self.adapter)+'\n',result.stdout)
            self.assertIn('capture=\nsocket=\n',result.stdout)
        self.call('stop')

    def test_empty_environment_loads_installed_nls_adapters_on_host_and_arm(self):
        (self.root/'etc/sw-versions').write_text('NLS_eReader 3.1.0_build4432\n')
        self.call('start')
        paths=[self.root/f'opt/lib/{name}/adapter-0.4-1.so' for name in ['nls-speech','nls-audio']]
        for path in paths:
            path.parent.mkdir(parents=True);path.write_bytes((self.build/'adapter.so').read_bytes())
        binary=self.root/'arm-empty-launcher'
        subprocess.run(['arm-linux-gnueabihf-gcc','-std=c11','-Wall','-Wextra','-Werror','-static',
                        '-mcpu=cortex-a5','-mfpu=vfpv3-d16','-mfloat-abi=hard',
                        '-DNLS_SETTINGS_VERSION="0.4-1"',str(LAUNCHER/'loader.c'),'-o',str(binary)],check=True)
        commands=[[str(self.stock)]]
        if QEMU and Path(QEMU).exists(): commands.append([QEMU,'-r','5.10.0',str(binary)])
        for command in commands:
            with self.subTest(command=command):
                result=subprocess.run(command,env={'NLS_AUDIO_ROOT':str(self.root)},capture_output=True,text=True,timeout=5)
                self.assertEqual(result.returncode,0,result.stderr)
                self.assertIn('preload='+':'.join(map(str,[self.adapter]+paths))+'\n',result.stdout)
                self.assertIn('capture=1\nsocket='+str(self.root/'run/nls-audio/capture.sock')+'\n',result.stdout)
        self.call('stop')

    def test_nls_speech_installs_canonical_capture_environment(self):
        self.call('start')
        speech=self.root/'opt/lib/nls-speech/adapter-0.4-1.so'
        speech.parent.mkdir(parents=True);speech.write_bytes((self.build/'adapter.so').read_bytes())
        result=subprocess.run([str(self.stock)],env=dict(self.env,LD_PRELOAD=str(speech),
                              NLS_AUDIO_CAPTURE_PROMPTS='0',NLS_AUDIO_CAPTURE_SOCKET='/obsolete/socket'),
                              capture_output=True,text=True,timeout=5)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('capture=1\nsocket='+str(self.root/'run/nls-audio/capture.sock')+'\n',result.stdout)
        self.call('stop')


if __name__=='__main__': unittest.main()
