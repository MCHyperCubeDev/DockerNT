// What the 32-bit fixtures share: a system call from 32-bit code.
#pragma once
typedef unsigned long long u64;
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;
enum {
    NR_NtWriteFile = 0x12, NR_NtTerminateProcess = 0x52, NR_NtProtectVirtualMemory = 0x16, NR_NtAllocateVirtualMemory = 0x15,
    NR_NtCreateThreadEx = 0x17, NR_NtWaitForSingleObject = 0x18, NR_NtTerminateThread = 0x50, NR_NtSuspendThread = 0x1c,
    NR_NtResumeThread = 0x1d, NR_NtYieldExecution = 0x20, NR_NtClose = 0x11, NR_NtQueryInformationThread = 0x27,
    NR_NtSetInformationThread = 0x28, NR_NtSetInformationProcess = 0x29
};

// nt32(number, args): 11 arguments of 64 bits each are always there to read.
__attribute__((naked, used, noinline)) static u32 nt32_(u32 number, const u64* args) {
    __asm__(
        "pushl %ebp\n pushl %ebx\n pushl %esi\n pushl %edi\n"
        "movl 20(%esp), %eax\n movl 24(%esp), %esi\n orl $0x10000, %eax\n"
        "ljmp $0x33, $1f\n"
        "1: .code64\n"
        "movl %esp, %ebx\n"
        "movq %gs:0x1480, %rsp\n"  // WOW64_TLS_STACKPTR64
        "subq $0x68, %rsp\n"
        "movq (%rsi), %r10\n movq 8(%rsi), %rdx\n movq 16(%rsi), %r8\n movq 24(%rsi), %r9\n"
        "movq 32(%rsi), %rcx\n movq %rcx, 0x28(%rsp)\n movq 40(%rsi), %rcx\n movq %rcx, 0x30(%rsp)\n"
        "movq 48(%rsi), %rcx\n movq %rcx, 0x38(%rsp)\n movq 56(%rsi), %rcx\n movq %rcx, 0x40(%rsp)\n"
        "movq 64(%rsi), %rcx\n movq %rcx, 0x48(%rsp)\n movq 72(%rsi), %rcx\n movq %rcx, 0x50(%rsp)\n"
        "movq 80(%rsi), %rcx\n movq %rcx, 0x58(%rsp)\n"
        "syscall\n"
        "movl %ebx, %esp\n"
        "subq $16, %rsp\n movl $2f, (%rsp)\n movl $0x23, 4(%rsp)\n ljmp *(%rsp)\n"
        "2: .code32\n"
        "addl $16, %esp\n"
        "popl %edi\n popl %esi\n popl %ebx\n popl %ebp\n ret\n");
}
static u32 nt32(u32 number, const u64* args) {
    u64 all[11] = {0};
    static const u8 counts[] = {[0x11] = 1, [0x12] = 9, [0x52] = 2, [0x15] = 6, [0x16] = 5, [0x17] = 11, [0x18] = 3, [0x50] = 2, [0x1c] = 2,
                                [0x1d] = 2, [0x27] = 5, [0x28] = 4, [0x29] = 4};
    for (u32 i = 0; i < counts[number]; ++i) all[i] = args[i];
    return nt32_(number, all);
}
#define P(p) ((u64)(u32)(p))
#define NT32(name, ...) nt32(NR_##name, (const u64[]){__VA_ARGS__})
// What the 64-bit fixture leaves of an exception, where TEB32.ArbitraryUserPointer leads.
struct Seen {
    u32 skip;  // in: how far to go on behind the instruction
    u32 code, at, info[2], stack;
};
