// AMD64 Linux native NT backend. Thread and process lifecycle follows PocketNT
// trap.cpp; register frames, entry and syscall handling are x86-64 specific.
#include <algorithm>
#include <asm/prctl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <cstdio>
#include <string>
#include <semaphore.h>
#include <vector>
#include <unordered_map>
#include "debug.hpp"
#include "console.hpp"
#include "image.hpp"
#include "spawn.hpp"
#include "nt/power.hpp"
#include "ke.hpp"
#include "log.hpp"
#include "syscall.hpp"
#include "vm.hpp"
#include "win32k/session.hpp"
#ifndef SS_AUTODISARM
#define SS_AUTODISARM (1U << 31)
#endif
extern "C" [[noreturn]] void pn_x64_enter_context(const pn::Context* ctx);
namespace pn {
thread_local Thread* t_self = nullptr;
NtdllEntry g_ntdll;

static std::shared_ptr<Process> g_process = std::make_shared<Process>();
Process& process() { return *g_process; }
std::shared_ptr<Process> process_ref() { return g_process; }

static std::vector<std::pair<u64, u64>> g_host_text;  // executable host ranges

static bool host_pc(u64 pc) {
    for (auto& [a, b] : g_host_text)
        if (pc >= a && pc < b) return true;
    return false;
}

// Linux ucontext <-> real Windows AMD64 CONTEXT (0x4d0 bytes).
void context_from_uc(const ucontext_t* u,Context& c) {
    std::memset(&c,0,sizeof(c)); c.ContextFlags=CONTEXT_FULL;
    const auto* g=u->uc_mcontext.gregs;
    c.Rax=g[REG_RAX];c.Rcx=g[REG_RCX];c.Rdx=g[REG_RDX];c.Rbx=g[REG_RBX];c.Rsp=g[REG_RSP];
    c.Rbp=g[REG_RBP];c.Rsi=g[REG_RSI];c.Rdi=g[REG_RDI];c.R8=g[REG_R8];c.R9=g[REG_R9];c.R10=g[REG_R10];c.R11=g[REG_R11];
    c.R12=g[REG_R12];c.R13=g[REG_R13];c.R14=g[REG_R14];c.R15=g[REG_R15];c.Rip=g[REG_RIP];c.EFlags=static_cast<u32>(g[REG_EFL]);
    c.SegCs=0x33;c.SegSs=0x2b;
    if(auto* fp=u->uc_mcontext.fpregs){std::memcpy(c.FltSave,fp,sizeof(c.FltSave));c.MxCsr=fp->mxcsr;}
}
static void merge_context(const Context& from,Context& to) {
    const u32 f=from.ContextFlags;
    if((f&CONTEXT_INTEGER)==CONTEXT_INTEGER){
        to.Rax=from.Rax;to.Rcx=from.Rcx;to.Rdx=from.Rdx;to.Rbx=from.Rbx;to.Rbp=from.Rbp;to.Rsi=from.Rsi;to.Rdi=from.Rdi;
        to.R8=from.R8;to.R9=from.R9;to.R10=from.R10;to.R11=from.R11;to.R12=from.R12;to.R13=from.R13;to.R14=from.R14;to.R15=from.R15;
    }
    if((f&CONTEXT_CONTROL)==CONTEXT_CONTROL){to.Rsp=from.Rsp;to.Rip=from.Rip;to.EFlags=from.EFlags;to.SegCs=from.SegCs;to.SegSs=from.SegSs;}
    if((f&CONTEXT_FLOATING_POINT)==CONTEXT_FLOATING_POINT){std::memcpy(to.FltSave,from.FltSave,sizeof(to.FltSave));to.MxCsr=from.MxCsr;}
}
void context_to_uc(const Context& c,ucontext_t* u) {
    auto* g=u->uc_mcontext.gregs;const u32 f=c.ContextFlags;
    if((f&CONTEXT_INTEGER)==CONTEXT_INTEGER){
        g[REG_RAX]=c.Rax;g[REG_RCX]=c.Rcx;g[REG_RDX]=c.Rdx;g[REG_RBX]=c.Rbx;g[REG_RBP]=c.Rbp;g[REG_RSI]=c.Rsi;g[REG_RDI]=c.Rdi;
        g[REG_R8]=c.R8;g[REG_R9]=c.R9;g[REG_R10]=c.R10;g[REG_R11]=c.R11;g[REG_R12]=c.R12;g[REG_R13]=c.R13;g[REG_R14]=c.R14;g[REG_R15]=c.R15;
    }
    if((f&CONTEXT_CONTROL)==CONTEXT_CONTROL){g[REG_RSP]=c.Rsp;g[REG_RIP]=c.Rip;const u64 user_mask=0xCD5;g[REG_EFL]=(g[REG_EFL]&~user_mask)|(c.EFlags&user_mask);}
    if((f&CONTEXT_FLOATING_POINT)==CONTEXT_FLOATING_POINT && u->uc_mcontext.fpregs){
        auto* fp=u->uc_mcontext.fpregs;std::memcpy(fp,c.FltSave,sizeof(c.FltSave));fp->mxcsr=c.MxCsr&0xffff;
    }
}
static void init_context(Context& ctx,u64 entry,u64 param,u64 stack){
    ctx={};ctx.ContextFlags=CONTEXT_FULL;ctx.Rip=g_ntdll.RtlUserThreadStart;
    ctx.Rcx=entry;ctx.Rdx=param;ctx.Rsp=align_down(stack-0x30,16)+8;ctx.EFlags=0x202;ctx.SegCs=0x33;ctx.SegSs=0x2b;ctx.MxCsr=0x1f80;
    const u16 fcw=0x27f;std::memcpy(ctx.FltSave,&fcw,sizeof(fcw));std::memcpy(ctx.FltSave+0x18,&ctx.MxCsr,sizeof(ctx.MxCsr));
}
void dump_state(ucontext_t* u,u64 addr){
    Context c;context_from_uc(u,c);
    logf("[x64] RIP=%llx RSP=%llx RAX=%llx RCX=%llx RDX=%llx R8=%llx R9=%llx RBP=%llx fault=%llx",(unsigned long long)c.Rip,(unsigned long long)c.Rsp,(unsigned long long)c.Rax,(unsigned long long)c.Rcx,(unsigned long long)c.Rdx,(unsigned long long)c.R8,(unsigned long long)c.R9,(unsigned long long)c.Rbp,(unsigned long long)addr);
}
void raise_exception(ucontext_t* uc,const ExceptionRecord& rec){
    // Full Windows exception-frame construction is a subsequent milestone.
    // Terminate on unhandled native exceptions rather than pretending success.
    logf("[x64] unhandled exception %08x at %llx",rec.ExceptionCode,(unsigned long long)rec.ExceptionAddress);
    dump_state(uc,rec.ExceptionAddress);exit_process(rec.ExceptionCode);
}
bool deliver_apc(ucontext_t*,u32){return false;} // Native APC dispatch frame pending.
static void on_fault(int sig,siginfo_t* si,void* raw){
    auto* uc=static_cast<ucontext_t*>(raw);auto pc=static_cast<u64>(uc->uc_mcontext.gregs[REG_RIP]);
    if(host_pc(pc)) {logf("[x64] host fault signal %d",sig);dump_state(uc,reinterpret_cast<u64>(si->si_addr));_exit(1);}
    ExceptionRecord r{};r.ExceptionAddress=pc;r.ExceptionCode=sig==SIGILL?st::ILLEGAL_INSTRUCTION:sig==SIGFPE?st::INTEGER_DIVIDE_BY_ZERO:sig==SIGTRAP?st::BREAKPOINT:st::ACCESS_VIOLATION;
    if(sig==SIGSEGV||sig==SIGBUS){r.NumberParameters=2;r.ExceptionInformation[0]=(uc->uc_mcontext.gregs[REG_ERR]&16)?8:(uc->uc_mcontext.gregs[REG_ERR]&2)?1:0;r.ExceptionInformation[1]=reinterpret_cast<u64>(si->si_addr);}
    raise_exception(uc,r);
}
struct Thread::Callout {
    sigjmp_buf back;
    std::vector<u8> out;
    NTSTATUS status = st::SUCCESS;
};
constexpr size_t kAltStack=512*1024;
static void set_signal_stack(void* p){stack_t s{};s.ss_sp=p;s.ss_size=kAltStack;s.ss_flags=SS_AUTODISARM;if(sigaltstack(&s,nullptr))fatal("sigaltstack: %s",strerror(errno));}

static bool prepare_callback_stack(Thread* th) {
    if(!th || th->callouts.size()>=64)return false;
    while(th->callout_stacks.size()<=th->callouts.size()){
        void* p=mmap(nullptr,kAltStack,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if(p==MAP_FAILED)return false;
        th->callout_stacks.push_back(p);
    }
    return true;
}

static void run_callout(Call& c,Context& entry,Thread::Callout& co) {
    Thread* th=c.th;
    const auto depth=th->callouts.size();
    th->callouts.push_back(&co);
    const u32 locked=win32k::user_unlock_all();
    ucontext_t* previous=th->in_call.exchange(nullptr);
    // Each nested call has its own SIGSYS stack. The outer handler's original
    // ucontext and signal frame remain intact until the syscall returns.
    if(sigsetjmp(co.back,1)==0){
        set_signal_stack(th->callout_stacks[depth]);
        pn_x64_enter_context(&entry);
    }
    th->in_call.store(previous);
    win32k::user_relock(locked);
    th->callouts.pop_back();
}

// Native AMD64 dispatcher ABI: 32 bytes of home space, followed by the
// argument pointer, length and callback ordinal; then the interrupted machine
// frame. Layout cross-checked against the publicly documented Wine x64
// dispatcher (dlls/ntdll/signal_x86_64.c). Execution uses Microsoft's ntdll.
struct CallbackFrame {
    u64 home[4];
    u64 buffer;
    u32 length, ordinal;
    u64 rip, cs, flags, rsp, ss;
};
static_assert(offsetof(CallbackFrame,buffer)==0x20 && offsetof(CallbackFrame,rip)==0x30 &&
              offsetof(CallbackFrame,rsp)==0x48 && sizeof(CallbackFrame)==0x58);

NTSTATUS user_callback(Call& c,u32 api,const void* in,u32 len,std::vector<u8>* out) {
    if(!c.th || !g_ntdll.KiUserCallbackDispatcher)return st::NOT_SUPPORTED;
    if(c.th->callouts.size()>=64)return st::STACK_OVERFLOW;
    if(!prepare_callback_stack(c.th))return st::NO_MEMORY;
    const u64 need=0x80+align_up(u64{len},16);
    if(c.sp()<need+32)return st::STACK_OVERFLOW;
    const u64 sp=align_down(c.sp()-need,16);
    if(!AddressSpace::get().writable(sp-8,need+8))return st::STACK_OVERFLOW;
    Context entry;context_from_uc(c.uc,entry);
    CallbackFrame frame{};
    frame.buffer=sp+0x60;frame.length=len;frame.ordinal=api;
    frame.rip=entry.Rip;frame.cs=entry.SegCs;frame.flags=entry.EFlags;frame.rsp=entry.Rsp;frame.ss=entry.SegSs;
    std::memcpy(gp<void>(sp),&frame,sizeof(frame));
    if(len)std::memcpy(gp<void>(frame.buffer),in,len);
    entry.Rsp=sp;entry.Rip=g_ntdll.KiUserCallbackDispatcher;
    auto co=std::make_unique<Thread::Callout>();
    run_callout(c,entry,*co);
    if(out)*out=std::move(co->out);
    return co->status;
}

// Return bridge for direct guest calls. Store the function's RAX result in a
// separate stack slot and invoke the real NtCallbackReturn using the x64 ABI.
static u64 guest_return_stub() {
    static const u64 stub=[]{
        const u64 svc=pe_export(g_ntdll.base,"NtCallbackReturn");
        if(!svc)fatal("ntdll has no NtCallbackReturn");
        u64 base=0,size=kPage;
        auto& as=AddressSpace::get();
        if(!nt_success(as.allocate(base,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)))fatal("no memory for the guest call stub");
        u8 code[]={
            0x48,0x83,0xec,0x30,                  // sub rsp, 30h
            0x48,0x89,0x44,0x24,0x20,             // mov [rsp+20h], rax
            0x48,0x8d,0x4c,0x24,0x20,             // lea rcx, [rsp+20h]
            0xba,0x08,0x00,0x00,0x00,             // mov edx, 8
            0x45,0x31,0xc0,                       // xor r8d, r8d
            0x48,0xb8,0,0,0,0,0,0,0,0,           // mov rax, svc
            0xff,0xd0,0xcc                       // call rax; int3
        };
        std::memcpy(code+24,&svc,8);
        std::memcpy(gp<void>(base),code,sizeof(code));
        u32 old=0;
        if(!nt_success(as.protect(base,size,PAGE_EXECUTE_READ,old)))fatal("cannot protect guest call stub");
        return base;
    }();
    return stub;
}

u64 guest_call(Call& c,u64 fn,std::initializer_list<u64> args) {
    if(!c.th || !fn || args.size()>8 || !prepare_callback_stack(c.th))return 0;
    if(c.sp()<0x200)return 0;
    // As at the entry of an ordinary Microsoft ABI function: RSP % 16 == 8,
    // return address at RSP and up to eight arguments with home space.
    const u64 sp=align_down(c.sp()-0x100,16)+8;
    if(!AddressSpace::get().writable(sp-8,0x80))return 0;
    Context entry;context_from_uc(c.uc,entry);
    entry.Rip=fn;entry.Rsp=sp;
    *gp<u64>(sp)=guest_return_stub();
    u64* regs[]={&entry.Rcx,&entry.Rdx,&entry.R8,&entry.R9};
    size_t i=0;
    for(u64 arg:args){
        if(i<4)*regs[i]=arg;
        else *gp<u64>(sp+0x28+8*(i-4))=arg;
        ++i;
    }
    auto co=std::make_unique<Thread::Callout>();
    run_callout(c,entry,*co);
    u64 result=0;
    if(co->out.size()==sizeof result)std::memcpy(&result,co->out.data(),sizeof result);
    return result;
}

NTSYS(NtCallbackReturn){
    if(!c.th || c.th->callouts.empty())return st::NO_CALLBACK_ACTIVE;
    auto* co=c.th->callouts.back();
    const u64 p=c.arg(0);const u32 n=c.arg32(1);
    co->status=static_cast<NTSTATUS>(c.arg32(2));
    if(p && n && AddressSpace::get().readable(p,n))co->out.assign(gp<u8>(p),gp<u8>(p)+n);
    siglongjmp(co->back,1);
}
extern "C" char __executable_start;
void log_own_stack(ucontext_t* u){logf("[x64] thread %d pc %llx",gettid(),(unsigned long long)u->uc_mcontext.gregs[REG_RIP]);}
static std::atomic<int> g_stop_seen{0};
static bool stopped() {
    u64 by = process().exiting.load(std::memory_order_relaxed);
    return by && t_self && t_self->tid != by;
}
[[noreturn]] static void park() {
    for (;;) pause();
}

void stop_other_threads() {
    u64 none = 0;
    if (!process().exiting.compare_exchange_strong(none, t_self->tid) && none != t_self->tid) park();
    int asked = 0;
    auto all = live_threads();
    for (auto& th : all)
        if (th.get() != t_self && !th->remote && syscall(SYS_tkill, static_cast<pid_t>(th->tid / 8), SIGUSR1) == 0) ++asked;
    for (int i = 0; i < 200 && g_stop_seen.load() < asked; ++i) usleep(500);
    for (auto& th : all) {
        if (th.get() == t_self || th->remote) continue;
        ke::thread_ended(th->tid);
        std::lock_guard lk(wait_mutex());
        th->exit_status = process().exit_status;
        th->exited = true;
        wake_waiters();
    }
}

static void update_control(Thread& th) { th.control.store(th.suspend_count > 0 || th.ending || th.set_context ? 1 : 0); }

static void obey(Thread* th,ucontext_t* uc){
    {std::unique_lock lk(wait_mutex());th->halted=uc;wait_cv().notify_all();while(th->suspend_count>0&&!th->ending)wait_cv().wait(lk);th->halted=nullptr;if(th->set_context){context_to_uc(*th->set_context,uc);th->set_context.reset();}update_control(*th);}
    if(th->ending)exit_current_thread(th->ending_status);
}

// Until the thread is where it cannot run its program any more. wait_mutex() held; false if it did not get there.
static bool stop_thread(Thread& th, std::unique_lock<std::mutex>& lk, int ms) {
    for (int i = 0; i < ms; ++i) {
        // A thread that is suspended from the start has not registered a context yet.
        const ucontext_t* call = th.in_call.load();
        if (th.exited || th.halted || call || !th.started) return true;
        // Between two system calls: the signal finds it in its program, or misses and is sent again.
        syscall(SYS_tkill, static_cast<pid_t>(th.tid / 8), SIGUSR1);
        wait_cv().wait_for(lk, std::chrono::milliseconds(1));
    }
    return th.exited || th.halted || th.in_call.load();
}

NTSTATUS suspend_thread(Thread& th, u32& previous) {
    std::unique_lock lk(wait_mutex());
    if (th.exited || th.ending) return st::THREAD_IS_TERMINATING;
    previous = static_cast<u32>(th.suspend_count);
    if (th.suspend_count >= 127) return st::SUSPEND_COUNT_EXCEEDED;
    ++th.suspend_count;
    update_control(th);
    // The caller itself stops at the end of this call.
    if (&th != t_self && !stop_thread(th, lk, 1000)) PN_INFO("[thread] %llu does not stop", (unsigned long long)th.tid);
    return st::SUCCESS;
}

NTSTATUS resume_thread(Thread& th, u32& previous) {
    std::lock_guard lk(wait_mutex());
    previous = static_cast<u32>(th.suspend_count);
    if (th.suspend_count > 0 && --th.suspend_count == 0) {
        update_control(th);
        wake_waiters();
    }
    return st::SUCCESS;
}

static bool current_context(Thread& th, Context& out) {
    const ucontext_t* uc = th.halted ? th.halted : th.in_call.load();
    if (uc) context_from_uc(uc, out);
    else if (!th.started) out = th.first;
    else return false;
    if (th.set_context) merge_context(*th.set_context, out);
    return true;
}

// The registers of a thread that runs are what they were at some moment, as on Windows.
NTSTATUS thread_context(Thread& th, Context& out) {
    std::unique_lock lk(wait_mutex());
    if (th.exited) return st::THREAD_IS_TERMINATING;
    bool running = th.suspend_count == 0;
    if (running) ++th.suspend_count, update_control(th);
    bool ok = stop_thread(th, lk, 1000) && current_context(th, out);
    if (running && --th.suspend_count == 0) {
        update_control(th);
        wake_waiters();
    }
    return ok ? st::SUCCESS : st::UNSUCCESSFUL;
}

NTSTATUS set_thread_context(Thread& th, const Context& in) {
    Context now;
    if (NTSTATUS s = thread_context(th, now); !nt_success(s)) return s;
    std::lock_guard lk(wait_mutex());
    if (!th.set_context) {
        th.set_context = std::make_unique<Context>();
        std::memset(th.set_context.get(), 0, sizeof(Context));
        th.set_context->ContextFlags = CONTEXT_FULL;
        merge_context(now, *th.set_context);
    }
    merge_context(in, *th.set_context);
    update_control(th);
    return st::SUCCESS;
}

void terminate_thread(const std::shared_ptr<Thread>& th, u32 status) {
    std::unique_lock lk(wait_mutex());
    if (th->exited || th->ending) return;
    th->ending = true;
    th->ending_status = status;
    update_control(*th);
    wake_waiters();
    for (int i = 0; i < 100 && !th->exited; ++i) {
        if (!th->in_call.load()) syscall(SYS_tkill, static_cast<pid_t>(th->tid / 8), SIGUSR1);
        wait_cv().wait_for(lk, std::chrono::milliseconds(1));
    }
    if (th->exited) return;
    // It is in a system call that nothing ends. It stays there and never returns to its program.
    th->exit_status = status;
    th->exited = true;
    wake_waiters();
    lk.unlock();
    ke::thread_ended(th->tid);
}

static void on_sigsys(int,siginfo_t* si,void* raw){
    auto* uc=static_cast<ucontext_t*>(raw);const u64 pc=uc->uc_mcontext.gregs[REG_RIP];
    if(si->si_code!=1 || si->si_arch!=AUDIT_ARCH_X86_64 || si->si_syscall<0 || si->si_syscall>=0x10000 || !AddressSpace::get().readable(pc-2,2) || *gp<u16>(pc-2)!=0x050f){logf("[x64] unexpected syscall at %llx",(unsigned long long)pc);_exit(1);}
    if(t_self)t_self->in_call.store(uc);
    Call c{uc,t_self};dispatch_syscall(static_cast<u32>(si->si_syscall),c);
    if(stopped())park();
    if(Thread* th=t_self){th->in_call.store(nullptr);if(th->control.load())obey(th,uc);}
}
static void on_stop(int,siginfo_t*,void* raw){
    auto* uc=static_cast<ucontext_t*>(raw);if(process().exiting.load(std::memory_order_relaxed))g_stop_seen.fetch_add(1);
    if(host_pc(uc->uc_mcontext.gregs[REG_RIP]))return;
    if(stopped())park();if(t_self&&t_self->control.load())obey(t_self,uc);
}
static void install_seccomp() {
    FILE* f = std::fopen("/proc/self/maps", "re");
    if (!f) fatal("cannot read /proc/self/maps");
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        unsigned long long a, b;
        char perms[8] = {};
        if (std::sscanf(line, "%llx-%llx %7s", &a, &b, perms) == 3 && perms[2] == 'x' && a < 0x800000000000ull) g_host_text.emplace_back(a, b);
    }
    std::fclose(f);

    // Split ranges so each lies within one 4 GiB window; BPF compares 32 bits at a time.
    std::vector<std::pair<u64, u64>> parts;
    for (auto [a, b] : g_host_text) {
        while (a < b) {
            u64 win_end = (a | 0xFFFFFFFFull) + 1;
            u64 e = std::min(b, win_end);
            parts.emplace_back(a, e);
            a = e;
        }
    }
    constexpr u32 kIpLo = offsetof(seccomp_data, instruction_pointer);
    constexpr u32 kIpHi = kIpLo + 4;
    std::vector<sock_filter> prog;
    prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch)));
    prog.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0));
    prog.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS));
    prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kIpHi));
    for (auto [a, e] : parts) {
        u32 hi = static_cast<u32>(a >> 32);
        u32 lo = static_cast<u32>(a);
        u32 last = static_cast<u32>(e - 1);
        prog.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, hi, 0, 5));
        prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kIpLo));
        prog.push_back(BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, lo, 0, 2));
        prog.push_back(BPF_JUMP(BPF_JMP | BPF_JGT | BPF_K, last, 1, 0));
        prog.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
        prog.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kIpHi));
    }
    prog.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP));

    sock_fprog fp{static_cast<unsigned short>(prog.size()), prog.data()};
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) fatal("PR_SET_NO_NEW_PRIVS failed");
    if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &fp) != 0) fatal("seccomp filter rejected: %s", strerror(errno));
    PN_INFO("[trap] seccomp active: %zu host code ranges pass, every other syscall traps", g_host_text.size());
}

