#include "wgsl.hpp"

#include <cstdio>
#include <cstring>
#include <map>
#include <set>

#include "../gpu/bytecode.hpp"

namespace wgsl {
namespace {

using namespace dxbc;
using std::string;

enum T : u8 { F, U, I };  // as in Key::in

string num(u32 v) { return std::to_string(v); }
string uint_(u32 v) { return num(v) + "u"; }
constexpr char kXyzw[] = "xyzw";

string type(T t, int n) {
    const char* one = t == F ? "f32" : t == U ? "u32" : "i32";
    return n == 1 ? one : "vec" + num(u32(n)) + "<" + one + ">";
}
string as(const string& v, T from, T to, int n) { return from == to ? v : "bitcast<" + type(to, n) + ">(" + v + ")"; }
string splat(const string& v, T t, int n) { return n == 1 ? v : type(t, n) + "(" + v + ")"; }

// Registers are kept as unsigned numbers: what is in them may be a float or not, and a float's bits need not survive being copied.
class Translator : Reader {
public:
    Translator(const u32* code, u32 words, const Key& key, Info& info, const Piece* geometry) : Reader(code, words), key_(key), info_(info), piece_(geometry) {}

    string run() {
        stage_ = Stage(code_[0] >> 16);
        info_ = {};
        info_.stage = stage_;
        if (stage_ != Stage::Pixel && stage_ != Stage::Vertex && stage_ != Stage::Compute && stage_ != Stage::Geometry) fail("WebGPU has no tessellation");
        end_ = std::min(end_, code_[1]);
        prescan();
        at_ = 2;
        while (at_ < end_) instruction();
        if (in_function_) body_ += "}\n";
        return stage_ == Stage::Geometry ? piece() : whole();
    }

private:
    const Key& key_;
    Info& info_;
    const Piece* piece_;
    Stage stage_;
    string global_, body_;
    u32 names_ = 0;
    bool in_function_ = false, main_ = false;

    struct Resource {
        Kind kind = Kind::Texture;
        Dim dim = Unknown;
        T t = F;
        u32 stride = 0, slot = 0, index = 0;  // where it is in info_.slots
        bool atomic = false, compared = false;
        u32 words = 0;                        // of group memory
    };
    std::map<u32, Resource> srvs_, uavs_, groups_;
    std::map<u32, u32> cbs_;                  // how many constants
    std::set<u32> compared_, group_atomic_;
    std::map<u32, bool> samplers_;            // whether they compare
    std::map<u32, u32> uav_use_;              // 1 read, 2 atomic, 4 its counter
    std::map<u32, u32> x_;
    bool index_in_ = false, index_out_ = false;

    struct Reg {
        u32 mode = 0;
        struct System { u32 name, mask; };
        std::vector<System> system;
    };
    std::map<u32, Reg> in_, out_;
    std::set<u32> special_;
    bool depth_ = false, coverage_ = false;

    struct Nest {
        enum { If, Loop, Switch } kind;
        string labels;            // of a case that has not begun
        bool open = false, def = false;
    };
    std::vector<Nest> nest_;

    // ---- text ----

    void line(const string& s) { body_ += s + "\n"; }
    string let(const string& e) {
        string n = "t" + num(names_++);
        line("let " + n + " = " + e + ";");
        return n;
    }

    // ---- what is used where ----

    void prescan() {
        for (u32 at = 2; at < end_; at += length(at)) {
            u32 op = opcode(code_[at]);
            at_ = at + 1;
            if (op == CUSTOMDATA) continue;
            if (op == DCL_INDEX_RANGE) {
                Operand o = operand();
                (o.type == INPUT ? index_in_ : index_out_) = true;
                continue;
            }
            if ((op >= DCL_RESOURCE && op <= DCL_GLOBAL_FLAGS) || (op >= DCL_STREAM && op <= DCL_RESOURCE_STRUCTURED)) continue;
            skip_extended(code_[at]);
            if (op == SAMPLE_C || op == SAMPLE_C_LZ || op == GATHER4_C || op == GATHER4_PO_C) {
                operand(), operand();
                if (op == GATHER4_PO_C) operand();
                compared_.insert(operand().idx[0].imm);
            } else if (op == IMM_ALLOC || op == IMM_CONSUME) {
                operand();
                uav_use_[operand().idx[0].imm] |= 4;
            } else if (op == LD_UAV_TYPED) {
                operand(), operand();
                uav_use_[operand().idx[0].imm] |= 1;
            } else if (op >= ATOMIC_AND && op <= IMM_UMIN) {
                if (op >= IMM_IADD) operand();
                Operand o = operand();
                if (o.type == UNORDERED_ACCESS_VIEW) uav_use_[o.idx[0].imm] |= 2;
                else group_atomic_.insert(o.idx[0].imm);
            }
        }
    }

    // ---- operands ----

    string index(const Index& x) {
        if (!x.relative) return uint_(x.imm);
        string r = x.rel_type == TEMP ? "r" + num(x.rel_reg) : "x" + num(x.rel_reg) + "[" + num(x.rel_sub) + "]";
        r += string(".") + kXyzw[x.rel_comp];
        return x.imm ? "(" + r + " + " + uint_(x.imm) + ")" : r;
    }

    // A register of four numbers; or a single one, for every component, with its type.
    string place(const Operand& o, bool& scalar, T& t) {
        scalar = false;
        t = U;
        switch (o.type) {
        case TEMP: return "r" + num(o.idx[0].imm);
        case INDEXABLE_TEMP: return "x" + num(o.idx[0].imm) + "[" + index(o.idx[1]) + "]";
        case CONSTANT_BUFFER: {
            auto it = cbs_.find(o.idx[0].imm);
            if (it == cbs_.end()) fail("a constant buffer that was not declared");
            return "cb" + num(o.idx[0].imm) + "[" + index(o.idx[1]) + "]";
        }
        case IMMEDIATE_CONSTANT_BUFFER: return "icb[" + index(o.idx[0]) + "]";
        case INPUT:
            if (stage_ == Stage::Geometry) {
                if (o.idx[0].relative || o.idx[0].imm || o.idx[1].relative) fail("a geometry shader that picks its vertex");
                in_[o.idx[1].imm];
                return "v" + num(o.idx[1].imm);
            }
            in_[o.idx[0].imm];
            return index_in_ ? "v[" + index(o.idx[0]) + "]" : "v" + num(o.idx[0].imm);
        case OUTPUT:
            out_[o.idx[0].imm];
            return index_out_ ? "o[" + index(o.idx[0]) + "]" : "o" + num(o.idx[0].imm);
        case INPUT_PRIMITIVEID: scalar = true; return "primitive_id";
        case INPUT_THREAD_ID: return "thread_id";
        case INPUT_THREAD_GROUP_ID: return "group_id";
        case INPUT_THREAD_ID_IN_GROUP: return "local_id";
        case INPUT_THREAD_ID_IN_GROUP_FLATTENED: special_.insert(o.type), scalar = true; return "local_index";
        case INPUT_COVERAGE_MASK: special_.insert(o.type), scalar = true; return "coverage_in";
        }
        fail("operand type " + num(o.type));
    }

    // The components of a source an instruction with this mask reads, with its modifiers.
    string src(const Operand& o, u32 mask, T t) {
        int n = count(mask);
        u32 c[4], k = 0;
        for (u32 i = 0; i < 4; ++i)
            if (mask >> i & 1) c[k++] = o.swizzle[i];
        string v;
        if (o.type == IMMEDIATE32) {
            bool odd = false;  // not a number, or infinite: WGSL has no constants of that kind
            string parts;
            for (int i = 0; i < n; ++i) {
                u32 x = o.imm[o.comps == 4 ? c[i] : 0];
                odd |= (x >> 23 & 0xFF) == 0xFF;
                parts += (i ? ", " : "") + uint_(x);
            }
            v = n == 1 ? parts : type(U, n) + "(" + parts + ")";
            if (odd && t == F) v = "(" + v + " | " + splat("nought", U, n) + ")";
            v = let(as(v, U, t, n));  // no longer a constant, with which WGSL would not let many things be done
        } else {
            bool one;
            T have;
            v = place(o, one, have);
            if (one) {
                v = splat(v, have, n);
            } else {
                string s;
                for (int i = 0; i < n; ++i) s += kXyzw[c[i]];
                if (s != "xyzw") v += "." + s;
            }
            v = as(v, have, t, n);
        }
        if (o.abs) v = t == F ? "abs(" + v + ")" : as("abs(" + as(v, t, F, n) + ")", F, t, n);
        if (o.neg) v = t == U ? "(" + splat("0u", U, n) + " - " + v + ")" : "(-" + v + ")";
        return v;
    }
    string scalar(const Operand& o, T t) { return src(o, 1, t); }

    void store(const Operand& o, string v, T t, bool saturate = false) {
        if (o.type == NUL) return;
        int n = count(o.mask);
        if (saturate) v = "saturate(" + v + ")";
        if (o.type == OUTPUT_DEPTH || o.type == OUTPUT_DEPTH_GREATER_EQUAL || o.type == OUTPUT_DEPTH_LESS_EQUAL) return line("depth_out = " + as(v, t, F, 1) + ";");
        if (o.type == OUTPUT_COVERAGE_MASK) return line("coverage_out = " + as(v, t, U, 1) + ";");
        bool one;
        T have;
        string to = place(o, one, have);
        if (one) fail("a destination that cannot be written");
        v = as(v, t, U, n);
        if (n == 4) return line(to + " = " + v + ";");
        if (n == 1) return line(to + "." + kXyzw[__builtin_ctz(o.mask)] + " = " + v + ";");
        string x = let(v);
        for (u32 i = 0, k = 0; i < 4; ++i)
            if (o.mask >> i & 1) line(to + "." + kXyzw[i] + " = " + x + "." + kXyzw[k++] + ";");
    }
    // A result of four components, through the swizzle of the resource it came from.
    void store4(const Operand& to, const Operand& res, const string& v, T t) {
        if (to.type == NUL) return;
        string s;
        for (u32 i = 0; i < 4; ++i)
            if (to.mask >> i & 1) s += kXyzw[res.swizzle[i]];
        store(to, let(v) + "." + s, t);
    }

    // ---- declarations ----

    const char* group() const { return stage_ == Stage::Pixel ? "1" : stage_ == Stage::Geometry ? "2" : "0"; }
    Slot& slot(Kind k, Dim d, u32 i, u32 base, const string& what) {
        global_ += string("@group(") + group() + ") @binding(" + num(base + i) + ") " + what + ";\n";
        info_.slots.push_back({k, d, u8(i), base + i});
        return info_.slots.back();
    }
    T return_type(u32 token) {
        u32 r = token & 0xF;
        return r == 3 ? I : r == 4 ? U : F;
    }
    static Dim plain(Dim d) { return d == Tex1D ? Tex2D : d == Tex1DArray ? Tex2DArray : d; }  // one line of a picture stands in for what has one dimension

