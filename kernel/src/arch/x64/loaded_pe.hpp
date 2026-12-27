// Native AMD64 image mapping for import-free modules. Not a complete PE loader:
// TLS, import resolution, DllMain, runtime unwind registration and PEB/Ldr are future work.
#pragma once
#include "pe_image.hpp"
#include <sys/mman.h>
#include <unistd.h>
#include <cerrno>
#include <system_error>

namespace pn::x64 {
class LoadedPe {
    using u8=std::uint8_t;
    using u16=std::uint16_t;
    using u32=std::uint32_t;
    using u64=std::uint64_t;
    const PeImage& image_;
    u8* base_=nullptr;
    static constexpr u32 page=4096;
    static u32 rounded(u32 n) { return (n+page-1)&~(page-1); }
    static void require(bool value,const char* error) { if(!value) throw std::runtime_error(error); }
    static void protect(void* addr,std::size_t size,int prot) {
        if(mprotect(addr,size,prot)<0) throw std::system_error(errno,std::generic_category(),"PE protection");
    }
    bool mapped_rva(u32 addr,u32 size) const {
        if (PeImage::range(addr,size,image_.header_size)) return true;
        for(const auto& s:image_.sections) if(addr>=s.rva && PeImage::range(addr-s.rva,size,std::max(s.virtual_size,s.raw_size))) return true;
        return false;
    }
    void relocate() {
        const u64 delta=reinterpret_cast<u64>(base_)-image_.preferred_base;
        if(!delta) return;
        require(image_.reloc_rva && image_.reloc_size,"image has no base relocation directory");
        auto bytes=image_.at_rva(image_.reloc_rva);
        require(bytes.size()>=image_.reloc_size,"relocation data is truncated");
        auto relocs=bytes.first(image_.reloc_size);
        for(std::size_t pos=0;pos<relocs.size();) {
            const auto page_rva=PeImage::get<u32>(relocs,pos),size=PeImage::get<u32>(relocs,pos+4);
            require(size>=8 && size%2==0 && size<=relocs.size()-pos && page_rva%page==0,"invalid relocation block");
            for(std::size_t off=8;off<size;off+=2) {
                const auto item=PeImage::get<u16>(relocs,pos+off);
                const u32 type=item>>12, offset=item&0xfff;
                if(type==0) continue; // IMAGE_REL_BASED_ABSOLUTE padding
                require(type==10,"unsupported AMD64 relocation type");
                const u64 target=u64(page_rva)+offset;
                require(target<=UINT32_MAX && mapped_rva(static_cast<u32>(target),8),"relocation target outside mapped section");
                u64 value;std::memcpy(&value,base_+target,8);value+=delta;std::memcpy(base_+target,&value,8);
            }
            pos+=size;
        }
    }
public:
    // force_relocation makes the first smoke test verify DIR64 even when the preferred address is free.
    explicit LoadedPe(const PeImage& p,bool force_relocation=false):image_(p) {
        require(sysconf(_SC_PAGESIZE)==page && p.alignment==page && p.image_size%page==0,"unsupported PE page alignment");
        if(p.import_size) {
            const auto imports=p.at_rva(p.import_rva);
            require(imports.size()>=20 && std::all_of(imports.begin(),imports.begin()+20,[](auto b){return b==0;}),"PE requires import resolution");
        }
        // Inspect and validate the ranges BEFORE making them executable.
        std::vector<std::pair<u32,u32>> ranges{{0,rounded(p.header_size)}};
        for(const auto& s:p.sections) {
            const auto extent=std::max(s.virtual_size,s.raw_size);
            if(!extent) continue;
            require(s.rva%page==0 && PeImage::range(s.rva,rounded(extent),p.image_size),"invalid section page bounds");
            require((s.flags&0xa0000000u)!=0xa0000000u,"writable executable PE section rejected");
            for(auto [lo,hi]:ranges) require(s.rva>=hi || s.rva+rounded(extent)<=lo,"overlapping PE sections");
            ranges.emplace_back(s.rva,s.rva+rounded(extent));
        }
        if(!force_relocation && p.preferred_base && p.preferred_base%page==0) {
            auto* m=mmap(reinterpret_cast<void*>(p.preferred_base),p.image_size,PROT_READ|PROT_WRITE,
                         MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
            if(m!=MAP_FAILED) base_=static_cast<u8*>(m);
        }
        if(!base_) {
            auto* m=mmap(nullptr,p.image_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
            if(m==MAP_FAILED) throw std::system_error(errno,std::generic_category(),"map PE");
            base_=static_cast<u8*>(m);
        }
        try {
            if(force_relocation) require(reinterpret_cast<u64>(base_)!=p.preferred_base,"failed to force relocation");
            std::memcpy(base_,p.bytes.data(),p.header_size);
            for(const auto& s:p.sections) if(s.raw_size) std::memcpy(base_+s.rva,p.bytes.data()+s.raw_offset,s.raw_size);
            relocate();
            protect(base_,p.image_size,PROT_NONE);
            protect(base_,rounded(p.header_size),PROT_READ);
            for(const auto& s:p.sections) {
                const auto extent=std::max(s.virtual_size,s.raw_size);
                if(!extent) continue;
                int prot=0;if(s.flags&0x40000000u)prot|=PROT_READ;if(s.flags&0x80000000u)prot|=PROT_WRITE;if(s.flags&0x20000000u)prot|=PROT_EXEC;
                protect(base_+s.rva,rounded(extent),prot);
            }
        }catch(...) {munmap(base_,p.image_size);base_=nullptr;throw;}
    }
    ~LoadedPe(){if(base_)munmap(base_,image_.image_size);}
    LoadedPe(const LoadedPe&)=delete;LoadedPe& operator=(const LoadedPe&)=delete;
    const void* base()const{return base_;}
    std::size_t size()const{return image_.image_size;}
    const void* executable_export(const std::string& name)const {
        const auto rva=image_.find_export(name);
        if(!rva)throw std::runtime_error("missing PE export: "+name);
        for(const auto& s:image_.sections) if((s.flags&0x20000000u)&&*rva>=s.rva&&*rva-s.rva<std::max(s.virtual_size,s.raw_size))return base_+*rva;
        throw std::runtime_error("export not in executable section: "+name);
    }
};
} // namespace pn::x64
