// What programs draw, as commands: commands.hpp.
#include "commands.hpp"

#include <algorithm>
#include <cstring>

#include "window.hpp"

namespace pn::win32k {
namespace {

constexpr u32 kWords = 1 << 18;        // that wait for the host
constexpr u32 kGlyphs = 8192, kGlyphBytes = 2 << 20;
constexpr size_t kKept = 1 << 15;      // words with a bitmap
constexpr i32 kLeast = 8;              // pixels: less is not worth a command
constexpr i32 kMostGlyph = 64;         // pixels across and down

struct Commands {
    u32 used = 0;
    u32 first = 1, next = 1;  // the numbers of the glyphs that are there
    u32 bytes = 0;            // of them
    u64 words = 0, alpha = 0;
    struct Told {
        u32 at;
        i32 width, height, left, top;
    } glyphs[kGlyphs];
};
Commands& commands() {
    Commands& c = shared_state<Commands>(SLOT_COMMANDS);
    if (!c.words) {
        c.words = shm_alloc(u64{kWords} * 4);
        c.alpha = shm_alloc(kGlyphBytes);
    }
    return c;
}

// The number that a glyph has in all processes; 0: it has none.
u32 tell(const Glyph& g) {
    const size_t size = size_t(g.width) * g.height;
    if (!size || g.width > kMostGlyph || g.height > kMostGlyph || g.alpha.size() < size) return 0;
    Commands& c = commands();
    if (g.told >= c.first && g.told < c.next) return g.told;
    if (c.next - c.first == kGlyphs || c.bytes + size > kGlyphBytes) c.first = c.next, c.bytes = 0, c.used = 0;
    c.glyphs[c.next - c.first] = {c.bytes, g.width, g.height, g.left, g.top};
    std::memcpy(reinterpret_cast<u8*>(c.alpha) + c.bytes, g.alpha.data(), size);
    c.bytes += static_cast<u32>(size);
    return g.told = c.next++;
}

Rect rect_of(const u32* c) {
    return {static_cast<i32>(c[3]), static_cast<i32>(c[4]), static_cast<i32>(c[5]), static_cast<i32>(c[6])};
}
void set_rect(u32* c, const Rect& r) {
    c[3] = static_cast<u32>(r.left), c[4] = static_cast<u32>(r.top), c[5] = static_cast<u32>(r.right), c[6] = static_cast<u32>(r.bottom);
}

// What was drawn there before is not seen any more.
void covered(std::vector<u32>& all, const Rect& r) {
    size_t to = 0;
    for (size_t at = 0; at < all.size();) {
        const size_t n = all[at];
        const Rect old = rect_of(&all[at]);
        const bool gone = old.left >= r.left && old.top >= r.top && old.right <= r.right && old.bottom <= r.bottom;
        if (!gone) {
            if (to != at) std::copy_n(all.begin() + static_cast<ptrdiff_t>(at), n, all.begin() + static_cast<ptrdiff_t>(to));
            to += n;
        }
        at += n;
    }
    all.resize(to);
}

// Where what is drawn on a DC is written down.
struct Place {
    std::vector<u32>* bitmap = nullptr;
    u32 window = 0;
    explicit operator bool() const { return bitmap || window; }
};
Place place_of(Dc& d) {
    if (!d.surface) return {};
    if (d.hwnd) {
        Window* w = window(d.hwnd);
        if (!w || w == desktop()) return {};
        return {nullptr, static_cast<u32>(w->top()->hwnd)};
    }
    if (d.surface->external || d.surface->bpp == 1) return {};
    return {&d.surface->drawn, 0};
}

void put(const Place& p, const u32* words, size_t n) {
    if (p.bitmap) {
        if (p.bitmap->size() + n > kKept) p.bitmap->clear();
        p.bitmap->insert(p.bitmap->end(), words, words + n);
        return;
    }
    Commands& c = commands();
    if (c.used + n > kWords) c.used = 0;  // nobody has come for them for long
    if (n > kWords) return;
    u32* to = reinterpret_cast<u32*>(c.words) + c.used;
    std::copy_n(words, n, to);
    to[2] = p.window;
    c.used += static_cast<u32>(n);
}

void put(const Place& p, DrawnKind kind, const Rect& r, u32 a, u32 b) {
    u32 c[kDrawnHead] = {kDrawnHead, kind, 0, 0, 0, 0, 0, a, b};
    set_rect(c, r);
    put(p, c, kDrawnHead);
}

}  // namespace

bool commands_wanted() { return session_has(SLOT_DISPLAY) && display().commands; }

void want_commands(bool wanted) {
    if (display().commands == wanted) return;
    display().commands = wanted;
    if (session_has(SLOT_COMMANDS)) commands().used = 0;
}

void drew_fill(Dc& d, const Rect& r, u32 pixel) {
    if (r.width() * r.height() < kLeast || !commands_wanted()) return;
    UserGuard lock;
    const Place p = place_of(d);
    if (!p) return;
    if (p.bitmap) covered(*p.bitmap, r);
    put(p, DRAWN_FILL, r, pixel & 0xFFFFFF, 0);
}

void drew_text(Dc& d, const std::vector<DrawnLetter>& letters, u32 pixel) {
    if (letters.empty() || !commands_wanted()) return;
    UserGuard lock;
    const Place p = place_of(d);
    if (!p) return;
    std::vector<u32> c(kDrawnHead);
    Rect all;
    for (const DrawnLetter& l : letters) {
        const Glyph& g = *l.glyph;
        const u32 number = tell(g);
        if (!number) continue;
        const i32 left = l.x + g.left, top = l.baseline - g.top;
        all = unite(all, Rect{left, top, left + g.width, top + g.height});
        c.insert(c.end(), {number, static_cast<u32>(l.x), static_cast<u32>(l.baseline)});
    }
    if (c.size() == kDrawnHead) return;
    c[0] = static_cast<u32>(c.size()), c[1] = DRAWN_TEXT, c[7] = pixel & 0xFFFFFF, c[8] = (c[0] - kDrawnHead) / 3;
    for (const Rect& k : d.clips)
        if (const Rect r = intersect(all, k); !r.empty()) {
            set_rect(c.data(), r);
            put(p, c.data(), c.size());
        }
}

void drew_copy(Dc& d, const Rect& to, i32 dx, i32 dy) {
    if (!commands_wanted()) return;
    UserGuard lock;
    const Place p = place_of(d);
    if (!p) return;
    for (const Rect& k : d.clips)
        if (const Rect r = intersect(to, k); r.width() * r.height() >= kLeast)
            put(p, DRAWN_COPY, r, static_cast<u32>(dx), static_cast<u32>(dy));
}

void drew_copy(Window* top, const Rect& to, i32 dx, i32 dy) {
    if (to.empty() || !commands_wanted()) return;
    UserGuard lock;
    put({nullptr, static_cast<u32>(top->hwnd)}, DRAWN_COPY, to, static_cast<u32>(dx), static_cast<u32>(dy));
}

void drew_bitmap(Dc& d, const Rect& to, Bitmap& from, i32 x, i32 y) {
    if (!commands_wanted()) return;
    UserGuard lock;
    const Place p = place_of(d);
    if (!p || p.bitmap == &from.drawn) return;
    if (p.bitmap)
        for (const Rect& k : d.clips) covered(*p.bitmap, intersect(to, k));
    if (from.drawn.empty()) return;
    const i32 dx = to.left - x, dy = to.top - y;
    const u32 first = commands().first;
    std::vector<u32> c;
    for (size_t at = 0; at < from.drawn.size(); at += from.drawn[at]) {
        const u32* old = &from.drawn[at];
        // Its glyphs may have made room for others.
        if (old[1] == DRAWN_TEXT && std::any_of(old + kDrawnHead, old + old[0], [&, n = 0u](u32 v) mutable { return n++ % 3 == 0 && v < first; })) continue;
        const Rect there = intersect(offset(rect_of(old), dx, dy), to);
        if (there.empty()) continue;
        c.assign(old, old + old[0]);
        if (c[1] == DRAWN_TEXT)
            for (size_t i = kDrawnHead; i < c.size(); i += 3) c[i + 1] += static_cast<u32>(dx), c[i + 2] += static_cast<u32>(dy);
        for (const Rect& k : d.clips)
            if (const Rect r = intersect(there, k); !r.empty()) {
                set_rect(c.data(), r);
                put(p, c.data(), c.size());
            }
    }
    // Each is said once: when the program shows the bitmap again, the window has all of that already.
    if (p.window) covered(from.drawn, offset(to, -dx, -dy));
}

void take_commands(std::vector<u32>& all) {
    all.clear();
    if (!session_has(SLOT_COMMANDS)) return;
    Commands& c = commands();
    const u32* from = reinterpret_cast<u32*>(c.words);
    all.assign(from, from + c.used);
    c.used = 0;
}

bool told_glyph(u32 number, ToldGlyph& g) {
    Commands& c = commands();
    if (number < c.first || number >= c.next) return false;
    const auto& t = c.glyphs[number - c.first];
    g = {t.width, t.height, t.left, t.top, reinterpret_cast<u8*>(c.alpha) + t.at};
    return true;
}

}  // namespace pn::win32k
