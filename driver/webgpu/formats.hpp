// DXGI formats and what WebGPU calls them.
#pragma once
#include <cstdint>

namespace web {

enum class Shape : uint8_t { Float, Unorm, Snorm, Uint, Sint, Bgra, Ten, TenUint, Eleven };  // of the numbers in a texel
// What a shader has to do to a texel, because WebGPU has no such view.
enum Fix : uint8_t { None, Opaque, AlphaOnly, StencilInGreen };

struct Format {
    const char* texture = nullptr;  // the name as a texture
    const char* linear = nullptr;   // of the same bits without sRGB, when that is another
    const char* vertex = nullptr;
    const char* deep = nullptr;     // for a texture that can be a depth buffer
    uint8_t bytes = 0;              // of a texel or block
    uint8_t block = 1;
    uint8_t type = 0;               // to shaders: 0 float, 1 unsigned, 2 signed
    Shape shape = Shape::Float;
    uint8_t parts = 0, bits = 0;    // in a buffer
    Fix fix = None;
    bool storage = false, needs_bc = false, tier1 = false;  // what of WebGPU's optional features it takes
    uint8_t aspect = 0;             // of a depth buffer: 1 depth, 2 stencil
};

inline Format format_of(uint32_t dxgi) {
    using S = Shape;
#define F(id, texture, vertex, bytes, type, shape, parts, bits, storage) \
    case id: return {texture, nullptr, vertex, nullptr, bytes, 1, type, S::shape, parts, bits, None, storage};
#define N(id, texture, vertex, bytes, type, shape, parts, bits, storage) \
    case id: return {texture, nullptr, vertex, nullptr, bytes, 1, type, S::shape, parts, bits, None, false, false, true};
    switch (dxgi) {
    F(1, "rgba32float", "float32x4", 16, 0, Float, 4, 32, true) F(2, "rgba32float", "float32x4", 16, 0, Float, 4, 32, true)
    F(3, "rgba32uint", "uint32x4", 16, 1, Uint, 4, 32, true) F(4, "rgba32sint", "sint32x4", 16, 2, Sint, 4, 32, true)
    F(5, nullptr, "float32x3", 12, 0, Float, 3, 32, false) F(6, nullptr, "float32x3", 12, 0, Float, 3, 32, false)
    F(7, nullptr, "uint32x3", 12, 1, Uint, 3, 32, false) F(8, nullptr, "sint32x3", 12, 2, Sint, 3, 32, false)
    F(9, "rgba16float", nullptr, 8, 0, Float, 4, 16, true) F(10, "rgba16float", "float16x4", 8, 0, Float, 4, 16, true)
    N(11, "rgba16unorm", "unorm16x4", 8, 0, Unorm, 4, 16, false) F(12, "rgba16uint", "uint16x4", 8, 1, Uint, 4, 16, true)
    N(13, "rgba16snorm", "snorm16x4", 8, 0, Snorm, 4, 16, false) F(14, "rgba16sint", "sint16x4", 8, 2, Sint, 4, 16, true)
    F(15, "rg32float", "float32x2", 8, 0, Float, 2, 32, true) F(16, "rg32float", "float32x2", 8, 0, Float, 2, 32, true)
    F(17, "rg32uint", "uint32x2", 8, 1, Uint, 2, 32, true) F(18, "rg32sint", "sint32x2", 8, 2, Sint, 2, 32, true)
    case 19: case 20: case 21: return {nullptr, nullptr, nullptr, "depth32float-stencil8", 8, 1, 0, S::Float, 0, 0, None, false, false, false, 1};
    case 22: return {nullptr, nullptr, nullptr, "depth32float-stencil8", 8, 1, 1, S::Uint, 0, 0, StencilInGreen, false, false, false, 2};
    F(23, "rgb10a2unorm", nullptr, 4, 0, Ten, 4, 0, false) F(24, "rgb10a2unorm", "unorm10-10-10-2", 4, 0, Ten, 4, 0, false)
    F(25, "rgb10a2uint", nullptr, 4, 1, TenUint, 4, 0, false) F(26, "rg11b10ufloat", nullptr, 4, 0, Eleven, 3, 0, false)
    F(27, "rgba8unorm", nullptr, 4, 0, Unorm, 4, 8, true) F(28, "rgba8unorm", "unorm8x4", 4, 0, Unorm, 4, 8, true)
    case 29: return {"rgba8unorm-srgb", "rgba8unorm", nullptr, nullptr, 4, 1, 0, S::Unorm, 4, 8};
    F(30, "rgba8uint", "uint8x4", 4, 1, Uint, 4, 8, true) F(31, "rgba8snorm", "snorm8x4", 4, 0, Snorm, 4, 8, true)
    F(32, "rgba8sint", "sint8x4", 4, 2, Sint, 4, 8, true)
    F(33, "rg16float", nullptr, 4, 0, Float, 2, 16, false) F(34, "rg16float", "float16x2", 4, 0, Float, 2, 16, false)
    N(35, "rg16unorm", "unorm16x2", 4, 0, Unorm, 2, 16, false) F(36, "rg16uint", "uint16x2", 4, 1, Uint, 2, 16, false)
    N(37, "rg16snorm", "snorm16x2", 4, 0, Snorm, 2, 16, false) F(38, "rg16sint", "sint16x2", 4, 2, Sint, 2, 16, false)
    case 39: case 40: case 41: return {"r32float", nullptr, dxgi == 41 ? "float32" : nullptr, "depth32float", 4, 1, 0, S::Float, 1, 32, None, true, false, false, 1};
    F(42, "r32uint", "uint32", 4, 1, Uint, 1, 32, true) F(43, "r32sint", "sint32", 4, 2, Sint, 1, 32, true)
    case 44: case 45: case 46: return {nullptr, nullptr, nullptr, "depth24plus-stencil8", 4, 1, 0, S::Float, 0, 0, None, false, false, false, 1};
    case 47: return {nullptr, nullptr, nullptr, "depth24plus-stencil8", 4, 1, 1, S::Uint, 0, 0, StencilInGreen, false, false, false, 2};
    F(48, "rg8unorm", nullptr, 2, 0, Unorm, 2, 8, false) F(49, "rg8unorm", "unorm8x2", 2, 0, Unorm, 2, 8, false)
    F(50, "rg8uint", "uint8x2", 2, 1, Uint, 2, 8, false) F(51, "rg8snorm", "snorm8x2", 2, 0, Snorm, 2, 8, false) F(52, "rg8sint", "sint8x2", 2, 2, Sint, 2, 8, false)
    case 53: case 55: case 56: return {dxgi == 55 ? nullptr : "r16unorm", nullptr, dxgi == 56 ? "unorm16" : nullptr, "depth16unorm", 2, 1, 0, S::Unorm, 1, 16, None, false, false, true, 1};
    F(54, "r16float", "float16", 2, 0, Float, 1, 16, false) F(57, "r16uint", "uint16", 2, 1, Uint, 1, 16, false)
    N(58, "r16snorm", "snorm16", 2, 0, Snorm, 1, 16, false) F(59, "r16sint", "sint16", 2, 2, Sint, 1, 16, false)
    F(60, "r8unorm", nullptr, 1, 0, Unorm, 1, 8, false) F(61, "r8unorm", "unorm8", 1, 0, Unorm, 1, 8, false)
    F(62, "r8uint", "uint8", 1, 1, Uint, 1, 8, false) F(63, "r8snorm", "snorm8", 1, 0, Snorm, 1, 8, false) F(64, "r8sint", "sint8", 1, 2, Sint, 1, 8, false)
    case 65: return {"r8unorm", nullptr, nullptr, nullptr, 1, 1, 0, S::Unorm, 1, 8, AlphaOnly};
    F(67, "rgb9e5ufloat", nullptr, 4, 0, Float, 0, 0, false)
#define B(id, texture, linear, bytes) case id: return {texture, linear, nullptr, nullptr, bytes, 4, 0, S::Unorm, 0, 0, None, false, true};
    B(70, "bc1-rgba-unorm", nullptr, 8) B(71, "bc1-rgba-unorm", nullptr, 8) B(72, "bc1-rgba-unorm-srgb", "bc1-rgba-unorm", 8)
    B(73, "bc2-rgba-unorm", nullptr, 16) B(74, "bc2-rgba-unorm", nullptr, 16) B(75, "bc2-rgba-unorm-srgb", "bc2-rgba-unorm", 16)
    B(76, "bc3-rgba-unorm", nullptr, 16) B(77, "bc3-rgba-unorm", nullptr, 16) B(78, "bc3-rgba-unorm-srgb", "bc3-rgba-unorm", 16)
    B(79, "bc4-r-unorm", nullptr, 8) B(80, "bc4-r-unorm", nullptr, 8) B(81, "bc4-r-snorm", nullptr, 8)
    B(82, "bc5-rg-unorm", nullptr, 16) B(83, "bc5-rg-unorm", nullptr, 16) B(84, "bc5-rg-snorm", nullptr, 16)
    B(94, "bc6h-rgb-ufloat", nullptr, 16) B(95, "bc6h-rgb-ufloat", nullptr, 16) B(96, "bc6h-rgb-float", nullptr, 16)
    B(97, "bc7-rgba-unorm", nullptr, 16) B(98, "bc7-rgba-unorm", nullptr, 16) B(99, "bc7-rgba-unorm-srgb", "bc7-rgba-unorm", 16)
#undef B
    F(87, "bgra8unorm", "unorm8x4-bgra", 4, 0, Bgra, 4, 8, true) F(90, "bgra8unorm", nullptr, 4, 0, Bgra, 4, 8, true)
    case 88: case 92: return {"bgra8unorm", nullptr, nullptr, nullptr, 4, 1, 0, S::Bgra, 4, 8, Opaque};
    case 91: return {"bgra8unorm-srgb", "bgra8unorm", nullptr, nullptr, 4, 1, 0, S::Bgra, 4, 8};
    case 93: return {"bgra8unorm-srgb", "bgra8unorm", nullptr, nullptr, 4, 1, 0, S::Bgra, 4, 8, Opaque};
    }
#undef F
#undef N
    return {};
}

}  // namespace web
