// The session host. It has no Windows code of its own: it composes the windows' surfaces
// into the frame buffer, feeds input in, and cleans up after processes that died.
//
// With a socket (--session NAME) it serves one display at a time over an abstract Unix
// stream socket, to the same user only. Everything is lines of text:
//
//   to the display:   f <width> <height> <stride> <header>   first, with the frame's descriptor
//                     d <x> <y> <width> <height>             this part of the frame is new
//                     i <x> <y> <width> <height>             where the caret is; zeros: none
//                     c <x> <y> <buttons>                    the pointer, where it is now
//                     K <left> <top> <right> <bottom>        where a mouse can go: a program may keep it in
//                     R <0|1>                                whether a program holds the mouse: "R" lines then say how far it goes
//                     n <count>                              visible top-level windows
//                     p <text>                               the clipboard's text (\n, \\ escaped)
//                     a 1                                    a program records: the microphone is needed
//                     y <0|1>                                whether a program needs the screen to stay on
//                     s <verb> <path or address>             Android is to open or share a file
//                     x <restart>                            the session has ended
//   from it:          input lines (input.cpp), and
//                     r<TAB>program<TAB>argument...          starts a program
//
// Without one, input comes from the file or FIFO POCKETNT_INPUT, and the frame is also
// written to the BMP file POCKETNT_SCREEN when it has changed.
#include "host.hpp"

#include "blend.hpp"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "../../../driver/common/sound.hpp"
#include "../boot.hpp"
#include "../fs.hpp"
#include "../hostinfo.hpp"
#include "../ke.hpp"
#include "../log.hpp"
#include "../oldlinux.hpp"
#include "../nls.hpp"
#include "../nt/power.hpp"
#include "commands.hpp"
#include "draw.hpp"
#include "window.hpp"

