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

namespace {

constexpr int queues = 5;
using QueueDone = std::function<void(int)>;

struct Callback { const void *proxy; QueueDone done; };

std::mutex lock;
std::vector<Callback> callbacks;
int listener = -1;
long long sent_at[queues];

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
        if (size < 12 || std::memcmp(packet, "NLA1", 4) || packet[4] != 15 || packet[6] >= queues) continue;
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

// Each process subscribes once, on an abstract socket named for its pid.
void subscribe() {
    if (listener >= 0) return;
    const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const int length = std::snprintf(address.sun_path + 1, sizeof address.sun_path - 1,
                                     "nls-speech-%d", static_cast<int>(getpid()));
    if (bind(fd, reinterpret_cast<const sockaddr *>(&address),
             static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + length)) < 0) { close(fd); return; }
    pthread_t thread;
    listener = fd;
    if (pthread_create(&thread, nullptr, receive_events, nullptr)) { listener = -1; close(fd); return; }
    pthread_detach(thread);
    send(13, 0, 0, address.sun_path, 1 + static_cast<std::size_t>(length));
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
