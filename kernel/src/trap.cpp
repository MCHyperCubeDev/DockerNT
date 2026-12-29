#include <algorithm>
#include <atomic>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cstdio>
#include <string>
#include <semaphore.h>
#include <vector>
#include <unordered_map>
#include <utility>

#include "arch/cpu.hpp"
#include "boot.hpp"
#include "debug.hpp"
#include "console.hpp"
#include "image.hpp"
#include "spawn.hpp"
#include "nt/power.hpp"
#include "ke.hpp"
#include "log.hpp"
#include "oldcpu.hpp"
#include "oldlinux.hpp"
#include "unaligned.hpp"
#include "syscall.hpp"
#include "vm.hpp"
#include "win32k/session.hpp"

#ifndef SS_AUTODISARM
#define SS_AUTODISARM (1U << 31)  // linux/signal.h, which does not go with libc's
#endif

namespace pn {

thread_local Thread* t_self = nullptr;
NtdllEntry g_ntdll;

static std::shared_ptr<Process> g_process = std::make_shared<Process>();
Process& process() { return *g_process; }
std::shared_ptr<Process> process_ref() { return g_process; }

static std::vector<std::pair<u64, u64>> g_host_text;  // executable host ranges

bool host_pc(u64 pc) {
    for (auto& [a, b] : g_host_text)
        if (pc >= a && pc < b) return true;
    return false;
}

// ---- host x18 -----------------------------------------------------------------------------

// Windows keeps the TEB in x18. The kernel is built with x18 reserved, but libc may be
// built with a shadow call stack that uses it, so host code entered from Windows code
// gets its own x18 area. The signal return restores the Windows value.
static thread_local u64 t_fallback_scs[256];
#if defined(__aarch64__)
#define ENTER_HOST()                                                          \
    do {                                                                      \
        u64* scs_ = t_self ? t_self->host_scs : t_fallback_scs;               \
        asm volatile("mov x18, %0" ::"r"(scs_) : "memory");                   \
    } while (0)
#else
#define ENTER_HOST() (void)t_fallback_scs  // host code has FS, Windows code GS
#endif

// ---- exceptions ---------------------------------------------------------------------------

void raise_exception(ucontext_t* uc, const ExceptionRecord& rec) {
    if (arch::put_exception(uc, rec)) return;
    logf("[exception] %08x at %llx: no room on the stack, terminating", rec.ExceptionCode,
         (unsigned long long)rec.ExceptionAddress);
    exit_process(rec.ExceptionCode);
}

// In an x64 program: when the thread is to go on in x64 code, the translator takes it there.
static void to_emulator([[maybe_unused]] ucontext_t* uc) {
#if defined(__aarch64__)
    if (!g_ec || ec_native(uc->uc_mcontext.pc) || !g_ntdll.KiUserEmulationDispatcher) return;
    Context ctx;
    context_from_uc(uc, ctx);
    const u64 sp = align_down(ctx.Sp - sizeof(Context), 16);
    std::memcpy(gp<void>(sp), &ctx, sizeof ctx);
    uc->uc_mcontext.sp = sp;
    uc->uc_mcontext.pc = g_ntdll.KiUserEmulationDispatcher;
#endif
}

bool deliver_apc(ucontext_t* uc, u32 status_for_x0) {
    Thread* th = t_self;
    if (!th) return false;
    Apc apc;
    {
        std::lock_guard lk(wait_mutex());
        if (th->apcs.empty()) return false;
        apc = th->apcs.front();
        th->apcs.pop_front();
    }
    arch::put_apc(uc, apc, status_for_x0);
    return true;
}

// Where the kernel's own code is, through its chain of frames: offsets into the file, for addr2line.
static std::string host_callers(const ucontext_t* uc) {
    extern const char start[] asm("__ehdr_start");
    const u64 base = reinterpret_cast<u64>(start);
    std::string out;
    char b[32];
    auto add = [&](u64 pc) {
        if (!host_pc(pc)) return false;
        std::snprintf(b, sizeof b, " kernel+%llx", (unsigned long long)(pc - base));
        out += b;
        return true;
    };
    if (!add(arch::pc(uc))) return out;
    u64 at = arch::host_frame(uc), frame[2];
    for (int n = 0; n < 24 && at; ++n) {
        iovec to{frame, sizeof frame}, from{reinterpret_cast<void*>(at), sizeof frame};
        if (process_vm_readv(getpid(), &to, 1, &from, 1, 0) != static_cast<ssize_t>(sizeof frame) || !add(frame[1] - 1) || frame[0] <= at) break;
        at = frame[0];
    }
    return out;
}

static void dump_and_die(const char* what, siginfo_t* si, ucontext_t* uc) {
    logf("[crash] %s in %s code: addr=%llx pc=%llx lr=%llx sp=%llx", what,
         host_pc(arch::pc(uc)) ? "kernel" : "Windows", (unsigned long long)si->si_addr, (unsigned long long)arch::pc(uc),
         (unsigned long long)arch::link(uc), (unsigned long long)arch::sp(uc));
    if (std::string s = host_callers(uc); !s.empty()) logf("  in%s", s.c_str());
    arch::log_registers(uc);
    _exit(128 + si->si_signo);
}

void dump_state(ucontext_t* uc, u64 addr) {
    MemInfo mi;
    if (addr && AddressSpace::get().query(addr, mi))
        logf("  memory at %llx: base %llx alloc %llx size %llx state %x protect %x type %x",
             (unsigned long long)addr, (unsigned long long)mi.BaseAddress,
             (unsigned long long)mi.AllocationBase, (unsigned long long)mi.RegionSize, mi.State,
             mi.Protect, mi.Type);
    logf("  backtrace:%s", arch::callers(uc, 32).c_str());
    arch::log_registers(uc);
    if (g_verbose >= 2) arch::log_pointed_at(uc);
}

// A write to a page whose code Windows' translator has translated. It handles this exception, and the write is done again.
static void raise_code_written(ucontext_t* uc, u64 addr) {
    ExceptionRecord rec{};
    rec.ExceptionCode = 0xC0000006;  // STATUS_IN_PAGE_ERROR
    rec.ExceptionAddress = arch::pc(uc);
    rec.NumberParameters = 3;
    rec.ExceptionInformation[0] = 1;
    rec.ExceptionInformation[1] = addr;
    rec.ExceptionInformation[2] = 0xFFFFFFFFC0000723ull;  // STATUS_EXECUTABLE_MEMORY_WRITE, a signed number
    if (g_verbose >= 2) logf("[exception] translated code written at %llx, pc=%llx", (unsigned long long)addr, (unsigned long long)rec.ExceptionAddress);
    raise_exception(uc, rec);
}

void about_to_write(u64 addr, u64 len) {
    auto pages = AddressSpace::get().open_clean(addr, len);
    if (t_self) t_self->wrote_code.insert(t_self->wrote_code.end(), pages.begin(), pages.end());
}

// Of what the kernel wrote to for the program the translator hears afterwards, one page after the other.
static void tell_translator(ucontext_t* uc) {
    if (!t_self || t_self->wrote_code.empty()) return;
    const u64 page = t_self->wrote_code.back();
    t_self->wrote_code.pop_back();
    raise_code_written(uc, page);
}

StackGrowth grow_stack(u64 addr) {
    if (!t_self || !t_self->teb) return StackGrowth::None;
    auto& as = AddressSpace::get();
    const u64 page = align_down(addr, kPage);
    for (int wow = 0; wow <= int(g_wow); ++wow) {  // a 32-bit thread has two stacks
        const u64 teb = t_self->teb + (wow ? 0x2000 : 0);
        auto get = [&](u32 at, u32 at32) { return wow ? u64(*gp<u32>(teb + at32)) : *gp<u64>(teb + at); };
        const u64 base = get(0x08, 0x04), limit = get(0x10, 0x08);
        const u64 guaranteed = wow ? *gp<u32>(teb + 0xF78) : *gp<u32>(teb + 0x1748);  // SetThreadStackGuarantee
        MemInfo m;
        if (page >= limit || limit > base || !as.query(page, m)) continue;
        const u64 lowest = m.AllocationBase;  // the TEB's DeallocationStack is 0 in a fiber
        if (!as.query(limit, m) || m.AllocationBase != lowest || !as.clear_guard(page)) continue;
        auto commit = [&](u64 from, u64 to, u32 prot) {
            u64 size = to - from;
            return from >= to || nt_success(as.allocate(from, size, MEM_COMMIT, prot));
        };
        auto set_limit = [&](u64 v) { wow ? void(*gp<u32>(teb + 0x08) = u32(v)) : void(*gp<u64>(teb + 0x10) = v); };
        if (!commit(page + kPage, limit, PAGE_READWRITE)) return StackGrowth::None;  // guard pages that it jumped over
        const u64 guard = std::max<u64>(3 * kPage, align_up(guaranteed, kPage) + kPage), floor = lowest + kPage;
        if (page < floor + guard) {  // the rest is for the program to handle that
            commit(floor, page, PAGE_READWRITE);
            set_limit(std::min(floor, page));
            return StackGrowth::Overflow;
        }
        if (!commit(page - guard, page, PAGE_READWRITE | PAGE_GUARD)) return StackGrowth::None;
        set_limit(page);
        return StackGrowth::Done;
    }
    return StackGrowth::None;
}

static void on_sigsys(int, siginfo_t* si, void* ucv);

static void on_fault(int sig, siginfo_t* si, void* ucv) {
    ENTER_HOST();
    auto* uc = static_cast<ucontext_t*>(ucv);
    if (arch::replaced_call(uc, sig)) return on_sigsys(sig, si, ucv);
    u64 pc = arch::pc(uc);
    arch::Fault f{sig, si->si_code, reinterpret_cast<u64>(si->si_addr)};
    const u64 wants = sig == SIGSEGV ? arch::access_kind(uc, f) : 0;  // execute, write, read
    // Whether there is memory we know ourselves. si_code may be wrong: Android's Linux 5.10 says SEGV_MAPERR for every fault of a process
    // with several threads.
    const StackGrowth grown = sig == SIGSEGV ? grow_stack(f.addr) : StackGrowth::None;
    if (grown == StackGrowth::Done || (grown == StackGrowth::Overflow && host_pc(pc))) return;
    if (sig == SIGSEGV && wants == 1 && AddressSpace::get().clean(f.addr)) {
        if (host_pc(pc)) return about_to_write(f.addr, 1);
        if (t_self && t_self->writes_code) return AddressSpace::get().mark(f.addr, 1, false);
        leave_piece(uc);
        leave_detour(uc, true);
        return raise_code_written(uc, f.addr);
    }
    // The guard goes first: of several threads that come to such a page at once one gets the exception, and for the others it is open then.
    bool guarded = false;
    if (sig == SIGSEGV && grown == StackGrowth::None) {
        guarded = !arch::standing() && !host_pc(pc) && AddressSpace::get().clear_guard(f.addr);
        if (!guarded && AddressSpace::get().allowed_since(f.addr, wants == 1 ? PROT_WRITE : wants == 8 ? PROT_EXEC : PROT_READ)) return;
    }
    arch::resume_stand(f);
    if (sig == SIGSEGV && host_pc(pc) && arch::pass_over(uc, f.addr)) return;
    if (host_pc(pc) || !g_ntdll.KiUserExceptionDispatcher) dump_and_die(strsignal(sig), si, uc);
    leave_piece(uc);
    leave_detour(uc, true);
    pc = arch::pc(uc);
    if (arch::take_over(uc, f)) return tell_translator(uc);
    sig = f.sig;
    const int code = f.code;
    const u64 addr = f.addr;
    if (f.stood) guarded = sig == SIGSEGV && AddressSpace::get().clear_guard(addr);

    ExceptionRecord rec{};
    rec.ExceptionAddress = pc;
    switch (sig) {
        case SIGSEGV:
        case SIGBUS: {
            if (grown == StackGrowth::Overflow) {
                rec.ExceptionCode = st::STACK_OVERFLOW;
            } else if (guarded) {
                rec.ExceptionCode = st::GUARD_PAGE_VIOLATION;
            } else if (sig == SIGBUS && code == BUS_ADRALN) {
                rec.ExceptionCode = st::DATATYPE_MISALIGNMENT;
            } else {
                rec.ExceptionCode = st::ACCESS_VIOLATION;
            }
            const u64 kind = arch::access_kind(uc, f);  // execute, write, read
            rec.NumberParameters = 2;
            rec.ExceptionInformation[0] = kind;
            rec.ExceptionInformation[1] = addr;
            if (g_verbose >= 1)
                logf("[exception] %s (%s %llx) at pc=%llx",
                     rec.ExceptionCode == st::DATATYPE_MISALIGNMENT ? "unaligned" : "access violation",
                     kind == 1 ? "write" : kind == 8 ? "execute" : "read", (unsigned long long)addr, (unsigned long long)pc);
            if (g_verbose >= 1) {
                MemInfo m;
                if (kind != 8 && AddressSpace::get().query(addr & ~0xFFFull, m))
                    logf("[exception]   there: %s from %llx, %llx bytes, protection %x, of %llx", m.State == MEM_COMMIT ? "memory" : m.State == MEM_RESERVE ? "reserved" : "nothing",
                         (unsigned long long)m.BaseAddress, (unsigned long long)m.RegionSize, m.Protect, (unsigned long long)m.AllocationBase);
            }
            if (g_verbose >= 2) dump_state(uc, addr);
            break;
        }
        case SIGILL:
            rec.ExceptionCode = st::ILLEGAL_INSTRUCTION;
            break;
        case SIGFPE:
            rec.ExceptionCode = st::INTEGER_DIVIDE_BY_ZERO;
            break;
        case SIGTRAP: {
            if (debug_breakpoint(uc)) return;
            if (arch::trap(uc, f, rec)) return tell_translator(uc);
            break;
        }
    }
    raise_exception(uc, rec);
}

// ---- user-mode callbacks ------------------------------------------------------------------

struct Thread::Callout {
    sigjmp_buf back;
    std::vector<u8> out;
    NTSTATUS status = 0;
};

constexpr size_t kAltStack = 512 * 1024;  // enter_regs.S knows it, too

#if defined(__aarch64__)
// Linux before 4.7 has no SS_AUTODISARM, and does not let a handler change the stack that it runs on. All it looks at for
// that is the stack pointer, so this has it point elsewhere for the call: to where no stack ever is. Nothing is written
// there, as no signal can come meanwhile.
static int set_signal_stack_old(const stack_t& ss) {
    sigset_t all, before;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &before);
    register long x0 __asm__("x0") = reinterpret_cast<long>(&ss);
    register long x1 __asm__("x1") = 0;
    register long x8 __asm__("x8") = SYS_sigaltstack;
    register u64 nowhere __asm__("x9") = 16;
    __asm__ volatile("mov x10, sp\n mov sp, x9\n svc #0\n mov sp, x10"
                     : "+r"(x0) : "r"(x1), "r"(x8), "r"(nowhere) : "x10", "memory", "cc");
    const long r = x0;
    pthread_sigmask(SIG_SETMASK, &before, nullptr);
    if (r < 0) errno = static_cast<int>(-r);
    return r < 0 ? -1 : 0;
}
#else
static int set_signal_stack_old(const stack_t&) { return -1; }  // no such old Linux here
#endif