namespace pn::win32k {

Display& display() { return shared_state<Display>(SLOT_DISPLAY); }

namespace {

struct FrameHeader {
    u32 magic, width, height, stride;
    std::atomic<u64> frames;
    u32 lifted;  // the number of the Lift that is not in this picture, 0 for none
};

u8* g_frame = nullptr;  // the screen's
i32 g_w = 0, g_h = 0;
std::mutex g_held_mu;
std::string g_held_clip;  // from outside, before there is a desktop to put it on
std::vector<std::string> g_args;

// What is being composed: the screen, a view of one window, or a window that is dragged, by itself.
struct Target {
    u32* pixels = nullptr;
    i32 w = 0, h = 0;
    u64 view = 0;
    i32 x = 0, y = 0;  // where on the screen its corner is
} g_to;
// Pixel x of the screen in this row is row(y)[x].
u32* row(i32 y) { return g_to.pixels + (ptrdiff_t{y} - g_to.y) * g_to.w - g_to.x; }

// While this exists the screen's frame, or that of a view, is being drawn. A display that locks the frame's first byte too, shared, to copy the
// picture never has half of one. One that does not let go of it is not waited for: the desktop goes on.
struct Drawing {
    explicit Drawing(int frame = kFrameFd) : frame(frame) {
        for (int tries = 0; !lock(F_WRLCK) && tries < 100; ++tries) ::usleep(500);
    }
    ~Drawing() { lock(F_UNLCK); }
    Drawing(const Drawing&) = delete;
    const int frame;
    bool lock(short type) const {
        flock l{};
        l.l_type = type;
        l.l_whence = SEEK_SET;
        l.l_len = 1;
        return ::fcntl(frame, F_SETLK, &l) == 0;
    }
};

// Whether the Windows side has set the desktop up.
bool ready() { return session_has(SLOT_SHARED) && session_has(SLOT_WINDOWS) && session_has(SLOT_QUEUES); }

std::string numbers(char what, std::initializer_list<i32> v) {
    std::string s(1, what);
    for (i32 n : v) s += " " + std::to_string(n);
    return s;
}

// ---- who shows it -------------------------------------------------------------------------
//
// The display connects once for the desktop, and once more for each window it shows alone. It says
// what it is first:
//   z <width> <height> [<dpi>]  the desktop, and how many pixels an inch has there; 0 0 when nobody sees it at the moment
//   v <hwnd> <width> <height>   a view of this window; 0 0 when nobody sees it, and it keeps its size
// and again when it has another size. Then it may send what input.cpp describes, and
//   r<TAB>program<TAB>argument...   starts a program
//   f                               the input comes from here now
//   o <hwnd>                        asks for a window's icon
//   O <hwnd> <width> <height>       asks for a picture of a window by itself, no larger than that
//   x <hwnd>                        asks a window to close
//   H <n>                           it shows so many pictures a second: programs then draw as many, from 60 to 120
//   U <what> <number>               something for the shell to do (shell/taskbar.cpp: command)
//   S                               asks for what programs play
//   L                               can show a window that is dragged by itself
//   W                               wants to know where the windows are
//   C                               wants what programs draw as commands, too; again when it has missed some
// It is told, by lines too:
//   f <width> <height> <bytes a row> <offset>   the picture, with its shared memory
//   d <x> <y> <width> <height>                  a part of it changed (Drawing has how to copy it whole)
//   i <x> <y> <w> <h> <x> <y> <w> <h>           the caret, and the window it is in
//   g <1|2> <x> <y>             what a finger that moves does there: 1 scroll, 2 drag
//   q <shape>                   the pointer (IDC_*), 0 for none
//   c <x> <y> <buttons>         where the pointer is, in screen pixels; buttons: 1 left, 2 right, 4 middle
//   e | m                       a view's window is gone | was minimized
//   S <rate> <frames> <count> <ring>   what programs play, with its shared memory: at `count` how many frames there have
//                               ever been (64 bits), at `ring` the last of them, two 16-bit samples each. Not on a phone.
//   C <bytes>                   what programs draw as commands, with its shared memory: how many words there have ever been (64 bits), and at
//                               kDrawnAt the last of them, in a ring of so many bytes (commands.hpp). Under the lock of the frame, all that are
//                               there are in the picture. They are hints: what of the picture they do not explain has to be looked for.
// and, for the desktop:
//   l <hwnd> <1 if minimized><TAB>program<TAB>title   a window, new or changed;  - <hwnd>   it is gone
//   w <hwnd>                    the window in front, 0 for none;  u <hwnd>   the same, but it has a view
//   o <hwnd> <size> <hex>       an icon, BGRA
//   O <hwnd> <w> <h> <hex>      the picture of a window, the fourth byte as in the desktop's; 0 0 when there is none
//   h 1                         the shell is there, with its taskbar
//   k <gpu> <surface> <picture> <serial> <w> <h>, and l t r b of each part that is new: a picture the browser's GPU has drawn;  w 0: gone
//   b <1 if a d follows that belongs to it>, and add_layers' numbers: where these are to be seen, all of them; a view is told its own
//   L <number> <w> <h> <bytes a row> <offset>   for a display that sent L: a window is being dragged, and this is its own
//                               picture, with its shared memory (Lift). The desktop's is without it from the next d on: the
//                               frame's header says which are. D <x> <y> <w> <h>: a part of it is new.  B: as b, in it
//   M <number> <x> <y> <1 if it follows the pointer> <x> <y> <top> <bottom>, and l t r b of each window in front: where its
//                               picture is; where it is from the pointer, and how far up and down it goes.  M 0: it is back
//   W <1 if a d follows that belongs to it> <how far down a window can be dragged> <n>, and <id> <l> <t> <r> <b> of n buttons on
//                               the taskbar, each for a window; then for each window that is seen, from the front to the back: <id> <l> <t> <r> <b> <its shadow's width> <1 mixed with what is behind it | 2 cannot be clicked | 4 always in front | 8 its program scrolls with the finger by itself>
//                               <how many of b's pictures are in it> <n>, and l t r b, from its corner, of n places to drag it by.
//                               Not told while a window is apart (L)
//   n <windows>, p <text>, a 1 (a program records), y <0|1> (the screen has to stay on), s <verb> <path> (`programs`, `wallpaper`, `icon`: what pntshell.exe has written when it was started with `list`, `wallpaper` or `icon`; `shell`: what is pinned and in the notification area; `menu`: Start), x <1 to start again>

constexpr u64 kDrawnAt = 4096, kDrawnWords = 1 << 18;  // the ring of commands

struct Client {
    int fd = -1;
    bool known = false, gone = false, fresh = false;
    u64 view = 0;
    i32 w = 0, h = 0;  // what it asks for
    u32 dpi = 0;       // 0: it did not say
    bool hidden = false;
    bool listens = false;    // asked for the sound
    bool lifts = false;      // asked for windows that are dragged
    bool plans = false;      // asked for where the windows are
    bool draws = false, draws_anew = false;  // asked for commands; and has not been answered
    std::string passed;      // where the mouse went last over a view that was not in front: only its reader uses this
    std::vector<std::string> icons;     // asked for
    std::vector<std::string> pictures;  // of windows, too
    // Only the composing thread uses these.
    int memory = -1;
    u8* frame = nullptr;
    i32 frame_w = 0, frame_h = 0;
    u8* drawn_ring = nullptr;        // the commands it is told
    std::map<u32, u64> letters;      // the glyphs among them: where
    Rect caret, caret_in;
    DrawnCaret drawn;
    std::string layers;  // of a view: where the browser shows what its GPU has drawn, as last told
    bool closed = false, minimized = false;
    i32 touch_x = -1, touch_y = -1;
    u32 touch = 0, shape = 1;
    i32 seen_x = -1, seen_y = -1;  // the pointer, as last told: where it is and which buttons are down
    u32 seen_buttons = ~0u;
    Rect clip;             // where the mouse can go, as last told
    bool held = false;     // a program holds the mouse, as last told
    ~Client() {
        if (frame) munmap(frame, kFrameHeader + size_t(frame_w) * frame_h * 4);
        if (drawn_ring) munmap(drawn_ring, kDrawnAt + kDrawnWords * 4);
        if (memory >= 0) ::close(memory);
        if (fd >= 0) ::close(fd);
    }
};
std::mutex g_clients_mu;
std::vector<std::shared_ptr<Client>> g_clients;

std::vector<std::shared_ptr<Client>> clients() {
    std::lock_guard lk(g_clients_mu);
    std::erase_if(g_clients, [](auto& c) { return c->gone; });
    return g_clients;
}

// Only the composing thread writes to the display.
void say(Client& c, const std::string& line) {
    if (c.gone) return;
    std::string s = line + "\n";
    for (size_t at = 0; at < s.size();) {
        ssize_t n = ::send(c.fd, s.data() + at, s.size() - at, MSG_NOSIGNAL);
        if (n <= 0) {
            ::shutdown(c.fd, SHUT_RDWR);
            return;
        }
        at += static_cast<size_t>(n);
    }
}

void say(const std::string& line) {
    for (auto& c : clients())
        if (c->known && !c->view) say(*c, line);
}

// ---- composing ----------------------------------------------------------------------------

// The fourth byte of the picture says how much is seen of what the browser has behind it (Layer): 0 nothing, 255 all.
constexpr u32 kSeeThrough = 0xFF000000;
void copy_pixels(u32* __restrict to, const u32* __restrict from, i32 n) {
    for (i32 i = 0; i < n; ++i) to[i] = from[i] & 0xFFFFFF;
}

u32 mix(u32 s, u32 d, u32 a) {
    // Two channels at a time, each with 16 bits for itself; divided by 255 so that none spills into another.
    auto two = [&](u32 x, u32 y) {
        const u32 v = x * a + y * (255 - a) + 0x800080;
        return (v + (v >> 8 & 0xFF00FF)) >> 8 & 0xFF00FF;
    };
    return two(s & 0xFF00FF, d & 0xFF00FF) | two(s >> 8 & 0xFF, d >> 8 & 0xFF00FF) << 8;
}

void copy_window(Window* w, const Rect& r0) {
    const Rect wr = w->rect();
    Rect r = intersect(r0, Rect{wr.left, wr.top, wr.left + w->surf_w, wr.top + w->surf_h});
    for (i32 y = r.top; y < r.bottom; ++y)
        copy_pixels(row(y) + r.left, w->surf + size_t(y - wr.top) * w->surf_w + (r.left - wr.left), r.width());
}

// Where a window's frame extends into its client area it is behind what the program drew, whose
// colours are multiplied by alpha.
void show_glass(Window* w, const Rect& r0) {
    const Rect wr = w->rect();
    for (const Rect& s : glass_region(w)) {
        Rect r = intersect(intersect(r0, s), Rect{wr.left, wr.top, wr.left + w->surf_w, wr.top + w->surf_h});
        if (r.empty()) continue;
        Painter p(g_to.pixels, g_to.w, g_to.h, offset(r, -g_to.x, -g_to.y));
        p.d.top_x = g_to.x;
        p.d.top_y = g_to.y;
        draw_glass(p, w);
        r = intersect(r, w->client());
        for (i32 y = r.top; y < r.bottom; ++y) {
            const u32* from = w->surf + size_t(y - wr.top) * w->surf_w - wr.left;
            u32* to = row(y);
            for (i32 x = r.left; x < r.right; ++x) {
                u32 f = from[x], back = mix(0, to[x], f >> 24), out = 0;
                for (int sh : {16, 8, 0}) out |= std::min<u32>(255, (f >> sh & 0xFF) + (back >> sh & 0xFF)) << sh;
                to[x] = out;
            }
        }
    }
}

// A window without a bitmap of its own (WS_EX_NOREDIRECTIONBITMAP) shows what is behind it where its
// children have drawn nothing: the desktop's icons are such a layer. A frame with a caption is DWM's, and never like that.
bool see_through(Window* w) { return (w->exstyle() & 0x200000) && !w->overlays && (w->style() & WS_CAPTION) != WS_CAPTION; }

// The same where a tree of visuals is all there is to see: docks, tips and the like have round corners and glass. One with a
// caption would have a backdrop by DWM (Mica) under its visuals, and has its surface instead.
bool visuals_alone(Window* w) { return (w->exstyle() & 0x200000) && w->overlays && (w->style() & WS_CAPTION) != WS_CAPTION; }

void blend_window(Window* w, const Rect& r0) {
    const Rect wr = w->rect();
    Rect r = intersect(r0, Rect{wr.left, wr.top, wr.left + w->surf_w, wr.top + w->surf_h});
    if (r.empty()) return;
    const bool colorkey = (w->layered & 1) != 0;
    const bool premul = (w->layered & 4) || see_through(w);
    const u32 alpha = w->alpha;
    for (i32 y = r.top; y < r.bottom; ++y) {
        const u32* from = w->surf + size_t(y - wr.top) * w->surf_w - wr.left;
        u32* to = row(y);
        i32 x = r.left;
        if (!colorkey && !premul && alpha == 255) {
            copy_pixels(to + x, from + x, r.right - x);
            continue;
        }
#if defined(__ARM_NEON)
        if (!colorkey && premul) {
            // 8 pixels/iter saturating premultiplied blend with constant window alpha.
            const uint8x8_t v_alpha = vdup_n_u8(uint8_t(alpha));
            const uint8x8_t v_255 = vdup_n_u8(255);
            const uint16x8_t v_128 = vdupq_n_u16(128);
            for (; x + 8 <= r.right; x += 8) {
                uint8x8x4_t s = vld4_u8(reinterpret_cast<const uint8_t*>(from + x));  // B, G, R, A
                uint8x8x4_t d = vld4_u8(reinterpret_cast<const uint8_t*>(to + x));
                uint16x8_t a16 = vmull_u8(s.val[3], v_alpha);
                a16 = vaddq_u16(a16, v_128);
                a16 = vaddq_u16(a16, vshrq_n_u16(a16, 8));
                uint8x8_t inv = vsub_u8(v_255, vshrn_n_u16(a16, 8));
                for (int c = 0; c < 3; ++c) {
                    uint16x8_t sum = vqaddq_u16(vmull_u8(s.val[c], v_alpha), vmull_u8(d.val[c], inv));
                    sum = vqaddq_u16(sum, v_128);
                    sum = vqaddq_u16(sum, vshrq_n_u16(sum, 8));
                    d.val[c] = vqshrn_n_u16(sum, 8);
                }
                d.val[3] = vdup_n_u8(0);
                vst4_u8(reinterpret_cast<uint8_t*>(to + x), d);
            }
        }
#endif
        for (; x < r.right; ++x) {
            u32 s = from[x];
            if (colorkey && (s & 0xFFFFFF) == w->colorkey) continue;
            if (premul) {  // premultiplied, with a constant on top
                u32 a = (s >> 24) * alpha / 255, d = to[x];
                auto ch = [&](int sh) { return std::min<u32>(255, (s >> sh & 0xFF) * alpha / 255 + (d >> sh & 0xFF) * (255 - a) / 255) << sh; };
                to[x] = ch(16) | ch(8) | ch(0) | (d >> 24) * (255 - a) / 255 << 24;
            } else {
                to[x] = alpha == 255 ? s & 0xFFFFFF : mix(s, to[x], alpha);
            }
        }
    }
}

// What DirectComposition shows on top of a window and the windows in it.
void lay_over(Window* w, const Rect& r0) {
    Rect r = intersect(r0, w->client());
    if (r.empty() || !w->visible()) return;
    const Rect at = w->client();
    if (w->over)
        for (i32 y = r.top; y < std::min(r.bottom, at.top + w->over_h); ++y) {
            const u32* from = w->over + size_t(y - at.top) * w->over_w + (r.left - at.left);
            u32* to = row(y) + r.left;
            for (i32 x = 0, n = std::min(r.right, at.left + w->over_w) - r.left; x < n; ++x) {
                const u32 s = from[x];
                to[x] = s == kHole ? kSeeThrough : over_one(s, to[x]) - (s & 0xFF000000);
            }
        }
    std::vector<Window*> kids;
    for (Window* k = w->first_child(); k; k = k->next()) kids.push_back(k);
    for (size_t i = kids.size(); i-- > 0;) lay_over(kids[i], r);
}

void opaque_window(Window* w, const Rect& r) {
    copy_window(w, r);
    show_glass(w, r);
    if (w->overlays) lay_over(w, r);
}

// Beside a maximized window: each row goes on in the colour that the window ends with.
void extend(Window* w, const Rect& r, int side) {
    const Rect work = work_area(), c = w->client();
    const i32 from = side ? std::min(work.right, c.right) - 1 : std::max(work.left, c.left);
    if (from < 0 || from >= g_to.w || c.empty()) return;
    // Another window may cover the column: what is there comes back.
    std::vector<u32> kept(size_t(r.height()));
    for (i32 y = r.top; y < r.bottom; ++y) kept[size_t(y - r.top)] = row(y)[from];
    opaque_window(w, Rect{from, r.top, from + 1, r.bottom});
    for (i32 y = r.top; y < r.bottom; ++y) {
        u32* to = row(y);
        std::fill(to + r.left, to + r.right, to[from]);
        to[from] = kept[size_t(y - r.top)];
    }
}

// The shadow of a window, on what is behind it in those places. It is a little lower than the window.
void draw_shadow(Window* w, const Rects& where) {
    const i32 low = dp(4), soft = dp(kShadow) - low;
    const Rect s = offset(seen_rect(w), 0, low);
    const u32 deep = w->nc_active ? 120 : 60;
    // From 0 to 256 across an edge, d being how far inside it a pixel is.
    auto edge = [&](i32 d) {
        const i32 t = std::clamp((d + soft) * 256 / (2 * soft), 0, 256);
        return static_cast<u32>(t * t / 256 * (768 - 2 * t) / 256);
    };
    std::vector<u32> across;
    for (const Rect& r : where) {
        across.clear();
        for (i32 x = r.left; x < r.right; ++x) across.push_back(edge(x - s.left) * edge(s.right - 1 - x) / 256);
        for (i32 y = r.top; y < r.bottom; ++y) {
            const u32 down = edge(y - s.top) * edge(s.bottom - 1 - y) / 256 * deep;
            u32* to = row(y);
            for (i32 x = r.left; x < r.right; ++x)
                if (const u32 a = across[static_cast<size_t>(x - r.left)] * down >> 16) to[x] = mix(0, to[x], a);
        }
    }
}

// A window that is dragged, when the display can hold it apart (L): the desktop's picture is without it then, and it has one
// of its own, with its shadow. While it moves only its place is told, and the display knows better than we do where the pointer is.
struct Lift {
    u32 number = 0;     // of this one; 0 when there is none
    u64 hwnd = 0;
    int memory = -1;
    u32* pixels = nullptr;
    i32 w = 0, h = 0;
    i32 dx = 0, dy = 0;  // its picture's corner from the window's
    std::vector<u32> fresh;
    std::string place, holes;  // as the display knows them

