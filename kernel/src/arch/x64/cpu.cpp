// x86-64: see arch/cpu.hpp. The layouts are those of the public winnt.h, and what ntdll's entry points are seen to read.
#include "../cpu.hpp"

#include <asm/prctl.h>
#include <asm/ldt.h>
#include <signal.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include "../../debug.hpp"
#include "../../image.hpp"
#include "../../log.hpp"
#include "../../oldcpu.hpp"
#include "../../syscall.hpp"
#include "../../thread.hpp"
#include "../../vm.hpp"
#include "../syscall_stubs.hpp"

extern "C" {
[[noreturn]] void pn_enter(const pn::arch::Start* s);
void pn_signal(int, siginfo_t*, void*);
// For enter_regs.S.
void (*pn_handlers[65])(int, siginfo_t*, void*);
unsigned char pn_fs_mode = 0;  // 0: no 32-bit code here
}

namespace pn {

// ---- register state -------------------------------------------------------------------

namespace {
constexpr u64 kFlags = 0x240DD5;           // what a program may change: the results, direction, trap, alignment, id
constexpr size_t kFxsave = 416;            // of the 512 bytes; Linux keeps notes of its own in the rest
constexpr int kGregs[] = {REG_RAX, REG_RCX, REG_RDX, REG_RBX, REG_RSP, REG_RBP, REG_RSI, REG_RDI,
                          REG_R8,  REG_R9,  REG_R10, REG_R11, REG_R12, REG_R13, REG_R14, REG_R15};  // as CONTEXT has them
constexpr int kRsp = 4;                    // of these: belongs to CONTEXT_CONTROL
constexpr u16 kCs64 = 0x33, kCs32 = 0x23;  // Linux has the same selectors as Windows
u64& greg(ucontext_t* uc, int r) { return reinterpret_cast<u64&>(uc->uc_mcontext.gregs[r]); }
u16 cs_of(const ucontext_t* uc) { return static_cast<u16>(uc->uc_mcontext.gregs[REG_CSGSFS]); }
void set_cs(ucontext_t* uc, u16 cs) { greg(uc, REG_CSGSFS) = (greg(uc, REG_CSGSFS) & ~0xFFFFull) | cs; }
}  // namespace
static_assert(offsetof(arch::Start, sp) == 64 && offsetof(arch::Start, pc) == 72 && offsetof(arch::Start, frame) == 80);

void context_from_uc(const ucontext_t* ucc, Context& c) {
    auto* uc = const_cast<ucontext_t*>(ucc);
    std::memset(&c, 0, sizeof c);
    c.ContextFlags = CONTEXT_FULL | CONTEXT_SEGMENTS;
    for (int i = 0; i < 16; ++i) (&c.Rax)[i] = greg(uc, kGregs[i]);
    c.Rip = greg(uc, REG_RIP);
    c.EFlags = static_cast<u32>(greg(uc, REG_EFL));
    c.SegCs = cs_of(uc), c.SegSs = c.SegDs = c.SegEs = c.SegGs = 0x2B, c.SegFs = 0x53;
    c.MxCsr = 0x1F80;
    if (auto* f = uc->uc_mcontext.fpregs) {
        std::memcpy(c.FltSave, f, kFxsave);
        c.MxCsr = f->mxcsr;
    }
}

void context_to_uc(const Context& c, ucontext_t* uc) {
    const u32 fl = c.ContextFlags;
    if ((fl & CONTEXT_INTEGER) == CONTEXT_INTEGER)
        for (int i = 0; i < 16; ++i)
            if (i != kRsp) greg(uc, kGregs[i]) = (&c.Rax)[i];
    if ((fl & CONTEXT_CONTROL) == CONTEXT_CONTROL) {
        greg(uc, REG_RSP) = c.Rsp;
        greg(uc, REG_RIP) = c.Rip;
        greg(uc, REG_EFL) = (greg(uc, REG_EFL) & ~kFlags) | (c.EFlags & kFlags);
        if (g_wow) set_cs(uc, (c.SegCs | 3) == kCs32 ? kCs32 : kCs64);
    }
    if ((fl & CONTEXT_FLOATING_POINT) == CONTEXT_FLOATING_POINT)
        if (auto* f = uc->uc_mcontext.fpregs) {
            std::memcpy(static_cast<void*>(f), c.FltSave, kFxsave);
            f->mxcsr = c.MxCsr & 0xFFFF;  // with one of the other bits set Linux would end the process
        }
}

// Only ARM64 processors come without instructions Windows needs, and the tracing in debug.cpp knows only their code.
bool old_cpu() { return false; }
bool no_atomics() { return false; }
std::vector<u32> replace_atomics(u8*, u32, const std::vector<std::pair<u32, u32>>&, const std::vector<u32>&, u32) { return {}; }
void pieces_mapped(u64, u64) {}
void pieces_unmapped(u64) {}
void leave_piece(ucontext_t*) {}
void leave_detour(ucontext_t*, bool) {}
void room_for_detours(u64, u64) {}
unsigned long processor_features() { return 0; }
void take_atomics_away(void*, size_t) {}
void debug_image_mapped(const std::string&, u64) {}
bool debug_breakpoint(ucontext_t*) { return false; }

namespace arch {

void merge_context(const Context& from, Context& to) {
    const u32 fl = from.ContextFlags;
    if ((fl & CONTEXT_INTEGER) == CONTEXT_INTEGER)
        for (int i = 0; i < 16; ++i)
            if (i != kRsp) (&to.Rax)[i] = (&from.Rax)[i];
    if ((fl & CONTEXT_CONTROL) == CONTEXT_CONTROL) to.Rsp = from.Rsp, to.Rip = from.Rip, to.EFlags = from.EFlags, to.SegCs = from.SegCs;
    if ((fl & CONTEXT_FLOATING_POINT) == CONTEXT_FLOATING_POINT) {
        std::memcpy(to.FltSave, from.FltSave, sizeof to.FltSave);
        to.MxCsr = from.MxCsr;
    }
}

std::optional<u32> service_of_stub(u64 va) {
    u8 stub[24];
    std::memcpy(stub, gp<void>(va), sizeof stub);
    if (stub[6] == 1) stub[6] = 0;  // hide_service was here
    return x64_service(stub, sizeof stub);
}

// Linux 6.11 has uretprobe as 335 and 6.18 uprobe as 336. Newer kernels, and those that got the change later, let these two past
// every seccomp filter: the first ends in SIGILL, the second fails, and we never hear of it. lsass.exe calls the first when it
// starts, by way of bcd.dll. With a higher bit set the number is nothing to Linux, and
// service_of_trap does not look at that bit. The page is this process's own copy.
// A tracer sees system calls even before the filters. proot, with which some platforms run images, takes the number of
// NtProtectVirtualMemory for chdir, finds no path at its first argument, and puts an error where the number was. So under a
// tracer no service has a number that Linux knows.
void hide_service(u64 va, u32 number) {
    static const bool traced = [] {
        bool is = false;
        if (FILE* f = std::fopen("/proc/self/status", "re")) {
            char line[256];
            int by = 0;
            while (std::fgets(line, sizeof line, f))
                if (std::sscanf(line, "TracerPid: %d", &by) == 1) is = by != 0;
            std::fclose(f);
        }
        if (is) PN_INFO("[syscall] somebody traces this process: Linux does not get to see Windows' numbers");
        return is;
    }();
    if (number != 335 && number != 336 && !(traced && number < 0x1000)) return;
    const u64 from = align_down(va, kPage), size = align_up(va + 8, kPage) - from;
    if (mprotect(gp<void>(from), size, PROT_READ | PROT_WRITE) != 0) fatal("ntdll cannot be changed: %s", strerror(errno));
    gp<u8>(va)[6] |= 1;  // mov eax, 1014Fh for 14Fh
    if (mprotect(gp<void>(from), size, PROT_READ | PROT_EXEC) != 0) fatal("ntdll cannot be run: %s", strerror(errno));
}

std::optional<u32> service_of_trap(const ucontext_t* uc) {
    const u8* at = gp<u8>(pc(uc) - 2);
    if (at[0] != 0x0F || at[1] != 0x05) return {};
    return static_cast<u32>(uc->uc_mcontext.gregs[REG_RAX]) & 0xFFFF;
}

// ---- 32-bit programs ------------------------------------------------------------------------
// The processor runs their code itself. wow64cpu.dll jumps there and back between two code segments that Linux has, too, with the
// same selectors. In that code FS leads to the 32-bit TEB, but Linux' libraries have their own thread's data there, and signals
// leave FS alone. So in such a process FS is the program's from when a thread enters Windows code, in its 64-bit parts too, which
// do not use it. The first thing after a signal is to take it back, the last to return it (enter_regs.S). Each thread has a
// descriptor of its own in the LDT; where Linux allows none, the register's base is set without one, which only fails code that
// loads FS itself.
namespace {
constexpr u8 kFsUsed = 1, kFsBase = 2, kFsNoLdt = 4;  // pn_fs_mode; kFsBase: the processor lets programs set the base
// What enter_regs.S takes from the thread's memory, behind the 32-bit TEB.
constexpr u32 kFsTeb = 0x3FE0, kFsSelector = 0x3FE8, kFsHost = 0x3FF0;
constexpr u32 kFsLost = 0x3FF8;  // a byte: the program had loaded FS or GS with something else, and the signal put it right
thread_local u64 t_teb = 0;
std::mutex g_ldt_mu;
std::vector<bool> g_ldt;

bool set_descriptor(u32 entry, u64 base) {
    user_desc d{};
    d.entry_number = entry;
    if (base) d.base_addr = static_cast<u32>(base), d.limit = 0xFFFFF, d.seg_32bit = 1, d.limit_in_pages = 1, d.useable = 1;
    else d.read_exec_only = 1, d.seg_not_present = 1;  // which frees it
    return syscall(SYS_modify_ldt, 0x11, &d, sizeof d) == 0;
}
}  // namespace

// GS is Windows' on x64 and nobody's on Linux, whose libraries use FS. It stays through signals.
void own_teb(u64 teb) {
    if (syscall(SYS_arch_prctl, ARCH_SET_GS, teb) != 0) fatal("cannot set the TEB");
    if (!g_wow) return;
    t_teb = teb;
    asm("movq %%fs:0, %0" : "=r"(*gp<u64>(teb + kFsHost)));
    *gp<u64>(teb + kFsTeb) = teb + kWowTeb;
    std::lock_guard lk(g_ldt_mu);
    if (!pn_fs_mode) {
        const u8 base = getauxval(AT_HWCAP2) & 2 /* HWCAP2_FSGSBASE */ ? kFsBase : 0;
        const char* v = std::getenv("POCKETNT_FS");  // for tests: "ldt" as with an old Linux, "base" as without LDTs
        const bool ldt = !(v && !std::strcmp(v, "base")) && set_descriptor(0, teb + kWowTeb);
        if (!ldt && !base) fatal("this Linux has no way to run 32-bit programs: %s", strerror(errno));
        pn_fs_mode = kFsUsed | (ldt ? 0 : kFsNoLdt) | (ldt && v && !std::strcmp(v, "ldt") ? 0 : base);
        PN_INFO("[wow] FS: mode %u", pn_fs_mode);
    }
    if (pn_fs_mode & kFsNoLdt) {
        *gp<u32>(teb + kFsSelector) = 0x2B;
        return;
    }
    const u32 n = static_cast<u32>(std::find(g_ldt.begin(), g_ldt.end(), false) - g_ldt.begin());
    if (n == g_ldt.size()) g_ldt.push_back(true);
    g_ldt[n] = true;
    if (n >= 8192 || !set_descriptor(n, teb + kWowTeb)) fatal("no descriptor for a 32-bit thread: %s", strerror(errno));
    *gp<u32>(teb + kFsSelector) = n << 3 | 7;
}

void leave_teb(u64 teb) {
    if (!g_wow) return;
    syscall(SYS_arch_prctl, ARCH_SET_FS, *gp<u64>(teb + kFsHost));  // for good: this also drops the selector
    if (pn_fs_mode & kFsNoLdt) return;
    const u32 n = *gp<u32>(teb + kFsSelector) >> 3;
    std::lock_guard lk(g_ldt_mu);
    set_descriptor(n, 0);
    g_ldt[n] = false;
}

void on_signal(int sig, void (*handler)(int, siginfo_t*, void*), int flags) {
    pn_handlers[sig] = handler;
    struct sigaction sa{};
    sa.sa_flags = SA_SIGINFO | flags;
    sigemptyset(&sa.sa_mask);
    sa.sa_sigaction = pn_signal;
    sigaction(sig, &sa, nullptr);
}

namespace {
// WOW64_CONTEXT. Of the x87 unit it has two versions, as FSAVE and as FXSAVE write it.
struct X86Context {
    u32 ContextFlags, Dr[6];
    u32 Control, Status, Tag, ErrorOffset, ErrorSelector, DataOffset, DataSelector;
    u8 Registers[80];
    u32 Cr0NpxState;
    u32 SegGs, SegFs, SegEs, SegDs;
    u32 Edi, Esi, Ebx, Edx, Ecx, Eax;
    u32 Ebp, Eip, SegCs, EFlags, Esp, SegSs;
    u8 Fxsave[512];
};
static_assert(offsetof(X86Context, Control) == 0x1C && offsetof(X86Context, SegGs) == 0x8C && offsetof(X86Context, Edi) == 0x9C);
static_assert(offsetof(X86Context, Ebp) == 0xB4 && offsetof(X86Context, Fxsave) == 0xCC && sizeof(X86Context) == 0x2CC);

// Two bits a register: 3 is an empty one, and the others only say what is in them, which the processor finds out itself.
u32 wide_tag(u8 used) {
    u32 t = 0;
    for (int i = 0; i < 8; ++i) t |= (used >> i & 1 ? 0u : 3u) << (2 * i);
    return t;
}
}  // namespace

bool to_x86(const Context& c, u8* at) {
    if (c.SegCs != kCs32) return false;
    X86Context x;
    std::memcpy(&x, at, sizeof x);
    x.Edi = u32(c.Rdi), x.Esi = u32(c.Rsi), x.Ebx = u32(c.Rbx), x.Edx = u32(c.Rdx), x.Ecx = u32(c.Rcx), x.Eax = u32(c.Rax);
    x.Ebp = u32(c.Rbp), x.Eip = u32(c.Rip), x.SegCs = kCs32, x.EFlags = c.EFlags, x.Esp = u32(c.Rsp), x.SegSs = 0x2B;
    x.SegGs = x.SegEs = x.SegDs = 0x2B, x.SegFs = 0x53;
    std::memcpy(x.Fxsave, c.FltSave, kFxsave);
    const u8* f = c.FltSave;
    auto half = [&](int o) { u16 v; std::memcpy(&v, f + o, 2); return v; };
    x.Control = 0xFFFF0000 | half(0), x.Status = 0xFFFF0000 | half(2), x.Tag = 0xFFFF0000 | wide_tag(f[4]);
    std::memcpy(&x.ErrorOffset, f + 8, 4), std::memcpy(&x.DataOffset, f + 16, 4);
    for (int i = 0; i < 8; ++i) std::memcpy(x.Registers + 10 * i, f + 32 + 16 * i, 10);
    std::memcpy(at, &x, sizeof x);
    return true;
}

bool from_x86(const u8* at, Context& c) {
    if (c.SegCs != kCs32) return false;
    X86Context x;
    std::memcpy(&x, at, sizeof x);
    c.ContextFlags = CONTEXT_FULL;  // `c` has the rest as it is
    if (x.ContextFlags & 1) c.Rbp = x.Ebp, c.Rip = x.Eip, c.EFlags = x.EFlags, c.Rsp = x.Esp;
    if (x.ContextFlags & 2) c.Rdi = x.Edi, c.Rsi = x.Esi, c.Rbx = x.Ebx, c.Rdx = x.Edx, c.Rcx = x.Ecx, c.Rax = x.Eax;
    if (x.ContextFlags & 0x20) {
        std::memcpy(c.FltSave, x.Fxsave, kFxsave);
        std::memcpy(&c.MxCsr, x.Fxsave + 24, 4);
    }
    if (x.ContextFlags & 8) {
        std::memcpy(c.FltSave, &x.Control, 2), std::memcpy(c.FltSave + 2, &x.Status, 2);
        u8 used = 0;
        for (int i = 0; i < 8; ++i) used |= ((x.Tag >> (2 * i) & 3) != 3) << i;
        c.FltSave[4] = used;
        for (int i = 0; i < 8; ++i) std::memcpy(c.FltSave + 32 + 16 * i, x.Registers + 10 * i, 10);
    }
    return true;
}

void enter(const Start& s) { pn_enter(&s); }

void first_context(Context& c, u64 pc, u64 a, u64 b, u64 stack_top, u64) {
    std::memset(&c, 0, sizeof c);
    c.ContextFlags = CONTEXT_FULL | CONTEXT_SEGMENTS;
    c.Rip = pc;
    c.Rcx = a;
    c.Rdx = b;
    c.Rsp = align_down(stack_top, 16) - 0x28;  // as after a call, with room for its four arguments
    c.EFlags = 0x202;
    c.SegCs = 0x33, c.SegSs = c.SegDs = c.SegEs = c.SegGs = 0x2B, c.SegFs = 0x53;
    c.MxCsr = 0x1F80;
    const u16 control = 0x27F;
    const u32 mxcsr = 0x1F80, mask = 0xFFFF;
    std::memcpy(c.FltSave, &control, 2);
    std::memcpy(c.FltSave + 24, &mxcsr, 4);
    std::memcpy(c.FltSave + 28, &mask, 4);
}

// ---- what ntdll finds on the stack ----------------------------------------------------------

namespace {
struct MachineFrame {  // as the processor pushes it: how the unwinder gets to where it was
    u64 Rip, Cs, EFlags, Rsp, Ss;
};
MachineFrame frame_of(const Context& c) { return {c.Rip, c.SegCs, c.EFlags, c.Rsp, 0x2B}; }

struct Chunk {
    i32 Offset;
    u32 Length;
};
struct ExceptionStack {
    Context context;
    Chunk all, legacy, xstate, shadow;  // CONTEXT_EX, whose offsets count from itself
    ExceptionRecord record;
    u64 pad;
    MachineFrame frame;
    u64 pad1;
};
static_assert(offsetof(ExceptionStack, all) == 0x4D0);
static_assert(offsetof(ExceptionStack, record) == 0x4F0);
static_assert(offsetof(ExceptionStack, frame) == 0x590);
static_assert(sizeof(ExceptionStack) % 16 == 0);

struct ApcStack {
    Context context;
    MachineFrame frame;
    u64 pad;
};
static_assert(offsetof(ApcStack, frame) == 0x4D0 && sizeof(ApcStack) % 16 == 0);

struct CallbackStack {
    u64 home[4];
    u64 input;
    u32 length, api;
    MachineFrame frame;
    u64 pad;
};
static_assert(offsetof(CallbackStack, input) == 0x20 && offsetof(CallbackStack, frame) == 0x30);
static_assert(sizeof(CallbackStack) % 16 == 0);
}  // namespace

bool put_exception(ucontext_t* uc, const ExceptionRecord& rec) {
    ExceptionStack s{};
    context_from_uc(uc, s.context);
    u64 below = s.context.Rsp;
    s.record = rec;
    if (cs_of(uc) == kCs32) {
        // ntdll and wow64.dll handle it on the 64-bit stack: wow64cpu.dll left its place in the first slot (WOW64_TLS_STACKPTR64).
        // Two exceptions have numbers of their own until wow64.dll has seen them.
        if (const u64 left = *gp<u64>(t_self->teb + 0x1480); left > t_self->stack_alloc && left <= t_self->stack_base + 0x1000) below = left;
        if (rec.ExceptionCode == st::BREAKPOINT) s.record.ExceptionCode = 0x4000001F;    // STATUS_WX86_BREAKPOINT
        if (rec.ExceptionCode == 0x80000004) s.record.ExceptionCode = 0x4000001E;        // STATUS_WX86_SINGLE_STEP
    }
    const u64 at = align_down(below - sizeof s, 16);
    if (!AddressSpace::get().writable(at, sizeof s)) return false;
    const i32 back = -static_cast<i32>(sizeof(Context));
    s.legacy = {back, sizeof(Context)};
    s.all = {back, sizeof(Context) + 4 * sizeof(Chunk)};
    s.xstate = {4 * sizeof(Chunk), 0};
    s.frame = frame_of(s.context);
    std::memcpy(gp<void>(at), &s, sizeof s);
    greg(uc, REG_RSP) = at;
    greg(uc, REG_RIP) = g_ntdll.KiUserExceptionDispatcher;
    greg(uc, REG_EFL) &= ~0x500ull;  // neither trap nor direction
    set_cs(uc, kCs64);
    return true;
}

void put_apc(ucontext_t* uc, const Apc& apc, u32 status) {
    ApcStack s{};
    context_from_uc(uc, s.context);
    s.context.Rax = status;
    s.context.PHome[0] = apc.arg1;
    s.context.PHome[1] = apc.arg2;
    s.context.PHome[2] = apc.arg3;
    s.context.PHome[3] = apc.routine;
    s.frame = frame_of(s.context);
    const u64 at = align_down(s.context.Rsp - sizeof s, 16);
    std::memcpy(gp<void>(at), &s, sizeof s);
    greg(uc, REG_RSP) = at;
    greg(uc, REG_RIP) = g_ntdll.KiUserApcDispatcher;
}

void go_to_initial(Start& s, const Context& ctx) {
    const u64 at = align_down(ctx.Rsp - sizeof(Context), 16);
    std::memcpy(gp<void>(at), &ctx, sizeof(Context));
    s.arg[0] = at;
    s.arg[1] = g_ntdll.base;  // LdrInitializeThunk(Context, NtdllBase)
    s.sp = at - 0x28;
    *gp<u64>(s.sp) = 0;       // it never returns
    s.pc = g_ntdll.LdrInitializeThunk;
}

NTSTATUS go_to_callback(Start& s, u64 below, u32 api, const void* in, u32 len) {
    const u64 at = align_down(below - 0x100 - sizeof(CallbackStack) - align_up(len, 16), 16);
    if (!AddressSpace::get().writable(at, sizeof(CallbackStack) + len)) return st::STACK_OVERFLOW;
    CallbackStack k{};
    k.input = at + sizeof k;
    k.length = len;
    k.api = api;
    k.frame = {0, 0x33, 0x202, below, 0x2B};
    std::memcpy(gp<void>(at), &k, sizeof k);
    if (len) std::memcpy(gp<void>(k.input), in, len);
    s.sp = at;
    s.pc = g_ntdll.KiUserCallbackDispatcher;
    return st::SUCCESS;
}

// The return address of a guest_call: hands rax back through NtCallbackReturn.
static u64 guest_return_stub() {
    static u64 stub = [] {
        u8 code[] = {0x48, 0x83, 0xEC, 0x38,              // sub rsp, 38h
                     0x48, 0x89, 0x44, 0x24, 0x28,        // mov [rsp+28h], rax
                     0x4C, 0x8D, 0x54, 0x24, 0x28,        // lea r10, [rsp+28h]
                     0xBA, 0x08, 0x00, 0x00, 0x00,        // mov edx, 8
                     0x45, 0x31, 0xC0,                    // xor r8d, r8d
                     0xB8, 0x00, 0x00, 0x00, 0x00,        // mov eax, NtCallbackReturn
                     0x0F, 0x05, 0xCC};                   // syscall; int3
        // Not read from ntdll: programs put hooks there. With a higher bit set, as hide_service does it.
        const u32 number = syscall_number("NtCallbackReturn") | 0x10000;
        std::memcpy(code + 23, &number, 4);
        u64 base = 0, size = kPage;
        auto& as = AddressSpace::get();
        if (!nt_success(as.allocate(base, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)))
            fatal("no memory for the guest call stub");
        std::memcpy(gp<void>(base), code, sizeof code);
        u32 old = 0;
        as.protect(base, size, PAGE_EXECUTE_READ, old);
        return base;
    }();
    return stub;
}

void go_to_function(Start& s, u64 below, u64 fn, std::initializer_list<u64> args) {
    u64 at = align_down(below - 0x100, 16) - 8;  // where the return address is
    int i = 0;
    *gp<u64>(at) = guest_return_stub();
    for (u64 a : args) {
        if (i < 4) s.arg[i] = a;
        else if (i < 8) *gp<u64>(at + 0x28 + static_cast<u64>(i - 4) * 8) = a;
        ++i;
    }
    s.sp = at;
    s.pc = fn;
}

// ---- faults ---------------------------------------------------------------------------------

namespace {
constexpr int kFromKernel = 0x80;  // SI_KERNEL: a general protection fault or int3, without an address

bool privileged(const u8* p) {
    while (*p == 0x66 || *p == 0xF2 || *p == 0xF3 || (*p & 0xF0) == 0x40) ++p;
    if (*p == 0x0F) return p[1] == 0x01 || (p[1] >= 0x20 && p[1] <= 0x23) || p[1] == 0x30 || p[1] == 0x32 || p[1] == 0x08 || p[1] == 0x09;
    return *p == 0xF4 || *p == 0xFA || *p == 0xFB || (*p >= 0x6C && *p <= 0x6F) || (*p >= 0xE4 && *p <= 0xE7) || (*p >= 0xEC && *p <= 0xEF);
}

// The length of an instruction that loads FS or GS, or 0 for any other, and what it takes from the stack.
u32 loads_fs_or_gs(const u8* from, bool wide, u32& popped) {
    const u8* p = from;
    bool half = false;
    for (;; ++p)
        if (*p == 0x66) half = true;
        else if (*p != 0x67 && *p != 0x2E && *p != 0x36 && *p != 0x3E && *p != 0x26 && *p != 0x64 && *p != 0x65) break;
    if (wide && (*p & 0xF0) == 0x40) ++p;
    popped = 0;
    if (p[0] == 0x0F && (p[1] == 0xA1 || p[1] == 0xA9)) return popped = half ? 2 : wide ? 8 : 4, u32(p + 2 - from);
    if (p[0] != 0x8E || (p[1] & 0x30) != 0x20) return 0;
    const u8 mod = p[1] >> 6, rm = p[1] & 7;
    p += 2;
    if (mod == 3) return u32(p - from);
    const bool sib = rm == 4;
    const bool far = mod == 2 || (mod == 0 && (sib ? (*p & 7) == 5 : rm == 5));
    return u32(p + sib + (far ? 4 : mod) - from);
}

// What kind of instruction a general protection fault is about, for the log.
const char* kind_of(const u8* p) {
    while (*p == 0x66 || *p == 0xF2 || *p == 0xF3 || (*p & 0xF0) == 0x40) ++p;
    if (*p == 0x8E) return "a load of a segment register";
    if (*p == 0xCB || *p == 0xCF || *p == 0xCA || (*p == 0xFF && (p[1] & 0x38) == 0x28)) return "a far jump or return";
    if (p[0] == 0x0F && (p[1] == 0xAE || p[1] == 0xC7)) return "registers saved or restored";
    if (p[0] == 0x0F && (p[1] == 0x28 || p[1] == 0x29 || p[1] == 0x6F || p[1] == 0x7F)) return "an access that has to be aligned";
    return *p == 0xCD ? "an interrupt" : "another instruction";
}
}  // namespace

bool replaced_call(ucontext_t*, int) { return false; }
bool standing() { return false; }
void resume_stand(const Fault&) {}  // no instruction's work is done here

bool pass_over(ucontext_t*, u64) { return false; }  // takes a decoder of x64's instructions

bool take_over(ucontext_t* uc, Fault& f) {
    // Windows has the TEBs in its descriptor table, Linux nothing: after a load of FS or GS the next use fails. Both are right again.
    if (g_wow && f.sig == SIGSEGV && t_teb && std::exchange(*gp<u8>(t_teb + kFsLost), 0) && AddressSpace::get().readable(pc(uc), 4)) {
        const u8* p = gp<u8>(pc(uc));
        for (int i = 0; i < 4; ++i)
            if (p[i] == 0x64 || p[i] == 0x65) return true;
            else if (p[i] != 0x66 && p[i] != 0xF0 && p[i] != 0xF2 && p[i] != 0xF3) break;
    }
    if (f.sig != SIGSEGV || f.code != kFromKernel) return false;
    const u64 at = pc(uc);
    if (!AddressSpace::get().readable(at, 3)) return false;
    const u8* p = gp<u8>(at);
    if (p[0] == 0xCD && p[1] == 0x29) {  // __fastfail(code in ecx)
        logf("[fastfail] code %u at pc=%llx on thread %d", static_cast<u32>(greg(uc, REG_RCX)), (unsigned long long)at,
             static_cast<int>(gettid()));
        dump_state(uc, 0);
        exit_process(0xC0000409);
    }
    if (p[0] == 0xCD && p[1] == 0x2D) {  // the debugger's service, which ntdll's DbgPrint uses
        if (static_cast<u32>(greg(uc, REG_RAX)) == 1 && g_verbose >= 1) {
            const u64 text = greg(uc, REG_RCX), n = std::min<u64>(greg(uc, REG_RDX) & 0xFFFF, 1024);
            if (AddressSpace::get().readable(text, n)) logf("[debug] %.*s", static_cast<int>(n), gp<char>(text));
        }
        greg(uc, REG_RIP) = at + (p[2] == 0xCC ? 3 : 2);
        greg(uc, REG_RAX) = 0;
        return true;
    }
    // wow64cpu.dll loads FS as Windows' descriptor table has it. Here it is right already.
    if (u32 popped = 0, n = g_wow ? loads_fs_or_gs(p, cs_of(uc) != kCs32, popped) : 0; n) {
        greg(uc, REG_RIP) = at + n;
        greg(uc, REG_RSP) += popped;
        return true;
    }
    if (p[0] == 0xCD && p[1] == 0x2C) f.sig = SIGTRAP;       // __int2c: an assertion failed
    else if (privileged(p)) f.sig = SIGILL;
    else {
        f.addr = ~0ull;  // an address no program can have
        if (g_verbose >= 1) logf("[exception] general protection: %s, stack at %llx", kind_of(p), (unsigned long long)greg(uc, REG_RSP));
    }
    return false;
}

u64 access_kind(const ucontext_t* uc, const Fault& f) {
    if (f.code == kFromKernel) return 0;
    const u64 error = static_cast<u64>(uc->uc_mcontext.gregs[REG_ERR]);
    return error & 0x10 ? 8 : (error >> 1) & 1;
}

bool trap(ucontext_t* uc, const Fault& f, ExceptionRecord& rec) {
    const u64 at = pc(uc);
    if (f.code == TRAP_TRACE || f.code == TRAP_HWBKPT) {
        rec.ExceptionCode = 0x80000004;  // STATUS_SINGLE_STEP
        greg(uc, REG_EFL) &= ~0x100ull;
        return false;
    }
    if (AddressSpace::get().readable(at, 2) && gp<u8>(at)[0] == 0xCD && gp<u8>(at)[1] == 0x2C) {
        rec.ExceptionCode = 0xC0000420;  // STATUS_ASSERTION_FAILURE
        return false;
    }
    // The processor is behind the int3 already; Windows says where it is.
    greg(uc, REG_RIP) = rec.ExceptionAddress = at - 1;
    rec.ExceptionCode = st::BREAKPOINT;
    rec.NumberParameters = 1;
    if (g_verbose >= 1) logf("[exception] int3 at pc=%llx", (unsigned long long)(at - 1));
    return false;
}

// ---- for the log ------------------------------------------------------------------------------

// What on the stack looks like a return address: it points into an image's code, behind a call. Some are left from calls
// that are over.
std::string callers(const ucontext_t* uc, int most) {
    auto& as = AddressSpace::get();
    std::string out;
    char b[24];
    u64 lo = 0, hi = 0;  // the code looked up last
    bool code = false;
    for (u64 at = align_up(sp(uc), 8), end = at + 0x3000; at < end && most > 0; at += 8) {
        if ((at & 0xFFF) < 8 || at < sp(uc) + 8)
            if (!as.readable(at, 8)) break;
        const u64 v = *gp<u64>(at);
        if (v < 0x10000 || v >= as.limit()) continue;
        if (v < lo || v >= hi) {
            MemInfo m;
            if (!as.query(v, m)) continue;
            lo = m.BaseAddress, hi = lo + m.RegionSize;
            code = m.State == MEM_COMMIT && (m.Protect & 0xF0);
        }
        if (!code || v < lo + 8) continue;
        const u8* p = gp<u8>(v);
        if (!(p[-5] == 0xE8 || (p[-6] == 0xFF && p[-5] == 0x15) || (p[-7] == 0x48 && p[-6] == 0xFF && p[-5] == 0x15) ||
              (p[-2] == 0xFF && (p[-1] & 0xF8) == 0xD0) || (p[-3] == 0xFF && (p[-2] & 0x38) == 0x10)))
            continue;
        std::snprintf(b, sizeof b, " %llx", (unsigned long long)v);
        out += b;
        --most;
    }
    return out;
}

void log_registers(const ucontext_t* ucc) {
    auto* uc = const_cast<ucontext_t*>(ucc);
    static const char* const names[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                                        "r8",  "r9",  "r10", "r11", "r12", "r13", "r14", "r15"};
    for (int r = 0; r < 16; r += 4)
        logf("  %-3s %016llx %-3s %016llx %-3s %016llx %-3s %016llx", names[r], (unsigned long long)greg(uc, kGregs[r]), names[r + 1],
             (unsigned long long)greg(uc, kGregs[r + 1]), names[r + 2], (unsigned long long)greg(uc, kGregs[r + 2]), names[r + 3],
             (unsigned long long)greg(uc, kGregs[r + 3]));
}

void log_pointed_at(const ucontext_t* ucc) {
    auto* uc = const_cast<ucontext_t*>(ucc);
    for (int r : {REG_RCX, REG_RDX, REG_RBX, REG_RSI, REG_RDI}) {
        const u64 at = greg(uc, r);
        if (!AddressSpace::get().readable(at, 0x40)) continue;
        for (u64 o = 0; o < 0x40; o += 0x20) {
            const u32* q = gp<u32>(at + o);
            logf("  [%llx] %08x %08x %08x %08x %08x %08x %08x %08x", (unsigned long long)(at + o), q[0], q[1], q[2], q[3], q[4], q[5],
                 q[6], q[7]);
        }
    }
}

}  // namespace arch
}  // namespace pn
