// pntgpu, for a computer: runs what the Direct3D driver of one Windows process (driver/umd) asks for on the GPU of whoever
// looks at the desktop. The phone's is driver/gpu/server.cpp; the kernel starts either in the same way:
//
//   descriptor 0: a socket to the kernel of that process; the end of it is the end of us
//   descriptor 1: the shared memory with the ring (common/protocol.hpp)
//   WEBNT_GPU_TRAFFIC=1  says every second how much went to the browser, and what
//   WEBNT_GPU     the name of the gateway's socket, through which the browser is reached
//
// For development, POCKETNT_GPU_RECORD=DIR writes down what programs ask for instead of drawing it, a file for each process,
// and `pntgpu --replay FILE [DIR]` draws that again, without Windows. What the program read of textures is put into DIR then.
#include <fcntl.h>
#include <linux/futex.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

#include "server.hpp"

namespace web {

void log(const char* f, ...) {
    char s[2000];
    va_list a;
    va_start(a, f);
    int n = vsnprintf(s, sizeof s - 1, f, a);
    va_end(a);
    n = std::min(n, int(sizeof s) - 2);
    s[n++] = '\n';
    (void)!write(2, s, size_t(n));
}

namespace {

u8* g_ring;
std::atomic<u32> g_arena_count{0};
bool g_replay = false;

void wake(volatile u32* at) { syscall(SYS_futex, at, FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0); }

int new_memory(u64 size) {
    int fd = int(syscall(SYS_memfd_create, "pntgpu", MFD_CLOEXEC));
    if (fd >= 0 && ftruncate(fd, off_t(size)) != 0) close(fd), fd = -1;
    return fd;
}
// Puts it into the table; number 0 is none.
u32 add_arena(int fd, u64 size, u32 kind) {
    u32 n = g_arena_count + 1;
    if (n >= std::size(g_arenas)) return 0;
    void* m = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    void* s = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (m == MAP_FAILED || s == MAP_FAILED) return 0;
    g_arenas[n] = {static_cast<u8*>(m), static_cast<u8*>(s), size, kind == Readback};
    g_arena_count = n;
    return n;
}

// ---- writing down ----

int g_record = -1;
std::string g_commands;  // of the submission that is being put together
int g_arena_fds[1024];

enum Record : u32 { RArena = 1, RMemory, RCommands };  // {what, a, b, bytes}, then the bytes
std::mutex g_record_mu;
void record(Record what, u32 a, u32 b, const void* data, u32 bytes) {
    std::lock_guard lk(g_record_mu);
    u32 head[4] = {what, a, b, bytes};
    if (write(g_record, head, sizeof head) != sizeof head || write(g_record, data, bytes) != ssize_t(bytes)) die("the recording cannot be written");
}
void record_submission() {
    constexpr u64 kPiece = 256;
    for (u32 i = 1; i <= g_arena_count; ++i) {
        Arena& a = g_arenas[i];
        for (off_t from = 0; (from = lseek(g_arena_fds[i], from, SEEK_DATA)) >= 0;) {
            off_t end = lseek(g_arena_fds[i], from, SEEK_HOLE);
            for (u64 p = u64(from); p < u64(end);) {
                u64 q = p;
                while (q < u64(end) && memcmp(a.map + q, a.sent + q, std::min(kPiece, a.size - q))) q += kPiece;
                if (q > p) {
                    u64 n = std::min(q, a.size) - p;
                    memcpy(a.sent + p, a.map + p, n);
                    record(RMemory, i, u32(p), a.sent + p, u32(n));
                }
                p = q + kPiece;
            }
            from = end;
        }
    }
    record(RCommands, 0, 0, g_commands.data(), u32(g_commands.size()));
    g_commands.clear();
}

// ---- the kernel's requests ----

// On a thread of their own: whoever asks is about to write to that memory.
void socket_thread() {
    for (;;) {
        ArenaRequest q;
        ssize_t n;
        do n = recv(kSocketFd, &q, sizeof q, 0);
        while (n < 0 && errno == EINTR);
        if (n != sizeof q) _exit(0);  // the process has ended
        int fd = new_memory(q.size);
        u32 number = fd < 0 ? 0 : add_arena(fd, q.size, q.kind);
        msghdr m{};
        iovec io{&number, sizeof number};
        m.msg_iov = &io;
        m.msg_iovlen = 1;
        alignas(cmsghdr) char ctl[CMSG_SPACE(sizeof(int))];
        if (number) {
            m.msg_control = ctl;
            m.msg_controllen = sizeof ctl;
            cmsghdr* c = CMSG_FIRSTHDR(&m);
            c->cmsg_level = SOL_SOCKET;
            c->cmsg_type = SCM_RIGHTS;
            c->cmsg_len = CMSG_LEN(sizeof(int));
            memcpy(CMSG_DATA(c), &fd, sizeof fd);
            if (g_record >= 0) {
                g_arena_fds[number] = fcntl(fd, F_DUPFD_CLOEXEC, 0);
                u32 kind = q.kind;
                record(RArena, u32(q.size >> 32), u32(q.size), &kind, sizeof kind);
            }
        }
        if (sendmsg(kSocketFd, &m, MSG_NOSIGNAL) < 0) _exit(0);
        if (fd >= 0) close(fd);
    }
}

void one(const Command* c) {
    if (g_verbose) log("[gpu] command %u, %u bytes", u32(c->op), c->size);
    if (g_record < 0) return run(c);
    if (c->op == Op::Pad) return;
    g_commands.append(reinterpret_cast<const char*>(c), c->size);
    if (c->op != Op::Flush) return;
    record_submission();
    done(static_cast<const FlushCmd*>(c)->serial);
}

[[noreturn]] void ring_loop() {
    u32 tail = g_header->tail;
    for (;;) {
        u32 head = __atomic_load_n(&g_header->head, __ATOMIC_ACQUIRE);
        if (head == tail) {
            // A little patience first: waking takes longer than most waits.
            for (int i = 0; i < 2000 && head == tail; ++i) {
                __builtin_ia32_pause();
                head = __atomic_load_n(&g_header->head, __ATOMIC_ACQUIRE);
            }
            while (head == tail) {
                g_header->sleeping = 1;
                __atomic_thread_fence(__ATOMIC_SEQ_CST);
                head = __atomic_load_n(&g_header->head, __ATOMIC_ACQUIRE);
                if (head != tail) break;
                syscall(SYS_futex, &g_header->sleeping, FUTEX_WAIT, 1, nullptr, nullptr, 0);
                head = __atomic_load_n(&g_header->head, __ATOMIC_ACQUIRE);
            }
            g_header->sleeping = 0;
        }
        while (tail != head) {
            auto* c = reinterpret_cast<const Command*>(g_ring + (tail & (kRingSize - 1)));
            if (c->size < sizeof(Command) || c->size > kRingSize || (c->size & 7)) die("a broken command");
            one(c);
            tail += c->size;
            __atomic_store_n(&g_header->tail, tail, __ATOMIC_RELEASE);
        }
    }
}

int replay(const char* file, const char* folder) {
    u32 pictures = 0;
    FILE* f = fopen(file, "rb");
    if (!f) return perror(file), 1;
    u32 head[4];
    std::vector<u64> data;
    while (fread(head, sizeof head, 1, f) == 1) {
        data.resize(head[3] / 8 + 1);
        if (fread(data.data(), 1, head[3], f) != head[3]) return log("%s ends early", file), 1;
        if (head[0] == RArena) {
            u64 size = u64(head[1]) << 32 | head[2];
            int fd = new_memory(size);
            if (fd < 0 || !add_arena(fd, size, *reinterpret_cast<const u32*>(data.data()))) return log("no memory"), 1;
            close(fd);
        } else if (head[0] == RMemory) {
            memcpy(at({head[1], head[2]}), data.data(), head[3]);
        } else {
            auto* p = reinterpret_cast<const u8*>(data.data());
            u32 serial = 0;
            std::vector<TransferCmd> read;
            for (u32 i = 0; i < head[3];) {
                auto* c = reinterpret_cast<const Command*>(p + i);
                if (c->op == Op::Flush) serial = static_cast<const FlushCmd*>(c)->serial;
                if (c->op == Op::ImageReadback && folder) read.push_back(*static_cast<const TransferCmd*>(c));
                run(c);
                i += c->size;
            }
            // The program may have waited for this one, before it wrote what comes next.
            for (u32 seen; int((seen = g_header->completed) - serial) < 0;) syscall(SYS_futex, &g_header->completed, FUTEX_WAIT, seen, nullptr, nullptr, 0);
            for (const TransferCmd& r : read) {
                char name[32];
                snprintf(name, sizeof name, "/%03u-%ux%u.raw", ++pictures, r.w, r.h);
                FILE* out = fopen((std::string(folder) + name).c_str(), "wb");
                if (!out) return perror(folder), 1;
                for (u32 y = 0; y < r.h; ++y) fwrite(at(r.at) + size_t(y) * r.row_pitch, 1, std::min(r.row_pitch, r.w * 4), out);
                fclose(out);
            }
        }
    }
    fclose(f);
    return 0;
}

void listen_thread() {
    std::string m;
    while (link::receive(m)) told(m);
    // What the program has on the GPU is gone. It is told when somebody looks again: it asks for a GPU at once then, and gets
    // the processor when there is none.
    g_header->left = !link::failed();
    away();
    usleep(100000);  // the page's end takes a moment to arrive at the gateway too
    int viewer, waited = 0;
    while ((viewer = link::next_viewer()) < 0) {
        usleep(200000);
        // Loading the page again takes a moment. Chrome ends a GPU process that says nothing for longer.
        waited = unanswered() ? waited + 1 : 0;
        if (waited > 40) die("the program reads what nobody has drawn");
    }
    close(viewer);
    die("the browser has gone");
}

}  // namespace

void done(u32 serial) {
    std::atomic_thread_fence(std::memory_order_seq_cst);
    g_header->completed = serial;
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (g_header->waiting || g_replay) wake(&g_header->completed);
}

void behind(u32 ms) {
    if (g_header->behind == ms) return;
    g_header->behind = ms;
    wake(&g_header->behind);
}

void die(const char* why) {
    log("[gpu] %s", why);
    if (g_header) {
        const bool ran = g_header->ready;
        g_header->lost = 1;
        g_header->ready = 1;
        wake(&g_header->ready);
        g_header->completed = g_header->completed + 1;  // whoever waits looks again
        wake(&g_header->completed);
        // Who draws nothing does not notice: somebody who looks has to be told, also when that is only later. When the program
        // has noticed and ends, so does this (socket_thread).
        int viewer = -1;
        while (ran && !g_replay && g_record < 0 && (viewer = link::next_viewer()) < 0) usleep(200000);
        if (viewer >= 0) link::say_lost(viewer);
    }
    _exit(1);
}

}  // namespace web

