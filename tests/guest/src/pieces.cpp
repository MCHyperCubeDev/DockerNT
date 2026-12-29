// Two windows with a surface of DirectComposition each, of which only parts are drawn anew, as Chrome does while a video plays: what
// is not drawn has to stay. For scripts/test_webgpu_x64.sh, which looks at them in the browser.
#define UNICODE
#include <windows.h>
#include <initguid.h>
#include <d3d11_1.h>
#include <dcomp.h>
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

static ID3D11Device* g_device;
static ID3D11DeviceContext1* g_context;
static IDCompositionDevice* g_composition;

static HRESULT fill(IDCompositionSurface* s, RECT r, float red, float green, float blue) {
    ID3D11Texture2D* t;
    ID3D11RenderTargetView* v;
    POINT at;
    HRESULT e = s->BeginDraw(&r, IID_ID3D11Texture2D, reinterpret_cast<void**>(&t), &at);
    if (FAILED(e)) return e;
    e = g_device->CreateRenderTargetView(t, 0, &v);
    if (FAILED(e)) return e;
    const float c[4] = {red, green, blue, 1};
    const D3D11_RECT all = {at.x, at.y, at.x + r.right - r.left, at.y + r.bottom - r.top};
    g_context->ClearView(v, c, &all, 1);
    v->Release();
    t->Release();
    e = s->EndDraw();
    return FAILED(e) ? e : g_composition->Commit();
}

int main() {
    WNDCLASS c = {};
    c.lpfnWndProc = DefWindowProc;
    c.lpszClassName = L"pieces";
    c.hCursor = LoadCursor(0, IDC_ARROW);
    RegisterClass(&c);
    D3D_FEATURE_LEVEL level;
    ID3D11DeviceContext* context;
    IDXGIDevice* dxgi;
    CK(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, D3D11_CREATE_DEVICE_BGRA_SUPPORT, 0, 0, D3D11_SDK_VERSION, &g_device, &level, &context));
    CK(context->QueryInterface(IID_ID3D11DeviceContext1, reinterpret_cast<void**>(&g_context)));
    CK(g_device->QueryInterface(IID_IDXGIDevice, reinterpret_cast<void**>(&dxgi)));
    CK(DCompositionCreateDevice(dxgi, __uuidof(IDCompositionDevice), reinterpret_cast<void**>(&g_composition)));
    IDCompositionSurface* s[2];
    for (int i = 0; i < 2; ++i) {
        HWND h = CreateWindowEx(WS_EX_NOREDIRECTIONBITMAP, L"pieces", i ? L"pieces two" : L"pieces", WS_POPUP | WS_VISIBLE, 100 + i * 400, 400, 300, 200, 0, 0, 0, 0);
        IDCompositionTarget* target;
        IDCompositionVisual* visual;
        CK(g_composition->CreateTargetForHwnd(h, TRUE, &target));
        CK(g_composition->CreateVisual(&visual));
        CK(g_composition->CreateSurface(300, 200, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &s[i]));
        CK(visual->SetContent(s[i]));
        CK(target->SetRoot(visual));
        CK(fill(s[i], {0, 0, 300, 200}, 1, 0, 0));
        Sleep(200);
    }
    // One gets three parts, two of which lie over each other; the other a lot of small ones, again and again.
    CK(fill(s[0], {20, 20, 80, 60}, 0, 1, 0));
    Sleep(200);
    CK(fill(s[0], {200, 100, 280, 180}, 0, 0, 1));
    Sleep(200);
    CK(fill(s[0], {60, 40, 220, 120}, 1, 1, 0));
    Sleep(200);
    for (int n = 0; n < 72; ++n) {
        const int x = n % 6 * 50, y = n / 6 % 4 * 50;
        CK(fill(s[1], {x + 10, y + 10, x + 40, y + 40}, 0, n < 48 ? .5f : 1, n < 48 ? .5f : 0));
        Sleep(30);
    }
    printf("drawn\n");
    fflush(stdout);
    for (MSG m; GetMessage(&m, 0, 0, 0) > 0;) DispatchMessage(&m);
}
