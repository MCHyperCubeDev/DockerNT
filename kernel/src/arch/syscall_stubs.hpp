// Decode only recognized NT syscall stubs. Do not guess service numbers from
// arbitrary instructions or hard-code numbers for a particular Windows build.
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>

namespace pn::arch {
inline std::optional<std::uint32_t> arm64_service(std::uint32_t instruction) {
    // svc #number, or hvc where the first does not get to the kernel (syscall.hpp: g_untrapped)
    if ((instruction & 0xFFE0001F) != 0xD4000001 && (instruction & 0xFFE0001F) != 0xD4000002) return {};
    return (instruction >> 5) & 0xFFFF;
}

inline std::optional<std::uint32_t> x64_service(const std::uint8_t* p, std::size_t n) {
    // mov r10, rcx; mov eax, imm32; syscall; ret
    // Windows also checks KUSER_SHARED_DATA and can fall back to int 2e.
    if (n < 11 || p[0] != 0x4c || p[1] != 0x8b || p[2] != 0xd1 || p[3] != 0xb8) return {};
    const std::uint32_t number = std::uint32_t(p[4]) | (std::uint32_t(p[5]) << 8) |
        (std::uint32_t(p[6]) << 16) | (std::uint32_t(p[7]) << 24);
    if (number > 0xffff) return {};
    if (p[8] == 0x0f && p[9] == 0x05 && p[10] == 0xc3) return number;
    constexpr std::uint8_t shared_check[] = {0xf6,0x04,0x25,0x08,0x03,0xfe,0x7f,0x01,0x75,0x03,
                                            0x0f,0x05,0xc3,0xcd,0x2e,0xc3};
    if (n >= 8 + sizeof(shared_check)) {
        for (std::size_t i = 0; i < sizeof(shared_check); ++i)
            if (p[8+i] != shared_check[i]) return {};
        return number;
    }
    return {};
}
} // namespace pn::arch
