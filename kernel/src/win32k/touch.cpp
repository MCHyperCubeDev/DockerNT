// Fingers on a touch screen. Each is a pointer of its own, whose messages (WM_POINTER*) go to the window it came down on.
// What a program leaves to DefWindowProc becomes what programs without fingers know: WM_TOUCH for a window that asked for it,
// else WM_GESTURE, and what is left of that clicks, the wheel, and drags with the left button. As Windows does, except that
// two fingers tapping are a right click, and that a finger turns into the mouse at once where only the mouse will do: on a
// window's frame, in menus, and while a program has the mouse to itself.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../boot.hpp"
#include "../registry.hpp"
#include "../syscall.hpp"
#include "window.hpp"

namespace pn::win32k {

namespace {

constexpr u32 WM_GESTURE = 0x119, WM_TOUCH = 0x240, WM_POINTERACTIVATE = 0x24B;
// POINTER_FLAG_*, the low half of which is also the high half of a message's wParam
constexpr u32 kNew = 1, kInRange = 2, kInContact = 4, kFirstButton = 0x10, kPrimary = 0x2000, kConfidence = 0x4000, kCanceled = 0x8000,
              kDown = 0x10000, kUpdate = 0x20000, kUp = 0x40000;
constexpr u32 kHold = 500;               // ms after which a finger that has not moved holds
constexpr u64 kByFinger = 0xFF515780;    // the extra information of a mouse message that a finger made
constexpr u64 kDevice = 0x10021;         // the touch screen's handle
constexpr u32 PT_POINTER = 1, PT_TOUCH = 2;
constexpr u32 kMost = 10;
constexpr bool kHandles = false;  // for now

struct Contact {
    enum Mode : u8 { Pointer, Mouse, Ignored } mode = Pointer;
    u32 outside = 0, id = 0, tid = 0;
    u64 hwnd = 0;  // once its thread has said which window it is
    bool lifted = false, primary = false;
    i32 x = 0, y = 0;
};

// The fingers that programs do not care for themselves.
struct Gesture {
    enum Doing : u8 { Nothing, Waiting, Scrolling, Two, TwoScrolling, Zooming } doing = Nothing;
    struct At {
        u32 id;
        i32 x, y;
    };
    svector<At> fingers;
    u64 hwnd = 0;
    bool drag = false, sideways = false;
    bool by_program = false;  // it takes the gestures
    bool unwanted = false;    // the last one came to DefWindowProc
    i32 x0 = 0, y0 = 0, x = 0, y = 0;  // where it began and is, between the fingers
    u32 began = 0, at = 0;             // ms, by the screen's clock
    double span0 = 0, span = 0;
    double left_x = 0, left_y = 0, left_zoom = 0;  // too little yet for the wheel
    double speed = 0;                              // pixels a ms, for when it is let go
    u32 number = 0;
    // The last tap, to have the second of a double click where the first was.
    u32 tap_at = 0;
    i32 tap_x = 0, tap_y = 0;
    // What rolls on
    bool rolling = false;
    u64 rolled = 0;
};

struct Touch {
    svector<Contact> contacts;
    u32 next_id = 1, frame = 0;
    Gesture g;
    svector<u64> inputs;   // the handles, HTOUCHINPUT and HGESTUREINFO, that are not closed: user32 looks for them where windows are
    svector<u64> windows;  // that want WM_TOUCH
    svector<u64> listeners;  // windows that want to know when the touch screen comes or goes
};
Touch& touch() { return shared_state<Touch>(SLOT_TOUCH); }

Contact* contact(u32 id) {
    for (auto& t : touch().contacts)
        if (t.id == id) return &t;
    return nullptr;
}
void forget(u32 id) {
    std::erase_if(touch().contacts, [&](auto& t) { return t.id == id; });
}

u32 flags_of(const Msg& m) {
    u32 f = static_cast<u32>(m.wParam >> 16) & 0xFFFF;
    if (m.message == WM_POINTERDOWN || m.message == WM_POINTERENTER) f |= kDown;
    else if (m.message == WM_POINTERUPDATE) f |= kUpdate;
    else f |= kUp;
    return f;
}

u64 point(i32 x, i32 y) { return u64(u32(x) & 0xFFFF) | (u64(u32(y) & 0xFFFF) << 16); }

void as_mouse(const Msg& m) {
    if (m.message == WM_POINTERDOWN) mouse_input(m.x, m.y, 0);
    mouse_input(m.x, m.y, m.message == WM_POINTERUP ? 0 : 1);
}

// Takes what a finger did, and nobody has looked at, out of a queue.
std::vector<Msg> take_waiting(Queue& q, u32 id) {
    std::vector<Msg> out;
    for (auto it = q.input.begin(); it != q.input.end();) {
        if (pointer_message(it->message) && it->raw && (it->wParam & 0xFFFF) == id) {
            out.push_back(*it);
            it = q.input.erase(it);
        } else {
            ++it;
        }
    }
    return out;
}

// The finger is the mouse from now on. `down`: its first message, if the mouse has not been pressed for it.
void become_mouse(Queue& q, u32 id, const Msg* down) {
    Contact* t = contact(id);
    if (!t) return;
    t->mode = Contact::Mouse;
    const bool lifted = t->lifted;
    const std::vector<Msg> rest = take_waiting(q, id);
    if (down) as_mouse(*down);
    for (auto& m : rest) as_mouse(m);
    if (lifted) forget(id);
}

// The messages about this finger that a thread has seen, for GetPointerInfo.
const Msg* seen_finger(Queue& q, u32 id) {
    for (auto& m : q.fingers)
        if ((m.wParam & 0xFFFF) == id) return &m;
    return nullptr;
}

// The object of a handle: the handle, then what is asked for.
template <typename T>
T* input_of(u64 h, u8 type) {
    const u64 o = handle_object(h, type);
    return o ? gp<T>(o + 0x10) : nullptr;
}

bool close_input(u64 h, u8 type) {
    const u64 o = handle_object(h, type);
    if (!o) return false;
    handle_free(h);
    heap_free(o);
    std::erase(touch().inputs, h);
    return true;
}

template <typename T>
u64 keep_input(Call& c, const T& what, u8 type) {
    auto& all = touch().inputs;
    if (all.size() >= 256)  // of a program that never closes them
        if (const u64 h = all.front(); !close_input(h, TYPE_TOUCHINPUT)) close_input(h, TYPE_GESTUREINFO);
    const u64 o = heap_alloc(0x10 + sizeof what);
    *gp<T>(o + 0x10) = what;
    const u64 h = handle_alloc(type, o, static_cast<u32>(c.th->tid));
    all.push_back(h);
    return h;
}

bool wants_touch(u64 hwnd) {
    auto& w = touch().windows;
    return std::find(w.begin(), w.end(), hwnd) != w.end();
}

struct TouchInput {  // TOUCHINPUT
    i32 x, y;        // hundredths of a pixel
    u64 source;
    u32 id, flags, mask, time;
    u64 extra;
    u32 wide, high;
};
static_assert(sizeof(TouchInput) == 48);

struct GestureInfo {  // GESTUREINFO
    u32 size, flags, id, pad;
    u64 hwnd;
    i16 x, y;
    u32 instance, sequence, pad2;
    u64 arguments;
    u32 extra, pad3;
};
static_assert(sizeof(GestureInfo) == 56);
constexpr u32 kBegin = 1, kEnd = 4;  // GF_*
enum : u32 { GID_ZOOM = 3, GID_PAN = 4, GID_TWOFINGERTAP = 6 };

// Offers a gesture to the window and those it is in. False when none of them wants it.
bool tell_gesture(Call& c, u64 hwnd, u32 id, u32 flags, i32 x, i32 y, u64 arguments) {
    if (!kHandles) return false;
    for (int guard = 0; guard < 32; ++guard) {
        Window* w = window(hwnd);
        if (!w || w->tid != static_cast<u32>(c.th->tid)) return false;
        GestureInfo info{};
        info.size = sizeof info;
        info.flags = flags;
        info.id = id;
        info.hwnd = hwnd;
        info.x = static_cast<i16>(x);
        info.y = static_cast<i16>(y);
        info.instance = info.sequence = touch().g.number;
        info.arguments = arguments;
        const u64 h = keep_input(c, info, TYPE_GESTUREINFO);
        const u64 parent = w->child() && w->parent() ? w->parent()->hwnd : 0;
        touch().g.unwanted = false;
        send_message(c, w, WM_GESTURE, id, h);
        close_input(h, TYPE_GESTUREINFO);
        if (!touch().g.unwanted) return true;
        if (!parent || parent == desktop()->hwnd) return false;
        hwnd = parent;
    }
    return false;
}

void click(i32 x, i32 y, u32 button) {
    mouse_input(x, y, 0);
    mouse_input(x, y, button);
    mouse_input(x, y, 0);
}

// Moves the content along with the finger: the wheel turned away moves it down. A line of text is about 18 pixels high and
// scrolls by a third of a notch.
void scroll(Gesture& g, double dx, double dy) {
    constexpr i32 kTick = 10;
    const double step = 4.5 * dp(96) / 96;
    (g.sideways ? g.left_x : g.left_y) += g.sideways ? dx : dy;
    const i32 nx = static_cast<i32>(g.left_x / step), ny = static_cast<i32>(g.left_y / step);
    g.left_x -= nx * step;
    g.left_y -= ny * step;
    if (ny) wheel_input(ny * kTick, false, false);
    if (nx) wheel_input(-nx * kTick, true, false);
}

void measure(const Gesture& g, i32& x, i32& y, double& span) {
    double sx = 0, sy = 0;
    for (auto& f : g.fingers) sx += f.x, sy += f.y;
    x = static_cast<i32>(std::lround(sx / static_cast<double>(g.fingers.size())));
    y = static_cast<i32>(std::lround(sy / static_cast<double>(g.fingers.size())));
    span = g.fingers.size() < 2 ? 0 : std::hypot(g.fingers[0].x - g.fingers[1].x, g.fingers[0].y - g.fingers[1].y);
}

void finger_came(Call& c, Window* w, const Msg& m, u32 id) {
    Gesture& g = touch().g;
    if (flags_of(m) & kPrimary) {
        const u32 number = g.number, tap_at = g.tap_at;
        const i32 tap_x = g.tap_x, tap_y = g.tap_y;
        g = Gesture{};
        g.number = number + 1, g.tap_at = tap_at, g.tap_x = tap_x, g.tap_y = tap_y;
        g.doing = Gesture::Waiting;
        g.hwnd = w->hwnd;
        g.x0 = g.x = m.x, g.y0 = g.y = m.y;
        g.began = g.at = m.finger.at;
        g.fingers.push_back({id, m.x, m.y});
        // What is there says what a finger does.
        const u64 h = w->hwnd;
        mouse_input(m.x, m.y, 0);
        send_message(c, w, 0x20 /*WM_SETCURSOR*/, h, 1 | 0x200u << 16);
        if (Window* still = window(h)) touch().g.drag = drags(still, 1);
        return;
    }
    Window* first = window(g.hwnd);
    if (g.doing == Gesture::Nothing || !first || first->top() != w->top() || g.fingers.size() >= 2) return;
    g.fingers.push_back({id, m.x, m.y});
    if (g.doing == Gesture::Scrolling && g.by_program) tell_gesture(c, g.hwnd, GID_PAN, kEnd, g.x, g.y, 0);
    touch().g.doing = Gesture::Two;
    measure(g, g.x, g.y, g.span);
    g.x0 = g.x, g.y0 = g.y, g.span0 = g.span;
}

void finger_moved(Call& c, Queue& q, const Msg& m, u32 id) {
    Gesture& g = touch().g;
    auto f = std::find_if(g.fingers.begin(), g.fingers.end(), [&](auto& k) { return k.id == id; });
    if (f == g.fingers.end()) return;
    f->x = m.x, f->y = m.y;
    if (g.doing == Gesture::Nothing) return;
    i32 x, y;
    double span;
    measure(g, x, y, span);
    const double far = std::hypot(x - g.x0, y - g.y0);
    bool begins = false;
    if (g.doing == Gesture::Waiting) {
        if (far <= dp(10)) return;
        if (g.drag || g.at - g.began >= kHold || m.finger.at - g.began >= kHold) {
            g.doing = Gesture::Nothing;
            Msg down = m;
            down.message = WM_POINTERDOWN;
            down.x = g.x0, down.y = g.y0;
            as_mouse(down);
            as_mouse(m);
            become_mouse(q, id, nullptr);
            return;
        }
        g.doing = Gesture::Scrolling;
        begins = true;
    } else if (g.doing == Gesture::Two) {
        if (std::abs(span - g.span0) > dp(20)) g.doing = Gesture::Zooming;
        else if (far > dp(10)) g.doing = Gesture::TwoScrolling;
        else return;
        begins = true;
    }
    if (begins) {
        g.sideways = std::abs(x - g.x0) > std::abs(y - g.y0);
        g.left_x = g.left_y = g.left_zoom = g.speed = 0;
        g.x = g.x0, g.y = g.y0, g.span = g.span0;
    }
    const bool zooms = g.doing == Gesture::Zooming;
    const u64 distance = static_cast<u64>(span);
    if (begins || g.by_program) {
        const u64 h = g.hwnd;
        const bool taken = tell_gesture(c, h, zooms ? GID_ZOOM : GID_PAN, begins ? kBegin : 0, x, y, distance);
        touch().g.by_program = taken;
    }
    if (!g.by_program && zooms) {
        // A notch of the wheel is a tenth more. Programs without a finer one want whole notches.
        g.left_zoom += std::log(std::max(span, 1.0) / std::max(g.span, 1.0)) / std::log(1.1);
        const i32 notches = static_cast<i32>(g.left_zoom);
        g.left_zoom -= notches;
        if (notches) wheel_input(notches * 120, false, true);
    } else if (!g.by_program) {
        scroll(g, x - g.x, y - g.y);
        const u32 ms = std::max<u32>(m.finger.at - g.at, 1);
        const double now = static_cast<double>(g.sideways ? x - g.x : y - g.y) / ms, much = std::min(1.0, ms / 30.0);
        g.speed += (now - g.speed) * much;
    }
    g.x = x, g.y = y, g.span = span, g.at = m.finger.at;
}

void finger_went(Call& c, const Msg& m, u32 id) {
    Gesture& g = touch().g;
    const bool known = std::any_of(g.fingers.begin(), g.fingers.end(), [&](auto& k) { return k.id == id; });
    if (!known) return;
    const bool canceled = flags_of(m) & kCanceled;
    const Gesture::Doing was = g.doing;
    g.doing = Gesture::Nothing;  // a second finger that stays does nothing by itself
    std::erase_if(g.fingers, [&](auto& k) { return k.id == id; });
    const u32 lasted = m.finger.at - g.began;
    if (was == Gesture::Nothing) return;
    if (g.by_program) {
        tell_gesture(c, g.hwnd, was == Gesture::Zooming ? GID_ZOOM : GID_PAN, kEnd, g.x, g.y, 0);
        touch().g.by_program = false;
        return;
    }
    if (canceled) return;
    if (was == Gesture::Waiting) {
        if (lasted >= kHold) {
            click(g.x0, g.y0, 2);
            return;
        }
        i32 x = g.x0, y = g.y0;
        if (m.finger.at - g.tap_at < 500 && std::hypot(x - g.tap_x, y - g.tap_y) < dp(24)) x = g.tap_x, y = g.tap_y;
        g.tap_at = m.finger.at, g.tap_x = x, g.tap_y = y;
        click(x, y, 1);
    } else if (was == Gesture::Two && lasted < kHold) {
        if (!tell_gesture(c, g.hwnd, GID_TWOFINGERTAP, 0, g.x0, g.y0, static_cast<u64>(g.span0))) click(g.x0, g.y0, 2);
    } else if ((was == Gesture::Scrolling || was == Gesture::TwoScrolling) && m.finger.at - g.at < 60 && std::abs(g.speed) > 0.2) {
        g.rolling = true;
        g.rolled = now_ms();
        display().ev.notify_all();  // the host moves it on
    }
}

// WM_TOUCH, and the mouse for the first finger, for a window that asked for it.
void tell_touch(Call& c, Window* w, const Msg& m, u32 id) {
    const u32 f = flags_of(m);
    TouchInput t{};
    t.x = m.x * 100, t.y = m.y * 100;
    t.source = kDevice;
    t.id = id;
    t.flags = (m.message == WM_POINTERDOWN ? 2 | 8 : m.message == WM_POINTERUP ? 4 : 1 | 8) | (f & kPrimary ? 0x10 : 0);
    t.mask = 1 | 4;  // the time and the size are there
    t.time = m.time;
    t.wide = m.finger.wide * 100u, t.high = m.finger.high * 100u;
    const u64 hwnd = w->hwnd;
    send_message(c, w, WM_TOUCH, 1, keep_input(c, t, TYPE_TOUCHINPUT));
    if (!(f & kPrimary) || !window(hwnd)) return;
    if (m.message == WM_POINTERDOWN) mouse_input(m.x, m.y, 0, kByFinger);
    mouse_input(m.x, m.y, m.message == WM_POINTERUP ? 0 : 1, kByFinger);
}

}  // namespace

// ---- what comes in ------------------------------------------------------------------------

void touch_points(u32 most) {
    Input& in = input_state();
    const bool there = in.touch_points != 0;
    in.touch_points = std::min(most, kMost);
    // Where user32 looks for SM_DIGITIZER and SM_MAXIMUMTOUCHES, and other programs, too.
    if (std::shared_ptr<RegNode> key; nt_success(reg_open(u"\\REGISTRY\\MACHINE\\SOFTWARE\\Microsoft\\Windows\\Tablet PC", false, key)) && key) {
        const u32 values[] = {in.touch_points ? 1u : 0u, in.touch_points ? 0xC1u : 0u, in.touch_points};  // a touch screen, for several fingers, ready
        const char16_t* const names[] = {u"IsTabletPC", u"DeviceKind", u"MaximumTouchPoints"};
        for (int i = 0; i < 3; ++i) reg_set_value(*key, names[i], reg::REG_DWORD, reinterpret_cast<const u8*>(&values[i]), 4);
    }
    if (there != (in.touch_points != 0))
        for (u64 h : touch().listeners)
            if (Window* w = window(h)) post_message(w, 0x238 /*WM_POINTERDEVICECHANGE*/, there ? 2 : 1 /*it has gone, come*/, kDevice);
}

void touch_stop_rolling() {
    if (session_has(SLOT_TOUCH)) touch().g.rolling = false;
}

bool touch_roll() {
    Gesture& g = touch().g;
    if (!g.rolling) return false;
    const u64 t = now_ms();
    const double ms = static_cast<double>(std::min<u64>(t - g.rolled, 100));
    g.rolled = t;
    scroll(g, g.speed * ms, g.speed * ms);
    g.speed *= std::exp(-ms / 325);
    return g.rolling = std::abs(g.speed) > 0.04;
}

static void finger(u32 outside, i32 x, i32 y, u32 state, Finger how) {
    Touch& all = touch();
    auto find = [&]() -> Contact* {
        for (auto& t : all.contacts)
            if (t.outside == outside && !t.lifted) return &t;
        return nullptr;
    };
    Contact* t = find();
    x = std::clamp(x, 0, screen_w() - 1);
    y = std::clamp(y, 0, screen_h() - 1);
    if (state == 1) {
        if (t) finger(outside, t->x, t->y, 4, how);  // we were not told that it went
        std::erase_if(all.contacts, [](auto& k) { return k.lifted && !find_queue(k.tid); });
        while (all.contacts.size() >= 4 * kMost) all.contacts.erase(all.contacts.begin());
        Contact n;
        n.outside = outside;
        n.id = all.next_id;
        all.next_id = all.next_id % 0xFFFF + 1;
        n.primary = std::none_of(all.contacts.begin(), all.contacts.end(), [](auto& k) { return !k.lifted; });
        const bool mouse = std::any_of(all.contacts.begin(), all.contacts.end(), [](auto& k) { return !k.lifted && k.mode == Contact::Mouse; });
        Window* w = window_from_point(x, y);
        if (n.primary) {
            all.g.rolling = false;
            if ((w && w->server_proc) || window(input_state().capture)) n.mode = Contact::Mouse;
        }
        if (mouse || (n.mode == Contact::Pointer && (!w || !w->tid))) n.mode = Contact::Ignored;
        n.tid = w ? w->tid : 0;
        all.contacts.push_back(n);
        t = &all.contacts.back();
    }
    if (!t) return;
    t->x = x, t->y = y;
    if (state >= 3) t->lifted = true;
    const u32 id = t->id;
    Msg m;
    m.message = state == 1 ? WM_POINTERDOWN : state == 2 ? WM_POINTERUPDATE : WM_POINTERUP;
    const u32 flags = kConfidence | (t->primary ? kPrimary : 0) | (state < 3 ? kInRange | kInContact | kFirstButton : 0) | (state == 1 ? kNew : 0) |
                      (state == 4 ? kCanceled : 0);
    m.wParam = id | u64(flags) << 16;
    m.lParam = point(x, y);
    m.time = static_cast<u32>(now_ms());
    m.x = x, m.y = y;
    m.raw = true;
    m.finger = how;
    input_state().last_input = now_ms();
    if (t->mode == Contact::Mouse) as_mouse(m);
    if (t->mode != Contact::Pointer) {
        if (state >= 3) forget(id);
        return;
    }
    Queue* q = find_queue(t->tid);
    if (!q) {
        if (state >= 3) forget(id);
        return;
    }
    if (state == 2)  // moves run together
        for (auto it = q->input.rbegin(); it != q->input.rend() && it->raw && it->message == WM_POINTERUPDATE; ++it)
            if ((it->wParam & 0xFFFF) == id) {
                *it = m;
                return;
            }
    q->input.push_back(m);
    q->notify(0x4);
}

void touch_line(const char* a) {
    unsigned at = 0;
    int used = 0;
    if (std::sscanf(a, "%u%n", &at, &used) != 1) return;
    const u32 frame = ++touch().frame;
    unsigned n, state, wide, high, press;
    int x, y;
    while (a += used, std::sscanf(a, "%u %d %d %u %u %u %u%n", &n, &x, &y, &state, &wide, &high, &press, &used) == 7)
        if (state >= 1 && state <= 4)
            finger(n, x, y, state, {frame, at, static_cast<u16>(std::min(wide, 9999u)), static_cast<u16>(std::min(high, 9999u)), static_cast<u16>(std::min(press, 1024u))});
}

void touch_cancel() {
    std::vector<Contact> left;
    for (auto& t : touch().contacts)
        if (!t.lifted) left.push_back(t);
    for (auto& t : left) finger(t.outside, t.x, t.y, 4, Finger{++touch().frame, static_cast<u32>(now_ms())});
}

// ---- in the window's thread ---------------------------------------------------------------

void touch_retrieved(Queue& q, const Msg& m) {
    const u32 id = m.wParam & 0xFFFF;
    if (m.message == WM_POINTERDOWN) std::erase_if(q.fingers, [](auto& k) { return k.message == WM_POINTERLEAVE; });
    std::erase_if(q.fingers, [&](auto& k) { return (k.wParam & 0xFFFF) == id; });
    q.fingers.push_back(m);
}

bool resolve_pointer(Call& c, Queue& q, Msg& m) {
    m.raw = false;
    const u32 id = m.wParam & 0xFFFF;
    const bool up = m.message == WM_POINTERUP;
    Contact* t = contact(id);
    if (!t) return false;
    if (t->mode == Contact::Mouse) {
        as_mouse(m);
        if (up) forget(id);
        return false;
    }
    if (m.message != WM_POINTERDOWN) {
        Window* w = window(t->hwnd);
        if (t->mode == Contact::Ignored || !w || w->tid != q.tid) {
            if (up) forget(id);
            return false;
        }
        m.hwnd = w->hwnd;
        if (up) forget(id);
        touch_retrieved(q, m);
        return true;
    }
    Window* w = window_from_point(m.x, m.y);
    if (!w || !w->tid) {
        t->mode = Contact::Ignored;
        return false;
    }
    if (w->tid != q.tid) {  // another window has come there
        Queue* o = find_queue(w->tid);
        if (!o) {
            t->mode = Contact::Ignored;
            return false;
        }
        t->tid = w->tid;
        m.raw = true;
        o->input.push_back(m);
        for (auto& k : take_waiting(q, id)) o->input.push_back(k);
        o->notify(0x4);
        return false;
    }
    u64 hit = 1;
    const bool mouse = !enabled(w) || (t->primary && q.capture);
    if (!mouse && !ask_hit(c, q, w, m.x, m.y, hit)) {
        if ((t = contact(id))) t->mode = Contact::Ignored;
        return false;
    }
    if (mouse || hit != 1) {  // the frame, or a window that a dialog keeps from being used
        if ((t = contact(id)) && !t->primary) t->mode = Contact::Ignored;
        else become_mouse(q, id, &m);
        return false;
    }
    const u64 hwnd = w->hwnd;
    m.hwnd = hwnd;
    touch_retrieved(q, m);
    if (Window* top = w->top(); q.active != top->hwnd || foreground_thread() != q.tid) {
        const u64 r = send_message(c, w, WM_POINTERACTIVATE, id | hit << 16, top->hwnd);
        if ((w = window(hwnd)) && (r <= 2)) activate(&c, w->top(), true);
        if (r == 2 || r == 4) {  // PA_ACTIVATE and PA_NOACTIVATE, and the finger is not to be told of
            if ((t = contact(id))) t->mode = Contact::Ignored;
            return false;
        }
    }
    if ((w = window(hwnd))) send_message(c, w, WM_POINTERENTER, m.wParam, m.lParam);
    if (!(t = contact(id))) return false;
    if (!window(hwnd)) {
        t->mode = Contact::Ignored;
        return false;
    }
    t->hwnd = hwnd;
    return true;
}

u64 default_pointer(Call& c, Window* w, u32 msg, u64 wp, u64 lp) {
    if (msg == WM_TOUCH) {
        close_input(lp, TYPE_TOUCHINPUT);
        return 0;
    }
    if (msg == WM_GESTURE) {
        touch().g.unwanted = true;
        return 0;
    }
    if (msg == WM_POINTERACTIVATE) return send_message(c, w, 0x21 /*WM_MOUSEACTIVATE*/, lp, (wp >> 16 & 0xFFFF) | 0x201u << 16);
    Queue& q = queue_of(w->tid);
    const u32 id = wp & 0xFFFF;
    const Msg* seen = w->tid == static_cast<u32>(c.th->tid) ? seen_finger(q, id) : nullptr;
    if (!seen || seen->message != msg) return 0;
    const Msg m = *seen;
    if (kHandles && wants_touch(w->hwnd)) tell_touch(c, w, m, id);
    else if (msg == WM_POINTERDOWN) finger_came(c, w, m, id);
    else if (msg == WM_POINTERUPDATE) finger_moved(c, q, m, id);
    else finger_went(c, m, id);
    return 0;
}

// ---- what programs ask --------------------------------------------------------------------

namespace {

struct PointerInfo {  // POINTER_INFO, and what POINTER_TOUCH_INFO adds
    u32 type, id, frame, flags;
    u64 device, hwnd;
    i32 x, y, hx, hy, raw_x, raw_y, raw_hx, raw_hy;
    u32 time, history;
    i32 data;
    u32 keys;
    u64 counter;
    u32 change, pad;
    // POINTER_TOUCH_INFO
    u32 touch_flags, touch_mask;
    Rect contact, raw_contact;
    u32 orientation, pressure;
};
static_assert(sizeof(PointerInfo) == 144);
constexpr u64 kPointerSize = 96;

i32 himetric(i32 px) { return static_cast<i32>(i64(px) * 2540 / static_cast<i32>(system_dpi())); }

PointerInfo info_of(const Msg& m) {
    PointerInfo p{};
    p.type = PT_TOUCH;
    p.id = m.wParam & 0xFFFF;
    p.frame = m.finger.frame;
    p.flags = flags_of(m);
    p.device = kDevice;
    p.hwnd = m.hwnd;
    p.x = p.raw_x = m.x, p.y = p.raw_y = m.y;
    p.hx = p.raw_hx = himetric(m.x), p.hy = p.raw_hy = himetric(m.y);
    p.time = m.time;
    p.history = 1;
    const u32 mods = key_modifiers();
    p.keys = ((mods & 1) ? 4 : 0) | ((mods & 2) ? 8 : 0);  // POINTER_MOD_SHIFT, POINTER_MOD_CTRL
    p.counter = performance_counter() - (static_cast<u32>(now_ms()) - m.time) * (performance_frequency() / 1000);
    p.change = m.message == WM_POINTERDOWN ? 1 : m.message == WM_POINTERUP ? 2 : 0;  // the first button's
    p.touch_mask = 1 | 4;  // the contact area and the pressure
    p.contact = {m.x - m.finger.wide / 2, m.y - m.finger.high / 2, m.x + (m.finger.wide + 1) / 2, m.y + (m.finger.high + 1) / 2};
    p.raw_contact = p.contact;
    p.pressure = m.finger.press;
    return p;
}

u64 refuse(Call& c, u32 error) {
    set_last_error(c, error);
    return 0;
}

}  // namespace

// NtUserGetPointerInfoList(id, type, history, frame, size of one, *entries, *pointers, out). With history the entries are the
// messages that ran together, of which only the last is kept. With frame there are also the other fingers in the window.
NTSYS(NtUserGetPointerInfoList) {
    Queue& q = queue_of(w32(c).tid);
    const u32 id = c.arg32(0), type = c.arg32(1), size = c.arg32(4);
    const u64 entries = c.arg(5), pointers = c.arg(6), out = c.arg(7);
    const Msg* m = seen_finger(q, id);
    if (!m || (type != PT_POINTER && type != PT_TOUCH) || size < kPointerSize || size > sizeof(PointerInfo)) return refuse(c, 87);
    std::vector<const Msg*> all{m};
    if (c.arg32(3))
        for (auto& k : q.fingers)
            if (&k != m && k.hwnd == m->hwnd && (k.message == WM_POINTERDOWN || k.message == WM_POINTERUPDATE)) all.push_back(&k);
    const u32 room = pointers ? *gp<u32>(pointers) : 1, times = entries ? *gp<u32>(entries) : 1;
    if (entries) *gp<u32>(entries) = 1;
    if (pointers) *gp<u32>(pointers) = static_cast<u32>(all.size());
    if (!out) return 1;
    if (!times || room < all.size()) return refuse(c, 122);  // ERROR_INSUFFICIENT_BUFFER
    for (size_t i = 0; i < all.size(); ++i) {
        const PointerInfo p = info_of(*all[i]);
        std::memcpy(gp<void>(out + i * size), &p, size);
    }
    return 1;
}

// NtUserGetPointerType(id, *type)
NTSYS(NtUserGetPointerType) {
    if (!c.arg(1) || !seen_finger(queue_of(w32(c).tid), c.arg32(0))) return refuse(c, 87);
    *gp<u32>(c.arg(1)) = PT_TOUCH;
    return 1;
}

// NtUserGetPointerCursorId(id, *cursor): a finger has no cursor of its own
NTSYS(NtUserGetPointerCursorId) {
    if (!c.arg(1) || !seen_finger(queue_of(w32(c).tid), c.arg32(0))) return refuse(c, 87);
    *gp<u32>(c.arg(1)) = 0;
    return 1;
}

// NtUserGetCurrentInputMessageSource({u32 device, origin}*): what the last message came from. IMDT_*, IMO_HARDWARE
NTSYS(NtUserGetCurrentInputMessageSource) {
    if (!c.arg(0)) return refuse(c, 87);
    const Msg& m = queue_of(w32(c).tid).last;
    const u32 device = pointer_message(m.message) || m.extra == kByFinger ? 4 : m.message >= 0x100 && m.message <= 0x109 ? 1 : m.message >= 0x200 && m.message <= 0x20E ? 2 : 0;
    gp<u32>(c.arg(0))[0] = device;
    gp<u32>(c.arg(0))[1] = device ? 1 : 0;
    return 1;
}

static void device_info(u64 out) {  // POINTER_DEVICE_INFO
    std::memset(gp<void>(out), 0, 0x438);
    *gp<u64>(out + 0x08) = kDevice;
    *gp<u32>(out + 0x10) = 3;  // POINTER_DEVICE_TYPE_TOUCH
    *gp<u64>(out + 0x18) = the_monitor();
    *gp<u32>(out + 0x20) = 1;
    *gp<u16>(out + 0x24) = static_cast<u16>(input_state().touch_points);
    std::memcpy(gp<void>(out + 0x26), u"Touch screen", 26);
}

// NtUserGetPointerDevices(*count, POINTER_DEVICE_INFO*)
NTSYS(NtUserGetPointerDevices) {
    if (!c.arg(0)) return refuse(c, 87);
    const u32 room = *gp<u32>(c.arg(0)), there = input_state().touch_points ? 1 : 0;
    *gp<u32>(c.arg(0)) = there;
    if (c.arg(1) && there && room) device_info(c.arg(1));
    return 1;
}

// NtUserGetPointerDevice(device, POINTER_DEVICE_INFO*)
NTSYS(NtUserGetPointerDevice) {
    if (c.arg(0) != kDevice || !c.arg(1)) return refuse(c, 87);
    device_info(c.arg(1));
    return 1;
}

// NtUserGetPointerDeviceRects(device, RECT* of the device in hundredths of a millimetre, RECT* on the screen)
NTSYS(NtUserGetPointerDeviceRects) {
    if (c.arg(0) != kDevice || !c.arg(1) || !c.arg(2)) return refuse(c, 87);
    *gp<Rect>(c.arg(1)) = Rect{0, 0, himetric(screen_w()), himetric(screen_h())};
    *gp<Rect>(c.arg(2)) = Rect{0, 0, screen_w(), screen_h()};
    return 1;
}

static u64 list_window(Call& c, svector<u64>& all, bool in) {
    Window* w = window(c.arg(0));
    if (!w) return refuse(c, 1400);
    std::erase_if(all, [&](u64 h) { return h == w->hwnd || !window(h); });
    if (in) all.push_back(w->hwnd);
    return 1;
}
// NtUserModifyWindowTouchCapability(hwnd, flags, whether it wants WM_TOUCH), NtUserIsTouchWindow(hwnd, *flags)
NTSYS(NtUserModifyWindowTouchCapability) { return list_window(c, touch().windows, c.arg32(2) != 0); }
// NtUserRegisterPointerDeviceNotifications(hwnd, whether it wants WM_POINTERDEVICECHANGE)
NTSYS(NtUserRegisterPointerDeviceNotifications) { return list_window(c, touch().listeners, c.arg32(1) != 0); }
NTSYS(NtUserIsTouchWindow) {
    Window* w = window(c.arg(0));
    if (c.arg(1)) *gp<u32>(c.arg(1)) = 0;
    return w && wants_touch(w->hwnd);
}

// NtUserGetTouchInputInfo(handle, count, TOUCHINPUT*, size of one)
NTSYS(NtUserGetTouchInputInfo) {
    const TouchInput* t = input_of<TouchInput>(c.arg(0), TYPE_TOUCHINPUT);
    if (!t) return refuse(c, 6);
    if (c.arg32(3) != sizeof *t || !c.arg(2) || !c.arg32(1)) return refuse(c, 87);
    *gp<TouchInput>(c.arg(2)) = *t;
    return 1;
}

// NtUserGetGestureInfo(handle, GESTUREINFO*)
NTSYS(NtUserGetGestureInfo) {
    const GestureInfo* g = input_of<GestureInfo>(c.arg(0), TYPE_GESTUREINFO);
    if (!g) return refuse(c, 6);
    if (!c.arg(1) || *gp<u32>(c.arg(1)) != sizeof *g) return refuse(c, 87);
    *gp<GestureInfo>(c.arg(1)) = *g;
    return 1;
}
NTSYS(NtUserSetGestureConfig) { return 1; }

}  // namespace pn::win32k
