// Only for now: where user32 looks for what it is asked about fingers.
#include <windows.h>
#include <cstdio>
#include <initializer_list>
static void mark(int n) { GetAsyncKeyState(n); }
int main() {
    auto *shared = reinterpret_cast<char **>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "gSharedInfo"));
    char *psi = shared[0], *handles = shared[1];
    for (int metric : {94, 95}) {
        const int usual = GetSystemMetrics(metric);
        std::printf("metric %d is %x\n", metric, usual);
        for (int at = 0; at < 0x4000; at += 4) {
            auto *p = reinterpret_cast<volatile unsigned *>(psi + at);
            const unsigned was = *p;
            for (unsigned v : {0xC1u, ~was}) {
                *p = v;
                const int now = GetSystemMetrics(metric);
                *p = was;
                if (now != usual) std::printf("  %x: was %x, with %x it is %x\n", at, was, v, now);
            }
        }
        std::fflush(stdout);
    }
    HWND w = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, nullptr, nullptr);
    HWND o = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, nullptr, nullptr);
    char *type = handles + (reinterpret_cast<ULONG_PTR>(w) & 0xFFFF) * 0x20 + 0x18;
    std::printf("window %p, type %d\n", (void *)w, *type);
    for (int t = 1; t < 40; ++t) {
        *type = (char)t;
        TOUCHINPUT in[1];
        GESTUREINFO g{};
        g.cbSize = sizeof g;
        mark(0x7000 + t);
        GetTouchInputInfo((HTOUCHINPUT)w, 1, in, sizeof in[0]);
        mark(0x7100 + t);
        GetGestureInfo((HGESTUREINFO)w, &g);
        mark(0x7200 + t);
        CloseTouchInputHandle((HTOUCHINPUT)w);
        mark(0x7300 + t);
        CloseGestureInfoHandle((HGESTUREINFO)w);
        mark(0x7400 + t);
        DefWindowProcW(o, WM_GESTURE, GID_PAN, (LPARAM)w);
        mark(0x7500 + t);
        DefWindowProcW(o, WM_TOUCH, 1, (LPARAM)w);
        mark(0x7600);
        *type = 1;
    }
    return 0;
}
