// The firmware's own speech on NLS eReader 3.1.
//
// 3.1 keeps the stock apps' speech (what to say, the speech and echo settings,
// priorities and interruption) but its audio server has no speech engine, and
// Capabilities::hasTTSAvailable() is false for the eReader. This part of the
// adapter makes it true and takes the apps' speech requests from the audio
// client (libaudioclient::DBusAudioServerProxy) to the nls-audio worker's
// queues, and reports the queues back the way the server did: queueIsEmpty
// from the worker's state file, queueDoneEvent from its events.
//
// On 3.0.1, which has no audio client, only the capability answer applies:
// baker then handles the speech toggle.
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <map>
#include <memory>
#include <new>
#include <dlfcn.h>
#include <fcntl.h>
#include <functional>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>

// GCC 11 and later's allocators call this; the reader's libstdc++ (GCC 8)
// lacks it, and a process that binds every symbol at load (pulseaudio)
// refused the whole preload. Kept inside the adapter.
namespace std {
[[noreturn]] void __throw_bad_array_new_length() { __throw_bad_alloc(); }
}
asm(".hidden _ZSt28__throw_bad_array_new_lengthv");

namespace {

constexpr int queues = 5;
using QueueDone = std::function<void(int)>;

struct Callback { const void *proxy; QueueDone done; };

std::mutex lock;
std::vector<Callback> callbacks;
int listener = -1;
long long sent_at[queues];

// Book read-aloud's speech buffer: 3.1's server cannot make one (its shared
// memory is only for PCM connections), so the adapter hands out its own
// object and answers every BufferConnection call on it. The app swaps its
// end-of-buffer std::function<void()> into the object at +0x48, and reads
// nothing else directly. Other connections (BARD's PCM) go to the stock code.
using Tag = std::shared_ptr<void>;
struct Chunk { unsigned sequence; Tag tag; };
struct Connection {
    unsigned id = 0, sequence = 0;
    std::string path;
    Tag pending, spoken;
    std::deque<Chunk> outstanding;
    bool playing = false, draining = false, monitoring = false;
};
constexpr std::size_t object_size = 0x80;
constexpr std::size_t end_callback = 0x48;
std::map<const void *, Connection> connections;
unsigned next_connection = 1;
void inert() {}
void (*const inert_table[16])() = {inert, inert, inert, inert, inert, inert, inert, inert,
                                    inert, inert, inert, inert, inert, inert, inert, inert};

// The stock object's flags, for anything that reads them directly: playing
// and draining before the callback, monitoring after it (+0x58 on ARM).
void mirror(void *object, const Connection &c) {
    auto bytes = static_cast<unsigned char *>(object);
    bytes[0x44] = c.playing; bytes[0x45] = c.draining;
    bytes[end_callback + sizeof(std::function<void()>)] = c.monitoring;
}
static_assert(end_callback + sizeof(std::function<void()>) < object_size, "connection object too small");

const char *socket_path() {
    const char *path = std::getenv("NLS_AUDIO_CAPTURE_SOCKET");
    return path && *path ? path : "/run/nls-audio/capture.sock";
}

long long now_ms() {
    timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (long long)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

int clamp(int priority) { return priority >= 0 && priority < queues ? priority : 3; }

bool send(unsigned char kind, unsigned char flags, unsigned char priority, const void *text, std::size_t size) {
    const int saved_errno = errno;
    const char *path = socket_path();
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const std::size_t path_size = strnlen(path, sizeof address.sun_path);
    bool delivered = false;
    if (path_size < sizeof address.sun_path && size <= 65536) {
        std::memcpy(address.sun_path, path, path_size + 1);
        const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd >= 0) {
            std::vector<unsigned char> packet(12 + size);
            const unsigned char header[8] = {'N', 'L', 'A', '1', kind, flags, priority, 0};
            std::memcpy(packet.data(), header, sizeof header);
            const auto pid = static_cast<std::uint32_t>(getpid());
            for (unsigned i = 0; i < 4; ++i) packet[8 + i] = (pid >> (i * 8)) & 0xff;
            if (size) std::memcpy(packet.data() + 12, text, size);
            delivered = sendto(fd, packet.data(), packet.size(), MSG_DONTWAIT | MSG_NOSIGNAL,
                               reinterpret_cast<const sockaddr *>(&address),
                               offsetof(sockaddr_un, sun_path) + path_size + 1) == static_cast<ssize_t>(packet.size());
            close(fd);
        }
    }
    errno = saved_errno;
    return delivered;
}

void send_connection(unsigned char kind, unsigned char flags, unsigned id, const unsigned *sequence = nullptr,
                     const std::string *text = nullptr) {
    std::string payload(sequence ? 8 : 4, '\0');
    for (unsigned i = 0; i < 4; ++i) {
        payload[i] = static_cast<char>((id >> (8 * i)) & 0xff);
        if (sequence) payload[4 + i] = static_cast<char>((*sequence >> (8 * i)) & 0xff);
    }
    if (text) payload += *text;
    send(kind, flags, 4, payload.data(), payload.size());
}

// The end-of-buffer callback runs without the lock: it calls back in.
void end_of_buffer(const void *object) {
    std::function<void()> callback;
    {
        std::lock_guard<std::mutex> guard(lock);
        const auto found = connections.find(object);
        if (found == connections.end() || !found->second.monitoring || !found->second.outstanding.empty()) return;
        const auto stored = reinterpret_cast<const std::function<void()> *>(
            static_cast<const unsigned char *>(object) + end_callback);
        if (*stored) callback = *stored;
    }
    try { if (callback) callback(); } catch (...) {}
}

void say(int priority, bool flush, const std::string &text) {
    if (text.empty()) return;
    priority = clamp(priority);
    {
        std::lock_guard<std::mutex> guard(lock);
        sent_at[priority] = now_ms();
    }
    send(12, flush ? 2 : 0, static_cast<unsigned char>(priority), text.data(), text.size());
}

// playMixed's byte array: records of a type byte and fields, a string being a
// little-endian u32 length and UTF-8. 0 speech (text, voice, flags); 1 a
// recorded file (path, fallback text, flags) and 2 a stream (url, text,
// voice), whose text is said: the eReader has no recorded messages.
std::string mixed_text(const std::vector<unsigned char> &bytes) {
    std::string text;
    std::size_t at = 0;
    auto u32 = [&](std::uint32_t &value) {
        if (bytes.size() - at < 4) return false;
        value = bytes[at] | bytes[at + 1] << 8 | bytes[at + 2] << 16 | static_cast<std::uint32_t>(bytes[at + 3]) << 24;
        at += 4; return true;
    };
    auto string = [&](std::string *out) {
        std::uint32_t size;
        if (!u32(size) || bytes.size() - at < size) return false;
        if (out) out->assign(reinterpret_cast<const char *>(bytes.data() + at), size);
        at += size; return true;
    };
    while (at < bytes.size()) {
        const unsigned type = bytes[at++];
        std::string part;
        std::uint32_t ignored;
        bool complete;
        if (type == 0) complete = string(&part) && u32(ignored) && u32(ignored);
        else if (type == 1 || type == 2) complete = string(nullptr) && string(&part) && u32(ignored);
        else complete = false;
        if (!complete) break;
        if (part.empty()) continue;
        if (!text.empty()) text += ' ';
        text += part;
    }
    return text;
}

void *receive_events(void *) {
    unsigned char packet[64];
    for (;;) {
        const ssize_t size = recv(listener, packet, sizeof packet, 0);
        if (size < 0) { if (errno == EINTR) continue; return nullptr; }
        if (size < 12 || std::memcmp(packet, "NLA1", 4)) continue;
        if ((packet[4] == 17 && size >= 20) || (packet[4] == 20 && size >= 16)) {
            unsigned id = 0, sequence = 0;
            for (unsigned i = 0; i < 4; ++i) {
                id |= static_cast<unsigned>(packet[12 + i]) << (8 * i);
                if (packet[4] == 17) sequence |= static_cast<unsigned>(packet[16 + i]) << (8 * i);
            }
            const void *ended = nullptr;
            {
                std::lock_guard<std::mutex> guard(lock);
                for (auto &entry : connections) {
                    Connection &c = entry.second;
                    if (c.id != id) continue;
                    // A chunk's end ends the ones queued before it too.
                    while (packet[4] == 17 && !c.outstanding.empty() &&
                           static_cast<int>(c.outstanding.front().sequence - sequence) <= 0) {
                        c.spoken = c.outstanding.front().tag;
                        c.outstanding.pop_front();
                    }
                    if (c.outstanding.empty()) {
                        c.playing = false;
                        mirror(const_cast<void *>(entry.first), c);
                        ended = entry.first;
                    }
                }
            }
            if (ended) end_of_buffer(ended);
            continue;
        }
        if (packet[4] != 15 || packet[6] >= queues) continue;
        const int priority = packet[6];
        std::vector<QueueDone> waiting;
        {
            std::lock_guard<std::mutex> guard(lock);
            sent_at[priority] = 0;
            for (const auto &callback : callbacks) waiting.push_back(callback.done);
        }
        for (auto &done : waiting) {
            try { if (done) done(priority); } catch (...) {}
        }
    }
}

// Each process subscribes once, on a socket file named for its pid beside the
// worker's (client-PID; the worker removes it when the app is gone). Not an
// abstract name: those do not cross network namespaces.
void subscribe() {
    if (listener >= 0) return;
    const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    std::string path = socket_path();
    path = path.substr(0, path.rfind('/') + 1) + "client-" + std::to_string(getpid());
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.size() >= sizeof address.sun_path) { close(fd); return; }
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    unlink(address.sun_path);
    if (bind(fd, reinterpret_cast<const sockaddr *>(&address), sizeof address) < 0) { close(fd); return; }
    pthread_t thread;
    listener = fd;
    if (pthread_create(&thread, nullptr, receive_events, nullptr)) { listener = -1; close(fd); return; }
    pthread_detach(thread);
    send(13, 0, 0, path.data(), path.size());
}