    void end() {
        if (pixels) munmap(pixels, size_t(w) * h * 4);
        if (memory >= 0) ::close(memory);
        *this = Lift{};
    }
} g_lift;
u32 g_lifts = 0;  // how many there have been

// With its shadow, where it is now.
Rect lift_rect(Window* w) {
    const Rect s = seen_rect(w);
    const i32 n = casts_shadow(w) ? dp(kShadow) : 0;
    return Rect{s.left - n, s.top - n, s.right + n, s.bottom + n};
}

// Whether a window can be shown by itself. One that is mixed with what is behind it cannot.
bool can_lift(Window* w) {
    return w->top_level() && w->visible() && w->surf && !w->destroying && !w->layered && !see_through(w) && !visuals_alone(w) && !view_of(w) &&
           w->surf_w == w->rect().width() && w->surf_h == w->rect().height();
}
// The window that is being dragged, if it can.
Window* to_lift() {
    Window* w = ready() && display().moving ? window(display().moving) : nullptr;
    return w && can_lift(w) ? w : nullptr;
}

bool begin_lift(Window* w) {
    const Rect r = lift_rect(w);
    g_lift.end();
    const size_t size = size_t(r.width()) * r.height() * 4;
    const int fd = static_cast<int>(syscall(SYS_memfd_create, "pocketnt-lift", 1 /*MFD_CLOEXEC*/));
    if (fd < 0) return false;
    g_lift.memory = fd;
    void* p = ftruncate(fd, static_cast<off_t>(size)) == 0 ? mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    if (p == MAP_FAILED) {
        g_lift.end();
        return false;
    }
    g_lift.pixels = static_cast<u32*>(p);
    g_lift.w = r.width();
    g_lift.h = r.height();
    g_lift.dx = r.left - w->rect().left;
    g_lift.dy = r.top - w->rect().top;
    g_lift.hwnd = w->hwnd;
    g_lift.number = ++g_lifts ? g_lifts : ++g_lifts;
    return true;
}

// The window by itself, where it is now, into g_to.
void compose_alone(Window* w) {
    Rects mine{seen_rect(w)};
    if (w->has_shape) mine = intersect_all(mine, shifted(Rects(w->shape.begin(), w->shape.end()), w->rect().left, w->rect().top));
    for (const Rect& r : mine) opaque_window(w, r);
}

// A picture of cx * cy pixels, no larger than w * h, in its proportions; w and h become its size.
template <typename Pixels>
void shrink(const u32* from, i32 cx, i32 cy, i32& w, i32& h, Pixels& to) {
    if (cx <= w && cy <= h) w = cx, h = cy;
    else if (i64{cx} * h > i64{cy} * w) h = std::max<i32>(1, static_cast<i32>(i64{cy} * w / cx));
    else w = std::max<i32>(1, static_cast<i32>(i64{cx} * h / cy));
    to.resize(size_t(w) * h);
    for (i32 y = 0; y < h; ++y) {
        const i32 top = static_cast<i32>(i64{y} * cy / h), bottom = std::max(top + 1, static_cast<i32>(i64{y + 1} * cy / h));
        for (i32 x = 0; x < w; ++x) {
            const i32 left = static_cast<i32>(i64{x} * cx / w), right = std::max(left + 1, static_cast<i32>(i64{x + 1} * cx / w));
            u32 sum[4] = {}, pixel = 0;
            for (i32 v = top; v < bottom; ++v)
                for (i32 u = left; u < right; ++u)
                    for (int n = 0; n < 4; ++n) sum[n] += from[size_t(v) * cx + u] >> (n * 8) & 0xFF;
            for (int n = 0; n < 4; ++n) pixel |= sum[n] / static_cast<u32>((right - left) * (bottom - top)) << (n * 8);
            to[size_t(y) * w + x] = pixel;
        }
    }
}

// What a window looks like now, no larger than w * h; nothing when that cannot be known.
template <typename Pixels>
void look_of(Window* win, i32& w, i32& h, Pixels& to) {
    to.clear();
    const Rect seen = seen_rect(win);
    const i32 cx = seen.width(), cy = seen.height();
    if (!win->visible() || !win->surf || win->destroying || (win->style() & WS_MINIMIZE) || cx <= 0 || cy <= 0) return;
    std::vector<u32> whole(size_t(cx) * cy, kSeeThrough);
    const Target before = g_to;
    g_to = {whole.data(), cx, cy, 0, seen.left, seen.top};
    compose_alone(win);
    g_to = before;
    shrink(whole.data(), cx, cy, w, h, to);
}

// "O", as the display asked for it. Of a window that is minimized: what was kept.
std::string small_picture(const std::string& asked) {
    unsigned long long hwnd = 0;
    i32 w = 0, h = 0;
    std::sscanf(asked.c_str(), "%llu %d %d", &hwnd, &w, &h);
    Window* win = window(hwnd);
    std::vector<u32> small;
    if (win && w > 0 && h > 0) {
        if (!(win->style() & WS_MINIMIZE)) look_of(win, w, h, small);
        else if (!win->look.empty()) shrink(win->look.data(), win->look_w, win->look_h, w, h, small);
    }
    if (small.empty()) return numbers('O', {static_cast<i32>(hwnd), 0, 0});
    std::string line = numbers('O', {static_cast<i32>(hwnd), w, h}) + " ";
    line.reserve(line.size() + small.size() * 8);
    for (u32 pixel : small)
        for (int n : {4, 0, 12, 8, 20, 16, 28, 24}) line += "0123456789abcdef"[pixel >> n & 15];
    return line;
}

// Which part of a picture is not as it was; both have rows of w pixels.
Rect changed(const u32* a, const u32* b, i32 w, i32 h) {
    Rect r;
    for (i32 y = 0; y < h; ++y, a += w, b += w) {
        if (std::memcmp(a, b, size_t(w) * 4) == 0) continue;
        i32 from = 0, to = w;
        while (a[from] == b[from]) ++from;
        while (a[to - 1] == b[to - 1]) --to;
        r = unite(r, Rect{from, y, to, y + 1});
    }
    return r;
}

// Its picture; says what is new in it.
Rect compose_lift(Window* w) {
    const Rect all = offset(Rect{0, 0, g_lift.w, g_lift.h}, w->rect().left + g_lift.dx, w->rect().top + g_lift.dy);
    g_lift.fresh.assign(size_t(g_lift.w) * g_lift.h, kSeeThrough);
    const Target before = g_to;
    g_to = {g_lift.fresh.data(), g_lift.w, g_lift.h, 0, all.left, all.top};
    const Rect seen = seen_rect(w);
    if (casts_shadow(w)) {
        Rects around{all};
        subtract(around, seen);
        draw_shadow(w, around);
    }
    compose_alone(w);
    g_to = before;
    const Rect r = changed(g_lift.pixels, g_lift.fresh.data(), g_lift.w, g_lift.h);
    for (i32 y = r.top; y < r.bottom; ++y)
        std::copy_n(&g_lift.fresh[size_t(y) * g_lift.w + r.left], r.width(), g_lift.pixels + size_t(y) * g_lift.w + r.left);
    return r;
}

// Where it is, whether it follows the pointer and how, and what is in front of it.
std::string lift_place(Window* w) {
    const Display& d = display();
    const Rect at = w->rect();
    std::string s = "M " + std::to_string(g_lift.number);
    for (i32 n : {at.left + g_lift.dx, at.top + g_lift.dy, i32{d.follows}, d.grab_x + g_lift.dx, d.grab_y + g_lift.dy, g_lift.dy, g_h - dp(24) + g_lift.dy})
        s += " " + std::to_string(n);
    Rects front;  // none overlaps another
    for (Window* o = w->prev(); o; o = o->prev()) {
        if (!o->visible() || !o->surf || o->destroying || o->layered || see_through(o) || view_of(o)) continue;
        Rects more{intersect(seen_rect(o), Rect{0, 0, g_w, g_h})};
        if (more[0].empty()) continue;
        for (const Rect& f : front) subtract(more, f);
        front.insert(front.end(), more.begin(), more.end());
    }
    for (const Rect& r : front)
        for (i32 n : {r.left, r.top, r.right, r.bottom}) s += " " + std::to_string(n);
    return s;
}

// Whether it is mixed with what is behind it.
bool blended(Window* w) {
    return (w->layered & ~0x88 && !((w->layered & 7) == 2 && w->alpha == 255)) || see_through(w) || visuals_alone(w);
}

u64 g_waits = 0;  // when a window below is shown however it looks, 0 without one

// A window that is all the program's own appears with the program's first picture, as DWM does it: a white one flashed up before
// ShareX's and PotPlayer's. One that takes longer than a second is shown without.
bool awaits_picture(Window* w) {
    constexpr u64 kDrawn = 1, kLongest = 1000;
    if (w->blank_until == kDrawn || w->layered || w->overlays || w->own_picture || (w->style() & WS_CAPTION) == WS_CAPTION) return false;
    const u64 now = now_ms();
    // One without a surface of its own (WS_EX_NOREDIRECTIONBITMAP) has nothing to show before that, however long it takes.
    if (!w->blank_until) w->blank_until = w->exstyle() & 0x00200000 ? ~0ull : now + kLongest;
    bool blank = now < w->blank_until;
    for (i32 y = 0; blank && y < w->surf_h; y += 8) {
        const u32* row = w->surf + size_t(y) * w->surf_w;
        blank = std::all_of(row, row + w->surf_w, [](u32 c) { return c == kUndrawn; });
    }
    if (!blank) w->blank_until = kDrawn;
    else if (w->blank_until != ~0ull) g_waits = g_waits ? std::min(g_waits, w->blank_until) : w->blank_until;
    return blank;
}

void compose(const Rect& dirty) {
    Rects left{dirty};
    struct Later { Window* w; Rects r; bool shadow = false; };
    std::vector<Later> later;
    if (ready()) {
        for (Window* w = desktop()->first_child(); w && !left.empty(); w = w->next()) {
            if (!w->visible() || !w->surf || w->destroying || view_of(w) != g_to.view) continue;
            if (w->layered && !(w->layered & 8)) continue;  // not told how to look yet
            if (w->hwnd == g_lift.hwnd && !g_to.view) continue;
            if (awaits_picture(w)) continue;
            if (!w->layered && !see_through(w) && !g_to.view)
                for (int side : {0, 1})
                    if (const Rect beside = beside_maximized(w, side); !beside.empty())
                        for (const Rect& r : intersect_with(left, beside)) {
                            extend(w, r, side);
                            subtract(left, r);
                        }
            const Rect seen = seen_rect(w);
            Rects mine = intersect_with(left, seen);
            // Its shadow falls on what is left without it.
            auto shadow = [&] {
                if (!casts_shadow(w)) return;
                const i32 n = dp(kShadow);
                Rects around = intersect_with(left, Rect{seen.left - n, seen.top - n, seen.right + n, seen.bottom + n});
                subtract(around, seen);
                if (!around.empty()) later.push_back({w, around, true});
            };
            if (mine.empty()) {
                shadow();
                continue;
            }
            if (w->has_shape) mine = intersect_all(mine, shifted(Rects(w->shape.begin(), w->shape.end()), w->rect().left, w->rect().top));
            if (blended(w)) {
                later.push_back({w, mine});
                shadow();
                continue;
            }
            for (const Rect& r : mine) {
                opaque_window(w, r);
                subtract(left, r);
            }
            shadow();
        }
    }
    const u32* bg = g_to.view ? nullptr : reinterpret_cast<const u32*>(display().background);
    for (const Rect& r : left)
        for (i32 y = r.top; y < r.bottom; ++y) {
            u32* to = row(y);
            if (bg) copy_pixels(to + r.left, bg + size_t(y) * g_to.w + r.left, r.width());
            else std::fill(to + r.left, to + r.right, 0x00202020);
        }
    for (size_t i = later.size(); i-- > 0;) {
        if (later[i].shadow) {
            draw_shadow(later[i].w, later[i].r);
            continue;
        }
        for (const Rect& r : later[i].r) {
            if (!visuals_alone(later[i].w)) blend_window(later[i].w, r);
            if (later[i].w->overlays) lay_over(later[i].w, r);
        }
    }
    if (ready()) draw_caret(g_to.pixels, g_to.w, g_to.h, dirty);
}

// ---- what programs have drawn, as commands (commands.hpp) ----

std::vector<u32> g_drawn;  // since the last picture

void add_words(Client& c, const u32* words, size_t n) {
    auto& written = *reinterpret_cast<std::atomic<u64>*>(c.drawn_ring);
    auto* ring = reinterpret_cast<u32*>(c.drawn_ring + kDrawnAt);
    const u64 at = written.load(std::memory_order_relaxed);
    for (size_t i = 0; i < n; ++i) ring[(at + i) % kDrawnWords] = words[i];
    written.store(at + n, std::memory_order_release);
}

// The glyph with this number is among what the display can still read. False: it is not known any more.
bool add_letter(Client& c, u32 number) {
    const u64 now = reinterpret_cast<std::atomic<u64>*>(c.drawn_ring)->load(std::memory_order_relaxed);
    // It keeps them, but may have missed one, if it was far behind: so they are said again from time to time.
    if (auto it = c.letters.find(number); it != c.letters.end() && now - it->second < kDrawnWords * 4) return true;
    ToldGlyph g;
    if (!told_glyph(number, g)) return false;
    if (c.letters.size() > 20000) c.letters.clear();
    c.letters[number] = now;
    const size_t bytes = size_t(g.width) * g.height;
    std::vector<u32> words(kDrawnHead + (bytes + 3) / 4);
    words[0] = static_cast<u32>(words.size()), words[1] = DRAWN_GLYPH, words[2] = number;
    words[3] = static_cast<u32>(g.width | g.height << 16), words[4] = static_cast<u32>(g.left), words[5] = static_cast<u32>(g.top);
    std::memcpy(&words[kDrawnHead], g.alpha, bytes);
    add_words(c, words.data(), words.size());
    return true;
}

// Tells a display of g_drawn what is seen in the picture that it is about to get: the desktop's (view 0) or that of a view.
void tell_drawn(Client& c, u64 view, i32 width, i32 height) {
    if (!c.drawn_ring || !ready()) return;
    std::map<u32, Rects> seen;  // of each window
    auto seen_of = [&](Window* w) -> const Rects& {
        auto [it, fresh] = seen.try_emplace(static_cast<u32>(w->hwnd));
        Rects& r = it->second;
        if (!fresh || !w->visible() || !w->surf || w->destroying || w->has_shape || view_of(w) != view || blended(w) || (!view && w->hwnd == g_lift.hwnd)) return r;
        r = {intersect(intersect(seen_rect(w), offset(Rect{0, 0, w->surf_w, w->surf_h}, w->rect().left, w->rect().top)), Rect{0, 0, width, height})};
        for (Window* o = w->prev(); o && !r.empty(); o = o->prev())
            if (o->visible() && o->surf && !o->destroying && view_of(o) == view) subtract(r, seen_rect(o));
        std::erase_if(r, [](const Rect& one) { return one.empty(); });
        return r;
    };
    std::vector<u32> one;
    for (size_t at = 0; at < g_drawn.size(); at += g_drawn[at]) {
        const u32* d = &g_drawn[at];
        Window* w = window(d[2]);
        if (!w) continue;
        const Rects& where = seen_of(w);
        if (where.empty() || where.size() > 8) continue;
        const i32 x = w->rect().left, y = w->rect().top;
        one.assign(d, d + d[0]);
        if (d[1] == DRAWN_TEXT) {
            bool known = true;
            for (size_t i = kDrawnHead; i < one.size() && known; i += 3) {
                known = add_letter(c, one[i]);
                one[i + 1] += static_cast<u32>(x), one[i + 2] += static_cast<u32>(y);
            }
            if (!known) continue;
        }
        const Rect all = offset(Rect{static_cast<i32>(d[3]), static_cast<i32>(d[4]), static_cast<i32>(d[5]), static_cast<i32>(d[6])}, x, y);
        for (const Rect& part : where) {
            Rect r = intersect(all, part);
            if (d[1] == DRAWN_COPY) r = intersect(r, offset(part, static_cast<i32>(d[7]), static_cast<i32>(d[8])));
            if (r.empty()) continue;
            one[3] = static_cast<u32>(r.left), one[4] = static_cast<u32>(r.top), one[5] = static_cast<u32>(r.right), one[6] = static_cast<u32>(r.bottom);
            add_words(c, one.data(), one.size());
        }
    }
}

// Where the browser shows what its GPU has drawn, from the back to the front: 16 numbers for each (web/desktop/desktop.js).
// They are told from the corner of `shown`, a part of the screen; what is outside it is left out.
void add_layers(Window* w, const Rect& shown, std::string& out) {
    if (!w->visible()) return;
    const Rect at = offset(w->client(), -shown.left, -shown.top);
    for (const Layer& l : w->layers) {
        const Rect clip = intersect(intersect(offset(l.clip, at.left, at.top), at), Rect{0, 0, shown.width(), shown.height()});
        if (clip.empty()) continue;
        char s[320];
        std::snprintf(s, sizeof s, " %u %u %d %u %g %g %g %g %g %g %g %g %d %d %d %d", l.gpu, l.surface, l.opaque, l.opacity,
                      l.from[0], l.from[1], l.from[2] - l.from[0], l.from[3] - l.from[1],
                      l.to[0] + float(at.left), l.to[1] + float(at.top), l.to[2] - l.to[0], l.to[3] - l.to[1],
                      clip.left, clip.top, clip.right, clip.bottom);
        out += s;
    }
    std::vector<Window*> kids;
    for (Window* k = w->first_child(); k; k = k->next()) kids.push_back(k);
    for (size_t i = kids.size(); i-- > 0;) add_layers(kids[i], shown, out);
}
// Of the desktop, or of a view.
std::string layers_shown(u64 view, i32 width, i32 height) {
    std::string out;
    if (!ready()) return out;
    std::vector<Window*> all;
    for (Window* w = desktop()->first_child(); w; w = w->next())
        if (w->overlays && w->surf && !w->destroying && view_of(w) == view && (view || w->hwnd != g_lift.hwnd)) all.push_back(w);
    for (size_t i = all.size(); i-- > 0;) add_layers(all[i], Rect{0, 0, width, height}, out);
    return out;
}

// Where the windows are, for a display that moves them before we do.
std::string plan() {
    std::string out;
    if (!ready()) return out;
    out = " " + std::to_string(g_h - dp(24));
    std::string buttons;
    int count = 0;
    if (u16 atom; atom_find(global_atoms(), u"PntButton", atom) == 0)
        for (Window* w = desktop()->first_child(); w; w = w->next())
            if (auto it = w->props.find(atom); it != w->props.end() && w->visible() && !w->destroying) {
                buttons += " " + std::to_string(static_cast<u32>(w->hwnd));
                for (int at : {0, 16, 32, 48}) buttons += " " + std::to_string(it->second >> at & 0xFFFF);
                ++count;
            }
    out += " " + std::to_string(count) + buttons;
    for (Window* w = desktop()->first_child(); w; w = w->next()) {
        if (!w->visible() || !w->surf || w->destroying || view_of(w) || see_through(w) || (w->layered && !(w->layered & 8))) continue;
        if (w->style() & WS_MINIMIZE) continue;  // a title bar behind the taskbar
        const Rect s = seen_rect(w), r = w->rect();
        if (intersect(s, Rect{0, 0, g_w, g_h}).empty()) continue;
        std::string pictures;
        if (w->overlays) add_layers(w, Rect{0, 0, g_w, g_h}, pictures);
        const bool free = can_lift(w) && w->grabs_w == r.width() && w->grabs_h == r.height() && !(w->style() & (WS_MINIMIZE | WS_MAXIMIZE));
        const u32 grabs = free ? w->grab_count : 0;
        out += " " + std::to_string(static_cast<u32>(w->hwnd));
        for (i32 n : {s.left, s.top, s.right, s.bottom, casts_shadow(w) ? dp(kShadow) : 0, (w->layered || w->has_shape ? 1 : 0) | (enabled(w) ? 0 : 2) | (w->exstyle() & WS_EX_TOPMOST ? 4 : 0) | (w->own_fingers ? 8 : 0),
                      static_cast<i32>(std::count(pictures.begin(), pictures.end(), ' ') / 16), static_cast<i32>(grabs)})
            out += " " + std::to_string(n);
        for (u32 i = 0; i < grabs; ++i) {
            const Rect g = offset(w->grabs[i], r.left - s.left, r.top - s.top);
            for (i32 n : {g.left, g.top, g.right, g.bottom}) out += " " + std::to_string(n);
        }
    }
    return out;
}

void write_bmp(const std::string& path) {
    std::string tmp = path + ".tmp";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    u8 h[54] = {'B', 'M'};
    auto p32 = [&](int at, u32 v) { std::memcpy(h + at, &v, 4); };
    u32 bytes = static_cast<u32>(g_w * g_h * 4);
    p32(2, 54 + bytes);
    p32(10, 54);
    p32(14, 40);
    p32(18, static_cast<u32>(g_w));
    p32(22, static_cast<u32>(-g_h));
    p32(26, 1 | 32 << 16);
    p32(34, bytes);
    bool ok = ::write(fd, h, 54) == 54;
    const u8* p = g_frame + kFrameHeader;
    for (u32 left = bytes; ok && left;) {
        ssize_t n = ::write(fd, p, left);
        if (n <= 0) ok = false;
        else {
            p += n;
            left -= static_cast<u32>(n);
        }
    }
    ::close(fd);
    if (ok) ::rename(tmp.c_str(), path.c_str());
}

std::string escape(const std::u16string& s) {
    std::string out;
    for (char ch : cp_from_utf16(65001, s)) {
        if (ch == '\r') continue;
        if (ch == '\n') out += "\\n";
        else if (ch == '\\') out += "\\\\";
        else out += ch;
    }
    return out;
}

bool send_memory(Client& c, const std::string& line, int memory);

bool g_records = false;  // a program has recorded

// Tells the desktop's display what else changed: the clipboard and the windows.
struct Outside {
    struct Known {
        bool minimized;
        sstring title;
    };
    u32 clip = 0;
    i32 count = -1;
    bool records = false, shell = false;
    std::map<u64, Known> windows;
    void look(std::vector<std::string>& out) {
        if (!ready()) return;
        if (session_has(SLOT_CLIPBOARD) && clipboard_sequence() != clip) {
            clip = clipboard_sequence();
            std::u16string s;
#if defined(__ANDROID__)
            const std::string image = clipboard_image();
#else
            const std::string image;  // the browser takes text only, which a program may offer beside a picture
#endif
            if (!image.empty()) out.push_back(image);
            else if (clipboard_text(s) && s.size() < 100000) out.push_back("p " + escape(s));
        }
        i32 n = 0;
        std::map<u64, Known> now;
        for (Window* w = desktop()->first_child(); w; w = w->next()) {
            if (w->visible() && !w->server_proc && w->rect().width() > 1) ++n;
            if (!main_window(w)) continue;
            Known k{(w->style() & WS_MINIMIZE) != 0, w->text};
            auto old = windows.find(w->hwnd);
            if (old == windows.end() || old->second.minimized != k.minimized || old->second.title != k.title) {
                std::u16string title = w->title(), program = str(w->program);
                if (program.starts_with(u"\\??\\")) program.erase(0, 4);
                for (char16_t& ch : title)
                    if (ch < 0x20) ch = u' ';
                out.push_back(numbers('l', {static_cast<i32>(w->hwnd), k.minimized}) + "\t" + cp_from_utf16(65001, program) + "\t" + cp_from_utf16(65001, title));
            }
            now.emplace(w->hwnd, std::move(k));
        }
        for (auto& [h, k] : windows)
            if (!now.contains(h)) out.push_back(numbers('-', {static_cast<i32>(h)}));
        windows = std::move(now);
        if (n != count) {
            count = n;
            out.push_back(numbers('n', {n}));
        }
        if (!shell && shell_shown()) {
            shell = true;
            out.push_back(numbers('h', {1}));
        }
        if (g_records && !records) {
            records = true;
            out.push_back(numbers('a', {1}));
        }
    }
};

// What each connection is told of its own part.
void look_at(Client& c, std::vector<std::string>& out) {
    if (!ready()) return;
    if (c.view) {
        Window* w = window(c.view);
        if (!w || !w->visible()) {
            if (!c.closed) out.push_back("e");
            c.closed = true;
            return;
        }
        const bool minimized = (w->style() & WS_MINIMIZE) != 0;
        if (minimized && !c.minimized) out.push_back("m");
        c.minimized = minimized;
    }
    Rect k, in;
    if (!caret_position(k, &in)) {
        const u8* frame = c.view ? c.frame : g_frame;
        if (!frame || !c.drawn.position(reinterpret_cast<const u32*>(frame + kFrameHeader), c.view ? c.frame_w : g_w, c.view ? c.frame_h : g_h, k, in)) k = in = Rect{};
    }
    if (std::memcmp(&k, &c.caret, sizeof k) != 0 || std::memcmp(&in, &c.caret_in, sizeof in) != 0) {
        c.caret = k;
        c.caret_in = in;
        out.push_back(numbers('i', {k.left, k.top, k.width(), k.height(), in.left, in.top, in.width(), in.height()}));
    }
    if (!session_has(SLOT_INPUT)) return;
    Input& now = input_state();
    if (now.touch && (now.touch != c.touch || now.touch_x != c.touch_x || now.touch_y != c.touch_y)) {
        c.touch = now.touch;
        c.touch_x = now.touch_x;
        c.touch_y = now.touch_y;
        out.push_back(numbers('g', {static_cast<i32>(c.touch), c.touch_x, c.touch_y}));
    }
    if (u32 shape = pointer_hidden() ? 0 : cursor_shape(now.cursor); shape != c.shape) {
        c.shape = shape;
        out.push_back(numbers('q', {static_cast<i32>(shape)}));
    }
    if (const Rect r = cursor_clip(); std::memcmp(&r, &c.clip, sizeof r) != 0) {
        c.clip = r;
        out.push_back(numbers('K', {r.left, r.top, r.right, r.bottom}));
    }
    // Only the view that is in front has it.
    if (const bool held = mouse_held() && (!c.view || display().front == c.view); held != c.held) {
        c.held = held;
        out.push_back(numbers('R', {held}));
    }
    if (now.x != c.seen_x || now.y != c.seen_y || now.buttons != c.seen_buttons) {
        c.seen_x = now.x;
        c.seen_y = now.y;
        c.seen_buttons = now.buttons;
        out.push_back(numbers('c', {now.x, now.y, static_cast<i32>(now.buttons)}));
    }
    std::vector<std::string> icons, pictures;
    {
        std::lock_guard lk(g_clients_mu);
        std::swap(icons, c.icons);
        std::swap(pictures, c.pictures);
    }
    for (const std::string& p : pictures) out.push_back(small_picture(p));
    for (const std::string& asked : icons) {
        const u64 h = std::strtoull(asked.c_str(), nullptr, 10);
        std::vector<u32> px;
        i32 size = 0;
        if (Window* w = window(h))
            for (u64 icon : {w->icon, w->cls ? w->cls->icon : 0, w->icon_small, w->cls ? w->cls->icon_small : 0})
                if (icon && !size) size = icon_pixels(icon, px);
        if (!size) continue;
        std::string line = numbers('o', {static_cast<i32>(h), size}) + " ";
        static const char kHex[] = "0123456789abcdef";
        for (u32 v : px)
            for (int sh = 28; sh >= 0; sh -= 4) line += kHex[v >> sh & 15];
        out.push_back(std::move(line));
    }
}

bool send_frame(Client& c, int memory, i32 w, i32 h);

// Answers "C".
void begin_drawn(Client& c) {
    c.letters.clear();
    if (c.drawn_ring) return;
    constexpr size_t size = kDrawnAt + kDrawnWords * 4;
    const int fd = static_cast<int>(syscall(SYS_memfd_create, "pocketnt-drawn", 1 /*MFD_CLOEXEC*/));
    if (fd < 0) return;
    void* p = ftruncate(fd, static_cast<off_t>(size)) == 0 ? mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    if (p != MAP_FAILED) {
        c.drawn_ring = static_cast<u8*>(p);
        send_memory(c, "C " + std::to_string(kDrawnWords * 4), fd);
    }
    ::close(fd);
}

// Gives the screen and the views the sizes they are to have.
void arrange(std::vector<std::shared_ptr<Client>>& all) {
    static std::vector<std::shared_ptr<Client>> before;
    if (!ready()) {
        for (auto& c : all)  // nothing has drawn yet
            if (c->known && !c->view && c->fresh) {
                c->fresh = false;
                if (c->w > 0) own_screen(c->w, c->h, c->dpi);
                g_w = screen_w(), g_h = screen_h();
                send_frame(*c, kFrameFd, g_w, g_h);
            }
        return;
    }
    for (auto& c : before)  // a view that ended: its window is on the desktop again
        if (c->gone && c->view)
            if (Window* w = window(c->view);
                w && std::none_of(all.begin(), all.end(), [&](auto& o) { return o->view == c->view; }))
                set_view(w, 0, 0);
    before = all;
    i32 sw = 0, sh = 0;
    u32 dpi = 0;
    for (auto& c : all) {
        if (!c->known) continue;
        if (c->dpi && !c->hidden) dpi = c->dpi;  // the last one that came
        if (!c->view) {
            if (c->hidden || c->w <= 0) continue;
        } else if (Window* w = window(c->view)) {
            // One that cannot be sized may need more.
            const bool fixed = !(w->style() & (WS_THICKFRAME | WS_MINIMIZE));
            i32 vw = std::min(kScreenMost, std::max(c->w, fixed ? w->rect().width() : 0));
            i32 vh = std::min(kScreenMost, std::max(c->h, fixed ? w->rect().height() : 0));
            const i32 room_w = vw, room_h = vh;  // what it needs of the screen
            // Or it wanted a screen of another size, and draws for that.
            if (const Queue* q = display().mode_pid ? find_queue(w->tid) : nullptr; q && q->pid == display().mode_pid && c->w > 0)
                vw = screen_w(), vh = screen_h();
            if (vw <= 0 || vh <= 0) continue;
            if (vw != c->frame_w || vh != c->frame_h || !c->frame) {
                if (c->frame) munmap(c->frame, kFrameHeader + size_t(c->frame_w) * c->frame_h * 4);
                if (c->memory >= 0) ::close(c->memory);
                const size_t size = kFrameHeader + size_t(vw) * vh * 4;
                c->memory = static_cast<int>(syscall(SYS_memfd_create, "pocketnt-view", 1 /*MFD_CLOEXEC*/));
                c->frame = nullptr;
                c->frame_w = vw;
                c->frame_h = vh;
                if (c->memory < 0 || ftruncate(c->memory, static_cast<off_t>(size)) != 0) continue;
                void* p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, c->memory, 0);
                if (p == MAP_FAILED) continue;
                c->frame = static_cast<u8*>(p);
                auto* h = reinterpret_cast<FrameHeader*>(p);
                h->magic = 0x46544E50;  // 'PNTF'
                h->width = static_cast<u32>(vw);
                h->height = static_cast<u32>(vh);
                h->stride = static_cast<u32>(vw * 4);
                c->fresh = true;
                set_view(w, vw, vh);
            } else if (!w->view_w) {
                set_view(w, vw, vh);
            }
            // All share one screen, which has room for what is seen. A program that is upright behind the desktop would
            // make that as high as it is wide.
            if (c->hidden) continue;
            sw = std::max(sw, room_w);
            sh = std::max(sh, room_h);
            continue;
        } else {
            continue;
        }
        sw = std::max(sw, c->w);
        sh = std::max(sh, c->h);
    }
    if (sw > 0 && sh > 0) own_screen(std::min(sw, kScreenMost), std::min(sh, kScreenMost), dpi);
    const bool other = g_w != screen_w() || g_h != screen_h();
    g_w = screen_w(), g_h = screen_h();
    for (auto& c : all) {
        if (!c->known) continue;
        // Nothing is composed for a desktop that nobody sees: what is in its memory still has the size from before. It
        // gets the frame when it is seen again, with all of it drawn anew.
        if (!c->view && c->hidden) {
            c->fresh |= other;
            continue;
        }
        if (!c->view && (c->fresh || other)) send_frame(*c, kFrameFd, g_w, g_h);
        if (c->view && c->fresh && c->frame) send_frame(*c, c->memory, c->frame_w, c->frame_h);
        if (c->fresh || (other && !c->view)) display().dirty = Rect{0, 0, g_w, g_h};
        c->fresh = false;
    }
}

pid_t run_program(const std::string& line, bool service = false);

// The program that mixes sound and has Android's audio (driver/sound), next to the kernel under its own name or the
// one files need to be unpacked from an app. It runs while something plays or records.
struct SoundProcess {
    sound::Shared* shared = nullptr;
    pid_t pid = -1;
    u64 started = 0;

