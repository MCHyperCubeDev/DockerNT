// PocketNT's shell: the desktop that shell32 provides, and a taskbar. The taskbar of Windows 11 is an
// app package that needs the whole app platform, and Explorer does not start as the shell without it.
#include "files.hpp"
#include "logon.hpp"
#include "native.hpp"
#include "programs.hpp"
#include "taskbar.hpp"
#include "viewer.hpp"
#include "wallpaper.hpp"

#include <objbase.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <string>

// What shell32 asks of its host, as it calls it.
struct DeskTray : IUnknown {
    virtual UINT STDMETHODCALLTYPE AppBarGetState() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTrayWindow(HWND *window) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDesktopWindow(HWND window) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetVar(int var, DWORD value) = 0;
};

struct Tray final : DeskTray {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        *out = IsEqualIID(iid, IID_IUnknown) ? this : nullptr;
        return *out ? S_OK : E_NOINTERFACE;
    }
    // Lives as long as the process.
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    UINT STDMETHODCALLTYPE AppBarGetState() override { return 0; }
    HRESULT STDMETHODCALLTYPE GetTrayWindow(HWND *window) override {
        *window = taskbar::window();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetDesktopWindow(HWND window) override {
        taskbar::set_desktop(window);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetVar(int, DWORD) override { return S_OK; }
};

// To the desktop window; lParam: the taskbar is ready.
static constexpr UINT kTaskbarReady = WM_USER + 75;

// Also to it: the parts in wParam may load now.
static constexpr UINT kStartParts = WM_USER + 92;
static constexpr WPARAM kIcons = 2;  // 1 is a wallpaper, which would need the desktop compositor

static Tray g_tray;

// A new profile's folders get their desktop.ini, with the name in the language of Windows and the icon.
static void set_up_folders() {
    HANDLE t = CreateThread(nullptr, 0, [](void *) -> DWORD {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        for (const KNOWNFOLDERID &id : {FOLDERID_Desktop, FOLDERID_Documents, FOLDERID_Downloads, FOLDERID_Pictures,
                                        FOLDERID_Music, FOLDERID_Videos}) {
            wchar_t *path = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path)) &&
                GetFileAttributesW((std::wstring(path) + L"\\desktop.ini").c_str()) == INVALID_FILE_ATTRIBUTES) {
                CoTaskMemFree(path);
                path = nullptr;
                SHGetKnownFolderPath(id, KF_FLAG_CREATE | KF_FLAG_INIT, nullptr, &path);
            }
            CoTaskMemFree(path);
        }
        CoUninitialize();
        return 0;
    }, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

// run PATH: opens a file that came from Android, as a double click would.
static int run(const wchar_t *path) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOASYNC;
    info.lpFile = path;
    std::wstring folder(path);
    folder.resize(std::min(folder.rfind(L'\\') + 1, folder.size()));
    info.lpDirectory = folder.c_str();
    info.nShow = SW_SHOWNORMAL;
    BOOL ok = ShellExecuteExW(&info);
    CoUninitialize();
    return ok ? 0 : 1;
}

// show PATH: its folder, with it selected.
static int show(const wchar_t *path) {
    const std::wstring what = L"/select,\"" + std::wstring(path) + L"\"";
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, nullptr, L"explorer.exe", what.c_str(), nullptr, SW_SHOWNORMAL)) > 32 ? 0 : 1;
}

// programs: tells the display what the Start menu has. start PATH: starts one of those.
static int programs_for_display(const wchar_t *path) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (path) return programs::start(path);
    wchar_t dir[MAX_PATH] = L"";
    GetTempPathW(MAX_PATH, dir);
    const std::wstring file = std::wstring(dir) + L"pntprograms.txt";
    return programs::write(file) && ui::to_android(L"programs", file.c_str()) ? 0 : 1;
}

// wallpaper: tells the display the picture of the desktop, now and whenever it changes. One such program is enough: another
// has the first one tell it again.
static LRESULT CALLBACK wallpaper_teller(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_APP || (msg == WM_SETTINGCHANGE && wp == SPI_SETDESKWALLPAPER)) {
        wchar_t dir[MAX_PATH] = L"";
        GetTempPathW(MAX_PATH, dir);
        const std::wstring file = std::wstring(dir) + L"pntwallpaper.jpg";
        // Something else may be on its way to the display.
        if (wallpaper::write(file.c_str()))
            for (int tries = 0; tries < 10 && !ui::to_android(L"wallpaper", file.c_str()); ++tries) Sleep(100);
        return 0;
    }
    return DefWindowProcW(window, msg, wp, lp);
}