bool queue_busy(int priority) {
    std::string path = socket_path();
    path = path.substr(0, path.rfind('/') + 1) + "queues";
    char busy[queues] = {};
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    const bool read_state = fd >= 0 && pread(fd, busy, sizeof busy, 0) == static_cast<ssize_t>(sizeof busy);
    if (fd >= 0) close(fd);
    if (read_state && busy[priority] == '1') return true;
    // A phrase just sent may not have reached the worker yet.
    std::lock_guard<std::mutex> guard(lock);
    return sent_at[priority] && now_ms() - sent_at[priority] < 300;
}

template <typename Function> Function original(const char *symbol) {
    return reinterpret_cast<Function>(dlsym(RTLD_NEXT, symbol));
}

Connection *ours(const void *object) {
    const auto found = connections.find(object);
    return found == connections.end() ? nullptr : &found->second;
}

// The tag of the sentence being said: the oldest unfinished chunk's.
Tag position(const Connection &c) { return c.outstanding.empty() ? c.spoken : c.outstanding.front().tag; }

struct Position { Tag tag; int offset; int extra; };
struct Stopped { Tag tag; int offset; int extra; bool valid; };

} // namespace

// Tells nls-audio's capture hooks (capture.cpp) to pass the firmware's own
// speech calls on: this part takes them where they end, in the audio client.
extern "C" const int nls_speech_firmware_speech = 1;

