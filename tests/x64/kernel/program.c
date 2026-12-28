// Runs under the kernel itself, with ntdll.c for Windows' ntdll: system calls with many arguments, floating point
// state, exceptions, APCs, threads, and another thread's registers.
#define EXPORTED static
#define STUBS "0x10000"
#include "services.h"
SERVICES
typedef u64 (*Call)();
#define NT(f) ((Call)(void*)f)

static u64 output;
static int failed;

static void say(const char* s) {
    u64 io[2] = {0, 0}, n = 0;
    while (s[n]) ++n;
    NT(NtWriteFile)(output, 0ull, 0ull, 0ull, io, s, n, 0ull, 0ull);
}
static void check(int ok, const char* what) {
    say(ok ? "ok      " : "FAILED  ");
    say(what);
    say("\n");
    failed |= !ok;
}

static volatile u32 seen_code;
static volatile u64 seen_info[2], seen_at;
#define RIP(c) (*(u64*)((u8*)(c) + 0xF8))
#define RSP(c) (*(u64*)((u8*)(c) + 0x98))
static int handler(u32* record, void* context) {
    seen_code = record[0];
    seen_at = *(u64*)(record + 4);
    seen_info[0] = *(u64*)(record + 8);
    seen_info[1] = *(u64*)(record + 10);
    if (*(u8*)seen_at == 0xCC) RIP(context) = seen_at + 1;
    else if (seen_code == 0xC0000094) RIP(context) = seen_at + 2;  // div ecx
    else RIP(context) = seen_at + 3;                               // movq (reg), reg and back
    return 1;
}
static void handle_exceptions(void) {
    __asm__("movq %0, %%gs:0x28" ::"r"((u64)handler));
}

static volatile u64 apc_sum;
static void apc(u64 a, u64 b, u64 c, void* context) { apc_sum = a * 100 + b * 10 + c; }

static volatile u32 stage;
static u32 worker(void* p) {
    handle_exceptions();
    volatile u64* bad = (volatile u64*)16;
    __asm__ volatile("movq %%rax, (%0)" ::"r"(bad) : "memory");
    __atomic_store_n(&stage, seen_code == 0xC0000005 ? 1 : 100, __ATOMIC_SEQ_CST);
    register u64 mark __asm__("r14") = 0x1234567812345678ull;
    while (__atomic_load_n(&stage, __ATOMIC_SEQ_CST) != 2) __asm__ volatile("pause" : "+r"(mark));
    return 77;
}