    bool playing() const { return pid > 0; }

    void look(u64 now) {
        if (!shared) {
            void* p = mmap(nullptr, sound::kHeader, PROT_READ | PROT_WRITE, MAP_SHARED, kSoundFd, 0);
            if (p == MAP_FAILED) return;
            shared = static_cast<sound::Shared*>(p);
        }
        if (pid > 0 && kill(pid, 0) != 0) {
            pid = -1;
            shared->alive = 0;
            shared->wanted = std::any_of(std::begin(shared->streams), std::end(shared->streams), [](auto& s) { return s.pid && s.running; });
        }
        if (!g_records)
            g_records = std::any_of(std::begin(shared->streams), std::end(shared->streams), [](auto& s) { return s.pid && s.running && s.recording; });
        if (pid > 0 || !shared->wanted || now - started < 500) return;
        started = now;
        char self[512];
        ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
        if (n <= 0) return;
        std::string dir(self, n);
        dir.resize(dir.rfind('/') + 1);
        std::string path;
        for (const char* name : {"pntsound", "libpntsound.so"})
            if (path.empty() && access((dir + name).c_str(), X_OK) == 0) path = dir + name;
        if (path.empty()) return;
        pid = fork();
        if (pid) return;
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        for (int s : {SIGCHLD, SIGPIPE}) signal(s, SIG_DFL);
        int fd = fcntl(kSoundFd, F_DUPFD, 200);
        dup2(fd, 3);
        close_from(4);
        execl(path.c_str(), "pntsound", nullptr);
        _exit(127);
    }
};

// How often the time that programs read goes on. Each time wakes the phone's processor: every 4 ms only while there is
// something to draw, as often as Windows does (64 times a second) while nothing happens, and less when nobody looks.
constexpr u32 kTimeBusy = 4000, kTimeIdle = 15625, kTimeUnseen = 62500;
std::atomic<u32> g_time_step{kTimeBusy};

bool signalled(const char16_t* event) {
    std::lock_guard lk(wait_mutex());
    ke::Guard g;
    ke::Cell* cell = ke::find_name(event);
    return cell && cell->state;
}

// The desktop's process is a program like others, and can crash; Windows starts it again, too. Not when it fails at once.
std::atomic<int> g_edge{0};  // what it was told last of the screen's round corners

struct ShellKeeper {
    u32 pid = 0;
    u64 since = 0;
    int left = 5;
    u32 dpi = 0;  // the screen's when it was first seen

