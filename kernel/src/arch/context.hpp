// CONTEXT (winnt.h), the registers of a thread as Windows programs see them, for the processor the kernel runs on.
// Included by nt.hpp.
#pragma once
#include <cstddef>

namespace pn {

#if defined(__aarch64__)

constexpr u32 CONTEXT_ARCH = 0x00400000;  // CONTEXT_ARM64
constexpr u32 CONTEXT_CONTROL = CONTEXT_ARCH | 0x1;
constexpr u32 CONTEXT_INTEGER = CONTEXT_ARCH | 0x2;
constexpr u32 CONTEXT_FLOATING_POINT = CONTEXT_ARCH | 0x4;
constexpr u32 CONTEXT_DEBUG_REGISTERS = CONTEXT_ARCH | 0x8;
constexpr u32 CONTEXT_FLOATING_POINT_X64 = CONTEXT_ARCH | 0x40;  // of an x64 program: V0 to V15 are its xmm registers, the others are not known
constexpr u32 CONTEXT_FULL = CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_FLOATING_POINT;

struct alignas(16) Context {
    u32 ContextFlags;
    u32 Cpsr;
    u64 X[31];  // X0..X28, Fp (X29), Lr (X30)
    u64 Sp;
    u64 Pc;
    struct { u64 lo, hi; } V[32];
    u32 Fpcr;
    u32 Fpsr;
    u32 Bcr[8];
    u64 Bvr[8];
    u32 Wcr[2];
    u64 Wvr[2];

    u64& result() { return X[0]; }  // what a system call returns
    u64& stack() { return Sp; }
    const u64& stack() const { return Sp; }
};
static_assert(offsetof(Context, X) == 0x8);
static_assert(offsetof(Context, Sp) == 0x100);
static_assert(offsetof(Context, V) == 0x110);
static_assert(offsetof(Context, Fpcr) == 0x310);
static_assert(sizeof(Context) == 0x390);

#elif defined(__x86_64__)

constexpr u32 CONTEXT_ARCH = 0x00100000;  // CONTEXT_AMD64
constexpr u32 CONTEXT_CONTROL = CONTEXT_ARCH | 0x1;
constexpr u32 CONTEXT_INTEGER = CONTEXT_ARCH | 0x2;
constexpr u32 CONTEXT_SEGMENTS = CONTEXT_ARCH | 0x4;
constexpr u32 CONTEXT_FLOATING_POINT = CONTEXT_ARCH | 0x8;
constexpr u32 CONTEXT_DEBUG_REGISTERS = CONTEXT_ARCH | 0x10;
constexpr u32 CONTEXT_FULL = CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_FLOATING_POINT;

struct alignas(16) Context {
    u64 PHome[6];
    u32 ContextFlags;
    u32 MxCsr;
    u16 SegCs, SegDs, SegEs, SegFs, SegGs, SegSs;
    u32 EFlags;
    u64 Dr[6];
    u64 Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi, R8, R9, R10, R11, R12, R13, R14, R15;
    u64 Rip;
    alignas(16) u8 FltSave[512];  // as FXSAVE writes it
    struct { u64 lo, hi; } VectorRegister[26];
    u64 VectorControl;
    u64 DebugControl;
    u64 LastBranchToRip, LastBranchFromRip, LastExceptionToRip, LastExceptionFromRip;

    u64& result() { return Rax; }
    u64& stack() { return Rsp; }
    const u64& stack() const { return Rsp; }
};
static_assert(offsetof(Context, ContextFlags) == 0x30);
static_assert(offsetof(Context, EFlags) == 0x44);
static_assert(offsetof(Context, Rax) == 0x78);
static_assert(offsetof(Context, Rip) == 0xF8);
static_assert(offsetof(Context, FltSave) == 0x100);
static_assert(offsetof(Context, VectorRegister) == 0x300);
static_assert(offsetof(Context, VectorControl) == 0x4A0);
static_assert(sizeof(Context) == 0x4D0);

#else
#error "The kernel runs on ARM64 and x86-64 processors"
#endif

}  // namespace pn
