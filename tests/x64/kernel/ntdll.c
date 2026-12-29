// A stand-in for ntdll.dll with the entry points the kernel goes to, and nothing of Windows'. It checks what the kernel
// puts on the stack for each of them.
#define EXPORTED __declspec(dllexport)
#define STUBS "0"
#include "services.h"
SERVICES

typedef u64 (*Call)();
#define NT(f) ((Call)(void*)f)

// The program's handler is in a slot of the TEB that nothing else here uses (ArbitraryUserPointer).
static u64 slot(void) {
    u64 v;
    __asm__("movq %%gs:0x28, %0" : "=r"(v));
    return v;
}

static __attribute__((noreturn)) void end(u32 status) {
    for (;;) NT(NtTerminateProcess)(~0ull, (u64)status);
}

// A thread of a 32-bit program has a slot with {flags, machine} and a WOW64_CONTEXT. This goes on with that, as wow64cpu.dll does.
static u8* cpu_area(void) {
    u8* v;
    __asm__("movq %%gs:0x1488, %0" : "=r"(v));
    return v;
}
static __attribute__((noreturn)) void run_x86(u8* c) {
    if (((u64)c & 15) != 4 || *(u16*)(c - 2) != 0x14C || *(u32*)(c + 0xBC) != 0x23) end(0xE0000009);
    u64 frame[5] = {*(u32*)(c + 0xB8), 0x23, *(u32*)(c + 0xC0), *(u32*)(c + 0xC4), 0x2B};
    __asm__ volatile("movl $0x2B, %%ecx\n movw %%cx, %%gs\n"  // which takes the TEB away
                     "movl $0x53, %%ecx\n movw %%cx, %%fs\n"  // which only Windows has
                     "movl $0x53, -8(%%rsp)\n movw -8(%%rsp), %%fs\n pushq $0x53\n popq %%gs\n"
                     "leaq -0x100(%%rsp), %%rcx\n andq $-16, %%rcx\n movq %%rcx, %%gs:0x1480\n"
                     "movq %0, %%rsp\n iretq" ::"r"(frame), "a"(*(u32*)(c + 0xB0)), "b"(*(u32*)(c + 0xA4)) : "rcx", "memory");
    __builtin_unreachable();
}

EXPORTED void LdrInitializeThunk(void* context, u64 base) {
    extern char __ImageBase;
    if (base != (u64)&__ImageBase || ((u64)context & 15)) end(0xE0000001);
    if (cpu_area()) run_x86(cpu_area() + 4);
    NT(NtContinue)(context, 1ull);
    end(0xE0000002);
}

EXPORTED void RtlUserThreadStart(u32 (*start)(void*), void* param) {
    if (((u64)__builtin_frame_address(0) & 15) != 0) end(0xE0000003);
    // Linux must not take these two for its own: STATUS_INVALID_HANDLE is the kernel's answer.
    if ((u32)NT(NtSetEvent)(0x12345670ull, 0ull) != 0xC0000008 || (u32)NT(NtResetEvent)(0x12345670ull, 0ull) != 0xC0000008) end(0xE0000008);
    NT(NtTerminateThread)(0ull, (u64)start(param));
    end(0xE0000004);
}

__attribute__((used)) static void on_exception(u8* sp) {
    u32* record = (u32*)(sp + 0x4F0);
    if (*(u16*)(sp + 0x38) == 0x23) {  // from 32-bit code: struct Seen of wow.h
        u32* seen;
        __asm__("movq %%gs:0x30, %0" : "=r"(seen));
        seen = (u32*)(u64)seen[(0x2000 + 0x14) / 4];
        if (!seen || *(u64*)(sp + 0x98) >> 32) end(0xE000000A);
        seen[1] = record[0], seen[2] = record[4], seen[3] = record[8], seen[4] = record[10], seen[5] = *(u32*)(sp + 0x98);
        *(u64*)(sp + 0xF8) += seen[0];
        NT(NtContinue)(sp, 0ull);
        end(0xE000000B);
    }
    u64 handler = slot();
    if (!handler || !((int (*)(void*, void*))handler)(record, sp)) end(record[0]);
    NT(NtContinue)(sp, 0ull);
    end(0xE0000005);
}
EXPORTED __attribute__((naked)) void KiUserExceptionDispatcher(void) {
    __asm__("movq %rsp, %rcx\n subq $0x20, %rsp\n call on_exception\n int3");
}

__attribute__((used)) static void on_apc(u64* context) {
    ((void (*)(u64, u64, u64, void*))context[3])(context[0], context[1], context[2], context);
    NT(NtContinue)(context, 1ull);
    end(0xE0000006);
}
EXPORTED __attribute__((naked)) void KiUserApcDispatcher(void) {
    __asm__("movq %rsp, %rcx\n subq $0x20, %rsp\n call on_apc\n int3");
}
EXPORTED void KiUserCallbackDispatcher(void) { end(0xE0000007); }
EXPORTED u8 LdrSystemDllInitBlock[0x400] = {1};
