// Two windows that Direct3D 11 draws into and that stay: one through a swap chain of its own, one through DirectComposition.
// A third, drawn with GDI, covers a part of both. For scripts/test_webgpu_x64.sh, which looks at them in the browser.
#define UNICODE
#include <windows.h>
#include <initguid.h>
#include <d3d11_1.h>
#include <dcomp.h>
#include <dxgi1_3.h>
#include <stdio.h>

#define CK(x)                                                            \
    do {                                                                 \
        HRESULT hr_ = (x);                                               \
        if (FAILED(hr_)) {                                               \
            printf("%s: %08lx\n", #x, hr_);                              \
            fflush(stdout);                                              \
            return 1;                                                    \
        }                                                                \
    } while (0)

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PAINT && GetWindowLongPtr(h, GWLP_USERDATA)) {
        PAINTSTRUCT p;
        HDC dc = BeginPaint(h, &p);
        RECT r;
        GetClientRect(h, &r);
        HBRUSH b = CreateSolidBrush(RGB(255, 200, 0));
        FillRect(dc, &r, b);
        DeleteObject(b);
        EndPaint(h, &p);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}
static HWND make(const wchar_t* title, int x, int y, int w, int h, DWORD more = 0) {
    return CreateWindowEx(more, L"layers", title, WS_POPUP | WS_VISIBLE, x, y, w, h, 0, 0, 0, 0);
}

struct Chain {
    IDXGISwapChain1* chain;
    ID3D11DeviceContext1* context;
    ID3D11Device* device;
    // The left half in one colour and the right half in another; the lower half darker.
    HRESULT draw(const float (&left)[4], const float (&right)[4]) {
        ID3D11Texture2D* t;
        ID3D11RenderTargetView* v;
        HRESULT e = chain->GetBuffer(0, IID_ID3D11Texture2D, reinterpret_cast<void**>(&t));
        if (FAILED(e)) return e;
        e = device->CreateRenderTargetView(t, 0, &v);
        if (FAILED(e)) return e;
        const float dark_left[4] = {left[0] / 2, left[1] / 2, left[2] / 2, 1}, dark_right[4] = {right[0] / 2, right[1] / 2, right[2] / 2, 1};
        const D3D11_RECT r[4] = {{0, 0, 150, 100}, {150, 0, 300, 100}, {0, 100, 150, 200}, {150, 100, 300, 200}};
        context->ClearView(v, left, &r[0], 1);
        context->ClearView(v, right, &r[1], 1);
        context->ClearView(v, dark_left, &r[2], 1);
        context->ClearView(v, dark_right, &r[3], 1);
        v->Release();
        t->Release();
        return chain->Present(1, 0);
    }
};

int main() {
    WNDCLASS c = {};
    c.lpfnWndProc = proc;
    c.lpszClassName = L"layers";
    c.hCursor = LoadCursor(0, IDC_ARROW);
    RegisterClass(&c);
    Chain k[2] = {};
    ID3D11DeviceContext* context;
    D3D_FEATURE_LEVEL level;
    CK(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, D3D11_CREATE_DEVICE_BGRA_SUPPORT, 0, 0, D3D11_SDK_VERSION, &k[0].device, &level, &context));
    CK(context->QueryInterface(IID_ID3D11DeviceContext1, reinterpret_cast<void**>(&k[0].context)));
    k[1] = k[0];
    IDXGIDevice* dxgi;
    IDXGIAdapter* adapter;
    IDXGIFactory2* factory;
    CK(k[0].device->QueryInterface(IID_IDXGIDevice, reinterpret_cast<void**>(&dxgi)));
    CK(dxgi->GetAdapter(&adapter));
    CK(adapter->GetParent(IID_IDXGIFactory2, reinterpret_cast<void**>(&factory)));
    HWND one = make(L"layers one", 100, 100, 300, 200), two = make(L"layers two", 500, 100, 300, 200, WS_EX_NOREDIRECTIONBITMAP);
    DXGI_SWAP_CHAIN_DESC1 d = {};
    d.Width = 300, d.Height = 200, d.Format = DXGI_FORMAT_B8G8R8A8_UNORM, d.SampleDesc.Count = 1, d.BufferCount = 2;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT, d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    CK(factory->CreateSwapChainForHwnd(k[0].device, one, &d, 0, 0, &k[0].chain));
    d.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    CK(factory->CreateSwapChainForComposition(k[0].device, &d, 0, &k[1].chain));
    IDCompositionDevice* device;
    IDCompositionTarget* target;
    IDCompositionVisual* visual;
    CK(DCompositionCreateDevice(dxgi, __uuidof(IDCompositionDevice), reinterpret_cast<void**>(&device)));
    CK(device->CreateTargetForHwnd(two, TRUE, &target));
    CK(device->CreateVisual(&visual));
    CK(visual->SetContent(k[1].chain));
    CK(target->SetRoot(visual));
    CK(device->Commit());
    HWND over = make(L"layers", 350, 150, 200, 60, WS_EX_TOPMOST);
    SetWindowLongPtr(over, GWLP_USERDATA, 1);
    InvalidateRect(over, 0, TRUE);
    // Direct3D asks for the display's rate only when this has changed since nought.
    auto settings = reinterpret_cast<ULONG(WINAPI*)()>(GetProcAddress(GetModuleHandle(L"gdi32"), "GdiEntry13"));
    if (!settings || !settings()) return printf("the display was never set up\n"), 1;
    printf("feature level %x\n", level);
    for (int n = 0;; ++n) {
        MSG m;
        while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) DispatchMessage(&m);
        // From the 30th picture on it stays the same: red and green, blue and white.
        const float x = n < 30 ? .25f : 1;
        CK(k[0].draw({x, 0, 0, 1}, {0, x, 0, 1}));
        CK(k[1].draw({0, 0, x, 1}, {x, x, x, 1}));
        // How it was shown, as Chrome asks after each picture of a video.
        for (auto& one : k) {
            IDXGISwapChainMedia* media;
            DXGI_FRAME_STATISTICS_MEDIA how = {};
            CK(one.chain->QueryInterface(__uuidof(IDXGISwapChainMedia), reinterpret_cast<void**>(&media)));
            const HRESULT e = media->GetFrameStatisticsMedia(&how);
            if (n == 30) printf("shown: %08lx, picture %u, way %d, for %u\n", e, how.PresentCount, how.CompositionMode, how.ApprovedPresentDuration);
            media->Release();
        }
        if (n == 30) printf("drawn\n"), fflush(stdout);
        Sleep(n < 30 ? 30 : 200);
    }
}
