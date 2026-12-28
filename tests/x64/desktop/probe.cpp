// Only for now: where user32 looks for what it is asked about fingers.
#include <windows.h>
#include <intrin.h>
#include <cstdio>
#include <initializer_list>
static void mark(int n) { GetAsyncKeyState(n); }
int main() {
    auto *shared = reinterpret_cast<char **>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "gSharedInfo"));
    char *psi = shared[0], *handles = shared[1];
    GetSystemMetrics(1);
    mark(0x6000);
    std::printf("metric 94 is %x\n", GetSystemMetrics(94));
    mark(0x6001);
    std::printf("metric 95 is %x, error %lu\n", GetSystemMetrics(95), GetLastError());
    mark(0x6002);
    std::fflush(stdout);
    char *teb = reinterpret_cast<char *>(__readgsqword(0x30));
    struct { const char *name; char *at; int size; } parts[] = {{"display", shared[3], 0x400}, {"server", psi, 0x4000}, {"thread", teb + 0x800, 0x100}};
    for (auto &part : parts) {
        std::printf("%s %p\n", part.name, (void *)part.at);
        std::fflush(stdout);
        for (int metric : {94, 95}) {
            const int usual = GetSystemMetrics(metric);
            for (int at = 0; at < part.size; at += 4) {
                auto *p = reinterpret_cast<volatile unsigned *>(part.at + at);
                const unsigned was = *p;
                for (unsigned v : {0xC1u, ~was}) {
                    *p = v;
                    const int now = GetSystemMetrics(metric);
                    *p = was;
                    if (now != usual) std::printf("  metric %d, %x: was %x, with %x it is %x\n", metric, at, was, v, now);
                }
            }
        }
        std::fflush(stdout);
    }
    HWND w = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, nullptr, nullptr);
    HWND o = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, nullptr, nullptr);
    char *type = handles + (reinterpret_cast<ULONG_PTR>(w) & 0xFFFF) * 0x20 + 0x18;
    std::printf("window %p, type %d\n", (void *)w, *type);
    for (int t = 1; t < 256; ++t) {
        *type = (char)t;
        TOUCHINPUT in[1];
        GESTUREINFO g{};
        g.cbSize = sizeof g;
        mark(0x70000 + t);
        GetTouchInputInfo((HTOUCHINPUT)w, 1, in, sizeof in[0]);
        mark(0x71000 + t);
        GetGestureInfo((HGESTUREINFO)w, &g);
        mark(0x72000 + t);
        CloseTouchInputHandle((HTOUCHINPUT)w);
        mark(0x73000 + t);
        CloseGestureInfoHandle((HGESTUREINFO)w);
        mark(0x74000 + t);
        DefWindowProcW(o, WM_GESTURE, GID_PAN, (LPARAM)w);
        mark(0x75000 + t);
        DefWindowProcW(o, WM_TOUCH, 1, (LPARAM)w);
        mark(0x76000);
        *type = 1;
    }
    return 0;
}
