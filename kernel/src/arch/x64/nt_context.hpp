// Windows AMD64 CONTEXT layout (public WinNT architecture ABI).
#pragma once
#include <cstddef>
#include <cstdint>
namespace pn::x64 {
using u16=std::uint16_t;using u32=std::uint32_t;using u64=std::uint64_t;
struct alignas(16) Context {
    u64 Home[6];
    u32 ContextFlags,MxCsr;
    u16 SegCs,SegDs,SegEs,SegFs,SegGs,SegSs;
    u32 EFlags;
    u64 Dr0,Dr1,Dr2,Dr3,Dr6,Dr7;
    u64 Rax,Rcx,Rdx,Rbx;
    union {u64 Rsp;u64 Sp;};
    u64 Rbp,Rsi,Rdi,R8,R9,R10,R11,R12,R13,R14,R15;
    union {u64 Rip;u64 Pc;};
    alignas(16) std::uint8_t FltSave[512]; // XSAVE_FORMAT legacy FXSAVE area
    struct {u64 lo,hi;} VectorRegister[26];
    u64 VectorControl,DebugControl,LastBranchToRip,LastBranchFromRip,LastExceptionToRip,LastExceptionFromRip;
};
static_assert(sizeof(Context)==0x4d0);
static_assert(offsetof(Context,ContextFlags)==0x30 && offsetof(Context,Rax)==0x78 && offsetof(Context,Rsp)==0x98 && offsetof(Context,Rip)==0xf8);
static_assert(offsetof(Context,FltSave)==0x100 && offsetof(Context,VectorRegister)==0x300 && offsetof(Context,VectorControl)==0x4a0);
inline constexpr u32 CONTEXT_AMD64=0x00100000, CONTEXT_CONTROL=CONTEXT_AMD64|1, CONTEXT_INTEGER=CONTEXT_AMD64|2, CONTEXT_SEGMENTS=CONTEXT_AMD64|4,
    CONTEXT_FLOATING_POINT=CONTEXT_AMD64|8, CONTEXT_DEBUG_REGISTERS=CONTEXT_AMD64|16, CONTEXT_FULL=CONTEXT_CONTROL|CONTEXT_INTEGER|CONTEXT_FLOATING_POINT;
}