using namespace web;

int main(int argc, char** argv) {
    prctl(PR_SET_NAME, "pntgpu");
    signal(SIGPIPE, SIG_IGN);
    g_verbose = getenv("POCKETNT_GPU_LOG") != nullptr;
    g_replay = argc > 2 && !strcmp(argv[1], "--replay");
    void* m = mmap(nullptr, kHeader + kRingSize, PROT_READ | PROT_WRITE, g_replay ? MAP_SHARED | MAP_ANONYMOUS : MAP_SHARED, g_replay ? -1 : kRingFd, 0);
    if (m == MAP_FAILED) return 1;
    g_header = static_cast<Header*>(m);
    g_ring = static_cast<u8*>(m) + kHeader;
    const char* folder = getenv("POCKETNT_GPU_RECORD");
    if (folder && !g_replay) {
        std::string name = std::string(folder) + "/" + std::to_string(getpid()) + ".gpu";
        g_record = open(name.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (g_record < 0) die("the recording cannot be made");
        // As if this were the GPU of a browser that has these.
        const char* features = getenv("POCKETNT_GPU_FEATURES");
        std::string hello = features ? features : "depth32float-stencil8 bgra8unorm-storage texture-compression-bc float32-filterable float32-blendable "
                                                  "rg11b10ufloat-renderable texture-formats-tier1 norm16-filterable";
        std::replace(hello.begin(), hello.end(), ' ', '\n');
        told("webgpu\n" + hello);
        describe();
        if (const char* samples = getenv("POCKETNT_GPU_SAMPLES")) g_header->max_samples = u32(atoi(samples));
    } else {
        const char* name = getenv("WEBNT_GPU");
        std::string hello;
        // The page may be loaded again right now, before or after it was asked. The kernel waits for five seconds.
        for (int tries = 0; name;) {
            const bool there = link::open(name);
            if (there && link::receive(hello)) break;
            if (!there) g_header->left = 1;
            tries += there ? 10 : 1;
            if (tries > 40) name = nullptr;
            usleep(100000);
        }
        if (!name) die("no browser with WebGPU looks at the desktop");
        g_header->left = 0;
        told(hello);
        start();
        std::thread(listen_thread).detach();
    }
    if (g_replay) return replay(argv[2], argc > 3 ? argv[3] : nullptr);
    std::thread(socket_thread).detach();
    g_header->ready = 1;
    wake(&g_header->ready);
    ring_loop();
}