    bool look(u64 now) {
        const u32 now_there = shell_pid();
        if (now_there && now_there != pid) {
            pid = now_there;
            since = now;
            dpi = system_dpi();
        }
        if (now_there && now - since > 60000) left = 5;
        if (!pid || now_there || process_alive(pid)) return false;
        pid = 0;
        return left-- > 0;
    }
};

i64 now_us() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return i64{t.tv_sec} * 1000000 + t.tv_nsec / 1000;
}

[[noreturn]] void compose_loop(bool write_file) {
    const char* path = write_file ? std::getenv("POCKETNT_SCREEN") : nullptr;
    auto* h = reinterpret_cast<FrameHeader*>(g_frame);
    u64 written = 0, last_reap = 0, last_drawn = 0;
    pid_t loader = -1, lsass = -1, logon = -1, scheduler = -1;
    bool unwritten = false;
    Outside outside;
    ShellKeeper keeper;
    Client* desk = nullptr;
    u64 front = 0;
    Rect unseen;
    std::string layers, places;  // that the desktop's display knows
    bool no_lift = false;  // the window that is dragged stays in the desktop's picture
    int awake = -1;  // what the desktop's display was told of the screen
    SoundProcess sounds;
    ShmEvent* ev;
    {
        UserGuard g;
        ev = &display().ev;
    }
    for (;;) {
        const i64 began = now_us();
        u32 seen = ev->seq.load();
        Rect dirty;
        std::vector<std::string> lines;
        std::vector<std::shared_ptr<Client>> all = clients();
        std::map<Client*, std::vector<std::string>> own;
        bool seen_by_nobody = false, moved = false, placed = false;
        DrawnCaret* drawn = nullptr;  // on the desktop
        std::vector<std::string> lifting;
        int lifted = -1;              // the memory of a lift that has begun
        {
            UserGuard g;
            if (std::none_of(all.begin(), all.end(), [&](auto& c) { return c.get() == desk; })) desk = nullptr;  // it has gone; views may be left
            arrange(all);
            bool draws = false;
            for (auto& c : all) {
                bool anew = false;
                {
                    std::lock_guard lk(g_clients_mu);
                    std::swap(anew, c->draws_anew);
                }
                if (anew) begin_drawn(*c);
                draws |= c->known && c->draws && !c->hidden;
            }
            want_commands(draws);
            if (g_waits && now_ms() >= g_waits) g_waits = 0, damage(Rect{0, 0, screen_w(), screen_h()});
            if (now_ms() >= display().not_before) std::swap(dirty, display().dirty);
            dirty = intersect(dirty, Rect{0, 0, g_w, g_h});
            if (!dirty.empty()) take_commands(g_drawn);
            // Views first, then the screen: it is not composed while nobody looks.
            for (auto& c : all) {
                if (!c->known) continue;
                Rect part = c->view ? intersect(dirty, Rect{0, 0, c->frame_w, c->frame_h}) : dirty;
                if (c->view && c->frame)  // before the picture that has the holes for them
                    if (std::string now = layers_shown(c->view, c->frame_w, c->frame_h); now != c->layers)
                        own[c.get()].push_back((part.empty() ? "b 0" : "b 1") + (c->layers = now));
                if (c->view && c->frame && !part.empty()) {
                    Drawing now(c->memory);
                    g_to = {reinterpret_cast<u32*>(c->frame + kFrameHeader), c->frame_w, c->frame_h, c->view};
                    c->drawn.before(g_to.pixels, g_to.w, g_to.h, c->view, part);
                    compose(part);
                    tell_drawn(*c, c->view, c->frame_w, c->frame_h);
                    if (c->drawn.after(g_to.pixels, g_to.w)) ev->notify_all();
                    own[c.get()].push_back(numbers('d', {part.left, part.top, part.width(), part.height()}));
                }
                look_at(*c, own[c.get()]);
                if (!c->view) {
                    if (c.get() != desk) {
                        outside = Outside{}, awake = -1, layers.clear(), places.clear();
                        g_lift.end();
                    }
                    desk = c.get();
                    display().plans = c->plans;
                    drawn = &c->drawn;
                    seen_by_nobody = c->hidden;
                    outside.look(lines);
                    // The user brought a window up that has a view.
                    if (ready()) {
                        Queue* q = find_queue(foreground_thread());
                        Window* w = q && !display().front ? window(q->active) : nullptr;
                        while (w && !main_window(w) && w->owner()) w = w->owner()->top();
                        u64 v = w && main_window(w) ? w->hwnd : 0;
                        if (v != front) lines.push_back(numbers(w && w->view_w ? 'u' : 'w', {static_cast<i32>(v)}));
                        front = v;
                    }
                }
            }
            {
                // Before anything is composed: which window is by itself. A program that looks at the screen has to find it there.
                Window* w = desk && desk->lifts && !seen_by_nobody && !all.empty() ? to_lift() : nullptr;
                if (!display().moving) no_lift = false;
                if (display().reading) no_lift = true;
                if (no_lift) w = nullptr;
                const Rect r = w ? lift_rect(w) : Rect{};
                const bool same = w && w->hwnd == g_lift.hwnd && r.width() == g_lift.w && r.height() == g_lift.h;
                if (g_lift.number && !same) {
                    if (Window* old = window(g_lift.hwnd)) dirty = unite(dirty, lift_rect(old));
                    g_lift.end();
                    lifting.push_back("M 0");
                }
                if (w && !same && begin_lift(w)) {
                    dirty = unite(dirty, r);
                    lifted = g_lift.memory;
                    lifting.assign({numbers('L', {static_cast<i32>(g_lift.number), g_lift.w, g_lift.h, g_lift.w * 4, 0})});
                }
                display().lifted = g_lift.hwnd;
                dirty = intersect(dirty, Rect{0, 0, g_w, g_h});
                if (!lifting.empty() && dirty.empty()) dirty = Rect{0, 0, 1, 1};  // the display waits for a picture to change over
            }
            if (seen_by_nobody && !display().reading) {
                unseen = unite(unseen, dirty);
                dirty = Rect{};
            } else {
                dirty = intersect(unite(dirty, unseen), Rect{0, 0, g_w, g_h});
                unseen = Rect{};
                display().reading = 0;
            }
            for (u32 i = 0; i < display().kept_count; ++i) {
                const auto& k = display().kept[i];
                std::string l = "k";
                for (u32 n : {k.gpu, k.surface, k.picture, k.serial}) l += " " + std::to_string(n);
                l += " " + std::to_string(k.width) + " " + std::to_string(k.height);
                for (u32 n = 0; n < k.count; ++n)
                    for (i32 v : {k.parts[n].left, k.parts[n].top, k.parts[n].right, k.parts[n].bottom}) l += " " + std::to_string(v);
                if (k.width) l += " " + std::to_string(k.when);
                lines.push_back(l);
            }
            display().kept_count = 0;
            if (std::string now = layers_shown(0, g_w, g_h); now != layers) layers = now, moved = true;
            if (desk && desk->plans && !g_lift.number)
                if (std::string now = plan(); now != places) places = now, placed = true;
            g_to = {reinterpret_cast<u32*>(g_frame + kFrameHeader), g_w, g_h, 0};
            if (Window* w = g_lift.number ? window(g_lift.hwnd) : nullptr) {
                std::string holes;
                add_layers(w, lift_rect(w), holes);
                if (holes != g_lift.holes) lifting.push_back((lifted >= 0 ? "B 1" : "B 0") + (g_lift.holes = holes));
                if (std::string place = lift_place(w); place != g_lift.place) lifting.push_back(g_lift.place = place);
            }
            if (!dirty.empty()) {
                if (ready()) {  // what is beside a maximized window goes with its last column
                    const Rect work = work_area();
                    if (dirty.left <= work.left + 1) dirty.left = 0;
                    if (dirty.right >= work.right - 1) dirty.right = g_w;
                }
                Drawing now;
                h->width = static_cast<u32>(g_w);
                h->height = static_cast<u32>(g_h);
                h->stride = static_cast<u32>(g_w * 4);
                h->lifted = g_lift.number;
                std::vector<u32> before;
                if (Window* w = g_lift.number ? window(g_lift.hwnd) : nullptr) {
                    if (const Rect d = compose_lift(w); !d.empty()) lifting.push_back(numbers('D', {d.left, d.top, d.width(), d.height()}));
                    // What the window itself has drawn is no news in the desktop's picture.
                    if (lifted < 0)
                        for (i32 y = dirty.top; y < dirty.bottom; ++y) before.insert(before.end(), row(y) + dirty.left, row(y) + dirty.right);
                }
                if (drawn) drawn->before(g_to.pixels, g_w, g_h, 0, dirty);
                compose(dirty);
                for (auto& c : all)
                    if (c->known && !c->view) tell_drawn(*c, 0, g_w, g_h);
                if (drawn && drawn->after(g_to.pixels, g_w)) ev->notify_all();  // to be told of
                if (!before.empty()) {
                    std::vector<u32> now_there;
                    for (i32 y = dirty.top; y < dirty.bottom; ++y) now_there.insert(now_there.end(), row(y) + dirty.left, row(y) + dirty.right);
                    dirty = offset(changed(before.data(), now_there.data(), dirty.width(), dirty.height()), dirty.left, dirty.top);
                }
            }
        }
        for (auto& c : all)
            for (auto& l : own[c.get()]) say(*c, l);
        // The pictures first, then where they are to be seen, then the holes for them.
        std::erase_if(lines, [](auto& l) { return l[0] == 'k' && (say(l), true); });
        for (auto& l : lifting) {
            if (l[0] != 'L') say(l);
            else if (!send_memory(*desk, l, lifted)) ::shutdown(desk->fd, SHUT_RDWR);
        }
        if (placed) say((dirty.empty() ? "W 0" : "W 1") + places);
        if (moved) say((dirty.empty() ? "b 0" : "b 1") + layers);
        for (auto& c : all) {
            bool asked = false;
            {
                std::lock_guard lk(g_clients_mu);
                std::swap(asked, c->listens);
            }
            if (asked)
                send_memory(*c, numbers('S', {static_cast<i32>(sound::kRate), static_cast<i32>(sound::kMixFrames),
                                              static_cast<i32>(offsetof(sound::Shared, mixed)), static_cast<i32>(sound::kMixAt)}), kSoundFd);
        }
        if (!dirty.empty()) {
            h->frames.fetch_add(1, std::memory_order_release);
            // Not to one that does not know the frame's size yet.
            for (auto& c : all)
                if (c->known && !c->view && !c->fresh) say(*c, numbers('d', {dirty.left, dirty.top, dirty.width(), dirty.height()}));
            unwritten = true;
        }
        if (const int needed = (power_required(now_ms()) & kDisplayRequired) != 0; desk && needed != awake) {
            lines.push_back(numbers('y', {needed}));
            awake = needed;
        }
        for (auto& l : lines) say(l);
        if (display().said) {
            say(std::string("s ") + display().message);
            display().said = 0;
        }
        if (u32 how = display().ending) {
            say(numbers('x', {how == 2}));
            if (path) write_bmp(path);
            ke::kill_all();
            _exit(how == 2 ? 75 : 0);  // 75: restart, as whoever started us takes it (scripts/run_desktop_x64.sh)
        }
        u64 t = now_ms();
        if (path && unwritten && t - written >= 200) {
            write_bmp(path);
            written = now_ms();
            unwritten = false;
        }
        if (!dirty.empty()) last_drawn = t;
        const bool asleep = !all.empty() && std::all_of(all.begin(), all.end(), [](auto& c) { return c->hidden; }) && !sounds.playing() &&
                            display().services == 3 && t - last_drawn >= 2000;
        g_time_step = asleep ? kTimeUnseen : t - last_drawn < 2000 ? kTimeBusy : kTimeIdle;
        if (t - last_reap >= (asleep ? 2000 : 500)) {
            last_reap = t;
            ke::reap_dead();
            power_reap();
            bool again = false;
            if (ready()) {
                UserGuard g;
                for (u32 pid : gui_processes())
                    if (!process_alive(pid)) {
                        logf("[session] process %u died", pid);
                        process_gone(pid);
                    }
                again = keeper.look(t);
                // Our shell is made for the DPI it started with: with another, it is ended and started again.
                if (const u32 there = shell_pid(); there && there == keeper.pid && keeper.dpi != system_dpi()) {
                    logf("[session] the screen has %u DPI, the desktop was made for %u: ending it", system_dpi(), keeper.dpi);
                    keeper.dpi = system_dpi();
                    keeper.left = 5;
                    kill(static_cast<pid_t>(there / 8), SIGKILL);
                }
            }
            if (again) {
                logf("[session] the desktop ended, starting it again");
                run_program(g_edge ? "r\tpntshell.exe\tedge\t" + std::to_string(g_edge) : "r\tpntshell.exe");
            }
        }
        if (display().services == 1) {
            display().services = 2;
            lsass = run_program("r\t--no-console\t--system\tlsass.exe", true);
        } else if (display().services == 2) {
            if (kill(lsass, 0) != 0) {  // it has made its databases (nt/accounts.cpp), or cannot run
                ke::reap_dead();
                if (display().accounts.exchange(0) != kAccountsMaking) display().accounts = kAccountsReady;
                else lsass = run_program("r\t--no-console\t--system\tlsass.exe", true);
                if (display().accounts == kAccountsReady) display().services = 3;
            } else if (display().accounts != kAccountsMaking && signalled(u"\\SAM_SERVICE_STARTED")) {
                display().services = 3;
                logon = run_program("r\t--no-console\t--system\tpntshell.exe\tlogon", true);
                run_program("r\t--no-console\t--system\tservices.exe", true);
            }
        }
        sounds.look(t);
        // Its process ends at once if the services it calls are not there yet.
        if (display().event_log == 1 && display().services == 3 && signalled(u"\\BaseNamedObjects\\SC_AutoStartComplete")) {
            display().event_log = 2;
            run_program("r\t--no-console\t--system\tsc.exe\tstart\tEventLog", true);
        }
        if (display().workstation == 1 && display().services == 3 && signalled(u"\\BaseNamedObjects\\SC_AutoStartComplete")) {
            display().workstation = 2;
            run_program("r\t--no-console\t--system\tsc.exe\tstart\tLanmanWorkstation", true);
        }
        if (display().scheduler == 1 && display().services == 3 && signalled(u"\\BaseNamedObjects\\SC_AutoStartComplete")) {
            display().scheduler = 2;
            scheduler = run_program("r\t--no-console\t--system\tnet.exe\tstart\tSchedule", true);  // ends when the service runs
        }
        if (scheduler > 0 && kill(scheduler, 0) != 0) {
            scheduler = -1;
            display().scheduler = 3;
        }
        if (logon > 0 && kill(logon, 0) != 0) {
            logon = -1;
            display().accounts = kAccountsReady;
        }
        if (display().theme == 1) {
            display().theme = 2;
            setenv("POCKETNT_THEME_LOADER", "1", 1);
            loader = run_program("r\t--no-console\trundll32.exe\tUXInit.dll,ThemesOnEarlyCreateSession", true);
            unsetenv("POCKETNT_THEME_LOADER");
        } else if (display().theme == 2 && (loader < 0 || kill(loader, 0) != 0)) {
            display().theme = 3;
        }
        // At most about 120 frames a second. What composing took is part of the time, but programs always get a moment to draw.
        if (!dirty.empty()) ::usleep(static_cast<useconds_t>(std::clamp<i64>(8000 - (now_us() - began), 1000, 8000)));
        bool rolling = false;
        if (session_has(SLOT_TOUCH)) {
            UserGuard g;
            rolling = touch_roll();
        }
        ev->wait(seen, rolling ? 12 : display().theme == 2 || display().services == 2 || logon > 0 || scheduler > 0 ? 10 : unwritten && path ? 50 : asleep ? 1000 : 250);
    }
}

