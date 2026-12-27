// pocketnt --check DIR: whether this Linux lets Windows programs run. A container's or a platform's sandbox may forbid or
// emulate what the kernel is built on, and Windows would then end without a word, after gigabytes were downloaded.
// Each line it writes is "ok NAME", "missing NAME WHY" or "limited NAME WHY". web/ui/Setup.vue explains the names.
#include "selfcheck.hpp"

#include <cstdio>

#if defined(__x86_64__)
#include <asm/prctl.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/futex.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <string>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

#include <cstddef>
#include <vector>
#endif

namespace pn {

#if defined(__x86_64__)
namespace {

std::string g_dir;
constexpr size_t kPageSize = 4096;

[[noreturn]] void no(const std::string& why) {
    const std::string text = why + (errno ? std::string(": ") + std::strerror(errno) : "");
    (void)!write(3, text.data(), text.size());
    _exit(1);
}
void need(bool good, const char* why) {
    if (!good) no(why);
}

void handle(int signal, void (*handler)(int, siginfo_t*, void*)) {
    struct sigaction action {};
    action.sa_sigaction = handler;
    action.sa_flags = SA_SIGINFO | SA_NODEFER;
    need(sigaction(signal, &action, nullptr) == 0, "sigaction");
}

// Windows' system calls: from code that is not the kernel's they come as SIGSYS, and the answer goes back in rax.
void system_calls() {
    static constexpr long kNumber = 0x1234, kAnswer = 0x5678;
    auto* code = static_cast<unsigned char*>(mmap(nullptr, kPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    need(code != MAP_FAILED, "mmap");
    const unsigned char program[] = {0xb8, 0x34, 0x12, 0, 0, 0x0f, 0x05, 0xc3};  // mov eax, kNumber; syscall; ret
    std::memcpy(code, program, sizeof program);
    need(mprotect(code, kPageSize, PROT_READ | PROT_EXEC) == 0, "code that was just written may not run");
    handle(SIGSYS, [](int, siginfo_t* info, void* context) {
        auto& registers = static_cast<ucontext_t*>(context)->uc_mcontext.gregs;
        registers[REG_RAX] = info->si_syscall == kNumber && registers[REG_RAX] == kNumber ? kAnswer : 0;
    });
    const auto at = reinterpret_cast<unsigned long>(code);
    sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, instruction_pointer) + 4),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, static_cast<unsigned>(at >> 32), 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, instruction_pointer)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, static_cast<unsigned>(at) + 7, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    const sock_fprog all{sizeof filter / sizeof *filter, filter};
    need(prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0, "PR_SET_NO_NEW_PRIVS");
    need(syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &all) == 0, "seccomp filters are refused");
    errno = 0;
    need(reinterpret_cast<long (*)()>(code)() == kAnswer, "a system call was not handed over");
}

// Where a thread's Windows data are.
void thread_register() {
    static unsigned long block[16];
    block[6] = 0xfeedface;
    need(syscall(SYS_arch_prctl, ARCH_SET_GS, block) == 0, "arch_prctl");
    unsigned long seen;
    asm volatile("movq %%gs:0x30, %0" : "=r"(seen));
    need(seen == 0xfeedface, "the register gs is not kept");
}