#define AUDIO_CLIENT(local, symbol, result, args) \
    extern "C" result local args asm(symbol); \
    extern "C" result local args

AUDIO_CLIENT(tts_available, "_ZNK12Capabilities15hasTTSAvailableEv", bool, (const void *)) {
    return true;
}

AUDIO_CLIENT(play_mixed, "_ZN14libaudioclient20DBusAudioServerProxy9playMixedENS_15MessagePriorityERKSt6vectorIhSaIhEERKb",
             void, (void *, int priority, const std::vector<unsigned char> &bytes, const bool &flush)) {
    try { say(priority, flush, mixed_text(bytes)); } catch (...) {}
}

AUDIO_CLIENT(play_tts, "_ZN14libaudioclient20DBusAudioServerProxy7playTTSENS_15MessagePriorityERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEERKbRKNS_5FlagsEij",
             void, (void *, int priority, const std::string &text, const bool &flush, const void *, int, unsigned)) {
    try { say(priority, flush, text); } catch (...) {}
}

AUDIO_CLIENT(play_batch, "_ZN14libaudioclient20DBusAudioServerProxy12playBatchTTSENS_15MessagePriorityERKSt6vectorINSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESaIS8_EERKbRKNS_5FlagsERKS2_IiSaIiEERKS2_IjSaIjEE",
             void, (void *, int priority, const std::vector<std::string> &texts, const bool &flush,
                    const void *, const void *, const void *)) {
    try {
        bool first = true;
        for (const auto &text : texts) {
            if (text.empty()) continue;
            say(priority, first && flush, text);
            first = false;
        }
    } catch (...) {}
}

AUDIO_CLIENT(play_file, "_ZN14libaudioclient20DBusAudioServerProxy8playFileENS_15MessagePriorityERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEES9_RKbRKNS_5FlagsE",
             void, (void *, int priority, const std::string &, const std::string &fallback, const bool &flush, const void *)) {
    try { say(priority, flush, fallback); } catch (...) {}
}

