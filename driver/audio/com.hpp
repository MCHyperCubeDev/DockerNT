// The little COM objects need.
#pragma once
#include <windows.h>

#include <objbase.h>

#include <atomic>
#include <cstring>

// Into the kernel's log: what a program asks for and does not get.
inline HRESULT missing(const char* what, REFGUID id, HRESULT hr = E_NOINTERFACE) {
#if defined(__x86_64__) && !defined(__arm64ec__)
    using Print = ULONG(__cdecl*)(ULONG component, ULONG level, const char*, ...);
    static const auto print = reinterpret_cast<Print>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "DbgPrintEx"));
    if (print)  // ~0: of no component, so that no filter is asked
        print(~0u, 0, "pntaudio: no %s {%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}\n", what, static_cast<UINT>(id.Data1), id.Data2, id.Data3, id.Data4[0],
              id.Data4[1], id.Data4[2], id.Data4[3], id.Data4[4], id.Data4[5], id.Data4[6], id.Data4[7]);
#endif
    return hr;
}

// For now: the kernel's log shows the keys that a program opens.
inline void called(const char* what, unsigned long n = 0) {
    char name[96];
    wsprintfA(name, "pntaudio %s %x", what, n);
    HKEY key;
    if (!RegOpenKeyExA(HKEY_CURRENT_USER, name, 0, KEY_READ, &key)) RegCloseKey(key);
}

extern std::atomic<LONG> g_objects;  // that exist: the library stays loaded for them

// An object with the interfaces Is; the first one is also its IUnknown.
template <typename First, typename... Is>
class Object : public First, public Is... {
public:
    Object() { ++g_objects; }
    virtual ~Object() {
        if (IUnknown* m = marshal_) m->Release();
        --g_objects;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG n = --refs_;
        if (!n) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (IsEqualIID(id, IID_IUnknown)) *out = static_cast<First*>(this);
        else if (IsEqualIID(id, IID_IMarshal)) {  // usable from every apartment
            if (!marshal_) {
                IUnknown* m = nullptr;
                HRESULT hr = CoCreateFreeThreadedMarshaler(static_cast<First*>(this), &m);
                if (FAILED(hr)) return hr;
                IUnknown* none = nullptr;
                if (!marshal_.compare_exchange_strong(none, m)) m->Release();
            }
            return marshal_.load()->QueryInterface(id, out);
        } else *out = find(id);
        if (!*out) return missing("interface", id);
        AddRef();
        return S_OK;
    }

protected:
    virtual void* find(REFIID id) = 0;  // an interface other than IUnknown

private:
    std::atomic<ULONG> refs_{1};
    std::atomic<IUnknown*> marshal_{nullptr};
};

inline LPWSTR copy_string(const wchar_t* s) {
    size_t n = (lstrlenW(s) + 1) * sizeof(wchar_t);
    void* p = CoTaskMemAlloc(n);
    if (p) memcpy(p, s, n);
    return static_cast<LPWSTR>(p);
}
