// Direct3D 10 and 11 shader bytecode (shader models 4 and 5) to WGSL. ../gpu/dxbc.cpp does the same to SPIR-V, which
// browsers do not take.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "../gpu/dxbc.hpp"
#include "formats.hpp"

namespace wgsl {

using dxbc::Dim;
using dxbc::Kind;
using dxbc::Stage;
using dxbc::u32;
using dxbc::u8;

// Where a slot is in its stage's bind group: as in dxbc.hpp, and one more for what the shader cannot know otherwise.
constexpr u32 kExtra = 240;

struct Border {  // a sampler's border colour: WebGPU has none
    u8 axes = 0;
    float color[4] = {};
    bool operator==(const Border&) const = default;
};

// What a translation depends on besides the bytecode.
struct Key {
    u8 in[32] = {};             // vertex shader: each input register: 0 float, 1 unsigned, 2 signed, 3 not there and so nought
    u32 next = 0;               // vertex shader: the registers the pixel shader reads
    u8 next_mode[32] = {};      // and how they are interpolated
    u8 out[8] = {};             // pixel shader: the type of each render target
    u8 alpha_only = 0;          // pixel shader: render targets that have only alpha, in a texture of red
    bool dual_source = false;   // pixel shader: o1 is the second source of target 0's blending
    bool second_first = false;  // pixel shader: o1 goes where o0 does, without dual source blending
    u8 weigh[2] = {};           // pixel shader: o0 times this factor of blending, from o1, for colour and alpha: D3D11_BLEND_SRC1_COLOR and on
    bool weigh_clamped = false; // and o0 is from 0 to 1 first, as in a target that holds no more
    bool clips = false;         // vertex shader: the GPU has clip distances
    u8 fix[128] = {};           // textures: web::Fix. Typed buffers: their DXGI format
    u8 uav[64] = {};            // the DXGI format of typed ones
    Border border[16];
    bool operator==(const Key&) const = default;
};

struct Slot {
    Kind kind;
    Dim dim = dxbc::Unknown;
    u8 slot = 0;
    u32 binding = 0;
    u8 type = 0;           // texture: 0 float, 1 unsigned, 2 signed
    bool compared = false; // a texture or sampler for comparisons
    bool reads = false, writes = false;
    u32 extra = 0;         // buffer: its row in the extra constants
    u32 bytes = 0;         // constants: how many it declares
};

struct Info {
    Stage stage = Stage::Pixel;
    std::vector<Slot> slots;
    std::vector<std::pair<u8, u8>> sampled;  // textures and the samplers they are used with
    u32 inputs = 0;           // registers, one bit each: of vertices, or those that come from the vertex shader
    u8 mode[32] = {};         // pixel shader: how each is interpolated
    u32 outputs = 0;          // pixel shader: targets written
    u32 extra = 0;            // rows of extra constants: {first vertex, first instance}, then for each buffer
                              // {first word, words, elements, first byte in that word}; 0 for none
    u32 clip = 0;             // clip distances
    bool writes_depth = false, fixed_samples = false;
};

// What the locations of vertices' attributes are: they are numbered without gaps.
inline u32 location(u32 mask, u32 reg) { return u32(__builtin_popcount(mask & ((1u << reg) - 1))); }

// The bytecode starts with the version token. On failure returns false and says why.
bool translate(const u32* code, u32 words, const Key& key, std::string& out, Info& info, std::string& error);

}  // namespace wgsl