static int wallpaper_for_display() {
    const wchar_t *kClass = L"PntWallpaper";
    if (HWND there = FindWindowW(kClass, nullptr)) return PostMessageW(there, WM_APP, 0, 0) ? 0 : 1;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    HWND window = ui::popup(kClass, wallpaper_teller, 0);  // never shown
    if (!window) return 1;
    PostMessageW(window, WM_APP, 0, 0);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
    return 0;
}

// The desktop's own spacing of the icons is that for 96 DPI, whatever the DPI is. The list gets the right one, and
// each time the desktop sets it again.
static LRESULT CALLBACK spacing(HWND list, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    const LRESULT done = DefSubclassProc(list, msg, wp, lp);
    if (msg != LVM_SETICONSPACING && msg != LVM_SETIMAGELIST && msg != LVM_SETVIEW && msg != WM_SETTINGCHANGE && msg != WM_SETFONT)
        return done;
    const LRESULT now = DefSubclassProc(list, LVM_GETITEMSPACING, FALSE, 0);
    const int cx = std::max<int>(LOWORD(now), ui::px(75)), cy = std::max<int>(HIWORD(now), ui::px(98));
    if (cx != LOWORD(now) || cy != HIWORD(now)) DefSubclassProc(list, LVM_SETICONSPACING, 0, MAKELONG(cx, cy));
    return done;
}

static void CALLBACK space_icons(HWND progman, UINT, UINT_PTR timer, DWORD) {
    HWND view = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    HWND list = view ? FindWindowExW(view, nullptr, L"SysListView32", nullptr) : nullptr;
    if (!list) return;
    KillTimer(progman, timer);
    SetWindowSubclass(list, spacing, 1, 0);
    SendMessageW(list, WM_SETTINGCHANGE, 0, 0);
    SendMessageW(list, LVM_ARRANGE, LVA_DEFAULT, 0);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR line, int) {
    if (!wcscmp(line, L"logon")) return log_user_on();
    if (!wcscmp(line, L"native")) return native::run(true);
    int count = 0;
    wchar_t **args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (args && count == 4 && !wcscmp(args[1], L"android")) return ui::to_android(args[2], args[3]) ? 0 : 1;  // open|share PATH
    if (args && count == 2 && !wcscmp(args[1], L"programs")) return programs_for_display(nullptr);
    if (args && count == 2 && !wcscmp(args[1], L"wallpaper")) return wallpaper_for_display();
    if (args && count == 3 && !wcscmp(args[1], L"start")) return programs_for_display(args[2]);
    if (args && count == 3 && !wcscmp(args[1], L"run")) return run(args[2]);
    if (args && count == 3 && !wcscmp(args[1], L"show")) return show(args[2]);
    if (args && count == 3 && !wcscmp(args[1], L"open")) return files::open(args[2]);
    if (args && count == 3 && !wcscmp(args[1], L"with")) return files::open_with(args[2]);
    if (args && count == 3 && !wcscmp(args[1], L"view")) return viewer::run(args[2]);
    if (args && count == 3 && !wcscmp(args[1], L"background")) return files::background(args[2]);
    if (args && count == 3 && !wcscmp(args[1], L"settings")) return files::settings(args[2]);
    // edge PIXELS: how much of the left and the right is lost to the round corners of the screen.
    if (args && count == 3 && !wcscmp(args[1], L"edge")) {
        int edge = std::max(0, _wtoi(args[2]));
        if (HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr)) {
            SendMessageW(bar, taskbar::edge_message(), edge, 0);
            return 0;
        }
        taskbar::set_edge(edge);
    }
    // One shell per session.
    if (GetShellWindow()) return 1;
    SetProcessDPIAware();
    if (FAILED(OleInitialize(nullptr))) return 2;

    using CreateDesktop = HANDLE(WINAPI *)(DeskTray *);
    using DesktopMessageLoop = BOOL(WINAPI *)(HANDLE);
    HMODULE shell = LoadLibraryW(L"shell32.dll");
    auto create = reinterpret_cast<CreateDesktop>(reinterpret_cast<void *>(GetProcAddress(shell, MAKEINTRESOURCEA(200))));
    auto loop = reinterpret_cast<DesktopMessageLoop>(reinterpret_cast<void *>(GetProcAddress(shell, MAKEINTRESOURCEA(201))));
    wallpaper::paint();
    if (!create || !loop || !taskbar::start()) return 3;
    HANDLE desktop = create(&g_tray);
    if (!desktop) return 4;
    // The desktop stays hidden until the taskbar says that it is there.
    if (HWND progman = taskbar::desktop()) {
        PostMessageW(progman, kStartParts, kIcons, 0);
        ShowWindow(progman, SW_SHOW);
        PostMessageW(progman, kTaskbarReady, 0, 1);
        if (ui::px(96) != 96) SetTimer(progman, 0x504E54, 50, space_icons);
    }
    set_up_folders();
    native::start();
    loop(desktop);
    OleUninitialize();
    return 0;
}