void faults(bool writing) {
    static void* volatile page;
    static bool write;
    write = writing;
    page = mmap(nullptr, kPageSize, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    need(page != MAP_FAILED, "mmap");
    handle(SIGSEGV, [](int, siginfo_t* info, void* context) {
        errno = 0;
        need(info->si_addr == page, "a fault comes with another address");
        need(!write || static_cast<ucontext_t*>(context)->uc_mcontext.gregs[REG_ERR] & 2, "a write that fails looks like a read");
        _exit(0);
    });
    *static_cast<volatile char*>(page) = 1;
    no("a fault was not reported");
}

// Programs that cannot be moved, what every program finds at the same place, and room as browsers reserve it.
void addresses() {
    for (const auto& [at, size] : {std::pair{0x400000ul, 0x100000ul}, {0x7ffe0000ul, 0x1000ul}, {0x140000000ul, 0x1000000ul},
                                  {0x7ff600000000ul, 0x10000000ul}}) {
        void* p = mmap(reinterpret_cast<void*>(at), size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        need(p == reinterpret_cast<void*>(at) || (p == MAP_FAILED && errno == EEXIST), "a fixed address cannot be used");
        if (p != MAP_FAILED) munmap(p, size);
    }
    need(mmap(nullptr, 1ul << 40, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0) != MAP_FAILED, "1 TB of addresses cannot be reserved");
}

// DLLs are mapped from the folder; some places for data are mounted so that nothing in them may run.
void files() {
    const std::string name = g_dir + "/.check", link = name + ".link";
    unlink(name.c_str());
    unlink(link.c_str());
    const int file = open(name.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0600);
    need(file >= 0, "a file cannot be made");
    std::vector<unsigned char> page(kPageSize);
    page[0] = 0xc3;
    need(write(file, page.data(), page.size()) == static_cast<ssize_t>(page.size()), "a file cannot be written");
    void* code = mmap(nullptr, kPageSize, PROT_READ | PROT_EXEC, MAP_PRIVATE, file, 0);
    const int mapped = errno;
    struct flock lock {};
    lock.l_type = F_WRLCK;
    lock.l_len = 1;
    const bool locked = fcntl(file, F_OFD_SETLK, &lock) == 0, linked = symlink("/", link.c_str()) == 0;
    const int refused = errno;
    unlink(name.c_str());
    unlink(link.c_str());
    errno = mapped;
    need(code != MAP_FAILED, "programs in the data folder may not run");
    errno = refused;
    need(locked && linked, locked ? "links cannot be made" : "files cannot be locked");
    reinterpret_cast<void (*)()>(code)();
}

// Windows' processes share memory, wake each other and read each other's memory.
void processes() {
    const int memory = static_cast<int>(syscall(SYS_memfd_create, "check", MFD_CLOEXEC));
    need(memory >= 0 && ftruncate(memory, kPageSize) == 0, "memfd_create");
    auto map = [&] { return static_cast<unsigned*>(mmap(nullptr, kPageSize, PROT_READ | PROT_WRITE, MAP_SHARED, memory, 0)); };
    unsigned *mine = map(), *other = map();
    need(mine != MAP_FAILED && other != MAP_FAILED, "memory cannot be shared");
    static unsigned long secret;
    secret = 1;
    prctl(PR_SET_PTRACER, PR_SET_PTRACER_ANY, 0, 0, 0);
    const pid_t parent = getpid(), child = fork();
    need(child >= 0, "fork");
    if (!child) {
        secret = 2;
        unsigned long seen = 0;
        const iovec to{&seen, sizeof seen}, from{&secret, sizeof secret};
        const bool read = process_vm_readv(parent, &to, 1, &from, 1, 0) == sizeof seen && seen == 1;
        __atomic_store_n(other, read ? 1u : 2u, __ATOMIC_SEQ_CST);
        syscall(SYS_futex, other, FUTEX_WAKE, 1, nullptr, nullptr, 0);
        _exit(0);
    }
    const timespec soon{5, 0};
    while (!__atomic_load_n(mine, __ATOMIC_SEQ_CST))
        if (syscall(SYS_futex, mine, FUTEX_WAIT, 0, &soon, nullptr, 0) != 0 && errno == ETIMEDOUT) no("a process did not wake another");
    errno = 0;
    need(*mine == 1, "a process may not read another's memory");
    waitpid(child, nullptr, 0);
}

void sockets() {
    sockaddr_un name{};
    name.sun_family = AF_UNIX;
    const int size = std::snprintf(name.sun_path + 1, sizeof name.sun_path - 1, "webnt-check-%d", getpid());
    const socklen_t length = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + size);
    const int server = socket(AF_UNIX, SOCK_STREAM, 0), client = socket(AF_UNIX, SOCK_STREAM, 0);
    need(bind(server, reinterpret_cast<sockaddr*>(&name), length) == 0 && listen(server, 1) == 0 &&
             connect(client, reinterpret_cast<sockaddr*>(&name), length) == 0, "local sockets");
    const int peer = accept(server, nullptr, nullptr);
    ucred who{};
    socklen_t n = sizeof who;
    need(peer >= 0 && getsockopt(peer, SOL_SOCKET, SO_PEERCRED, &who, &n) == 0 && who.uid == getuid(), "a socket does not say who is there");
    char byte = 1, room[CMSG_SPACE(sizeof(int))] = {};
    iovec data{&byte, 1};
    msghdr message{};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = room;
    message.msg_controllen = sizeof room;
    cmsghdr* c = CMSG_FIRSTHDR(&message);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    std::memcpy(CMSG_DATA(c), &server, sizeof server);
    need(sendmsg(client, &message, 0) == 1 && recvmsg(peer, &message, 0) == 1 && message.msg_controllen >= CMSG_LEN(sizeof(int)),
         "open files cannot be passed on");
    // The scripts look there for the desktop.
    const std::string own = std::string("@") + (name.sun_path + 1);
    FILE* list = std::fopen("/proc/net/unix", "re");
    need(list, "/proc/net/unix");
    char line[512];
    bool there = false;
    while (std::fgets(line, sizeof line, list)) there |= std::strstr(line, own.c_str()) != nullptr;
    errno = 0;
    need(there, "/proc/net/unix does not list the sockets");
}

// The desktop with a browser has several hundred.
void threads() {
    constexpr int kWanted = 1000;
    pthread_attr_t small;
    pthread_attr_init(&small);
    pthread_attr_setstacksize(&small, 64 << 10);
    for (int i = 0; i < kWanted; ++i) {
        pthread_t t;
        if (const int e = pthread_create(&t, &small, [](void*) -> void* { for (;;) pause(); }, nullptr)) {
            errno = 0;
            no("only " + std::to_string(i) + " more threads can be started (" + std::strerror(e) + ")");
        }
    }
}

// In a process of its own, which may end in any way. Returns why it failed, or nothing.
std::string attempt(void (*check)()) {
    int answer[2];
    if (pipe(answer) != 0) return "pipe";
    std::fflush(stdout);
    const pid_t child = fork();
    if (child < 0) return "fork";
    if (!child) {
        if (answer[1] != 3) {
            dup2(answer[1], 3);
            close(answer[1]);
        }
        alarm(20);
        errno = 0;
        check();
        _exit(0);
    }
    close(answer[1]);
    std::string why;
    char part[256];
    for (ssize_t n; (n = read(answer[0], part, sizeof part)) > 0;) why.append(part, static_cast<size_t>(n));
    close(answer[0]);
    int status = 0;
    waitpid(child, &status, 0);
    if (why.empty() && status) why = WIFSIGNALED(status) ? std::string("ended by ") + strsignal(WTERMSIG(status)) : "failed";
    return why;
}

}  // namespace

int selfcheck(const char* dir) {
    g_dir = dir;
    const struct {
        const char* name;
        bool must;
        void (*run)();
    } checks[] = {
        {"system-calls", true, system_calls},
        {"thread-register", true, thread_register},
        {"faults", true, [] { faults(false); }},
        {"write-faults", false, [] { faults(true); }},
        {"addresses", true, addresses},
        {"files", true, files},
        {"processes", true, processes},
        {"sockets", true, sockets},
        {"threads", false, threads},
    };
    bool good = true;
    for (const auto& c : checks) {
        const std::string why = attempt(c.run);
        if (why.empty()) std::printf("ok %s\n", c.name);
        else std::printf("%s %s %s\n", c.must ? "missing" : "limited", c.name, why.c_str());
        good &= why.empty() || !c.must;
    }
    return good ? 0 : 1;
}
#else
int selfcheck(const char*) { return 0; }  // the app looks at the phone itself
#endif

}  // namespace pn
