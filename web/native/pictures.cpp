// pntpicture: packs what changed on the desktop for a browser that may be far away. web/desktop/gateway.py starts one for each.
//
// It remembers what the browser shows. Of a new picture it looks for what has only moved up or down (somebody scrolls), then goes
// through the tiles of 64 x 64 pixels: those that are as they were cost nothing. The others are sent as they are, with a palette
// where they have few colors, as text and buttons do. For a slow line, photographs are first sent as JPEG, and better once
// nothing else is going on.
//
// The browser also keeps tiles that go away after they have been there for a while (kKept of them, in memory). When the same comes
// again, as with a menu, or a window that was behind another one, only where it is kept is said.
//
//   pntpicture DESCRIPTOR
//
// The descriptor is of memory that the gateway puts pixels into (BGRX, as many a row as the part is wide). On descriptor 0 it asks, with
// eight numbers of 32 bits: 1, x, y, width, height, the screen's width and height, how good photographs have to be at first: a JPEG
// quality, or 0 when they may not lose anything; 100 more: also with half as many pixels across and down.
// Or 2 and how many tiles may be sent better now. Or 3: the browser has nothing of what was sent before, nor of what it was to keep. On descriptor 1 comes, except
// after 3: how long the message is, 0 when there is nothing to send; whether there is more to send better later; the message.
//
// What comes out, all little-endian, for web/desktop/desktop.js:
//   u16 65535, moves, 1 + tiles to keep, tiles in the JPEG, tiles a row in the JPEG, kept tiles to show;  u32 bytes of the deflated part;  u32 bytes of the JPEG
//   for each move:              u16 x, y, width, height, and the y it goes to
//   for each tile in the JPEG:  u16 column, row
//   for each tile to keep, as it is before anything of this is done:  u16 column, row, where it is kept
//   for each kept tile to show:  u16 column, row, where it is kept
//   the deflated part, for each of the other tiles:  u16 column, row;  u8 x, y, width, height of what is new in it;  u16 how many colors
//                               are added to those of the tiles before;  u16 1: these are forgotten first, 256: there is
//                               nothing but the pixels themselves, u32.  The colors, u32; then for each pixel the number of its
//                               color, u8, filled up to a multiple of 4
//   the JPEG
#include <stdio.h>  // jpeglib.h needs it

#include <jpeglib.h>
#include <libdeflate.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csetjmp>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

namespace {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i64 = int64_t;

constexpr int kTile = 64;
constexpr int kLevel = 3;        // of deflate
constexpr int kFineQuality = 95;
constexpr int kSettled = 3;      // times that it is asked for better ones that a tile has to stay as it is before it is sent better
constexpr int kAcross = 16;      // tiles a row in a JPEG, when they are not a rectangle
constexpr int kKept = 2048;      // tiles that the browser keeps, 16 KB each: desktop.js has the same number
constexpr int kStays = 700;      // ms that a tile has to have been as it is, to be kept
constexpr int kFilm = 250;       // ms: what changes again so soon is a film, also where it has few colors
constexpr int kText = 24;        // colors that such a tile may have and still be sent as it is, when the line is slow
constexpr int kUsual = 75;       // the quality below which the line is slow
constexpr int kLittle = 512;     // pixels: where less is new, it is sent

struct Tile {
    int column, row;
};

struct Kept {
    int column, row, place;
};

struct Pictures {
    int width = 0, height = 0, columns = 0, rows = 0;
    std::vector<u32> shown;      // what the browser has, or would have without the loss of JPEG
    std::vector<u8> known;       // of each tile: whether it has it
    std::vector<u8> rough;       // and how long it has had it only roughly; 0: it has it well
    std::vector<i64> since;      // and since when it has been as it is, in ms
    std::unordered_map<u64, int> places;  // of what is kept, by its hash
    std::vector<u64> kept = std::vector<u64>(kKept);  // the hash of what is there; 0: nothing
    std::vector<i64> used = std::vector<i64>(kKept);  // and when it was used last
    std::vector<u8> plain, out;  // the part to be deflated; the message
    std::unique_ptr<libdeflate_compressor, decltype(&libdeflate_free_compressor)> packer{libdeflate_alloc_compressor(kLevel), libdeflate_free_compressor};

