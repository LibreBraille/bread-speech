"""The firmware's own speech on 3.1: audio client requests reach the worker's queues."""
from pathlib import Path
import os
import socket
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT.parent))
from testenv import AUDIO

FIXTURE = r'''
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>
static void note(const char *what) {
    if (FILE *f = std::fopen(std::getenv("FIXTURE_LOG"), "a")) { std::fprintf(f, "%s\n", what); std::fclose(f); }
}
namespace libaudioclient {
enum MessagePriority { Notification = 1, Normal = 3 };
struct DBusAudioServerProxy {
    void playMixed(MessagePriority, const std::vector<unsigned char> &, const bool &);
    bool queueIsEmpty(MessagePriority);
    void stopQueue(MessagePriority);
    void registerQueueDoneEventCallback(std::function<void(MessagePriority)>);
};
void DBusAudioServerProxy::playMixed(MessagePriority, const std::vector<unsigned char> &, const bool &) { note("stock playMixed"); }
bool DBusAudioServerProxy::queueIsEmpty(MessagePriority) { note("stock queueIsEmpty"); return true; }
void DBusAudioServerProxy::stopQueue(MessagePriority) { note("stock stopQueue"); }
void DBusAudioServerProxy::registerQueueDoneEventCallback(std::function<void(MessagePriority)>) { note("stock register"); }
}
struct Capabilities { bool hasTTSAvailable() const; };
bool Capabilities::hasTTSAvailable() const { return false; }
struct HWLabel { std::string text; };
struct Displayer { void playAudioLabel(const HWLabel &, bool); };
static void put(std::vector<unsigned char> &bytes, const std::string &text) {
    const auto size = static_cast<unsigned>(text.size());
    for (unsigned i = 0; i < 4; ++i) bytes.push_back((size >> (8 * i)) & 0xff);
    bytes.insert(bytes.end(), text.begin(), text.end());
}
// Like libBaseApp's resolveLabel: the label becomes a speech record.
void Displayer::playAudioLabel(const HWLabel &label, bool flush) {
    note("firmware playAudioLabel");
    std::vector<unsigned char> bytes{0};
    put(bytes, label.text);
    bytes.insert(bytes.end(), {0, 0, 0, 0, 1, 0, 0, 0});
    libaudioclient::DBusAudioServerProxy().playMixed(libaudioclient::Normal, bytes, flush);
}
'''

DRIVER = r'''
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>
namespace libaudioclient {
enum MessagePriority { Notification = 1, Normal = 3 };
struct DBusAudioServerProxy {
    void playMixed(MessagePriority, const std::vector<unsigned char> &, const bool &);
    bool queueIsEmpty(MessagePriority);
    void stopQueue(MessagePriority);
    void registerQueueDoneEventCallback(std::function<void(MessagePriority)>);
};
}
struct Capabilities { bool hasTTSAvailable() const; };
struct HWLabel { std::string text; };
struct Displayer { void playAudioLabel(const HWLabel &, bool); };
static void put(std::vector<unsigned char> &bytes, const std::string &text) {
    const auto size = static_cast<unsigned>(text.size());
    for (unsigned i = 0; i < 4; ++i) bytes.push_back((size >> (8 * i)) & 0xff);
    bytes.insert(bytes.end(), text.begin(), text.end());
}
int main(int argc, char **argv) {
    const std::string command = argc > 1 ? argv[1] : "";
    libaudioclient::DBusAudioServerProxy proxy;
    if (command == "available") std::printf("%d\n", Capabilities().hasTTSAvailable());
    if (command == "label") Displayer().playAudioLabel(HWLabel{"user settings\\pau=100\\"}, true);
    if (command == "mixed") {
        std::vector<unsigned char> bytes{0};
        put(bytes, "speech");
        bytes.insert(bytes.end(), {0, 0, 0, 0, 1, 0, 0, 0});
        bytes.push_back(1); put(bytes, "/usr/share/audio_msg/en_US/on.wav"); put(bytes, "on");
        bytes.insert(bytes.end(), {1, 0, 0, 0});
        bytes.push_back(9);
        proxy.playMixed(libaudioclient::Notification, bytes, false);
    }
    if (command == "stop") proxy.stopQueue(libaudioclient::Normal);
    if (command == "empty") {
        std::printf("%d\n", proxy.queueIsEmpty(libaudioclient::Normal));
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        std::printf("%d\n", proxy.queueIsEmpty(libaudioclient::Normal));
        std::printf("%d\n", proxy.queueIsEmpty(libaudioclient::Notification));
    }
    if (command == "empty-after-send") {
        bool flush = true;
        std::vector<unsigned char> bytes{0};
        put(bytes, "x");
        bytes.insert(bytes.end(), {0, 0, 0, 0, 1, 0, 0, 0});
        proxy.playMixed(libaudioclient::Normal, bytes, flush);
        std::printf("%d\n", proxy.queueIsEmpty(libaudioclient::Normal));
    }
    if (command == "done") {
        int heard = -1;
        proxy.registerQueueDoneEventCallback([&heard](libaudioclient::MessagePriority p) { heard = p; });
        for (int i = 0; i < 200 && heard < 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::printf("done %d\n", heard);
    }
    std::fflush(stdout);
    return 0;
}
'''


class AudioClientTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix='nls-audioclient-')
        cls.dir = Path(cls.temporary.name)
        (cls.dir / 'firmware.cpp').write_text(FIXTURE)
        (cls.dir / 'driver.cpp').write_text(DRIVER)
        subprocess.run(['g++', '-std=c++17', '-shared', '-fPIC', str(cls.dir / 'firmware.cpp'),
                        '-o', str(cls.dir / 'libfixture.so')], check=True)
        subprocess.run(['g++', '-std=c++17', '-pthread', str(cls.dir / 'driver.cpp'), '-L' + str(cls.dir),
                        '-Wl,-rpath,' + str(cls.dir), '-lfixture', '-o', str(cls.dir / 'driver')], check=True)
        cls.adapter = cls.dir / 'adapter.so'
        subprocess.run(['g++', '-std=c++17', '-shared', '-fPIC', '-fno-rtti', '-Wall', '-Wextra', '-Werror',
                        str(AUDIO / 'capture.cpp'), str(ROOT / 'audioclient.cpp'), '-ldl', '-lpthread',
                        '-o', str(cls.adapter)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def setUp(self):
        self.work = tempfile.TemporaryDirectory(prefix='nls-audioclient-run-')
        self.addCleanup(self.work.cleanup)
        self.run_dir = Path(self.work.name)
        self.socket_path = self.run_dir / 'capture.sock'
        self.worker = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(self.worker.close)
        self.worker.bind(str(self.socket_path))
        self.worker.settimeout(2)
        self.log = self.run_dir / 'fixture.log'

    def start(self, command):
        environment = dict(os.environ, LD_PRELOAD=str(self.adapter), FIXTURE_LOG=str(self.log),
                           NLS_AUDIO_CAPTURE_SOCKET=str(self.socket_path))
        return subprocess.Popen([str(self.dir / 'driver'), command], env=environment,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

    def run_driver(self, command):
        process = self.start(command)
        output, errors = process.communicate(timeout=5)
        self.assertEqual(process.returncode, 0, errors)
        return output.split('\n')[:-1]

    def packet(self):
        data = self.worker.recv(70000)
        self.assertEqual(data[:4], b'NLA1')
        return data[4], data[5], data[6], data[12:]

    def stock_calls(self):
        return self.log.read_text().splitlines() if self.log.exists() else []

    def test_speech_is_available(self):
        self.assertEqual(self.run_driver('available'), ['1'])

    def test_firmware_label_reaches_the_worker_queue(self):
        self.run_driver('label')
        self.assertEqual(self.packet(), (12, 2, 3, b'user settings\\pau=100\\'))
        self.assertEqual(self.stock_calls(), ['firmware playAudioLabel'])

    def test_mixed_records_are_joined_and_keep_priority_and_queueing(self):
        self.run_driver('mixed')
        self.assertEqual(self.packet(), (12, 0, 1, b'speech on'))
        self.assertEqual(self.stock_calls(), [])

    def test_stop_queue_reaches_the_worker(self):
        self.run_driver('stop')
        self.assertEqual(self.packet(), (14, 0, 3, b''))

    def test_queue_state_comes_from_the_worker_state_file(self):
        (self.run_dir / 'queues').write_text('00010')
        self.assertEqual(self.run_driver('empty'), ['0', '0', '1'])
        self.assertEqual(self.stock_calls(), [])

    def test_a_phrase_just_sent_counts_as_queued(self):
        (self.run_dir / 'queues').write_text('00000')
        self.assertEqual(self.run_driver('empty-after-send'), ['0'])

    def test_drained_queue_events_reach_registered_callbacks(self):
        process = self.start('done')
        kind, _, _, name = self.packet()
        self.assertEqual(kind, 13)
        self.assertTrue(name.startswith(b'\0nls-speech-'))
        self.worker.sendto(struct.pack('<4sBBBBI', b'NLA1', 15, 0, 3, 0, 0), name)
        output, errors = process.communicate(timeout=5)
        self.assertEqual(output.split('\n')[0], 'done 3', errors)
        self.assertEqual(self.stock_calls(), ['stock register'])


if __name__ == '__main__':
    unittest.main()
