// What windows hear of fingers: one that takes pointers, one that asked for WM_TOUCH, one that takes gestures, and one that knows
// only the mouse. They are side by side, 200 pixels wide, from (100, 100) on; tests/x64/desktop/touch.py has the fingers.
// Writes into the file it is given.
#include <windows.h>

#include <cstdarg>
#include <cstdio>

static FILE *g_out;
static UINT32 g_ids[64];
static int g_count;
static int nth(UINT32 id) {  // fingers by the order in which they came
    for (int i = 0; i < g_count; ++i)
        if (g_ids[i] == id) return i + 1;
    if (g_count < 64) g_ids[g_count++] = id;
    return g_count;
}
static void say(const char *f, ...) {
    va_list all;
    va_start(all, f);
    std::vfprintf(g_out, f, all);
    va_end(all);
    std::fflush(g_out);
}

static LRESULT CALLBACK pointers(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    const char *name = m == WM_POINTERDOWN ? "down" : m == WM_POINTERUPDATE ? "update" : m == WM_POINTERUP ? "up" : m == WM_POINTERENTER ? "enter" : m == WM_POINTERLEAVE ? "leave" : nullptr;
    if (name) {
        const UINT32 id = GET_POINTERID_WPARAM(wp);
        say("pointer: %s %d at %d,%d%s%s%s", name, nth(id), (int)(short)LOWORD(lp), (int)(short)HIWORD(lp), IS_POINTER_PRIMARY_WPARAM(wp) ? " primary" : "",
            IS_POINTER_INCONTACT_WPARAM(wp) ? " in contact" : "", IS_POINTER_CANCELED_WPARAM(wp) ? " canceled" : "");
        POINTER_INPUT_TYPE type = 0;
        POINTER_INFO info{};
        POINTER_TOUCH_INFO touch{};
        if (!GetPointerType(id, &type) || type != PT_TOUCH) say(", type %d (%lu)", (int)type, GetLastError());
        if (!GetPointerInfo(id, &info) || info.pointerId != id || info.hwndTarget != h || info.pointerType != PT_TOUCH) say(", no info (%lu)", GetLastError());
        if (!GetPointerTouchInfo(id, &touch)) say(", no touch info (%lu)", GetLastError());
        say(", %ldx%ld, pressure %u\n", touch.rcContact.right - touch.rcContact.left, touch.rcContact.bottom - touch.rcContact.top, touch.pressure);
        if (m == WM_POINTERUPDATE) {
            POINTER_TOUCH_INFO all[4]{};
            UINT32 n = 0, room = 4, times = 4;
            const BOOL counted = GetPointerFrameInfo(id, &n, nullptr), got = GetPointerFrameTouchInfo(id, &room, all);
            say("  frame: %d %u, %d %u", counted, n, got, room);
            for (UINT32 i = 0; got && i < room && i < 4; ++i) say(" [%d at %ld,%ld]", nth(all[i].pointerInfo.pointerId), all[i].pointerInfo.ptPixelLocation.x, all[i].pointerInfo.ptPixelLocation.y);
            const BOOL past = GetPointerInfoHistory(id, &times, reinterpret_cast<POINTER_INFO *>(all));
            say(", history: %d %u\n", past, times);
        }
        return 0;
    }
    if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || m == WM_TOUCH || m == WM_GESTURE) say("pointer: message %x\n", m);
    return DefWindowProcW(h, m, wp, lp);
}

static bool mouse(const char *who, HWND h, UINT m, WPARAM wp, LPARAM lp) {
    const char *name = m == WM_MOUSEMOVE ? "move" : m == WM_LBUTTONDOWN ? "press" : m == WM_LBUTTONUP ? "release" : m == WM_LBUTTONDBLCLK ? "double" : m == WM_RBUTTONDOWN ? "right press" : m == WM_RBUTTONUP ? "right release" : nullptr;
    if (name) say("%s: %s at %d,%d%s%s\n", who, name, (int)(short)LOWORD(lp), (int)(short)HIWORD(lp), wp & MK_LBUTTON ? " held" : "", (GetMessageExtraInfo() & 0xFFFFFF80) == 0xFF515780 ? " by a finger" : "");
    static int wheel, zoom, sideways;
    if (m == WM_MOUSEWHEEL) (wp & MK_CONTROL ? zoom : wheel) += GET_WHEEL_DELTA_WPARAM(wp);
    if (m == WM_MOUSEHWHEEL) sideways += GET_WHEEL_DELTA_WPARAM(wp);
    if (m == WM_APP) {  // how far it was turned until now
        say("%s: wheel %d, sideways %d, with Ctrl %d\n", who, wheel, sideways, zoom);
        wheel = zoom = sideways = 0;
    }
    return name != nullptr;
}