AUDIO_CLIENT(stop_queue, "_ZN14libaudioclient20DBusAudioServerProxy9stopQueueENS_15MessagePriorityE",
             void, (void *, int priority)) {
    send(14, 0, static_cast<unsigned char>(clamp(priority)), nullptr, 0);
}

AUDIO_CLIENT(stop_application_queues, "_ZN14libaudioclient20DBusAudioServerProxy21stopApplicationQueuesEv",
             void, (void *)) {
    send(14, 0, 254, nullptr, 0);
}

AUDIO_CLIENT(flush_and_disable, "_ZN14libaudioclient20DBusAudioServerProxy20flushAndDisableQueueERKi",
             void, (void *, const int &queue)) {
    send(14, 0, static_cast<unsigned char>(clamp(queue)), nullptr, 0);
}

AUDIO_CLIENT(disable_all_sounds, "_ZN14libaudioclient20DBusAudioServerProxy16disableAllSoundsEv",
             void, (void *)) {
    send(14, 0, 255, nullptr, 0);
}

AUDIO_CLIENT(queue_is_empty, "_ZN14libaudioclient20DBusAudioServerProxy12queueIsEmptyENS_15MessagePriorityE",
             bool, (void *, int priority)) {
    const int saved_errno = errno;
    bool empty = true;
    try { empty = !queue_busy(clamp(priority)); } catch (...) {}
    errno = saved_errno;
    return empty;
}

AUDIO_CLIENT(register_done, "_ZN14libaudioclient20DBusAudioServerProxy30registerQueueDoneEventCallbackESt8functionIFvNS_15MessagePriorityEEE",
             void, (void *proxy, std::function<void(int)> *done)) {
    // The std::function argument is passed by invisible reference; the stock
    // registration with the server stays, though the server never signals.
    try {
        std::lock_guard<std::mutex> guard(lock);
        callbacks.erase(std::remove_if(callbacks.begin(), callbacks.end(),
            [proxy](const Callback &c) { return c.proxy == proxy; }), callbacks.end());
        callbacks.push_back({proxy, *done});
        subscribe();
    } catch (...) {}
    using Register = void (*)(void *, std::function<void(int)> *);
    if (const auto stock = original<Register>("_ZN14libaudioclient20DBusAudioServerProxy30registerQueueDoneEventCallbackESt8functionIFvNS_15MessagePriorityEEE"))
        stock(proxy, done);
}

AUDIO_CLIENT(unregister_done, "_ZN14libaudioclient20DBusAudioServerProxy32unregisterQueueDoneEventCallbackEv",
             void, (void *proxy)) {
    {
        std::lock_guard<std::mutex> guard(lock);
        callbacks.erase(std::remove_if(callbacks.begin(), callbacks.end(),
            [proxy](const Callback &c) { return c.proxy == proxy; }), callbacks.end());
    }
    using Unregister = void (*)(void *);
    if (const auto stock = original<Unregister>("_ZN14libaudioclient20DBusAudioServerProxy32unregisterQueueDoneEventCallbackEv"))
        stock(proxy);
}

// Book read-aloud: see Connection above.
AUDIO_CLIENT(create_tts_connection, "_ZN14libaudioclient20DBusAudioServerProxy25createTtsBufferConnectionERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEES8_",
             std::shared_ptr<void>, (void *, const std::string &, const std::string &)) {
    // The results below are C++ class types, returned the way the firmware's
    // own functions return them (through a hidden pointer).
    std::shared_ptr<void> result;
    try {
        auto object = static_cast<unsigned char *>(::operator new(object_size));
        std::memset(object, 0, object_size);
        *reinterpret_cast<void (*const **)()>(object) = inert_table;
        {
            std::lock_guard<std::mutex> guard(lock);
            Connection &c = connections[object];
            c.id = next_connection++;
            c.path = "tts_nls_" + std::to_string(getpid()) + "_" + std::to_string(c.id);
            subscribe();
        }
        result = std::shared_ptr<void>(object, [](void *gone) {
            std::function<void()> callback;
            {
                std::lock_guard<std::mutex> guard(lock);
                const auto found = connections.find(gone);
                if (found != connections.end()) {
                    send_connection(18, 0, found->second.id);
                    connections.erase(found);
                }
                auto stored = reinterpret_cast<std::function<void()> *>(static_cast<unsigned char *>(gone) + end_callback);
                callback.swap(*stored);
            }
            ::operator delete(gone);
        });
    } catch (...) {}
    return result;
}