// Aligned to its size, so that code running on it finds where it begins.
static void* new_signal_stack() {
    void* p = mmap(nullptr, 2 * kAltStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    const u64 from = reinterpret_cast<u64>(p), at = align_up(from, kAltStack);
    if (at != from) munmap(p, at - from);
    munmap(reinterpret_cast<void*>(at + kAltStack), from + kAltStack - at);
    return reinterpret_cast<void*>(at);
}

static void set_signal_stack(void* p, u64 teb) {
    *static_cast<u64*>(p) = teb;  // for pn_signal
    static std::atomic<bool> old{pretend_old_linux()};
    stack_t ss{};
    ss.ss_sp = p;
    ss.ss_size = kAltStack;
    ss.ss_flags = SS_AUTODISARM;
    if (!old && sigaltstack(&ss, nullptr) == 0) return;
    if (!old && errno != EINVAL) fatal("sigaltstack: %s", strerror(errno));
    old = true;
    ss.ss_flags = 0;
    if (set_signal_stack_old(ss) != 0) fatal("sigaltstack: %s", strerror(errno));
}

NTSTATUS user_callback(Call& c, u32 api, const void* in, u32 len, std::vector<u8>* out) {
    Thread* th = c.th;
    if (!th || !g_ntdll.KiUserCallbackDispatcher) return st::NOT_SUPPORTED;
    size_t depth = th->callouts.size();
    if (depth >= 64) return st::STACK_OVERFLOW;
    // Signals land on the stack for the next depth while the callback runs. The handler
    // that is running now was entered with its stack disarmed (SS_AUTODISARM), which is
    // what lets us register another; its sigreturn brings its own back.
    while (th->callout_stacks.size() <= depth) {
        void* p = new_signal_stack();
        if (!p) return st::NO_MEMORY;
        th->callout_stacks.push_back(p);
    }
    arch::Start start;
    start.teb = th->teb;
    start.frame = arch::frame(c.uc);
    if (NTSTATUS s = arch::go_to_callback(start, c.sp(), api, in, len); !nt_success(s)) return s;

    Thread::Callout co;
    th->callouts.push_back(&co);
    u32 locked = win32k::user_unlock_all();  // user code runs without the user lock
    ucontext_t* call = th->in_call.exchange(nullptr);  // it is in its program for as long
    if (sigsetjmp(co.back, 1) == 0) {
        set_signal_stack(th->callout_stacks[depth], th->teb);
        arch::enter(start);
    }
    ENTER_HOST();
    th->in_call.store(call);
    win32k::user_relock(locked);
    th->callouts.pop_back();
    if (out) *out = std::move(co.out);
    return co.status;
}

u64 guest_call(Call& c, u64 fn, std::initializer_list<u64> args) {
    Thread* th = c.th;
    if (!th || !fn) return 0;
    size_t depth = th->callouts.size();
    if (depth >= 64) return 0;
    while (th->callout_stacks.size() <= depth) {
        void* p = new_signal_stack();
        if (!p) return 0;
        th->callout_stacks.push_back(p);
    }
    arch::Start start;
    start.teb = th->teb;
    start.frame = arch::frame(c.uc);
    arch::go_to_function(start, c.sp(), fn, args);
    Thread::Callout co;
    th->callouts.push_back(&co);
    u32 locked = win32k::user_unlock_all();  // user code runs without the user lock
    if (sigsetjmp(co.back, 1) == 0) {
        set_signal_stack(th->callout_stacks[depth], th->teb);
        arch::enter(start);
    }
    ENTER_HOST();
    win32k::user_relock(locked);
    th->callouts.pop_back();
    u64 r = 0;
    if (co.out.size() >= 8) std::memcpy(&r, co.out.data(), 8);
    return r;
}

NTSYS(NtCallbackReturn) {
    Thread* th = c.th;
    if (!th || th->callouts.empty()) return st::NO_CALLBACK_ACTIVE;
    Thread::Callout* co = th->callouts.back();
    u64 p = c.arg(0);
    u32 n = c.arg32(1);
    co->status = static_cast<NTSTATUS>(c.arg32(2));
    if (p && n && AddressSpace::get().readable(p, n)) co->out.assign(gp<u8>(p), gp<u8>(p) + n);
    siglongjmp(co->back, 1);
}

extern "C" char __executable_start;

// Where this thread is in the kernel's own code, as offsets for llvm-symbolizer. Sent by a
// thread that waits too long for a lock this one holds.
// Runs in a signal handler, on a thread that may hold any lock: it takes none and allocates nothing.
void log_own_stack(ucontext_t* uc) {
    char out[26 * 18];
    int n = 0;
    auto add = [&](u64 a) {
        a = (a & 0xFFFFFFFFFFull) - (reinterpret_cast<u64>(&__executable_start) & 0xFFFFFFFFFFull);
        n += std::snprintf(out + n, sizeof out - n, " %llx", static_cast<unsigned long long>(a));
    };
    add(arch::pc(uc));
    add(arch::link(uc));
    u64 fp = arch::frame(uc);
    for (int i = 0; i < 24 && fp && !(fp & 7); ++i) {
        u64 frame[2];
        iovec to{frame, sizeof frame}, from{reinterpret_cast<void*>(fp), sizeof frame};
        if (process_vm_readv(getpid(), &to, 1, &from, 1, 0) != static_cast<ssize_t>(sizeof frame)) break;
        add(frame[1]);
        if (frame[0] <= fp) break;
        fp = frame[0];
    }
    logf("[session] thread %d is at%s", gettid(), out);
}

// ---- the end of the process ---------------------------------------------------------------

static std::atomic<int> g_stop_seen{0};
static bool stopped() {
    u64 by = process().exiting.load(std::memory_order_relaxed);
    return by && t_self && t_self->tid != by;
}
[[noreturn]] static void park() {
    for (;;) pause();
}

void stop_other_threads() {
    u64 none = 0;
    if (!process().exiting.compare_exchange_strong(none, t_self->tid) && none != t_self->tid) park();
    int asked = 0;
    auto all = live_threads();
    for (auto& th : all)
        if (th.get() != t_self && !th->remote && syscall(SYS_tkill, static_cast<pid_t>(th->tid / 8), SIGUSR1) == 0) ++asked;
    for (int i = 0; i < 200 && g_stop_seen.load() < asked; ++i) usleep(500);
    for (auto& th : all) {
        if (th.get() == t_self || th->remote) continue;
        ke::thread_ended(th->tid);
        std::lock_guard lk(wait_mutex());
        th->exit_status = process().exit_status;
        th->exited = true;
        wake_waiters();
    }
}

// ---- threads that others suspend, look at and terminate --------------------------------------

// wait_mutex() held.
static void update_control(Thread& th) { th.control.store(th.suspend_count > 0 || th.ending || th.set_context ? 1 : 0); }

// ---- threads in x64 code ------------------------------------------------------------------
// While a thread is in translated code, only the translator knows its x64 registers. Windows' interface for this is in the
// thread's CHPEV2_CPUAREA_INFO (ntdll's public type information): who wants to stop such a thread writes 1 to its doorbell.
// The translator then goes on to an x64 instruction it can stop at, and asks the kernel with NtContinue to go on there.
static u32* doorbell(const Thread& th) {
    const u64 area = g_ec && th.teb ? *gp<u64>(th.teb + kTebChpeV2CpuAreaInfo) : 0;
    return area ? *gp<u32*>(area + 0x20) : nullptr;
}

// The thread is in translated code, or in the translator, where it may hold locks: not a place to stop it.
static bool translating(const Thread& th, const ucontext_t* uc) {
    if (!doorbell(th) || !ec_native(arch::pc(uc))) return false;
    auto ours = [](u64 at) { return at >= g_translator && at < g_translator_end; };
    const bool entering = arch::pc(uc) - g_ntdll.KiUserEmulationDispatcher < 0x40;
    return *gp<u8>(*gp<u64>(th.teb + kTebChpeV2CpuAreaInfo)) || entering || ours(arch::pc(uc)) || ours(arch::link(uc));
}

// This thread is about to run its program again at uc: what others asked for happens first.
static void obey(Thread* th, ucontext_t* uc) {
    {
        std::unique_lock lk(wait_mutex());
        if (g_ec && arch::pc(uc) == g_ntdll.KiUserEmulationDispatcher) {  // on its way there: still where it was
            Context ctx;
            std::memcpy(&ctx, gp<void>(arch::sp(uc)), sizeof ctx);
            context_to_uc(ctx, uc);
        }
        if (translating(*th, uc) && ++th->rings < (th->ending ? 80 : 500)) {  // who wants it to stop asks again soon
            __atomic_store_n(doorbell(*th), 1, __ATOMIC_SEQ_CST);
            return;
        }
        th->halted = uc;
        wait_cv().notify_all();
        while (th->suspend_count > 0 && !th->ending) wait_cv().wait(lk);
        th->halted = nullptr;
        if (th->set_context) {
            context_to_uc(*th->set_context, uc);
            arch::set_teb(uc, th->teb);
            th->set_context.reset();
        }
        if (u32* bell = doorbell(*th); bell && *bell) __atomic_store_n(bell, 0, __ATOMIC_SEQ_CST);
        th->rings = 0;
        update_control(*th);
    }
    if (th->ending) exit_current_thread(th->ending_status);
}

// Until the thread is where it cannot run its program any more. wait_mutex() held; false if it did not get there.
static bool stop_thread(Thread& th, std::unique_lock<std::mutex>& lk, int ms) {
    for (int i = 0; i < ms; ++i) {
        // A thread that is suspended from the start has not registered a context yet.
        const ucontext_t* call = th.in_call.load();
        if (th.exited || th.halted || (call && !translating(th, call)) || !th.started) return true;
        // Between two system calls: the signal finds it in its program, or misses and is sent again.
        syscall(SYS_tkill, static_cast<pid_t>(th.tid / 8), SIGUSR1);
        wait_cv().wait_for(lk, std::chrono::milliseconds(1));
    }
    return th.exited || th.halted || th.in_call.load();
}

NTSTATUS suspend_thread(Thread& th, u32& previous) {
    std::unique_lock lk(wait_mutex());
    if (th.exited || th.ending) return st::THREAD_IS_TERMINATING;
    previous = static_cast<u32>(th.suspend_count);
    if (th.suspend_count >= 127) return st::SUSPEND_COUNT_EXCEEDED;
    ++th.suspend_count;
    update_control(th);
    // The caller itself stops at the end of this call.
    if (&th != t_self && !stop_thread(th, lk, 1000)) PN_INFO("[thread] %llu does not stop", (unsigned long long)th.tid);
    return st::SUCCESS;
}

NTSTATUS resume_thread(Thread& th, u32& previous) {
    std::lock_guard lk(wait_mutex());
    previous = static_cast<u32>(th.suspend_count);
    if (th.suspend_count > 0 && --th.suspend_count == 0) {
        update_control(th);
        if (u32* bell = doorbell(th); bell && !th.halted) __atomic_store_n(bell, 0, __ATOMIC_SEQ_CST);  // it did not get there
        wake_waiters();
    }
    return st::SUCCESS;
}

static bool current_context(Thread& th, Context& out) {
    const ucontext_t* uc = th.halted ? th.halted : th.in_call.load();
    if (uc) context_from_uc(uc, out);
    else if (!th.started) out = th.first;
    else return false;
    if (th.set_context) arch::merge_context(*th.set_context, out);
#if defined(__aarch64__)
    out.X[18] = th.teb;
#endif
    return true;
}

// The registers of a thread that runs are what they were at some moment, as on Windows.
NTSTATUS thread_context(Thread& th, Context& out) {
    std::unique_lock lk(wait_mutex());
    if (th.exited) return st::THREAD_IS_TERMINATING;
    bool running = th.suspend_count == 0;
    if (running) ++th.suspend_count, update_control(th);
    bool ok = stop_thread(th, lk, 1000) && current_context(th, out);
    if (running && --th.suspend_count == 0) {
        update_control(th);
        if (u32* bell = doorbell(th); bell && !th.halted) __atomic_store_n(bell, 0, __ATOMIC_SEQ_CST);  // it did not get there
        wake_waiters();
    }
    return ok ? st::SUCCESS : st::UNSUCCESSFUL;
}

NTSTATUS set_thread_context(Thread& th, const Context& in) {
    Context now;
    if (NTSTATUS s = thread_context(th, now); !nt_success(s)) return s;
    std::lock_guard lk(wait_mutex());
    if (!th.set_context) {
        th.set_context = std::make_unique<Context>();
        std::memset(th.set_context.get(), 0, sizeof(Context));
        th.set_context->ContextFlags = CONTEXT_FULL;
        arch::merge_context(now, *th.set_context);
    }
    arch::merge_context(in, *th.set_context);
    update_control(th);
    return st::SUCCESS;
}

void terminate_thread(const std::shared_ptr<Thread>& th, u32 status) {
    std::unique_lock lk(wait_mutex());
    if (th->exited || th->ending) return;
    th->ending = true;
    th->ending_status = status;
    update_control(*th);
    wake_waiters();
    for (int i = 0; i < 100 && !th->exited; ++i) {
        if (!th->in_call.load()) syscall(SYS_tkill, static_cast<pid_t>(th->tid / 8), SIGUSR1);
        wait_cv().wait_for(lk, std::chrono::milliseconds(1));
    }
    if (th->exited) return;
    // It is in a system call that nothing ends. It stays there and never returns to its program.
    th->exit_status = status;
    th->exited = true;
    wake_waiters();
    lk.unlock();
    ke::thread_ended(th->tid);
}

// Where the test in install_seccomp() makes a system call; 0 once it was seen.
static volatile u64 g_probe;

static void on_sigsys(int, siginfo_t* si, void* ucv) {
    ENTER_HOST();
    auto* uc = static_cast<ucontext_t*>(ucv);
    if (g_probe && arch::pc(uc) == g_probe) {
        g_probe = 0;
        return;
    }
    if (t_self) t_self->in_call.store(uc);
    const auto service = arch::service_of_trap(uc);
    if (!service) dump_and_die("unexpected system call", si, uc);
    Call c{uc, t_self};
    dispatch_syscall(*service, c);
    if (stopped()) park();
    if (Thread* th = t_self) {
        // Whoever suspends it takes in_call for a sign that it will look here.
        th->in_call.store(nullptr);
        if (th->control.load()) obey(th, uc);
        tell_translator(uc);
        to_emulator(uc);
    }
}

static void on_stop(int, siginfo_t*, void* ucv) {
    ENTER_HOST();
    auto* uc = static_cast<ucontext_t*>(ucv);
    bool in_program = !host_pc(arch::pc(uc));
    if (process().exiting.load(std::memory_order_relaxed)) g_stop_seen.fetch_add(1);
    if (!in_program) return;
    leave_piece(uc);
    leave_detour(uc, false);
    if (stopped()) park();
    if (t_self && t_self->control.load()) obey(t_self, uc), to_emulator(uc);
}

// ---- seccomp ------------------------------------------------------------------------------

// Does the filter see calls with any number? The Android side of newer Huawei tablets answers those that it has none for with ENOSYS,
// before the filter, and Windows' own calls have whatever is in x8 (#471).
#if defined(__aarch64__)
static bool untrapped() {
    void* page = mmap(nullptr, kPage, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page == MAP_FAILED) return false;
    const u32 code[] = {0xAA0003E8, kSvc, 0xD65F03C0};  // mov x8, x0; svc #0; ret
    std::memcpy(page, code, sizeof code);
    bool missed = false;
    if (mprotect(page, kPage, PROT_READ | PROT_EXEC) == 0) {
        __builtin___clear_cache(static_cast<char*>(page), static_cast<char*>(page) + sizeof code);
        for (u64 number : {0x5000ull, 0x12345678ull, 0x20FB8DEA00ull}) {
            g_probe = reinterpret_cast<u64>(page) + 8;
            reinterpret_cast<u64 (*)(u64)>(page)(number);
            missed |= g_probe != 0;
        }
        g_probe = 0;
    }
    munmap(page, kPage);
    return missed;
}
#endif

static void install_seccomp() {
    FILE* f = std::fopen("/proc/self/maps", "re");
    if (!f) fatal("cannot read /proc/self/maps");
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {  // but x86's [vsyscall], at the very end of all addresses: nothing here calls it
        unsigned long long a, b;
        char perms[8] = {};
        if (std::sscanf(line, "%llx-%llx %7s", &a, &b, perms) == 3 && perms[2] == 'x' && !(a >> 63)) g_host_text.emplace_back(a, b);
    }
    std::fclose(f);

    // Split ranges so each lies within one 4 GiB window; BPF compares 32 bits at a time.
    std::vector<std::pair<u64, u64>> parts;
    for (auto [a, b] : g_host_text) {
        while (a < b) {
            u64 win_end = (a | 0xFFFFFFFFull) + 1;
            u64 e = std::min(b, win_end);
            parts.emplace_back(a, e);
            a = e;
        }
    }
    constexpr u32 kIpLo = offsetof(seccomp_data, instruction_pointer);
    constexpr u32 kIpHi = kIpLo + 4;
    std::vector<sock_filter> prog;
    prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch)));
    prog.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, arch::kAudit, 1, 0));
    prog.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS));
    prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kIpHi));
    for (auto [a, e] : parts) {
        u32 hi = static_cast<u32>(a >> 32);
        u32 lo = static_cast<u32>(a);
        u32 last = static_cast<u32>(e - 1);
        prog.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, hi, 0, 5));
        prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kIpLo));
        prog.push_back(BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, lo, 0, 2));
        prog.push_back(BPF_JUMP(BPF_JMP | BPF_JGT | BPF_K, last, 1, 0));
        prog.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
        prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kIpHi));
    }
    prog.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP));

    sock_fprog fp{static_cast<unsigned short>(prog.size()), prog.data()};
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) fatal("PR_SET_NO_NEW_PRIVS failed");
    if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &fp) != 0) fatal("seccomp filter rejected: %s", strerror(errno));
    PN_INFO("[trap] seccomp active: %zu host code ranges pass, every other svc traps", g_host_text.size());