    u32 extra_row() {
        if (!info_.extra) info_.extra = 1;
        return info_.extra++;
    }
    string row(const Resource& r) { return "extra[" + num(info_.slots[r.index].extra) + "]"; }

    // Buffers begin where they like and end where they end; what is asked for beyond is nought.
    void buffer(Resource& r, Slot& s, const string& name, bool writable) {
        s.extra = extra_row();
        string x = "extra[" + num(s.extra) + "]", at = name + "[" + x + ".x + i]";
        global_ += "fn " + name + "_at(i: u32) -> u32 {\n    if (i >= " + x + ".y) { return 0u; }\n    return " + (r.atomic ? "atomicLoad(&" + at + ")" : at) + ";\n}\n";
        if (writable)
            global_ += "fn " + name + "_set(i: u32, v: u32) {\n    if (i >= " + x + ".y) { return; }\n    " + (r.atomic ? "atomicStore(&" + at + ", v)" : at + " = v") + ";\n}\n";
    }
    string block(const string& name, bool writable, bool atomic) {
        return string(writable ? "var<storage, read_write> " : "var<storage, read> ") + name + ": array<" + (atomic ? "atomic<u32>" : "u32") + ">";
    }

    // Texels in a buffer.
    void texels(const Resource& r, const string& name, u32 dxgi, bool writable) {
        web::Format f = web::format_of(dxgi);
        using S = web::Shape;
        if (!f.parts) fail("a buffer of format " + num(dxgi));
        T t = f.type == 1 ? U : f.type == 2 ? I : F;
        string rt = type(r.t, 4), x = row(r), g = "fn " + name + "_texel(i: i32) -> " + rt + " {\n    if (u32(i) >= " + x + ".z) { return " + rt + "(); }\n";
        if (t != r.t && (t == F || r.t == F)) fail("a buffer of format " + num(dxgi) + " read as another type");
        g += "    let b = u32(i) * " + uint_(f.bytes) + " + " + x + ".w;\n    let w = b / 4u;\n";
        std::vector<string> p;
        if (f.shape == S::Ten || f.shape == S::TenUint) {
            g += "    let q = " + name + "_at(w);\n";
            for (u32 i = 0; i < 4; ++i) {
                string v = "((q >> " + uint_(i * 10) + ") & " + (i == 3 ? "3u" : "1023u") + ")";
                p.push_back(f.shape == S::Ten ? "f32" + v + " / " + (i == 3 ? "3.0" : "1023.0") : v);
            }
        } else if (f.shape == S::Eleven) {
            fail("a buffer of format 26");
        } else {
            for (u32 i = 0; i < f.parts; ++i) {
                u32 bit = i * f.bits;
                string word = name + "_at(w" + (bit >= 32 ? " + " + uint_(bit / 32) : "") + ")";
                if (f.bits == 32) {
                    p.push_back(as(word, U, t, 1));
                    continue;
                }
                string shift = f.bytes < 4 ? "((b & 3u) * 8u + " + uint_(bit) + ")" : uint_(bit % 32);
                string v = "extractBits(" + string(f.shape == S::Snorm || f.shape == S::Sint ? "bitcast<i32>(" + word + ")" : word) + ", " + shift + ", " + uint_(f.bits) + ")";
                if (f.shape == S::Float) v = "unpack2x16float(" + v + ").x";
                if (f.shape == S::Unorm || f.shape == S::Bgra) v = "f32(" + v + ") / " + (f.bits == 8 ? "255.0" : "65535.0");
                if (f.shape == S::Snorm) v = "max(f32(" + v + ") / " + (f.bits == 8 ? "127.0" : "32767.0") + ", -1.0)";
                p.push_back(v);
            }
            if (f.shape == S::Bgra) std::swap(p[0], p[2]);
        }
        while (p.size() < 3) p.push_back(t == F ? "0.0" : t == U ? "0u" : "0i");
        if (p.size() < 4) p.push_back(t == F ? "1.0" : t == U ? "1u" : "1i");
        g += "    return " + as(type(t, 4) + "(" + p[0] + ", " + p[1] + ", " + p[2] + ", " + p[3] + ")", t, r.t, 4) + ";\n}\n";
        if (writable) {
            g += "fn " + name + "_put(i: i32, v: " + rt + ") {\n    if (u32(i) >= " + x + ".z) { return; }\n    let w = (u32(i) * " + uint_(f.bytes) + " + " + x + ".w) / 4u;\n";
            if (f.bits == 32) {
                for (u32 i = 0; i < f.parts; ++i) g += "    " + name + "_set(w + " + uint_(i) + ", " + as(string("v.") + kXyzw[i], r.t, U, 1) + ");\n";
            } else if (f.bytes >= 4 && f.parts) {
                for (u32 w = 0; w < f.bytes / 4u; ++w) {
                    string all;
                    for (u32 i = w * 32 / f.bits; i < (w + 1) * 32 / f.bits; ++i) {
                        string c = string("v.") + (f.shape == S::Bgra ? "zyxw"[i] : kXyzw[i]), m = f.bits == 8 ? "255" : "65535";
                        string q = f.shape == S::Unorm || f.shape == S::Bgra ? "u32(saturate(" + c + ") * " + m + ".0 + 0.5)"
                                 : f.shape == S::Snorm ? "(bitcast<u32>(i32(round(clamp(" + c + ", -1.0, 1.0) * " + (f.bits == 8 ? "127.0" : "32767.0") + "))) & " + m + "u)"
                                 : f.shape == S::Float ? "pack2x16float(vec2<f32>(" + c + ", 0.0))" : "(" + as(c, r.t, U, 1) + " & " + m + "u)";
                        all += (all.empty() ? "" : " | ") + ("(" + q + " << " + uint_(i * f.bits % 32) + ")");
                    }
                    g += "    " + name + "_set(w + " + uint_(w) + ", " + all + ");\n";
                }
            } else {
                fail("writing to a buffer of format " + num(dxgi));
            }
            g += "}\n";
        }
        global_ += g;
    }

    void declare(u32 op, u32 token) {
        switch (op) {
        case DCL_TEMPS:
            for (u32 i = 0; i < code_[at_]; ++i) global_ += "var<private> r" + num(i) + ": vec4<u32>;\n";
            break;
        case DCL_INDEXABLE_TEMP: global_ += "var<private> x" + num(code_[at_]) + ": array<vec4<u32>, " + num(std::max(1u, code_[at_ + 1])) + ">;\n"; break;
        case DCL_CONSTANT_BUFFER: {
            Operand o = operand();
            u32 i = o.idx[0].imm, n = o.idx[1].imm;
            if (!n || n > 4096) n = 4096;
            cbs_[i] = n;
            slot(Kind::Constants, Buffer, i, kConstants, "var<uniform> cb" + num(i) + ": array<vec4<u32>, " + num(n) + ">").bytes = n * 16;
            break;
        }
        case DCL_SAMPLER: {
            u32 i = operand().idx[0].imm;
            bool compares = (token >> 11 & 0xF) == 1;
            samplers_[i] = compares;
            slot(Kind::Sampler, Unknown, i, kSamplers, "var s" + num(i) + ": sampler" + (compares ? "_comparison" : "")).compared = compares;
            break;
        }
        case DCL_RESOURCE: {
            Resource r;
            r.dim = Dim(token >> 11 & 0x1F);
            r.slot = operand().idx[0].imm;
            r.t = return_type(code_[at_]);
            r.index = u32(info_.slots.size());
            string n = "t_" + num(r.slot);
            if (r.dim == Buffer) {
                r.kind = Kind::TypedBuffer;
                Slot& s = slot(r.kind, r.dim, r.slot, kResources, block(n, false, false));
                buffer(r, s, n, false);
                texels(r, n, key_.fix[r.slot & 127], false);
            } else {
                static constexpr const char* kNames[] = {"", "", "", "2d", "multisampled_2d", "3d", "cube", "", "2d_array", "", "cube_array"};
                const char* name = kNames[plain(r.dim)];
                if (!*name) fail("arrays of multisampled textures");
                r.compared = compared_.count(r.slot);
                if (r.compared && r.dim == Tex3D) fail("comparing with a volume");
                string t = r.compared ? "texture_depth_" + string(name) : "texture_" + string(name) + "<" + type(r.t, 1) + ">";
                Slot& s = slot(r.kind, plain(r.dim), r.slot, kResources, "var " + n + ": " + t);
                s.type = u8(r.t);
                s.compared = r.compared;
            }
            srvs_[r.slot] = r;
            break;
        }
        case DCL_RESOURCE_RAW:
        case DCL_RESOURCE_STRUCTURED: {
            Resource r;
            r.slot = operand().idx[0].imm;
            r.kind = Kind::RawBuffer;
            r.dim = Buffer;
            r.t = U;
            r.stride = op == DCL_RESOURCE_STRUCTURED ? code_[at_] : 0;
            r.index = u32(info_.slots.size());
            string n = "t_" + num(r.slot);
            Slot& s = slot(r.kind, Buffer, r.slot, kResources, block(n, false, false));
            buffer(r, s, n, false);
            srvs_[r.slot] = r;
            break;
        }
        case DCL_UAV_TYPED: {
            Resource r;
            r.dim = Dim(token >> 11 & 0x1F);
            r.slot = operand().idx[0].imm;
            r.t = return_type(code_[at_]);
            r.index = u32(info_.slots.size());
            u32 use = uav_use_[r.slot], format = key_.uav[r.slot & 63];
            string n = "u" + num(r.slot);
            if (r.dim == Buffer) {
                r.kind = Kind::ImageBuffer;
                r.atomic = use & 2;
                Slot& s = slot(r.kind, r.dim, r.slot, kUavs, block(n, true, r.atomic));
                s.reads = s.writes = true;
                buffer(r, s, n, true);
                texels(r, n, format, true);
            } else {
                r.kind = Kind::Image;
                web::Format f = web::format_of(format);
                if (!f.storage || (f.type == 1) != (r.t == U) || (f.type == 2) != (r.t == I)) fail("writing to a texture of format " + num(format));
                if (use & 2) fail("atomic operations on a texture");
                static constexpr const char* kNames[] = {"", "", "", "2d", "", "3d", "", "", "2d_array", "", ""};
                const char* name = kNames[plain(r.dim)];
                if (!*name) fail("writing to a texture of this kind");
                Slot& s = slot(r.kind, plain(r.dim), r.slot, kUavs,
                               "var " + n + ": texture_storage_" + name + "<" + f.texture + ", " + (use & 1 ? "read_write" : "write") + ">");
                s.reads = use & 1, s.writes = true;
            }
            uavs_[r.slot] = r;
            break;
        }
        case DCL_UAV_RAW:
        case DCL_UAV_STRUCTURED: {
            Resource r;
            r.slot = operand().idx[0].imm;
            r.kind = Kind::RwBuffer;
            r.dim = Buffer;
            r.t = U;
            r.stride = op == DCL_UAV_STRUCTURED ? code_[at_] : 0;
            r.atomic = uav_use_[r.slot] & 2;
            r.index = u32(info_.slots.size());
            string n = "u" + num(r.slot);
            Slot& s = slot(r.kind, Buffer, r.slot, kUavs, block(n, true, r.atomic));
            s.reads = s.writes = true;
            buffer(r, s, n, true);
            if (uav_use_[r.slot] & 4) {
                Slot& c = slot(Kind::Counter, Buffer, r.slot, kCounters, "var<storage, read_write> c" + num(r.slot) + ": atomic<u32>");
                c.reads = c.writes = true;
            }
            uavs_[r.slot] = r;
            break;
        }
        case DCL_TGSM_RAW:
        case DCL_TGSM_STRUCTURED: {
            Resource r;
            r.slot = operand().idx[0].imm;
            r.t = U;
            r.kind = Kind::RwBuffer;
            r.stride = op == DCL_TGSM_STRUCTURED ? code_[at_] : 0;
            r.words = std::max(1u, (r.stride ? r.stride * code_[at_ + 1] : code_[at_]) / 4);
            r.atomic = group_atomic_.count(r.slot);
            string n = "g" + num(r.slot), at = n + "[i]";
            global_ += "var<workgroup> " + n + ": array<" + (r.atomic ? "atomic<u32>" : "u32") + ", " + num(r.words) + ">;\n";
            global_ += "fn " + n + "_at(i: u32) -> u32 {\n    if (i >= " + uint_(r.words) + ") { return 0u; }\n    return " + (r.atomic ? "atomicLoad(&" + at + ")" : at) + ";\n}\n";
            global_ += "fn " + n + "_set(i: u32, v: u32) {\n    if (i >= " + uint_(r.words) + ") { return; }\n    " + (r.atomic ? "atomicStore(&" + at + ", v)" : at + " = v") + ";\n}\n";
            groups_[r.slot] = r;
            break;
        }
        case DCL_THREAD_GROUP:
            for (int i = 0; i < 3; ++i) group_[i] = code_[at_ + u32(i)];
            break;
        case DCL_INPUT:
        case DCL_INPUT_SGV:
        case DCL_INPUT_SIV:
        case DCL_INPUT_PS:
        case DCL_INPUT_PS_SGV:
        case DCL_INPUT_PS_SIV: {
            Operand o = operand();
            if (o.type != INPUT) {
                special_.insert(o.type);
                break;
            }
            if (stage_ == Stage::Geometry) {
                in_[o.idx[1].imm];
                break;
            }
            if (o.idx[0].imm >= 32) fail("an input register over 31");
            Reg& r = in_[o.idx[0].imm];
            if (op >= DCL_INPUT_PS) r.mode = token >> 11 & 0xF;
            if (op != DCL_INPUT && op != DCL_INPUT_PS) {
                u32 name = code_[at_] & 0xFFFF;
                if (stage_ != Stage::Vertex || name == N_VERTEX_ID || name == N_INSTANCE_ID) r.system.push_back({name, o.mask});
            }
            break;
        }
        case DCL_OUTPUT:
        case DCL_OUTPUT_SGV:
        case DCL_OUTPUT_SIV: {
            Operand o = operand();
            if (o.type == OUTPUT) {
                if (o.idx[0].imm >= 32) fail("an output register over 31");
                Reg& r = out_[o.idx[0].imm];
                if (op != DCL_OUTPUT) r.system.push_back({code_[at_] & 0xFFFF, o.mask});
            } else if (o.type == OUTPUT_COVERAGE_MASK) {
                coverage_ = true;
            } else if (o.type != NUL) {
                depth_ = info_.writes_depth = true;
            }
            break;
        }
        case DCL_GS_INPUT:
            if ((token >> 11 & 0x3F) != 1) fail("a geometry shader of lines or triangles that does more than pass them on");
            break;
        case DCL_GS_OUTPUT_TOPOLOGY: info_.topology = token >> 11 & 0x7F; break;
        case DCL_MAX_VERTICES: info_.most = code_[at_]; break;
        case DCL_GS_INSTANCES:
            if (code_[at_] > 1) fail("a geometry shader with instances");
            break;
        case DCL_FUNCTION_BODY:
        case DCL_FUNCTION_TABLE:
        case DCL_INTERFACE: fail("shader interfaces");
        }
    }
    u32 group_[3] = {1, 1, 1};