u32 entry(u8* peb) {
    output = *(u64*)(*(u8**)(peb + 0x20) + 0x28);
    say("hello from a Windows program under the x64 kernel\n");

    u64 at = 0, size = 0x3000;
    check((u32)NT(NtAllocateVirtualMemory)(~0ull, &at, 0ull, &size, 0x3000ull, 4ull) == 0 && at, "NtAllocateVirtualMemory");
    *(volatile u64*)(at + 0x2000) = 5;
    check(*(volatile u64*)(at + 0x2000) == 5 && size == 0x3000, "its memory can be written");

    double x = 1.5;
    __asm__ volatile("movsd %1, %%xmm9\n" : "=m"(x) : "m"(x) : "xmm9");
    NT(NtYieldExecution)();
    double y;
    __asm__ volatile("movsd %%xmm9, %0" : "=m"(y));
    check(y == 1.5, "a system call keeps xmm9");

    check((u32)NT(NtClose)(0x12345670ull) == 0xC0000008, "NtClose of nothing: STATUS_INVALID_HANDLE");

    handle_exceptions();
    __asm__ volatile("int3");
    check(seen_code == 0x80000003, "a breakpoint");
    __asm__ volatile("xorl %%ecx, %%ecx\n movl $1, %%eax\n cltd\n divl %%ecx" ::: "rax", "rcx", "rdx");
    check(seen_code == 0xC0000094, "a division by zero");
    volatile u64* bad = (volatile u64*)32;
    __asm__ volatile("movq (%0), %%rax" ::"r"(bad) : "rax");
    check(seen_code == 0xC0000005 && seen_info[0] == 0 && seen_info[1] == 32, "an access violation, reading");
    __asm__ volatile("movq %%rax, (%0)" ::"r"(bad) : "memory");
    check(seen_code == 0xC0000005 && seen_info[0] == 1 && seen_info[1] == 32, "an access violation, writing");
    bad = (volatile u64*)0x8000000000000000ull;
    __asm__ volatile("movq (%0), %%rax" ::"r"(bad) : "rax");
    check(seen_code == 0xC0000005 && seen_info[1] == ~0ull, "an access violation, no address");

    check((u32)NT(NtQueueApcThread)(~1ull, apc, 1ull, 2ull, 3ull) == 0, "NtQueueApcThread");
    NT(NtTestAlert)();
    check(apc_sum == 123, "the APC ran with its arguments");

    u64 thread = 0;
    u32 s = (u32)NT(NtCreateThreadEx)(&thread, 0x1FFFFFull, 0ull, ~0ull, worker, 0ull, 0ull, 0ull, 0ull, 0ull, 0ull);
    check(s == 0 && thread, "NtCreateThreadEx");
    while (!__atomic_load_n(&stage, __ATOMIC_SEQ_CST)) NT(NtYieldExecution)();
    check(stage == 1, "an exception in another thread");
    u32 before = 9;
    check((u32)NT(NtSuspendThread)(thread, &before) == 0 && before == 0, "NtSuspendThread");
    static __attribute__((aligned(16))) u8 context[0x4D0];
    *(u32*)(context + 0x30) = 0x10000B;
    check((u32)NT(NtGetContextThread)(thread, context) == 0 && *(u64*)(context + 0xE8) == 0x1234567812345678ull, "its registers");
    check((u32)NT(NtResumeThread)(thread, &before) == 0 && before == 1, "NtResumeThread");
    __atomic_store_n(&stage, 2, __ATOMIC_SEQ_CST);
    check((u32)NT(NtWaitForSingleObject)(thread, 0ull, 0ull) == 0, "it ended");

    // A thread of the kernel passes a job's messages on to the port that this thread is using all the while.
    enum { JOBS = 400 };
    u64 port = 0, wrong = 0, told = 0, own = 0, posted = 0;
    check((u32)NT(NtCreateIoCompletion)(&port, 0x1F0003ull, 0ull, 0ull) == 0, "NtCreateIoCompletion");
    for (u64 i = 0; i < JOBS; ++i) {
        u64 job = 0, to[2] = {7, port};
        wrong += (u32)NT(NtCreateJobObject)(&job, 0x1F001Full, 0ull) != 0;
        wrong += (u32)NT(NtSetInformationJobObject)(job, 7ull, to, 16ull) != 0;
        wrong += (u32)NT(NtAssignProcessToJobObject)(job, ~0ull) != 0;
        for (int k = 0; k < 50; ++k, ++posted) wrong += (u32)NT(NtSetIoCompletion)(port, 8ull, 0ull, 0ull, 0ull) != 0;
        for (int k = 0; k < 50; ++k) {
            u64 key = 0, value = 0, io[2], now = 0;
            if ((u32)NT(NtRemoveIoCompletion)(port, &key, &value, io, &now) != 0) break;
            told += key == 7, own += key == 8;
        }
    }
    for (;;) {
        u64 key = 0, value = 0, io[2];
        long long second = -10000000;
        if ((u32)NT(NtRemoveIoCompletion)(port, &key, &value, io, &second) != 0) break;
        told += key == 7, own += key == 8;
    }
    check(!wrong && told == JOBS && own == posted, "every message of 400 jobs came to their port, and what was posted there");
    NT(NtTerminateProcess)(~0ull, failed ? 1ull : 42ull);
    return 0;
}
