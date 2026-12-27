// Bounded, read-only AMD64 PE32+ header/export reader; the native fixture
// loader uses the same description. Real ntdll is inspected, not executed.
#pragma once
#include "../syscall_stubs.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace pn::x64 {
struct Section {
    std::uint32_t rva, virtual_size, raw_offset, raw_size, flags;
};
struct ExportService { std::string name; std::uint32_t number; };
struct NamedExport { std::string name; std::uint32_t rva; };
struct PeImage {
    using u8 = std::uint8_t;
    using u16 = std::uint16_t;
    using u32 = std::uint32_t;
    using u64 = std::uint64_t;
    std::vector<u8> bytes;
    std::vector<Section> sections;
    u32 image_size{}, header_size{}, entry{}, alignment{}, export_rva{}, export_size{};
    u32 import_rva{}, import_size{}, reloc_rva{}, reloc_size{};
    u64 preferred_base{};

    template<class T> static T get(std::span<const u8> b, std::size_t offset) {
        if (offset > b.size() || sizeof(T) > b.size()-offset) throw std::runtime_error("truncated PE field");
        T v; std::memcpy(&v,b.data()+offset,sizeof(v)); return v;
    }
    static bool range(u64 a,u64 n,u64 size) { return a <= size && n <= size-a; }
    explicit PeImage(const std::string& path) {
        std::ifstream f(path,std::ios::binary|std::ios::ate);
        if (!f) throw std::runtime_error("cannot open PE: "+path);
        const auto size=f.tellg();
        if (size < 0 || size > 512*1024*1024) throw std::runtime_error("PE file too large");
        bytes.resize(static_cast<std::size_t>(size)); f.seekg(0);
        if (!f.read(reinterpret_cast<char*>(bytes.data()),size)) throw std::runtime_error("cannot read PE");
        auto b=std::span<const u8>(bytes);
        if (get<u16>(b,0)!=0x5a4d) throw std::runtime_error("not an MZ image");
        const auto pe=get<u32>(b,0x3c);
        if (!range(pe,24,b.size()) || get<u32>(b,pe)!=0x4550) throw std::runtime_error("bad PE signature");
        if (get<u16>(b,pe+4)!=0x8664) throw std::runtime_error("PE machine is not AMD64");
        auto count=get<u16>(b,pe+6), optional=get<u16>(b,pe+20);
        const auto opt=std::size_t(pe)+24;
        if (!count || count>96 || optional<112 || !range(opt,optional,b.size())) throw std::runtime_error("bad PE headers");
        if (get<u16>(b,opt)!=0x20b) throw std::runtime_error("not PE32+");
        entry=get<u32>(b,opt+16); preferred_base=get<u64>(b,opt+24); alignment=get<u32>(b,opt+32);
        image_size=get<u32>(b,opt+56); header_size=get<u32>(b,opt+60);
        if (!image_size || image_size>512*1024*1024 || !header_size || header_size>image_size || header_size>b.size())
            throw std::runtime_error("bad PE image size");
        auto dirs=get<u32>(b,opt+108);
        auto directory=[&](u32 i,u32& rva,u32& length) {
            if (dirs<=i) return;
            if (112+8*(i+1)>optional) throw std::runtime_error("truncated data directories");
            rva=get<u32>(b,opt+112+i*8); length=get<u32>(b,opt+116+i*8);
            if (length && !range(rva,length,image_size)) throw std::runtime_error("bad data directory");
        };
        directory(0,export_rva,export_size); directory(1,import_rva,import_size); directory(5,reloc_rva,reloc_size);
        const auto table=opt+optional;
        if (!range(table,std::size_t(count)*40,b.size()) || table+std::size_t(count)*40>header_size)
            throw std::runtime_error("truncated section table");
        for (u16 i=0;i<count;++i) {
            const auto s=table+i*40;
            Section sec{get<u32>(b,s+12),get<u32>(b,s+8),get<u32>(b,s+20),get<u32>(b,s+16),get<u32>(b,s+36)};
            const auto extent=std::max(sec.virtual_size,sec.raw_size);
            if (!range(sec.rva,extent,image_size) || (sec.raw_size && !range(sec.raw_offset,sec.raw_size,b.size())))
                throw std::runtime_error("bad section bounds");
            sections.push_back(sec);
        }
    }
    std::span<const u8> at_rva(u32 rva) const {
        if (rva<header_size) return {bytes.data()+rva,header_size-rva};
        for (const auto& s:sections) if (rva>=s.rva && rva-s.rva<s.raw_size) {
            auto delta=rva-s.rva; return {bytes.data()+s.raw_offset+delta,s.raw_size-delta};
        }
        return {};
    }
    std::string name_at(u32 rva) const {
        auto b=at_rva(rva); auto end=std::find(b.begin(),b.end(),0);
        if (end==b.end() || end-b.begin()>512) throw std::runtime_error("bad export name");
        return {b.begin(),end};
    }
    std::vector<NamedExport> exports() const {
        std::vector<NamedExport> result;
        if (!export_rva || export_size<40) return result;
        auto dir=at_rva(export_rva);
        auto funcs=get<u32>(dir,20), names=get<u32>(dir,24);
        if (funcs>65536 || names>65536) throw std::runtime_error("too many exports");
        auto addresses=at_rva(get<u32>(dir,28)), labels=at_rva(get<u32>(dir,32)), ordinals=at_rva(get<u32>(dir,36));
        for (u32 i=0;i<names;++i) {
            const auto name=name_at(get<u32>(labels,i*4));
            auto ordinal=get<u16>(ordinals,i*2);
            if (ordinal>=funcs) throw std::runtime_error("bad export ordinal");
            auto rva=get<u32>(addresses,ordinal*4);
            if (rva>=export_rva && rva-export_rva<export_size) continue; // forwarded export
            if (rva && rva<image_size) result.push_back({name,rva});
        }
        return result;
    }
    std::optional<u32> find_export(const std::string& name) const {
        for (const auto& item:exports()) if(item.name==name) return item.rva;
        return {};
    }
    std::vector<ExportService> services() const {
        std::vector<ExportService> result;
        for (const auto& item:exports()) {
            if (!item.name.starts_with("Nt")) continue;
            auto body=at_rva(item.rva);
            if (auto number=arch::x64_service(body.data(),body.size())) result.push_back({item.name,*number});
        }
        return result;
    }
};
} // namespace pn::x64
