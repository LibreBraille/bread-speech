"""Native metadata discovery and managed launcher lifecycle, without device mounts."""
from pathlib import Path
import hashlib
import os
import subprocess
import tempfile
import unittest

BASE=Path(__file__).resolve().parent
LAUNCHER=BASE.parent/'launcher'
INCLUDE=BASE.parent/'include'

STOCK_SOURCE=r'''#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int n,char **v){
if(n>1&&!strcmp(v[1],"wait"))sleep(30);
for(int i=0;i<n;i++)printf("arg%d=%s\n",i,v[i]);
const char *p=getenv("LD_PRELOAD"),*l=getenv("LD_LIBRARY_PATH");
printf("preload=%s\nlibrary=%s\n",p?p:"",l?l:"");return 0;}
'''

MOUNT_TOOL=r'''#!/usr/bin/python3
import os,sys,pathlib
r=pathlib.Path(os.environ['NLS_AUDIO_ROOT']); target=r/'usr/bin/audioserver'
assert target==pathlib.Path(sys.argv[-1])
original=target.with_name('audioserver.mount-original'); info=r/'proc/self/mountinfo'
if pathlib.Path(sys.argv[0]).name=='mount':
 assert sys.argv[1]=='--bind' and pathlib.Path(sys.argv[2]).is_relative_to(r)
 target.rename(original);os.link(sys.argv[2],target)
 info.write_text('1 0 0:0 / '+str(target)+' rw - ext4 /fixture rw\n')
 if os.environ.get('FAIL_MOUNT'):sys.exit(1)
else:
 if os.environ.get('FAIL_UMOUNT'):sys.exit(1)
 target.unlink();original.rename(target);info.write_text('')
'''


class IntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        work=tempfile.TemporaryDirectory(prefix='native-speech-')
        cls.addClassCleanup(work.cleanup)
        cls.build=Path(work.name)
        source=cls.build/'stock.c'
        source.write_text(STOCK_SOURCE)
        subprocess.run(['gcc',str(source),'-o',str(cls.build/'stock')],check=True)
        source.write_text('void fixture(void) {}\n')
        subprocess.run(['gcc','-shared','-fPIC',str(source),'-o',str(cls.build/'adapter.so')],check=True)
        cls.registry=cls.build/'registry'
        subprocess.run(['g++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-I',str(INCLUDE),
                        str(BASE/'registry.cpp'),'-o',str(cls.registry)],check=True)
        cls.launcher=cls.build/'native-launcher'
        subprocess.run(['gcc','-std=c11','-O2','-Wall','-Wextra','-Werror','-static',
                        '-DNLS_SETTINGS_VERSION="0.4-1"','-DLAUNCHER_PACKAGE="nls-speech"',
                        '-DLAUNCHER_LIBRARY="bread-native-speech"',
                        '-DLAUNCHER_EXECUTABLE="audioserver"','-DLAUNCHER_ADAPTER="native-adapter-"',
                        str(LAUNCHER/'loader.c'),'-o',str(cls.launcher)],check=True)

    def setUp(self):
        tmp=tempfile.TemporaryDirectory(dir=self.build)
        self.addCleanup(tmp.cleanup)
        self.root=Path(tmp.name)
        self.fixture=self
        self.digest=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
        self.lib=self.root/'opt/lib/bread-native-speech'
        for path in [self.lib,self.root/'opt/bin',self.root/'usr/bin',self.root/'usr/lib',
                     self.root/'etc/init.d',self.root/'proc/self',self.root/'mockbin']:
            path.mkdir(parents=True,exist_ok=True)
        self.stock=self.root/'usr/bin/audioserver'
        self.stock.write_bytes((self.build/'stock').read_bytes());self.stock.chmod(0o755)
        (self.root/'proc/self/mountinfo').write_text('')
        self.env=dict(os.environ,NLS_AUDIO_ROOT=str(self.root),
                      PATH=str(self.root/'mockbin')+':'+os.environ['PATH'])
        for name in ['mount','umount']:
            tool=self.root/'mockbin'/name
            tool.write_text(MOUNT_TOOL);tool.chmod(0o755)
        f=self
        (self.root/'etc/sw-versions').write_text('Braille_Reader 2.6.0_build5120\n')
        f.script=self.root/'opt/bin/bread-native-speech'
        f.script.write_bytes((BASE/'bread-native-speech').read_bytes());f.script.chmod(0o755)
        (f.lib/'native-service').write_bytes((BASE/'native-service').read_bytes())
        (f.lib/'native-service').chmod(0o755)
        for name,source in [('launcher',self.launcher),('registry',self.registry),
                            ('boot-hook',BASE/'boot-hook'),('managed-launcher',LAUNCHER/'managed-launcher'),
                            ('native-adapter-0.4-1.so',self.build/'adapter.so')]:
            (f.lib/name).write_bytes(source.read_bytes());(f.lib/name).chmod(0o755)
        mock=self.root/'mockbin/dbus-send'
        mock.write_text('''#!/bin/sh
for value; do key=${value#string:}; done
printf '<BrailleReaderProfile><Setting name="%s">Stock</Setting></BrailleReaderProfile>\\n' "$key"
''');mock.chmod(0o755)
        f.env['BREAD_SPEECH_DBUS_SEND']=str(mock)
        (f.lib/'firmware-braille.sha256').write_text(f.digest(f.stock)+'  usr/bin/audioserver\n')
        provider=self.root/'opt/lib/bread-speech-common/providers'
        provider.parent.mkdir(parents=True, exist_ok=True)
        provider.write_text("#!/bin/sh\nprintf 'example\\tExample\\tperson\\tPerson\\ten-US\\t/unused\\n'\n")
        provider.chmod(0o755)
        f.sums()

    def sums(self):
        (self.lib/'SHA256SUMS').write_text(''.join(
            self.digest(p)+'  '+p.relative_to(self.root).as_posix()+'\n'
            for p in sorted(self.lib.iterdir()) if p.name!='SHA256SUMS'))

    def call(self,action,ok=True,**extra):
        p=subprocess.run([str(self.script),action],env=dict(self.env,**extra),
                         capture_output=True,text=True,timeout=10)
        if ok:self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        else:self.assertNotEqual(p.returncode,0,p.stdout+p.stderr)
        return p

    def test_start_refresh_upgrade_stop_preserve_original_and_other_preloads(self):
        f=self.fixture;original=f.stock.read_bytes()
        f.call('enable');f.call('start');f.call('check')
        runtime=self.root/'run/nls-speech'
        self.assertEqual(runtime.stat().st_mode&0o777,0o700)
        self.assertEqual(runtime.stat().st_uid,os.geteuid())
        self.assertTrue((self.root/'run/nls-speech/voices/bread-7-example-person.ini').is_file())
        self.assertEqual((self.root/'run/nls-speech/voices/build.txt').read_text(),'12.100\n1\n')
        result=subprocess.run([str(f.stock),'argument'],env=dict(f.env,
            LD_PRELOAD='/opt/openevv/libopenevv-nsc.so:/opt/lib/nls-speech/native-adapter-0.1.so'),
            capture_output=True,text=True,timeout=5)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('arg0=audioserver\narg1=argument',result.stdout)
        self.assertIn('preload='+str(f.lib/'native-adapter-0.4-1.so')+'\n',result.stdout)
        f.call('refresh');f.call('disable');f.call('stop')
        self.assertEqual(f.stock.read_bytes(),original)
        self.assertFalse((self.root/'etc/init.d/S61nls-speech').exists())

    def test_unknown_firmware_and_foreign_bindings_are_untouched(self):
        f=self.fixture
        (self.root/'etc/sw-versions').write_text('Braille_Reader 2.6.1\n')
        f.call('enable',False)
        (self.root/'etc/sw-versions').write_text('Braille_Reader 2.6.0_build5120\n')
        f.call('enable');f.stock.unlink();f.stock.write_bytes(b'foreign launcher')
        f.call('disable',False)
        self.assertEqual(f.stock.read_bytes(),b'foreign launcher')

    def test_bad_catalogue_keeps_existing_metadata(self):
        f=self.fixture;f.call('enable')
        before=(self.root/'run/nls-speech/catalog').read_bytes()
        provider=self.root/'opt/lib/bread-speech-common/providers'
        provider.parent.mkdir(parents=True, exist_ok=True)
        provider.write_text('#!/bin/sh\nprintf "malformed\\n"\n')
        f.call('refresh',False)
        self.assertEqual((self.root/'run/nls-speech/catalog').read_bytes(),before)
        self.assertTrue((self.root/'run/nls-speech/voices/bread-7-example-person.ini').exists())
        f.call('disable')

    def test_metadata_hook_adds_only_to_native_default_voice_scan(self):
        root=self.root
        source=root/'folders.cpp'
        source.write_text('''#include <string>
#include <vector>
namespace hwcommon { namespace fileUtil {
std::vector<std::string> browseFolder(const std::string &p){return {p+"/stock"};}
}}
''')
        subprocess.run(['g++','-std=c++17','-shared','-fPIC',str(source),'-o',str(root/'libfolders.so')],check=True)
        source.write_text('''#include <string>
#include <vector>
#include <cassert>
namespace hwcommon { namespace fileUtil {std::vector<std::string> browseFolder(const std::string &);}}
int main(){auto v=hwcommon::fileUtil::browseFolder("/usr/share/acapela/default-voices");assert(v.size()==2&&v[0].find("/stock")!=std::string::npos);auto other=hwcommon::fileUtil::browseFolder("/unrelated");assert(other==std::vector<std::string>{"/unrelated/stock"});}
''')
        subprocess.run(['g++','-std=c++17',str(source),'-L'+str(root),'-Wl,-rpath,'+str(root),'-lfolders','-o',str(root/'folders')],check=True)
        subprocess.run(['g++','-std=c++17','-shared','-fPIC','-Wall','-Wextra','-Werror',str(BASE/'metadata.cpp'),'-ldl','-o',str(root/'metadata.so')],check=True)
        subprocess.run([str(root/'folders')],env=dict(os.environ,LD_PRELOAD=str(root/'metadata.so'),
                       BREAD_SPEECH_METADATA=str(root)),check=True,timeout=5)

    def test_restoration_uses_native_service_and_changes_only_managed_selections(self):
        import json
        state=self.root/'native-state.json'
        values=dict(PrimaryTtsVoice='bread-7-example-person',PrimaryTtsLocale='en-US',
                    SecondaryTtsVoice='bread-5-other-voice',SecondaryTtsLocale='fr-FR',TTSStatus='0',SystemLanguage='en_US')
        state.write_text(json.dumps(values))
        tool=self.root/'mockbin/dbus-send'
        tool.write_text('''#!/usr/bin/python3
import json,os,sys,xml.etree.ElementTree as ET
p=os.environ['NATIVE_STATE'];values=json.load(open(p));args=sys.argv
if any(v.endswith('.getSetting') for v in args):
 key=args[-1][7:];root=ET.Element('BrailleReaderProfile');ET.SubElement(root,'Setting',name=key).text=values[key];print('   <?xml version="1.0"?>'+ET.tostring(root,encoding='unicode'))
elif any(v.endswith('.setSetting') for v in args):
 for row in ET.fromstring(args[-1][7:]):values[row.attrib['name']]=row.text
 json.dump(values,open(p,'w'));print('   boolean true')
elif any(v.endswith('.getAvailableTtsVoices') for v in args):
 print('<voices><voiceInfo name="Italian" isoCode="it-IT"/><voiceInfo name="Rachel" isoCode="en-US"/><voiceInfo name="French &amp; Native" isoCode="fr-CA"/><voiceInfo name="bread-7-example-person" isoCode="en-US"/></voices>')
else:sys.exit(2)
''');tool.chmod(0o755)
        env=dict(self.fixture.env,NATIVE_STATE=str(state))
        self.fixture.env.update(NATIVE_STATE=str(state))
        self.fixture.call('start');before=state.read_bytes();self.fixture.call('stop')
        self.assertEqual(state.read_bytes(),before,'Shutdown stop must preserve the selected voices')
        subprocess.run([str(self.registry),'restore-engine','example'],env=env,check=True)
        current=json.loads(state.read_text())
        self.assertEqual(current['PrimaryTtsVoice'],'Rachel')
        self.assertEqual(current['SecondaryTtsVoice'],values['SecondaryTtsVoice'])
        subprocess.run([str(self.registry),'restore-native'],env=env,check=True)
        current=json.loads(state.read_text())
        self.assertEqual(current['SecondaryTtsVoice'],'French & Native')
        self.assertEqual(current['SecondaryTtsLocale'],'fr-CA')
        self.assertEqual(current['TTSStatus'],'0')
        before=state.read_bytes();subprocess.run([str(self.registry),'restore-native'],env=env,check=True)
        self.assertEqual(state.read_bytes(),before)
        current.update(PrimaryTtsVoice='bread-7-example-person',PrimaryTtsLocale='zz-ZZ')
        state.write_text(json.dumps(current));subprocess.run([str(self.registry),'restore-native'],env=env,check=True)
        self.assertEqual(json.loads(state.read_text())['PrimaryTtsVoice'],'Rachel')

    def test_removal_keeps_binding_when_native_restoration_fails(self):
        f=self.fixture;f.call('enable')
        (self.root/'mockbin/dbus-send').write_text('#!/bin/sh\nexit 3\n')
        f.call('disable',False)
        self.assertEqual(f.stock.stat().st_ino,(self.root/'run/nls-speech/launcher').stat().st_ino)


if __name__=='__main__':unittest.main()
