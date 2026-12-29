// The 32-bit ntdll.dll of the fixture. Its system calls go by way of 64-bit code and the 64-bit stack, as wow64cpu.dll has it.
#include "wow.h"
#define EXPORTED __declspec(dllexport)

EXPORTED void LdrInitializeThunk(void) {}
EXPORTED void KiUserExceptionDispatcher(void) {}
EXPORTED void KiUserApcDispatcher(void) {}
EXPORTED void KiUserCallbackDispatcher(void) {}
EXPORTED void RtlpQueryProcessDebugInformationRemote(void) {}
EXPORTED u8 LdrSystemDllInitBlock[0x400] = {1};

// eax: where to start, ebx: its argument.
__attribute__((used)) static void begin(u32 (*start)(void*), void* param) {
    const u64 args[2] = {0, start(param)};
    nt32(NR_NtTerminateThread, args);
}
EXPORTED __attribute__((naked)) void RtlUserThreadStart(void) {
    __asm__("pushl %ebx\n pushl %eax\n call _begin\n int3");
}