// ---- input --------------------------------------------------------------------------------

// service: one that does not keep the session alive.
pid_t run_program(const std::string& line, bool service) {
    std::vector<std::string> args = {"pocketnt"};
    args.insert(args.end(), g_args.begin(), g_args.end());
    for (size_t at = line.find('\t'); at != std::string::npos;) {
        size_t next = line.find('\t', at + 1);
        args.push_back(line.substr(at + 1, next == std::string::npos ? next : next - at - 1));
        at = next;
    }
    if (args.size() == g_args.size() + 1) return -1;
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = fork();
    if (pid) return pid;
    for (int s : {SIGCHLD, SIGPIPE}) signal(s, SIG_DFL);
    int null = ::open("/dev/null", O_RDONLY);
    dup2(null, 0);
    if (service) {
        ::close(kLivenessFd);
        prctl(PR_SET_PDEATHSIG, SIGKILL);  // the host normally ends the services; this is for when it cannot
    }
    execv("/proc/self/exe", argv.data());
    _exit(127);
}

void take_line(const std::string& line, Client* from = nullptr) {
    if (line.empty()) return;
    if (line[0] == 'r') {
        int edge = 0;
        if (std::sscanf(line.c_str(), "r\tpntshell.exe\tedge\t%d", &edge) == 1) g_edge = edge;
        run_program(line);
        return;
    }
    if (line[0] == 'z' || line[0] == 'v') {
        if (!from) {  // for tests
            i32 w = 0, h = 0;
            UserGuard g;
            if (std::sscanf(line.c_str(), "z %d %d", &w, &h) == 2 && w >= 200 && h >= 200) own_screen(std::min(w, kScreenMost), std::min(h, kScreenMost));
            g_w = screen_w(), g_h = screen_h();
            return;
        }
        unsigned long long hwnd = 0;
        i32 w = 0, h = 0, dpi = 0;
        if (line[0] == 'z' ? std::sscanf(line.c_str(), "z %d %d %d", &w, &h, &dpi) < 2 : std::sscanf(line.c_str(), "v %llu %d %d %d", &hwnd, &w, &h, &dpi) < 3) return;
        {
            std::lock_guard lk(g_clients_mu);
            from->hidden = w <= 0 || h <= 0;
            if (!from->hidden) {
                from->w = std::clamp(w, 200, kScreenMost);
                from->h = std::clamp(h, 200, kScreenMost);
                if (dpi) from->dpi = static_cast<u32>(std::clamp(dpi, 96, 480));
            }
            from->view = hwnd;
            if (!from->known) from->known = from->fresh = true;
        }
        display().ev.notify_all();
        return;
    }
    if (from && line[0] == 'B') {
        unsigned state;
        if (std::sscanf(line.c_str(), "B %u", &state) == 1 && state < 4096 && (state & 255) <= 100)
            display().battery = state;
        return;
    }
    if (from && line[0] == 'H') {
        u32 hertz;
        UserGuard g;
        if (std::sscanf(line.c_str(), "H %u", &hertz) == 1) set_hertz(hertz);
        return;
    }
    if (from && line[0] == 'o') {
        std::lock_guard lk(g_clients_mu);
        if (from->icons.size() < 256) from->icons.push_back(line.substr(1));
        display().ev.notify_all();
        return;
    }
    if (from && line[0] == 'O') {
        std::lock_guard lk(g_clients_mu);
        if (from->pictures.size() < 32) from->pictures.push_back(line.substr(1));
        display().ev.notify_all();
        return;
    }
    if (from && line[0] == 'L') {
        std::lock_guard lk(g_clients_mu);
        from->lifts = true;
        return;
    }
    if (from && line[0] == 'W') {
        std::lock_guard lk(g_clients_mu);
        from->plans = true;
        display().ev.notify_all();
        return;
    }
    if (from && line[0] == 'C') {
        std::lock_guard lk(g_clients_mu);
        from->draws = from->draws_anew = true;
        display().ev.notify_all();
        return;
    }
    if (from && line[0] == 'S') {
        std::lock_guard lk(g_clients_mu);
        from->listens = true;
        display().ev.notify_all();
        return;
    }
    if (!ready()) {
        if (line[0] == 'p' || line[0] == 'I') {
            std::lock_guard lk(g_held_mu);
            g_held_clip = line;
        }
        return;
    }
    std::string held;
    {
        std::lock_guard lk(g_held_mu);
        std::swap(held, g_held_clip);
    }
    if (!held.empty() && line[0] != 'p' && line[0] != 'I') input_line(held);
    if (line[0] == 'x') {
        UserGuard g;
        if (Window* w = window(std::strtoull(line.c_str() + 1, nullptr, 10))) post_message(w, 0x112 /*WM_SYSCOMMAND*/, 0xF060 /*SC_CLOSE*/, 0);
        return;
    }
    if (line[0] == 'U') {
        unsigned what = 0;
        unsigned long long number = 0;
        if (std::sscanf(line.c_str(), "U %u %llu", &what, &number) != 2) return;
        UserGuard g;
        for (Window* w = desktop()->first_child(); w; w = w->next())
            if (w->cls && str(w->cls->name) == u"Shell_TrayWnd") return post_message(w, 0x8050 /*shell/taskbar.cpp: kCommand*/, what, number);
        return;
    }
    if (from && line[0] == 'G') {  // a program's GPU has gone: it finds out when it draws
        UserGuard g;
        for (Window* w = desktop()->first_child(); w; w = w->next())
            if (w->visible() && w->overlays) invalidate(w, nullptr, true, true);
        return;
    }
    // The input goes where the user is.
    if (from && std::strchr("fkctmwhFR", line[0])) {
        UserGuard g;
        if (line[0] == 'f') {
            if (Window* w = window(from->view); w && (w->style() & WS_MINIMIZE)) fit_later(w);
            bring_to_front(from->view);
        } else if (display().front != from->view) {
            if (line[0] == 'R' && line.ends_with(" 0")) return;
            unsigned buttons = 0;
            if (line[0] == 'm' && std::sscanf(line.c_str(), "m %*d %*d %u", &buttons) == 1 && !buttons) {  // a mouse that only passes
                from->passed = line;
                return;
            }
            bring_to_front(from->view);
        }
    }
    // Now it counts where the mouse is: the wheel turns what is there.
    if (from && !from->passed.empty()) {
        const std::string passed = std::exchange(from->passed, {});
        if (line[0] != 'm') input_line(passed);
    }
    // A window becomes the active one on its own thread, some time after it was asked to. Until then keys would go to another
    // program, whose window has just closed or was used before. A key that is let go counts wherever it is.
    if (from && from->view && std::strchr("kct", line[0]) && !(line[0] == 'k' && line.ends_with(" 0"))) {
        for (int tries = 0;; ++tries) {
            {
                UserGuard g;
                if (!window(from->view) || tries == 100) return;
                if (has_keyboard(from->view)) break;
                if (tries % 20 == 0) bring_to_front(from->view);
            }
            ::usleep(5000);
        }
    }
    if (line[0] != 'f') input_line(line);
}

