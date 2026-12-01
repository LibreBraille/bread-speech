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
#include <memory>
#include <string>
#include <vector>
static void note(const char *what) {
    if (FILE *f = std::fopen(std::getenv("FIXTURE_LOG"), "a")) { std::fprintf(f, "%s\n", what); std::fclose(f); }
}
namespace libaudioclient {
enum MessagePriority { Notification = 1, Normal = 3 };
struct GenericTag { virtual ~GenericTag() {} };
struct Position { std::shared_ptr<GenericTag> tag; int offset, extra; };
struct Stopped { std::shared_ptr<GenericTag> tag; int offset, extra; bool valid; };
struct BufferConnection {
    bool isSpaceAvailable();
    void setCurrentTag(std::shared_ptr<GenericTag>);
    Position getCurrentPosition();
    Stopped stop(bool, bool, bool);
    void monitorEndOfBuffer();
    bool isPlaying();
};
struct TTSBufferConnection : BufferConnection {
    void addString(const std::string &, int, bool);
    std::string getPath();
};
struct DBusAudioServerProxy {
    void playMixed(MessagePriority, const std::vector<unsigned char> &, const bool &);
    bool queueIsEmpty(MessagePriority);
    void stopQueue(MessagePriority);
    void registerQueueDoneEventCallback(std::function<void(MessagePriority)>);
    std::shared_ptr<TTSBufferConnection> createTtsBufferConnection(const std::string &, const std::string &);
};
}
namespace libaudioclient {
bool BufferConnection::isSpaceAvailable() { note("stock isSpaceAvailable"); return false; }
void BufferConnection::setCurrentTag(std::shared_ptr<GenericTag>) { note("stock setCurrentTag"); }
Position BufferConnection::getCurrentPosition() { note("stock getCurrentPosition"); return {}; }
Stopped BufferConnection::stop(bool, bool, bool) { note("stock stop"); return {}; }
void BufferConnection::monitorEndOfBuffer() { note("stock monitorEndOfBuffer"); }
bool BufferConnection::isPlaying() { note("stock isPlaying"); return false; }
void TTSBufferConnection::addString(const std::string &, int, bool) { note("stock addString"); }
std::string TTSBufferConnection::getPath() { note("stock getPath"); return "stock"; }
std::shared_ptr<TTSBufferConnection> DBusAudioServerProxy::createTtsBufferConnection(const std::string &, const std::string &) {
    note("stock createTtsBufferConnection"); return nullptr;
}
void DBusAudioServerProxy::playMixed(MessagePriority, const std::vector<unsigned char> &, const bool &) { note("stock playMixed"); }
bool DBusAudioServerProxy::queueIsEmpty(MessagePriority) { note("stock queueIsEmpty"); return true; }
void DBusAudioServerProxy::stopQueue(MessagePriority) { note("stock stopQueue"); }
void DBusAudioServerProxy::registerQueueDoneEventCallback(std::function<void(MessagePriority)>) { note("stock register"); }
}
struct Capabilities { bool hasTTSAvailable() const; };
bool Capabilities::hasTTSAvailable() const { return false; }
namespace Keys { struct Event; }
struct SpeakableDocument { bool onKey(const Keys::Event &); };
bool SpeakableDocument::onKey(const Keys::Event &) { note("stock onKey"); return false; }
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
#include <atomic>
#include <memory>
namespace libaudioclient {
enum MessagePriority { Notification = 1, Normal = 3 };
struct GenericTag { virtual ~GenericTag() {} };
struct Position { std::shared_ptr<GenericTag> tag; int offset, extra; };
struct Stopped { std::shared_ptr<GenericTag> tag; int offset, extra; bool valid; };
struct BufferConnection {
    bool isSpaceAvailable();
    void setCurrentTag(std::shared_ptr<GenericTag>);
    Position getCurrentPosition();
    Stopped stop(bool, bool, bool);
    void monitorEndOfBuffer();
    bool isPlaying();
};
struct TTSBufferConnection : BufferConnection {
    void addString(const std::string &, int, bool);
    std::string getPath();
};
struct DBusAudioServerProxy {
    void playMixed(MessagePriority, const std::vector<unsigned char> &, const bool &);
    bool queueIsEmpty(MessagePriority);
    void stopQueue(MessagePriority);
    void registerQueueDoneEventCallback(std::function<void(MessagePriority)>);
    std::shared_ptr<TTSBufferConnection> createTtsBufferConnection(const std::string &, const std::string &);
};
}
struct PlaybackTag : libaudioclient::GenericTag { int start; explicit PlaybackTag(int s) : start(s) {} };
struct Capabilities { bool hasTTSAvailable() const; };
struct HWLabel { std::string text; };
struct Displayer { void playAudioLabel(const HWLabel &, bool); };
namespace Keys { struct Event; }
struct SpeakableDocument { bool onKey(const Keys::Event &); };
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
    if (command == "keys") {
        auto connection = proxy.createTtsBufferConnection("book-player", "");
        alignas(8) unsigned char document[0x200] = {};
        document[0x16c] = 1;                            // reading
        unsigned char release[16] = {0, 0, 0, 0, 0}, press[16] = {0, 0, 0, 0, 1};
        auto *speakable = reinterpret_cast<SpeakableDocument *>(document);
        std::printf("release %d\n", speakable->onKey(*reinterpret_cast<const Keys::Event *>(release)));
        std::printf("press %d\n", speakable->onKey(*reinterpret_cast<const Keys::Event *>(press)));
    }
    if (command == "read" || command == "read-stop") {
        auto connection = proxy.createTtsBufferConnection("book-player", "");
        std::printf("path %s\n", connection->getPath().substr(0, 8).c_str());
        std::atomic<int> ended{0};
        std::function<void()> end = [&ended] { ++ended; };
        reinterpret_cast<std::function<void()> *>(reinterpret_cast<unsigned char *>(connection.get()) + 0x48)->swap(end);
        for (int i = 1; i <= 3; ++i) {
            connection->setCurrentTag(std::make_shared<PlaybackTag>(i * 10));
            const std::string text = "sentence " + std::to_string(i);
            connection->addString(text, static_cast<int>(text.size()), false);
        }
        std::printf("space %d playing %d\n", connection->isSpaceAvailable(), connection->isPlaying());
        std::fflush(stdout);
        if (command == "read-stop") {
            auto stopped = connection->stop(false, true, true);
            std::printf("stopped %d valid %d\n", static_cast<PlaybackTag *>(stopped.tag.get())->start, stopped.valid);
        } else {
            connection->monitorEndOfBuffer();
            for (int i = 0; i < 300 && !ended; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            auto position = connection->getCurrentPosition();
            std::printf("ended %d at %d playing %d\n", ended.load(),
                        position.tag ? static_cast<PlaybackTag *>(position.tag.get())->start : -1, connection->isPlaying());
        }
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
        self.assertEqual(name, str(self.run_dir / ('client-%d' % process.pid)).encode())
        self.worker.sendto(struct.pack('<4sBBBBI', b'NLA1', 15, 0, 3, 0, 0), name)
        output, errors = process.communicate(timeout=5)
        self.assertEqual(output.split('\n')[0], 'done 3', errors)
        self.assertEqual(self.stock_calls(), ['stock register'])




class ReadAloudTests(AudioClientTests):
    test_speech_is_available = None
    def chunk(self):
        kind, flags, priority, payload = self.packet()
        self.assertEqual((kind, priority), (16, 4))
        return struct.unpack('<II', payload[:8]) + (payload[8:].decode(),)

    def test_sentences_stream_with_flow_control_and_the_end_of_the_buffer(self):
        process = self.start('read')
        kind, _, _, name = self.packet()
        self.assertEqual(kind, 13)
        chunks = [self.chunk() for _ in range(3)]
        connection = chunks[0][0]
        self.assertEqual([c[1:] for c in chunks], [(1, 'sentence 1'), (2, 'sentence 2'), (3, 'sentence 3')])
        self.assertEqual(process.stdout.readline(), 'path tts_nls_\n')
        self.assertEqual(process.stdout.readline(), 'space 0 playing 1\n')
        # Sentence 2 ends: 1 and 2 are done, 3 is being said; then 3 ends.
        self.worker.sendto(struct.pack('<4sBBBBIII', b'NLA1', 17, 0, 0, 0, 0, connection, 2), name)
        self.worker.sendto(struct.pack('<4sBBBBIII', b'NLA1', 17, 0, 0, 0, 0, connection, 3), name)
        output, errors = process.communicate(timeout=5)
        self.assertEqual(output, 'ended 1 at 30 playing 0\n', errors)
        self.assertEqual(self.stock_calls(), [])
        self.assertEqual(self.packet()[0], 18)

    def test_a_key_release_does_not_stop_reading_but_a_press_does(self):
        self.assertEqual(self.run_driver('keys'), ['release 1', 'press 0'])
        self.assertEqual(self.stock_calls(), ['stock onKey'])

    def test_stopping_reports_the_sentence_being_said_and_stops_the_connection(self):
        process = self.start('read-stop')
        self.packet()
        chunks = [self.chunk() for _ in range(3)]
        output, errors = process.communicate(timeout=5)
        self.assertIn('stopped 10 valid 1\n', output, errors)
        kind, _, _, payload = self.packet()
        self.assertEqual((kind, struct.unpack('<I', payload[:4])[0]), (18, chunks[0][0]))


if __name__ == '__main__':
    unittest.main()
