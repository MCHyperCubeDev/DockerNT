// A 32-bit program under the x64 kernel: its TEB is where FS says, always, and it gets its exceptions and other threads' registers.
#include "wow.h"

static u64 output;
static int failed;
static void say(const char* s) {
    u64 io[2] = {0, 0}, n = 0;
    while (s[n]) ++n;
    NT32(NtWriteFile, output, 0, 0, 0, P(io), P(s), n, 0, 0);
}
static void check(int ok, const char* what) {
    say(ok ? "ok      " : "FAILED  ");
    say(what);
    say("\n");
    failed |= !ok;
}
static u32 fs(u32 at) {
    u32 v;
    __asm__ volatile("movl %%fs:(%1), %0" : "=r"(v) : "r"(at));
    return v;
}
static void watch(volatile struct Seen* seen) { __asm__ volatile("movl %0, %%fs:0x14" ::"r"(seen)); }

static volatile u32 stage;
enum { WORKERS = 6 };
static volatile u32 ready, stop, wrong[WORKERS], tebs[WORKERS];
// Looks at its TEB all the time, while others stop it and look at it, and has exceptions and system calls in between.
static u32 worker(void* p) {
    const u32 me = (u32)p, teb = fs(0x18);
    volatile struct Seen seen = {0};
    watch(&seen);
    tebs[me] = teb;
    __atomic_add_fetch(&ready, 1, __ATOMIC_SEQ_CST);
    for (u32 n = 0; !stop; ++n) {
        for (int i = 0; i < 2000; ++i) wrong[me] += fs(0x18) != teb;
        if (n % 16 == 0) NT32(NtYieldExecution, 0);
        if (n % 16 == 8) {
            seen.code = 0, seen.skip = 2;
            __asm__ volatile("movl (%%eax), %%eax" : : "a"(0x20) : "memory");
            wrong[me] += seen.code != 0xC0000005 || seen.info[1] != 0x20;
        }
    }
    return wrong[me];
}
static u32 spinner(void* p) {
    u32 eax = 1;
    __asm__ volatile("movl $0x12345678, %%esi\n fldpi\n lock incl %1\n 1: pause\n cmpl $0x87654321, %%esi\n jne 1b\n fstp %%st(0)" : "+a"(eax), "+m"(stage) : : "esi");
    return 55;
}
static u64 thread(u32 (*f)(void*), u32 arg) {
    u64 h = 0;
    const u32 s = NT32(NtCreateThreadEx, P(&h), 0x1FFFFF, 0, ~0ull, P(f), arg, 0, 0, 0, 0, 0);
    return s ? 0 : h;
}

