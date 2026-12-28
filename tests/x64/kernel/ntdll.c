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

EXPORTED void LdrInitializeThunk(void* context, u64 base) {
    extern char __ImageBase;
    if (base != (u64)&__ImageBase || ((u64)context & 15)) end(0xE0000001);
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
