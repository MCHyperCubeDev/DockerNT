// What Direct3D's shader bytecode is made of, and its reading: for both that translate it, to SPIR-V (dxbc.cpp) and to
// WGSL (../webgpu/wgsl.cpp).
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

namespace dxbc {

using u8 = uint8_t;
using u32 = uint32_t;

// Instructions, as the bytecode numbers them (D3D10_SB_OPCODE_TYPE, D3D11_SB_OPCODE_TYPE).
enum Code : u32 {
    ADD, AND, BREAK, BREAKC, CALL, CALLC, CASE, CONTINUE, CONTINUEC, CUT, DEFAULT, DERIV_RTX, DERIV_RTY, DISCARD, DIV, DP2, DP3, DP4, ELSE,
    EMIT, EMITTHENCUT, ENDIF, ENDLOOP, ENDSWITCH, EQ, EXP, FRC, FTOI, FTOU, GE, IADD, IF, IEQ, IGE, ILT, IMAD, IMAX, IMIN, IMUL, INE, INEG,
    ISHL, ISHR, ITOF, LABEL, LD, LD_MS, LOG, LOOP, LT, MAD, MIN, MAX, CUSTOMDATA, MOV, MOVC, MUL, NE, NOP, NOT, OR, RESINFO, RET, RETC,
    ROUND_NE, ROUND_NI, ROUND_PI, ROUND_Z, RSQ, SAMPLE, SAMPLE_C, SAMPLE_C_LZ, SAMPLE_L, SAMPLE_D, SAMPLE_B, SQRT, SWITCH, SINCOS, UDIV, ULT,
    UGE, UMUL, UMAD, UMAX, UMIN, USHR, UTOF, XOR, DCL_RESOURCE, DCL_CONSTANT_BUFFER, DCL_SAMPLER, DCL_INDEX_RANGE, DCL_GS_OUTPUT_TOPOLOGY,
    DCL_GS_INPUT, DCL_MAX_VERTICES, DCL_INPUT, DCL_INPUT_SGV, DCL_INPUT_SIV, DCL_INPUT_PS, DCL_INPUT_PS_SGV, DCL_INPUT_PS_SIV, DCL_OUTPUT,
    DCL_OUTPUT_SGV, DCL_OUTPUT_SIV, DCL_TEMPS, DCL_INDEXABLE_TEMP, DCL_GLOBAL_FLAGS, RESERVED0, LOD, GATHER4, SAMPLE_POS, SAMPLE_INFO,
    RESERVED1, HS_DECLS, HS_CONTROL_POINT_PHASE, HS_FORK_PHASE, HS_JOIN_PHASE, EMIT_STREAM, CUT_STREAM, EMITTHENCUT_STREAM, INTERFACE_CALL,
    BUFINFO, DERIV_RTX_COARSE, DERIV_RTX_FINE, DERIV_RTY_COARSE, DERIV_RTY_FINE, GATHER4_C, GATHER4_PO, GATHER4_PO_C, RCP, F32TOF16,
    F16TOF32, UADDC, USUBB, COUNTBITS, FIRSTBIT_HI, FIRSTBIT_LO, FIRSTBIT_SHI, UBFE, IBFE, BFI, BFREV, SWAPC, DCL_STREAM, DCL_FUNCTION_BODY,
    DCL_FUNCTION_TABLE, DCL_INTERFACE, DCL_INPUT_CONTROL_POINTS, DCL_OUTPUT_CONTROL_POINTS, DCL_TESS_DOMAIN, DCL_TESS_PARTITIONING,
    DCL_TESS_OUTPUT_PRIMITIVE, DCL_HS_MAX_TESSFACTOR, DCL_HS_FORK_INSTANCES, DCL_HS_JOIN_INSTANCES, DCL_THREAD_GROUP, DCL_UAV_TYPED,
    DCL_UAV_RAW, DCL_UAV_STRUCTURED, DCL_TGSM_RAW, DCL_TGSM_STRUCTURED, DCL_RESOURCE_RAW, DCL_RESOURCE_STRUCTURED, LD_UAV_TYPED,
    STORE_UAV_TYPED, LD_RAW, STORE_RAW, LD_STRUCTURED, STORE_STRUCTURED, ATOMIC_AND, ATOMIC_OR, ATOMIC_XOR, ATOMIC_CMP_STORE, ATOMIC_IADD,
    ATOMIC_IMAX, ATOMIC_IMIN, ATOMIC_UMAX, ATOMIC_UMIN, IMM_ALLOC, IMM_CONSUME, IMM_IADD, IMM_AND, IMM_OR, IMM_XOR, IMM_EXCH, IMM_CMP_EXCH,
    IMM_IMAX, IMM_IMIN, IMM_UMAX, IMM_UMIN, SYNC, EVAL_SNAPPED = 203, EVAL_SAMPLE_INDEX, EVAL_CENTROID, DCL_GS_INSTANCES,
};
static_assert(SYNC == 190 && LD_RAW == 165 && DCL_RESOURCE == 88 && LOD == 108 && DCL_THREAD_GROUP == 155);

enum Operands : u32 {
    TEMP, INPUT, OUTPUT, INDEXABLE_TEMP, IMMEDIATE32, IMMEDIATE64, SAMPLER, RESOURCE, CONSTANT_BUFFER, IMMEDIATE_CONSTANT_BUFFER, LABEL_,
    INPUT_PRIMITIVEID, OUTPUT_DEPTH, NUL, RASTERIZER, OUTPUT_COVERAGE_MASK, STREAM, FUNCTION_BODY, FUNCTION_TABLE, INTERFACE, FUNCTION_INPUT,
    FUNCTION_OUTPUT, OUTPUT_CONTROL_POINT_ID, INPUT_FORK_INSTANCE_ID, INPUT_JOIN_INSTANCE_ID, INPUT_CONTROL_POINT, OUTPUT_CONTROL_POINT,
    INPUT_PATCH_CONSTANT, INPUT_DOMAIN_POINT, THIS_POINTER, UNORDERED_ACCESS_VIEW, THREAD_GROUP_SHARED_MEMORY, INPUT_THREAD_ID,
    INPUT_THREAD_GROUP_ID, INPUT_THREAD_ID_IN_GROUP, INPUT_COVERAGE_MASK, INPUT_THREAD_ID_IN_GROUP_FLATTENED, INPUT_GS_INSTANCE_ID,
    OUTPUT_DEPTH_GREATER_EQUAL, OUTPUT_DEPTH_LESS_EQUAL,
};

// System values (D3D10_SB_NAME).
enum Name : u32 {
    N_POSITION = 1, N_CLIP, N_CULL, N_LAYER, N_VIEWPORT, N_VERTEX_ID, N_PRIMITIVE_ID, N_INSTANCE_ID, N_FRONT_FACE, N_SAMPLE_INDEX,
    N_QUAD_U0, N_QUAD_V0, N_QUAD_U1, N_QUAD_V1, N_QUAD_IN_U, N_QUAD_IN_V, N_TRI_U, N_TRI_V, N_TRI_W, N_TRI_IN, N_LINE_DETAIL, N_LINE_DENSITY,
};

struct Index {
    u32 imm = 0;
    bool relative = false;
    u32 rel_type = 0, rel_reg = 0, rel_sub = 0, rel_comp = 0;  // a component of r# or x#[]
};
struct Operand {
    u32 type = NUL;
    u32 comps = 4;                      // 0, 1 or 4
    u32 mode = 0;                       // 0 mask, 1 swizzle, 2 one component
    u32 mask = 0xF;
    std::array<u8, 4> swizzle{0, 1, 2, 3};
    bool neg = false, abs = false;
    u32 dims = 0;
    Index idx[3];
    u32 imm[4] = {};
};

inline int count(u32 mask) { return __builtin_popcount(mask); }

struct Failure {
    std::string why;
};

// Goes over the bytecode, from its version token on.
class Reader {
protected:
    Reader(const u32* code, u32 words) : code_(code), end_(words) {}

