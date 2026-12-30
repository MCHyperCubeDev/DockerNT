// A game as they were before raw input: it hides the pointer, looks a hundred times a second how far it is from the middle of the window,
// and puts it back there. The title says how far that was in all. Escape lets the mouse go, a click takes it again.
#include <windows.h>

#include <cstdio>
#include <cstdlib>

static bool g_holds;
static LONG g_x, g_y;
static int g_leaps;

static POINT middle(HWND w) {
    RECT r;
    GetClientRect(w, &r);
    POINT p{r.right / 2, r.bottom / 2};
    ClientToScreen(w, &p);
    return p;
}

static void say(HWND w) {
    wchar_t s[80];
    swprintf(s, 80, L"turns %ls %ld,%ld leaps %d", g_holds ? L"holds" : L"free", g_x, g_y, g_leaps);
    SetWindowTextW(w, s);
}

static void hold(HWND w, bool on) {
    if (g_holds == on) return;
    g_holds = on;
    ShowCursor(!on);
    const POINT p = middle(w);
    if (on) SetCursorPos(p.x, p.y);
    say(w);
}

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_LBUTTONDOWN) hold(w, true);
    if (m == WM_KEYDOWN && wp == VK_ESCAPE) hold(w, false);
    if (m == WM_TIMER && g_holds) {
        const POINT to = middle(w);
        POINT p;
        GetCursorPos(&p);
        const LONG dx = p.x - to.x, dy = p.y - to.y;
        if (!dx && !dy) return 0;
        SetCursorPos(to.x, to.y);
        g_x += dx, g_y += dy;
        g_leaps += labs(dx) > 150 || labs(dy) > 150;
        say(w);
        return 0;
    }
    if (m == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(w, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    WNDCLASSW k{};
    k.lpfnWndProc = proc;
    k.lpszClassName = L"turns";
    k.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    k.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    RegisterClassW(&k);
    HWND w = CreateWindowW(L"turns", L"turns", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 800, 500, nullptr, nullptr, nullptr, nullptr);
    SetForegroundWindow(w);
    say(w);
    SetTimer(w, 1, 10, nullptr);
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0; DispatchMessageW(&m)) TranslateMessage(&m);
}
