// pntopus: packs sound for a browser that may be far away. web/desktop/gateway.py starts one while somebody listens.
//
// On descriptor 0, again and again: how many bits a second there may be, i32, then 20 ms of sound: 960 frames of left and right,
// as 16-bit little-endian numbers. On descriptor 1, for each: how many bytes the Opus packet has, u32, then the packet.
#include <opus.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>

namespace {

constexpr int kFrames = 960;

template <typename Go, typename Byte>
bool all(Go go, int fd, Byte* data, size_t bytes) {
    while (bytes) {
        const ssize_t n = go(fd, data, bytes);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        data += n, bytes -= size_t(n);
    }
    return true;
}

}  // namespace

int main() {
    int error = 0;
    OpusEncoder* encoder = opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, &error);
    if (error != OPUS_OK) return 1;
    opus_encoder_ctl(encoder, OPUS_SET_COMPLEXITY(5));
    int32_t now = 0;
    struct {
        int32_t rate;
        int16_t frames[kFrames * 2];
    } ask;
    struct {
        uint32_t bytes;
        uint8_t packet[1500];
    } answer;
    while (all(read, 0, reinterpret_cast<char*>(&ask), sizeof ask)) {
        if (ask.rate != now) opus_encoder_ctl(encoder, OPUS_SET_BITRATE(now = ask.rate));
        const int n = opus_encode(encoder, ask.frames, kFrames, answer.packet, sizeof answer.packet);
        if (n < 0) return 1;
        answer.bytes = uint32_t(n);
        if (!all(write, 1, reinterpret_cast<const char*>(&answer), sizeof answer.bytes + size_t(n))) return 1;
    }
}
