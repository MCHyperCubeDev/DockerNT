// A test-only x64 PE runner, NOT an isolation boundary or a complete NT loader.
// The test fixture contains no imports, relocations, or absolute code addresses.
#include "../../kernel/src/arch/x64/abi.hpp"
#include "../../kernel/src/arch/x64/pe_image.hpp"
#include <asm/prctl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <cerrno>
#include <atomic>
#include <array>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <system_error>

using namespace pn::x64;
static volatile sig_atomic_t hits=0, valid=0, unknown=0;
static u64 guest_stack_low=0,guest_stack_high=0;
extern "C" u64 pn_x64_call_entry(const void* entry,void* stack_top);
// Prototype rectangle stream; fixture-only custom service, not a Microsoft NT/D3D call.
struct DrawRect { std::uint32_t x,y,w,h,rgba; };
static_assert(sizeof(DrawRect)==20 && std::atomic<std::uint32_t>::is_always_lock_free);
static constexpr std::uint32_t frame_width=800,frame_height=400,max_rects=256;
static std::array<std::array<std::atomic<std::uint32_t>,5>,max_rects> draw_rects{};
static volatile sig_atomic_t draw_mode=0,draw_count=0;
static void trap(int, siginfo_t* info, void* raw) {
    auto& uc=*static_cast<ucontext_t*>(raw); SyscallFrame call{uc};
    if (info->si_code!=1 || info->si_arch!=AUDIT_ARCH_X86_64) _exit(100);
    hits=hits+1;
    if (call.sp()<guest_stack_low || call.sp()>guest_stack_high-0x38) _exit(101);
    if (draw_mode) {
        if (info->si_syscall!=0x4330 || draw_count>=static_cast<sig_atomic_t>(max_rects)) _exit(103);
        const u64 x=call.register_arg(0),y=call.register_arg(1),w=call.register_arg(2),h=call.register_arg(3);
        const u64 color=*reinterpret_cast<const u64*>(call.sp()+SyscallFrame::stack_offset(4));
        if (x>=frame_width || y>=frame_height || !w || !h || w>frame_width-x || h>frame_height-y || color>UINT32_MAX) _exit(104);
        const std::uint32_t values[]={static_cast<std::uint32_t>(x),static_cast<std::uint32_t>(y),static_cast<std::uint32_t>(w),static_cast<std::uint32_t>(h),static_cast<std::uint32_t>(color)};
        for (std::size_t i=0;i<5;++i) draw_rects[draw_count][i].store(values[i],std::memory_order_relaxed);
        draw_count=draw_count+1;
        call.result(0); return;
    }
    if (info->si_syscall!=0x4321) {
        if(info->si_syscall!=0x4322) _exit(102);
        unknown=unknown+1; call.result(0xc0000002u); return;
    }
    // Only our owned fixture's valid stack is read here. A production handler
    // must validate addresses through the guest address-space implementation.
    const u64 expected[]={11,22,33,44,55,66}; u64 sum=0;
    for (std::size_t i=0;i<6;++i) {
        auto value=i<4 ? call.register_arg(i) : *reinterpret_cast<const u64*>(call.sp()+SyscallFrame::stack_offset(i));
        if (value!=expected[i]) { call.result(0); return; }
        sum+=value;
    }
    valid=1; call.result(sum);
}
static void require(bool ok,const char* what) { if (!ok) throw std::runtime_error(what); }
static void system_ok(int status,const char* what) { if (status<0) throw std::system_error(errno,std::generic_category(),what); }