void follow_input_file(std::string p) {
    off_t pos = 0;  // for a plain file: what has been read; it is followed as it grows
    for (;;) {
        int fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            ::usleep(200000);
            continue;
        }
        struct stat st {};
        bool plain = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
        if (plain) ::lseek(fd, pos, SEEK_SET);
        std::string line;
        char buf[512];
        ssize_t n;
        while ((n = ::read(fd, buf, sizeof buf)) > 0)
            for (ssize_t i = 0; i < n; ++i) {
                if (plain) ++pos;
                if (buf[i] == '\n') {
                    take_line(line);
                    line.clear();
                } else {
                    line.push_back(buf[i]);
                }
            }
        ::close(fd);
        if (!line.empty()) {
            if (plain) pos -= static_cast<off_t>(line.size());  // its end is still to come
            else take_line(line);
        }
        ::usleep(30000);
    }
}

bool send_memory(Client& c, const std::string& line, int memory) {
    std::string s = line + "\n";
    iovec io{s.data(), s.size()};
    char ctl[CMSG_SPACE(sizeof(int))] = {};
    msghdr m{};
    m.msg_iov = &io;
    m.msg_iovlen = 1;
    m.msg_control = ctl;
    m.msg_controllen = sizeof ctl;
    cmsghdr* k = CMSG_FIRSTHDR(&m);
    k->cmsg_level = SOL_SOCKET;
    k->cmsg_type = SCM_RIGHTS;
    k->cmsg_len = CMSG_LEN(sizeof(int));
    std::memcpy(CMSG_DATA(k), &memory, sizeof memory);
    return ::sendmsg(c.fd, &m, MSG_NOSIGNAL) == static_cast<ssize_t>(s.size());
}

