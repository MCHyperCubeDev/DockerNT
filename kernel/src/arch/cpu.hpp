// What the kernel needs to know of the processor: how a Windows program's registers lie in a Linux signal's context,
// how it calls the kernel, and what the kernel puts on its stack to have it go on somewhere else. Each processor has
// its cpu.cpp: arch/arm64 and arch/x64. The rest of the kernel is the same for both.
#pragma once
#include <linux/audit.h>
#include <signal.h>
#include <ucontext.h>

#include <initializer_list>
#include <optional>
#include <string>

#include "../nt.hpp"

namespace pn {
struct Apc;
struct Call;
struct Thread;
bool host_pc(u64 pc);  // whether that is the kernel's own code (trap.cpp)
}  // namespace pn

namespace pn::arch {

#if defined(__aarch64__)
constexpr u16 kMachine = 0xAA64;           // IMAGE_FILE_MACHINE_ARM64
constexpr u16 kProcessorArchitecture = 12;  // PROCESSOR_ARCHITECTURE_ARM64
constexpr u32 kAudit = AUDIT_ARCH_AARCH64;
constexpr const char* kName = "ARM64";     // %PROCESSOR_ARCHITECTURE%

inline u64 pc(const ucontext_t* uc) { return uc->uc_mcontext.pc; }
inline u64 sp(const ucontext_t* uc) { return uc->uc_mcontext.sp; }
inline u64 frame(const ucontext_t* uc) { return uc->uc_mcontext.regs[29]; }  // the innermost of a chain of {next, return address}
inline u64 host_frame(const ucontext_t* uc) { return uc->uc_mcontext.regs[29]; }  // the same of the kernel's own code
inline u64 link(const ucontext_t* uc) { return uc->uc_mcontext.regs[30]; }
inline void set_teb(ucontext_t* uc, u64 teb) { uc->uc_mcontext.regs[18] = teb; }
// An argument of a system call. shadow: an x64 program's, whose stack has two more slots.
inline u64 argument(const ucontext_t* uc, int i, bool shadow) {
    return i < 8 ? uc->uc_mcontext.regs[i]
                 : *reinterpret_cast<const u64*>(uc->uc_mcontext.sp + static_cast<u64>(i - 8) * 8 + (shadow ? 16 : 0));
}
inline void set_result(ucontext_t* uc, u64 v) { uc->uc_mcontext.regs[0] = v; }
#else
constexpr u16 kMachine = 0x8664;           // IMAGE_FILE_MACHINE_AMD64
constexpr u16 kProcessorArchitecture = 9;  // PROCESSOR_ARCHITECTURE_AMD64
constexpr u32 kAudit = AUDIT_ARCH_X86_64;
constexpr const char* kName = "AMD64";

inline u64 pc(const ucontext_t* uc) { return static_cast<u64>(uc->uc_mcontext.gregs[REG_RIP]); }
inline u64 sp(const ucontext_t* uc) { return static_cast<u64>(uc->uc_mcontext.gregs[REG_RSP]); }
inline u64 frame(const ucontext_t*) { return 0; }  // x64 code keeps no such chain: callers() reads the stack instead
inline u64 host_frame(const ucontext_t* uc) { return static_cast<u64>(uc->uc_mcontext.gregs[REG_RBP]); }  // the kernel's does
inline u64 link(const ucontext_t*) { return 0; }
inline void set_teb(ucontext_t*, u64) {}  // GS has it, which no context changes
// rcx is in r10: the instruction itself needs rcx. The others are above the return address and the room for the first four.
inline u64 argument(const ucontext_t* uc, int i, bool) {
    constexpr int regs[] = {REG_R10, REG_RDX, REG_R8, REG_R9};
    return i < 4 ? static_cast<u64>(uc->uc_mcontext.gregs[regs[i]])
                 : *reinterpret_cast<const u64*>(sp(uc) + 0x28 + static_cast<u64>(i - 4) * 8);
}
inline void set_result(ucontext_t* uc, u64 v) { uc->uc_mcontext.gregs[REG_RAX] = static_cast<greg_t>(v); }
#endif

// The number in a system call stub of ntdll or win32u; nothing if it is no such stub.
std::optional<u32> service_of_stub(u64 va);
// Sees to it that a stub's system call comes here, whatever its number means to Linux.
void hide_service(u64 va, u32 number);
// The number of the system call that just trapped; nothing if Windows code would not make one that way.
std::optional<u32> service_of_trap(const ucontext_t* uc);

// Where a thread starts in Windows code.
struct Start {
    u64 arg[8] = {};
    u64 sp = 0, pc = 0;
    u64 frame = 0, link = 0;
    u64 teb = 0;
};
[[noreturn]] void enter(const Start& s);
// This thread's TEB, before it first enters Windows code, and when it is done with that.
void own_teb(u64 teb);
void leave_teb(u64 teb);
// sigaction, for a signal that can find a thread in Windows code.
void on_signal(int sig, void (*handler)(int, siginfo_t*, void*), int flags);

// A new thread's registers: it calls pc(a, b) at the top of its stack.
void first_context(Context& c, u64 pc, u64 a, u64 b, u64 stack_top, u64 teb);
void merge_context(const Context& from, Context& to);  // the parts from.ContextFlags names

// Have the program go on in ntdll, with what that expects on its stack. put_exception is false if the stack has no room.
bool put_exception(ucontext_t* uc, const ExceptionRecord& rec);
void put_apc(ucontext_t* uc, const Apc& apc, u32 status);
void go_to_initial(Start& s, const Context& ctx);                                        // LdrInitializeThunk
NTSTATUS go_to_callback(Start& s, u64 below, u32 api, const void* in, u32 len);          // KiUserCallbackDispatcher
void go_to_function(Start& s, u64 below, u64 fn, std::initializer_list<u64> args);       // which returns through NtCallbackReturn

// A signal for a fault in Windows code.
struct Fault {
    int sig, code;
    u64 addr;
    bool stood = false;  // while the kernel did an instruction's work
};
// Where a DLL's system calls were made another instruction (g_untrapped): whether this fault is one. It counts as done then.
bool replaced_call(ucontext_t* uc, int sig);
bool standing();                               // the kernel is doing an instruction's work
void resume_stand(const Fault& f);             // does not return if the kernel was doing an instruction's work
// The kernel itself reads or writes where the program has no memory. true: that instruction is done, as if there were zeros.
bool pass_over(ucontext_t* uc, u64 addr);
bool take_over(ucontext_t* uc, Fault& f);      // true: the program can go on
u64 access_kind(const ucontext_t* uc, const Fault& f);  // 0 read, 1 write, 8 execute
bool trap(ucontext_t* uc, const Fault& f, ExceptionRecord& rec);  // a breakpoint and the like. true: go on

// The registers of a thread in 32-bit code as such programs see them (WOW64_CONTEXT). false if it is not in such code: wow64.dll
// has them then. The other direction takes the parts that are named in `x86`.
bool to_x86(const Context& c, u8* x86);
bool from_x86(const u8* x86, Context& c);

std::string callers(const ucontext_t* uc, int most);  // return addresses, innermost first, for the log
void log_registers(const ucontext_t* uc);
void log_pointed_at(const ucontext_t* uc);

}  // namespace pn::arch
