// Execute a small set of documented, import-free routines in Microsoft's genuine
// AMD64 ntdll obtained from verified installation media. No DllMain or process
// startup yet. This controlled test is NOT an isolation boundary for untrusted PE.
#include "../../kernel/src/arch/x64/abi.hpp"
#include "../../kernel/src/arch/x64/loaded_pe.hpp"
#include "../../kernel/src/arch/nt_clock.hpp"
#include <asm/prctl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <signal.h>
#include <atomic>
#include <array>
#include <iostream>
#include <system_error>

using namespace pn::x64;
extern "C" u64 pn_x64_call6(const void*,void*,u64,u64,u64,u64,u64,u64);
static_assert(std::atomic<u64>::is_always_lock_free);
static std::atomic<u64> time_result{0},allocated_base{0},allocated_size{4096};
static constexpr std::uint32_t no_service=0xffffffffu;
static std::uint32_t close_id=no_service,allocate_id=no_service,query_time_id=no_service,yield_id=no_service;
static volatile sig_atomic_t close_calls=0,allocate_calls=0,time_calls=0,yield_calls=0;
static u64 stack_low=0,stack_high=0;
static void require(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
static void system_ok(long ret,const char* text){if(ret<0)throw std::system_error(errno,std::generic_category(),text);}
static void trap(int,siginfo_t* info,void* raw){
    SyscallFrame frame{*static_cast<ucontext_t*>(raw)};
    if(info->si_code!=1 || info->si_arch!=AUDIT_ARCH_X86_64 || frame.sp()<stack_low || frame.sp()>stack_high-0x38)_exit(106);
    const auto id=static_cast<std::uint32_t>(info->si_syscall);
    if(id==close_id){
        if(frame.register_arg(0)!=0)_exit(107); // no full handle table in this test
        close_calls=close_calls+1;frame.result(0xc0000008u); // STATUS_INVALID_HANDLE
    }else if(id==allocate_id){
        // Deliberately restrict the smoke dispatcher to the owned test's
        // current-process, one-page reserve+commit request with two stack args.
        const auto type=*reinterpret_cast<const u64*>(frame.sp()+SyscallFrame::stack_offset(4));
        const auto prot=*reinterpret_cast<const u64*>(frame.sp()+SyscallFrame::stack_offset(5));
        if(frame.register_arg(0)!=~u64(0) || frame.register_arg(1)!=reinterpret_cast<u64>(&allocated_base) ||
           frame.register_arg(2)!=0 || frame.register_arg(3)!=reinterpret_cast<u64>(&allocated_size) ||
           type!=0x3000 || prot!=4 || allocated_base.load()!=0 || allocated_size.load()!=4096)_exit(110);
        void* mem=mmap(nullptr,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if(mem==MAP_FAILED) _exit(111);
        allocated_base.store(reinterpret_cast<u64>(mem));allocate_calls=allocate_calls+1;frame.result(0);
    }else if(id==query_time_id && query_time_id!=no_service){
        if(frame.register_arg(0)!=reinterpret_cast<u64>(&time_result))_exit(108);
        time_result.store(pn::arch::system_time_100ns(),std::memory_order_relaxed);
        time_calls=time_calls+1;frame.result(0);
    }else if(id==yield_id && yield_id!=no_service){
        syscall(SYS_sched_yield);yield_calls=yield_calls+1;frame.result(0);
    }else _exit(109);
}
static void install_test_filter(const LoadedPe& image){
    const auto lo=reinterpret_cast<std::uintptr_t>(image.base()),hi=lo+image.size();
    require(lo<hi && (lo>>32)==(hi>>32),"module crosses 4 GiB boundary");
    struct sigaction sa{};sa.sa_sigaction=trap;sa.sa_flags=SA_SIGINFO|SA_ONSTACK;sigemptyset(&sa.sa_mask);system_ok(sigaction(SIGSYS,&sa,nullptr),"signal handler");
    // Only this trusted module's instructions are trapped; production must use
    // a deny-by-default host syscall policy instead.
    sock_filter code[]={
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,arch)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AUDIT_ARCH_X86_64,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,instruction_pointer)+4),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,static_cast<std::uint32_t>(lo>>32),0,4),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,instruction_pointer)),
        BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,static_cast<std::uint32_t>(lo),0,2),
        BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,static_cast<std::uint32_t>(hi),1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_TRAP),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW),
    };
    sock_fprog prog{static_cast<unsigned short>(sizeof(code)/sizeof(code[0])),code};
    system_ok(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0),"no_new_privs");
    system_ok(prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&prog),"ntdll test filter");
}
static std::uint32_t service(const PeImage& image,const char* name,bool required=true){
    const auto rva=image.find_export(name);
    if(rva){const auto c=image.at_rva(*rva);const auto number=pn::arch::x64_service(c.data(),c.size());if(number){std::cout<<"Bound "<<name<<" service "<<*number<<'\n';return *number;}}
    if(required)throw std::runtime_error(std::string("unrecognized required ntdll syscall stub: ")+name);
    std::cout<<"SKIP: "<<name<<" uses a noncanonical/direct entry on this image\n";
    return no_service;
}
int main(int argc,char** argv)try{
    if(argc!=2)throw std::runtime_error("usage: real_ntdll <verified official x64 ntdll.dll>");
    PeImage image(argv[1]);
    close_id=service(image,"NtClose");allocate_id=service(image,"NtAllocateVirtualMemory");
    query_time_id=service(image,"NtQuerySystemTime",false);yield_id=service(image,"NtYieldExecution",false);
    require(close_id!=allocate_id,"duplicate required NT service IDs");
    LoadedPe loaded(image,true);
    std::cout<<"PASS: real AMD64 ntdll mapped at a non-preferred base; relocations and section protections applied\n"<<std::flush;
    // Windows x64 reads KUSER_SHARED_DATA+0x308 to choose syscall vs int 2e.
    auto* shared=mmap(reinterpret_cast<void*>(0x7ffe0000ull),4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    if(shared==MAP_FAILED)throw std::system_error(errno,std::generic_category(),"map KUSER_SHARED_DATA");
    // Zero SystemCall field means the native syscall instruction. No privileged write to another process.
    system_ok(mprotect(shared,4096,PROT_READ),"protect KUSER_SHARED_DATA");
    alignas(16) std::array<u64,1024> teb{};teb[0x30/8]=reinterpret_cast<u64>(teb.data());
    constexpr std::size_t stack_size=512*1024,guard=4096;
    auto* stack=static_cast<std::uint8_t*>(mmap(nullptr,stack_size+2*guard,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
    if(stack==MAP_FAILED)throw std::system_error(errno,std::generic_category(),"map guest stack");
    system_ok(mprotect(stack+guard,stack_size,PROT_READ|PROT_WRITE),"guest stack");
    stack_low=reinterpret_cast<u64>(stack+guard);stack_high=stack_low+stack_size;
    auto* alt=mmap(nullptr,stack_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if(alt==MAP_FAILED)throw std::system_error(errno,std::generic_category(),"map signal stack");
    stack_t ss{};ss.ss_sp=alt;ss.ss_size=stack_size;system_ok(sigaltstack(&ss,nullptr),"signal stack");
    unsigned long old_gs=0;system_ok(syscall(SYS_arch_prctl,ARCH_GET_GS,&old_gs),"get GS");
    system_ok(syscall(SYS_arch_prctl,ARCH_SET_GS,teb.data()),"set guest GS");
    install_test_filter(loaded);
    auto invoke=[&](const char* name,u64 a=0,u64 b=0,u64 c=0,u64 d=0,u64 e=0,u64 f=0){return pn_x64_call6(loaded.executable_export(name),stack+guard+stack_size,a,b,c,d,e,f);};
    const char a[]="WebNT-x64",b[]="WebNT-arm";
    require(invoke("RtlCompareMemory",reinterpret_cast<u64>(a),reinterpret_cast<u64>(b),9)==6,"real RtlCompareMemory prefix mismatch");
    require(invoke("RtlCompareMemory",reinterpret_cast<u64>(a),reinterpret_cast<u64>(a),9)==9,"real RtlCompareMemory equality mismatch");
    struct UnicodeString{std::uint16_t length,max_length;std::uint32_t pad;const char16_t* buffer;} result{};
    const char16_t text[]=u"WebNT";
    invoke("RtlInitUnicodeString",reinterpret_cast<u64>(&result),reinterpret_cast<u64>(text));
    require(result.length==10 && result.max_length==12 && result.buffer==text,"real RtlInitUnicodeString mismatch");
    std::cout<<"PASS: executed genuine ntdll RtlCompareMemory and RtlInitUnicodeString in AMD64 machine code\n"<<std::flush;
    require(static_cast<std::uint32_t>(invoke("NtClose",0))==0xc0000008u && close_calls==1,"real NtClose status or dispatch count");
    require(invoke("NtAllocateVirtualMemory",~u64(0),reinterpret_cast<u64>(&allocated_base),0,reinterpret_cast<u64>(&allocated_size),0x3000,4)==0 && allocate_calls==1 && allocated_base.load()!=0,"real NtAllocateVirtualMemory status or dispatch count");
    auto* memory=reinterpret_cast<volatile std::uint64_t*>(allocated_base.load());*memory=0x5745424e54ull;
    require(*memory==0x5745424e54ull && allocated_size.load()==4096,"allocated page not writable");
    system_ok(munmap(reinterpret_cast<void*>(allocated_base.load()),4096),"release allocated guest page");
    std::cout<<"PASS: genuine ntdll NtClose and six-argument NtAllocateVirtualMemory reached native Linux dispatcher, returned usable mapped memory\n"<<std::flush;
    if(query_time_id!=no_service){
        const auto before=pn::arch::system_time_100ns();
        require(invoke("NtQuerySystemTime",reinterpret_cast<u64>(&time_result))==0,"real NtQuerySystemTime status");
        const auto after=pn::arch::system_time_100ns(),got=time_result.load();
        require(got>=before && got<=after && time_calls==1,"real NtQuerySystemTime did not go through host dispatcher");
        std::cout<<"PASS: real NtQuerySystemTime\n";
    }
    if(yield_id!=no_service){require(invoke("NtYieldExecution")==0 && yield_calls==1,"real NtYieldExecution status or dispatch count");std::cout<<"PASS: real NtYieldExecution\n";}
    system_ok(syscall(SYS_arch_prctl,ARCH_SET_GS,old_gs),"restore GS");
    stack_t disabled{};disabled.ss_flags=SS_DISABLE;system_ok(sigaltstack(&disabled,nullptr),"disable alternate stack");
    system_ok(munmap(alt,stack_size),"unmap signal stack");system_ok(munmap(stack,stack_size+2*guard),"unmap guest stack");system_ok(munmap(shared,4096),"unmap shared data");
    std::cout<<"PASS: native Windows ntdll execution and syscall smoke completed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