    void custom_data() {
        u32 kind = code_[at_] >> 11, words = code_[at_ + 1], n = 0;
        if (kind != 3 || words <= 2) return;  // only the immediate constant buffer matters
        string rows;
        for (u32 i = 2; i + 3 < words; i += 4, ++n) {
            rows += "    vec4<u32>(";
            for (u32 k = 0; k < 4; ++k) rows += uint_(code_[at_ + i + k]) + (k < 3 ? ", " : "),\n");
        }
        global_ += "var<private> icb: array<vec4<u32>, " + num(n) + "> = array<vec4<u32>, " + num(n) + ">(\n" + rows + ");\n";
    }

    // ---- inputs and outputs ----

    // A geometry shader of points: gs_body(), which leaves in gs_e# the vertex of number gs_want.
    string piece() {
        const u32 most = info_.most;
        if (!most || !main_) fail("a geometry shader that draws nothing");
        info_.topology = info_.topology == 1 ? 1 : info_.topology == 3 ? 2 : 4;
        info_.vertices = info_.topology == 1 ? most : info_.topology == 2 ? 2 * (most - 1) : 3 * (std::max(most, 2u) - 2);
        if (!info_.vertices) fail("a geometry shader that draws nothing");
        string g = "var<private> nought: u32;\nvar<private> primitive_id: u32;\nvar<private> want: u32;\nvar<private> made: u32;\nvar<private> strip: u32;\nvar<private> strips: array<u32, " + num(most) + ">;\n", keep;
        if (index_out_) g += "var<private> o: array<vec4<u32>, 32>;\n";
        for (auto& [i, r] : in_) g += "var<private> v" + num(i) + ": vec4<u32>;\n", info_.inputs |= 1u << i;
        for (auto& [i, r] : out_) {
            if (!index_out_) g += "var<private> o" + num(i) + ": vec4<u32>;\n";
            g += "var<private> e" + num(i) + ": vec4<u32>;\n";
            keep += " e" + num(i) + " = " + (index_out_ ? "o[" + num(i) + "]" : "o" + num(i)) + ";";
            info_.written |= 1u << i;
            for (auto& s : r.system) info_.system.push_back({u8(i), u8(s.name), u8(s.mask)});
        }
        g += "fn emit() {\n    if (made < " + uint_(most) + ") { strips[made] = strip; }\n    if (made == want) {" + keep + " }\n    made++;\n}\n";
        if (info_.extra) g += string("@group(") + group() + ") @binding(" + num(kExtra) + ") var<uniform> extra: array<vec4<u32>, " + num(info_.extra) + ">;\n";
        return renamed(g + global_ + body_);
    }
    // With other names for what the vertex shader has too.
    static string renamed(const string& code) {
        auto part = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
        auto name = [&](size_t at) {
            size_t end = at;
            while (end < code.size() && part(code[end])) ++end;
            return code.substr(at, end - at);
        };
        std::set<string> names;
        for (size_t at = 0; at < code.size(); at = code.find('\n', at) + 1) {  // every declaration begins a line, and nothing inside a function is one
            if (!code.compare(at, 3, "fn ")) names.insert(name(at + 3));
            size_t end = code.find('\n', at), var = code.find("var", at);
            if ((!code.compare(at, 4, "var<") || !code.compare(at, 6, "@group")) && var < end) {
                var += 3;
                if (code[var] == '<') var = code.find('>', var) + 1;
                names.insert(name(var + 1));
            }
            if (end == string::npos) break;
        }
        string out;
        for (size_t at = 0; at < code.size();) {
            if (!part(code[at])) {
                out += code[at++];
                continue;
            }
            string word = name(at);
            if (names.count(word) && (!at || code[at - 1] != '.')) out += "gs_";
            out += word;
            at += word.size();
        }
        return out;
    }

