// What Direct3D and the shell say of the display's colours, and swap chains with light that is brighter than white.
//   hdr.exe          prints it
//   hdr.exe present  also shows a picture through swap chains of 16 bits and of 10
#define UNICODE
#include <windows.h>
#include <initguid.h>
#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <stdio.h>
#include <string.h>

#define CK(x) do { HRESULT h_ = (x); if (FAILED(h_)) return printf("%s: %08lx\n", #x, h_), 1; } while (0)

static int say(IDXGIFactory2* f) {
    IDXGIAdapter* a;
    for (UINT i = 0; f->EnumAdapters(i, &a) == S_OK; ++i) {
        IDXGIOutput* o;
        for (UINT k = 0; a->EnumOutputs(k, &o) == S_OK; ++k) {
            IDXGIOutput6* six;
            CK(o->QueryInterface(__uuidof(IDXGIOutput6), (void**)&six));
            DXGI_OUTPUT_DESC1 d;
            CK(six->GetDesc1(&d));
            printf("output %u.%u: colors %d, %u bits, darkest %g, brightest %g, all %g, red %g %g, green %g %g, blue %g %g, white %g %g, attached %d, turned %d\n", i, k, d.ColorSpace, d.BitsPerColor, d.MinLuminance, d.MaxLuminance,
                   d.MaxFullFrameLuminance, d.RedPrimary[0], d.RedPrimary[1], d.GreenPrimary[0], d.GreenPrimary[1], d.BluePrimary[0], d.BluePrimary[1], d.WhitePoint[0], d.WhitePoint[1], d.AttachedToDesktop, d.Rotation);
        }
    }
    return 0;
}

static void ask() {
    UINT paths = 0, modes = 0;
    static DISPLAYCONFIG_PATH_INFO p[4];
    static DISPLAYCONFIG_MODE_INFO m[8];
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &paths, &modes) || paths > 4 || modes > 8 || QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &paths, p, &modes, m, 0) || !paths) return (void)printf("no paths\n");
    const UINT kinds[][2] = {{9, 0x20}, {11, 0x18}, {15, 0x24}};  // advanced color, the white of what is not HDR, advanced color since 24H2
    for (auto& k : kinds) {
        UINT v[16] = {};
        auto* h = reinterpret_cast<DISPLAYCONFIG_DEVICE_INFO_HEADER*>(v);
        h->type = (DISPLAYCONFIG_DEVICE_INFO_TYPE)k[0], h->size = k[1], h->adapterId = p[0].targetInfo.adapterId, h->id = p[0].targetInfo.id;
        const LONG e = DisplayConfigGetDeviceInfo(h);
        printf("display info %u: %ld, %x %x %x %x\n", k[0], e, v[5], v[6], v[7], v[8]);
    }
}

static int present(IDXGIFactory2* f, ID3D11Device* d, HWND window, DXGI_FORMAT format, DXGI_COLOR_SPACE_TYPE space) {
    DXGI_SWAP_CHAIN_DESC1 s = {};
    s.Width = 300, s.Height = 200, s.Format = format, s.SampleDesc.Count = 1, s.BufferCount = 2;
    s.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT, s.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain1* one;
    IDXGISwapChain3* c;
    CK(window ? f->CreateSwapChainForHwnd(d, window, &s, 0, 0, &one) : f->CreateSwapChainForComposition(d, &s, 0, &one));
    CK(one->QueryInterface(__uuidof(IDXGISwapChain3), (void**)&c));
    UINT able = 0;
    CK(c->CheckColorSpaceSupport(space, &able));
    const HRESULT set = c->SetColorSpace1(space);
    printf("%s, format %d, colors %d: able %u, set %08lx\n", window ? "a window" : "composed", format, space, able, set);
    ID3D11Texture2D* t;
    ID3D11RenderTargetView* v;
    CK(c->GetBuffer(0, IID_ID3D11Texture2D, (void**)&t));
    CK(d->CreateRenderTargetView(t, 0, &v));
    ID3D11DeviceContext* x;
    d->GetImmediateContext(&x);
    const float color[4] = {.75f, .5f, .25f, 1};
    x->ClearRenderTargetView(v, color);
    CK(c->Present(1, 0));
    x->ClearState();
    v->Release(), t->Release(), c->Release(), one->Release();
    x->Flush();
    return 0;
}

int main(int n, char** a) {
    auto settings = reinterpret_cast<ULONG(WINAPI*)()>(GetProcAddress(LoadLibrary(L"gdi32"), "GdiEntry13"));
    if (settings) settings();
    IDXGIFactory2* f;
    CK(CreateDXGIFactory1(__uuidof(IDXGIFactory2), (void**)&f));
    if (say(f)) return 1;
    ask();
    if (n < 2) return 0;
    ID3D11Device* d;
    CK(D3D11CreateDevice(0, D3D_DRIVER_TYPE_WARP, 0, D3D11_CREATE_DEVICE_BGRA_SUPPORT, 0, 0, D3D11_SDK_VERSION, &d, 0, 0));
    for (int k = 0; k < 2; ++k) {
        HWND w = k ? CreateWindow(L"static", L"hdr", WS_POPUP | WS_VISIBLE, 10, 10, 300, 200, 0, 0, 0, 0) : 0;
        if (present(f, d, w, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709)) return 1;
        if (k) DestroyWindow(w), w = CreateWindow(L"static", L"hdr", WS_POPUP | WS_VISIBLE, 10, 10, 300, 200, 0, 0, 0, 0);
        if (present(f, d, w, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)) return 1;
        if (k) DestroyWindow(w), w = CreateWindow(L"static", L"hdr", WS_POPUP | WS_VISIBLE, 10, 10, 300, 200, 0, 0, 0, 0);
        if (present(f, d, w, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)) return 1;
    }
    return 0;
}