#define BUFFER(local, symbol, result, args) AUDIO_CLIENT(local, "_ZN14libaudioclient" symbol, result, args)
#define STOCK(type, symbol) original<type>("_ZN14libaudioclient" symbol)

BUFFER(add_string, "19TTSBufferConnection9addStringERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEib",
       void, (void *self, const std::string &text, int bytes, bool last)) {
    unsigned id = 0, sequence = 0;
    {
        std::lock_guard<std::mutex> guard(lock);
        Connection *c = ours(self);
        if (!c) {
            using Add = void (*)(void *, const std::string &, int, bool);
            if (const auto stock = STOCK(Add, "19TTSBufferConnection9addStringERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEib"))
                stock(self, text, bytes, last);
            return;
        }
        id = c->id; sequence = ++c->sequence;
        c->outstanding.push_back({sequence, c->pending});
        c->playing = true; c->draining = false;
        mirror(self, *c);
    }
    try {
        const std::string chunk = text.substr(0, bytes >= 0 && static_cast<std::size_t>(bytes) < text.size()
                                                  ? static_cast<std::size_t>(bytes) : text.size());
        send_connection(16, 0, id, &sequence, &chunk);
    } catch (...) {}
}

BUFFER(get_path, "19TTSBufferConnection7getPathB5cxx11Ev", std::string, (void *self)) {
    {
        std::lock_guard<std::mutex> guard(lock);
        if (const Connection *c = ours(self)) return c->path;
    }
    using Path = std::string (*)(void *);
    const auto stock = STOCK(Path, "19TTSBufferConnection7getPathB5cxx11Ev");
    return stock ? stock(self) : std::string();
}

BUFFER(space_available, "16BufferConnection16isSpaceAvailableEv", bool, (void *self)) {
    {
        std::lock_guard<std::mutex> guard(lock);
        // Two sentences ahead of the one being said: the reader polls twice a second.
        if (const Connection *c = ours(self)) return c->outstanding.size() < 3;
    }
    using Query = bool (*)(void *);
    const auto stock = STOCK(Query, "16BufferConnection16isSpaceAvailableEv");
    return stock ? stock(self) : false;
}

BUFFER(set_tag, "16BufferConnection13setCurrentTagESt10shared_ptrINS_10GenericTagEE",
       void, (void *self, Tag *tag)) {
    {
        std::lock_guard<std::mutex> guard(lock);
        if (Connection *c = ours(self)) { c->pending = *tag; return; }
    }
    using Set = void (*)(void *, Tag *);
    if (const auto stock = STOCK(Set, "16BufferConnection13setCurrentTagESt10shared_ptrINS_10GenericTagEE")) stock(self, tag);
}

BUFFER(current_position, "16BufferConnection18getCurrentPositionEv", Position, (void *self)) {
    {
        std::lock_guard<std::mutex> guard(lock);
        if (const Connection *c = ours(self)) return Position{position(*c), 0, 0};
    }
    using Get = Position (*)(void *);
    const auto stock = STOCK(Get, "16BufferConnection18getCurrentPositionEv");
    return stock ? stock(self) : Position{Tag(), 0, 0};
}

BUFFER(stop_buffer, "16BufferConnection4stopEbbb",
       Stopped, (void *self, bool drain, bool keep_monitoring, bool with_position)) {
    unsigned id = 0;
    Stopped result{Tag(), 0, 0, false};
    {
        std::lock_guard<std::mutex> guard(lock);
        Connection *c = ours(self);
        if (!c) {
            using Stop = Stopped (*)(void *, bool, bool, bool);
            const auto stock = STOCK(Stop, "16BufferConnection4stopEbbb");
            return stock ? stock(self, drain, keep_monitoring, with_position) : result;
        }
        result = Stopped{with_position ? position(*c) : Tag(), 0, 0, with_position};
        if (!drain) { c->outstanding.clear(); id = c->id; }
        c->playing = false; c->draining = drain; c->monitoring = !keep_monitoring;
        mirror(self, *c);
    }
    if (id) send_connection(18, 0, id);
    return result;
}

static void pause_or_resume(void *self, bool pause, const char *symbol) {
    unsigned id = 0;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (Connection *c = ours(self)) {
            // Like the stock resume, playing until the buffer runs dry.
            id = c->id; c->playing = !pause; c->draining = false;
            mirror(self, *c);
        }
    }
    if (id) { send_connection(19, pause ? 1 : 0, id); return; }
    using Toggle = void (*)(void *);
    if (const auto stock = original<Toggle>(symbol)) stock(self);
}