// Trap syscalls from the mapped test image only. Host code remains allowed.
// This is not the production filter: arbitrary untrusted Windows programs
// must never be launched with this fixture-only policy.
static void install_trap(std::uintptr_t start,std::size_t size) {
    auto end=start+size;
    require(size && start<end && (start>>32)==(end>>32),"fixture crosses 4 GiB boundary");
    struct sigaction sa{}; sa.sa_sigaction=trap; sa.sa_flags=SA_SIGINFO|SA_ONSTACK;
    sigemptyset(&sa.sa_mask); system_ok(sigaction(SIGSYS,&sa,nullptr),"sigaction");
    sock_filter code[]={
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,arch)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AUDIT_ARCH_X86_64,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,instruction_pointer)+4),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,static_cast<std::uint32_t>(start>>32),0,4),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,instruction_pointer)),
        BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,static_cast<std::uint32_t>(start),0,2),
        BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,static_cast<std::uint32_t>(end),1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_TRAP),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW),
    };
    sock_fprog prog{static_cast<unsigned short>(sizeof(code)/sizeof(code[0])),code};
    system_ok(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0),"no_new_privs");
    system_ok(prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&prog),"seccomp fixture filter");
}
static void check_stubs() {
    constexpr std::uint8_t simple[]={0x4c,0x8b,0xd1,0xb8,0x34,0x12,0,0,0x0f,0x05,0xc3};
    constexpr std::uint8_t shared[]={0x4c,0x8b,0xd1,0xb8,0x67,0x45,0,0,0xf6,0x04,0x25,0x08,0x03,0xfe,0x7f,0x01,0x75,0x03,0x0f,0x05,0xc3,0xcd,0x2e,0xc3};
    using pn::arch::x64_service;
    require(x64_service(simple,sizeof(simple))==0x1234,"simple x64 stub");
    require(x64_service(shared,sizeof(shared))==0x4567,"shared-data x64 stub");
    require(!x64_service(shared,sizeof(shared)-1),"truncated x64 stub accepted");
    require(!x64_service(simple,8),"short x64 stub accepted");
    require(pn::arch::arm64_service(0xd4000001u)==0,"ARM64 syscall 0 lost");
    require(pn::arch::arm64_service(0xd4000001u|(0x1234u<<5))==0x1234,"ARM64 decoder changed");
    require(!pn::arch::arm64_service(0),"invalid ARM64 stub accepted");
}
static void run_fixture(const PeImage& p,bool graphics=false) {
    const auto services=p.services();
    if(graphics) {
        require(services.size()==1 && services[0].name=="NtWebNTRect" && services[0].number==0x4330,"graphics fixture service not decoded");
        draw_mode=1;
    } else {
        require(services.size()==2,"fixture export count");
        require(services[0].name=="NtWebNTProbe" && services[0].number==0x4321,"fixture Nt service not decoded");
        require(services[1].name=="NtWebNTUnknown" && services[1].number==0x4322,"fixture unknown service not decoded");
    }
    require(!p.reloc_size,"fixture needs unsupported relocations");
    if (p.import_size) { // GNU ld emits a zeroed terminator even without imports.
        auto imports=p.at_rva(p.import_rva);
        require(imports.size()>=20 && std::all_of(imports.begin(),imports.begin()+20,[](auto c){return !c;}),"fixture needs imports");
    }
    auto page=sysconf(_SC_PAGESIZE);
    require(page==4096 && p.alignment==4096 && p.image_size%4096==0,"fixture needs 4 KiB aligned pages");
    auto* base=static_cast<std::uint8_t*>(mmap(nullptr,p.image_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
    if (base==MAP_FAILED) throw std::system_error(errno,std::generic_category(),"map fixture");
    std::memcpy(base,p.bytes.data(),p.header_size);
    for (const auto& s:p.sections) {
        require(s.rva%4096==0 && s.rva>=4096,"fixture section alignment");
        if(s.raw_size) std::memcpy(base+s.rva,p.bytes.data()+s.raw_offset,s.raw_size);
    }
    system_ok(mprotect(base,p.image_size,PROT_NONE),"protect gaps");
    system_ok(mprotect(base,(p.header_size+4095)&~4095u,PROT_READ),"protect headers");
    bool executable_entry=false;
    for (const auto& s:p.sections) {
        const auto extent=std::max(s.virtual_size,s.raw_size);
        if(!extent) continue;
        int prot=0; if(s.flags&0x40000000u) prot|=PROT_READ;
        if(s.flags&0x80000000u) prot|=PROT_WRITE;
        if(s.flags&0x20000000u) prot|=PROT_EXEC;
        require((prot&(PROT_WRITE|PROT_EXEC))!=(PROT_WRITE|PROT_EXEC),"fixture has writable executable section");
        system_ok(mprotect(base+s.rva,(extent+4095)&~4095u,prot),"protect section");
        if ((prot&PROT_EXEC) && p.entry>=s.rva && p.entry-s.rva<extent) executable_entry=true;
    }
    require(executable_entry,"entry is not executable");
    alignas(16) u64 teb[32]{};
    teb[0x30/8]=reinterpret_cast<u64>(teb); teb[0x58/8]=0x7135;
    unsigned long prior=0;
    system_ok(syscall(SYS_arch_prctl,ARCH_GET_GS,&prior),"get GS");
    system_ok(syscall(SYS_arch_prctl,ARCH_SET_GS,teb),"set guest GS");
    constexpr std::size_t stack_size=256*1024, guard=4096;
    auto* stack=static_cast<std::uint8_t*>(mmap(nullptr,stack_size+2*guard,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
    if (stack==MAP_FAILED) throw std::system_error(errno,std::generic_category(),"map guest stack");
    system_ok(mprotect(stack+guard,stack_size,PROT_READ|PROT_WRITE),"guest stack protection");
    guest_stack_low=reinterpret_cast<u64>(stack+guard); guest_stack_high=guest_stack_low+stack_size;
    auto* alt=mmap(nullptr,stack_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if (alt==MAP_FAILED) throw std::system_error(errno,std::generic_category(),"map signal stack");
    stack_t ss{}; ss.ss_sp=alt; ss.ss_size=stack_size; system_ok(sigaltstack(&ss,nullptr),"signal stack");
    install_trap(reinterpret_cast<std::uintptr_t>(base),p.image_size);
    const auto result=pn_x64_call_entry(base+p.entry,stack+guard+stack_size);
    system_ok(syscall(SYS_arch_prctl,ARCH_SET_GS,prior),"restore GS");
    if(graphics) require(result==0x7136 && draw_count>0 && hits==draw_count,"graphics fixture command count mismatch");
    else require(result==0x7135 && hits==2 && valid==1 && unknown==1,"guest execution/ABI/trap result mismatch");
    stack_t disabled{}; disabled.ss_flags=SS_DISABLE; system_ok(sigaltstack(&disabled,nullptr),"disable signal stack");
    system_ok(munmap(alt,stack_size),"unmap signal stack");
    system_ok(munmap(stack,stack_size+2*guard),"unmap guest stack");
    system_ok(munmap(base,p.image_size),"unmap fixture");
    if(graphics) {
        // Wire format (little endian): WNT1, width, height, count, then x/y/w/h/RGBA u32 records.
        const std::uint32_t header[]={0x31544e57u,frame_width,frame_height,static_cast<std::uint32_t>(draw_count)};
        std::cout.write(reinterpret_cast<const char*>(header),sizeof(header));
        for(sig_atomic_t i=0;i<draw_count;++i) {
            DrawRect r{draw_rects[i][0].load(),draw_rects[i][1].load(),draw_rects[i][2].load(),draw_rects[i][3].load(),draw_rects[i][4].load()};
            std::cout.write(reinterpret_cast<const char*>(&r),sizeof(r));
        }
        require(bool(std::cout),"write command stream failed");
        std::cerr << "PASS: native PE emitted " << draw_count << " graphics commands; no server-side rasterization\n";
    } else std::cout << "PASS: native PE32+, separate guest stack, GS TEB read, 6 Windows syscall arguments, NT result, unknown service\n";
}
int main(int argc,char** argv) try {
    check_stubs();
    if(argc!=3) throw std::runtime_error("usage: native_probe --inspect PE | --run-fixture trusted-test.exe");
    PeImage image(argv[2]); std::string mode=argv[1];
    if(mode=="--inspect" || mode=="--inspect-ntdll" || mode=="--inspect-win32u") {
        auto services=image.services();
        require(!services.empty(),"no recognized AMD64 NT exports");
        auto named=[&](const char* name){return std::any_of(services.begin(),services.end(),[&](const auto& s){return s.name==name;});};
        if(mode=="--inspect-ntdll") require(services.size()>100 && named("NtClose") && named("NtAllocateVirtualMemory") && named("NtTerminateProcess"),"expected ntdll syscall exports missing");
        if(mode=="--inspect-win32u") require(services.size()>100 && std::any_of(services.begin(),services.end(),[](const auto& s){return s.name.starts_with("NtUser");}),"expected win32u syscall exports missing");
        std::cout << "PASS: AMD64 PE32+; detected " << services.size() << " NT syscall exports\n";
    } else if(mode=="--run-fixture") run_fixture(image);
    else if(mode=="--render-fixture") run_fixture(image,true);
    else throw std::runtime_error("unknown mode");
    return 0;
} catch(const std::exception& e) { std::cerr << "FAIL: " << e.what() << '\n'; return 1; }