u32 entry(u8* peb) {
    output = *(u32*)(*(u8**)(peb + 0x10) + 0x1C);
    say("hello from a 32-bit program under the x64 kernel\n");
    check(fs(0x18) && fs(fs(0) * 0 + 0x18) == *(u32*)(fs(0x18) + 0x18) && fs(0x30) == (u32)peb, "FS leads to its TEB, and that to its PEB");
    const u32 teb = fs(0x18);
    check(NT32(NtClose, 0x12345670) == 0xC0000008 && fs(0x18) == teb, "a system call, and the same TEB afterwards");
    u32 selector;
    __asm__ volatile("movl %%fs, %0" : "=r"(selector));
    if (selector & 4) {  // not without an LDT
        __asm__ volatile("pushl %fs\n popl %fs");
        check(fs(0x18) == teb, "FS can be loaded with what it had");
    }

    volatile struct Seen seen = {0};
    watch(&seen);
    double x = 1.5, y;
    __asm__ volatile("movsd %0, %%xmm5" ::"m"(x) : "xmm5");
    seen.skip = 1;
    __asm__ volatile("int3");
    __asm__ volatile("movsd %%xmm5, %0" : "=m"(y));
    check(seen.code == 0x4000001F && y == 1.5, "a breakpoint, as 32-bit code has it");
    seen.skip = 2;
    __asm__ volatile("xorl %%ecx, %%ecx\n movl $1, %%eax\n cltd\n divl %%ecx" ::: "eax", "ecx", "edx");
    check(seen.code == 0xC0000094, "a division by zero");
    __asm__ volatile("movl %%eax, (%%ecx)" ::"a"(1), "c"(0x20) : "memory");
    check(seen.code == 0xC0000005 && seen.info[0] == 1 && seen.info[1] == 0x20, "an access violation, writing");
    u32 esp;
    __asm__ volatile("movl %%esp, %0" : "=r"(esp));
    check(seen.stack - (esp - 0x1000) < 0x2000 && fs(0x18) == teb, "with its own stack in it, and still the same TEB");

    // As ntdll asks for the stack of a fiber: {node, reserved[3]}, size, zero bits, base.
    u64 fiber[5] = {0, 0, 0x40000, 0, 0x300}, page = 0x1000;
    check(NT32(NtSetInformationProcess, ~0ull, 0x29, P(fiber), sizeof fiber) == 0 && fiber[4] >= 0x10000 && !(fiber[4] & 0xFFFF) &&
              fiber[4] < 0x7FFF0000, "a stack for a fiber");
    u64 top = fiber[4] + 0x3F000;
    check(NT32(NtAllocateVirtualMemory, ~0ull, P(&top), 0, P(&page), 0x1000, 4) == 0 && (*(volatile u32*)(u32)top = 5) == 5, "which can be used");

    const u64 h = thread(spinner, 0);
    while (h && !stage) NT32(NtYieldExecution, 0);
    u32 count = 9;
    static u8 context[0x2CC];
    check(h && NT32(NtSuspendThread, h, P(&count)) == 0 && count == 0, "a thread, suspended in 32-bit code");
    *(u32*)context = 0x1003F;
    check(NT32(NtQueryInformationThread, h, 0x1D, P(context), sizeof context, 0) == 0 && *(u32*)(context + 0xA0) == 0x12345678 &&
              *(u32*)(context + 0xBC) == 0x23 && *(u32*)(context + 0x1C + 28 + 6) == 0x4000C90F, "its registers as they are, and pi in the x87 unit");
    *(u32*)context = 0x10002, *(u32*)(context + 0xA0) = 0x87654321;
    check(NT32(NtSetInformationThread, h, 0x1D, P(context), sizeof context) == 0, "other ones for it");
    check(NT32(NtResumeThread, h, P(&count)) == 0 && NT32(NtWaitForSingleObject, h, 0, 0) == 0, "with which it ends");

    for (int round = 0; round < 3; ++round) {
        u64 all[WORKERS];
        u32 bad = 0, same = 0;
        ready = stop = 0;
        for (u32 i = 0; i < WORKERS; ++i) all[i] = thread(worker, i), bad += !all[i];
        while (!bad && ready < WORKERS) NT32(NtYieldExecution, 0);
        for (int n = 0; n < 300; ++n) {
            const u64 t = all[n % WORKERS];
            bad += NT32(NtSuspendThread, t, 0) != 0;
            *(u32*)context = 0x1003F;
            bad += NT32(NtQueryInformationThread, t, 0x1D, P(context), sizeof context, 0) != 0;
            bad += NT32(NtResumeThread, t, 0) != 0;
        }
        stop = 1;
        for (u32 i = 0; i < WORKERS; ++i) {
            NT32(NtWaitForSingleObject, all[i], 0, 0);
            bad += wrong[i];
            for (u32 k = 0; k < i; ++k) same += tebs[i] == tebs[k];
        }
        check(!bad && !same && fs(0x18) == teb, "six threads keep their own TEBs while they are stopped, fault and call the system");
    }
    NT32(NtTerminateProcess, ~0ull, failed ? 1 : 42);
    return 0;
}