#if defined(__aarch64__)
    g_untrapped = untrapped();
    if (g_untrapped) PN_INFO("[trap] this Linux does not pass every svc to the filter: Windows' DLLs get another instruction");
    if (std::getenv("POCKETNT_UNTRAPPED")) g_untrapped = true;  // for tests
#endif
}

// Without the handler the question where a thread is would end its process.
void trap_report_init() {
    arch::on_signal(SIGUSR2, [](int, siginfo_t*, void* uc) {
        int e = errno;
        log_own_stack(static_cast<ucontext_t*>(uc));
        errno = e;
    }, SA_ONSTACK | SA_NODEFER | SA_RESTART);
}

void trap_init() {
    constexpr int kFlags = SA_ONSTACK | SA_NODEFER;
    arch::on_signal(SIGSYS, on_sigsys, kFlags);
    trap_report_init();
    arch::on_signal(SIGUSR1, on_stop, kFlags | SA_RESTART);
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE}) arch::on_signal(s, on_fault, kFlags);
    install_seccomp();
}

void trap_thread_init(Thread* th) {
    void* p = new_signal_stack();
    if (!p) fatal("no memory for a signal stack");
    set_signal_stack(p, th->teb);
    th->altstack = p;
    sigset_t all;
    sigemptyset(&all);
    pthread_sigmask(SIG_SETMASK, &all, nullptr);
}