BUFFER(pause_buffer, "16BufferConnection5pauseEv", void, (void *self)) {
    pause_or_resume(self, true, "_ZN14libaudioclient16BufferConnection5pauseEv");
}
BUFFER(resume_buffer, "16BufferConnection6resumeEv", void, (void *self)) {
    pause_or_resume(self, false, "_ZN14libaudioclient16BufferConnection6resumeEv");
}
BUFFER(fade_out, "16BufferConnection7fadeOutEi", void, (void *self, int milliseconds)) {
    {
        std::lock_guard<std::mutex> guard(lock);
        if (!ours(self)) {
            using Fade = void (*)(void *, int);
            if (const auto stock = STOCK(Fade, "16BufferConnection7fadeOutEi")) stock(self, milliseconds);
            return;
        }
    }
    pause_or_resume(self, true, nullptr);
}

BUFFER(is_playing, "16BufferConnection9isPlayingEv", bool, (void *self)) {
    {
        std::lock_guard<std::mutex> guard(lock);
        if (const Connection *c = ours(self)) return c->playing;
    }
    using Query = bool (*)(void *);
    const auto stock = STOCK(Query, "16BufferConnection9isPlayingEv");
    return stock ? stock(self) : false;
}

BUFFER(is_draining, "16BufferConnection10isDrainingEv", bool, (void *self)) {
    {
        std::lock_guard<std::mutex> guard(lock);
        if (const Connection *c = ours(self)) return c->draining;
    }
    using Query = bool (*)(void *);
    const auto stock = STOCK(Query, "16BufferConnection10isDrainingEv");
    return stock ? stock(self) : false;
}

static void set_monitoring(void *self, bool monitoring, const char *symbol) {
    bool ended = false;
    unsigned id = 0;
    {
        std::lock_guard<std::mutex> guard(lock);
        Connection *c = ours(self);
        if (!c) {
            using Set = void (*)(void *);
            if (const auto stock = original<Set>(symbol)) stock(self);
            return;
        }
        c->monitoring = monitoring;
        mirror(self, *c);
        ended = monitoring && c->outstanding.empty();
        id = c->id;
    }
    // Nothing left to say: the end arrives at once, on the event thread.
    if (ended && listener >= 0) {
        unsigned char packet[16] = {'N', 'L', 'A', '1', 20};
        for (unsigned i = 0; i < 4; ++i) packet[12 + i] = static_cast<unsigned char>(id >> (8 * i));
        sockaddr_un address{};
        socklen_t length = sizeof address;
        if (!getsockname(listener, reinterpret_cast<sockaddr *>(&address), &length))
            sendto(listener, packet, sizeof packet, MSG_DONTWAIT | MSG_NOSIGNAL,
                   reinterpret_cast<const sockaddr *>(&address), length);
    }
}

BUFFER(monitor_end, "16BufferConnection18monitorEndOfBufferEv", void, (void *self)) {
    set_monitoring(self, true, "_ZN14libaudioclient16BufferConnection18monitorEndOfBufferEv");
}
BUFFER(stop_monitoring, "16BufferConnection14stopMonitoringEv", void, (void *self)) {
    set_monitoring(self, false, "_ZN14libaudioclient16BufferConnection14stopMonitoringEv");
}

// Reading stops at any key (SpeakableDocument::onKey, while its speaking flag
// at +0x16c is set). A chord's last key comes up after the chord, so the key
// that started reading would stop it at once: a release (raw event, state 0)
// is not a key press, and is taken without stopping while one of the
// adapter's speech buffers exists (3.1 read-aloud).
AUDIO_CLIENT(document_key, "_ZN17SpeakableDocument5onKeyERKN4Keys5EventE", bool, (void *document, const void *event)) {
    const auto bytes = static_cast<const unsigned char *>(event);
    bool reading;
    {
        std::lock_guard<std::mutex> guard(lock);
        reading = !connections.empty();
    }
    if (reading && static_cast<const unsigned char *>(document)[0x16c] && bytes[0] == 0 && bytes[4] == 0) return true;
    using Key = bool (*)(void *, const void *);
    const auto stock = original<Key>("_ZN17SpeakableDocument5onKeyERKN4Keys5EventE");
    return stock ? stock(document, event) : false;
}
