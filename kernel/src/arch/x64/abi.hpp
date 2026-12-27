// Linux x86-64 signal context -> native Windows x64 syscall ABI.
#pragma once
#if !defined(__linux__) || !defined(__x86_64__)
#error "Native x64 ABI requires x86-64 Linux"
#endif
#include <cstddef>
#include <cstdint>
#include <ucontext.h>

namespace pn::x64 {
using u64 = std::uint64_t;
// On entry through Windows' syscall stub RCX was copied to R10, because
// the CPU overwrites RCX and R11. Stack arguments follow the return address
// and the 32-byte home area. The caller must validate guest stack memory.
struct SyscallFrame {
    ucontext_t& context;
    u64 reg(int r) const { return static_cast<u64>(context.uc_mcontext.gregs[r]); }
    u64 pc() const { return reg(REG_RIP); }
    u64 sp() const { return reg(REG_RSP); }
    u64 register_arg(std::size_t i) const {
        constexpr int regs[] = {REG_R10, REG_RDX, REG_R8, REG_R9};
        return i < 4 ? reg(regs[i]) : 0;
    }
    static constexpr u64 stack_offset(std::size_t i) { return 0x28 + (i-4)*8; }
    void result(u64 value) { context.uc_mcontext.gregs[REG_RAX] = static_cast<greg_t>(value); }
};
} // namespace pn::x64
