// Says that it has been started, until somebody closes it. For what Explorer does with a program that was downloaded.
#include <windows.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    wchar_t me[MAX_PATH];
    GetModuleFileNameW(nullptr, me, MAX_PATH);
    MessageBoxW(nullptr, me, L"It has been opened", MB_OK);
    return 0;
}
