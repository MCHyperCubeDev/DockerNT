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
    GetTouchInputInfo(nullptr, 0, nullptr, 0);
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
    char *teb = reinterpret_cast<char *>(__readgsqword(0x30));
    ULONG_PTR *owner = reinterpret_cast<ULONG_PTR *>(entry + 8), usual = *owner;
    const ULONG_PTR owners[] = {0, GetCurrentProcessId(), GetCurrentThreadId(), *reinterpret_cast<ULONG_PTR *>(teb + 0x78), *reinterpret_cast<ULONG_PTR *>(teb + 0x30), *reinterpret_cast<ULONG_PTR *>(teb + 0x60)};
    std::printf("owner %llx, thread info %llx\n", usual, owners[3]);
    TOUCHINPUT in[1]{};
    GESTUREINFO g{};
    int tried = 0;
    for (ULONG_PTR who : owners)
        for (int flags : {0, 0x20, 0x40, 0x80})
            for (int t = 1; t < 64; ++t) {
                *owner = who, type[0] = (char)t, type[1] = (char)flags;
                g.cbSize = sizeof g;
                SetLastError(0);
                const BOOL a = GetTouchInputInfo((HTOUCHINPUT)w, 1, in, sizeof in[0]);
                const DWORD ea = GetLastError();
                SetLastError(0);
                const BOOL b = GetGestureInfo((HGESTUREINFO)w, &g);
                const DWORD eb = GetLastError();
                *owner = usual, type[0] = 1, type[1] = 0;
                ++tried;
                if (a || b || ea != 6 || eb != 6) std::printf("owner %llx flags %x type %d: %d/%lu %d/%lu\n", who, flags, t, a, ea, b, eb);
            }
    std::printf("tried %d\n", tried);
    // Handles that are none of the table's: their high bits, and a structure of our own
    for (ULONG_PTR v : {(ULONG_PTR)in, (ULONG_PTR)1, (ULONG_PTR)0x10000, (ULONG_PTR)0x7FFF0001, ~(ULONG_PTR)0}) {
        SetLastError(0);
        const BOOL a = GetTouchInputInfo((HTOUCHINPUT)v, 1, in, sizeof in[0]);
        std::printf("handle %llx: %d/%lu\n", v, a, GetLastError());
    }
    return 0;
}
