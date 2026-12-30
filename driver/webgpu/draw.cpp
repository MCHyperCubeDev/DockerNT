// From the Direct3D driver's commands (common/protocol.hpp) to WebGPU's.
//
// The state is kept here. The browser (web/desktop/gpu.js) only carries out a list, a message for each submission: what there
// is to be made, by numbers given out here, and then what to do with it. What a program writes for the GPU stays in its
// arenas, of which the browser has a copy; with each submission go the parts of it that are used and have changed since.
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <array>
#include <atomic>
#include <thread>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>

#include "../gpu/bytecode.hpp"
#include "server.hpp"
#include "wgsl.hpp"

namespace web {

namespace {

using dxbc::Dim;
using dxbc::Kind;

// ---- what the browser's GPU can do ----

std::set<std::string> g_features;
std::map<std::string, double> g_limits;
bool can(const char* feature) { return g_features.count(feature); }
u32 limit(const char* name, u32 otherwise) {
    auto it = g_limits.find(name);
    return it == g_limits.end() ? otherwise : u32(std::min(it->second, 4294967295.0));
}

bool there(const Format& f) { return f.texture && (!f.needs_bc || can("texture-compression-bc")) && (!f.tier1 || can("texture-formats-tier1")); }

// What a format is as a texture here.
struct Texel {
    Format f;
    bool deep = false, stencil = false;
    std::string name;  // of the texture; views may be of the same with sRGB
};
Texel texel_of(u32 dxgi, bool depth) {
    Texel t;
    t.f = format_of(dxgi);
    t.deep = t.f.deep && (depth || !there(t.f));
    if (t.deep) {
        t.name = t.f.deep;
        // Depth of 24 bits cannot be read back.
        if (t.name == "depth24plus-stencil8" && can("depth32float-stencil8")) t.name = "depth32float-stencil8";
        t.stencil = t.name.find("stencil") != std::string::npos;
    } else if (there(t.f)) {
        t.name = t.f.linear ? t.f.linear : t.f.texture;
    }
    return t;
}
bool renderable(const Format& f) {
    if (!there(f) || f.block > 1 || (f.shape == Shape::Snorm && !can("texture-formats-tier1")) || !strcmp(f.texture, "rgb9e5ufloat")) return false;
    return f.shape != Shape::Eleven || can("rg11b10ufloat-renderable");
}
bool filterable(const Format& f) {
    return !f.type && there(f) && (f.bits != 32 || can("float32-filterable")) && (f.bits != 16 || f.shape == Shape::Float || can("norm16-filterable"));
}
bool blendable(const Format& f) { return !f.type && renderable(f) && (f.bits != 32 || can("float32-blendable")); }
bool storable(const Format& f) { return f.storage && (f.shape != Shape::Bgra || can("bgra8unorm-storage")); }

// ---- the message ----

enum class To : u32 {
    Json = 1, Write, Group, Data, Begin, End, Pipeline, SetGroup, Vertex, Index, Viewport, Scissor, BlendConstant, StencilReference, Draw, DrawIndexed,
    DrawIndirect, BeginCompute, Dispatch, DispatchIndirect, CopyBuffer, CopyTexture, Upload, ReadTexture, ReadBuffer, Submit, BeginOcclusion, EndOcclusion, Drop,
    Keep, Decode, DropDecoder,
};
struct Out {
    std::string s;
    bool draws = false;  // more than decoding, which is quick
    static inline std::atomic<u32> submissions{0};
    static inline std::atomic<u64> traffic[5] = {};  // commands, buffers, textures, all of it as it was sent, and compressed video
    void put(To op, const void* a, size_t n, const void* b = nullptr, size_t m = 0) {
        traffic[op == To::Decode ? 4 : op == To::Upload ? 2 : op == To::Write || op == To::Data ? 1 : 0] += 8 + n + m;
        draws |= op == To::Begin || op == To::BeginCompute || op == To::Upload || op == To::CopyTexture;
        u32 pad = u32(-(n + m) & 3), head[2] = {u32(op), u32(8 + n + m + pad)};
        s.append(reinterpret_cast<char*>(head), 8);
        s.append(static_cast<const char*>(a), n);
        if (m) s.append(static_cast<const char*>(b), m);
        s.append(pad, '\0');
    }
    void put(To op, std::initializer_list<u32> a = {}) { put(op, a.begin(), a.size() * 4); }
    void json(const std::string& j) {  // its length first: what follows is padded
        u32 n = u32(j.size());
        put(To::Json, &n, 4, j.data(), j.size());
    }
};
Out g_out;  // of the submission that is being put together
u32 g_next_id = 16;
constexpr u32 kZeros = 1, kSpill = 2, kExtraBuffer = 3;  // buffers: nought to read, somewhere to write what nobody wants, the extra constants
constexpr u32 kZeroBytes = 65536, kExtraBytes = 1 << 20;
std::vector<u32> g_drop;  // goes with the submission

std::string n(u64 v) { return std::to_string(v); }
std::string q(const std::string& s) { return "\"" + s + "\""; }
std::string real(float f) {
    if (!std::isfinite(f)) f = f > 0 ? 3e38f : 0;
    char b[40];
    snprintf(b, sizeof b, "%.9g", double(f));
    return b;
}
std::string in_quotes(const std::string& s) {
    std::string r = "\"";
    for (char c : s) {
        if (c == '\n') r += "\\n";
        else if (c == '"' || c == '\\') r += '\\', r += c;
        else r += c;
    }
    return r + "\"";
}
void once(const std::string& what) {
    static std::set<std::string> said;
    if (said.insert(what).second) log("[gpu] %s", what.c_str());
}

u32 new_buffer(u64 size, u32 usage) {  // GPUBufferUsage: 4 copy from, 8 to, 16 index, 32 vertex, 64 uniform, 128 storage, 256 indirect
    u32 id = g_next_id++;
    g_out.json("{\"k\":\"buffer\",\"id\":" + n(id) + ",\"size\":" + n((size + 3) & ~3ull) + ",\"usage\":" + n(usage) + "}");
    return id;
}
constexpr u32 kAllUses = 4 | 8 | 16 | 32 | 64 | 128 | 256;
u32 data_buffer(const void* p, size_t size, u32 usage) {  // for this submission only
    u32 id = g_next_id++, head[3] = {id, usage, u32((size + 3) & ~size_t(3))};
    g_out.put(To::Data, head, sizeof head, p, size);
    return id;
}

// ---- arenas ----

constexpr u32 kGrain = 256;
struct Mirror {
    u32 buffer = 0;
    std::vector<u8> grain;  // 1 the GPU wrote there, 2 to be sent whatever it looks like
};
Mirror g_mirrors[1024];
struct Range { u32 arena, offset, size; };
std::vector<Range> g_used;  // by this submission

Mirror& mirror(u32 arena) {
    Mirror& m = g_mirrors[arena];
    if (!m.buffer) {
        m.buffer = new_buffer(g_arenas[arena].size, kAllUses);
        m.grain.resize(g_arenas[arena].size / kGrain + 1);
    }
    return m;
}
template <typename F>
void grains(const Place& p, u32 size, F f) {
    if (!p.arena || !size) return;
    Mirror& m = mirror(p.arena);
    for (u32 g = p.offset / kGrain; g <= (p.offset + size - 1) / kGrain && g < m.grain.size(); ++g) f(m.grain[g]);
}

struct Read {  // that is under way
    Place to;
    u32 pitch, slice, row, rows, layers;     // in the program's memory
    u32 from_pitch, from_rows;               // in what comes
    u32 depth_bits;                          // 24 for depth that has to be turned into that
    u32 submission;
    u32 bytes() const { return layers > 1 ? slice * (layers - 1) + pitch * rows : pitch * rows; }
};
struct Waiting { u32 submission, serial; bool needs; };
struct QuerySlot { u64 value = 0; };
struct Finished { QueryType type; Place to; std::vector<std::shared_ptr<QuerySlot>> slots; };
struct Sent {
    std::vector<std::shared_ptr<QuerySlot>> slots;
    std::vector<Finished> finished;
};

std::mutex g_mu;  // these are shared with the thread that listens
std::condition_variable g_cv;
std::map<u32, Read> g_reads;
std::map<u32, Sent> g_sent;
std::deque<Waiting> g_waiting;
u32 g_acked = 0;
bool g_away = false;  // nobody looks: submissions are done at once, and nothing comes back

u32 g_submission = 1;  // the one that is being put together
bool g_needs = false;  // something of it comes back
std::vector<std::shared_ptr<QuerySlot>> g_slots;
std::vector<Finished> g_finished;
u32 g_next_token = 1;
std::string g_extra;   // constants, at multiples of 256 bytes

void advance() {  // with g_mu
    while (!g_waiting.empty() && (!g_waiting.front().needs || int(g_acked - g_waiting.front().submission) >= 0)) {
        if (g_waiting.front().serial) done(g_waiting.front().serial);
        g_waiting.pop_front();
    }
}

void submit(u32 serial);
void outside();
void all_done();

// How far the program may be ahead of the browser. What waits is old when it is seen, but someone far away has to have more on the
// way at once: as much more as is drawn in the shortest time that an answer took lately. All under g_mu.
struct Ahead {
    using Clock = std::chrono::steady_clock;
    struct Sent { u32 submission; Clock::time_point when; size_t bytes; bool present, draws; };
    std::deque<Sent> sent;
    size_t bytes = 0;
    u32 presents = 0, drawn = 0;
    u32 beats = 0;
    Clock::time_point beat;
    struct Quickest {  // answer, in seconds: in this span of time and in the one before
        double now = 1e9, before = 1e9;
        Clock::time_point since;
        void came(double took, Clock::time_point at, std::chrono::seconds span) {
            if (at - since > span) before = now, now = took, since = at;
            now = std::min(now, took);
        }
        double least() const { return std::min(now, before); }
    } lately, nearest;  // in few seconds, and in a minute: what waits longer and longer is not taken for a longer way there
    Clock::time_point cut;
    static constexpr double kLate = .25;
    double room = 1;  // how much of what the way there takes may be used

