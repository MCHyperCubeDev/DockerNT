// ARM64: see arch/cpu.hpp.
#include "../cpu.hpp"

#include <asm/sigcontext.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <cstring>

#include "../../image.hpp"
#include "../../log.hpp"
#include "../../oldcpu.hpp"
#include "../../syscall.hpp"
#include "../../boot.hpp"
#include "../../thread.hpp"
#include "../../unaligned.hpp"
#include "../../vm.hpp"
#include "../syscall_stubs.hpp"

extern "C" [[noreturn]] void pn_enter(const uint64_t* regs);

namespace pn {

// ---- register state -------------------------------------------------------------------

static fpsimd_context* fpsimd_of(ucontext_t* uc) {
    auto* p = reinterpret_cast<u8*>(uc->uc_mcontext.__reserved);
    auto* end = p + sizeof(uc->uc_mcontext.__reserved);
    while (p + sizeof(_aarch64_ctx) <= end) {
        auto* h = reinterpret_cast<_aarch64_ctx*>(p);
        if (!h->magic || !h->size) return nullptr;
        if (h->magic == FPSIMD_MAGIC) return reinterpret_cast<fpsimd_context*>(h);
        p += h->size;
    }
    return nullptr;
}

static u64 fault_esr(ucontext_t* uc) {
    auto* p = reinterpret_cast<u8*>(uc->uc_mcontext.__reserved);
    auto* end = p + sizeof(uc->uc_mcontext.__reserved);
    while (p + sizeof(_aarch64_ctx) <= end) {
        auto* h = reinterpret_cast<_aarch64_ctx*>(p);
        if (!h->magic || !h->size) return 0;
        if (h->magic == ESR_MAGIC) return reinterpret_cast<esr_context*>(h)->esr;
        p += h->size;
    }
    return 0;
}

void context_from_uc(const ucontext_t* ucc, Context& c) {
    auto* uc = const_cast<ucontext_t*>(ucc);
    std::memset(&c, 0, sizeof(c));
    c.ContextFlags = CONTEXT_FULL;
    c.Cpsr = static_cast<u32>(uc->uc_mcontext.pstate);
    for (int i = 0; i < 31; ++i) c.X[i] = uc->uc_mcontext.regs[i];
    c.Sp = uc->uc_mcontext.sp;
    c.Pc = uc->uc_mcontext.pc;
    if (auto* f = fpsimd_of(uc)) {
        std::memcpy(c.V, f->vregs, sizeof(c.V));
        c.Fpcr = f->fpcr;
        c.Fpsr = f->fpsr;
    }
}

void context_to_uc(const Context& c, ucontext_t* uc) {
    u32 fl = c.ContextFlags;
    if ((fl & CONTEXT_INTEGER) == CONTEXT_INTEGER)
        for (int i = 0; i < 29; ++i) uc->uc_mcontext.regs[i] = c.X[i];
    if ((fl & CONTEXT_CONTROL) == CONTEXT_CONTROL) {
        uc->uc_mcontext.regs[29] = c.X[29];
        uc->uc_mcontext.regs[30] = c.X[30];
        uc->uc_mcontext.sp = c.Sp;
        uc->uc_mcontext.pc = c.Pc;
        // Only the condition flags come from user mode.
        uc->uc_mcontext.pstate = (uc->uc_mcontext.pstate & ~0xF0000000ull) | (c.Cpsr & 0xF0000000u);
    }
    const bool all = (fl & CONTEXT_FLOATING_POINT) == CONTEXT_FLOATING_POINT;
    if (all || (fl & CONTEXT_FLOATING_POINT_X64) == CONTEXT_FLOATING_POINT_X64) {
        if (auto* f = fpsimd_of(uc)) {
            std::memcpy(f->vregs, c.V, all ? sizeof(c.V) : sizeof(c.V) / 2);
            f->fpcr = c.Fpcr;
            f->fpsr = c.Fpsr;
        }
    }
}

namespace arch {

void merge_context(const Context& from, Context& to) {
    u32 fl = from.ContextFlags;
    if ((fl & CONTEXT_INTEGER) == CONTEXT_INTEGER) std::memcpy(to.X, from.X, 29 * sizeof(u64));
    if ((fl & CONTEXT_CONTROL) == CONTEXT_CONTROL) {
        to.X[29] = from.X[29];
        to.X[30] = from.X[30];
        to.Sp = from.Sp;
        to.Pc = from.Pc;
        to.Cpsr = from.Cpsr;
    }
    const bool all = (fl & CONTEXT_FLOATING_POINT) == CONTEXT_FLOATING_POINT;
    if (all || (fl & CONTEXT_FLOATING_POINT_X64) == CONTEXT_FLOATING_POINT_X64) {
        std::memcpy(to.V, from.V, all ? sizeof to.V : sizeof to.V / 2);
        to.Fpcr = from.Fpcr;
        to.Fpsr = from.Fpsr;
    }
}

std::optional<u32> service_of_stub(u64 va) { return arm64_service(*gp<u32>(va)); }
void hide_service(u64, u32) {}  // the number is in the instruction, where Linux does not look
std::optional<u32> service_of_trap(const ucontext_t* uc) {
    const u32 insn = *gp<u32>(pc(uc) - 4);
    if (g_untrapped && (insn & 0xFFE0001F) == kSvc) {  // it came here by chance
        static std::atomic<int> told;
        if (told++ < 5) logf("[trap] a system call that was not replaced, at %llx", (unsigned long long)(pc(uc) - 4));
    }
    return arm64_service(insn);
}
bool replaced_call(ucontext_t* uc, int sig) {
    if (!g_untrapped || sig != SIGILL || host_pc(pc(uc)) || !is_service_call(*gp<u32>(pc(uc)))) return false;
    uc->uc_mcontext.pc += 4;  // as after an svc
    return true;
}

void own_teb(u64) {}  // it is in x18, which enter() sets
void leave_teb(u64) {}

void on_signal(int sig, void (*handler)(int, siginfo_t*, void*), int flags) {
    struct sigaction sa{};
    sa.sa_flags = SA_SIGINFO | flags;
    sigemptyset(&sa.sa_mask);
    sa.sa_sigaction = handler;
    sigaction(sig, &sa, nullptr);
}

bool to_x86(const Context&, u8*) { return false; }  // the translator has them
bool from_x86(const u8*, Context&) { return false; }

void enter(const Start& s) {
    u64 regs[33] = {};
    std::memcpy(regs, s.arg, sizeof s.arg);
    regs[18] = s.teb;
    regs[29] = s.frame;
    regs[30] = s.link;
    regs[31] = s.sp;
    regs[32] = s.pc;
    pn_enter(regs);
}

void first_context(Context& c, u64 pc, u64 a, u64 b, u64 stack_top, u64 teb) {
    std::memset(&c, 0, sizeof c);
    c.ContextFlags = CONTEXT_FULL;
    c.Pc = pc;
    c.X[0] = a;
    c.X[1] = b;
    c.X[18] = teb;
    c.Sp = stack_top;
}

// ---- what ntdll finds on the stack ----------------------------------------------------------

bool put_exception(ucontext_t* uc, const ExceptionRecord& rec) {
    Context ctx;
    context_from_uc(uc, ctx);
    u64 sp = align_down(ctx.Sp - 0x450, 16);
    if (!AddressSpace::get().writable(sp, 0x450)) return false;
    std::memcpy(gp<void>(sp), &ctx, sizeof(ctx));
    *gp<u64>(sp + 0x390) = ctx.Sp;  // machine frame
    *gp<u64>(sp + 0x398) = ctx.Pc;
    std::memcpy(gp<void>(sp + 0x3B0), &rec, sizeof(rec));
    uc->uc_mcontext.sp = sp;
    uc->uc_mcontext.pc = g_ntdll.KiUserExceptionDispatcher;
    return true;
}

void put_apc(ucontext_t* uc, const Apc& apc, u32 status) {
    Context ctx;
    context_from_uc(uc, ctx);
    ctx.X[0] = status;
    u64 sp = align_down(ctx.Sp - (0x30 + sizeof(Context)), 16);
    std::memset(gp<void>(sp), 0, 0x30);
    *gp<u64>(sp + 0x00) = apc.routine;
    *gp<u64>(sp + 0x08) = apc.arg1;
    *gp<u64>(sp + 0x10) = apc.arg2;
    *gp<u64>(sp + 0x18) = apc.arg3;
    *gp<u32>(sp + 0x20) = 1;  // the context resumes with alerts tested again
    std::memcpy(gp<void>(sp + 0x30), &ctx, sizeof(ctx));
    uc->uc_mcontext.sp = sp;
    uc->uc_mcontext.pc = g_ntdll.KiUserApcDispatcher;
}

void go_to_initial(Start& s, const Context& ctx) {
    s.sp = align_down(ctx.Sp - sizeof(Context), 16);
    std::memcpy(gp<void>(s.sp), &ctx, sizeof(Context));
    s.arg[0] = s.sp;
    s.arg[1] = g_ntdll.base;  // LdrInitializeThunk(Context, NtdllBase)
    s.pc = g_ntdll.LdrInitializeThunk;
}

NTSTATUS go_to_callback(Start& s, u64 below, u32 api, const void* in, u32 len) {
    u64 sp = align_down(below - 0x100 - align_up(len, 16), 16);
    if (!AddressSpace::get().writable(sp, 0x100 + len)) return st::STACK_OVERFLOW;
    u64 buf = sp + 0x20;
    if (len) std::memcpy(gp<void>(buf), in, len);
    *gp<u64>(sp) = buf;      // KiUserCallbackDispatcher reads InputBuffer, InputLength, ApiNumber
    *gp<u32>(sp + 8) = len;
    *gp<u32>(sp + 12) = api;
    s.sp = sp;
    s.pc = g_ntdll.KiUserCallbackDispatcher;
    return st::SUCCESS;
}

// The return address of a guest_call: hands x0 back through NtCallbackReturn.
static u64 guest_return_stub() {
    static u64 stub = [] {
        u64 base = 0, size = kPage;
        auto& as = AddressSpace::get();
        if (!nt_success(as.allocate(base, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)))
            fatal("no memory for the guest call stub");
        u32* p = gp<u32>(base);
        p[0] = 0xF81F0FE0;  // str x0, [sp, #-16]!
        p[1] = 0x910003E0;  // mov x0, sp
        p[2] = 0xD2800101;  // mov x1, #8
        p[3] = 0xD2800002;  // mov x2, #0
        p[4] = (g_untrapped ? kHvc : kSvc) | syscall_number("NtCallbackReturn") << 5;  // svc. Not read from ntdll: programs put hooks there
        p[5] = 0xD4200000;  // brk #0
        // An x64 function returns to p[7], with its result in rax. The translator only goes back to what follows a call.
        p[6] = 0xD63F0200;  // blr x16
        p[7] = 0xAA0803E0;  // mov x0, x8
        p[8] = 0x17FFFFF8;  // b to the first
        u32 old = 0;
        as.protect(base, size, PAGE_EXECUTE_READ, old);
        ec_mark(base, size, true);
        __builtin___clear_cache(gp<char>(base), gp<char>(base + 36));
        return base;
    }();
    return stub;
}

void go_to_function(Start& s, u64 below, u64 fn, std::initializer_list<u64> args) {
    u64 sp = align_down(below - 0x100, 16);
    const u64 ret = guest_return_stub();
    int i = 0;
    for (u64 a : args) if (i < 8) s.arg[i++] = a;
    s.link = ret;
    s.sp = sp;
    s.pc = fn;
    if (ec_native(fn)) return;
    // The translator goes there, with the first four arguments in the same registers.
    sp -= 0x30;  // room for them on the stack, and the return address
    *gp<u64>(sp + 8) = ret + 7 * 4;
    Context ctx;
    std::memset(&ctx, 0, sizeof ctx);
    ctx.ContextFlags = CONTEXT_FULL;
    std::memcpy(ctx.X, s.arg, sizeof s.arg);
    ctx.X[18] = s.teb;
    ctx.X[29] = s.frame;
    ctx.X[30] = s.link;
    ctx.Sp = sp + 8;
    ctx.Pc = fn;
    sp -= sizeof ctx;
    std::memcpy(gp<void>(sp), &ctx, sizeof ctx);
    s.sp = sp;
    s.pc = g_ntdll.KiUserEmulationDispatcher;
}

// ---- faults ---------------------------------------------------------------------------------

// The translator keeps x64's memory order with ARM64's ordered loads and stores, and does x64's exchanges with ARM64's atomic
// instructions. Both need aligned addresses where x64 does not. Done here, such an access costs one signal, and not a round
// through the program's exception handling.
static bool run_unaligned(ucontext_t* uc) {
    auto& m = uc->uc_mcontext;
    const u32 w = *gp<u32>(m.pc), size = w >> 30, n = w >> 5 & 31, t = w & 31;
    i64 off = 0;
    bool load, is_signed = false, wide = true;
    if ((w & 0x3FBFFC00) == 0x089FFC00) {  // STLR, LDAR
        load = w >> 22 & 1;
    } else if ((w & 0x3FFFFC00) == 0x38BFC000) {  // LDAPR
        load = true;
    } else if ((w & 0x3F200C00) == 0x19000000) {  // STLUR, LDAPUR and the ones that extend the sign
        const u32 opc = w >> 22 & 3;
        if (opc == 3 && size > 1) return false;
        if (opc == 2 && size == 3) return false;
        load = opc != 0, is_signed = opc > 1, wide = opc != 3;
        off = static_cast<i64>(static_cast<u64>(w >> 12 & 0x1FF) << 55) >> 55;
    } else {
        return has_detour(m.pc) || run_stopped_store(uc) || run_unaligned_exclusive(uc) || run_unaligned_atomic(uc);
    }
    const u64 at = (n == 31 ? m.sp : m.regs[n]) + static_cast<u64>(off), bytes = 1ull << size;
    auto& as = AddressSpace::get();
    if (load ? !as.readable(at, bytes) : !as.writable(at, bytes)) return false;
    u64 v = 0;
    if (load) {
        std::memcpy(&v, gp<void>(at), bytes);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (is_signed) v = static_cast<u64>(static_cast<i64>(v << (64 - 8 * bytes)) >> (64 - 8 * bytes));
        if (!wide) v = static_cast<u32>(v);
        if (t != 31) m.regs[t] = v;
    } else {
        if (t != 31) v = m.regs[t];
        std::atomic_thread_fence(std::memory_order_release);
        std::memcpy(gp<void>(at), &v, bytes);
    }
    if (g_ec) unaligned_again(m.pc);
    m.pc += 4;
    return true;
}

// x64's locked instructions work at any address, ARM64's atomic ones only within 16 bytes. Where one would reach beyond, the
// translator asks the kernel, with brk #0xF800 + log2 of the size: x0 is the address, and the new value is
// ((old & ~x4) ^ x3) + x2, or with x1 = 1, x2 if the old one is x3. The old value goes back in x0, or the new one with
// x1 = 2. (Seen by running each of them.)
static bool run_split_lock(ucontext_t* uc, u32 size) {
    auto& r = uc->uc_mcontext.regs;
    const u64 at = r[0], bytes = 1ull << size;
    if (!AddressSpace::get().writable(at, bytes)) return false;
    u64 old = 0;
    SplitLock lock;
    std::memcpy(&old, gp<void>(at), bytes);
    const u64 mask = ~0ull >> (64 - 8 * bytes);
    const bool differs = r[1] == 1 && old != (r[3] & mask);
    const u64 now = r[1] == 1 ? r[2] : ((old & ~r[4]) ^ r[3]) + r[2];
    if (!differs) std::memcpy(gp<void>(at), &now, bytes);
    r[0] = r[1] == 2 ? now & mask : old;
    uc->uc_mcontext.pc += 4;
    return true;
}

// Windows lets user mode read (and a few runtimes write/probe) several ARM64 system registers
// that Linux traps with SIGILL. MRS is 1101 0101 0011 op0(1) op1(3) CRn(4) CRm(4) op2(3) Rt(5)
// and MSR is 1101 0101 0001 op0(1) op1(3) CRn(4) CRm(4) op2(3) Rt(5).
static bool emulate_sysreg(ucontext_t* uc) {
    u64 pc = uc->uc_mcontext.pc;
    if (!AddressSpace::get().readable(pc, 4)) return false;
    u32 insn = *gp<u32>(pc);
    const u32 op = insn & 0xFFF00000;
    const u32 sysreg = (insn >> 5) & 0x7FFF;  // o0:op1:CRn:CRm:op2
    const u32 rt = insn & 0x1F;
    if (op == 0xD5100000) {  // MSR: ignore writes to EL0 PMU registers instead of faulting
        switch (sysreg) {
            case 0x5CE0:  // PMCR_EL0
            case 0x5CE1:  // PMCNTENSET_EL0
            case 0x5CE2:  // PMCNTENCLR_EL0
            case 0x5CE3:  // PMOVSCLR_EL0
            case 0x5CE4:  // PMSWINC_EL0
            case 0x5CE5:  // PMSELR_EL0
            case 0x5CE8:  // PMCCNTR_EL0
            case 0x5CE9:  // PMXEVTYPER_EL0
            case 0x5CEA:  // PMXEVCNTR_EL0
            case 0x5CF0:  // PMUSERENR_EL0
            case 0x5CF3:  // PMOVSSET_EL0
                uc->uc_mcontext.pc = pc + 4;
                return true;
            default:
                return false;
        }
    }
    if (op != 0xD5300000) return false;  // MRS
    u64 value;
    switch (sysreg) {
        case 0x5CE8:  // PMCCNTR_EL0 (S3_3_C9_C13_0), the cycle counter: 2 GHz, as the cycles of threads and processes are
            value = interrupt_time_100ns() * 200;
            break;
        case 0x5F01:  // CNTPCT_EL0 (S3_3_C14_C0_1): some kernels restrict physical counter access
        case 0x5F02:  // CNTVCT_EL0 (S3_3_C14_C0_2)
            asm volatile("mrs %0, cntvct_el0" : "=r"(value));
            break;
        case 0x5F00:  // CNTFRQ_EL0 (S3_3_C14_C0_0)
            asm volatile("mrs %0, cntfrq_el0" : "=r"(value));
            break;
        case 0x5CE0:  // PMCR_EL0 (S3_3_C9_C12_0)
        case 0x5CE1:  // PMCNTENSET_EL0 (S3_3_C9_C12_1)
        case 0x5CE2:  // PMCNTENCLR_EL0 (S3_3_C9_C12_2)
        case 0x5CE3:  // PMOVSCLR_EL0 (S3_3_C9_C12_3)
        case 0x5CE5:  // PMSELR_EL0 (S3_3_C9_C12_5)
        case 0x5CE6:  // PMCEID0_EL0 (S3_3_C9_C12_6)
        case 0x5CE7:  // PMCEID1_EL0 (S3_3_C9_C12_7)
        case 0x5CE9:  // PMXEVTYPER_EL0 (S3_3_C9_C13_1)
        case 0x5CEA:  // PMXEVCNTR_EL0 (S3_3_C9_C13_2)
        case 0x5CF0:  // PMUSERENR_EL0 (S3_3_C9_C14_0)
        case 0x5CF3:  // PMOVSSET_EL0 (S3_3_C9_C14_3)
            value = 0;
            break;
        default:
            return false;
    }
    if (rt != 31) uc->uc_mcontext.regs[rt] = value;
    uc->uc_mcontext.pc = pc + 4;
    return true;
}

// The kernel does the work of an instruction this processor does not have (oldcpu.hpp). A fault meanwhile is the program's.
struct Stand {
    sigjmp_buf back;
    int sig = 0, code = 0;
    u64 addr = 0;
};
static thread_local Stand* t_stand = nullptr;

bool standing() { return t_stand; }

void resume_stand(const Fault& f) {
    if (Stand* s = t_stand; s && (f.sig == SIGSEGV || f.sig == SIGBUS)) {
        s->sig = f.sig, s->code = f.code, s->addr = f.addr;
        siglongjmp(s->back, 1);
    }
}

// A program may hand a service an address where it has no memory. Windows answers with STATUS_ACCESS_VIOLATION, and the
// program goes on. The services here read and write such addresses directly, with locks held and objects half made, so
// they cannot be left in the middle: the access is passed over instead, as if there were zeros, the service comes to its
// end, and dispatch_syscall gives the answer. Exclusive and atomic accesses are not passed over.
bool pass_over(ucontext_t* uc, u64 addr) {
    Thread* th = t_self;
    if (!th || !th->in_call.load() || th->bad_pointer >= 100000) return false;  // a service that does not end by itself
    auto& m = uc->uc_mcontext;
    const u32 w = *gp<u32>(m.pc), size = w >> 30, n = w >> 5 & 31, t = w & 31;
    const bool vector = w >> 26 & 1;
    i64 step = 0;  // what the address register moves by
    bool load = false;
    u32 t2 = 31;
    bool pair = false;
    if ((w & 0xFFFFFFE0) == 0xD50B7420) {  // DC ZVA, of memset
    } else if ((w & 0x3A000000) == 0x28000000) {  // LDP, STP
        load = w >> 22 & 1, pair = true, t2 = w >> 10 & 31;
        const u32 scale = vector ? 2 + size : 2 + (size >> 1);
        if (w >> 23 & 1) step = (static_cast<i64>(static_cast<u64>(w >> 15 & 0x7F) << 57) >> 57) * (i64{1} << scale);
    } else if ((w & 0x3B000000) == 0x39000000 || (w & 0x3B200000) == 0x38000000 || (w & 0x3B200C00) == 0x38200800) {
        const u32 opc = w >> 22 & 3;
        load = vector ? opc & 1 : opc != 0;
        if ((w & 0x3B200400) == 0x38000400) step = static_cast<i64>(static_cast<u64>(w >> 12 & 0x1FF) << 55) >> 55;
    } else if ((w & 0x3FBFFC00) == 0x089FFC00) {  // STLR, LDAR
        load = w >> 22 & 1;
    } else {
        return false;
    }
    if (load && vector) {
        auto* f = fpsimd_of(uc);
        if (!f) return false;
        f->vregs[t] = 0;
        if (pair) f->vregs[t2] = 0;
    } else if (load) {
        if (t != 31) m.regs[t] = 0;
        if (t2 != 31) m.regs[t2] = 0;
    }
    if (step) (n == 31 ? m.sp : m.regs[n]) += static_cast<u64>(step);
    if (!th->bad_pointer++)
        PN_INFO("[syscall] no memory at %llx, which a service was given (pc=%llx lr=%llx)", (unsigned long long)addr, (unsigned long long)m.pc, (unsigned long long)m.regs[30]);
    m.pc += 4;
    return true;
}

bool take_over(ucontext_t* uc, Fault& f) {
    if ((g_ec || g_wow) && f.sig == SIGBUS && f.code == BUS_ADRALN && run_unaligned(uc)) return true;
    if ((g_ec || g_wow) && f.sig == SIGTRAP && run_stopped_store(uc)) return true;
    if (f.sig != SIGILL) return false;
    Stand s;
    if (sigsetjmp(s.back, 0) == 0) {
        t_stand = &s;
        const bool done = run_atomic(uc);
        t_stand = nullptr;
        if (done && g_verbose >= 3) logf("[trap] an atomic instruction, from %llx", (unsigned long long)link(uc));
        if (done || emulate_sysreg(uc)) return true;
    } else {
        t_stand = nullptr;
        f = {s.sig, s.code, s.addr, true};
        return false;
    }
    const u64 at = pc(uc);
    if (!AddressSpace::get().readable(at, 4)) return false;
    // mrs xN, CurrentEL: Windows answers 0. Its own libraries ask as they start, and would handle the exception, but
    // a program that hears of every exception first, such as Java, takes it for its end.
    if ((*gp<u32>(at) & ~31u) == 0xD5384240) {
        if (const u32 r = *gp<u32>(at) & 31; r != 31) uc->uc_mcontext.regs[r] = 0;
        uc->uc_mcontext.pc += 4;
        return true;
    }
    if (g_verbose >= 2) logf("[exception] illegal instruction %08x at pc=%llx", *gp<u32>(at), (unsigned long long)at);
    return false;
}

u64 access_kind(const ucontext_t* uc, const Fault& f) {
    if (f.stood) return !atomic_only_reads(*gp<u32>(pc(uc)));
    return f.addr == pc(uc) ? 8 : ((fault_esr(const_cast<ucontext_t*>(uc)) >> 6) & 1);
}

bool trap(ucontext_t* uc, const Fault&, ExceptionRecord& rec) {
    const u64 at = pc(uc);
    u32 insn = *gp<u32>(at);
    u32 imm = (insn & 0xFFE0001F) == 0xD4200000 ? (insn >> 5) & 0xFFFF : 0;
    if (imm == 0xF003) {  // __fastfail(code in x0)
        logf("[fastfail] code %llu at pc=%llx on thread %d", (unsigned long long)uc->uc_mcontext.regs[0],
             (unsigned long long)at, (int)gettid());
        dump_state(uc, 0);
        exit_process(0xC0000409);
    }
    if (imm == 0xF004) {
        rec.ExceptionCode = st::INTEGER_DIVIDE_BY_ZERO;
        uc->uc_mcontext.pc += 4;
        // Windows' own libraries divide by what they learn of the processor (#461).
        PN_INFO("[exception] divided by zero on processor %d, whose counter has %llu Hz", sched_getcpu(), (unsigned long long)counter_frequency());
    } else if (imm == 0xF002) {
        rec.ExceptionCode = 0xC0000420;  // STATUS_ASSERTION_FAILURE
    } else if ((g_ec || g_wow) && imm >= 0xF800 && imm <= 0xF803) {
        if (run_split_lock(uc, imm & 3)) return true;
        rec.ExceptionCode = st::ACCESS_VIOLATION;
        rec.NumberParameters = 2;
        rec.ExceptionInformation[0] = 1;
        rec.ExceptionInformation[1] = uc->uc_mcontext.regs[0];
    } else if ((g_ec || g_wow) && imm != 0xF000) {  // the translator has some of its own, which are no breakpoints
        rec.ExceptionCode = st::ILLEGAL_INSTRUCTION;
    } else {
        rec.ExceptionCode = st::BREAKPOINT;
        rec.NumberParameters = 1;
    }
    if ((g_ec || g_wow) && (imm == 0xF00E || imm == 0xF00F) && g_verbose >= 1 && g_verbose < 2) {
        // Programs that the translator runs have these by the thousand, which pushed all else out of the log.
        static std::atomic<u32> told;
        const u32 k = told.fetch_add(1, std::memory_order_relaxed);
        if (k < 8) logf("[exception] brk #0x%x at pc=%llx%s", imm, (unsigned long long)at, k == 7 ? ", more of the translator's are not logged" : "");
    } else if (g_verbose >= 1) {
        logf("[exception] brk #0x%x at pc=%llx", imm, (unsigned long long)at);
    }
    return false;
}

// ---- for the log ------------------------------------------------------------------------------

// The return addresses along the frame pointers, PAC bits stripped.
std::string callers(const ucontext_t* uc, int most) {
    const u64 mask = AddressSpace::get().limit() - 1;
    u64 fp = frame(uc);
    char b[24];
    std::snprintf(b, sizeof(b), " %llx", (unsigned long long)(link(uc) & mask));
    std::string bt = b;
    for (int k = 0; k < most && fp && AddressSpace::get().readable(fp, 16); ++k) {
        std::snprintf(b, sizeof(b), " %llx", (unsigned long long)(*gp<u64>(fp + 8) & mask));
        bt += b;
        fp = *gp<u64>(fp);
    }
    return bt;
}

void log_registers(const ucontext_t* uc) {
    auto& m = uc->uc_mcontext;
    for (int r = 0; r < 31; r += 4)
        logf("  x%-2d %016llx %016llx %016llx %016llx", r, (unsigned long long)m.regs[r],
             (unsigned long long)m.regs[r + 1], (unsigned long long)(r + 2 < 31 ? m.regs[r + 2] : 0),
             (unsigned long long)(r + 3 < 31 ? m.regs[r + 3] : 0));
    if (g_wow) {
        u64 esp = m.regs[28];  // xtajit.dll has ESP there; in a system call it is in what wow64.dll keeps
        if (const u64 cpu = t_self && t_self->teb ? *gp<u64>(t_self->teb + 0x1488) : 0; (esp < 0x10000 || esp >> 32 || !AddressSpace::get().readable(esp, 0x800)) && cpu)
            esp = *gp<u32>(cpu + 4 + 0xC4);
        std::string calls;  // what may be return addresses
        for (u32 i = 0, n = 0; i < 0x400 && n < 48; ++i) {
            if (!(i & 0x3F) && !AddressSpace::get().readable(esp + i * 4, 0x100)) break;
            const u32 v = gp<u32>(esp)[i];
            MemInfo at;
            if (v < 0x10000 || !AddressSpace::get().query(v, at) || !(at.Protect & 0xF0)) continue;
            char one[16];
            std::snprintf(one, sizeof one, " %x", v);
            calls += one, ++n;
        }
        logf("  32-bit: esp=%llx, calls%s", (unsigned long long)esp, calls.c_str());
    }
}

// The memory x0, x1, x19 and x20 point at (often the object being worked on).
void log_pointed_at(const ucontext_t* uc) {
    auto& m = uc->uc_mcontext;
    for (int n : {0, 1, 19, 20}) {
        if (!AddressSpace::get().readable(m.regs[n], 0x100)) continue;
        for (u64 o = 0; o < (n == 19 ? 0x100 : 0x40); o += 0x20) {
            const u32* q = gp<u32>(m.regs[n] + o);
            logf("  [x%d+%02llx] %08x %08x %08x %08x %08x %08x %08x %08x", n, (unsigned long long)o, q[0], q[1], q[2],
                 q[3], q[4], q[5], q[6], q[7]);
        }
    }
}

}  // namespace arch
}  // namespace pn