    string whole() {
        string g = "diagnostic(off, derivative_uniformity);\n", in, load, out, save;
        if (!main_) body_ = "fn body() {\n}\n" + body_;
        g += "var<private> nought: u32;\n";
        if (index_in_) g += "var<private> v: array<vec4<u32>, 32>;\n";
        if (index_out_) g += "var<private> o: array<vec4<u32>, 32>;\n";
        auto reg = [](bool array, char c, u32 i) { return array ? string(1, c) + "[" + num(i) + "]" : string(1, c) + num(i); };
        std::set<string> builtins;
        auto builtin = [&](const char* name, const char* t) {
            if (builtins.insert(name).second) in += string("    @builtin(") + name + ") " + name + ": " + t + ",\n";
            return string("i.") + name;
        };
        for (auto& [i, r] : in_)
            if (r.system.empty() && !(stage_ == Stage::Vertex && key_.in[i] == 3)) info_.inputs |= 1u << i, info_.mode[i] = u8(r.mode);
        for (auto& [i, r] : in_) {
            string to = reg(index_in_, 'v', i);
            if (!index_in_) g += "var<private> " + to + ": vec4<u32>;\n";
            if (info_.inputs >> i & 1) {
                T t = stage_ == Stage::Vertex ? T(key_.in[i]) : r.mode == 1 ? U : F;
                in += "    @location(" + num(location(info_.inputs, i)) + ") " + (stage_ == Stage::Pixel ? interpolation(r.mode) : "") + "a" + num(i) + ": " + type(t, 4) + ",\n";
                load += "    " + to + " = " + as("i.a" + num(i), t, U, 4) + ";\n";
            }
            for (auto& s : r.system) {
                string v;
                switch (s.name) {
                case N_POSITION: {
                    string p = builtin("position", "vec4<f32>");
                    load += "    " + to + " = bitcast<vec4<u32>>(vec4<f32>(" + p + ".xyz, 1.0 / " + p + ".w));\n";
                    continue;
                }
                case N_VERTEX_ID:
                case N_INSTANCE_ID:
                    if (!info_.extra) info_.extra = 1;
                    if (piece_) v = "(" + builtin("instance_index", "u32") + " - extra[0].y) " + (s.name == N_VERTEX_ID ? "%" : "/") + " max(1u, extra[0].z)";
                    else v = s.name == N_VERTEX_ID ? builtin("vertex_index", "u32") + " - extra[0].x" : builtin("instance_index", "u32") + " - extra[0].y";
                    break;
                case N_SAMPLE_INDEX: v = builtin("sample_index", "u32"); break;
                case N_FRONT_FACE: v = "select(0u, 0xffffffffu, " + builtin("front_facing", "bool") + ")"; break;
                case N_PRIMITIVE_ID:
                    g = "enable primitive_index;\n" + g;
                    v = builtin("primitive_index", "u32");
                    break;
                case N_LAYER:
                case N_VIEWPORT: v = "0u"; break;  // there is only the first
                default: continue;                 // the rasterizer has used them
                }
                load += "    " + to + "." + kXyzw[__builtin_ctz(s.mask)] + " = " + v + ";\n";
            }
        }
        for (u32 t : special_) {
            auto three = [&](const char* var, const char* b) {
                g += string("var<private> ") + var + ": vec4<u32>;\n";
                load += string("    ") + var + " = vec4<u32>(" + builtin(b, "vec3<u32>") + ", 0u);\n";
            };
            auto one = [&](const char* var, const char* b) {
                g += string("var<private> ") + var + ": u32;\n";
                load += string("    ") + var + " = " + builtin(b, "u32") + ";\n";
            };
            switch (t) {
            case INPUT_THREAD_ID: three("thread_id", "global_invocation_id"); break;
            case INPUT_THREAD_GROUP_ID: three("group_id", "workgroup_id"); break;
            case INPUT_THREAD_ID_IN_GROUP: three("local_id", "local_invocation_id"); break;
            case INPUT_THREAD_ID_IN_GROUP_FLATTENED: one("local_index", "local_invocation_index"); break;
            case INPUT_COVERAGE_MASK: one("coverage_in", "sample_mask"); break;
            default: fail("an input of type " + num(t));
            }
        }

        u32 clips = 0;
        string clip;
        if (stage_ == Stage::Vertex) out = "    @builtin(position) position: vec4<f32>,\n", save = "    var q: Out;\n";
        std::map<u32, Reg> last;  // what goes to the rasterizer: from here, or from the geometry shader
        if (piece_) {
            info_.extra = std::max(1u, info_.extra);
            const Info& gs = piece_->info;
            string run = "    gs_primitive_id = (" + builtin("instance_index", "u32") + " - extra[0].y) % max(1u, extra[0].z);\n    let corner = " + builtin("vertex_index", "u32") + ";\n";
            for (auto& [i, r] : out_)
                if (gs.inputs >> i & 1) run += "    gs_v" + num(i) + " = " + reg(index_out_, 'o', i) + ";\n";
            // Every other triangle of a strip goes the other way round.
            if (gs.topology == 4) run += "    let first = corner / 3u;\n    let k = corner % 3u;\n    let end = first + 2u;\n    gs_want = first + select(k, 3u - k, (first & 1u) == 1u && k > 0u);\n";
            else if (gs.topology == 2) run += "    let first = corner / 2u;\n    let end = first + 1u;\n    gs_want = first + corner % 2u;\n";
            else run += "    let first = corner;\n    let end = first;\n    gs_want = first;\n";
            save = run + "    gs_body();\n" + save;
            for (u32 i = 0; i < 32; ++i)
                if (gs.written >> i & 1) last[i];
            for (auto& s : gs.system) last[s.reg].system.push_back({s.name, s.mask});
            if (!index_out_)
                for (auto& [i, r] : out_) g += "var<private> o" + num(i) + ": vec4<u32>;\n";
        } else {
            last = out_;
        }
        auto from_reg = [&](u32 i) { return piece_ ? "gs_e" + num(i) : reg(index_out_, 'o', i); };
        for (auto& [i, r] : last) {
            string from = from_reg(i);
            if (!index_out_ && !piece_) g += "var<private> " + from + ": vec4<u32>;\n";
            for (auto& s : r.system) {
                if (s.name == N_POSITION) save += "    q.position = bitcast<vec4<f32>>(" + from + ");\n";
                if (s.name == N_LAYER || s.name == N_VIEWPORT) fail("a layer or viewport chosen by the vertex shader");
                if (s.name == N_CLIP && key_.clips)
                    for (u32 c = 0; c < 4; ++c)
                        if (s.mask >> c & 1) clip += "    q.clip[" + num(clips++) + "] = bitcast<f32>(" + from + "." + kXyzw[c] + ");\n";
            }
        }
        if (stage_ == Stage::Vertex) {
            if (clips) {
                g = "enable clip_distances;\n" + g;
                out += "    @builtin(clip_distances) clip: array<f32, " + num(clips) + ">,\n";
                save += clip;
                info_.clip = clips;
            }
            // What the pixel shader reads has to come from here, also what this one does not write.
            for (u32 i = 0; i < 32; ++i) {
                if (!(key_.next >> i & 1)) continue;
                T t = key_.next_mode[i] == 1 ? U : F;
                out += "    @location(" + num(location(key_.next, i)) + ") " + interpolation(key_.next_mode[i]) + "a" + num(i) + ": " + type(t, 4) + ",\n";
                if (last.count(i)) save += "    q.a" + num(i) + " = " + as(from_reg(i), U, t, 4) + ";\n";
            }
            // One that did not come out, or whose vertices are of two strips: all of them are at one place, outside.
            if (piece_) save += "    if (end >= min(gs_made, " + uint_(piece_->info.most) + ") || gs_strips[first] != gs_strips[end]) { q.position = vec4<f32>(2.0, 2.0, 2.0, 1.0); }\n";
        } else if (stage_ == Stage::Pixel) {
            if (key_.dual_source) g = "enable dual_source_blending;\n" + g;
            for (auto& [i, r] : out_) {
                if (i >= 8 || (key_.dual_source && i > 1)) continue;
                info_.outputs |= 1u << i;
                T t = T(key_.out[i]);
                u32 to = key_.second_first && i < 2 ? 1 - i : i;
                if (key_.second_first && to) continue;
                out += "    " + (key_.dual_source ? "@location(0) @blend_src(" + num(i) + ")" : "@location(" + num(to) + ")") + " c" + num(i) + ": " + type(t, 4) + ",\n";
                string v = as(reg(index_out_, 'o', i), U, t, 4);
                if (i == 0 && t == F && (key_.weigh[0] || key_.weigh[1]) && out_.count(1)) {
                    const string one = as(reg(index_out_, 'o', 1), U, F, 4), zeros = "vec4<f32>(0.0)", ones = "vec4<f32>(1.0)";
                    auto part = [&](u32 f, const char* color) {
                        if (!f) return string("1.0");
                        const string p = (key_.weigh_clamped ? "clamp(" + one + ", " + zeros + ", " + ones + ")" : one) + (f >= 18 ? ".w" : color);
                        return f & 1 ? "(1.0 - " + p + ")" : p;
                    };
                    save += "    let weight = vec4<f32>(vec3<f32>(" + part(key_.weigh[0], ".xyz") + "), " + part(key_.weigh[1], ".w") + ");\n";
                    v = "(" + (key_.weigh_clamped ? "clamp(" + v + ", " + zeros + ", " + ones + ")" : v) + " * weight)";
                }
                save += "    q.c" + num(i) + " = " + v + (key_.alpha_only >> i & 1 ? ".wwww" : "") + ";\n";
            }
            if (depth_) out += "    @builtin(frag_depth) depth: f32,\n", save += "    q.depth = depth_out;\n", g += "var<private> depth_out: f32;\n";
            if (coverage_) out += "    @builtin(sample_mask) coverage: u32,\n", save += "    q.coverage = coverage_out;\n", g += "var<private> coverage_out: u32;\n";
            if (!out.empty()) save = "    var q: Out;\n" + save;
        }
        if (info_.extra)
            g += string("@group(") + group() + ") @binding(" + num(kExtra) + ") var<uniform> extra: array<vec4<u32>, " + num(info_.extra) + ">;\n";
        g += global_ + body_;
        if (piece_) g += piece_->code;
        if (!in.empty()) g += "struct In {\n" + in + "}\n";
        if (!out.empty()) g += "struct Out {\n" + out + "}\n";
        if (stage_ == Stage::Compute) {
            if (group_[0] > 256 || group_[1] > 256 || group_[2] > 256 || group_[0] * group_[1] * group_[2] > 1024) fail("groups of too many threads");
            g += "@compute @workgroup_size(" + num(group_[0]) + ", " + num(group_[1]) + ", " + num(group_[2]) + ")\n";
        } else {
            g += stage_ == Stage::Pixel ? "@fragment\n" : "@vertex\n";
        }
        g += string("fn main(") + (in.empty() ? "" : "i: In") + ")" + (out.empty() ? "" : " -> Out") + " {\n" + load + "    body();\n" + save + (out.empty() ? "" : "    return q;\n") + "}\n";
        return g;
    }
    static string interpolation(u32 mode) {
        switch (mode) {
        case 1: return "@interpolate(flat) ";
        case 3: return "@interpolate(perspective, centroid) ";
        case 4: return "@interpolate(linear) ";
        case 5: return "@interpolate(linear, centroid) ";
        case 6: return "@interpolate(perspective, sample) ";
        case 7: return "@interpolate(linear, sample) ";
        }
        return "";
    }

    // ---- instructions ----

    void instruction() {
        u32 token = code_[at_], op = opcode(token), next = at_ + length(at_);
        if (op == CUSTOMDATA) {
            custom_data();
            at_ = next;
            return;
        }
        ++at_;
        int off[3] = {0, 0, 0};
        for (u32 e = token; e >> 31;) {
            e = code_[at_++];
            if ((e & 0x3F) == 1)
                for (int i = 0; i < 3; ++i) off[i] = int32_t(e << (19 - 4 * i)) >> 28;  // three signed 4-bit offsets at bit 9
        }
        bool sat = token >> 13 & 1;
        if ((op >= DCL_RESOURCE && op <= DCL_GLOBAL_FLAGS) || (op >= DCL_STREAM && op <= DCL_RESOURCE_STRUCTURED) || op == DCL_GS_INSTANCES) {
            declare(op, token);
        } else if (op == LABEL) {
            if (in_function_) body_ += "}\n";
            body_ += "fn label" + num(operand().idx[0].imm) + "() {\n";
            in_function_ = true;
        } else {
            if (!in_function_) {
                if (main_) return void(at_ = next);  // a return after the last one
                body_ += "fn body() {\n";
                in_function_ = main_ = true;
            }
            if (!nest_.empty() && nest_.back().kind == Nest::Switch && !nest_.back().labels.empty() && op != CASE && op != DEFAULT) {
                line("case " + nest_.back().labels + ": {");
                nest_.back().labels.clear();
                nest_.back().open = true;
            }
            if (!flow(op, token) && !texture(op, token, off) && !memory(op)) arithmetic(op, sat);
        }
        at_ = next;
    }

