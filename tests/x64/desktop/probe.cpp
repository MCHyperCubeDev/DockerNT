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
    HWND w = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, nullptr, nullptr);
    HWND o = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, nullptr, nullptr);
    char *type = handles + (reinterpret_cast<ULONG_PTR>(w) & 0xFFFF) * 0x20 + 0x18;
    std::printf("window %p, type %d\n", (void *)w, *type);
    char *entry = type - 0x18;
    ULONG_PTR *head = reinterpret_cast<ULONG_PTR *>(entry), window = *head;
    static unsigned pattern[0x400];
    for (int i = 0; i < 0x400; ++i) pattern[i] = 0x01000000 | i * 4;
    HANDLE h = w;
    for (int own = 0; own < 2; ++own)
        for (int t = 1; t < 256; ++t) {
            *type = (char)t;
            *head = own ? reinterpret_cast<ULONG_PTR>(pattern) : window;
            pattern[0] = (unsigned)reinterpret_cast<ULONG_PTR>(h), pattern[1] = 0;
            TOUCHINPUT in[1]{};
            GESTUREINFO g{};
            g.cbSize = sizeof g;
            BOOL r[6];
            DWORD e[6];
            mark(0x70000 + t);
            SetLastError(0), r[0] = GetTouchInputInfo((HTOUCHINPUT)w, 1, in, sizeof in[0]), e[0] = GetLastError();
            mark(0x71000 + t);
            SetLastError(0), r[1] = GetGestureInfo((HGESTUREINFO)w, &g), e[1] = GetLastError();
            mark(0x72000 + t);
            SetLastError(0), r[2] = CloseTouchInputHandle((HTOUCHINPUT)w), e[2] = GetLastError();
            mark(0x73000 + t);
            SetLastError(0), r[3] = CloseGestureInfoHandle((HGESTUREINFO)w), e[3] = GetLastError();
            mark(0x74000 + t);
            SetLastError(0), r[4] = (BOOL)DefWindowProcW(o, WM_GESTURE, GID_PAN, (LPARAM)w), e[4] = GetLastError();
            mark(0x75000 + t);
            SetLastError(0), r[5] = (BOOL)DefWindowProcW(o, WM_TOUCH, 1, (LPARAM)w), e[5] = GetLastError();
            mark(0x76000);
            *type = 1;
            *head = window;
            if (t == 1 || r[0] || r[1] || r[2] || r[3] || r[4] || r[5] || e[0] != 6 || e[1] != 6 || e[2] != 6 || e[3] != 6) {
                std::printf("own %d type %d:", own, t);
                for (int i = 0; i < 6; ++i) std::printf(" %d/%lu", r[i], e[i]);
                std::printf("\n ");
                if (r[0]) for (unsigned i = 0; i < sizeof in / 4; ++i) std::printf(" %x", reinterpret_cast<unsigned *>(in)[i]);
                if (r[1]) for (unsigned i = 0; i < sizeof g / 4; ++i) std::printf(" %x", reinterpret_cast<unsigned *>(&g)[i]);
                std::printf("\n");
                std::fflush(stdout);
            }
        }
    return 0;
}
