#include "../../kernel/src/arch/x64/loaded_pe.hpp"
#include <iostream>
#include <array>
extern "C" std::uint64_t pn_x64_call6(const void*,void*,std::uint64_t,std::uint64_t,std::uint64_t,std::uint64_t,std::uint64_t,std::uint64_t);
using namespace pn::x64;
int main(int argc,char** argv)try{
    if(argc!=2)throw std::runtime_error("usage: reloc_probe fixture.dll");
    PeImage image(argv[1]);
    if(!image.reloc_size)throw std::runtime_error("fixture needs real DIR64 relocation");
    LoadedPe loaded(image,true);
    using Fn=std::uint64_t(__attribute__((ms_abi))*)();
    auto call=reinterpret_cast<Fn>(const_cast<void*>(loaded.executable_export("RelocatedRead")));
    if(call()!=0x123456789abcdef0ull)throw std::runtime_error("relocated pointer mismatch");
    std::cout<<"PASS: native AMD64 DLL mapped away from preferred base and executed DIR64-relocated pointer\n";
    alignas(16) std::array<std::uint8_t,65536> stack{};
    if(pn_x64_call6(loaded.executable_export("Sum6"),stack.data()+stack.size(),11,22,33,44,55,66)!=231)throw std::runtime_error("six-argument ABI bridge mismatch");
    std::cout<<"PASS: native entry bridge supplied four register arguments and two Windows stack arguments\n";
    return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