    string test(u32 token) {
        Operand o = operand();
        return scalar(o, U) + (token >> 18 & 1 ? " != 0u" : " == 0u");
    }

    bool flow(u32 op, u32 token) {
        switch (op) {
        case NOP: return true;
        case IF: {
            string c = test(token);
            line("if (" + c + ") {");
            nest_.push_back({Nest::If, {}});
            return true;
        }
        case ELSE: line("} else {"); return true;
        case ENDIF:
        case ENDLOOP:
            line("}");
            if (!nest_.empty()) nest_.pop_back();
            return true;
        case LOOP:
            line("loop {");
            nest_.push_back({Nest::Loop, {}});
            return true;
        case BREAK: line("break;"); return true;
        case CONTINUE: line("continue;"); return true;
        case BREAKC: line("if (" + test(token) + ") { break; }"); return true;
        case CONTINUEC: line("if (" + test(token) + ") { continue; }"); return true;
        case SWITCH: {
            string v = scalar(operand(), U);
            line("switch (" + v + ") {");
            nest_.push_back({Nest::Switch, {}});
            return true;
        }
        case CASE:
        case DEFAULT: {
            Nest& n = nest_.back();
            if (n.open) line("}"), n.open = false;
            string l = op == DEFAULT ? "default" : uint_(operand().imm[0]);
            if (op == DEFAULT) n.def = true;
            n.labels += (n.labels.empty() ? "" : ", ") + l;
            return true;
        }
        case ENDSWITCH:
            if (nest_.back().open) line("}");
            if (!nest_.back().def) line("default: {}");
            line("}");
            nest_.pop_back();
            return true;
        case RET:
            if (nest_.empty()) {  // the end of the function: what follows is another one
                body_ += "}\n";
                in_function_ = false;
            } else {
                line("return;");
            }
            return true;
        case RETC: line("if (" + test(token) + ") { return; }"); return true;
        case CALL: line("label" + num(operand().idx[0].imm) + "();"); return true;
        case CALLC: {
            string c = test(token);
            line("if (" + c + ") { label" + num(operand().idx[0].imm) + "(); }");
            return true;
        }
        case EMIT: line("emit();"); return true;
        case CUT: line("strip++;"); return true;
        case EMITTHENCUT: line("emit();"), line("strip++;"); return true;
        case EMIT_STREAM:
        case CUT_STREAM:
        case EMITTHENCUT_STREAM:
            if (operand().idx[0].imm) return true;  // the rasterizer has the first
            if (op != CUT_STREAM) line("emit();");
            if (op != EMIT_STREAM) line("strip++;");
            return true;
        case DISCARD: line("if (" + test(token) + ") { discard; }"); return true;
        case SYNC: {
            u32 f = token >> 11 & 0xF;  // 1 threads, 2 group memory, 4 UAVs of the group, 8 UAVs
            if (stage_ != Stage::Compute) return true;
            if (f & 0xC) line("storageBarrier();");
            if (f & 0xC) line("textureBarrier();");
            if (f & 3) line("workgroupBarrier();");
            return true;
        }
        }
        return false;
    }

    // ---- textures ----

    static u32 spatial(Dim d) {
        static constexpr u8 n[] = {0, 1, 1, 2, 2, 3, 3, 1, 2, 2, 3};
        return n[d];
    }
    static bool layered(Dim d) { return d == Tex1DArray || d == Tex2DArray || d == Tex2DMSArray || d == CubeArray; }
    static u32 low(u32 n) { return (1u << n) - 1; }

    Resource& resource(const Operand& o) {
        auto& set = o.type == UNORDERED_ACCESS_VIEW ? uavs_ : o.type == THREAD_GROUP_SHARED_MEMORY ? groups_ : srvs_;
        auto it = set.find(o.idx[0].imm);
        if (it == set.end()) fail("a resource that was not declared");
        return it->second;
    }
    string name(const Operand& res) { return (res.type == UNORDERED_ACCESS_VIEW ? "u" : res.type == THREAD_GROUP_SHARED_MEMORY ? "g" : "t_") + num(res.idx[0].imm); }

    // The place to sample, in the texture as WebGPU has it, and the layer after it.
    string where(const Operand& at, const Resource& r, string& xy) {
        bool line_only = r.dim == Tex1D || r.dim == Tex1DArray;
        xy = let(line_only ? "vec2<f32>(" + src(at, 1, F) + ", 0.5)" : src(at, low(spatial(r.dim)), F));
        return layered(r.dim) ? xy + ", " + let("i32(round(max(" + src(at, 1u << spatial(r.dim), F) + ", 0.0)))") : xy;
    }
    // A texel as Direct3D has it.
    string fixed(const Resource& r, const string& v, bool one_number) {
        u8 fix = key_.fix[r.slot & 127];
        T t = r.t;
        string x = let(one_number ? "vec4<f32>(" + v + ", 0.0, 0.0, 1.0)" : v);
        if (fix == web::Opaque && t == F) return "vec4<f32>(" + x + ".xyz, 1.0)";
        if (fix == web::AlphaOnly && t == F) return "vec4<f32>(0.0, 0.0, 0.0, " + x + ".x)";
        if (fix == web::StencilInGreen && t == U) return "vec4<u32>(0u, " + x + ".x, 0u, 1u)";
        return x;
    }
    string bordered(const Resource& r, u32 sampler, const string& xy, const string& v) {
        const Border& b = key_.border[sampler & 15];
        u32 n = spatial(r.dim);
        if (r.dim == Cube || r.dim == CubeArray || r.t != F || !(b.axes & low(n))) return v;
        string out;
        for (u32 i = 0; i < n; ++i)
            if (b.axes >> i & 1) out += (out.empty() ? "" : " || ") + (xy + "." + kXyzw[i] + " < 0.0 || " + xy + "." + kXyzw[i] + " >= 1.0");
        string c;
        for (int i = 0; i < 4; ++i) {
            u32 bits;
            std::memcpy(&bits, &b.color[i], 4);
            if ((bits >> 23 & 0xFF) == 0xFF) bits = 0;
            c += (i ? ", " : "") + ("bitcast<f32>(" + uint_(bits) + ")");
        }
        return "select(" + v + ", vec4<f32>(" + c + "), " + out + ")";
    }

