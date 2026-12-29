// The fixture's own NT: a few services with numbers of our choosing. The kernel learns them from ntdll.dll's stubs, as
// it does with Windows'. 0x14f and 0x150 are numbers that Linux takes for itself, and
// 0x50 and 0x52 are its chdir and rename, which proot looks at before we do (arch/x64/cpu.cpp: hide_service). The programs
// have stubs as hide_service leaves them: STUBS is what it sets.
#pragma once
typedef unsigned long long u64;
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;

#define SERVICE(name, number)                                              \
    __attribute__((naked)) EXPORTED u64 name() {                           \
        __asm__(".byte 0x4C, 0x8B, 0xD1\n movl $" #number " + " STUBS ", %eax\n syscall\n ret"); \
    }
#define SERVICES                              \
    SERVICE(NtClose, 0x11)                    \
    SERVICE(NtWriteFile, 0x12)                \
    SERVICE(NtTerminateProcess, 0x52)         \
    SERVICE(NtContinue, 0x14)                 \
    SERVICE(NtAllocateVirtualMemory, 0x15)    \
    SERVICE(NtProtectVirtualMemory, 0x16)     \
    SERVICE(NtCreateThreadEx, 0x17)           \
    SERVICE(NtWaitForSingleObject, 0x18)      \
    SERVICE(NtTerminateThread, 0x50)          \
    SERVICE(NtQueueApcThread, 0x1a)           \
    SERVICE(NtTestAlert, 0x1b)                \
    SERVICE(NtSuspendThread, 0x1c)            \
    SERVICE(NtResumeThread, 0x1d)             \
    SERVICE(NtGetContextThread, 0x1e)         \
    SERVICE(NtCallbackReturn, 0x1f)           \
    SERVICE(NtYieldExecution, 0x20)           \
    SERVICE(NtCreateIoCompletion, 0x21)       \
    SERVICE(NtSetIoCompletion, 0x22)          \
    SERVICE(NtRemoveIoCompletion, 0x23)       \
    SERVICE(NtCreateJobObject, 0x24)          \
    SERVICE(NtSetInformationJobObject, 0x25)  \
    SERVICE(NtAssignProcessToJobObject, 0x26) \
    SERVICE(NtQueryInformationThread, 0x27)   \
    SERVICE(NtSetInformationThread, 0x28)     \
    SERVICE(NtSetInformationProcess, 0x29)    \
    SERVICE(NtCreateFile, 0x2a)               \
    SERVICE(NtSetEvent, 0x14f)                \
    SERVICE(NtResetEvent, 0x150)