    u32* row(int y) { return shown.data() + size_t(y) * width; }
};

void put(std::vector<u8>& to, const void* data, size_t bytes) {
    auto* p = static_cast<const u8*>(data);
    to.insert(to.end(), p, p + bytes);
}
void put16(std::vector<u8>& to, std::initializer_list<int> values) {
    for (int v : values) {
        const u16 n = u16(v);
        put(to, &n, 2);
    }
}

// ---- what has moved ----

struct Move {
    int x, y, w, h, to;
};

u64 hash(const u32* p, int n) {
    u64 h = 0x9E3779B97F4A7C15;
    for (int i = 0; i + 1 < n; i += 2) {
        u64 v;
        memcpy(&v, p + i, 8);
        h = (h ^ v) * 0xD6E8FEB86659FD93;
        h ^= h >> 32;
    }
    return n & 1 ? (h ^ p[n - 1]) * 0xD6E8FEB86659FD93 : h;
}

// Only a guess, made in `shown` as the browser will make it: what is wrong with it is found when the tiles are compared.
void find_moves(Pictures& s, const u32* now, int x, int y, int w, int h, i64 time, std::vector<Move>& moves) {
    const int first = (x + kTile - 1) / kTile, last = (x + w) / kTile;  // whole columns
    if (first >= last || h < 2 * kTile) return;
    for (int r = y / kTile; r * kTile < y + h; ++r)
        for (int c = first; c < last; ++c)
            if (!s.known[size_t(r) * s.columns + c]) return;
    const int count = last - first;
    std::vector<u64> before(size_t(count) * h), after(before.size());
    std::vector<int> differ(size_t(count), 0);
    for (int c = 0; c < count; ++c)
        for (int i = 0; i < h; ++i) {
            const size_t at = size_t(c) * h + i;
            before[at] = hash(s.row(y + i) + (first + c) * kTile, kTile);
            after[at] = hash(now + size_t(i) * w + (first + c) * kTile - x, kTile);
            differ[c] += before[at] != after[at];
        }
    // Rows that are there once each say how far they went.
    std::unordered_map<int, int> votes;
    std::unordered_map<u64, int> where;
    for (int c = 0; c < count; ++c) {
        if (differ[c] < 16) continue;
        where.clear();
        for (int i = 0; i < h; ++i)
            if (auto [it, fresh] = where.try_emplace(before[size_t(c) * h + i], i); !fresh) it->second = -1;
        for (int i = 0; i < h; ++i) {
            const u64 v = after[size_t(c) * h + i];
            if (v == before[size_t(c) * h + i]) continue;
            if (auto it = where.find(v); it != where.end() && it->second >= 0) ++votes[i - it->second];
        }
    }
    int by = 0, most = 15;
    for (auto [d, n] : votes)
        if (d && n > most) by = d, most = n;
    if (!by) return;
    for (int c = 0; c < count; ++c) {
        const u64 *b = &before[size_t(c) * h], *a = &after[size_t(c) * h];
        // The stretch in which that is right for the most rows; one that is wrong counts against it.
        int best = 0, from = 0, to = 0;
        for (int i = std::max(0, by), sum = 0, start = i; i < std::min(h, h + by); ++i) {
            const bool right = a[i] == b[i - by], was = a[i] == b[i];
            sum += int(right) - int(was) - 2 * int(!right);
            if (sum <= 0) sum = 0, start = i + 1;
            else if (sum > best) best = sum, from = start, to = i + 1;
        }
        if (best < 16) continue;
        const Move m{(first + c) * kTile, y + from - by, kTile, to - from, y + from};
        if (!moves.empty() && moves.back().x + moves.back().w == m.x && moves.back().y == m.y && moves.back().h == m.h) moves.back().w += kTile;
        else moves.push_back(m);
    }
    for (const Move& m : moves) {
        for (int i = 0; i < m.h; ++i) {
            const int k = by > 0 ? m.h - 1 - i : i;
            memcpy(s.row(m.to + k) + m.x, s.row(m.y + k) + m.x, size_t(m.w) * 4);
        }
        // What was rough is so where it is now, too.
        for (int c = m.x / kTile; c < (m.x + m.w) / kTile; ++c) {
            bool any = false;
            for (int r = m.y / kTile; r <= (m.y + m.h - 1) / kTile; ++r) any |= s.rough[size_t(r) * s.columns + c] != 0;
            for (int r = m.to / kTile; r <= (m.to + m.h - 1) / kTile; ++r) {
                const size_t at = size_t(r) * s.columns + c;
                if (any) s.rough[at] = 1;
                s.since[at] = time;
            }
        }
    }
}

// ---- the tiles ----

// The box of what is new, in the tile whose corner is given; false when nothing is.
bool changed(Pictures& s, const Tile& t, const u32* now, int x, int y, int w, int h, int box[4]) {
    const int l = std::max(t.column * kTile, x), r = std::min({(t.column + 1) * kTile, x + w}), top = std::max(t.row * kTile, y), bottom = std::min((t.row + 1) * kTile, y + h);
    int a = r, b = l, first = -1, end = 0;
    for (int i = top; i < bottom; ++i) {
        const u32 *n = now + size_t(i - y) * w - x, *o = s.row(i);
        if (memcmp(n + l, o + l, size_t(r - l) * 4) == 0) continue;
        if (first < 0) first = i;
        end = i + 1;
        int p = l, q = r;
        while (n[p] == o[p]) ++p;
        while (n[q - 1] == o[q - 1]) --q;
        a = std::min(a, p), b = std::max(b, q);
    }
    box[0] = a, box[1] = first, box[2] = b, box[3] = end;
    return first >= 0;
}

// The colors that pixels are numbers of. It goes on from tile to tile, because the next one mostly has the same ones.
struct Palette {
    u32 colors[256];
    int count = 0;
    u16 table[1024] = {};  // where to look for a color: its number and one