    bool texture(u32 op, u32 token, const int* off) {
        bool offsets = off[0] || off[1] || off[2];
        auto offset = [&](const Resource& r) -> string {
            u32 n = r.dim == Tex3D ? 3 : 2;
            if (!offsets || r.dim == Cube || r.dim == CubeArray) return "";
            string s = ", vec" + num(n) + "<i32>(";
            for (u32 i = 0; i < n; ++i) s += (i ? ", " : "") + num_i(i < spatial(r.dim) ? off[i] : 0);
            return s + ")";
        };
        auto pair = [&](const Resource& r, const Operand& smp) {
            std::pair<u8, u8> p{u8(r.slot), u8(smp.idx[0].imm)};
            for (auto& q : info_.sampled)
                if (q == p) return;
            info_.sampled.push_back(p);
        };
        switch (op) {
        case SAMPLE: case SAMPLE_B: case SAMPLE_L: case SAMPLE_D: case SAMPLE_C: case SAMPLE_C_LZ: {
            Operand to = operand(), at = operand(), res = operand(), smp = operand();
            Resource& r = resource(res);
            pair(r, smp);
            string xy, p = where(at, r, xy), t = name(res), s = "s" + num(smp.idx[0].imm), a = t + ", " + s + ", " + p, v;
            bool pixel = stage_ == Stage::Pixel;
            if (r.t != F) fail("a sampler with a texture of integers");
            if (op == SAMPLE_C || op == SAMPLE_C_LZ) {
                string ref = scalar(operand(), F);
                v = string(op == SAMPLE_C && pixel ? "textureSampleCompare(" : "textureSampleCompareLevel(") + a + ", " + ref + offset(r) + ")";
                store(to, splat(let(v), F, count(to.mask)), F);
                return true;
            }
            if (op == SAMPLE && pixel) v = "textureSample(" + a + offset(r) + ")";
            else if (op == SAMPLE) v = "textureSampleLevel(" + a + (r.compared ? ", 0i" : ", 0.0") + offset(r) + ")";
            else if (op == SAMPLE_L) {
                string l = scalar(operand(), F);
                v = "textureSampleLevel(" + a + ", " + (r.compared ? "i32(" + l + ")" : l) + offset(r) + ")";
            } else if (r.compared) {
                v = "textureSampleLevel(" + a + ", 0i" + offset(r) + ")";
            } else if (op == SAMPLE_B) {
                string b = scalar(operand(), F);
                v = pixel ? "textureSampleBias(" + a + ", clamp(" + b + ", -16.0, 15.99)" + offset(r) + ")" : "textureSampleLevel(" + a + ", 0.0" + offset(r) + ")";
            } else {
                bool one = spatial(r.dim) == 1;
                auto gradient = [&] {
                    Operand o = operand();
                    return one ? "vec2<f32>(" + src(o, 1, F) + ", 0.0)" : src(o, low(spatial(r.dim)), F);
                };
                string dx = gradient(), dy = gradient();
                v = "textureSampleGrad(" + a + ", " + dx + ", " + dy + offset(r) + ")";
            }
            store4(to, res, bordered(r, smp.idx[0].imm, xy, fixed(r, v, r.compared)), F);
            return true;
        }
        case GATHER4: case GATHER4_C: case GATHER4_PO: case GATHER4_PO_C: {
            Operand to = operand(), at = operand(), po;
            bool programmed = op == GATHER4_PO || op == GATHER4_PO_C;
            if (programmed) po = operand();
            Operand res = operand(), smp = operand();
            Resource& r = resource(res);
            pair(r, smp);
            string xy, t = name(res), p = where(at, r, xy), s = "s" + num(smp.idx[0].imm);
            if (programmed) {  // WGSL wants its offsets constant
                string moved = let(xy + " + vec2<f32>(" + src(po, 3, I) + ") / vec2<f32>(textureDimensions(" + t + "))");
                p.replace(0, xy.size(), moved);
            }
            string v;
            if (op == GATHER4_C || op == GATHER4_PO_C) v = "textureGatherCompare(" + t + ", " + s + ", " + p + ", " + scalar(operand(), F) + offset(r) + ")";
            else if (r.compared) v = "textureGather(" + t + ", " + s + ", " + p + offset(r) + ")";
            else v = "textureGather(" + num(smp.swizzle[0]) + ", " + t + ", " + s + ", " + p + offset(r) + ")";
            store4(to, res, v, r.t);
            return true;
        }
        case LD: case LD_MS: {
            Operand to = operand(), at = operand(), res = operand();
            Resource& r = resource(res);
            string t = name(res);
            u32 n = spatial(r.dim);
            if (r.dim == Buffer) {
                store4(to, res, t + "_texel(" + src(at, 1, I) + (off[0] ? " + " + num_i(off[0]) : "") + ")", r.t);
                return true;
            }
            string xy = n == 1 ? "vec2<i32>(" + src(at, 1, I) + ", 0i)" : src(at, low(n), I);
            if (offsets) {
                xy += n == 3 ? " + vec3<i32>(" : " + vec2<i32>(";
                for (u32 i = 0; i < (n == 3 ? 3u : 2u); ++i) xy += (i ? ", " : "") + num_i(i < n ? off[i] : 0);
                xy += ")";
            }
            xy = let(xy);
            string layer = layered(r.dim) ? let(src(at, 1u << n, I)) : "", last, size, inside;
            if (op == LD_MS || r.dim == Tex2DMS) {
                last = let(op == LD_MS ? scalar(operand(), I) : "0i");
                size = "textureDimensions(" + t + ")";
                inside = "u32(" + last + ") < textureNumSamples(" + t + ")";
            } else {
                last = let(src(at, 8, I));
                size = "textureDimensions(" + t + ", max(" + last + ", 0i))";
                inside = "u32(" + last + ") < textureNumLevels(" + t + ")";
            }
            string big = n == 3 ? "vec3<u32>" : "vec2<u32>";
            inside += " && all(" + big + "(" + xy + ") < " + size + ")";
            if (!layer.empty()) inside += " && u32(" + layer + ") < textureNumLayers(" + t + ")";
            string v = fixed(r, "textureLoad(" + t + ", " + xy + (layer.empty() ? "" : ", " + layer) + ", " + last + ")", r.compared);
            store4(to, res, "select(" + type(r.t, 4) + "(), " + v + ", " + inside + ")", r.t);  // outside it is all nought
            return true;
        }
        case LD_UAV_TYPED: {
            Operand to = operand(), at = operand(), res = operand();
            Resource& r = resource(res);
            if (r.dim == Buffer) store4(to, res, name(res) + "_texel(" + src(at, 1, I) + ")", r.t);
            else store4(to, res, "textureLoad(" + name(res) + ", " + texel_at(at, r) + ")", r.t);
            return true;
        }
        case STORE_UAV_TYPED: {
            Operand res = operand(), at = operand(), v = operand();
            Resource& r = resource(res);
            string to = r.dim == Buffer ? src(at, 1, I) : texel_at(at, r), x = src(v, 0xF, r.t);
            line((r.dim == Buffer ? name(res) + "_put(" : "textureStore(" + name(res) + ", ") + to + ", " + x + ");");
            return true;
        }
        case RESINFO: {
            Operand to = operand(), level = operand(), res = operand();
            Resource& r = resource(res);
            u32 kind = token >> 11 & 3;  // 0 float, 1 reciprocal, 2 integer
            bool levels = res.type != UNORDERED_ACCESS_VIEW && r.dim != Tex2DMS;
            string t = name(res), l = levels ? let(src(level, 1, U)) : "";
            string size = let("textureDimensions(" + t + (levels ? ", min(" + l + ", textureNumLevels(" + t + ") - 1u)" : "") + ")");
            u32 n = r.dim == Cube || r.dim == CubeArray ? 2 : spatial(r.dim);
            string v = "vec4<u32>(" + size + ".x, " + (n > 1 ? size + ".y" : layered(r.dim) ? "textureNumLayers(" + t + ")" : "0u") + ", ";
            v += n > 2 ? size + ".z" : n == 2 && layered(r.dim) ? "textureNumLayers(" + t + ")" : "0u";
            v += string(", ") + (levels ? "textureNumLevels(" + t + ")" : "1u") + ")";
            if (levels) v = "select(vec4<u32>(0u, 0u, 0u, textureNumLevels(" + t + ")), " + v + ", " + l + " < textureNumLevels(" + t + "))";
            if (kind == 2) {
                store4(to, res, v, U);
                return true;
            }
            v = let("vec4<f32>(" + v + ")");
            if (kind == 1) {
                string p;
                for (u32 i = 0; i < 4; ++i) p += (i ? ", " : "") + (i < n ? "1.0 / " + v + "." + kXyzw[i] : v + "." + kXyzw[i]);
                v = "vec4<f32>(" + p + ")";
            }
            store4(to, res, v, F);
            return true;
        }
        case BUFINFO: {
            Operand to = operand(), res = operand();
            Resource& r = resource(res);
            string v = r.kind == Kind::TypedBuffer || r.kind == Kind::ImageBuffer ? row(r) + ".z" : r.stride ? row(r) + ".y / " + uint_(std::max(1u, r.stride / 4)) : row(r) + ".y * 4u";
            store(to, splat(v, U, count(to.mask)), U);
            return true;
        }
        case SAMPLE_INFO: {
            Operand to = operand(), res = operand();
            string n = res.type == RESOURCE ? "textureNumSamples(" + name(res) + ")" : "1u";
            bool integer = token >> 11 & 3;
            store4(to, res, integer ? "vec4<u32>(" + n + ", 0u, 0u, 0u)" : "vec4<f32>(f32(" + n + "), 0.0, 0.0, 0.0)", integer ? U : F);
            return true;
        }
        case SAMPLE_POS: {
            Operand to = operand(), res = operand(), which = operand();
            // The standard pattern of four samples: WebGPU has only that, and one.
            string n = res.type == RESOURCE ? "textureNumSamples(" + name(res) + ")" : "1u", i = scalar(which, U);
            string p = let("array<vec4<f32>, 4>(vec4<f32>(-0.125, -0.375, 0.0, 0.0), vec4<f32>(0.375, -0.125, 0.0, 0.0), vec4<f32>(-0.375, 0.125, 0.0, 0.0), vec4<f32>(0.125, 0.375, 0.0, 0.0))");
            store4(to, res, "select(vec4<f32>(), " + p + "[(" + i + ") & 3u], " + n + " == 4u)", F);
            return true;
        }
        case LOD: {
            Operand to = operand(), at = operand(), res = operand();
            operand();
            Resource& r = resource(res);
            u32 n = spatial(r.dim);
            // WGSL cannot ask for it: this is how it is defined, but for what anisotropy does.
            string xy = let(src(at, low(n), F)), t = name(res), size = n == 1 ? "f32(textureDimensions(" + t + ").x)" : n == 3 && r.dim == Tex3D ? "vec3<f32>(textureDimensions(" + t + "))" : "vec2<f32>(textureDimensions(" + t + "))";
            if (r.dim == Cube || r.dim == CubeArray) fail("the level of detail of a cube");
            string dx = let("dpdx(" + xy + ") * " + size), dy = let("dpdy(" + xy + ") * " + size);
            string l = let("log2(max(max(length(" + dx + "), length(" + dy + ")), 1e-20))");
            store4(to, res, "vec4<f32>(clamp(" + l + ", 0.0, f32(textureNumLevels(" + t + ") - 1u)), " + l + ", 0.0, 0.0)", F);
            return true;
        }
        }
        return false;
    }
    static string num_i(int v) { return std::to_string(v) + "i"; }
    string texel_at(const Operand& at, const Resource& r) {
        u32 n = spatial(r.dim);
        string xy = n == 1 ? "vec2<i32>(" + src(at, 1, I) + ", 0i)" : src(at, low(n), I);
        return layered(r.dim) ? xy + ", " + src(at, 1u << n, I) : xy;
    }

    // ---- buffers ----

    // The address, in words, of byte `offset` of element `element`.
    string word(const Resource& r, const string& element, const string& offset) {
        return r.stride ? let("(" + element + " * " + uint_(r.stride) + " + " + offset + ") >> 2u") : let(offset + " >> 2u");
    }

    bool memory(u32 op) {
        switch (op) {
        case LD_RAW: case LD_STRUCTURED: {
            Operand to = operand(), at = operand(), off;
            if (op == LD_STRUCTURED) off = operand();
            Operand res = operand();
            Resource& r = resource(res);
            string w = op == LD_STRUCTURED ? word(r, scalar(at, U), scalar(off, U)) : word(r, "", scalar(at, U)), v;
            int n = count(to.mask);
            for (u32 i = 0; i < 4; ++i)
                if (to.mask >> i & 1) v += (v.empty() ? "" : ", ") + name(res) + "_at(" + w + " + " + uint_(res.swizzle[i]) + ")";
            store(to, n == 1 ? v : type(U, n) + "(" + v + ")", U);
            return true;
        }
        case STORE_RAW: case STORE_STRUCTURED: {
            Operand res = operand(), at = operand(), off;
            if (op == STORE_STRUCTURED) off = operand();
            Operand v = operand();
            Resource& r = resource(res);
            string w = op == STORE_STRUCTURED ? word(r, scalar(at, U), scalar(off, U)) : word(r, "", scalar(at, U));
            u32 k = 0;
            for (u32 i = 0; i < 4; ++i)
                if (res.mask >> i & 1) {
                    string x = src(v, 1u << i, U);
                    line(name(res) + "_set(" + w + " + " + uint_(k++) + ", " + x + ");");
                }
            return true;
        }
        case IMM_ALLOC: case IMM_CONSUME: {
            Operand to = operand(), res = operand();
            string c = "&c" + num(res.idx[0].imm);
            store(to, let(op == IMM_ALLOC ? "atomicAdd(" + c + ", 1u)" : "atomicSub(" + c + ", 1u) - 1u"), U);
            return true;
        }
        }
        if (op < ATOMIC_AND || op > IMM_UMIN) return false;
        bool gives = op >= IMM_IADD;
        Operand to;
        if (gives) to = operand();
        Operand res = operand(), at = operand();
        Resource& r = resource(res);
        string w, limit;
        if (r.kind == Kind::ImageBuffer) w = let(src(at, 1, U));
        else if (r.stride) w = word(r, src(at, 1, U), src(at, 2, U));  // the address has the element in x and the byte in y
        else w = word(r, "", scalar(at, U));
        bool group = res.type == THREAD_GROUP_SHARED_MEMORY;
        string p = "&" + name(res) + "[" + (group ? "" : row(r) + ".x + ") + w + "]", x = scalar(operand(), U), call, old = "t" + num(names_++);
        limit = group ? uint_(r.words) : row(r) + ".y";
        auto simple = [&](const char* f) { call = old + " = " + f + "(" + p + ", " + x + ");"; };
        // Of signed numbers there is no other way: the memory is of unsigned ones.
        auto signed_one = [&](const char* f) {
            string seen = "t" + num(names_++), got = "t" + num(names_++);
            call = "var " + seen + " = atomicLoad(" + p + ");\nloop {\nlet " + got + " = atomicCompareExchangeWeak(" + p + ", " + seen + ", bitcast<u32>(" + f + "(bitcast<i32>(" + seen +
                   "), bitcast<i32>(" + x + "))));\nif (" + got + ".exchanged) { break; }\n" + seen + " = " + got + ".old_value;\n}\n" + old + " = " + seen + ";";
        };
        switch (op) {
        case ATOMIC_CMP_STORE: case IMM_CMP_EXCH: {
            string v = scalar(operand(), U), got = "t" + num(names_++);
            // The weak one may fail for no reason.
            call = "loop {\nlet " + got + " = atomicCompareExchangeWeak(" + p + ", " + x + ", " + v + ");\n" + old + " = " + got + ".old_value;\nif (" + got + ".exchanged || " + got + ".old_value != " + x + ") { break; }\n}";
            break;
        }
        case ATOMIC_AND: case IMM_AND: simple("atomicAnd"); break;
        case ATOMIC_OR: case IMM_OR: simple("atomicOr"); break;
        case ATOMIC_XOR: case IMM_XOR: simple("atomicXor"); break;
        case ATOMIC_IADD: case IMM_IADD: simple("atomicAdd"); break;
        case ATOMIC_UMAX: case IMM_UMAX: simple("atomicMax"); break;
        case ATOMIC_UMIN: case IMM_UMIN: simple("atomicMin"); break;
        case ATOMIC_IMAX: case IMM_IMAX: signed_one("max"); break;
        case ATOMIC_IMIN: case IMM_IMIN: signed_one("min"); break;
        default: simple("atomicExchange"); break;
        }
        line("var " + old + " = 0u;");
        line("if (" + w + " < " + limit + ") {\n" + call + "\n}");
        if (gives) store(to, old, U);
        return true;
    }