bool send_frame(Client& c, int memory, i32 w, i32 h) {
    return send_memory(c, numbers('f', {w, h, w * 4, static_cast<i32>(kFrameHeader)}), memory);
}

void serve(std::shared_ptr<Client> c) {
    std::string line;
    char buf[4096];
    ssize_t k;
    bool fingers = false;
    while ((k = ::recv(c->fd, buf, sizeof buf, 0)) > 0)
        for (ssize_t i = 0; i < k; ++i) {
            if (buf[i] == '\n') {
                fingers = fingers || line[0] == 'F';
                take_line(line, c.get());
                line.clear();
            } else {
                line.push_back(buf[i]);
            }
        }
    if (fingers) {
        UserGuard g;
        touch_cancel();
    }
    {
        std::lock_guard lk(g_clients_mu);
        c->gone = true;
    }
    display().ev.notify_all();
}

void accept_all(int listener) {
    for (;;) {
        int fd = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
        if (fd < 0) {
            ::usleep(100000);
            continue;
        }
        if (!same_user(fd)) {
            ::close(fd);
            continue;
        }
        auto c = std::make_shared<Client>();
        c->fd = fd;
        {
            std::lock_guard lk(g_clients_mu);
            g_clients.push_back(c);
        }
        std::thread(serve, c).detach();
    }
}

}  // namespace

void keep_look(Window* w) {
    w->look.clear();
    if (!display().plans) return;  // nobody shows it
    // The holes for what the browser's GPU draws would be all there is to see of such a program. The page has its picture.
    std::string gpu;
    if (w->overlays) add_layers(w, w->rect(), gpu);
    if (!gpu.empty()) return;
    w->look_w = 416, w->look_h = 248;  // twice as large as on the page (web/ui/Preview.vue), for a screen of 200 %
    look_of(w, w->look_w, w->look_h, w->look);
}

bool want_services() {
    if (fcntl(kLivenessFd, F_GETFD) < 0) return false;
    u32 none = 0;
    if (display().services.compare_exchange_strong(none, 1)) display().ev.notify_all();
    return true;
}

void want_workstation() {
    u32 none = 0;
    if (display().workstation.compare_exchange_strong(none, 1)) display().ev.notify_all();
}

bool want_scheduler() {
    u32 none = 0;
    if (display().scheduler.compare_exchange_strong(none, 1)) display().ev.notify_all();
    return display().scheduler == 3;
}

void want_event_log() {
    u32 none = 0;
    if (display().event_log.compare_exchange_strong(none, 1)) display().ev.notify_all();
}

bool tell_display(const std::string& text) {
    if (text.size() >= sizeof display().message) return false;
    for (int tries = 0; display().said; ++tries) {
        if (tries > 200) return false;
        ::usleep(5000);
    }
    UserGuard g;
    if (display().said) return false;
    std::memcpy(display().message, text.c_str(), text.size() + 1);
    display().said = 1;
    display().ev.notify_all();
    return true;
}

void end_session(bool restart) {
    display().ending = restart ? 2 : 1;
    display().ev.notify_all();
}

bool theme_loader() { return std::getenv("POCKETNT_THEME_LOADER") != nullptr; }

void want_theme() {
    if (fcntl(kLivenessFd, F_GETFD) < 0) return;  // the loader itself, or a service
    for (auto* f : {u"\\SystemRoot\\System32\\UXInit.dll", u"\\SystemRoot\\System32\\rundll32.exe",
                    u"\\SystemRoot\\Resources\\Themes\\aero\\aero.msstyles"}) {
        ResolvedPath rp;
        if (!nt_success(resolve_nt_path(f, rp)) || !rp.exists) return;
    }
    u32 none = 0;
    if (display().theme.compare_exchange_strong(none, 1)) display().ev.notify_all();
    u64 until = now_ms() + 15000;
    while (display().theme != 3 && now_ms() < until) ::usleep(4000);
}

void host_main(int liveness, int liveness_write, int w, int h, const std::string& socket,
               const std::vector<std::string>& kernel_args) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, SIG_IGN);  // started programs are reaped automatically
    signal(SIGINT, SIG_IGN);
    trap_report_init();
    g_w = w;
    g_h = h;
    g_args = kernel_args;
    g_frame = static_cast<u8*>(mmap(nullptr, kFrameSize, PROT_READ | PROT_WRITE, MAP_SHARED, kFrameFd, 0));
    if (g_frame == MAP_FAILED) fatal("cannot map the frame: %s", strerror(errno));
    auto* fh = reinterpret_cast<FrameHeader*>(g_frame);
    fh->magic = 0x46544E50;  // 'PNTF'
    fh->width = static_cast<u32>(w);
    fh->height = static_cast<u32>(h);
    fh->stride = static_cast<u32>(w * 4);
    std::thread([] { keep_time(g_time_step); }).detach();
    if (!socket.empty()) {
        // Programs inherit the write end of the liveness pipe; this host stays for the display.
        if (liveness_write != kLivenessFd) {
            dup2(liveness_write, kLivenessFd);
            ::close(liveness_write);
        }
        fcntl(liveness, F_SETFD, FD_CLOEXEC);
        int s = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        std::strncpy(a.sun_path + 1, socket.c_str(), sizeof a.sun_path - 2);
        socklen_t len = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + std::min(socket.size(), sizeof a.sun_path - 2));
        if (s < 0 || ::bind(s, reinterpret_cast<sockaddr*>(&a), len) != 0 || ::listen(s, 4) != 0)
            fatal("session socket %s: %s", socket.c_str(), strerror(errno));
        std::thread(accept_all, s).detach();
        compose_loop(false);
    }
    if (const char* in = std::getenv("POCKETNT_INPUT")) std::thread(follow_input_file, std::string(in)).detach();
    std::thread([liveness, launcher = getppid()] {
        char b;
        while (::read(liveness, &b, 1) < 0 && errno == EINTR) {}
        // The first program and all it started are gone. What the services started for the user
        // stays as long as it shows a window, and has a while to come up with one.
        for (u64 until = now_ms() + 10000; now_ms() < until; ::usleep(100000)) {
            std::vector<u32> left = ke::user_programs();
            if (left.empty() || getppid() != launcher) break;
            UserGuard g;
            for (Window* w = desktop()->first_child(); w; w = w->next())
                if (w->visible() && std::find(left.begin(), left.end(), w->pid) != left.end()) until = now_ms() + 10000;
        }
        ke::kill_all();  // the services
        _exit(0);
    }).detach();
    compose_loop(true);
}

}  // namespace pn::win32k
