from pathlib import Path
import os
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import wave
ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testenv import AUDIO, INCLUDE
sys.path.insert(0, str(AUDIO / 'tests'))
from jack_fixture import jack_environment


class SpeechWorkerTests(unittest.TestCase):
    def setUp(self):
        self.work = tempfile.TemporaryDirectory(prefix='nls-speech-')
        self.addCleanup(self.work.cleanup)
        self.dir = Path(self.work.name)
        self.path = self.dir / 'speech.sock'
        self.output = self.dir / 'heard.txt'
        self.started = self.dir / 'started'
        self.arguments = self.dir / 'arguments'
        self.volume_log = self.dir / 'volume.txt'
        self.input_path = self.dir / 'input'
        os.mkfifo(self.input_path)
        self.input_fd = os.open(self.input_path, os.O_RDWR | os.O_NONBLOCK)
        self.addCleanup(os.close, self.input_fd)
        self.jack, jack_env = jack_environment(self.dir)
        subprocess.run(['gcc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                        str(AUDIO / 'listen.c'), '-o', str(self.dir / 'worker')], check=True)
        self.control = self.dir / 'control'
        subprocess.run(['gcc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                        str(AUDIO / 'control.c'), '-o', str(self.control)], check=True)
        self.settings_env = dict(os.environ, NLS_AUDIO_ROOT=str(self.dir),
                                 NLS_AUDIO_CAPTURE_SOCKET=str(self.path),
                                 NLS_SPEECH_RUN=str(self.dir / 'rate-state'))
        self.engine = self.dir / 'espeak'
        self.player = self.dir / 'aplay'
        self.boundary = self.dir / 'boundary.wav'
        self.step = self.dir / 'step.wav'
        with wave.open(str(self.boundary), 'wb') as sound:
            sound.setparams((2, 2, 44100, 0, 'NONE', 'not compressed'))
            sound.writeframes(b'\x01\x00\x01\x00' * 100)
        with wave.open(str(self.step), 'wb') as sound:
            sound.setparams((2, 2, 44100, 0, 'NONE', 'not compressed'))
            sound.writeframes(b'\x02\x00\x02\x00' * 20)
        self.engine.write_text('''#!/usr/bin/python3
import os,sys,time,signal
from pathlib import Path
def cancelled(signum, frame):
 Path(os.environ['NLS_TEST_STARTED'] + '.cancelled').touch()
 sys.exit(0)
signal.signal(signal.SIGTERM, cancelled)
text=sys.stdin.buffer.read()
Path(os.environ['NLS_TEST_STARTED']).write_bytes(text)
Path(os.environ['NLS_TEST_ARGUMENTS']).write_text(' '.join(sys.argv[1:]))
if text == b'slow': time.sleep(10)
if text.startswith(b'wait'): time.sleep(0.4)
sys.stdout.buffer.write(text)
''')
        self.player.write_text('''#!/usr/bin/python3
import os,sys
from pathlib import Path
data=Path(sys.argv[-1]).read_bytes() if sys.argv[-1] != 'nls_headphones' else sys.stdin.buffer.read()
with open(os.environ['NLS_TEST_OUTPUT'],'ab') as f:
 f.write(data+b'\\n')
''')
        self.engine.chmod(0o755)
        self.player.chmod(0o755)
        self.providers = self.dir / 'providers'
        self.providers.write_text('''#!/bin/sh
test "$1" = render || exit 2
exec "$NLS_SPEECH_ESPEAK" --stdin --stdout -v en-us -s "$2" -a 40 -b 1
''')
        self.providers.chmod(0o755)
        self.backend = self.dir / 'backend'
        self.backend.write_text('#!/bin/sh\n'
                                'case "$1" in rate-up|rate-down)\n'
                                f'  if [ -f "{self.dir}/delay-control" ]; then sleep 0.03; fi ;;\nesac\n'
                                f'exec sh "{ROOT}/synthesize" "$@"\n')
        self.backend.chmod(0o755)
        self.mixer = self.dir / 'amixer'
        self.mixer.write_text('''#!/usr/bin/python3
import os,sys
with open(os.environ['NLS_TEST_VOLUME'],'a') as f: f.write(sys.argv[-2]+'\\n')
''')
        self.mixer.chmod(0o755)
        self.launch = lambda: subprocess.Popen(
            [str(self.dir / 'worker'), '--speak', str(self.path)], cwd=self.dir,
            env=dict(self.settings_env, **jack_env, NLS_AUDIO_CONTROL=str(self.control), NLS_AUDIO_SYNTHESIZER=str(self.backend),
                     NLS_SPEECH_ESPEAK=str(self.engine), NLS_SPEECH_RUN=str(self.dir / 'rate-state'), NLS_AUDIO_APLAY=str(self.player),
                     NLS_SPEECH_PROVIDERS=str(self.providers),
                     NLS_AUDIO_AMIXER=str(self.mixer), NLS_AUDIO_INPUT=str(self.input_path),
                     NLS_AUDIO_BOUNDARY_WAV=str(self.boundary),
                     NLS_AUDIO_STEP_WAV=str(self.step),
                     # 3.1: the firmware owns the volume; the apps report its steps.
                     NLS_AUDIO_FIRMWARE_VOLUME='1' if self._testMethodName.startswith('test_firmware_volume') else '',
                     NLS_TEST_VOLUME=str(self.volume_log),
                     NLS_TEST_ARGUMENTS=str(self.arguments),
                     NLS_TEST_OUTPUT=str(self.output), NLS_TEST_STARTED=str(self.started)),
            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.server = self.launch()
        self.addCleanup(self.stop)
        self.wait_for(lambda: self.path.exists(), 'Speech socket was not created')
        self.sender = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(self.sender.close)

    def stop(self):
        if self.server.poll() is None:
            self.server.terminate()
        self.server.communicate(timeout=2)

    def wait_for(self, predicate, message):
        deadline = time.monotonic() + 2
        while time.monotonic() < deadline:
            if predicate():
                return
            if self.server.poll() is not None:
                self.fail('Worker exited: ' + self.server.stderr.read().decode(errors='replace'))
            time.sleep(0.01)
        self.fail(message)

    def send(self, text, kind=8, flags=0):
        packet = struct.pack('<4sBBHI', b'NLA1', kind, flags, 0, os.getpid()) + text.encode()
        self.sender.sendto(packet, str(self.path))

    def heard(self):
        return self.output.read_bytes() if self.output.exists() else b''

    def key(self, code, value):
        os.write(self.input_fd, struct.pack('@llHHi', 0, 0, 1, code, value))

    def volumes(self):
        return self.volume_log.read_text().splitlines() if self.volume_log.exists() else []

    def setting(self, key, value):
        subprocess.run([str(self.control), 'set', key, str(value)], env=self.settings_env, check=True)

    def queue(self, text, priority=3, flush=False):
        packet = struct.pack('<4sBBBBI', b'NLA1', 12, 2 if flush else 0, priority, 0, os.getpid()) + text.encode()
        self.sender.sendto(packet, str(self.path))

    def stop_queue(self, priority):
        self.sender.sendto(struct.pack('<4sBBBBI', b'NLA1', 14, 0, priority, 0, os.getpid()), str(self.path))

    def subscribed(self):
        events = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(events.close)
        name = b'\0nls-speech-test-%d' % os.getpid()
        events.bind(name)
        events.settimeout(2)
        self.sender.sendto(struct.pack('<4sBBBBI', b'NLA1', 13, 0, 0, 0, os.getpid()) + name, str(self.path))
        time.sleep(0.05)
        return events

    def busy(self):
        return (self.dir / 'queues').read_text()

    def test_queued_phrases_play_in_order(self):
        self.queue('wait one')
        self.queue('two')
        self.queue('three')
        self.wait_for(lambda: self.heard() == b'wait one\ntwo\nthree\n', 'Queued phrases were not said in order')

    def test_interrupting_phrase_clears_its_queue(self):
        self.queue('slow')
        self.wait_for(self.started.exists, 'First phrase did not start')
        self.queue('dropped')
        self.queue('next', flush=True)
        self.wait_for(lambda: self.heard() == b'next\n', 'Interrupting phrase was delayed')
        time.sleep(0.2)
        self.assertEqual(self.heard(), b'next\n')

    def test_more_important_speech_cuts_in_and_the_phrase_is_said_again(self):
        self.queue('wait reading', priority=4)
        self.wait_for(self.started.exists, 'Reading did not start')
        self.queue('notification', priority=1)
        self.wait_for(lambda: self.heard() == b'notification\nwait reading\n', 'Reading did not resume after the notification')

    def test_less_important_speech_waits(self):
        self.queue('wait urgent', priority=1)
        self.queue('later', priority=3)
        self.wait_for(lambda: self.heard() == b'wait urgent\nlater\n', 'Less important speech did not wait')

    def test_drained_queue_is_reported_and_state_is_published(self):
        events = self.subscribed()
        self.assertEqual(self.busy(), '00000')
        self.queue('wait one', priority=2)
        self.wait_for(lambda: self.busy() == '00100', 'Busy queue was not published')
        packet = events.recv(64)
        self.assertEqual(packet[:7], b'NLA1\x0f\x00\x02')
        self.assertEqual(self.heard(), b'wait one\n')
        self.assertEqual(self.busy(), '00000')

    def test_stopping_a_queue_stops_its_speech_and_reports_it(self):
        events = self.subscribed()
        self.queue('slow')
        self.wait_for(self.started.exists, 'Phrase did not start')
        self.queue('after')
        self.stop_queue(3)
        self.assertEqual(events.recv(64)[:7], b'NLA1\x0f\x00\x03')
        self.wait_for(lambda: self.busy() == '00000', 'Stopped queue stayed busy')
        time.sleep(0.2)
        self.assertEqual(self.heard(), b'')

    def test_speech_toggle_silences_captured_speech_but_not_the_firmware_own(self):
        config = self.dir / 'mnt/profile/userprofile/globalConfig.xml'
        config.parent.mkdir(parents=True)
        config.write_text('<BrailleReaderProfile>\n\t<Setting name="TTSStatus">false</Setting>\n</BrailleReaderProfile>\n')
        self.send('captured')
        self.queue('firmware')
        self.wait_for(lambda: self.heard() == b'firmware\n', 'The firmware phrase was not said')
        config.write_text('<BrailleReaderProfile>\n\t<Setting name="TTSStatus">true</Setting>\n</BrailleReaderProfile>\n')
        os.utime(config, ns=(time.time_ns() + 10**9, time.time_ns() + 10**9))
        self.send('captured again')
        self.wait_for(lambda: self.heard() == b'firmware\ncaptured again\n', 'Speech did not come back on')

    def test_an_interrupting_phrase_keeps_its_queue_busy_until_it_ends(self):
        events = self.subscribed()
        events.settimeout(0.3)
        self.queue('slow')
        self.wait_for(self.started.exists, 'First phrase did not start')
        self.queue('wait next', flush=True)
        with self.assertRaises(socket.timeout):
            events.recv(64)
        events.settimeout(2)
        self.assertEqual(events.recv(64)[:7], b'NLA1\x0f\x00\x03')
        self.assertEqual(self.heard(), b'wait next\n')

    def reader(self):
        events = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(events.close)
        events.bind(str(self.dir / ('client-%d' % os.getpid())))
        events.settimeout(3)
        return events

    def chunk(self, connection, sequence, text):
        self.sender.sendto(struct.pack('<4sBBBBIII', b'NLA1', 16, 0, 4, 0, os.getpid(), connection, sequence)
                           + text.encode(), str(self.path))

    def connection_command(self, kind, connection, flags=0):
        self.sender.sendto(struct.pack('<4sBBBBII', b'NLA1', kind, flags, 0, 0, os.getpid(), connection), str(self.path))

    def chunk_event(self, events):
        packet = events.recv(64)
        self.assertEqual(packet[:5], b'NLA1\x11')
        return struct.unpack('<II', packet[12:20]) + (packet[6],)

    def test_a_gone_reader_socket_file_is_removed(self):
        gone = self.dir / 'client-424242'
        closed = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        closed.bind(str(gone))
        closed.close()
        self.sender.sendto(struct.pack('<4sBBBBIII', b'NLA1', 16, 0, 4, 0, 424242, 7, 1) + b'sentence', str(self.path))
        self.wait_for(lambda: self.heard() == b'sentence\n' and not gone.exists(), 'The gone app socket stayed')

    def test_a_restarted_worker_keeps_live_apps_and_clears_gone_ones(self):
        events = self.reader()
        gone = self.dir / 'client-424243'
        closed = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        closed.bind(str(gone))
        closed.close()
        self.stop()
        self.server = self.launch()
        self.wait_for(lambda: self.path.exists() and not gone.exists(), 'The gone app socket stayed')
        self.queue('again')
        self.assertEqual(events.recv(64)[:7], b'NLA1\x0f\x00\x03')

    def test_reading_chunks_play_in_order_and_report_each_end(self):
        events = self.reader()
        for sequence, text in enumerate(['wait one', 'two', 'three'], 1):
            self.chunk(7, sequence, text)
        self.assertEqual([self.chunk_event(events) for _ in range(3)], [(7, 1, 0), (7, 2, 0), (7, 3, 0)])
        self.assertEqual(self.heard(), b'wait one\ntwo\nthree\n')

    def test_interface_speech_cuts_into_reading_and_the_sentence_is_said_again(self):
        events = self.reader()
        self.chunk(7, 1, 'wait sentence')
        self.wait_for(self.started.exists, 'Reading did not start')
        self.queue('menu item')
        self.assertEqual(self.chunk_event(events), (7, 1, 0))
        self.assertEqual(self.heard(), b'menu item\nwait sentence\n')

    def test_stopping_a_connection_drops_its_chunks(self):
        events = self.reader()
        self.chunk(7, 1, 'slow')
        self.chunk(7, 2, 'later')
        self.chunk(8, 1, 'other book')
        self.wait_for(self.started.exists, 'Reading did not start')
        self.connection_command(18, 7)
        self.assertEqual(sorted(self.chunk_event(events) for _ in range(3)), [(7, 1, 1), (7, 2, 1), (8, 1, 0)])
        self.assertEqual(self.heard(), b'other book\n')

    def test_a_paused_connection_waits_and_says_its_sentence_again_on_resume(self):
        events = self.reader()
        self.chunk(7, 1, 'wait sentence')
        self.wait_for(self.started.exists, 'Reading did not start')
        self.connection_command(19, 7, flags=1)
        time.sleep(0.6)
        self.assertEqual(self.heard(), b'')
        self.connection_command(19, 7, flags=0)
        self.assertEqual(self.chunk_event(events), (7, 1, 0))
        self.assertEqual(self.heard(), b'wait sentence\n')

    def test_stopping_the_reading_queue_reports_its_chunks_dropped(self):
        events = self.reader()
        self.chunk(7, 1, 'slow')
        self.wait_for(self.started.exists, 'Reading did not start')
        self.stop_queue(4)
        self.assertEqual(self.chunk_event(events), (7, 1, 1))

    def test_a_captured_phrase_without_the_interrupt_flag_waits(self):
        self.send('wait label')
        self.wait_for(self.started.exists, 'The label did not start')
        self.send('content', kind=1, flags=0)
        self.wait_for(lambda: self.heard() == b'wait label\ncontent\n', 'The queued phrase cut the label off')
        self.send('slow')
        self.wait_for(lambda: self.started.read_bytes() == b'slow', 'The slow phrase did not start')
        self.send('next', kind=1, flags=2)
        self.wait_for(lambda: self.heard() == b'wait label\ncontent\nnext\n', 'The interrupting phrase waited')

    def test_a_line_captured_as_refresh_and_navigation_is_said_once(self):
        self.send('wait paragraph', kind=8)
        self.wait_for(self.started.exists, 'The line did not start')
        self.send('wait paragraph', kind=3)
        self.wait_for(lambda: self.heard() == b'wait paragraph\n', 'The line was not said')
        time.sleep(0.3)
        self.assertEqual(self.heard(), b'wait paragraph\n')
        self.assertFalse(Path(str(self.started) + '.cancelled').exists(), 'The line was cut off and said again')

    def test_keyboard_echo_off_suppresses_input_kinds_but_keeps_prompts(self):
        self.setting('keyboard_echo', 0)
        for kind in (2, 6, 7):
            self.send('suppressed', kind=kind)
        self.send('still a prompt')
        self.wait_for(lambda: self.heard() == b'still a prompt\n', 'Prompt missing with keyboard echo off')
        self.setting('keyboard_echo', 1)
        self.send('a', kind=2)
        self.wait_for(lambda: self.heard().endswith(b'a\n'), 'Keyboard echo did not resume')

    def test_disable_cancels_speech_and_keeps_volume_blips_then_reenables(self):
        self.send('slow')
        self.wait_for(self.started.exists, 'First phrase did not start')
        self.setting('enabled', 0)
        self.wait_for(lambda: Path(str(self.started) + '.cancelled').exists(), 'Disabling did not stop current speech')
        self.send('suppressed')
        self.key(115, 1)
        self.key(115, 0)
        self.wait_for(lambda: self.volumes() == ['33'], 'Disabled speech also disabled volume keys')
        self.wait_for(lambda: self.heard() == self.step.read_bytes() + b'\n', 'Disabled speech lost volume blip')
        self.setting('enabled', 1)
        self.send('back')
        self.wait_for(lambda: self.heard().endswith(b'back\n'), 'Speech did not resume')

    def test_disable_recovers_when_full_socket_queue_drops_reload_notification(self):
        self.send('slow')
        self.wait_for(self.started.exists, 'First phrase did not start')
        os.kill(self.server.pid, signal.SIGSTOP)
        self.wait_for(lambda: Path('/proc/%d/stat' % self.server.pid).read_text().split()[2] == 'T',
                      'Worker did not stop before filling socket queue')
        self.sender.setblocking(False)
        try:
            for count in range(100000):
                try:
                    self.send('ignored', kind=0)
                except BlockingIOError:
                    break
            else:
                self.fail('Could not fill worker socket queue')
            self.assertGreater(count, 0)
            started = time.monotonic()
            self.setting('enabled', 0)
            self.assertLess(time.monotonic() - started, 1, 'Full queue blocked durable settings commit')
        finally:
            self.sender.setblocking(True)
            os.kill(self.server.pid, signal.SIGCONT)
        cancelled = Path(str(self.started) + '.cancelled')
        self.wait_for(cancelled.exists, 'Dropped reload left existing speech running')
        self.send('must stay silent')
        time.sleep(0.3)
        self.assertEqual(self.heard(), b'')

    def test_idle_worker_refresh_stops_speech_without_reload_delivery(self):
        self.send('slow')
        self.wait_for(self.started.exists, 'First phrase did not start')
        subprocess.run([str(self.control), 'set', 'enabled', '0'],
            env=dict(self.settings_env, NLS_AUDIO_CAPTURE_SOCKET=str(self.dir / 'absent.sock')), check=True)
        self.wait_for(lambda: Path(str(self.started) + '.cancelled').exists(),
                      'Idle worker failed to refresh durable disabled preference')

    def test_volume_setting_updates_mixer_and_next_physical_step_uses_new_value(self):
        self.setting('volume', 44)
        self.wait_for(lambda: self.volumes() == ['44'], 'Settings volume was not applied')
        self.key(115, 1)
        self.key(115, 0)
        self.wait_for(lambda: self.volumes() == ['44', '45'], 'Physical key used stale volume')
        saved = subprocess.check_output([str(self.control), 'get', 'volume'], env=self.settings_env)
        self.assertEqual(saved, b'45\n')

    def test_failed_physical_volume_change_does_not_advance_saved_level(self):
        self.mixer.write_text('#!/bin/sh\ntouch "$NLS_AUDIO_ROOT/mixer-failed"\nexit 1\n')
        self.key(115, 1)
        self.key(115, 0)
        self.wait_for(lambda: (self.dir / 'mixer-failed').exists(), 'Mixer failure was not exercised')
        time.sleep(0.05)
        saved = subprocess.check_output([str(self.control), 'get', 'volume'], env=self.settings_env)
        self.assertEqual(saved, b'32\n')

    def test_worker_boot_loads_persisted_volume_and_enabled_state(self):
        self.stop()
        self.setting('volume', 50)
        self.setting('enabled', 0)
        self.server = subprocess.Popen([str(self.dir / 'worker'), '--speak', str(self.path)],
            env=dict(self.settings_env, NLS_AUDIO_INPUT=str(self.input_path), NLS_AUDIO_AMIXER=str(self.mixer),
                     NLS_TEST_VOLUME=str(self.volume_log)), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.wait_for(self.path.exists, 'Restarted socket missing')
        self.key(114, 1)
        self.key(114, 0)
        self.wait_for(lambda: self.volumes() == ['49'], 'Boot discarded persisted volume')

    def test_text_reaches_engine_stdin_without_shell_interpretation(self):
        text = 'café; $(touch unexpected) "quoted"'
        self.send(text)
        self.wait_for(lambda: self.heard() == text.encode() + b'\n', 'Speech was not delivered')
        self.assertFalse((self.dir / 'unexpected').exists())

    def test_new_prompt_interrupts_slow_speech(self):
        self.send('slow')
        self.wait_for(self.started.exists, 'First phrase did not start')
        self.send('next item')
        self.wait_for(lambda: self.heard() == b'next item\n', 'New phrase was delayed')

    def test_immediate_duplicate_prompt_is_spoken_once(self):
        self.send('Storage')
        self.wait_for(lambda: self.heard() == b'Storage\n', 'First prompt missing')
        self.send('Storage')
        time.sleep(0.2)
        self.assertEqual(self.heard(), b'Storage\n')

    def test_returning_to_prompt_speaks_again(self):
        for text, expected in [('Storage', b'Storage\n'),
                               ('Books', b'Storage\nBooks\n'),
                               ('Storage', b'Storage\nBooks\nStorage\n')]:
            self.send(text)
            self.wait_for(lambda: self.heard() == expected, 'Menu return was suppressed')

    def test_repeated_characters_are_not_suppressed(self):
        self.send('a', kind=2)
        self.wait_for(lambda: self.heard() == b'a\n', 'First character missing')
        self.send('a', kind=2)
        self.wait_for(lambda: self.heard() == b'a\na\n', 'Repeated character missing')

    def test_repeated_moves_are_not_suppressed(self):
        self.send('l', kind=3)
        self.wait_for(lambda: self.heard() == b'l\n', 'First move missing')
        self.send('l', kind=3)
        self.wait_for(lambda: self.heard() == b'l\nl\n', 'Repeated move missing')

    def test_stop_removes_socket_and_stops_speech(self):
        self.send('slow')
        self.wait_for(self.started.exists, 'First phrase did not start')
        self.stop()
        self.assertFalse(self.path.exists())

    def test_volume_press_changes_level_and_release_and_power_are_ignored(self):
        self.key(114, 1)
        self.key(114, 0)
        self.key(116, 1)
        self.key(116, 0)
        self.wait_for(lambda: bool(self.volumes()), 'Volume key was not handled')
        time.sleep(0.15)
        self.assertEqual(self.volumes(), ['31'])

    def test_held_volume_repeats_until_release(self):
        self.key(115, 1)
        self.wait_for(lambda: len(self.volumes()) >= 3, 'Held key did not repeat')
        self.key(115, 0)
        time.sleep(0.15)
        count = len(self.volumes())
        time.sleep(0.2)
        self.assertEqual(len(self.volumes()), count)
        self.assertEqual(self.volumes()[:3], ['33', '34', '35'])

    def test_connected_volume_announces_level_and_interrupts_speech(self):
        self.send('slow')
        self.wait_for(self.started.exists, 'Speech did not start')
        self.key(115, 1)
        self.key(115, 0)
        expected = self.step.read_bytes() + b'\nVolume up\n'
        self.wait_for(lambda: self.heard() == expected, 'Blip and direction were not played in order')

    def test_unplugged_volume_keeps_adjusting_without_headphone_speech(self):
        self.jack.write_text('0')
        self.key(115, 1)
        self.key(115, 0)
        self.wait_for(lambda: self.volumes() == ['33'], 'Volume not adjusted')
        time.sleep(0.1)
        self.assertEqual(self.heard(), b'')

    def test_each_volume_press_replaces_previous_announcement(self):
        self.key(115, 1)
        self.key(115, 0)
        self.wait_for(lambda: self.started.exists() and self.started.read_bytes() == b'Volume up', 'First direction not spoken')
        self.key(114, 1)
        self.key(114, 0)
        self.wait_for(lambda: self.started.read_bytes() == b'Volume down', 'Next direction not spoken')

    def test_firmware_volume_steps_are_said_on_any_output(self):
        self.jack.write_text('0')  # Bluetooth: the app has checked that the output is heard
        self.send('slow')
        self.wait_for(self.started.exists, 'Speech did not start')
        self.send('up', kind=10)
        expected = self.step.read_bytes() + b'\nVolume up\n'
        self.wait_for(lambda: self.heard() == expected, 'The firmware step was not said')
        self.send('down', kind=10)
        self.wait_for(lambda: self.heard().endswith(b'\nVolume down\n'), 'The step down was not said')

    def test_firmware_volume_ends_beep_and_the_keys_and_mixer_are_left_alone(self):
        sound = self.boundary.read_bytes() + b'\n'
        self.send('top', kind=10)
        self.wait_for(lambda: self.heard() == sound, 'No beep at the top')
        self.send('bottom', kind=10)
        self.wait_for(lambda: self.heard() == sound * 2, 'No beep at the bottom')
        self.key(115, 1)
        self.key(115, 0)
        self.setting('volume', 20)
        self.send('reload-settings', kind=11)
        self.send('volume', kind=10)
        time.sleep(0.3)
        self.assertEqual(self.volumes(), [])
        self.assertEqual(self.heard(), sound * 2)

    def test_volume_steps_from_apps_are_ignored_where_the_worker_owns_the_volume(self):
        self.send('up', kind=10)
        time.sleep(0.2)
        self.assertEqual(self.heard(), b'')

    def test_rate_command_changes_synthesis_speed_and_announces(self):
        self.send('rate-up', kind=9)
        self.wait_for(lambda: self.heard() == b'Rate 22 percent\n', 'Rate percentage not announced')
        self.assertIn('-s 160 ', self.arguments.read_text())

    def test_unplugged_rate_updates_without_player_or_engine(self):
        self.jack.write_text('0')
        self.send('rate-up', kind=9)
        state = self.dir / 'rate-state' / 'rate'
        self.wait_for(state.exists, 'Backend rate not updated')
        self.assertEqual(state.read_text().strip(), '160')
        self.assertFalse(self.started.exists())
        self.assertEqual(self.heard(), b'')

    def test_rapid_rate_steps_survive_cancelled_announcements(self):
        (self.dir / 'delay-control').touch()
        for _ in range(20):
            self.send('rate-up', kind=9)
        state = self.dir / 'rate-state' / 'rate'
        self.wait_for(lambda: state.exists() and state.read_text().strip() == '445',
                      'Rapid rate commands lost an update')

    def test_without_backend_volume_blips_and_text_and_rate_are_noops(self):
        self.stop()
        self.server = subprocess.Popen(
            [str(self.dir / 'worker'), '--speak', str(self.path)],
            env=dict(self.settings_env, **jack_environment(self.dir)[1],
                     NLS_AUDIO_SYNTHESIZER='', NLS_AUDIO_INITIAL_VOLUME='40',
                     NLS_AUDIO_APLAY=str(self.player), NLS_AUDIO_AMIXER=str(self.mixer),
                     NLS_AUDIO_INPUT=str(self.input_path), NLS_AUDIO_STEP_WAV=str(self.step),
                     NLS_TEST_OUTPUT=str(self.output), NLS_TEST_VOLUME=str(self.volume_log)),
            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.wait_for(self.path.exists, 'Audio socket missing')
        self.send('ignored')
        self.send('rate-up', kind=9)
        self.key(115, 1)
        self.key(115, 0)
        self.wait_for(lambda: self.heard() == self.step.read_bytes() + b'\n', 'Audio-only step missing')
        self.assertEqual(self.volumes(), ['41'])
        self.assertFalse(self.started.exists())

    def test_reaching_maximum_and_pressing_again_plays_boundary_sound(self):
        for count in range(1, 26):
            self.key(115, 1)
            self.key(115, 0)
            self.wait_for(lambda: len(self.volumes()) >= count, 'Volume press not handled')
        sound = self.boundary.read_bytes() + b'\n'
        self.wait_for(lambda: self.heard().endswith(sound), 'No beep at maximum volume')
        self.key(115, 1)
        self.key(115, 0)
        self.wait_for(lambda: self.heard().count(sound) >= 2, 'Maximum repeated direction speech instead of beep')
        self.assertEqual(self.volumes()[-1], '57')