    // ---- arithmetic ----

    void compare(const char* o, T t) {
        Operand to = operand(), a = operand(), b = operand();
        int n = count(to.mask);
        string x = src(a, to.mask, t), y = src(b, to.mask, t);
        store(to, "select(" + splat("0u", U, n) + ", " + splat("0xffffffffu", U, n) + ", " + x + " " + o + " " + y + ")", U);
    }
    void binary(const char* o, T t, bool sat = false) {
        Operand to = operand(), a = operand(), b = operand();
        string x = src(a, to.mask, t), y = src(b, to.mask, t);
        store(to, "(" + x + " " + o + " " + y + ")", t, sat);
    }
    void call2(const char* f, T t, bool sat = false) {
        Operand to = operand(), a = operand(), b = operand();
        string x = src(a, to.mask, t), y = src(b, to.mask, t);
        store(to, string(f) + "(" + x + ", " + y + ")", t, sat);
    }
    void call1(const char* f, T t, bool sat = false) {
        Operand to = operand(), a = operand();
        store(to, string(f) + "(" + src(a, to.mask, t) + ")", t, sat);
    }
    void convert(T from, T to_type, bool sat = false) {
        Operand to = operand(), a = operand();
        store(to, type(to_type, count(to.mask)) + "(" + src(a, to.mask, from) + ")", to_type, sat);
    }
    void shift(const char* o, T t) {
        Operand to = operand(), a = operand(), b = operand();
        int n = count(to.mask);
        string x = src(a, to.mask, t), y = src(b, to.mask, U);
        store(to, "(" + x + " " + o + " (" + y + " & " + splat("31u", U, n) + "))", t);
    }
    // One component at a time.
    template <typename G>
    void each(const Operand& to, T t, G one) {
        string v;
        int n = count(to.mask);
        for (u32 i = 0; i < 4; ++i)
            if (to.mask >> i & 1) v += (v.empty() ? "" : ", ") + let(one(1u << i));
        store(to, n == 1 ? v : type(t, n) + "(" + v + ")", t);
    }
    std::set<string> helpers_;
    void helper(const char* name, const char* text) {
        if (helpers_.insert(name).second) global_ += text;
    }

    static bool floats(const Operand& o) { return o.neg || o.abs; }

    void arithmetic(u32 op, bool sat) {
        switch (op) {
        case MOV: {
            Operand to = operand(), a = operand();
            T t = sat || floats(a) ? F : U;
            store(to, src(a, to.mask, t), t, sat);
            return;
        }
        case MOVC: {
            Operand to = operand(), c = operand(), a = operand(), b = operand();
            T t = sat || floats(a) || floats(b) ? F : U;
            int n = count(to.mask);
            string x = src(a, to.mask, t), y = src(b, to.mask, t), z = src(c, to.mask, U);
            store(to, "select(" + y + ", " + x + ", " + z + " != " + splat("0u", U, n) + ")", t, sat);
            return;
        }
        case SWAPC: {
            Operand to0 = operand(), to1 = operand(), c = operand(), a = operand(), b = operand();
            auto pick = [&](const Operand& to, const Operand& yes, const Operand& no) {
                string x = src(yes, to.mask, F), y = src(no, to.mask, F), z = src(c, to.mask, U);
                return let("select(" + y + ", " + x + ", " + z + " != " + splat("0u", U, count(to.mask)) + ")");
            };
            string v0 = pick(to0, b, a), v1 = pick(to1, a, b);
            store(to0, v0, F, sat);
            store(to1, v1, F, sat);
            return;
        }
        case ADD: return binary("+", F, sat);
        case MUL: return binary("*", F, sat);
        case DIV: return binary("/", F, sat);
        case MIN: return call2("min", F, sat);
        case MAX: return call2("max", F, sat);
        case MAD: {
            Operand to = operand(), a = operand(), b = operand(), c = operand();
            string x = src(a, to.mask, F), y = src(b, to.mask, F), z = src(c, to.mask, F);
            store(to, "(" + x + " * " + y + " + " + z + ")", F, sat);
            return;
        }
        case DP2: case DP3: case DP4: {
            Operand to = operand(), a = operand(), b = operand();
            u32 m = op == DP2 ? 3 : op == DP3 ? 7 : 15;
            string x = src(a, m, F), y = src(b, m, F);
            store(to, splat("dot(" + x + ", " + y + ")", F, count(to.mask)), F, sat);
            return;
        }
        case RCP: {
            Operand to = operand(), a = operand();
            store(to, "(" + splat("1.0", F, count(to.mask)) + " / " + src(a, to.mask, F) + ")", F, sat);
            return;
        }
        case SQRT: return call1("sqrt", F, sat);
        case RSQ: return call1("inverseSqrt", F, sat);
        case EXP: return call1("exp2", F, sat);
        case LOG: return call1("log2", F, sat);
        case FRC: return call1("fract", F, sat);
        case ROUND_NE: return call1("round", F, sat);
        case ROUND_NI: return call1("floor", F, sat);
        case ROUND_PI: return call1("ceil", F, sat);
        case ROUND_Z: return call1("trunc", F, sat);
        case DERIV_RTX: return call1("dpdx", F, sat);
        case DERIV_RTY: return call1("dpdy", F, sat);
        case DERIV_RTX_COARSE: return call1("dpdxCoarse", F, sat);
        case DERIV_RTY_COARSE: return call1("dpdyCoarse", F, sat);
        case DERIV_RTX_FINE: return call1("dpdxFine", F, sat);
        case DERIV_RTY_FINE: return call1("dpdyFine", F, sat);
        case SINCOS: {
            Operand s = operand(), c = operand(), a = operand();
            string vs = s.type == NUL ? "" : let("sin(" + src(a, s.mask, F) + ")"), vc = c.type == NUL ? "" : let("cos(" + src(a, c.mask, F) + ")");
            store(s, vs, F, sat);
            store(c, vc, F, sat);
            return;
        }
        case EQ: return compare("==", F);
        case NE: return compare("!=", F);
        case LT: return compare("<", F);
        case GE: return compare(">=", F);
        case IEQ: return compare("==", U);
        case INE: return compare("!=", U);
        case ILT: return compare("<", I);
        case IGE: return compare(">=", I);
        case ULT: return compare("<", U);
        case UGE: return compare(">=", U);
        case IADD: return binary("+", I);
        case AND: return binary("&", U);
        case OR: return binary("|", U);
        case XOR: return binary("^", U);
        case NOT: return call1("~", U);
        case INEG: return call1("-", I);
        case IMAX: return call2("max", I);
        case IMIN: return call2("min", I);
        case UMAX: return call2("max", U);
        case UMIN: return call2("min", U);
        case ISHL: return shift("<<", U);
        case USHR: return shift(">>", U);
        case ISHR: return shift(">>", I);
        case ITOF: return convert(I, F);
        case UTOF: return convert(U, F);
        case FTOI:
        case FTOU: {  // out of range goes to the nearest there is, as in WGSL; and not a number to nought
            Operand to = operand(), a = operand();
            int n = count(to.mask);
            T t = op == FTOI ? I : U;
            string x = let(src(a, to.mask, F));
            store(to, "select(" + type(t, n) + "(), " + type(t, n) + "(" + x + "), " + x + " == " + x + ")", t);
            return;
        }
        case IMUL:
        case UMUL: {
            Operand hi = operand(), lo = operand(), a = operand(), b = operand();
            T t = op == IMUL ? I : U;
            string h, l;
            if (hi.type != NUL) {
                helper("high", "fn high(a: u32, b: u32) -> u32 {\n    let p = (a & 0xffffu) * (b & 0xffffu);\n    let q = (a >> 16u) * (b & 0xffffu) + (p >> 16u);\n"
                               "    let r = (a & 0xffffu) * (b >> 16u) + (q & 0xffffu);\n    return (a >> 16u) * (b >> 16u) + (q >> 16u) + (r >> 16u);\n}\n");
                string v;
                for (u32 i = 0; i < 4; ++i) {
                    if (!(hi.mask >> i & 1)) continue;
                    string x = let(src(a, 1u << i, U)), y = let(src(b, 1u << i, U)), w = "high(" + x + ", " + y + ")";
                    if (t == I) w += " - select(0u, " + y + ", (" + x + " >> 31u) != 0u) - select(0u, " + x + ", (" + y + " >> 31u) != 0u)";
                    v += (v.empty() ? "" : ", ") + w;
                }
                h = let(count(hi.mask) == 1 ? v : type(U, count(hi.mask)) + "(" + v + ")");
            }
            if (lo.type != NUL) {
                string x = src(a, lo.mask, U), y = src(b, lo.mask, U);
                l = let(x + " * " + y);
            }
            store(hi, h, U);
            store(lo, l, U);
            return;
        }
        case IMAD:
        case UMAD: {
            Operand to = operand(), a = operand(), b = operand(), c = operand();
            string x = src(a, to.mask, U), y = src(b, to.mask, U), z = src(c, to.mask, U);
            store(to, "(" + x + " * " + y + " + " + z + ")", U);
            return;
        }
        case UDIV: {
            Operand q = operand(), r = operand(), a = operand(), b = operand();
            string v[2];
            for (int k = 0; k < 2; ++k) {  // dividing by nought gives all ones
                const Operand& to = k ? r : q;
                if (to.type == NUL) continue;
                int n = count(to.mask);
                string x = src(a, to.mask, U), y = let(src(b, to.mask, U)), none = y + " == " + splat("0u", U, n);
                v[k] = let("select(" + x + (k ? " % " : " / ") + "max(" + y + ", " + splat("1u", U, n) + "), " + splat("0xffffffffu", U, n) + ", " + none + ")");
            }
            store(q, v[0], U);
            store(r, v[1], U);
            return;
        }
        case UADDC:
        case USUBB: {
            Operand to = operand(), carry = operand(), a = operand(), b = operand();
            string v[2];
            for (int k = 0; k < 2; ++k) {
                const Operand& d = k ? carry : to;
                if (d.type == NUL) continue;
                int n = count(d.mask);
                string x = let(src(a, d.mask, U)), y = let(src(b, d.mask, U)), s = x + (op == UADDC ? " + " : " - ") + y;
                v[k] = k ? let("select(" + splat("0u", U, n) + ", " + splat("1u", U, n) + ", " + (op == UADDC ? "(" + s + ") < " + x : x + " < " + y) + ")") : let(s);
            }
            store(to, v[0], U);
            store(carry, v[1], U);
            return;
        }
        case COUNTBITS: return call1("countOneBits", U);
        case BFREV: return call1("reverseBits", U);
        case FIRSTBIT_LO: return call1("firstTrailingBit", U);
        case FIRSTBIT_HI:
        case FIRSTBIT_SHI: {  // counted from the top; WGSL counts from the bottom
            Operand to = operand(), a = operand();
            int n = count(to.mask);
            T t = op == FIRSTBIT_HI ? U : I;
            string v = let(as("firstLeadingBit(" + src(a, to.mask, t) + ")", t, U, n)), none = splat("0xffffffffu", U, n);
            store(to, "select(" + splat("31u", U, n) + " - " + v + ", " + none + ", " + v + " == " + none + ")", U);
            return;
        }
        case UBFE:
        case IBFE: {
            Operand to = operand(), width = operand(), offset = operand(), a = operand();
            T t = op == IBFE ? I : U;
            each(to, t, [&](u32 m) {
                string w = src(width, m, U), o = src(offset, m, U);
                return "extractBits(" + src(a, m, t) + ", " + o + " & 31u, " + w + " & 31u)";
            });
            return;
        }
        case BFI: {
            Operand to = operand(), width = operand(), offset = operand(), a = operand(), b = operand();
            each(to, U, [&](u32 m) {
                string w = src(width, m, U), o = src(offset, m, U), x = src(a, m, U), y = src(b, m, U);
                return "insertBits(" + y + ", " + x + ", " + o + " & 31u, " + w + " & 31u)";
            });
            return;
        }
        case F32TOF16: {
            Operand to = operand(), a = operand();
            each(to, U, [&](u32 m) { return "pack2x16float(vec2<f32>(" + src(a, m, F) + ", 0.0))"; });
            return;
        }
        case F16TOF32: {
            Operand to = operand(), a = operand();
            each(to, F, [&](u32 m) { return "unpack2x16float(" + src(a, m, U) + " & 0xffffu).x"; });
            return;
        }
        case EVAL_SNAPPED:
        case EVAL_SAMPLE_INDEX:
        case EVAL_CENTROID: {  // WGSL evaluates inputs only where the shader runs; a step to the side goes by the slope
            Operand to = operand(), a = operand();
            string v = let(src(a, 0xF, F));
            if (op == EVAL_SNAPPED) {
                string o = let("vec2<f32>(" + src(operand(), 3, I) + ") / 16.0");
                v = let(v + " + dpdx(" + v + ") * " + o + ".x + dpdy(" + v + ") * " + o + ".y");
            }
            string s;
            for (u32 i = 0; i < 4; ++i)
                if (to.mask >> i & 1) s += kXyzw[i];
            store(to, v + "." + s, F, sat);
            return;
        }
        }
        fail("instruction " + num(op));
    }
};

// Runs a geometry shader for a primitive, with what its registers hold known only by where it came from.
class Passing : Reader {
public:
    Passing(const u32* code, u32 words) : Reader(code, words) {}