static LRESULT CALLBACK touches(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_TOUCH) {
        TOUCHINPUT t[8]{};
        const BOOL got = GetTouchInputInfo(reinterpret_cast<HTOUCHINPUT>(lp), LOWORD(wp), t, sizeof t[0]);
        for (int i = 0; got && i < LOWORD(wp); ++i)
            say("touch: %d%s%s%s%s at %ld,%ld\n", nth(t[i].dwID), t[i].dwFlags & TOUCHEVENTF_DOWN ? " down" : "", t[i].dwFlags & TOUCHEVENTF_MOVE ? " move" : "",
                t[i].dwFlags & TOUCHEVENTF_UP ? " up" : "", t[i].dwFlags & TOUCHEVENTF_PRIMARY ? " primary" : "", TOUCH_COORD_TO_PIXEL(t[i].x), TOUCH_COORD_TO_PIXEL(t[i].y));
        if (!got) say("touch: nothing (%lu)\n", GetLastError());
        const BOOL closed = CloseTouchInputHandle(reinterpret_cast<HTOUCHINPUT>(lp)), again = CloseTouchInputHandle(reinterpret_cast<HTOUCHINPUT>(lp));
        if (!closed || again) say("touch: closed %d %d\n", closed, again);
        return 0;
    }
    mouse("touch", h, m, wp, lp);
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK gestures(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_GESTURE) {
        static const char *const names[] = {"?", "begin", "end", "zoom", "pan", "rotate", "two fingers", "press and tap"};
        GESTUREINFO g{};
        g.cbSize = sizeof g;
        if (!GetGestureInfo(reinterpret_cast<HGESTUREINFO>(lp), &g)) say("gesture: nothing (%lu)\n", GetLastError());
        else if (g.dwFlags || g.dwID > GID_PAN)
            say("gesture: %s%s%s at %d,%d, %llu, %d %d\n", names[g.dwID & 7], g.dwFlags & GF_BEGIN ? " begins" : "", g.dwFlags & GF_END ? " ends" : "",
                g.ptsLocation.x, g.ptsLocation.y, (unsigned long long)g.ullArguments, g.dwID == wp, g.hwndTarget == h);
        CloseGestureInfoHandle(reinterpret_cast<HGESTUREINFO>(lp));
        return 0;
    }
    mouse("gesture", h, m, wp, lp);
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK plain(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    mouse("plain", h, m, wp, lp);
    if (m == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(h, m, wp, lp);
}

static HWND make(const wchar_t *name, WNDPROC proc, int x) {
    WNDCLASSW k{};
    k.style = CS_DBLCLKS;
    k.lpfnWndProc = proc;
    k.lpszClassName = name;
    k.hInstance = GetModuleHandleW(nullptr);
    k.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    k.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_HIGHLIGHT + 1);
    RegisterClassW(&k);
    return CreateWindowExW(WS_EX_TOPMOST, name, name, WS_POPUP | WS_VISIBLE, x, 100, 200, 200, nullptr, nullptr, k.hInstance, nullptr);
}

int wmain(int argc, wchar_t **argv) {
    g_out = argc > 1 ? _wfopen(argv[1], L"w") : stdout;
    if (!g_out) return 1;
    say("digitizer %x, fingers %d\n", GetSystemMetrics(SM_DIGITIZER), GetSystemMetrics(SM_MAXIMUMTOUCHES));
    UINT32 n = 0;
    POINTER_DEVICE_INFO d[2]{};
    const BOOL counted = GetPointerDevices(&n, nullptr);
    say("devices: %d %u", counted, n);
    n = 2;
    if (GetPointerDevices(&n, d) && n) say(", type %d, %d contacts, '%ls'", (int)d[0].pointerDeviceType, d[0].maxActiveContacts, d[0].productString);
    say("\n");
    const HWND all[] = {make(L"TouchPointers", pointers, 100), make(L"TouchTouches", touches, 350), make(L"TouchGestures", gestures, 600), make(L"TouchPlain", plain, 850)};
    ULONG flags = 1;
    const BOOL before = IsTouchWindow(all[1], &flags), asked = RegisterTouchWindow(all[1], 0), after = IsTouchWindow(all[1], &flags);
    say("touch window: %d %d %d\nready\n", before, asked, after);
    MSG m;
    SetTimer(all[3], 1, 1500, nullptr);  // a report each time the wheel has come to rest
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_MOUSEWHEEL || m.message == WM_MOUSEHWHEEL) SetTimer(all[3], 1, 1500, nullptr);
        static bool turned;
        turned = turned || m.message == WM_MOUSEWHEEL || m.message == WM_MOUSEHWHEEL;
        if (m.message == WM_TIMER && turned) {
            turned = false;
            SendMessageW(all[3], WM_APP, 0, 0);
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    say("end\n");
    std::fclose(g_out);
    return 0;
}
