// The services Windows Audio (Audiosrv) and its endpoint builder. Windows' own look for sound cards and mix what programs
// play; here each program's copy of this library talks to the kernel, and the sound process mixes. So nothing is left to do
// but to run: that is what programs, the Control Panel and people look at when they want to know if there is sound.
// The kernel puts this library in the place of theirs (kernel/src/registry.cpp).
#include <windows.h>

#include <winsvc.h>

namespace {

struct Service {
    SERVICE_STATUS_HANDLE handle = nullptr;
    HANDLE stop = nullptr;

    void say(DWORD state) {
        SERVICE_STATUS s{};
        s.dwServiceType = SERVICE_WIN32_SHARE_PROCESS;
        s.dwCurrentState = state;
        s.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
        SetServiceStatus(handle, &s);
    }
};

DWORD WINAPI control(DWORD code, DWORD, void*, void* context) {
    auto* s = static_cast<Service*>(context);
    switch (code) {
        case SERVICE_CONTROL_STOP: case SERVICE_CONTROL_SHUTDOWN: SetEvent(s->stop); return NO_ERROR;
        case SERVICE_CONTROL_INTERROGATE: return NO_ERROR;
    }
    return ERROR_CALL_NOT_IMPLEMENTED;
}

}  // namespace

extern "C" void WINAPI PntServiceMain(DWORD, wchar_t** args) {
    Service s;
    s.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    s.handle = s.stop ? RegisterServiceCtrlHandlerExW(args[0], control, &s) : nullptr;
    if (s.handle) {
        s.say(SERVICE_RUNNING);
        WaitForSingleObject(s.stop, INFINITE);
        s.say(SERVICE_STOPPED);
    }
    if (s.stop) CloseHandle(s.stop);
}