void block_signals() {
    sigset_t most;
    sigfillset(&most);
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE, SIGABRT}) sigdelset(&most, s);
    pthread_sigmask(SIG_SETMASK, &most, nullptr);
}

// ---- threads -----------------------------------------------------------------------------

static std::mutex g_threads_mu;
static std::unordered_map<u64, std::weak_ptr<Thread>> g_threads;

void register_thread(const std::shared_ptr<Thread>& th) {
    std::lock_guard lk(g_threads_mu);
    g_threads[th->tid] = th;
}

void unregister_thread(Thread* th) {
    std::lock_guard lk(g_threads_mu);
    g_threads.erase(th->tid);
}

std::shared_ptr<Thread> find_thread(u64 tid) {
    std::lock_guard lk(g_threads_mu);
    auto it = g_threads.find(tid);
    return it == g_threads.end() ? nullptr : it->second.lock();
}

std::vector<std::shared_ptr<Thread>> live_threads() {
    std::vector<std::shared_ptr<Thread>> out;
    {
        std::lock_guard lk(g_threads_mu);
        for (auto& [tid, w] : g_threads)
            if (auto t = w.lock()) out.push_back(std::move(t));
    }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a->tid < b->tid; });
    return out;
}

size_t live_thread_count() {
    std::lock_guard lk(g_threads_mu);
    return g_threads.size();
}