// Without the handler the question where a thread is would end its process.
void trap_report_init() {
    struct sigaction sa{};
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sa.sa_sigaction = [](int, siginfo_t*, void* uc) {
        int e = errno;
        log_own_stack(static_cast<ucontext_t*>(uc));
        errno = e;
    };
    sigaction(SIGUSR2, &sa, nullptr);
}

void trap_init() {
    struct sigaction sa{};
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    sa.sa_sigaction = on_sigsys;
    sigaction(SIGSYS, &sa, nullptr);
    trap_report_init();
    sa.sa_sigaction = on_stop;
    sa.sa_flags |= SA_RESTART;
    sigaction(SIGUSR1, &sa, nullptr);
    sa.sa_flags &= ~SA_RESTART;
    sa.sa_sigaction = on_fault;
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE}) sigaction(s, &sa, nullptr);
    install_seccomp();
}

void trap_thread_init(Thread* th) {
    void* p = mmap(nullptr, kAltStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) fatal("no memory for a signal stack");
    set_signal_stack(p);
    th->altstack = p;
    if(th->teb && syscall(SYS_arch_prctl,ARCH_SET_GS,th->teb)!=0)fatal("cannot set AMD64 guest TEB GS");
    sigset_t all;
    sigemptyset(&all);
    pthread_sigmask(SIG_SETMASK, &all, nullptr);
}

