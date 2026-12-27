#include "../../kernel/src/arch/x64/loaded_pe.hpp"
#include <iostream>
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
    return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