u64 next_client_id() {
    static std::atomic<u64> next{0x100};
    return next.fetch_add(4);
}

[[noreturn]] void run_initial_thread(Thread* th, const Context& ctx) {
    t_self = th;
    trap_thread_init(th);
    // The thread starts in LdrInitializeThunk with a CONTEXT on its stack that NtContinue
    // later resumes at RtlUserThreadStart.
    arch::own_teb(th->teb);
    arch::Start start;
    start.teb = th->teb;
    arch::go_to_initial(start, ctx);
    if (sigsetjmp(th->exit_jmp, 1) == 0) arch::enter(start);
    // NtTerminateThread jumped back here.
    arch::leave_teb(th->teb);
    if (th->win32) win32k::thread_gone(static_cast<u32>(th->tid));
    power_thread_gone(*th);
    unregister_thread(th);
    ke::thread_ended(th->tid);
    {
        std::lock_guard lk(wait_mutex());
        th->exited = true;
        wake_waiters();
    }
    // Linux shows a process whose main thread has ended as dead, though the rest of it lives on:
    // that thread stays, asleep.
    bool main_thread = gettid() == getpid();
    if (main_thread) {
        sigset_t all;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, nullptr);
    }
    stack_t ss{};
    ss.ss_flags = SS_DISABLE;
    sigaltstack(&ss, nullptr);
    munmap(th->altstack, kAltStack);
    for (void* s : th->callout_stacks) munmap(s, kAltStack);
    u64 b = th->stack_alloc, z = 0;
    if (b) AddressSpace::get().free(b, z, MEM_RELEASE);
    if (g_ec) {  // what the translator had for it, its stack too
        u64 area;
        {
            std::lock_guard lk(wait_mutex());  // for who looks for the doorbell
            area = std::exchange(*gp<u64>(th->teb + kTebChpeV2CpuAreaInfo), 0);
        }
        if (area) AddressSpace::get().free(area, z = 0, MEM_RELEASE);
    }
    while (main_thread) pause();
    pthread_exit(nullptr);
}