static std::mutex g_threads_mu;
static std::unordered_map<u64, std::weak_ptr<Thread>> g_threads;

void register_thread(const std::shared_ptr<Thread>& th) {
    std::lock_guard lk(g_threads_mu);
    g_threads[th->tid] = th;
}

void unregister_thread(Thread* th) {
    std::lock_guard lk(g_threads_mu);
    g_threads.erase(th->tid);
}

std::shared_ptr<Thread> find_thread(u64 tid) {
    std::lock_guard lk(g_threads_mu);
    auto it = g_threads.find(tid);
    return it == g_threads.end() ? nullptr : it->second.lock();
}

std::vector<std::shared_ptr<Thread>> live_threads() {
    std::vector<std::shared_ptr<Thread>> out;
    {
        std::lock_guard lk(g_threads_mu);
        for (auto& [tid, w] : g_threads)
            if (auto t = w.lock()) out.push_back(std::move(t));
    }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a->tid < b->tid; });
    return out;
}

size_t live_thread_count() {
    std::lock_guard lk(g_threads_mu);
    return g_threads.size();
}

u64 next_client_id() {
    static std::atomic<u64> next{0x100};
    return next.fetch_add(4);
}

[[noreturn]] void run_initial_thread(Thread* th, const Context& ctx) {
    t_self = th;
    trap_thread_init(th);
    // The thread starts in LdrInitializeThunk with a CONTEXT on its stack that NtContinue
    // later resumes at RtlUserThreadStart.
    u64 sp = align_down(ctx.Sp - sizeof(Context), 16);
    std::memcpy(gp<void>(sp), &ctx, sizeof(Context));
    if(sigsetjmp(th->exit_jmp,1)==0){
        Context entry{};entry.ContextFlags=CONTEXT_FULL;entry.Rcx=sp;entry.Rdx=g_ntdll.base;entry.Rip=g_ntdll.LdrInitializeThunk;
        entry.Rsp=align_down(sp-0x30,16)+8;*gp<u64>(entry.Rsp)=0;
        pn_x64_enter_context(&entry);
    }
    syscall(SYS_arch_prctl,ARCH_SET_GS,0ul);
    // NtTerminateThread jumped back here.
    if (th->win32) win32k::thread_gone(static_cast<u32>(th->tid));
    power_thread_gone(*th);
    unregister_thread(th);
    ke::thread_ended(th->tid);
    {
        std::lock_guard lk(wait_mutex());
        th->exited = true;
        wake_waiters();
    }
    // Linux shows a process whose main thread has ended as dead, though the rest of it lives on:
    // that thread stays, asleep.
    bool main_thread = gettid() == getpid();
    if (main_thread) {
        sigset_t all;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, nullptr);
    }
    stack_t ss{};
    ss.ss_flags = SS_DISABLE;
    sigaltstack(&ss, nullptr);
    munmap(th->altstack, kAltStack);
    for (void* s : th->callout_stacks) munmap(s, kAltStack);
    u64 b = th->stack_alloc, z = 0;
    if (b) AddressSpace::get().free(b, z, MEM_RELEASE);
    while (main_thread) pause();
    pthread_exit(nullptr);
}

