// The services programs and people look for when there is no sound: they run by themselves, and can be stopped and started.
#include <windows.h>
#include <winsvc.h>
#include <stdio.h>

#include <initializer_list>

static DWORD state(SC_HANDLE s) {
    SERVICE_STATUS now{};
    return QueryServiceStatus(s, &now) ? now.dwCurrentState : 0;
}
static bool becomes(SC_HANDLE s, DWORD want, DWORD ms) {
    for (const DWORD since = GetTickCount(); state(s) != want; Sleep(50))
        if (GetTickCount() - since > ms) return false;
    return true;
}
static void start(SC_HANDLE s) {
    if (!StartServiceW(s, 0, nullptr)) printf("  start: error %lu\n", GetLastError());
    if (becomes(s, SERVICE_RUNNING, 10000)) return (void)puts("  started");
    SERVICE_STATUS now{};
    QueryServiceStatus(s, &now);
    printf("  does not start: state %lu, error %lu\n", now.dwCurrentState, now.dwWin32ExitCode);
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SC_HANDLE m = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!m) return printf("OpenSCManager: %lu\n", GetLastError()), 1;
    for (const wchar_t* name : {L"AudioEndpointBuilder", L"Audiosrv"}) {
        SC_HANDLE s = OpenServiceW(m, name, SERVICE_ALL_ACCESS);
        if (!s) return printf("%ls: %lu\n", name, GetLastError()), 1;
        static union { QUERY_SERVICE_CONFIGW config; BYTE room[8192]; } u;
        DWORD n;
        QueryServiceConfigW(s, &u.config, sizeof u, &n);
        printf("%ls: %s\n", name, u.config.dwStartType == SERVICE_AUTO_START ? "automatic" : "not automatic");
        if (becomes(s, SERVICE_RUNNING, 15000)) puts("  runs");
        else puts("  does not run"), start(s);
        CloseServiceHandle(s);
    }
    SC_HANDLE s = OpenServiceW(m, L"Audiosrv", SERVICE_ALL_ACCESS);
    SERVICE_STATUS now;
    if (!ControlService(s, SERVICE_CONTROL_STOP, &now)) printf("  stop: error %lu\n", GetLastError());
    puts(becomes(s, SERVICE_STOPPED, 10000) ? "  stopped" : "  does not stop");
    start(s);
    CloseServiceHandle(s);
    CloseServiceHandle(m);
    fflush(stdout);
    ExitProcess(0);
}