    const u32* code_;
    u32 end_, at_ = 0;

    [[noreturn]] void fail(const std::string& s) { throw Failure{s}; }

    static u32 opcode(u32 t) { return t & 0x7FF; }
    u32 length(u32 at) const {
        u32 t = code_[at];
        return opcode(t) == CUSTOMDATA ? std::max(2u, code_[at + 1]) : std::max(1u, t >> 24 & 0x7F);
    }

    void skip_extended(u32 t) {
        while (t >> 31) t = code_[at_++];
    }

    Operand operand() {
        Operand o;
        u32 t = code_[at_++];
        u32 nc = t & 3;
        o.comps = nc == 0 ? 0 : nc == 1 ? 1 : 4;
        o.mode = t >> 2 & 3;
        o.type = t >> 12 & 0xFF;
        o.dims = t >> 20 & 3;
        if (o.comps == 4) {
            if (o.mode == 0) o.mask = t >> 4 & 0xF;
            else if (o.mode == 1) for (int i = 0; i < 4; ++i) o.swizzle[i] = t >> (4 + 2 * i) & 3;
            else o.swizzle.fill(t >> 4 & 3);
        } else {
            o.mask = 1;
            o.swizzle.fill(0);
        }
        for (u32 e = t; e >> 31;) {
            e = code_[at_++];
            if ((e & 0x3F) == 1) {
                u32 mod = e >> 6 & 0xFF;
                o.neg = mod & 1;
                o.abs = mod & 2;
            }
        }
        if (o.type == IMMEDIATE32) {
            if (o.comps == 4) for (int i = 0; i < 4; ++i) o.imm[i] = code_[at_++];
            else for (u32 v = code_[at_++], i = 0; i < 4; ++i) o.imm[i] = v;
            if (o.comps == 4 && o.mode == 0) o.swizzle = {0, 1, 2, 3};
            return o;
        }
        if (o.type == IMMEDIATE64) fail("double precision");
        for (u32 d = 0; d < o.dims; ++d) {
            u32 rep = t >> (22 + 3 * d) & 7;
            Index& x = o.idx[d];
            if (rep == 0 || rep == 3) x.imm = code_[at_++];
            else if (rep == 1 || rep == 4) x.imm = code_[at_ + 1], at_ += 2;
            if (rep >= 2) {
                Operand r = operand();
                x.relative = true;
                x.rel_type = r.type;
                x.rel_reg = r.idx[0].imm;
                x.rel_sub = r.idx[1].imm;
                x.rel_comp = r.swizzle[0];
                if (r.type != TEMP && r.type != INDEXABLE_TEMP) fail("an index that is not a temporary register");
                if (r.type == INDEXABLE_TEMP && r.idx[1].relative) fail("an index of an index");
            }
        }
        return o;
    }
};

}  // namespace dxbc
