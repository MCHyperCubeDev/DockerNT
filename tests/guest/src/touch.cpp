// What windows hear of fingers: one that takes pointers, and one that knows only the mouse. They are 200 pixels wide, at (100, 100)
// and (850, 100); tests/x64/desktop/touch.py has the fingers.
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
    if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST)) say("pointer: message %x\n", m);
    return DefWindowProcW(h, m, wp, lp);
}

static bool mouse(const char *who, HWND h, UINT m, WPARAM wp, LPARAM lp) {
    const char *name = m == WM_MOUSEMOVE ? "move" : m == WM_LBUTTONDOWN ? "press" : m == WM_LBUTTONUP ? "release" : m == WM_LBUTTONDBLCLK ? "double" : m == WM_RBUTTONDOWN ? "right press" : m == WM_RBUTTONUP ? "right release" : nullptr;
    if (name) say("%s: %s at %d,%d%s\n", who, name, (int)(short)LOWORD(lp), (int)(short)HIWORD(lp), wp & MK_LBUTTON ? " held" : "");
    static int wheel, zoom, sideways;
    if (m == WM_MOUSEWHEEL) (wp & MK_CONTROL ? zoom : wheel) += GET_WHEEL_DELTA_WPARAM(wp);
    if (m == WM_MOUSEHWHEEL) sideways += GET_WHEEL_DELTA_WPARAM(wp);
    if (m == WM_APP) {  // how far it was turned until now
        say("%s: wheel %d, sideways %d, with Ctrl %d\n", who, wheel, sideways, zoom);
        wheel = zoom = sideways = 0;
    }
    return name != nullptr;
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
    const HWND all[] = {make(L"TouchPointers", pointers, 100), make(L"TouchPlain", plain, 850)};
    say("WM_TOUCH: %d\nready\n", RegisterTouchWindow(all[1], 0));
    MSG m;
    SetTimer(all[1], 1, 1500, nullptr);  // a report each time the wheel has come to rest
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_MOUSEWHEEL || m.message == WM_MOUSEHWHEEL) SetTimer(all[1], 1, 1500, nullptr);
        static bool turned;
        turned = turned || m.message == WM_MOUSEWHEEL || m.message == WM_MOUSEHWHEEL;
        if (m.message == WM_TIMER && turned) {
            turned = false;
            SendMessageW(all[1], WM_APP, 0, 0);
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    say("end\n");
    std::fclose(g_out);
    return 0;
}