void exit_current_thread(u32 status) {
    Thread* th = t_self;
    if (!th) exit_process(status);
    th->exit_status = status;
    siglongjmp(th->exit_jmp, 1);
}

void exit_process(u32 status) {
    if (t_self) stop_other_threads();
    {
        std::lock_guard lk(wait_mutex());
        process().exit_status = status;
        wake_waiters();
    }
    PN_INFO("[process] exit status 0x%x", status);
    win32k::leaving();
    win32k::process_gone(static_cast<u32>(getpid()) * 8);
    release_files();
    ke::detach(status);
    console_shutdown();
    child_report_exit(status);
    win32k::last_thread();
    _exit(static_cast<int>(status & 0xFF ? status & 0xFF : (status ? 1 : 0)));
}

namespace {
struct StartInfo {
    std::shared_ptr<Thread> th;
    Context ctx;
    sem_t started;
    bool suspended;
};
}  // namespace

static void* host_thread_main(void* p) {
    auto* si = static_cast<StartInfo*>(p);
    std::shared_ptr<Thread> th = si->th;
    Context ctx = si->ctx;
    bool suspended = si->suspended;
    // Thread ids come from the host thread id, so they are unique across processes.
    th->tid = static_cast<u64>(gettid()) * 8 + 4;
    *gp<u64>(th->teb + 0x48) = th->tid;   // ClientId.UniqueThread
    *gp<u64>(th->teb + 0x7E0) = th->tid;  // RealClientId.UniqueThread
    register_thread(th);
    sem_post(&si->started);
    if (suspended) {
        std::unique_lock lk(wait_mutex());
        wait_cv().wait(lk, [&] { return th->suspend_count == 0 || th->exited || th->ending; });
    }
    {
        std::lock_guard lk(wait_mutex());
        if (th->set_context) merge_context(*th->set_context, ctx), th->set_context.reset();
        th->started = true;
        update_control(*th);
    }
    run_initial_thread(th.get(), ctx);
}

NTSTATUS create_thread(u64 start, u64 param, bool suspended, u64 reserve, u64 commit, std::shared_ptr<Thread>& out) {
    auto th = std::make_shared<Thread>();
    th->start = start;
    th->param = param;
    th->suspend_count = suspended ? 1 : 0;
    NTSTATUS s = setup_thread_memory(th.get(), reserve, commit);
    if (!nt_success(s)) return s;
    StartInfo si;
    si.th = th;
    update_control(*th);
    init_context(si.ctx,start,param,th->stack_base);
    si.suspended = suspended;
    th->first = si.ctx;
    th->started = false;
    sem_init(&si.started, 0, 0);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    pthread_t t;
    int rc = pthread_create(&t, &attr, host_thread_main, &si);
    pthread_attr_destroy(&attr);
    if (rc != 0) return st::INSUFFICIENT_RESOURCES;
    sem_wait(&si.started);
    sem_destroy(&si.started);
    out = th;
    return st::SUCCESS;
}

}  // namespace pn