    void clear() {
        count = 0;
        memset(table, 0, sizeof table);
    }
    // The numbers of this part of `shown`. False when there would be too many colors: then what was added has to be taken back.
    bool add(Pictures& s, const int box[4], u8* numbers) {
        u32 last = 0;
        int number = -1;
        for (int y = box[1]; y < box[3]; ++y) {
            const u32* p = s.row(y);
            for (int x = box[0]; x < box[2]; ++x) {
                if (number < 0 || p[x] != last) {
                    last = p[x];
                    u32 at = last * 0x9E3779B1u >> 22;
                    while (table[at] && colors[table[at] - 1] != last) at = (at + 1) & 1023;
                    if (!table[at]) {
                        if (count == 256) return false;
                        colors[count] = last;
                        table[at] = u16(++count);
                    }
                    number = table[at] - 1;
                }
                *numbers++ = u8(number);
            }
        }
        return true;
    }
};

bool see_through(Pictures& s, const int box[4]) {
    u32 all = 0;
    for (int y = box[1]; y < box[3]; ++y)
        for (int x = box[0]; x < box[2]; ++x) all |= s.row(y)[x];
    return all >> 24;
}

void head(Pictures& s, const Tile& t, const int box[4], int added, bool again) {
    put16(s.plain, {t.column, t.row});
    const u8 where[4] = {u8(box[0] - t.column * kTile), u8(box[1] - t.row * kTile), u8(box[2] - box[0]), u8(box[3] - box[1])};
    put(s.plain, where, 4);
    put16(s.plain, {added, again});
}
// With its colors' numbers; false when it has too many colors.
bool add_numbers(Pictures& s, Palette& colors, const Tile& t, const int box[4]) {
    u8 numbers[kTile * kTile];
    const Palette before = colors;
    bool again = false;
    if (!colors.add(s, box, numbers)) {
        colors.clear();
        again = true;
        if (!colors.add(s, box, numbers)) return colors = before, false;
    }
    const int had = again ? 0 : before.count;
    head(s, t, box, colors.count - had, again);
    put(s.plain, colors.colors + had, size_t(colors.count - had) * 4);
    put(s.plain, numbers, size_t(box[2] - box[0]) * (box[3] - box[1]));
    s.plain.resize((s.plain.size() + 3) & ~size_t{3});
    return true;
}
void add_pixels(Pictures& s, const Tile& t, const int box[4]) {
    head(s, t, box, 0, false);
    s.plain[s.plain.size() - 1] = 1;  // 256: the pixels
    for (int y = box[1]; y < box[3]; ++y) put(s.plain, s.row(y) + box[0], size_t(box[2] - box[0]) * 4);
}

i64 now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

u64 hash_tile(Pictures& s, const Tile& t) {
    const int x = t.column * kTile, y = t.row * kTile, w = std::min(kTile, s.width - x), h = std::min(kTile, s.height - y);
    u64 all = u64(w) << 32 | u32(h);
    for (int i = 0; i < h; ++i) all = (all ^ hash(s.row(y + i) + x, w)) * 0xD6E8FEB86659FD93, all ^= all >> 29;
    return all ? all : 1;
}

// Tiles that are about to change, and are worth keeping. What is kept was all there before anything of this picture is.
void keep(Pictures& s, const u32* now, int x, int y, int w, int h, i64 time, std::vector<Kept>& keeps) {
    std::vector<int> oldest;
    for (int r = y / kTile; r * kTile < y + h; ++r)
        for (int c = x / kTile; c * kTile < x + w; ++c) {
            const size_t at = size_t(r) * s.columns + c;
            int box[4];
            if (!s.known[at] || s.rough[at] || time - s.since[at] < kStays || !changed(s, {c, r}, now, x, y, w, h, box)) continue;
            if ((box[2] - box[0]) * (box[3] - box[1]) < kLittle) continue;
            const u64 id = hash_tile(s, {c, r});
            if (auto it = s.places.find(id); it != s.places.end()) {
                s.used[it->second] = time;
                continue;
            }
            if (oldest.empty()) {  // the ones to go next, from the back
                for (int i = 0; i < kKept; ++i)
                    if (s.used[i] != time) oldest.push_back(i);
                if (oldest.empty()) return;
                std::sort(oldest.begin(), oldest.end(), [&](int a, int b) { return s.used[a] > s.used[b]; });
            }
            const int place = oldest.back();
            oldest.pop_back();
            if (s.used[place] == time) continue;
            if (s.kept[place]) s.places.erase(s.kept[place]);
            s.kept[place] = id, s.used[place] = time, s.places[id] = place;
            keeps.push_back({c, r, place});
        }
}

struct Failure {
    jpeg_error_mgr base;
    jmp_buf back;
};

// How many tiles a row the JPEG has: as they are on the screen when they are a rectangle, so that nothing strange is next to one.
int across_of(const std::vector<Tile>& tiles) {
    const int wide = tiles.back().column - tiles.front().column + 1, high = tiles.back().row - tiles.front().row + 1;
    if (wide > 0 && size_t(wide) * high == tiles.size() &&
        std::all_of(tiles.begin(), tiles.end(), [&](const Tile& t) { return t.column >= tiles.front().column && t.column <= tiles.back().column; })) return wide;
    return std::min<int>(kAcross, int(tiles.size()));
}

// All of these tiles as one picture. Where a tile ends at the screen's edge its last pixels are repeated. False: it was not possible.
bool photograph(Pictures& s, const std::vector<Tile>& tiles, int quality, u8** data, unsigned long* bytes) {
    const int across = across_of(tiles), down = (int(tiles.size()) + across - 1) / across;
    const int shrunk = quality > 100 ? 2 : 1;  // so many pixels across and down are one
    quality -= shrunk > 1 ? 100 : 0;
    const bool fine = quality >= kFineQuality;
    std::vector<u32> line(size_t(across) * kTile), other(shrunk > 1 ? line.size() : 0);
    jpeg_compress_struct j;
    Failure failure;
    j.err = jpeg_std_error(&failure.base);
    failure.base.error_exit = [](j_common_ptr c) { longjmp(reinterpret_cast<Failure*>(c->err)->back, 1); };
    if (setjmp(failure.back)) {
        jpeg_destroy_compress(&j);
        return false;
    }
    jpeg_create_compress(&j);
    jpeg_mem_dest(&j, data, bytes);
    j.image_width = JDIMENSION(across * kTile / shrunk);
    j.image_height = JDIMENSION(down * kTile / shrunk);
    j.input_components = 4;
    j.in_color_space = JCS_EXT_BGRX;
    jpeg_set_defaults(&j);
    jpeg_set_quality(&j, quality, TRUE);
    if (fine) j.comp_info[0].h_samp_factor = j.comp_info[0].v_samp_factor = 1;
    j.dct_method = JDCT_IFAST;
    if (fine) j.dct_method = JDCT_ISLOW;
    jpeg_start_compress(&j, TRUE);
    auto fill = [&](int y, std::vector<u32>& line) {
        const int first = y / kTile * across;
        for (int i = 0; i < across; ++i) {
            u32* to = &line[size_t(i) * kTile];
            if (size_t(first + i) >= tiles.size()) {
                std::fill(to, to + kTile, 0);
                continue;
            }
            const Tile& t = tiles[size_t(first + i)];
            const u32* from = s.row(std::min(s.height - 1, t.row * kTile + y % kTile)) + t.column * kTile;
            const int there = std::min(kTile, s.width - t.column * kTile);
            memcpy(to, from, size_t(there) * 4);
            std::fill(to + there, to + kTile, from[there - 1]);
        }
    };
    while (j.next_scanline < j.image_height) {
        fill(int(j.next_scanline) * shrunk, line);
        if (shrunk > 1) {
            fill(int(j.next_scanline) * shrunk + 1, other);
            for (size_t i = 0; i < line.size(); i += 2) {
                u32 one = 0;
                for (int bits = 0; bits < 24; bits += 8) {
                    const auto of = [&](u32 p) { return p >> bits & 255; };
                    one |= (of(line[i]) + of(line[i + 1]) + of(other[i]) + of(other[i + 1]) + 2) / 4 << bits;
                }
                line[i / 2] = one;
            }
        }
        auto* one = reinterpret_cast<JSAMPROW>(line.data());
        jpeg_write_scanlines(&j, &one, 1);
    }
    jpeg_finish_compress(&j);
    jpeg_destroy_compress(&j);
    return true;
}

// Puts the message together out of the moves, s.plain and these.
bool finish(Pictures& s, const std::vector<Move>& moves, const std::vector<Tile>& photos, int quality, const std::vector<Kept>& keeps = {},
            const std::vector<Kept>& shows = {}) {
    u8* jpeg = nullptr;
    unsigned long jpeg_bytes = 0;
    if (!photos.empty() && !photograph(s, photos, quality, &jpeg, &jpeg_bytes)) return free(jpeg), false;
    s.out.clear();
    put16(s.out, {65535, int(moves.size()), 1 + int(keeps.size()), int(photos.size()), photos.empty() ? 0 : across_of(photos), int(shows.size())});
    const size_t lengths = s.out.size();
    s.out.resize(lengths + 8);
    for (const Move& m : moves) put16(s.out, {m.x, m.y, m.w, m.h, m.to});
    for (const Tile& t : photos) put16(s.out, {t.column, t.row});
    for (const auto* all : {&keeps, &shows})
        for (const Kept& k : *all) put16(s.out, {k.column, k.row, k.place});
    const size_t at = s.out.size(), most = s.plain.empty() ? 0 : libdeflate_zlib_compress_bound(s.packer.get(), s.plain.size());
    s.out.resize(at + most);
    const u32 packed = most ? u32(libdeflate_zlib_compress(s.packer.get(), s.plain.data(), s.plain.size(), s.out.data() + at, most)) : 0;
    s.out.resize(at + packed);
    const u32 both[2] = {packed, u32(jpeg_bytes)};
    memcpy(&s.out[lengths], both, 8);
    put(s.out, jpeg, jpeg_bytes);
    free(jpeg);
    return !most || packed;
}

// A part of the desktop is new: w x h pixels at (x, y) of a screen of that size. The message is empty when all of
// it is there already. False: it failed. quality: of photographs, or 0.
bool picture(Pictures& s, const u32* now, int x, int y, int w, int h, int width, int height, int quality) {
    s.out.clear();
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > width || y + h > height || width > 65535 || height > 65535) return false;
    if (s.width != width || s.height != height) {
        s.width = width, s.height = height;
        s.columns = (width + kTile - 1) / kTile, s.rows = (height + kTile - 1) / kTile;
        s.shown.assign(size_t(width) * height, 0);
        s.known.assign(size_t(s.columns) * s.rows, 0);
        s.rough.assign(s.known.size(), 0);
        s.since.assign(s.known.size(), 0);
    }
    std::vector<Move> moves;
    std::vector<Tile> photos;
    Palette colors;
    std::vector<Kept> keeps, shows;
    const i64 time = now_ms();
    s.plain.clear();
    keep(s, now, x, y, w, h, time, keeps);
    find_moves(s, now, x, y, w, h, time, moves);
    for (int r = y / kTile; r * kTile < y + h; ++r)
        for (int c = x / kTile; c * kTile < x + w; ++c) {
            const Tile t{c, r};
            const size_t at = size_t(r) * s.columns + c;
            const int l = c * kTile, top = r * kTile, right = std::min(l + kTile, width), bottom = std::min(top + kTile, height);
            int box[4];
            const bool news = changed(s, t, now, x, y, w, h, box);
            if (news)
                for (int i = box[1]; i < box[3]; ++i) memcpy(s.row(i) + box[0], now + size_t(i - y) * w + box[0] - x, size_t(box[2] - box[0]) * 4);
            const int all[4] = {l, top, right, bottom};
            if (!s.known[at]) {
                // Never seen: all of it, as far as we were told.
                const bool whole = x <= l && y <= top && x + w >= right && y + h >= bottom;
                box[0] = std::max(l, x), box[1] = std::max(top, y), box[2] = std::min(right, x + w), box[3] = std::min(bottom, y + h);
                s.known[at] = whole;
            } else if (!news) {
                continue;
            }
            bool film = false;
            if (s.known[at] && (box[2] - box[0]) * (box[3] - box[1]) >= kLittle) {
                film = quality && (quality < kUsual || quality > 100) && time - s.since[at] < kFilm;
                s.since[at] = time;
                if (auto it = s.places.find(hash_tile(s, t)); it != s.places.end()) {
                    s.used[it->second] = time;
                    s.rough[at] = 0;
                    shows.push_back({c, r, it->second});
                    continue;
                }
            }
            if (film && !see_through(s, all)) {
                u8 numbers[kTile * kTile];
                Palette own;
                if (!own.add(s, box, numbers) || own.count > kText) {
                    photos.push_back(t);
                    s.rough[at] = 1;
                    continue;
                }
            }
            if (!add_numbers(s, colors, t, box)) {
                if (quality && s.known[at] && !see_through(s, all)) {
                    photos.push_back(t);
                    s.rough[at] = 1;
                    continue;
                }
                add_pixels(s, t, box);
            }
            if (box[0] == l && box[1] == top && box[2] == right && box[3] == bottom) s.rough[at] = 0;
        }
    if (moves.empty() && photos.empty() && s.plain.empty() && shows.empty()) return true;
    return finish(s, moves, photos, quality, keeps, shows);
}