    void went(u32 submission, size_t size, bool present, bool draws) {
        sent.push_back({submission, Clock::now(), size, present, draws});
        bytes += size, presents += present, drawn += draws;
    }
    void came(u32 submission) {
        const auto now = Clock::now();
        for (; !sent.empty() && int(submission - sent.front().submission) >= 0; sent.pop_front()) {
            const Sent& s = sent.front();
            bytes -= s.bytes, presents -= s.present, drawn -= s.draws;
            const double took = std::chrono::duration<double>(now - s.when).count();
            lately.came(took, now, std::chrono::seconds(5));
            nearest.came(took, now, std::chrono::seconds(30));
            // Later than the way there needs: something waits on it, and more of that would only wait too. But lines are uneven, and
            // some pictures are much bigger than others: that alone must not cost pictures.
            if (took <= nearest.least() + kLate) room = std::min(1.1, room + .05);
            // If all is that late for seconds, though little is on its way, then the way itself has become longer.
            else if (room <= .2 && lately.least() > nearest.least() + kLate) nearest = lately, room = 1;
            else if (now - cut > std::chrono::duration<double>(took)) room = std::max(.2, room * .75), cut = now;  // once for all that were on the way
        }
    }
    bool too_far(u32 times) const {
        // It is a little more, so that pictures go on when an answer comes late. With a video nobody waits for one.
        const double way = std::min(nearest.least() + (plays() ? .2 : .1), 1.);
        const u32 hertz = std::clamp(u32(g_header->hertz), 60u, 120u), more = lately.now > 1e8 ? 0 : u32(way * hertz * room);
        return drawn > (6 + more * 6) * times || presents > (2 + more) * times || (bytes > (4u << 20) * times && sent.size() > 1);
    }
    // Who waits for the display draws less often when told so, and is stopped only when that does not help. A video wants to be asked
    // for its next picture before the four are old that Chrome has ready, or it counts as late; and it must not be stopped at all.
    // There pictures are left out instead (convert_video).
    Clock::time_point video;
    bool plays() const { return Clock::now() - video < std::chrono::seconds(1); }
    // The program goes on with the display's next picture after that: of 60 a second, 10 makes 30, and 40 makes 20.
    void tell() const { behind(!too_far(1) ? 0 : !too_far(2) ? 10 : plays() ? 40 : 200); }
    bool hold() {
        tell();
        if (g_header->beats != beats) beats = g_header->beats, beat = Clock::now();
        return too_far(Clock::now() - beat < std::chrono::milliseconds(500) ? plays() ? 8 : 4 : 1);
    }
} g_ahead;
bool g_present = false;  // this submission shows something

u32 g_number = 0;  // of this program at the gateway, once the browser can keep what is presented
bool keepable(u32 format) { return (format >= 27 && format <= 29) || format == 87 || format == 88 || (format >= 90 && format <= 93); }

// What a program is to read has to have come before it is read here.
void settle(const Place& p, u32 size) {
    if (!g_arenas[p.arena].read) return;
    for (;;) {
        std::unique_lock lk(g_mu);
        u32 until = 0;
        for (auto& [t, r] : g_reads)
            if (r.to.arena == p.arena && r.to.offset < p.offset + size && p.offset < r.to.offset + r.bytes()) until = std::max(until, r.submission);
        if (!until) return;
        if (until == g_submission) {
            lk.unlock();
            submit(0);
            continue;
        }
        g_cv.wait(lk, [&] { return int(g_acked - until) >= 0; });
    }
}

void use(const Place& p, u32 size) {
    if (!p.arena || !size) return;
    settle(p, size);
    mirror(p.arena);
    if (g_used.empty() || g_used.back().arena != p.arena || g_used.back().offset != p.offset || g_used.back().size < size) g_used.push_back({p.arena, p.offset, size});
}
void renew(const Place& p, u32 size) {  // other things are there now
    grains(p, size, [](u8& g) { g = g ? 2 : 0; });
}
void overwritten(const Place& p, u32 size) {
    grains(p, size, [](u8& g) { g |= 1; });
}

// The parts of the arenas that this submission uses and the browser does not have.
void send_arenas(Out& o) {
    std::sort(g_used.begin(), g_used.end(), [](const Range& a, const Range& b) { return a.arena != b.arena ? a.arena < b.arena : a.offset < b.offset; });
    u32 arena = 0;
    u64 seen = 0;
    for (auto& r : g_used) {
        Arena& a = g_arenas[r.arena];
        Mirror& m = g_mirrors[r.arena];
        if (r.arena != arena) arena = r.arena, seen = 0;
        u64 g = std::max<u64>(seen, r.offset / kGrain), end = std::min<u64>((u64(r.offset) + r.size + kGrain - 1) / kGrain, (a.size + kGrain - 1) / kGrain);
        seen = std::max(seen, end);
        auto size = [&](u64 i) { return std::min<u64>(kGrain, a.size - i * kGrain); };
        while (g < end) {
            if (!(m.grain[g] & 2) && !memcmp(a.map + g * kGrain, a.sent + g * kGrain, size(g))) {
                ++g;
                continue;
            }
            u64 first = g;
            do {
                memcpy(a.sent + g * kGrain, a.map + g * kGrain, size(g));  // what is sent is this copy: the program may be writing next to it
                m.grain[g] &= u8(~2);
                ++g;
            } while (g < end && ((m.grain[g] & 2) || memcmp(a.map + g * kGrain, a.sent + g * kGrain, size(g))));
            u32 head[2] = {m.buffer, u32(first * kGrain)};
            o.put(To::Write, head, 8, a.sent + first * kGrain, size_t(std::min(g * kGrain, a.size) - first * kGrain));
        }
    }
    g_used.clear();
}

// ---- objects ----

struct Image {
    u32 id = 0;
    ImageCmd is{};
    Texel t;
    bool can_draw = false, can_store = false;
    bool left_out = false;  // a picture of a video should be here, and is not
    u32 video = 0;          // the decoder's image that this came from
    u32 width(u32 mip) const { return std::max(1u, is.width >> mip); }
    u32 height(u32 mip) const { return std::max(1u, is.height >> mip); }
    u32 depth(u32 mip) const { return std::max(1u, is.depth >> mip); }
    ~Image() {
        if (id) g_drop.push_back(id);
    }
};
// What was presented last of each video, by its decoder's image and the size.
struct Seen { u32 picture, serial; };
std::map<std::array<u32, 3>, Seen> g_seen;
struct Buffer {
    Place at;
    u32 size = 0, bind = 0, stride = 0;
    u32 own = 0;   // one that shaders write to is by itself: WebGPU does not let the rest of a buffer be read then
    u32 used = 0;  // the submission that has said so
    ~Buffer() {
        if (own) g_drop.push_back(own);
    }
};
struct View {
    ViewCmd is{};
    std::shared_ptr<Image> image;
    Format f;
    std::string format;
    u32 width = 0, height = 0, samples = 1;
    std::map<u32, u32> as;  // by dimension, and for targets by layer
    u32 counter = 0;
    ~View() {
        for (auto& [d, id] : as) g_drop.push_back(id);
        if (counter) g_drop.push_back(counter);
    }
};
struct Variant {
    wgsl::Key key;
    wgsl::Info info;
    u32 module = 0, number = 0;
    std::string piece;            // of WGSL, for the vertex shader: a geometry shader's
    bool failed = false;
    std::map<u64, u32> layouts;  // by which of the slots cannot be filtered
};
struct Shader {
    std::vector<u32> code;
    dxbc::Stage stage;
    std::vector<u8> textures, samplers, uavs;
    std::vector<std::unique_ptr<Variant>> variants;
    bool streams = false, failed = false;
};
struct InputLayout { std::vector<LayoutElement> elements; };
struct SamplerState {
    SamplerCmd is{};
    u32 id[2] = {};  // the second does not filter
    ~SamplerState() {
        for (u32 i : id)
            if (i) g_drop.push_back(i);
    }
};

template <typename V>
struct Table {
    std::vector<std::shared_ptr<V>> at;
    std::shared_ptr<V>& operator[](u32 i) {
        if (i >= at.size()) at.resize(i + 64);
        return at[i];
    }
    V* get(u32 i) { return i && i < at.size() ? at[i].get() : nullptr; }
};
Table<Image> g_images;
Table<Buffer> g_buffers;
Table<View> g_views;
Table<Shader> g_shaders;
Table<InputLayout> g_layouts;
Table<BlendCmd> g_blends;
Table<DepthCmd> g_depths;
Table<RasterCmd> g_rasters;
Table<SamplerState> g_samplers;
std::map<std::pair<u32, u32>, u32> g_counters;  // by their places

struct Where { u32 buffer = kZeros, offset = 0; u32 room = kZeroBytes; };
// Where the browser has a buffer, whose contents are about to be read there.
Where where(Buffer* b, u32 offset = 0) {
    if (!b) return {};
    if (b->own) return {b->own, offset, b->size > offset ? ((b->size + 3) & ~3u) - offset : 0};
    if (b->used != g_submission) use(b->at, b->size), b->used = g_submission;
    u64 at = u64(b->at.offset) + offset, all = g_arenas[b->at.arena].size;
    return {mirror(b->at.arena).buffer, u32(at), at < all ? u32(all - at) : 0};
}
void fill_own(Buffer& b) {  // what the program has put into its memory
    outside();
    use(b.at, b.size);
    g_out.put(To::CopyBuffer, {mirror(b.at.arena).buffer, b.at.offset, b.own, 0, (b.size + 3) & ~3u});
}

// ---- pipelines ----

struct Stage {
    u32 shader = 0;
    u32 constants[16] = {}, textures[128] = {}, samplers[16] = {};
    u32 constants_at[16] = {};
};
struct Context {
    Stage stage[6];  // pixel, vertex, geometry, hull, domain, compute
    TargetsCmd targets{};
    UavsCmd compute{};
    VertexBuffer vertex[32] = {};
    u32 index = 0, index_format = 0, index_offset = 0;
    u32 topology = 0, layout = 0, blend = 0, blend_mask = ~0u, depth = 0, stencil_ref = 0, raster = 0;
    float factor[4] = {1, 1, 1, 1};
    ViewportsCmd viewports{};
    ScissorsCmd scissors{};
};
std::unordered_map<u32, std::unique_ptr<Context>> g_contexts;
Context* g_ctx;

struct PipelineKey {
    u32 module[2], layout[3];
    u32 topology, index_format;
    BlendTarget blend[8];
    u32 color[8], deep, samples, coverage, mask, fixed_depth;
    u32 cull, ccw, clip;
    int32_t bias;
    float bias_clamp, slope;
    u32 depth_test, depth_write, depth_func, stencil, read_mask, write_mask;
    StencilFace face[2];
    u32 elements, stride[8], element[32][5];  // location, buffer, offset, format, step
};
struct BytesHash {
    size_t operator()(const std::string& s) const { return std::hash<std::string_view>()(s); }
};
std::unordered_map<std::string, u32, BytesHash> g_pipelines, g_groups, g_plans;
std::map<std::string, u32> g_names;  // of formats, for the keys
std::vector<std::string> g_named{""};
u32 name_number(const std::string& s) {
    auto [it, fresh] = g_names.try_emplace(s, u32(g_named.size()));
    if (fresh) g_named.push_back(s);
    return it->second;
}

struct Recorded {
    bool pass = false, dirty = true;  // dirty: the pipeline has to be looked for
    u32 pipeline = 0, width = 0, height = 0;
    u32 group[3] = {};
    std::vector<u32> offsets[3];
    u32 vertex[8][2] = {}, index[3] = {};
    bool viewport = false;
    int query = -1;                   // the slot of the count that is under way
} g_rec;

struct Clear {
    std::shared_ptr<View> view;
    ClearCmd is;
};
std::vector<Clear> g_clears;  // wait for the next pass

struct ActiveQuery {
    u32 id;
    QueryType type;
    std::vector<std::shared_ptr<QuerySlot>> slots;
};
std::vector<ActiveQuery> g_queries;

void end_count() {
    if (g_rec.query >= 0) g_out.put(To::EndOcclusion);
    g_rec.query = -1;
}
void end_pass() {
    if (!g_rec.pass) return;
    end_count();
    g_out.put(To::End);
    g_rec = {};
}

const char* kDims[] = {"", "", "2d", "2d", "2d", "3d", "cube", "2d-array", "2d-array", "2d-array", "cube-array"};

// The view as one of this dimension, or of one layer as a target; 0 if there can be none.
u32 view_id(View& v, u32 dimension, u32 layer = 0) {
    if (!v.image) return 0;
    Image& im = *v.image;
    const bool target = v.is.kind == ViewKind::Target || v.is.kind == ViewKind::Depth, volume = im.is.dimension == 3;
    auto [it, fresh] = v.as.try_emplace(target ? 0x100 + layer : dimension);
    if (!fresh) return it->second;
    if (v.format.empty()) return 0;
    std::string d = target ? (volume ? "3d" : "2d") : kDims[dimension];
    u32 first = v.is.first + (target ? layer : 0), layers = std::max(1u, v.is.count);
    if (volume) first = 0, layers = 1;
    else if (d == "2d") layers = 1;
    else if (d == "cube") layers = 6;
    else if (d == "cube-array") layers = std::max(6u, layers / 6 * 6);
    if (!target && (volume != (d == "3d") || (im.is.samples > 1) != (dimension == dxbc::Tex2DMS) || first + layers > std::max(1u, volume ? 1 : im.is.layers))) return 0;
    it->second = g_next_id++;
    const char* aspect = !im.t.deep || v.is.kind == ViewKind::Depth ? "all" : v.f.aspect == 2 ? "stencil-only" : "depth-only";
    u32 usage = target ? 16 : v.is.kind == ViewKind::Uav ? 8 : 4;
    g_out.json("{\"k\":\"view\",\"id\":" + n(it->second) + ",\"of\":" + n(im.id) + ",\"d\":{\"format\":" +
               q(im.t.deep && *aspect == 'd' ? im.t.name.starts_with("depth32") ? "depth32float" : im.t.name.starts_with("depth16") ? "depth16unorm" : "depth24plus" : im.t.deep && *aspect == 's' ? "stencil8" : v.format) +
               ",\"dimension\":" + q(d) + ",\"aspect\":" + q(aspect) + ",\"baseMipLevel\":" + n(v.is.mip) + ",\"mipLevelCount\":" + n(target ? 1 : std::max(1u, v.is.mips)) +
               ",\"baseArrayLayer\":" + n(first) + ",\"arrayLayerCount\":" + n(layers) + ",\"usage\":" + n(usage) + "}}");
    return it->second;
}

void clear_value(const ClearCmd& c, const View& v, float* to) {
    for (int i = 0; i < 4; ++i) to[i] = v.f.type ? std::trunc(c.f[i]) : c.f[i];
    if (v.f.type == 1)
        for (int i = 0; i < 4; ++i) to[i] = std::max(0.f, to[i]);
    if (v.f.fix == AlphaOnly) to[0] = c.f[3];
    for (int i = 0; i < 4; ++i)
        if (!std::isfinite(to[i])) to[i] = 0;
}

struct Attachments {
    std::shared_ptr<View> color[8], depth;
    u32 n = 0;
};
u32 g_blank = 0, g_blank_size = 0;  // to draw to when a program draws to nothing

// Begins a pass, with the clears that wait for its targets.
bool begin(const Attachments& a, u32 layer, u32 blank_side) {
    std::vector<u32> w(1);  // how many
    u32 width = ~0u, height = ~0u;
    auto bits = [](float f) {
        u32 u;
        memcpy(&u, &f, 4);
        return u;
    };
    auto size = [&](const View& v) {
        if (width != ~0u && (width != v.width || height != v.height)) return once("targets of different sizes"), false;
        width = v.width, height = v.height;
        return true;
    };
    for (u32 i = 0; i < a.n; ++i) {
        View* v = a.color[i].get();
        u32 id = v && v->image && v->image->can_draw ? view_id(*v, 0, v->image->is.dimension == 3 ? 0 : layer) : 0;
        u32 c[7] = {id, v && v->image && v->image->is.dimension == 3 ? v->is.first + layer : ~0u, 0};
        if (id) {
            if (!size(*v)) return false;
            for (auto& k : g_clears)
                if (k.view.get() == v) {
                    float f[4];
                    clear_value(k.is, *v, f);
                    c[2] = 1;
                    for (int j = 0; j < 4; ++j) c[3 + j] = bits(f[j]);
                }
        }
        w.insert(w.end(), c, c + 7);
    }
    u32 d[5] = {};  // the view, flags, depth, stencil. 1 has depth, 2 stencil, 4 and 8 clear them, 16 and 32 only read them
    if (View* v = a.depth.get(); v && v->image) {
        d[0] = view_id(*v, 0, layer);
        if (!size(*v)) return false;
        d[1] = 1 | (v->image->t.stencil ? 2 : 0) | (v->is.flags & 1 ? 16 : 0) | (v->image->t.stencil && (v->is.flags & 2) ? 32 : 0);
        for (auto& k : g_clears)
            if (k.view.get() == v) {
                if (k.is.flags & 1) d[1] = (d[1] & ~16u) | 4, d[2] = bits(std::clamp(k.is.f[0], 0.f, 1.f));
                if ((k.is.flags & 2) && v->image->t.stencil) d[1] = (d[1] & ~32u) | 8, d[3] = k.is.u[1] & 0xFF;
            }
    }
    w.insert(w.end(), d, d + 4);
    u32 count = a.n;
    if (width == ~0u) {
        u32 side = std::clamp(blank_side, 1u, limit("maxTextureDimension2D", 8192));
        if (g_blank_size < side) {
            if (g_blank) g_drop.push_back(g_blank), g_drop.push_back(g_blank + 1);
            g_blank = g_next_id, g_next_id += 2, g_blank_size = side;
            g_out.json("{\"k\":\"texture\",\"id\":" + n(g_blank) + ",\"d\":{\"size\":[" + n(side) + "," + n(side) + "],\"format\":\"r8unorm\",\"usage\":16}}");
            g_out.json("{\"k\":\"view\",\"id\":" + n(g_blank + 1) + ",\"of\":" + n(g_blank) + ",\"d\":{}}");
        }
        w.resize(1);
        w.insert(w.end(), {g_blank + 1, ~0u, 1, 0, 0, 0, 0});
        w.insert(w.end(), 4, 0);
        width = height = g_blank_size, count = 1;
    }
    w[0] = count;
    g_out.put(To::Begin, w.data(), w.size() * 4);
    g_rec = {};
    g_rec.pass = true, g_rec.width = width, g_rec.height = height;
    return true;
}

// Does the clears that no pass has taken up.
void flush_clears() {
    if (g_clears.empty()) return;
    end_pass();
    while (!g_clears.empty()) {
        auto v = g_clears.front().view;  // in their order: two can be of views of the same image
        Attachments a;
        if (v->is.kind == ViewKind::Depth) a.depth = v;
        else a.color[0] = v, a.n = 1;
        u32 layers = std::max(1u, v->is.count);
        for (u32 l = 0; l < layers; ++l)
            if (begin(a, l, 1)) end_pass();
        std::erase_if(g_clears, [&](auto& c) { return c.view == v; });
    }
}
void outside() {  // before anything that is not drawing
    flush_clears();
    end_pass();
}

void begin_drawing() {
    if (g_rec.pass) return;
    auto& t = g_ctx->targets;
    Attachments a;
    for (u32 i = 0; i < 8; ++i)
        if (t.target[i] && (a.color[i] = g_views[t.target[i]])) a.n = i + 1;
    if (t.depth) a.depth = g_views[t.depth];
    // A clear of a view that is not among them could be of the same image, and one of more layers is not done by this pass.
    for (auto& x : g_clears) {
        bool here = x.view == a.depth;
        for (u32 i = 0; i < a.n; ++i) here |= x.view == a.color[i];
        if (!here || x.view->is.count > 1) {
            flush_clears();
            break;
        }
    }
    float side = 1;
    if (g_ctx->viewports.count) side = std::max({side, g_ctx->viewports.v[0][0] + g_ctx->viewports.v[0][2], g_ctx->viewports.v[0][1] + g_ctx->viewports.v[0][3]});
    if (begin(a, 0, u32(std::min(side, 16384.f)))) g_clears.clear();
}

// ---- shaders ----

void find_slots(Shader& s) {
    for (u32 at = 2; at < s.code.size();) {
        u32 op = s.code[at] & 0x7FF, len = op == dxbc::CUSTOMDATA ? (at + 1 < s.code.size() ? s.code[at + 1] : 0) : s.code[at] >> 24 & 127;
        if (at + 2 >= s.code.size()) break;
        u32 slot = s.code[at + 2];
        if (op == dxbc::DCL_RESOURCE && slot < 128) s.textures.push_back(u8(slot));
        if (op == dxbc::DCL_SAMPLER && slot < 16) s.samplers.push_back(u8(slot));
        if (op == dxbc::DCL_UAV_TYPED && slot < 64) s.uavs.push_back(u8(slot));
        at += std::max(1u, len);
    }
}

Variant* variant(Shader& s, const wgsl::Key& key, const Variant* geometry = nullptr) {
    for (auto& v : s.variants)
        if (v->key == key) return v->failed ? nullptr : v.get();
    static u32 number = 0;
    s.variants.push_back(std::make_unique<Variant>());
    Variant& v = *s.variants.back();
    v.key = key;
    v.number = ++number;
    std::string code, error;
    const wgsl::Piece piece{geometry ? geometry->piece : code, geometry ? geometry->info : v.info};
    if (!wgsl::translate(s.code.data(), u32(s.code.size()), key, code, v.info, error, geometry ? &piece : nullptr)) {
        once("a shader of stage " + n(u32(s.stage)) + " cannot be translated: " + error);
        v.failed = true;
        return nullptr;
    }
    std::sort(v.info.slots.begin(), v.info.slots.end(), [](auto& a, auto& b) { return a.binding < b.binding; });
    if (s.stage == dxbc::Stage::Geometry) return v.piece = std::move(code), &v;
    v.module = g_next_id++;
    g_out.json("{\"k\":\"shader\",\"id\":" + n(v.module) + ",\"code\":" + in_quotes(code) + "}");
    return &v;
}

void fill_key(wgsl::Key& k, const Shader& sh, const Stage& s, const u32* uavs, u32 start, u32 count) {
    for (u8 i : sh.textures)
        if (View* v = g_views.get(s.textures[i])) k.fix[i] = v->is.dimension == dxbc::Buffer ? u8(v->is.format) : u8(v->f.fix);
        else k.fix[i] = 0;
    for (u8 i : sh.uavs)
        if (View* v = i >= start && i < start + count ? g_views.get(uavs[i - start]) : nullptr) k.uav[i] = u8(v->is.format);
    for (u8 i : sh.samplers)
        if (SamplerState* p = g_samplers.get(s.samplers[i])) {
            auto& b = k.border[i];
            for (int a = 0; a < 3; ++a)
                if (p->is.address[a] == 4) b.axes |= u8(1 << a);
            if (b.axes) memcpy(b.color, p->is.border, 16);
        }
}

// A texture that nobody bound reads as nought.
u32 nothing(Dim d, u32 type, bool compared, bool stored) {
    static std::map<u32, u32> made;
    auto [it, fresh] = made.try_emplace(u32(d) | type << 8 | u32(compared) << 12);
    if (stored) return 0;
    if (!fresh) return it->second;
    static const char* kTypes[] = {"r8unorm", "r8uint", "r8sint"};
    const bool ms = d == dxbc::Tex2DMS, volume = d == dxbc::Tex3D;
    u32 id = g_next_id;
    g_next_id += 2;
    g_out.json("{\"k\":\"texture\",\"id\":" + n(id) + ",\"d\":{\"size\":[1,1," + (volume || ms ? "1" : "6") + "],\"dimension\":" + (volume ? "\"3d\"" : "\"2d\"") + ",\"sampleCount\":" + (ms ? "4" : "1") +
               ",\"format\":" + q(compared ? "depth16unorm" : kTypes[type]) + ",\"usage\":" + (ms || compared ? "20" : "4") + "}}");
    g_out.json("{\"k\":\"view\",\"id\":" + n(id + 1) + ",\"of\":" + n(id) + ",\"d\":{\"dimension\":" + q(kDims[d]) + (d == dxbc::Tex2D ? ",\"arrayLayerCount\":1" : "") + "}}");
    return it->second = id + 1;
}

u32 sampler_id(SamplerState* s, bool plain, bool compares) {
    static u32 none[2];
    if (s && ((s->is.filter & 0x80) != 0) != compares) s = nullptr;
    u32& id = s ? s->id[plain] : none[compares];
    if (id) return id;
    id = g_next_id++;
    SamplerCmd c{};
    if (s) c = s->is;
    else c.address[0] = c.address[1] = c.address[2] = 3, c.max_lod = 1000, c.func = 8;
    // D3D11_FILTER: mip 0x1, magnification 0x4, minification 0x10, anisotropic 0x40, comparison 0x80
    static const char* kModes[] = {"repeat", "repeat", "mirror-repeat", "clamp-to-edge", "clamp-to-edge", "clamp-to-edge"};
    static const char* kFuncs[] = {"never", "never", "less", "equal", "less-equal", "greater", "not-equal", "greater-equal", "always"};
    const bool aniso = (c.filter & 0x40) && !plain;
    auto filter = [&](u32 bit) { return q(!plain && ((c.filter & bit) || aniso) ? "linear" : "nearest"); };
    float low = std::clamp(c.min_lod, 0.f, 1000.f), high = std::clamp(c.max_lod, low, 1000.f);
    std::string d = "\"addressModeU\":" + q(kModes[c.address[0] % 6]) + ",\"addressModeV\":" + q(kModes[c.address[1] % 6]) + ",\"addressModeW\":" + q(kModes[c.address[2] % 6]);
    d += ",\"minFilter\":" + filter(0x10) + ",\"magFilter\":" + filter(4) + ",\"mipmapFilter\":" + filter(1) + ",\"lodMinClamp\":" + real(low) + ",\"lodMaxClamp\":" + real(high);
    if (aniso) d += ",\"maxAnisotropy\":" + n(std::clamp(c.anisotropy, 1u, 16u));
    if (compares) d += ",\"compare\":" + q(kFuncs[c.func % 9]);
    if (c.lod_bias != 0) once("a sampler's bias of the level of detail is left out");
    g_out.json("{\"k\":\"sampler\",\"id\":" + n(id) + ",\"d\":{" + d + "}}");
    return id;
}

// ---- bind groups ----

struct Bound {
    u32 layout = 0, group = 0;
    u32 offsets[4] = {}, count = 0;
    u32 extra_at = 0;
};
u32 place_extra(const u32* rows, u32 count) {
    static std::string last;
    static u32 last_at, last_submission;
    size_t bytes = count * 16;
    if (last_submission == g_submission && last.size() == bytes && !memcmp(last.data(), rows, bytes)) return last_at;
    last.assign(reinterpret_cast<const char*>(rows), bytes);
    last_submission = g_submission;
    last_at = u32(g_extra.size());
    g_extra += last;
    g_extra.resize((g_extra.size() + 255) & ~size_t(255));
    return last_at;
}

bool is_target(const View& v) {  // whether it is drawn to at the moment
    auto& t = g_ctx->targets;
    auto same = [&](u32 id) {
        View* o = g_views.get(id);
        if (!o || o->image != v.image || o->is.mip < v.is.mip || o->is.mip >= v.is.mip + std::max(1u, v.is.mips)) return false;
        if (v.image->is.dimension == 3) return true;
        return o->is.first < v.is.first + std::max(1u, v.is.count) && v.is.first < o->is.first + std::max(1u, o->is.count);
    };
    for (u32 id : t.target)
        if (id && same(id)) return true;
    if (!t.depth || !same(t.depth)) return false;
    return !(g_views.get(t.depth)->is.flags & (v.f.aspect == 2 ? 2 : 1));
}

u32 g_points = 0;  // in an instance, for the vertex shaders that have a geometry shader in them
Bound bind(const Stage& s, Variant& v, const u32* uavs, u32 uav_start, u32 uav_count, u32 first_vertex, u32 first_instance, bool drawing) {
    Bound b;
    auto& slots = v.info.slots;
    if (slots.empty() && !v.info.extra) return b;
    static std::vector<u32> entries;  // binding, kind (0 buffer, 1 view, 2 sampler), number, offset, size
    static u32 rows[256][4];
    entries.clear();
    if (v.info.extra) memset(rows, 0, v.info.extra * 16), rows[0][0] = first_vertex, rows[0][1] = first_instance, rows[0][2] = g_points;
    u64 rough = 0;  // slots that are not filtered
    u32 slot_of[128], sampler_of[16], dynamic = 0;
    const u32 moving = v.info.stage == dxbc::Stage::Geometry ? 0 : 3;  // a pipeline has only eight whose place is given for each draw
    for (u32 i = 0; i < slots.size(); ++i) {
        auto& x = slots[i];
        View* view = nullptr;
        if (x.binding >= dxbc::kUavs) {
            if (x.slot >= uav_start && x.slot < uav_start + uav_count) view = g_views.get(uavs[x.slot - uav_start]);
        } else if (x.binding >= dxbc::kResources) {
            view = g_views.get(s.textures[x.slot]);
        }
        u32 e[5] = {x.binding, 0, 0, 0, 0};
        switch (x.kind) {
        case Kind::Constants: {
            Buffer* p = g_buffers.get(s.constants[x.slot]);
            Where w = where(p, p ? s.constants_at[x.slot] : 0);
            e[4] = std::min(65536u, x.bytes);
            if (w.room < e[4] || (w.offset & 255)) w = {};
            e[2] = w.buffer;
            if (dynamic < moving) b.offsets[dynamic++] = w.offset;
            else e[3] = w.offset;
            break;
        }
        case Kind::Sampler:
            sampler_of[x.slot] = i;
            e[1] = 2;
            break;
        case Kind::Texture: {
            slot_of[x.slot] = i;
            e[1] = 1;
            if (view && view->image && (view->f.type != x.type || (x.compared && (!view->image->t.deep || view->f.aspect == 2)) || (drawing && is_target(*view)))) view = nullptr;
            if (view) e[2] = view_id(*view, x.dim);
            if (!e[2]) e[2] = nothing(x.dim, x.type, x.compared, false);
            else if (!x.compared && !x.type && (view->image->t.deep || !filterable(view->f))) rough |= 1ull << i;
            break;
        }
        case Kind::Image:
            e[1] = 1;
            if (view && view->image && view->image->can_store) e[2] = view_id(*view, x.dim);
            if (!e[2]) return once("a shader writes to a texture that is not there"), Bound{0, ~0u};
            break;
        case Kind::TypedBuffer:
        case Kind::ImageBuffer:
        case Kind::RawBuffer:
        case Kind::RwBuffer: {
            Buffer* p = view && view->is.dimension == dxbc::Buffer ? g_buffers.get(view->is.resource) : nullptr;
            const bool typed = x.kind == Kind::TypedBuffer || x.kind == Kind::ImageBuffer, writes = x.writes;
            e[2] = writes ? kSpill : kZeros, e[4] = 4;
            if (!p || (writes && !p->own)) break;
            u32 unit = typed ? view->f.bytes : view->is.flags & 1 ? 4 : p->stride ? p->stride : 4;
            u64 from = u64(view->is.first) * unit, size = u64(view->is.count) * unit;
            if (from >= p->size || !unit) break;
            size = std::min<u64>(size, p->size - from);
            Where w = where(p, u32(from));
            u32 skip = w.offset & 255;
            e[2] = w.buffer, e[3] = w.offset - skip, e[4] = std::min<u32>(u32(size + skip + 3) & ~3u, (w.room + skip) & ~3u);
            e[4] = std::min(e[4], limit("maxStorageBufferBindingSize", 128u << 20));
            u32* r = rows[x.extra];
            r[0] = skip / 4, r[1] = (e[4] - skip) / 4, r[2] = u32(size / unit), r[3] = skip & 3;
            break;
        }
        case Kind::Counter:
            e[2] = view && view->counter ? view->counter : kSpill, e[4] = 4;
            break;
        }
        entries.insert(entries.end(), e, e + 5);
    }
    u64 plain = 0;
    for (auto [t, p] : v.info.sampled) {
        u32 a = slot_of[t], c = sampler_of[p];
        if (((rough >> a & 1) || slots[a].compared) && !slots[c].compared) plain |= 1ull << c;
    }
    for (u32 i = 0; i < slots.size(); ++i)
        if (slots[i].kind == Kind::Sampler) entries[i * 5 + 2] = sampler_id(g_samplers.get(s.samplers[slots[i].slot]), plain >> i & 1, slots[i].compared);
    rough |= plain;
    if (v.info.extra) {
        entries.insert(entries.end(), {wgsl::kExtra, 0, kExtraBuffer, 0, v.info.extra * 16});
        b.offsets[dynamic++] = b.extra_at = place_extra(rows[0], v.info.extra);
    }
    b.count = dynamic;

    u32& layout = v.layouts[rough];
    if (!layout) {
        layout = g_next_id++;
        std::string j = "{\"k\":\"layout\",\"id\":" + n(layout) + ",\"d\":{\"entries\":[";
        const u32 seen = v.info.stage == dxbc::Stage::Pixel ? 2 : v.info.stage == dxbc::Stage::Vertex || v.info.stage == dxbc::Stage::Geometry ? 1 : 4;
        u32 dyn = 0;
        for (u32 i = 0; i < slots.size(); ++i) {
            auto& x = slots[i];
            j += (i ? ",{" : "{") + ("\"binding\":" + n(x.binding)) + ",\"visibility\":" + n(seen) + ",";
            static const char* kTypes[] = {"float", "uint", "sint"};
            const bool off = rough >> i & 1;
            switch (x.kind) {
            case Kind::Constants: j += std::string("\"buffer\":{\"type\":\"uniform\",\"hasDynamicOffset\":") + (dyn++ < moving ? "true" : "false") + "}"; break;
            case Kind::Sampler: j += "\"sampler\":{\"type\":" + q(x.compared ? "comparison" : off ? "non-filtering" : "filtering") + "}"; break;
            case Kind::Texture:
                j += "\"texture\":{\"sampleType\":" + q(x.compared ? "depth" : !x.type && (off || x.dim == dxbc::Tex2DMS) ? "unfilterable-float" : kTypes[x.type]) + ",\"viewDimension\":" + q(kDims[x.dim]) +
                     ",\"multisampled\":" + (x.dim == dxbc::Tex2DMS ? "true" : "false") + "}";
                break;
            case Kind::Image:
                j += "\"storageTexture\":{\"access\":" + q(x.reads ? "read-write" : "write-only") + ",\"format\":" + q(format_of(v.key.uav[x.slot]).texture) + ",\"viewDimension\":" + q(kDims[x.dim]) + "}";
                break;
            default: j += "\"buffer\":{\"type\":" + q(x.writes ? "storage" : "read-only-storage") + "}";
            }
            j += "}";
        }
        if (v.info.extra) j += std::string(slots.empty() ? "" : ",") + "{\"binding\":" + n(wgsl::kExtra) + ",\"visibility\":" + n(seen) + ",\"buffer\":{\"type\":\"uniform\",\"hasDynamicOffset\":true}}";
        g_out.json(j + "]}}");
    }
    b.layout = layout;
    std::string key(reinterpret_cast<char*>(&layout), 4);
    key.append(reinterpret_cast<char*>(entries.data()), entries.size() * 4);
    auto [it, fresh] = g_groups.try_emplace(std::move(key));
    if (fresh) {
        it->second = g_next_id++;
        u32 head[3] = {it->second, layout, u32(entries.size() / 5)};
        g_out.put(To::Group, head, sizeof head, entries.data(), entries.size() * 4);
    }
    b.group = it->second;
    return b;
}

u32 plan(u32 a, u32 b, u32 c = 0) {  // a pipeline layout
    std::string k = n(a) + "," + n(b) + (c ? "," + n(c) : "");
    u32& id = g_plans[k];
    if (!id) id = g_next_id++, g_out.json("{\"k\":\"plan\",\"id\":" + n(id) + ",\"groups\":[" + k + "]}");
    return id;
}

// ---- drawing ----

bool g_first_pass = false;

// Blending with two sources, on a GPU that has not got it, as in ../gpu/server.cpp: first what is there times its factor,
// for which the shader's second colour comes out as its first, then the first colour is added. If that one has the second as its
// factor, the shader multiplies them.
bool two_passes() {
    if (can("dual-source-blending")) return false;
    auto& x = *g_ctx;
    auto* blend = g_blends.get(x.blend);
    if (!blend || !blend->target[0].enable || x.targets.uav_count) return false;
    for (u32 i = 1; i < 8; ++i)
        if (g_views.get(x.targets.target[i])) return false;
    auto& b = blend->target[0];
    auto second = [](u32 f) { return f >= 16; };
    auto fixed = [](u32 f) { return f == 1 || f == 2 || f == 14 || f == 15; };
    auto own = [&](u32 f) { return fixed(f) || second(f) || (f >= 3 && f <= 6); };
    if (!second(b.dst) && !second(b.dst_alpha) && !second(b.src) && !second(b.src_alpha)) return false;
    if (b.op > 1 || b.op_alpha > 1 || !own(b.src) || !own(b.src_alpha)) return false;
    if (!(second(b.dst) || fixed(b.dst)) || !(second(b.dst_alpha) || fixed(b.dst_alpha))) return false;
    auto* d = g_depths.get(x.depth);
    return !x.targets.depth || (d && !d->stencil && (!d->enable || !d->write));
}

std::string blend_factor(u32 f, bool alpha_target) {
    static const char* kNames[] = {"one", "zero", "one", "src", "one-minus-src", "src-alpha", "one-minus-src-alpha", "dst-alpha", "one-minus-dst-alpha", "dst", "one-minus-dst",
                                   "src-alpha-saturated", "one", "one", "constant", "one-minus-constant", "src1", "one-minus-src1", "src1-alpha", "one-minus-src1-alpha"};
    if (f >= 16 && !can("dual-source-blending")) f = f & 1 ? 6 : 5;  // one alpha for all colours
    if (alpha_target) f = f == 7 ? 9 : f == 8 ? 10 : f;              // its alpha is in red
    return kNames[f < 20 ? f : 0];
}

const char* kFuncs[] = {"always", "never", "less", "equal", "less-equal", "greater", "not-equal", "greater-equal", "always"};

u32 make_pipeline(const PipelineKey& k, const Variant* ps) {
    u32 id = g_next_id++;
    std::string j = "{\"k\":\"render\",\"id\":" + n(id) + ",\"vs\":" + n(k.module[0]) + ",\"ps\":" + n(k.module[1]) + ",\"plan\":" + n(plan(k.layout[0], k.layout[1], k.layout[2])) + ",\"d\":{\"vertex\":{\"buffers\":[";
    for (u32 b = 0, some = 0; b < 8; ++b) {
        std::string at;
        u32 per_instance = 0;
        for (u32 i = 0; i < k.elements; ++i) {
            auto& e = k.element[i];
            if (e[1] != b) continue;
            per_instance = e[4];
            at += (at.empty() ? "{" : ",{") + ("\"shaderLocation\":" + n(e[0])) + ",\"offset\":" + n(e[2]) + ",\"format\":" + q(g_named[e[3]]) + "}";
        }
        if (at.empty()) break;  // they are in a row
        j += (some++ ? ",{" : "{") + ("\"arrayStride\":" + n(k.stride[b])) + ",\"stepMode\":" + q(per_instance ? "instance" : "vertex") + ",\"attributes\":[" + at + "]}";
    }
    j += "]},\"primitive\":{\"topology\":";
    static const char* kTopologies[] = {"triangle-list", "point-list", "line-list", "line-strip", "triangle-list", "triangle-strip"};
    const bool triangles = k.topology >= 4;
    j += q(kTopologies[k.topology]) + ",\"cullMode\":" + q(k.cull == 1 ? "none" : k.cull == 2 ? "front" : "back") + ",\"frontFace\":" + q(k.ccw ? "ccw" : "cw");
    if (k.index_format) j += ",\"stripIndexFormat\":" + q(k.index_format == 42 ? "uint32" : "uint16");
    if (!k.clip && can("depth-clip-control")) j += ",\"unclippedDepth\":true";
    j += "},\"multisample\":{\"count\":" + n(k.samples) + ",\"mask\":" + n(k.mask) + (k.coverage ? ",\"alphaToCoverageEnabled\":true" : "") + "}";
    if (k.deep) {
        j += ",\"depthStencil\":{\"format\":" + q(g_named[k.deep]) + ",\"depthWriteEnabled\":" + (k.depth_test && k.depth_write ? "true" : "false") + ",\"depthCompare\":" +
             q(k.depth_test ? kFuncs[k.depth_func % 9] : "always");
        if (triangles) j += ",\"depthBias\":" + std::to_string(k.bias) + ",\"depthBiasSlopeScale\":" + real(k.slope) + ",\"depthBiasClamp\":" + real(k.bias_clamp);
        if (k.stencil) {
            static const char* kOps[] = {"keep", "keep", "zero", "replace", "increment-clamp", "decrement-clamp", "invert", "increment-wrap", "decrement-wrap"};
            for (int back = 0; back < 2; ++back) {
                auto& f = k.face[back];
                j += std::string(back ? ",\"stencilBack\":" : ",\"stencilFront\":") + "{\"compare\":" + q(kFuncs[f.func % 9]) + ",\"failOp\":" + q(kOps[f.fail % 9]) + ",\"depthFailOp\":" + q(kOps[f.depth_fail % 9]) +
                     ",\"passOp\":" + q(kOps[f.pass % 9]) + "}";
            }
            j += ",\"stencilReadMask\":" + n(k.read_mask) + ",\"stencilWriteMask\":" + n(k.write_mask);
        }
        j += "}";
    }
    j += ",\"fragment\":{\"targets\":[";
    u32 colors = 0;
    for (u32 i = 0; i < 8; ++i)
        if (k.color[i]) colors = i + 1;
    if (!colors && !k.deep) j += "{\"format\":\"r8unorm\",\"writeMask\":0}";
    for (u32 i = 0; i < colors; ++i) {
        if (i) j += ",";
        if (!k.color[i]) {
            j += "null";
            continue;
        }
        auto& b = k.blend[i];
        const bool alpha = ps && (ps->key.alpha_only >> i & 1);
        u32 mask = alpha ? b.mask >> 3 & 1 : b.mask & 15;
        if (!ps || !(ps->info.outputs >> (ps->key.second_first ? 1 - i : i) & 1)) mask = 0;
        j += "{\"format\":" + q(g_named[k.color[i]]) + ",\"writeMask\":" + n(mask);
        if (b.enable && mask) {
            static const char* kOps[] = {"add", "add", "subtract", "reverse-subtract", "min", "max"};
            auto part = [&](u32 op, u32 src, u32 dst) {
                const bool plain = op == 4 || op == 5;  // these take no factors
                return "{\"operation\":" + q(kOps[op % 6]) + ",\"srcFactor\":" + q(plain ? "one" : blend_factor(src, alpha)) + ",\"dstFactor\":" + q(plain ? "one" : blend_factor(dst, alpha)) + "}";
            };
            std::string a = part(b.op_alpha, b.src_alpha, b.dst_alpha);
            j += ",\"blend\":{\"color\":" + (alpha ? a : part(b.op, b.src, b.dst)) + ",\"alpha\":" + a + "}";
        }
        j += "}";
    }
    g_out.json(j + "]}}}");
    return id;
}

struct Call {
    u32 count, instances, first, first_instance;
    int32_t base;
    bool indexed;
    Buffer* args = nullptr;
    u32 args_at = 0;
};

struct Ready {
    u32 pipeline = 0;
    Variant *vs = nullptr, *ps = nullptr, *gs = nullptr;  // gs: a geometry shader of points, which is in vs
    u32 leads[2] = {};         // the vertex of lines and triangles that WebGPU has to be given first
    bool scattered = false;    // points that have to be packed, each with what is its instance's
    PipelineKey key;
    u32 slots[8];              // of Direct3D, for each vertex buffer; 32 is nought; kPacked and more: what pack_vertices puts together
    u32 last[8];               // where the last vertex ends that is read from each, in the vertex
    struct Part { u32 element, offset; };
    std::vector<Part> packed[3];  // of the vertices, of the instances, and of points for a geometry shader
    u32 buffers = 0, needed = 0;  // needed: those with something in them
} g_ready;

constexpr u32 kPacked = 33;

// Whether WebGPU cannot read an attribute from where it is: it wants multiples of four, and Direct3D has bytes anywhere. ANGLE gives each
// attribute's place in a vertex as that of the buffer, so one byte or short after others, or packed by itself, is such a one.
bool odd(const LayoutElement& e) {
    auto& v = g_ctx->vertex[e.slot & 31];
    Buffer* b = g_buffers.get(v.buffer);
    if (!b) return false;
    const u32 bytes = format_of(e.format).bytes, stride = e.per_instance && !e.step ? 0 : v.stride;
    return ((v.offset + (b->own ? 0 : b->at.offset)) & 3) || (stride & 3) || (e.offset & (std::min(4u, bytes) - 1)) || (stride && e.offset + bytes > stride) ||
           stride > limit("maxVertexBufferArrayStride", 2048);
}

// Finds the shaders. What depends on what is bound, such as the layouts, comes after.
bool prepare(const Call& c) {
    const bool indexed = c.indexed;
    auto& x = *g_ctx;
    Ready& r = g_ready;
    PipelineKey& k = r.key;
    memset(&k, 0, sizeof k);
    r.vs = r.ps = r.gs = nullptr;
    r.leads[0] = r.leads[1] = 0, r.scattered = false;
    r.buffers = r.needed = 0;
    std::fill_n(r.last, 8, 0u);
    for (auto& p : r.packed) p.clear();
    Shader *vs = g_shaders.get(x.stage[1].shader), *ps = g_shaders.get(x.stage[0].shader), *gs = g_shaders.get(x.stage[2].shader);
    if (!vs) return false;
    if (gs && gs->streams) return once("stream output is not there yet"), false;
    if (gs && gs->stage != dxbc::Stage::Geometry) gs = nullptr;
    if (g_shaders.get(x.stage[3].shader) || x.topology >= 33) return once("tessellation is not there yet"), false;
    if (x.topology >= 10) return once("primitives with neighbours are not there yet"), false;
    k.topology = x.topology >= 1 && x.topology <= 5 ? x.topology : 4;
    if (gs && k.topology == 1) {
        static wgsl::Key gk;
        gk = {};
        fill_key(gk, *gs, x.stage[2], nullptr, 0, 0);
        r.gs = variant(*gs, gk);
        if (!r.gs) return false;
        if (c.args) return once("a geometry shader with counts from a buffer"), false;
        k.topology = r.gs->info.topology;
    }
    if (indexed && (k.topology == 3 || k.topology == 5)) k.index_format = x.index_format == 42 ? 42 : 57;

    auto* blend = g_blends.get(x.blend);
    auto* raster = g_rasters.get(x.raster);
    static wgsl::Key pk, vk;
    pk = {}, vk = {};
    k.samples = 1;
    for (u32 i = 0; i < 8; ++i) {
        k.blend[i] = {0, 2, 1, 1, 2, 1, 1, 0xF};
        View* v = g_views.get(x.targets.target[i]);
        if (!v || !v->image || !v->image->can_draw || v->format.empty()) {
            k.blend[i].mask = 0;
            continue;
        }
        k.color[i] = name_number(v->format);
        k.samples = v->samples;
        pk.out[i] = v->f.type;
        if (v->f.fix == AlphaOnly) pk.alpha_only |= u8(1 << i);
        if (blend) k.blend[i] = blend->target[i];
        if (!blendable(v->f)) k.blend[i].enable = 0;
        if (!k.blend[i].enable) k.blend[i] = {0, 2, 1, 1, 2, 1, 1, k.blend[i].mask};
    }
    if (blend && k.blend[0].enable && can("dual-source-blending"))
        for (u32 f : {k.blend[0].src, k.blend[0].dst, k.blend[0].src_alpha, k.blend[0].dst_alpha}) pk.dual_source |= f >= 16;
    if (two_passes()) {
        auto& b = k.blend[0];
        if (g_first_pass) {
            auto first = [](u32 f) { return f >= 16 ? f - 13 : f; };
            b.src = b.src_alpha = 1;
            b.dst = first(b.dst), b.dst_alpha = first(b.dst_alpha);
            pk.second_first = true;
        } else {
            b.dst = b.dst_alpha = 2;
            if (b.src >= 16) pk.weigh[0] = u8(b.src), b.src = 2;
            if (b.src_alpha >= 16) pk.weigh[1] = u8(b.src_alpha), b.src_alpha = 2;
            if (View* v = g_views.get(x.targets.target[0])) pk.weigh_clamped = v->format.find("unorm") != std::string::npos;
        }
    }
    if (View* v = g_views.get(x.targets.depth); v && v->image) {
        k.deep = name_number(v->format);
        k.samples = v->samples;
        auto* d = g_depths.get(x.depth);
        k.depth_test = !d || d->enable, k.depth_write = (!d || d->write) && !(v->is.flags & 1), k.depth_func = d && d->func ? d->func : 2;
        k.stencil = d && d->stencil && v->image->t.stencil;
        if (k.stencil) {
            k.read_mask = d->read_mask & 0xFF, k.write_mask = v->is.flags & 2 ? 0 : d->write_mask & 0xFF;
            k.face[0] = d->front, k.face[1] = d->back;
        }
        if (raster && k.topology >= 4) k.bias = raster->bias, k.bias_clamp = raster->clamp, k.slope = raster->slope;
    }
    k.coverage = blend && blend->coverage && k.samples > 1 && k.color[0];
    k.mask = x.blend_mask;
    k.cull = raster ? raster->cull : 3, k.ccw = raster && raster->ccw, k.clip = raster ? raster->depth_clip : 1;
    if (raster && raster->fill == 2) once("wire frames are drawn filled");

    if (ps) {
        fill_key(pk, *ps, x.stage[0], x.targets.uav, x.targets.uav_start, x.targets.uav_count);
        r.ps = variant(*ps, pk);
        if (!r.ps) return false;
        vk.next = r.ps->info.inputs;
        memcpy(vk.next_mode, r.ps->info.mode, sizeof vk.next_mode);
    }
    if (gs && !r.gs) {
        u32 flat = 0;
        for (u32 i = 0; r.ps && i < 32; ++i) flat |= u32(r.ps->info.mode[i] == 1) << i;
        if (!wgsl::passes_on(gs->code.data(), u32(gs->code.size()), r.ps ? r.ps->info.inputs : 0, flat, r.leads))
            return once("geometry shaders of lines and triangles that do more than pass them on"), false;
    }
    if (r.gs) vk.geometry = r.gs->number;
    vk.clips = can("clip-distances");
    fill_key(vk, *vs, x.stage[1], nullptr, 0, 0);
    std::fill_n(vk.in, 32, u8(3));
    auto* l = g_layouts.get(x.layout);
    if (l)
        for (auto& e : l->elements) {
            if (e.reg >= 32) continue;
            if (format_of(e.format).vertex) vk.in[e.reg] = format_of(e.format).type;
            else once("vertices of format " + n(e.format));
        }
    r.vs = variant(*vs, vk, r.gs);
    if (!r.vs) return false;
    k.module[0] = r.vs->module, k.module[1] = r.ps ? r.ps->module : 0;

    // WebGPU has eight vertex buffers and Direct3D 32, of which ANGLE uses one for each attribute. When they are too many, those of
    // the instances become one, or those of the vertices, or both. So do those that are at odd places.
    bool pack[2] = {}, some[2] = {}, stepped = false;
    if (l) {
        std::set<std::pair<u32, u32>> used[2];
        u32 seen = 0;
        for (auto& e : l->elements) {
            if (e.reg >= 32 || !format_of(e.format).vertex || !(r.vs->info.inputs >> e.reg & 1) || (seen >> e.reg & 1)) continue;
            seen |= 1u << e.reg;
            stepped |= e.per_instance;
            if (odd(e)) {
                some[e.per_instance != 0] = true;
                continue;
            }
            auto& b = x.vertex[e.slot & 31];
            const bool there = g_buffers.get(b.buffer);
            used[e.per_instance != 0].insert({there ? e.slot & 31 : 32, there && !(e.per_instance && !e.step) ? b.stride : 0});
        }
        const size_t of_vertices = used[0].size() + some[0], of_instances = used[1].size() + some[1];
        if (of_vertices + of_instances > 8) {
            pack[1] = of_instances > 1 && of_vertices < 8;
            pack[0] = !pack[1] || of_vertices + 1 > 8;
            if (pack[0] && of_instances + 1 > 8) pack[1] = true;
        }
    }
    r.scattered = r.gs && (indexed || c.instances > 1 || stepped);
    u32 covered = 0;
    if (l)
        for (auto& e : l->elements) {
            Format f = format_of(e.format);
            if (e.reg >= 32 || !f.vertex || !(r.vs->info.inputs >> e.reg & 1) || (covered >> e.reg & 1)) continue;
            covered |= 1u << e.reg;
            const u32 kind = r.scattered ? 2 : e.per_instance != 0;
            if (kind == 2 || pack[kind] || odd(e)) {
                auto& parts = r.packed[kind];
                u32 at = 0;
                while (at < r.buffers && r.slots[at] != kPacked + kind) ++at;
                if (at == r.buffers) r.slots[at] = kPacked + kind, k.stride[at] = 0, ++r.buffers;
                parts.push_back({u32(&e - l->elements.data()), k.stride[at]});
                u32* to = k.element[k.elements++];
                to[0] = wgsl::location(r.vs->info.inputs, e.reg), to[1] = at, to[2] = k.stride[at], to[3] = name_number(f.vertex), to[4] = kind || r.gs;
                k.stride[at] += (f.bytes + 3) & ~3u;
                continue;
            }
            auto& b = x.vertex[e.slot & 31];
            const bool there = g_buffers.get(b.buffer);
            const u32 stride = there && !(e.per_instance && !e.step) ? b.stride : 0, slot = there ? e.slot & 31 : 32, offset = there ? e.offset : 0;
            u32 at = 0;
            while (at < r.buffers && (r.slots[at] != slot || k.stride[at] != stride)) ++at;
            if (at == 8) return once("vertices from more than 8 buffers"), false;
            if (at == r.buffers) r.slots[at] = slot, k.stride[at] = stride, ++r.buffers;
            u32* to = k.element[k.elements++];
            to[0] = wgsl::location(r.vs->info.inputs, e.reg), to[1] = at, to[2] = offset, to[3] = name_number(f.vertex), to[4] = e.per_instance || r.gs;
            r.last[at] = std::max(r.last[at], offset + f.bytes);
        }
    return true;
}

void set_group(u32 index, const Bound& b) {
    std::vector<u32> o(b.offsets, b.offsets + b.count);
    if (!b.group || (g_rec.group[index] == b.group && g_rec.offsets[index] == o)) return;
    u32 head[7] = {index, b.group, b.count};
    std::copy(o.begin(), o.end(), head + 3);
    g_out.put(To::SetGroup, head, (3 + o.size()) * 4);
    g_rec.group[index] = b.group;
    g_rec.offsets[index] = std::move(o);
}

void set_viewport() {
    if (g_rec.viewport) return;
    g_rec.viewport = true;
    auto& x = *g_ctx;
    auto* f = x.viewports.v[0];
    auto* raster = g_rasters.get(x.raster);
    const bool there = x.viewports.count && f[2] > 0 && f[3] > 0;
    auto edge = [](float at) { return int(std::clamp(std::ceil(at - 0.5f), 0.f, 32768.f)); };
    int l = edge(f[0]), t = edge(f[1]), right = edge(f[0] + f[2]), bottom = edge(f[1] + f[3]);
    if (raster && raster->scissor) {
        auto* s = x.scissors.r[0];
        if (!x.scissors.count) right = 0;
        else l = std::max(l, s[0]), t = std::max(t, s[1]), right = std::min(right, s[2]), bottom = std::min(bottom, s[3]);
    }
    right = std::min(right, int(g_rec.width)), bottom = std::min(bottom, int(g_rec.height));
    if (!there || right <= l || bottom <= t) l = t = right = bottom = 0;
    if (there) {
        float v[6] = {f[0], f[1], f[2], f[3], std::clamp(f[4], 0.f, 1.f), std::clamp(f[5], 0.f, 1.f)};
        v[5] = std::max(v[4], v[5]);
        g_out.put(To::Viewport, v, sizeof v);
    }
    g_out.put(To::Scissor, {u32(l), u32(t), u32(right - l), u32(bottom - t)});
    g_out.put(To::BlendConstant, x.factor, 16);
    g_out.put(To::StencilReference, {x.stencil_ref & 0xFF});
}

void start_count() {
    if (g_rec.query >= 0) return;
    std::shared_ptr<QuerySlot> s;
    for (auto& a : g_queries) {
        if (a.type != QueryType::Occlusion && a.type != QueryType::OcclusionAny) continue;
        if (!s) {
            if (g_slots.size() >= 4096) return once("too many counts of pixels in a submission");
            s = std::make_shared<QuerySlot>();
            g_rec.query = int(g_slots.size());
            g_slots.push_back(s);
            g_needs = true;
            g_out.put(To::BeginOcclusion, {u32(g_rec.query)});
        }
        a.slots.push_back(s);
    }
}


// Vertex buffers of which an element is for more than one instance: copies with an element for each.
struct Stepped { u32 slot, buffer; };
std::vector<Stepped> g_stepped;
void step_instances(const Call& c) {
    g_stepped.clear();
    auto* l = g_layouts.get(g_ctx->layout);
    if (!l || c.args || c.instances < 2) return;
    for (auto& e : l->elements) {
        auto& v = g_ctx->vertex[e.slot & 31];
        Buffer* b = g_buffers.get(v.buffer);
        if (!e.per_instance || e.step < 2 || !b || !v.stride || odd(e)) continue;
        if (c.instances > 65536 || std::any_of(g_stepped.begin(), g_stepped.end(), [&](auto& s) { return s.slot == (e.slot & 31); })) continue;
        outside();
        u64 size = u64(c.first_instance + c.instances) * v.stride;
        u32 id = new_buffer(size, 8 | 32);
        g_drop.push_back(id);
        for (u32 i = 0; i < c.instances; ++i) {
            u64 from = u64(v.offset) + u64(c.first_instance + i / e.step) * v.stride;
            if (from + v.stride > b->size) break;
            Where w = where(b, u32(from));
            g_out.put(To::CopyBuffer, {w.buffer, w.offset, id, (c.first_instance + i) * v.stride, v.stride});
        }
        g_stepped.push_back({e.slot & 31, id});
    }
}

// Whether the program's memory has what is in this part of a buffer: else only the browser has it.
bool readable(Buffer* b, u32 offset, u32 size) {
    if (b->own || !b->at.arena) return false;
    bool here = true;
    grains({b->at.arena, b->at.offset + offset}, size, [&](u8& g) { here &= !(g & 1); });
    if (here) settle({b->at.arena, b->at.offset + offset}, size);
    return here;
}

// A buffer with these vertices. Most are drawn in one picture after another, so they are kept for a while and not sent each time.
struct KeptVertices { u32 id, used; };
std::unordered_map<std::string, KeptVertices> g_kept_vertices;
size_t g_kept_bytes = 0;
u32 kept_buffer(std::string&& data) {
    if (auto it = g_kept_vertices.find(data); it != g_kept_vertices.end()) return it->second.used = g_submission, it->second.id;
    if (g_kept_bytes + data.size() > (32u << 20)) {  // those of the last submissions stay, unless they are too many by themselves
        for (u32 age : {60u, 4u, 0u}) {
            std::erase_if(g_kept_vertices, [&](auto& v) {
                if (g_submission - v.second.used < age) return false;
                g_drop.push_back(v.second.id), g_kept_bytes -= v.first.size();
                return true;
            });
            if (g_kept_bytes + data.size() <= (32u << 20)) break;
        }
    }
    const u32 id = new_buffer(data.size(), 8 | 16 | 32), head[2] = {id, 0};
    g_out.put(To::Write, head, 8, data.data(), data.size());
    g_kept_bytes += data.size();
    g_kept_vertices.emplace(std::move(data), KeptVertices{id, g_submission});
    return id;
}

// What a draw has of its index buffer, if it is here.
const u8* indices(const Call& c) {
    Buffer* b = g_buffers.get(g_ctx->index);
    const u32 size = g_ctx->index_format == 42 ? 4 : 2;
    const u64 first = u64(g_ctx->index_offset) + u64(c.first) * size, bytes = u64(c.count) * size;
    if (!b || first + bytes > b->size || !readable(b, u32(first), u32(bytes))) return once("indices that have to be known here, and that only the browser has"), nullptr;
    return at(b->at) + first;
}

// The lines or triangles of a draw as a list, each beginning with the vertex that what is not interpolated comes from. 0: they stay as they are.
u32 turned(const Call& c, u32& count) {
    auto& x = *g_ctx;
    const u32 kind = x.topology;  // 2 lines, 3 a strip of them, 4 triangles, 5 a strip
    const u32 *leads = g_ready.leads, corners = kind <= 3 ? 2 : 3, size = x.index_format == 42 ? 4 : 2;
    if ((!leads[0] && !leads[1]) || kind < 2 || kind > 5 || c.count > (1u << 20)) return 0;
    if (c.args) return once("what is not interpolated is of the first vertex: counts from a buffer"), 0;
    const u8* p = nullptr;
    if (c.indexed && !(p = indices(c))) return 0;
    std::string data;
    data.reserve(size_t(c.count) * (kind == 3 || kind == 5 ? corners : 1) * 4);
    u32 row[3], have = 0, number = 0;  // of the vertices since a strip began, and of the primitives
    for (u32 i = 0; i < c.count; ++i) {
        u32 v = i;
        if (p) v = 0, memcpy(&v, p + size_t(i) * size, size);
        const bool strip = kind == 3 || kind == 5;
        if (strip && p && v == (size == 4 ? ~0u : 0xFFFFu)) {
            have = 0;
            continue;
        }
        if (strip && have >= corners) std::copy(row + 1, row + corners, row), row[corners - 1] = v;
        else row[have] = v;
        ++have;
        if (have < corners) continue;
        u32 t[3] = {row[0], row[1], corners == 3 ? row[2] : 0};
        if (kind == 5 && ((have - 3) & 1)) std::swap(t[1], t[2]);  // every other one goes the other way round
        const u32 lead = leads[number++ & 1] % corners;
        for (u32 k = 0; k < corners; ++k) data.append(reinterpret_cast<const char*>(&t[(lead + k) % corners]), 4);
        if (!strip) have = 0;
    }
    count = u32(data.size() / 4);
    return count ? kept_buffer(std::move(data)) : 0;
}

// Puts what a draw needs of several vertex buffers into one. 0: it cannot.
u32 pack_vertices(const Call& c, u32 kind, u32 stride) {
    auto& x = *g_ctx;
    auto& layout = *g_layouts.get(x.layout);
    if (c.args) return once("a draw with counts from a buffer, of vertices that have to be packed"), 0;
    u64 first = c.first, end = u64(c.first) + c.count;
    std::vector<int64_t> which;  // for each point its vertex
    if (kind == 2) {
        if (u64(c.count) * c.instances * std::max(stride, 1u) > (16u << 20)) return once("too many vertices to pack"), 0;
        which.resize(c.count);
        const u8* p = nullptr;
        const u32 size = x.index_format == 42 ? 4 : 2;
        if (c.indexed && !(p = indices(c))) return 0;
        for (u32 i = 0; i < c.count; ++i) {
            u32 v = i;
            if (p) v = 0, memcpy(&v, p + size_t(i) * size, size);
            which[i] = int64_t(v) + (p ? int64_t(c.base) : int64_t(c.first));
        }
        first = 0, end = u64(c.count) * c.instances;
    } else if (kind) first = c.first_instance, end = first + c.instances;
    else if (c.indexed) {
        const u32 size = x.index_format == 42 ? 4 : 2;
        const u8* p = indices(c);
        if (!p) return 0;
        int64_t low = INT64_MAX, high = -1;
        for (u32 i = 0; i < c.count; ++i) {
            u32 v = 0;
            memcpy(&v, p + size_t(i) * size, size);
            if (v == (size == 4 ? ~0u : 0xFFFFu) && (x.topology == 3 || x.topology == 5)) continue;  // it cuts a strip
            low = std::min(low, int64_t(v) + c.base), high = std::max(high, int64_t(v) + c.base);
        }
        if (high < low || low < 0) return 0;
        first = u64(low), end = u64(high) + 1;
    }
    if (end * stride > (16u << 20)) return once("too many vertices to pack"), 0;
    std::string data(size_t(end * stride), '\0');
    struct Copy { Where from; u32 to, size; };
    std::vector<Copy> copies;  // of what only the browser has
    for (auto& part : g_ready.packed[kind]) {
        auto& e = layout.elements[part.element];
        auto& v = x.vertex[e.slot & 31];
        Buffer* b = g_buffers.get(v.buffer);
        if (!b) continue;
        const u32 bytes = format_of(e.format).bytes;
        auto from = [&](u64 i) {
            const u64 instance = kind == 2 ? i / c.count : i - first;
            const u64 row = kind == 2 && !e.per_instance ? u64(which[i % c.count]) : !kind ? i : e.step ? c.first_instance + instance / e.step : 0;
            return u64(v.offset) + e.offset + row * v.stride;
        };
        u64 low = from(first), high = from(end - 1);
        if (kind == 2 && !e.per_instance)
            for (u32 i = 0; i < c.count; ++i) low = std::min(low, from(i)), high = std::max(high, from(i));
        if (high > b->size) high = b->size;
        else high = std::min<u64>(high + bytes, b->size);
        if (low >= high) continue;
        const bool here = readable(b, u32(low), u32(high - low));
        if (!here && copies.size() + (end - first) > 65536) return once("too many vertices to pack that only the browser has"), 0;
        for (u64 i = first; i < end; ++i) {
            const u64 f = from(i);
            if (f + bytes > b->size) continue;  // nought, as Direct3D has it
            if (here) memcpy(&data[size_t(i * stride + part.offset)], at(b->at) + f, bytes);
            else {
                Where w = where(b, u32(f));
                if ((w.offset & 3) || (bytes & 3)) return once("vertices that only the browser has, at odd places"), 0;
                copies.push_back({w, u32(i * stride + part.offset), bytes});
            }
        }
    }
    if (copies.empty()) return kept_buffer(std::move(data));
    outside();
    const u32 id = data_buffer(data.data(), data.size(), 8 | 32);
    for (auto& o : copies) g_out.put(To::CopyBuffer, {o.from.buffer, o.from.offset, id, o.to, o.size});
    return id;
}

void draw_once(const Call& c) {
    auto& x = *g_ctx;
    if (!prepare(c)) return;
    Ready& r = g_ready;
    Call last = c;  // as it goes to the browser
    u32 turned_to = 0;
    if (r.gs) {  // its points are instances
        last = {r.gs->info.vertices, r.scattered ? c.count * c.instances : c.count, 0, r.scattered ? 0 : c.first, 0, false};
        g_points = c.count;
    } else if ((turned_to = turned(c, last.count))) {
        last.first = 0, last.base = c.indexed ? c.base : int32_t(c.first), last.indexed = true;
        r.key.topology = c.count && x.topology <= 3 ? 2 : 4, r.key.index_format = 0;
    }
    const u32 first_vertex = c.args ? 0 : c.indexed ? u32(c.base) : c.first, first_instance = c.args ? 0 : last.first_instance;
    Bound v = bind(x.stage[1], *r.vs, nullptr, 0, 0, first_vertex, first_instance, true), p, g;
    if (r.ps) p = bind(x.stage[0], *r.ps, x.targets.uav, x.targets.uav_start, x.targets.uav_count, 0, 0, true);
    if (r.gs) g = bind(x.stage[2], *r.gs, nullptr, 0, 0, 0, 0, true);
    if (v.group == ~0u || p.group == ~0u || g.group == ~0u) return;
    r.key.layout[0] = v.layout, r.key.layout[1] = p.layout, r.key.layout[2] = g.layout;
    u32& id = g_pipelines[std::string(reinterpret_cast<char*>(&r.key), sizeof r.key)];
    if (!id) id = make_pipeline(r.key, r.ps);

    // Where the vertices are, before the pass: a draw that reaches past the end would take the whole submission with it.
    struct { u32 buffer, offset; } vertex[8];
    for (u32 i = 0; i < r.buffers; ++i) {
        bool per_instance = false;
        for (u32 e = 0; e < r.key.elements; ++e)
            if (r.key.element[e][1] == i) per_instance = r.key.element[e][4];
        Where w;
        if (r.slots[i] >= kPacked) {
            w = {pack_vertices(c, r.slots[i] - kPacked, r.key.stride[i]), 0};
            if (!w.buffer) return;
        } else if (r.slots[i] < 32) {
            auto& b = x.vertex[r.slots[i]];
            w = where(g_buffers.get(b.buffer), b.offset);
            for (auto& s : g_stepped)
                if (s.slot == r.slots[i]) w = {s.buffer, 0, (first_instance + c.instances) * b.stride};
            u64 n = c.args ? 1 : per_instance ? u64(first_instance) + last.instances : c.indexed ? 1 : u64(c.first) + c.count;
            if ((w.offset & 3) || (n && (n - 1) * r.key.stride[i] + r.last[i] > w.room)) return once("a draw of vertices that are not there");
        }
        vertex[i] = {w.buffer, w.offset};
    }
    Where index, args;
    if (last.indexed) {
        u32 size = x.index_format == 42 ? 4 : 2;
        if (!turned_to) index = where(g_buffers.get(x.index), x.index_offset);
        if (turned_to) index = {turned_to, 0};
        else if ((index.offset & (size - 1)) || (!c.args && (u64(c.first) + c.count) * size > index.room)) return once("a draw of indices that are not there");
    }
    if (c.args) {
        args = where(c.args, c.args_at);
        if ((args.offset & 3) || args.room < 20) return;
    }

    begin_drawing();
    if (!g_rec.pass) return;
    start_count();
    if (g_rec.pipeline != id) g_out.put(To::Pipeline, {id}), g_rec.pipeline = id;
    set_group(0, v), set_group(1, p), set_group(2, g);
    for (u32 i = 0; i < r.buffers; ++i)
        if (g_rec.vertex[i][0] != vertex[i].buffer || g_rec.vertex[i][1] != vertex[i].offset) {
            g_out.put(To::Vertex, {i, vertex[i].buffer, vertex[i].offset});
            g_rec.vertex[i][0] = vertex[i].buffer, g_rec.vertex[i][1] = vertex[i].offset;
        }
    const u32 index_format = turned_to ? 42 : x.index_format;
    if (last.indexed && (g_rec.index[0] != index.buffer || g_rec.index[1] != index.offset || g_rec.index[2] != index_format)) {
        g_out.put(To::Index, {index.buffer, index_format == 42 ? 1u : 0u, index.offset});
        g_rec.index[0] = index.buffer, g_rec.index[1] = index.offset, g_rec.index[2] = index_format;
    }
    set_viewport();
    if (c.args) g_out.put(To::DrawIndirect, {args.buffer, args.offset, c.indexed});
    else if (last.indexed) g_out.put(To::DrawIndexed, {last.count, last.instances, last.first, u32(last.base), last.first_instance});
    else g_out.put(To::Draw, {last.count, last.instances, last.first, last.first_instance});
}
void draw(const Call& c) {
    if (!g_ctx || (!c.args && (!c.count || !c.instances))) return;
    if (c.indexed && !g_buffers.get(g_ctx->index)) return;
    if (g_extra.size() > kExtraBytes - 65536) submit(0);
    step_instances(c);
    const u32 passes = two_passes() ? 2 : 1;
    for (u32 i = 0; i < passes; ++i) {
        g_first_pass = passes == 2 && i == 0;
        draw_once(c);
    }
    g_first_pass = false;
    if (!g_stepped.empty()) end_pass(), g_stepped.clear();
}

void dispatch(u32 a, u32 b, u32 c, Buffer* args, u32 at) {
    if (!g_ctx) return;
    auto& s = g_ctx->stage[5];
    Shader* sh = g_shaders.get(s.shader);
    if (!sh || (!args && !(a && b && c))) return;
    if (g_extra.size() > kExtraBytes - 65536) submit(0);
    static wgsl::Key k;
    k = {};
    auto& u = g_ctx->compute;
    fill_key(k, *sh, s, u.uav, u.start, u.count);
    Variant* v = variant(*sh, k);
    if (!v) return;
    outside();
    Bound g = bind(s, *v, u.uav, u.start, u.count, 0, 0, false);
    if (g.group == ~0u) return;
    u32 key[3] = {0xC0, v->module, g.layout};
    u32& id = g_pipelines[std::string(reinterpret_cast<char*>(key), sizeof key)];
    if (!id) id = g_next_id++, g_out.json("{\"k\":\"compute\",\"id\":" + n(id) + ",\"cs\":" + n(v->module) + ",\"plan\":" + n(plan(g.layout, 0)) + "}");
    Where w;
    if (args) w = where(args, at);
    g_out.put(To::BeginCompute);
    g_out.put(To::Pipeline, {id});
    if (g.group) {
        u32 head[7] = {0, g.group, g.count, g.offsets[0], g.offsets[1], g.offsets[2], g.offsets[3]};
        g_out.put(To::SetGroup, head, (3 + g.count) * 4);
    }
    if (args) g_out.put(To::DispatchIndirect, {w.buffer, w.offset});
    else g_out.put(To::Dispatch, {a, b, c});
    g_out.put(To::End);
}

// ---- submissions ----

void submit(u32 serial) {
    outside();
    Out all;
    send_arenas(all);
    if (!g_extra.empty()) {
        u32 head[2] = {kExtraBuffer, 0};
        all.put(To::Write, head, 8, g_extra.data(), g_extra.size());
        g_extra.clear();
    }
    // The writes come after the commands: those are only put together until the submission, and buffers have to be made
    // before they are written.
    std::string message = std::move(g_out.s);
    const bool draws = g_out.draws || all.draws;
    g_out.s.clear(), g_out.draws = false;
    message += all.s;
    if (g_groups.size() > 8192) {
        for (auto& [k, id] : g_groups) g_drop.push_back(id);
        g_groups.clear();
    }
    Out end;
    end.put(To::Submit, {g_submission, u32(g_slots.size())});
    if (!g_drop.empty()) end.put(To::Drop, g_drop.data(), g_drop.size() * 4), g_drop.clear();
    {
        std::unique_lock lk(g_mu);
        g_waiting.push_back({g_submission, serial, g_needs});
        g_sent[g_submission] = {std::move(g_slots), std::move(g_finished)};
        g_slots.clear(), g_finished.clear();
    }
    message += end.s;
    {
        std::lock_guard lk(g_mu);
        g_ahead.went(g_submission, message.size(), g_present, draws);
        g_present = false;
    }
    Out::traffic[3] += link::send(message);
    ++Out::submissions;
    static const bool talk = [] {
        if (!getenv("WEBNT_GPU_TRAFFIC")) return false;
        std::thread([] {
            for (;; std::this_thread::sleep_for(std::chrono::seconds(1))) {
                const u32 count = Out::submissions.exchange(0);
                const u64 a = Out::traffic[0].exchange(0), b = Out::traffic[1].exchange(0), c = Out::traffic[2].exchange(0), all = Out::traffic[3].exchange(0), video = Out::traffic[4].exchange(0);
                if (count) log("[traffic] %u submissions, commands %llu, buffers %llu, textures %llu, video %llu, sent %llu bytes", count, (unsigned long long)a, (unsigned long long)b, (unsigned long long)c, (unsigned long long)video, (unsigned long long)all);
            }
        }).detach();
        return true;
    }();
    (void)talk;
    ++g_submission;
    g_needs = false;
    std::unique_lock lk(g_mu);
    if (g_away) return all_done();
    advance();
    g_cv.wait(lk, [&] { return g_away || !g_ahead.hold(); });
}

// ---- transfers ----

u32 rows_of(const Format& f, u32 h) { return (h + f.block - 1) / f.block; }

void upload(const TransferCmd& k, Image& im) {
    const Format& f = im.t.f;
    if (im.t.deep && im.t.name != "depth16unorm") return once("a depth buffer of format " + n(im.is.format) + " cannot be filled from memory");
    outside();
    const u32 row = (k.w + f.block - 1) / f.block * f.bytes, rows = rows_of(f, k.h), pitch = (row + 255) & ~255u;
    settle(k.at, k.slice_pitch ? k.slice_pitch * k.d : k.row_pitch * rows);
    u32 head[11] = {im.id, k.mip, k.x, k.y, im.is.dimension == 3 ? k.z : k.layer, (k.w + f.block - 1) / f.block * f.block, rows * f.block, k.d, pitch, rows, pitch * rows * k.d};
    std::string data(size_t(head[10]), '\0');
    for (u32 z = 0; z < k.d; ++z)
        for (u32 y = 0; y < rows; ++y) memcpy(&data[(size_t(z) * rows + y) * pitch], at(k.at) + size_t(z) * k.slice_pitch + size_t(y) * k.row_pitch, row);
    g_out.put(To::Upload, head, sizeof head, data.data(), data.size());
}

// ---- video ----

// VP9. The browser gives out no picture for a frame that is not to be shown yet. When it is, the video only says so, and of that
// Direct3D's driver hears nothing: it is just the texture that is used. So all are shown at once, by saying that of the place
// where the frame is kept. Returns {it can be the first, that place and one, or nought}.
struct Vp9Frame { bool key; u32 again; };
Vp9Frame look_at_vp9(const u8* p, u32 size) {
    u32 at = 0;
    auto bits = [&](u32 count) {
        u32 v = 0;
        for (; count--; ++at) v = v << 1 | (at / 8 < size ? p[at / 8] >> (7 - at % 8) & 1 : 0);
        return v;
    };
    bits(2);  // always 2
    const u32 low = bits(1), profile = low | bits(1) << 1;
    if (profile == 3) bits(1);
    if (bits(1)) return {false, 0};  // only says that another one is to be shown
    const bool key = !bits(1), shown = bits(1), resilient = bits(1);
    if (shown) return {key, 0};
    if (key) return {true, 1};
    const bool intra = bits(1);
    if (!resilient) bits(2);
    if (intra) {
        bits(24);  // always the same
        if (profile > 0) return {false, 0};  // its colors come here: not in what is taken
    }
    const u32 kept = bits(8);  // in which of eight places
    return {false, kept ? u32(__builtin_ctz(kept)) + 1 : 0};
}

// H.264. A program takes the headers of the video apart and gives what they say; the browser needs headers and gets new ones, which
// it makes itself: only there is it known how long pictures may be held back (web/desktop/gpu.js).
#pragma pack(push, 1)
struct H264Params {  // DXVA_PicParams_H264, as far as it is needed
    u16 width, height;
    u8 current, references;
    u16 bits;
    u8 luma_depth, chroma_depth;
    u16 reserved;
    u32 number;
    u8 frames[16];
    int32_t order[2], orders[16][2];
    int8_t qs, chroma_qp, second_chroma_qp;
    u8 more;
    int8_t qp;
    u8 list0, list1, reserved2;
    u16 numbers[16];
    u32 used;
    u16 missing, frame;
    u8 frame_bits, order_type, order_bits, no_order_delta, direct_8x8, cabac, order_present, groups, group_type, deblocking, redundant;
};
#pragma pack(pop)
constexpr u32 kMatrices = 224;

bool h264_headers(const u8* p, u32 size, std::string& to) {
    H264Params h;
    if (size < sizeof h + kMatrices) return false;
    memcpy(&h, p, sizeof h);
    if (!(h.bits >> 12 & 1) || (h.bits & 1)) once("interlaced H.264");
    if (h.order_type == 1) once("H.264 with an order of pictures that is not told");
    const int32_t all[20] = {h.width, h.height, h.references, h.bits, h.frame_bits, h.order_type, h.order_bits, h.no_order_delta, h.direct_8x8, h.cabac,
                             h.order_present, h.deblocking, h.redundant, h.qp, h.qs, h.chroma_qp, h.second_chroma_qp, h.list0, h.list1, std::min(h.order[0], h.order[1])};
    to.append(reinterpret_cast<const char*>(all), sizeof all);
    to.append(reinterpret_cast<const char*>(p + size - kMatrices), kMatrices);
    return true;
}

void decode(const DecodeCmd& k) {
    Image *y = g_images.get(k.image[0]), *color = g_images.get(k.image[1]);
    if (!y || !color || !y->id || !color->id) return;
    {
        std::lock_guard lk(g_mu);
        g_ahead.video = Ahead::Clock::now();
    }
    outside();
    const u8* data = at(k.at) + k.params;
    std::string all;
    if (k.codec == Codec::H264 && !h264_headers(at(k.at), k.params, all)) return;
    if (k.codec == Codec::Av1) all.assign(reinterpret_cast<const char*>(at(k.at)), k.params);  // the browser makes headers of them
    const u32 params = u32(all.size());
    all.append(reinterpret_cast<const char*>(data), k.bytes);
    static u32 stamp = 0;
    const Vp9Frame f = k.codec == Codec::Vp9 ? look_at_vp9(data, k.bytes) : Vp9Frame{};
    const u32 head[11] = {k.decoder, u32(k.codec), y->id, color->id, k.layer, k.width, k.height, ++stamp, f.again << 1 | u32(f.key), k.bytes, params};
    g_out.put(To::Decode, head, sizeof head, all.data(), all.size());
}

void convert_video(const ConvertVideoCmd& k) {
    Image *y = g_images.get(k.from[0]), *color = g_images.get(k.from[1]), *to = g_images.get(k.to);
    if (!y || !color || !to || !y->id || !color->id || !to->can_draw) return;
    // Far more is on its way than can be shown: then this stays as it was seen last.
    const bool whole = k.area[0] <= 0 && k.area[1] <= 0 && k.area[2] >= int(to->is.width) && k.area[3] >= int(to->is.height);
    {
        std::lock_guard lk(g_mu);
        to->left_out = whole && g_ahead.plays() && g_ahead.too_far(3) && g_seen.contains({k.from[0], to->is.width, to->is.height});
        to->video = k.from[0];
    }
    if (to->left_out) return;
    outside();
    auto list = [](const int32_t* r) {
        std::string s = "[";
        for (int i = 0; i < 4; ++i) s += (i ? "," : "") + std::to_string(r[i]);
        return s + "]";
    };
    g_out.json("{\"k\":\"video\",\"y\":" + n(y->id) + ",\"color\":" + n(color->id) + ",\"layer\":" + n(k.from_layer) + ",\"to\":" + n(to->id) + ",\"to_layer\":" + n(k.to_layer) +
               ",\"format\":" + q(to->t.name) + ",\"bt601\":" + n(k.bt601) + ",\"full\":" + n(k.full_range) + ",\"source\":" + list(k.source) + ",\"dest\":" + list(k.dest) + ",\"area\":" + list(k.area) + "}");
}

void read_texture(Image& im, u32 mip, u32 layer, u32 x, u32 y, u32 z, u32 w, u32 h, u32 d, const Place& to, u32 row_pitch, u32 slice_pitch) {
    const Format& f = im.t.f;
    outside();
    u32 texture = im.id;
    if (im.is.samples > 1) {
        if (im.t.deep) return once("samples of depth cannot be read back");
        texture = g_next_id++;
        g_out.json("{\"k\":\"texture\",\"id\":" + n(texture) + ",\"d\":{\"size\":[" + n(im.is.width) + "," + n(im.is.height) + "],\"format\":" + q(im.t.name) + ",\"usage\":17}}");
        g_out.json("{\"k\":\"resolve\",\"from\":" + n(im.id) + ",\"layer\":" + n(layer) + ",\"mip\":0,\"to\":" + n(texture) + ",\"to_layer\":0,\"to_mip\":0,\"format\":" + q(im.t.name) + "}");
        g_drop.push_back(texture);
        layer = 0;
    }
    Read r{};
    r.to = to, r.pitch = row_pitch, r.slice = slice_pitch, r.rows = rows_of(f, h), r.layers = d, r.submission = g_submission;
    r.row = (w + f.block - 1) / f.block * f.bytes;
    r.from_pitch = (r.row + 255) & ~255u, r.from_rows = r.rows;
    if (im.t.deep) {
        if (im.t.name.starts_with("depth24")) return once("depth of 24 bits cannot be read back");
        r.depth_bits = f.bytes == 4 && im.t.stencil ? 24 : f.bytes == 8 ? 64 : 0;
        if (r.depth_bits) r.from_pitch = (w * 4 + 255) & ~255u;
    }
    const u32 token = g_next_token++;
    {
        std::lock_guard lk(g_mu);
        g_reads[token] = r;
    }
    g_needs = true;
    if (f.block > 1) w = (w + 3) & ~3u, h = (h + 3) & ~3u;
    g_out.put(To::ReadTexture, {token, texture, mip, x, y, im.is.dimension == 3 ? z : layer, w, h, d, r.from_pitch, r.rows, im.t.deep});
}

void copy_buffer(Buffer& to, u32 to_offset, const Where& from, u32 bytes) {
    if (to_offset >= to.size) return;
    bytes = std::min({bytes, to.size - to_offset, from.room});
    if (!bytes) return;
    outside();
    if (!to.own && g_arenas[to.at.arena].read) {  // the program looks at it, and nobody else
        Read r{};
        r.to = {to.at.arena, to.at.offset + to_offset};
        r.pitch = r.row = r.from_pitch = bytes, r.rows = r.from_rows = r.layers = 1, r.submission = g_submission;
        const u32 token = g_next_token++;
        {
            std::lock_guard lk(g_mu);
            g_reads[token] = r;
        }
        g_needs = true;
        g_out.put(To::ReadBuffer, {token, from.buffer, from.offset, bytes});
        return;
    }
    Where w = where(&to, to_offset);
    g_out.put(To::CopyBuffer, {from.buffer, from.offset, w.buffer, w.offset, bytes});
    if (!to.own) overwritten({to.at.arena, to.at.offset + to_offset}, bytes);
}

// Copies in the program's memory what is there, for pack_vertices: ANGLE fills buffers that way. False: the browser has to do it, because only it
// has the bytes, or because what was drawn already in this submission needs the old ones.
bool copy_here(Buffer& to, u32 to_offset, Place from, u32 room, u32 bytes) {
    if (to_offset >= to.size || to.own || !to.at.arena || !from.arena || g_arenas[to.at.arena].read || g_arenas[from.arena].read) return false;
    bytes = std::min({bytes, to.size - to_offset, room});
    if (!bytes || to.used == g_submission) return false;
    const Place there = {to.at.arena, to.at.offset + to_offset};
    bool can = true;
    grains(from, bytes, [&](u8& g) { can &= !(g & 1); });
    u32 g = there.offset / kGrain;
    grains(there, bytes, [&](u8& state) {
        const u64 begins = u64(g++) * kGrain;
        if (state & 1) can &= begins >= there.offset && begins + kGrain <= u64(there.offset) + bytes;
    });
    if (!can) return false;
    memmove(at(there), at(from), bytes);
    renew(there, bytes);
    return true;
}

void create_image(const ImageCmd& c) {
    auto im = std::make_shared<Image>();
    im->is = c;
    im->is.samples = std::max(1u, c.samples);
    im->t = texel_of(c.format, c.bind & 0x40);
    g_images[c.id] = im;
    if (im->t.name.empty()) return once("a texture of format " + n(c.format));
    if (im->is.samples > 1 && im->is.samples != 4) return once("textures of " + n(c.samples) + " samples");
    im->can_draw = !im->t.deep && renderable(im->t.f);
    im->can_store = (c.bind & 0x80) && !im->t.deep && im->is.samples == 1 && storable(format_of(c.format));
    if ((c.bind & 0x20) && !im->can_draw) once("drawing to format " + n(c.format));
    im->id = g_next_id++;
    u32 usage = 1 | 2 | 4 | (im->can_draw || im->t.deep ? 16 : 0) | (im->can_store ? 8 : 0);
    std::string views;
    if (im->t.f.linear) views = q(im->t.f.texture);
    else if (im->t.name == "rgba8unorm" || im->t.name == "bgra8unorm" || im->t.name == "bc1-rgba-unorm" || im->t.name == "bc2-rgba-unorm" || im->t.name == "bc3-rgba-unorm" || im->t.name == "bc7-rgba-unorm")
        views = q(im->t.name + "-srgb");
    g_out.json("{\"k\":\"texture\",\"id\":" + n(im->id) + ",\"d\":{\"size\":[" + n(c.width) + "," + n(std::max(1u, c.height)) + "," + n(c.dimension == 3 ? std::max(1u, c.depth) : std::max(1u, c.layers)) + "],\"dimension\":" +
               q(c.dimension == 3 ? "3d" : "2d") + ",\"mipLevelCount\":" + n(std::max(1u, c.mips)) + ",\"sampleCount\":" + n(im->is.samples) + ",\"format\":" + q(im->t.name) + ",\"usage\":" + n(usage) + ",\"viewFormats\":[" + views + "]}}");
}

void create_view(const ViewCmd& c) {
    auto v = std::make_shared<View>();
    v->is = c;
    v->f = format_of(c.format);
    if (c.counter.arena) {
        v->counter = new_buffer(4, 4 | 8 | 128);
        g_counters[{c.counter.arena, c.counter.offset}] = v->counter;
    }
    if (c.dimension != dxbc::Buffer) {
        auto im = g_images[c.resource];
        if (im && im->id) {
            v->image = im;
            v->width = im->width(c.mip), v->height = im->height(c.mip), v->samples = im->is.samples;
            if (im->t.deep) {
                v->format = im->t.name;
                if (!v->f.aspect) v->f.aspect = 1;
            } else if (v->f.texture) {
                // Only with or without sRGB can a texture be seen as something else.
                std::string plain = v->f.linear ? v->f.linear : v->f.texture;
                if (plain == im->t.name) v->format = v->f.texture;
                else once("a texture of format " + n(im->is.format) + " seen as " + n(c.format));
            }
        }
    }
    g_views[c.id] = v;
}

void set_count(const Place& counter, u32 value) {
    auto it = g_counters.find({counter.arena, counter.offset});
    if (it == g_counters.end()) return;
    outside();
    g_out.put(To::CopyBuffer, {data_buffer(&value, 4, 4), 0, it->second, 0, 4});
}

void clear_uav(const ClearCmd& c) {
    View* v = g_views.get(c.view);
    if (!v) return;
    outside();
    if (v->image) {
        Image& im = *v->image;
        if (!im.can_draw) return once("clearing a texture that cannot be drawn to");
        std::string color;
        for (int i = 0; i < 4; ++i) color += (i ? "," : "") + (c.flags & 1 ? v->f.type == 2 ? std::to_string(int32_t(c.u[i])) : v->f.type ? n(c.u[i]) : real(float(c.u[i] & 0xFF) / 255.f) : real(c.f[i]));
        u32 layers = im.is.dimension == 3 ? im.depth(v->is.mip) : std::max(1u, v->is.count);
        g_out.json("{\"k\":\"clear\",\"of\":" + n(im.id) + ",\"mip\":" + n(v->is.mip) + ",\"first\":" + n(im.is.dimension == 3 ? 0 : v->is.first) + ",\"count\":" + n(layers) + ",\"volume\":" + (im.is.dimension == 3 ? "true" : "false") +
                   ",\"color\":[" + color + "]}");
        return;
    }
    Buffer* b = g_buffers.get(v->is.resource);
    if (!b || !b->own) return;
    const bool raw = (v->is.flags & 1) || !v->f.parts;
    const u32 unit = raw ? ((v->is.flags & 1) || !b->stride ? 4 : b->stride) : v->f.bytes;
    u64 from = u64(v->is.first) * unit, size = std::min<u64>(u64(v->is.count) * unit, b->size > from ? b->size - from : 0);
    if (!size) return;
    u32 texel[4] = {c.u[0], c.u[1], c.u[2], c.u[3]};
    u32 bytes = raw ? 4 : v->f.bytes;
    if (!raw && v->f.bits < 32) {  // the numbers of each part, put together
        u64 all = 0;
        for (u32 i = 0; i < v->f.parts; ++i) {
            u32 x = c.u[v->f.shape == Shape::Bgra && i < 3 ? 2 - i : i];
            if (!(c.flags & 1)) {
                float f = c.f[v->f.shape == Shape::Bgra && i < 3 ? 2 - i : i];
                x = v->f.shape == Shape::Unorm || v->f.shape == Shape::Bgra ? u32(std::clamp(f, 0.f, 1.f) * float((1u << v->f.bits) - 1) + .5f) : u32(int32_t(f));
            }
            all |= u64(x & ((1u << v->f.bits) - 1)) << (i * v->f.bits);
        }
        memcpy(texel, &all, 8);
    }
    std::string data(size_t(size), '\0');
    for (size_t i = 0; i < data.size(); i += bytes) memcpy(&data[i], texel, std::min<size_t>(bytes, data.size() - i));
    g_out.put(To::CopyBuffer, {data_buffer(data.data(), data.size(), 4), 0, b->own, u32(from), u32(size)});
}

// ---- the commands ----

template <typename T>
const T& as(const Command* c) { return *static_cast<const T*>(c); }

}  // namespace

void run(const Command* c) {
    auto& x = *g_ctx;
    switch (c->op) {
    case Op::Pad: break;
    case Op::Flush: submit(as<FlushCmd>(c).serial); break;
    case Op::Context: {
        auto& k = as<ContextCmd>(c);
        outside();
        if (k.end) {
            g_contexts.erase(k.id);
            if (g_contexts.empty()) g_contexts[0] = std::make_unique<Context>();
            g_ctx = g_contexts.begin()->second.get();
        } else {
            auto& p = g_contexts[k.id];
            if (!p) p = std::make_unique<Context>();
            g_ctx = p.get();
        }
        break;
    }
    case Op::Present: {
        auto& k = as<PresentCmd>(c);
        Image* im = g_images.get(k.image);
        if (!im || !im->id) break;
        flush_clears();
        if (im->left_out) {
            const Seen& s = g_seen[{im->video, im->is.width, im->is.height}];
            const KeptPicture kept{{KeptPicture::kMagic[0], KeptPicture::kMagic[1]}, g_number, s.picture, s.serial, 0};
            memcpy(at(k.to), &kept, sizeof kept);
            im->left_out = false;  // what is drawn there next may be no video
            break;
        }
        g_present = true;
        if (g_number && keepable(im->is.format) && im->is.samples <= 1 && k.pitch >= sizeof(KeptPicture)) {
            static u32 serial = 0;
            outside();
            const KeptPicture kept{{KeptPicture::kMagic[0], KeptPicture::kMagic[1]}, g_number, k.image, ++serial, 0};
            if (im->video) g_seen[{im->video, im->is.width, im->is.height}] = {k.image, serial};
            g_out.put(To::Keep, {im->id, k.layer, k.width, k.height, k.image, serial});
            memcpy(at(k.to), &kept, sizeof kept);
        } else {
            read_texture(*im, 0, k.layer, 0, 0, 0, k.width, k.height, 1, k.to, k.pitch, 0);
        }
        break;
    }

    case Op::CreateImage: create_image(as<ImageCmd>(c)); break;
    case Op::DestroyImage: {
        const u32 id = as<ObjectCmd>(c).id;
        flush_clears(), g_images[id] = nullptr;
        std::erase_if(g_seen, [&](auto& s) { return s.first[0] == id || s.second.picture == id; });
        break;
    }
    case Op::CreateBuffer: {
        auto& k = as<BufferCmd>(c);
        auto b = std::make_shared<Buffer>();
        b->at = k.at, b->size = k.size_bytes, b->bind = k.bind, b->stride = k.stride;
        g_buffers[k.id] = b;
        if (!g_arenas[k.at.arena].read) renew(b->at, b->size);
        if (k.bind & 0x80) b->own = new_buffer(k.size_bytes, kAllUses), fill_own(*b);
        break;
    }
    case Op::MoveBuffer: {
        auto& k = as<BufferCmd>(c);
        if (Buffer* b = g_buffers.get(k.id)) {
            b->at = k.at, b->used = 0;
            if (!g_arenas[k.at.arena].read) renew(b->at, b->size);
            if (b->own) fill_own(*b);
        }
        break;
    }
    case Op::DestroyBuffer: g_buffers[as<ObjectCmd>(c).id] = nullptr; break;
    case Op::CreateView: create_view(as<ViewCmd>(c)); break;
    case Op::DestroyView: {
        flush_clears();
        auto& v = g_views[as<ObjectCmd>(c).id];
        if (v && v->counter) std::erase_if(g_counters, [&](auto& p) { return p.second == v->counter; });
        v = nullptr;
        break;
    }
    case Op::CreateShader: {
        auto& k = as<ShaderCmd>(c);
        auto s = std::make_shared<Shader>();
        auto* code = reinterpret_cast<const u32*>(&k + 1);
        s->code.assign(code, code + k.words);
        s->streams = k.so_count;
        s->stage = dxbc::Stage(s->code[0] >> 16);
        find_slots(*s);
        g_shaders[k.id] = s;
        break;
    }
    case Op::DestroyShader: g_shaders[as<ObjectCmd>(c).id] = nullptr; break;  // its pipelines stay: they are few
    case Op::CreateLayout: {
        auto& k = as<LayoutCmd>(c);
        auto l = std::make_shared<InputLayout>();
        auto* e = reinterpret_cast<const LayoutElement*>(&k + 1);
        l->elements.assign(e, e + k.count);
        g_layouts[k.id] = l;
        break;
    }
    case Op::DestroyLayout: break;
    case Op::CreateBlend: g_blends[as<BlendCmd>(c).id] = std::make_shared<BlendCmd>(as<BlendCmd>(c)); break;
    case Op::DestroyBlend: g_blends[as<ObjectCmd>(c).id] = nullptr; break;
    case Op::CreateDepth: g_depths[as<DepthCmd>(c).id] = std::make_shared<DepthCmd>(as<DepthCmd>(c)); break;
    case Op::DestroyDepth: g_depths[as<ObjectCmd>(c).id] = nullptr; break;
    case Op::CreateRaster: g_rasters[as<RasterCmd>(c).id] = std::make_shared<RasterCmd>(as<RasterCmd>(c)); break;
    case Op::DestroyRaster: g_rasters[as<ObjectCmd>(c).id] = nullptr; break;
    case Op::CreateSampler: {
        auto s = std::make_shared<SamplerState>();
        s->is = as<SamplerCmd>(c);
        g_samplers[s->is.id] = s;
        break;
    }
    case Op::DestroySampler: g_samplers[as<ObjectCmd>(c).id] = nullptr; break;

    case Op::ImageUpload: {
        auto& k = as<TransferCmd>(c);
        if (Image* im = g_images.get(k.image); im && im->id) upload(k, *im);
        break;
    }
    case Op::Decode: decode(as<DecodeCmd>(c)); break;
    case Op::DestroyDecoder: outside(), g_out.put(To::DropDecoder, {as<ObjectCmd>(c).id}); break;
    case Op::ConvertVideo: flush_clears(), convert_video(as<ConvertVideoCmd>(c)); break;
    case Op::ImageReadback: {
        auto& k = as<TransferCmd>(c);
        if (Image* im = g_images.get(k.image); im && im->id) read_texture(*im, k.mip, k.layer, k.x, k.y, k.z, k.w, k.h, k.d, k.at, k.row_pitch, k.slice_pitch);
        break;
    }
    case Op::CopyBuffer: {
        auto& k = as<CopyBufferCmd>(c);
        Buffer *to = g_buffers.get(k.to), *from = g_buffers.get(k.from);
        if (!to || !k.bytes) break;
        if (from ? !from->own && from->size > k.from_offset && copy_here(*to, k.to_offset, {from->at.arena, from->at.offset + k.from_offset}, from->size - k.from_offset, k.bytes)
                 : copy_here(*to, k.to_offset, k.place, k.bytes, k.bytes)) break;
        if (from) {
            copy_buffer(*to, k.to_offset, where(from, k.from_offset), k.bytes);
        } else {
            use(k.place, k.bytes);
            copy_buffer(*to, k.to_offset, {mirror(k.place.arena).buffer, k.place.offset, k.bytes}, k.bytes);
        }
        break;
    }
    case Op::CopyImage: {
        auto& k = as<CopyImageCmd>(c);
        Image *to = g_images.get(k.to), *from = g_images.get(k.from);
        if (!to || !from || !to->id || !from->id) break;
        outside();
        u32 w = k.w, h = k.h;
        const bool to3 = to->is.dimension == 3, from3 = from->is.dimension == 3;
        if (from->t.f.block > 1) w = (w + 3) & ~3u, h = (h + 3) & ~3u;
        if (from->t.name != to->t.name && (from->t.deep || to->t.deep || from->is.samples > 1 || from->t.f.block != to->t.f.block)) {
            once("a copy from format " + n(from->is.format) + " to " + n(to->is.format));
            break;
        }
        // Within one image, as DirectComposition does for what is not drawn anew: WebGPU does not copy within a layer, or a volume.
        const bool within = from == to && k.from_mip == k.to_mip && !from->t.deep && from->is.samples == 1 && (to3 || (k.from_layer < k.to_layer + k.d && k.to_layer < k.from_layer + k.d));
        g_out.put(To::CopyTexture, {from->id, k.from_mip, k.fx, k.fy, from3 ? k.fz : k.from_layer, to->id, k.to_mip, k.x, k.y, to3 ? k.z : k.to_layer, w, h, k.d,
                                    from->t.name == to->t.name && !within ? 0u : (w / from->t.f.block * from->t.f.bytes + 255) & ~255u, h / from->t.f.block});
        break;
    }
    case Op::Resolve: {
        auto& k = as<CopyImageCmd>(c);
        Image *to = g_images.get(k.to), *from = g_images.get(k.from);
        if (!to || !from || !to->id || !from->id) break;
        outside();
        if (from->is.samples == 1) {
            g_out.put(To::CopyTexture, {from->id, k.from_mip, 0, 0, k.from_layer, to->id, k.to_mip, 0, 0, k.to_layer, from->width(k.from_mip), from->height(k.from_mip), 1, 0, 0});
            break;
        }
        Format f = format_of(k.format);
        std::string name = f.texture && to->t.f.texture && (f.linear ? f.linear : f.texture) == to->t.name ? f.texture : to->t.name;
        g_out.json("{\"k\":\"resolve\",\"from\":" + n(from->id) + ",\"layer\":" + n(k.from_layer) + ",\"mip\":" + n(k.from_mip) + ",\"to\":" + n(to->id) + ",\"to_layer\":" + n(k.to_layer) + ",\"to_mip\":" + n(k.to_mip) + ",\"format\":" + q(name) + "}");
        break;
    }
    case Op::GenerateMips:
        if (View* v = g_views.get(as<ObjectCmd>(c).id); v && v->image && !v->format.empty()) {
            outside();
            if (!v->image->can_draw || !filterable(v->f)) {
                once("smaller sizes of format " + n(v->is.format));
                break;
            }
            const bool volume = v->image->is.dimension == 3;
            g_out.json("{\"k\":\"mips\",\"of\":" + n(v->image->id) + ",\"format\":" + q(v->format) + ",\"mip\":" + n(v->is.mip) + ",\"mips\":" + n(v->is.mips) + ",\"first\":" + n(volume ? 0 : v->is.first) + ",\"count\":" +
                       n(volume ? v->image->is.depth : std::max(1u, v->is.count)) + ",\"volume\":" + (volume ? "true" : "false") + "}");
        }
        break;

    case Op::VertexBuffers: {
        auto& k = as<VertexBuffersCmd>(c);
        memcpy(x.vertex + k.start, &k + 1, k.count * sizeof(VertexBuffer));
        break;
    }
    case Op::IndexBuffer: {
        auto& k = as<IndexBufferCmd>(c);
        x.index = k.buffer, x.index_format = k.format, x.index_offset = k.offset;
        break;
    }
    case Op::Topology: x.topology = as<ObjectCmd>(c).id; break;
    case Op::Layout: x.layout = as<ObjectCmd>(c).id; break;
    case Op::Shader: x.stage[as<ObjectCmd>(c).value].shader = as<ObjectCmd>(c).id; break;
    case Op::Constants: {
        auto& k = as<BindCmd>(c);
        auto* ids = reinterpret_cast<const u32*>(&k + 1);
        for (u32 i = 0; i < k.count && k.start + i < 16; ++i) {
            x.stage[k.stage].constants[k.start + i] = ids[i];
            x.stage[k.stage].constants_at[k.start + i] = k.parts ? ids[k.count + i] : 0;
        }
        break;
    }
    case Op::Textures: {
        auto& k = as<BindCmd>(c);
        memcpy(x.stage[k.stage].textures + k.start, &k + 1, k.count * 4);
        break;
    }
    case Op::Samplers: {
        auto& k = as<BindCmd>(c);
        memcpy(x.stage[k.stage].samplers + k.start, &k + 1, k.count * 4);
        break;
    }
    case Op::Targets: {
        auto& k = as<TargetsCmd>(c);
        if (memcmp(k.target, x.targets.target, sizeof k.target) || k.depth != x.targets.depth || k.uav_count || x.targets.uav_count) end_pass();
        x.targets = k;
        for (u32 i = 0; i < k.uav_count; ++i)
            if (View* v = g_views.get(k.uav[i]); v && v->counter && k.counts[i] != ~0u) set_count(v->is.counter, k.counts[i]);
        break;
    }
    case Op::ComputeUavs: {
        auto& k = as<UavsCmd>(c);
        x.compute = k;
        for (u32 i = 0; i < k.count; ++i)
            if (View* v = g_views.get(k.uav[i]); v && v->counter && k.counts[i] != ~0u) set_count(v->is.counter, k.counts[i]);
        break;
    }
    case Op::Viewports: x.viewports = as<ViewportsCmd>(c), g_rec.viewport = false; break;
    case Op::Scissors: x.scissors = as<ScissorsCmd>(c), g_rec.viewport = false; break;
    case Op::Blend: {
        auto& k = as<BlendStateCmd>(c);
        x.blend = k.id, x.blend_mask = k.mask;
        memcpy(x.factor, k.factor, sizeof k.factor);
        g_rec.viewport = false;
        break;
    }
    case Op::DepthState: x.depth = as<ObjectCmd>(c).id, x.stencil_ref = as<ObjectCmd>(c).value, g_rec.viewport = false; break;
    case Op::Raster: x.raster = as<ObjectCmd>(c).id, g_rec.viewport = false; break;
    case Op::StreamTargets: break;

    case Op::ClearTarget:
    case Op::ClearDepth: {
        auto& k = as<ClearCmd>(c);
        auto v = g_views[k.view];
        if (!v || !v->image) break;
        const bool deep = c->op == Op::ClearDepth;
        end_pass();
        // A clear of all replaces those before it.
        std::erase_if(g_clears, [&](auto& o) { return o.view == v && (!deep || !(o.is.flags & ~k.flags)); });
        g_clears.push_back({v, k});
        break;
    }
    case Op::ClearUav: clear_uav(as<ClearCmd>(c)); break;
    case Op::ClearRects: {
        auto& k = as<ClearRectsCmd>(c);
        View* v = g_views.get(k.all.view);
        if (!v || !v->image || !v->image->can_draw || v->format.empty()) break;
        outside();
        float f[4];
        clear_value(k.all, *v, f);
        std::string rects;
        auto* r = reinterpret_cast<const int32_t(*)[4]>(&k + 1);
        for (u32 i = 0; i < k.count; ++i) {
            int32_t l = std::max(0, r[i][0]), t = std::max(0, r[i][1]), w = std::min(int32_t(v->width), r[i][2]) - l, h = std::min(int32_t(v->height), r[i][3]) - t;
            if (w > 0 && h > 0) rects += (rects.empty() ? "[" : ",[") + n(u32(l)) + "," + n(u32(t)) + "," + n(u32(w)) + "," + n(u32(h)) + "]";
        }
        if (!rects.empty() && v->image->is.dimension != 3)
            g_out.json("{\"k\":\"rects\",\"view\":" + n(view_id(*v, 0, 0)) + ",\"format\":" + q(v->format) + ",\"type\":" + n(v->f.type) + ",\"samples\":" + n(v->samples) + ",\"color\":[" + real(f[0]) + "," + real(f[1]) + "," + real(f[2]) +
                       "," + real(f[3]) + "],\"rects\":[" + rects + "]}");
        break;
    }

    case Op::Draw: {
        auto& k = as<DrawCmd>(c);
        draw({k.count, k.instances, k.start, k.first_instance, 0, false});
        break;
    }
    case Op::DrawIndexed: {
        auto& k = as<DrawCmd>(c);
        draw({k.count, k.instances, k.start, k.first_instance, k.base, true});
        break;
    }
    case Op::DrawIndirect: {
        auto& k = as<IndirectCmd>(c);
        if (Buffer* b = g_buffers.get(k.buffer)) draw({0, 0, 0, 0, 0, k.indexed != 0, b, k.offset});
        break;
    }
    case Op::DrawAuto: once("stream output is not there yet"); break;
    case Op::Dispatch: dispatch(as<DispatchCmd>(c).x, as<DispatchCmd>(c).y, as<DispatchCmd>(c).z, nullptr, 0); break;
    case Op::DispatchIndirect: {
        auto& k = as<IndirectCmd>(c);
        if (Buffer* b = g_buffers.get(k.buffer)) dispatch(0, 0, 0, b, k.offset);
        break;
    }
    case Op::CopyCount: {
        auto& k = as<CopyCountCmd>(c);
        Buffer* b = g_buffers.get(k.to);
        auto it = g_counters.find({k.counter.arena, k.counter.offset});
        if (b && it != g_counters.end()) copy_buffer(*b, k.offset, {it->second, 0, 4}, 4);
        break;
    }

    case Op::BeginQuery: {
        auto& k = as<QueryCmd>(c);
        end_count();
        std::erase_if(g_queries, [&](auto& a) { return a.id == k.id; });
        g_queries.push_back({k.id, QueryType(k.type), {}});
        break;
    }
    case Op::EndQuery: {
        auto& k = as<QueryCmd>(c);
        Finished f{QueryType(k.type), k.result, {}};
        if (f.type != QueryType::Timestamp) {
            end_count();
            for (auto& a : g_queries)
                if (a.id == k.id) f.slots = std::move(a.slots);
            std::erase_if(g_queries, [&](auto& a) { return a.id == k.id; });
        }
        g_finished.push_back(std::move(f));
        g_needs = true;
        break;
    }
    case Op::Predicate: case Op::CreateQuery: case Op::DestroyQuery: break;
    }
}

namespace {

void take_read(const u8* p, size_t size, const Read& r) {
    const size_t whole = size_t(r.from_pitch) * r.from_rows * r.layers;
    if (size + 256 < whole) return;  // it could not be had
    for (u32 z = 0; z < r.layers; ++z)
        for (u32 y = 0; y < r.rows; ++y) {
            u8* to = at(r.to) + size_t(z) * r.slice + size_t(y) * r.pitch;
            const u8* from = p + (size_t(z) * r.from_rows + y) * r.from_pitch;
            if (!r.depth_bits) {
                if (size_t(from - p) + r.row <= size) memcpy(to, from, r.row);
                continue;
            }
            for (u32 x = 0; x < r.row / (r.depth_bits == 64 ? 8 : 4); ++x) {
                float d;
                memcpy(&d, from + x * 4, 4);
                if (r.depth_bits == 64) memcpy(to + x * 8, &d, 4), memset(to + x * 8 + 4, 0, 4);
                else {
                    u32 v = u32(double(std::clamp(d, 0.f, 1.f)) * 16777215.0 + .5);
                    memcpy(to + x * 4, &v, 4);
                }
            }
        }
}

void take_done(u32 submission) {  // with g_mu
    for (auto it = g_sent.begin(); it != g_sent.end() && it->first <= submission; it = g_sent.erase(it))
        for (auto& f : it->second.finished) {
            auto* out = reinterpret_cast<QueryResult*>(at(f.to));
            timespec t;
            clock_gettime(CLOCK_MONOTONIC, &t);
            u64 sum = 0;
            for (auto& s : f.slots) sum += s->value;
            out->value[0] = f.type == QueryType::Timestamp ? u64(t.tv_sec) * 1000000000 + u64(t.tv_nsec) : f.type == QueryType::OcclusionAny ? sum != 0 : sum;
            for (int i = 1; i < 11; ++i) out->value[i] = 0;
        }
    std::erase_if(g_reads, [&](auto& r) { return r.second.submission <= submission; });
    g_acked = submission;
    g_ahead.came(submission);
    g_ahead.tell();
    advance();
    g_cv.notify_all();
}

void all_done() {  // with g_mu, while nobody looks
    if (!g_reads.empty()) return;  // what it wants to know does not come: it waits, until main.cpp says that the GPU is gone
    if (!g_sent.empty()) take_done(g_sent.rbegin()->first);
}

}  // namespace

bool unanswered() {
    std::lock_guard lk(g_mu);
    return !g_reads.empty();
}

void away() {
    std::lock_guard lk(g_mu);
    g_away = true;
    all_done();
    g_cv.notify_all();
}

void told(const std::string& m) {
    if (m == "loose\n") return link::loose_from_now_on();
    if (m.starts_with("webgpu\n")) {
        for (size_t i = 7, e; i < m.size(); i = e + 1) {
            e = std::min(m.find('\n', i), m.size());
            std::string s = m.substr(i, e - i);
            size_t space = s.find(' ');
            if (s == "packed") link::pack_from_now_on();
            else if (space == std::string::npos) g_features.insert(s);
            else if (s.starts_with("number ")) g_number = u32(atoi(s.c_str() + 7));
            else g_limits[s.substr(0, space)] = atof(s.c_str() + space + 1);
        }
        return;
    }
    if (m.size() < 8) return;
    u32 head[2];
    memcpy(head, m.data(), 8);
    auto* p = reinterpret_cast<const u8*>(m.data()) + 8;
    const size_t size = m.size() - 8;
    switch (head[0]) {
    case 1: {
        std::lock_guard lk(g_mu);
        take_done(head[1]);
        break;
    }
    case 2: {
        std::lock_guard lk(g_mu);
        if (auto it = g_reads.find(head[1]); it != g_reads.end()) take_read(p, size, it->second);
        break;
    }
    case 3: {
        std::lock_guard lk(g_mu);
        if (auto it = g_sent.find(head[1]); it != g_sent.end())
            for (size_t i = 0; i < it->second.slots.size() && i * 8 + 8 <= size; ++i) memcpy(&it->second.slots[i]->value, p + i * 8, 8);
        break;
    }
    case 4: log("[gpu] the browser: %.*s", int(std::min<size_t>(size, 1500)), m.data() + 8); break;
    }
}

void describe() {
    for (u32 i = 1; i < 132; ++i) {
        Format f = format_of(i);
        u8 r = 0;
        if (there(f) || f.deep) r |= Sampled;
        if (filterable(f)) r |= Filtered;
        if (renderable(f)) r |= Target;
        if (blendable(f)) r |= Blendable;
        if (storable(f)) r |= Storage;
        if (f.deep && f.aspect == 1 && i != 21 && i != 46) r |= Depth;
        // Direct3D takes no GPU without these, but not every browser has them. A program that uses them there goes without.
        if (f.tier1 && f.texture && !f.type) r |= Sampled | Filtered | Target | Blendable;
        if (f.shape == Shape::Snorm && f.bits == 8) r |= Target | Blendable;
        if (f.vertex) r |= Vertex;
        g_header->formats[i] = r;
    }
    g_header->max_samples = 4;
    g_header->decodes = (can("decodes-vp9") ? 1u << u32(Codec::Vp9) : 0) | (can("decodes-h264") ? 1u << u32(Codec::H264) : 0) | (can("decodes-av1") ? 1u << u32(Codec::Av1) : 0);
    g_header->timestamp_frequency = 1000000000;
}

void start() {
    describe();
    g_contexts[0] = std::make_unique<Context>();
    g_ctx = g_contexts[0].get();
    for (u32 id : {kZeros, kSpill, kExtraBuffer})
        g_out.json("{\"k\":\"buffer\",\"id\":" + n(id) + ",\"size\":" + n(id == kExtraBuffer ? kExtraBytes : kZeroBytes) + ",\"usage\":" + n(kAllUses) + "}");
}

}  // namespace web