    // Which vertex the registers of `flat` are from; -1 when it does not just pass on what is read.
    int lead(u32 primitive, u32 read, u32 flat) {
        primitive_ = primitive;
        end_ = std::min(end_, code_[1]);
        for (at_ = 2; at_ < end_;) {
            const u32 token = code_[at_], op = opcode(token), next = at_ + length(at_);
            ++at_;
            if (op == RET) break;
            if (op == CUSTOMDATA) return -1;
            skip_extended(token);
            if (!step(op, token)) return -1;
            at_ = next;
        }
        if (made_.size() != vertices_ || vertices_ < 2) return -1;
        int from = -1;
        for (u32 k = 0; k < vertices_; ++k)
            for (auto& [at, v] : made_[k]) {
                const u32 reg = at / 4;
                if (!(read >> reg & 1) && !(system_ >> reg & 1)) continue;
                if (v.known || v.reg != at) return -1;
                if (flat >> reg & 1 && !(system_ >> reg & 1)) {
                    if (from >= 0 && from != int(v.vertex)) return -1;
                    from = int(v.vertex);
                } else if (v.vertex != k) {
                    return -1;
                }
            }
        return std::max(from, 0);
    }

private:
    struct Value {
        bool known = false;
        u32 number = 0, vertex = ~0u, reg = 0;  // the register's number times four, and the component
    };
    u32 primitive_ = 0, vertices_ = 0, system_ = 0;
    std::map<u32, Value> temps_, out_;
    std::vector<std::map<u32, Value>> made_;

    Value get(const Operand& o, u32 comp) {
        const u32 c = o.swizzle[comp];
        if (o.abs || (o.neg && o.type != IMMEDIATE32 && o.type != TEMP)) fail("");
        Value v;
        auto index = [&](const Index& x) {
            if (!x.relative) return x.imm;
            if (x.rel_type != TEMP || !temps_[x.rel_reg * 4 + x.rel_comp].known) fail("");
            return x.imm + temps_[x.rel_reg * 4 + x.rel_comp].number;
        };
        if (o.type == IMMEDIATE32) v = {true, o.imm[o.comps == 4 ? c : 0]};
        else if (o.type == INPUT_PRIMITIVEID) v = {true, primitive_};
        else if (o.type == TEMP) v = temps_[index(o.idx[0]) * 4 + c];
        else if (o.type == INPUT) v = {false, 0, index(o.idx[0]), index(o.idx[1]) * 4 + c};
        else fail("");
        if (o.neg) {
            if (!v.known) fail("");
            v.number = 0u - v.number;
        }
        return v;
    }
    void put(const Operand& o, const Value (&v)[4]) {
        if (o.type == NUL) return;
        if ((o.type != TEMP && o.type != OUTPUT) || o.idx[0].relative) fail("");
        for (u32 c = 0; c < 4; ++c)
            if (o.mask >> c & 1) (o.type == TEMP ? temps_ : out_)[o.idx[0].imm * 4 + c] = v[c];
    }
    bool step(u32 op, u32 token) {
        Value v[4];
        switch (op) {
        case DCL_GS_INPUT: vertices_ = (token >> 11 & 0x3F) == 2 ? 2 : (token >> 11 & 0x3F) == 3 ? 3 : 0; return vertices_ != 0;
        case DCL_GS_INSTANCES: return code_[at_] <= 1;
        case DCL_OUTPUT_SIV: {
            Operand o = operand();
            const u32 name = code_[at_] & 0xFFFF;
            if (name != N_POSITION && name != N_CLIP && name != N_CULL) return false;
            system_ |= 1u << (o.idx[0].imm & 31);
            return true;
        }
        case EMIT_STREAM:
        case CUT_STREAM:
        case EMITTHENCUT_STREAM:
            if (operand().idx[0].imm) return false;
            [[fallthrough]];
        case EMIT:
        case CUT:
        case EMITTHENCUT:
            if (op == CUT || op == CUT_STREAM) return made_.empty() || made_.size() == vertices_;
            made_.push_back(out_);
            return made_.size() <= vertices_;
        case NOP: return true;
        case MOV:
        case INEG:
        case NOT: {
            if (op == MOV && (token >> 13 & 1)) return false;
            Operand to = operand(), a = operand();
            for (u32 c = 0; c < 4; ++c) {
                if (!(to.mask >> c & 1)) continue;
                v[c] = get(a, c);
                if (op != MOV && !v[c].known) return false;
                if (op == INEG) v[c].number = 0u - v[c].number;
                if (op == NOT) v[c].number = ~v[c].number;
            }
            put(to, v);
            return true;
        }
        case MOVC: {
            Operand to = operand(), test = operand(), a = operand(), b = operand();
            for (u32 c = 0; c < 4; ++c) {
                if (!(to.mask >> c & 1)) continue;
                const Value t = get(test, c);
                if (!t.known) return false;
                v[c] = get(t.number ? a : b, c);
            }
            put(to, v);
            return true;
        }
        case AND: case OR: case XOR: case IADD: case IEQ: case INE: case ULT: case UGE: case ILT: case IGE: case ISHL: case USHR: {
            Operand to = operand(), a = operand(), b = operand();
            for (u32 c = 0; c < 4; ++c) {
                if (!(to.mask >> c & 1)) continue;
                const Value p = get(a, c), q = get(b, c);
                if (!p.known || !q.known) return false;
                const u32 x = p.number, y = q.number, yes = ~0u;
                v[c] = {true, op == AND ? x & y : op == OR ? x | y : op == XOR ? x ^ y : op == IADD ? x + y : op == ISHL ? x << (y & 31) : op == USHR ? x >> (y & 31)
                              : (op == IEQ ? x == y : op == INE ? x != y : op == ULT ? x < y : op == UGE ? x >= y : op == ILT ? int32_t(x) < int32_t(y) : int32_t(x) >= int32_t(y)) ? yes : 0};
            }
            put(to, v);
            return true;
        }
        }
        return (op >= DCL_RESOURCE && op <= DCL_GLOBAL_FLAGS) || op == DCL_STREAM;
    }
};

}  // namespace

bool passes_on(const u32* code, u32 words, u32 read, u32 flat, u32 leads[2]) {
    try {
        for (u32 i = 0; i < 2; ++i) {
            const int from = Passing(code, words).lead(i, read, flat);
            if (from < 0) return false;
            leads[i] = u32(from);
        }
    } catch (const Failure&) {
        return false;
    }
    return true;
}

bool translate(const u32* code, u32 words, const Key& key, string& out, Info& info, string& error, const Piece* geometry) {
    if (words < 2) {
        error = "no code";
        return false;
    }
    try {
        out = Translator(code, words, key, info, geometry).run();
    } catch (const Failure& f) {
        error = f.why;
        return false;
    }
    return true;
}

}  // namespace wgsl
