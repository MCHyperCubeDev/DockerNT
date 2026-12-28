// The sound process without a device (driver/sound): two programs play, and their mix is in the session's memory, at the
// speed of the sound.
//   sound_mix PNTSOUND
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <bit>

#include "../../driver/common/sound.hpp"

using namespace sound;

static pid_t child;
static void check(bool ok, const char* what) {
    printf("%s%s\n", ok ? "ok      " : "FAILED  ", what);
    if (ok) return;
    kill(child, SIGKILL);
    exit(1);
}
static double seconds() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return double(t.tv_sec) + double(t.tv_nsec) / 1e9;
}

int main(int, char** argv) {
    const int fd = static_cast<int>(syscall(SYS_memfd_create, "sound", 0));
    if (fd < 0 || ftruncate(fd, static_cast<off_t>(kSize)) != 0) return 1;
    auto* s = static_cast<Shared*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
    if (s == MAP_FAILED) return 1;
    s->gain = std::bit_cast<uint32_t>(0.5f);
    s->mixed = kMixFrames - 1000;  // the ring's end is in the middle of it
    constexpr uint32_t n = 24000;
    const float levels[2][2] = {{0.5f, 0.0f}, {0.25f, 0.5f}};
    for (uint32_t i = 0; i < 2; ++i) {
        Stream& t = s->streams[i];
        for (uint32_t j = 0; j < n; ++j) ring(s, i)[j] = {levels[i][0], levels[i][1]};
        for (auto& g : t.gain) g = std::bit_cast<uint32_t>(1.0f);
        t.written = n;
        t.pid = static_cast<uint32_t>(getpid());
        t.running = 1;
    }
    const uint64_t first = s->mixed;
    const double began = seconds();
    child = fork();
    if (!child) {
        if (fd == 3 || dup2(fd, 3) == 3) execl(argv[1], "pntsound", nullptr);
        _exit(127);
    }
    while (s->streams[0].read < n || s->streams[1].read < n) {
        if (seconds() - began > 5) check(false, "both streams are played");
        usleep(2000);
    }
    const double took = seconds() - began;
    check(took > 0.4 && took < 1.5, "half a second of sound takes half a second");
    s->streams[0].running = s->streams[1].running = 0;
    usleep(100000);
    const uint64_t mixed = s->mixed;
    check(mixed >= first + n && mixed < first + 2 * n, "the mix is as long");
    bool right = true;
    for (uint64_t at = first; at < first + n; ++at) {
        const int16_t* f = mix_ring(s) + at % kMixFrames * 2;
        right &= abs(f[0] - 12287) <= 1 && abs(f[1] - 8191) <= 1;
    }
    check(right, "it is the sum of both, with the volume, around the ring's end");
    usleep(200000);
    check(s->mixed == mixed, "nothing is written while nothing plays");
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
    puts("PASS: the sound process without a device");
}