// Nothing is going on: sends some of what is only roughly there again, at most that many tiles. `left` says
// whether it is worth asking again, also when there is nothing yet.
bool refine(Pictures& s, int most, bool& left) {
    s.out.clear();
    std::vector<Tile> photos;
    left = false;
    for (int r = 0; r < s.rows; ++r)
        for (int c = 0; c < s.columns; ++c) {
            u8& age = s.rough[size_t(r) * s.columns + c];
            if (!age) continue;
            if (age <= kSettled) ++age, left = true;
            else if (int(photos.size()) == most) left = true;
            else photos.push_back({c, r}), age = 0;
        }
    s.plain.clear();
    if (photos.empty()) return true;
    return finish(s, {}, photos, kFineQuality);
}

bool all(ssize_t (*go)(int, void*, size_t), int fd, void* data, size_t bytes) {
    for (auto* p = static_cast<char*>(data); bytes;) {
        const ssize_t n = go(fd, p, bytes);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n, bytes -= size_t(n);
    }
    return true;
}
ssize_t give(int fd, void* data, size_t bytes) { return write(fd, data, bytes); }

}  // namespace

int main(int argc, char** argv) {
    Pictures s;
    if (argc != 2 || !s.packer) return 1;
    const int memory = atoi(argv[1]);
    const u32* pixels = nullptr;
    size_t size = 0;
    for (int ask[8]; all(read, 0, ask, sizeof ask);) {
        if (ask[0] == 3) {
            // Nor what it was to keep: the last message may not have been sent, or came when the canvas was empty already.
            std::fill(s.known.begin(), s.known.end(), u8(0));
            std::fill(s.kept.begin(), s.kept.end(), u64(0));
            std::fill(s.used.begin(), s.used.end(), i64(0));
            s.places.clear();
            continue;
        }
        bool left = false;
        if (ask[0] == 1) {
            const size_t needs = size_t(std::max(0, ask[3])) * size_t(std::max(0, ask[4])) * 4;
            if (needs > size) {  // the gateway has made it larger
                struct stat now;
                if (pixels) munmap(const_cast<u32*>(pixels), size);
                if (fstat(memory, &now) != 0 || size_t(now.st_size) < needs) return 1;
                void* p = mmap(nullptr, size = size_t(now.st_size), PROT_READ, MAP_SHARED, memory, 0);
                if (p == MAP_FAILED) return 1;
                pixels = static_cast<const u32*>(p);
            }
            if (!picture(s, pixels, ask[1], ask[2], ask[3], ask[4], ask[5], ask[6], ask[7])) return 1;
        } else if (!refine(s, ask[1], left)) {
            return 1;
        }
        u32 answer[2] = {u32(s.out.size()), left};
        if (!all(give, 1, answer, sizeof answer) || !all(give, 1, s.out.data(), s.out.size())) return 1;
    }
}