void exit_current_thread(u32 status) {
    Thread* th = t_self;
    if (!th) exit_process(status);
    th->exit_status = status;
    siglongjmp(th->exit_jmp, 1);
}

void exit_process(u32 status) {
    if (t_self) stop_other_threads();
    {
        std::lock_guard lk(wait_mutex());
        process().exit_status = status;
        wake_waiters();
    }
    PN_INFO("[process] exit status 0x%x", status);
    win32k::leaving();
    win32k::process_gone(static_cast<u32>(getpid()) * 8);
    release_files();
    ke::detach(status);
    console_shutdown();
    child_report_exit(status);
    win32k::last_thread();
    _exit(static_cast<int>(status & 0xFF ? status & 0xFF : (status ? 1 : 0)));
}

namespace {
struct StartInfo {
    std::shared_ptr<Thread> th;
    Context ctx;
    sem_t started;
    bool suspended;
};
}  // namespace

static void* host_thread_main(void* p) {
    auto* si = static_cast<StartInfo*>(p);
    std::shared_ptr<Thread> th = si->th;
    Context ctx = si->ctx;
    bool suspended = si->suspended;
    // Thread ids come from the host thread id, so they are unique across processes.
    th->tid = static_cast<u64>(gettid()) * 8 + 4;
    *gp<u64>(th->teb + 0x48) = th->tid;   // ClientId.UniqueThread
    *gp<u64>(th->teb + 0x7E0) = th->tid;  // RealClientId.UniqueThread
    if (g_wow) for (u32 at : {0x24, 0x6B8}) *gp<u32>(th->teb + kWowTeb + at) = static_cast<u32>(th->tid);  // the same two
    register_thread(th);
    sem_post(&si->started);
    if (suspended) {
        std::unique_lock lk(wait_mutex());
        wait_cv().wait(lk, [&] { return th->suspend_count == 0 || th->exited || th->ending; });
    }
    {
        std::lock_guard lk(wait_mutex());
        if (th->set_context) arch::merge_context(*th->set_context, ctx), th->set_context.reset();
        th->started = true;
        update_control(*th);
    }
    run_initial_thread(th.get(), ctx);
}

NTSTATUS create_thread(u64 start, u64 param, bool suspended, u64 reserve, u64 commit, std::shared_ptr<Thread>& out) {
    auto th = std::make_shared<Thread>();
    th->start = start;
    th->param = param;
    th->suspend_count = suspended ? 1 : 0;
    NTSTATUS s = setup_thread_memory(th.get(), reserve, commit);
    if (!nt_success(s)) return s;
    StartInfo si;
    si.th = th;
    update_control(*th);
    arch::first_context(si.ctx, g_ntdll.RtlUserThreadStart, start, param, th->stack_base, th->teb);
    si.suspended = suspended;
    th->first = si.ctx;
    th->started = false;
    sem_init(&si.started, 0, 0);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    pthread_t t;
    int rc = pthread_create(&t, &attr, host_thread_main, &si);
    pthread_attr_destroy(&attr);
    if (rc != 0) return st::INSUFFICIENT_RESOURCES;
    sem_wait(&si.started);
    sem_destroy(&si.started);
    out = th;
    return st::SUCCESS;
}

}  // namespace pn
