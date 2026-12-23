#include "media.h"
#include <algorithm>
#include <cmath>
#include <initguid.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dwmapi.h>
#include <dxgi1_2.h>
#include <roapi.h>
#include <winstring.h>
/* mingw-w64 defines IReference<boolean> twice, because boolean and BYTE are the same type: skip the second. */
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
namespace WGC = ABI::Windows::Graphics::Capture;
namespace WDX = ABI::Windows::Graphics::DirectX;

RECT visible_part(int w, int h, int ow, int oh) {
    int k = std::min(h, (int)std::lround((double)w * oh / ow)), top = (h - k) / 2;
    return RECT{0, top, w, top + k};
}

/* Shrinks a texture on the graphics card and brings the small picture to memory. */
class Shrinker {
public:
    ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx;
    bool open(int width, int height) {
        w = width; h = height;
        D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        /* Without a usable graphics card Windows can do the same work with the processor (WARP). */
        HRESULT r = E_FAIL;
        for (D3D_DRIVER_TYPE kind : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            r = D3D11CreateDevice(NULL, kind, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, want, 3, D3D11_SDK_VERSION, &dev, NULL, &ctx);
            if (SUCCEEDED(r)) { if (kind == D3D_DRIVER_TYPE_WARP) logf("no graphics card for the capture: using the processor"); break; }
        }
        if (FAILED(r)) { logf("no Direct3D 11: 0x%08lx", (unsigned long)r); return false; }
        /* 16 samples for each point: smooth up to 8 times smaller. */
        static const char code[] =
            "cbuffer P:register(b0){float4 r;float4 s;} Texture2D t:register(t0); SamplerState k:register(s0);"
            "void vs(uint i:SV_VertexID,out float4 p:SV_Position,out float2 u:TEXCOORD0){u=float2((i<<1)&2,i&2);p=float4(u*float2(2,-2)+float2(-1,1),0,1);}"
            "float4 ps(float4 p:SV_Position,float2 u:TEXCOORD0):SV_Target{float3 c=0;for(int y=0;y<4;y++)for(int x=0;x<4;x++)"
            "c+=t.SampleLevel(k,r.xy+(u+(float2(x,y)-1.5)*0.25*s.xy)*r.zw,0).rgb;return float4(c/16,1);}";
        HMODULE m = LoadLibraryExW(L"d3dcompiler_47.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32); pD3DCompile compile = m ? (pD3DCompile)(void *)GetProcAddress(m, "D3DCompile") : NULL;
        if (!compile) { logf("no shader compiler"); return false; }
        ComPtr<ID3DBlob> a, b, e;
        if (FAILED(compile(code, sizeof code - 1, NULL, NULL, NULL, "vs", "vs_4_0", 0, 0, &a, &e)) || FAILED(compile(code, sizeof code - 1, NULL, NULL, NULL, "ps", "ps_4_0", 0, 0, &b, &e))) {
            logf("shader: %s", e ? (const char *)e->GetBufferPointer() : "error"); return false; }
        D3D11_TEXTURE2D_DESC d = {}; d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_RENDER_TARGET;
        D3D11_BUFFER_DESC c = {}; c.ByteWidth = 32; c.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SAMPLER_DESC s = {}; s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; s.MaxLOD = D3D11_FLOAT32_MAX;
        bool ok = SUCCEEDED(dev->CreateVertexShader(a->GetBufferPointer(), a->GetBufferSize(), NULL, &vs)) && SUCCEEDED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), NULL, &ps))
            && SUCCEEDED(dev->CreateTexture2D(&d, NULL, &target)) && SUCCEEDED(dev->CreateRenderTargetView(target.Get(), NULL, &view)) && SUCCEEDED(dev->CreateBuffer(&c, NULL, &params)) && SUCCEEDED(dev->CreateSamplerState(&s, &sampler));
        d.BindFlags = 0; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ok = ok && SUCCEEDED(dev->CreateTexture2D(&d, NULL, &staging));
        if (!ok) logf("Direct3D 11 objects not created");
        return ok;
    }
    bool shrink(ID3D11Texture2D *src, const RECT &part, Picture &out) {
        D3D11_TEXTURE2D_DESC d; src->GetDesc(&d);
        /* The captured texture belongs to Windows and changes each time: a view on it is cheap. */
        ComPtr<ID3D11ShaderResourceView> srv; if (FAILED(dev->CreateShaderResourceView(src, NULL, &srv))) return false;
        float p[8] = {(float)part.left / d.Width, (float)part.top / d.Height, (float)(part.right - part.left) / d.Width, (float)(part.bottom - part.top) / d.Height, 1.f / w, 1.f / h, 0, 0};
        ctx->UpdateSubresource(params.Get(), 0, NULL, p, 0, 0);
        D3D11_VIEWPORT v = {0, 0, (float)w, (float)h, 0, 1}; ctx->RSSetViewports(1, &v);
        ctx->OMSetRenderTargets(1, view.GetAddressOf(), NULL); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ctx->IASetInputLayout(NULL);
        ctx->VSSetShader(vs.Get(), NULL, 0); ctx->PSSetShader(ps.Get(), NULL, 0); ctx->PSSetConstantBuffers(0, 1, params.GetAddressOf()); ctx->PSSetSamplers(0, 1, sampler.GetAddressOf());
        ctx->PSSetShaderResources(0, 1, srv.GetAddressOf()); ctx->Draw(3, 0);
        ID3D11ShaderResourceView *none = NULL; ctx->PSSetShaderResources(0, 1, &none);
        ctx->CopyResource(staging.Get(), target.Get());
        D3D11_MAPPED_SUBRESOURCE m; if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
        bgra_to_picture((const uint8_t *)m.pData, (int)m.RowPitch, out); ctx->Unmap(staging.Get(), 0);
        return true;
    }
private:
    int w = 0, h = 0;
    ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11Texture2D> target, staging; ComPtr<ID3D11RenderTargetView> view; ComPtr<ID3D11Buffer> params; ComPtr<ID3D11SamplerState> sampler;
};

/* A steady clock for pictures: true when the next one is due. */
struct Pace { uint64_t next = 0, step; explicit Pace(int fps) : step(1000000 / fps) {} bool due() { uint64_t n = now_us(); if (n + 500 < next) return false; next = n > next + 3 * step ? n + step : next + step; return true; } };

class SyntheticSource : public Source {
public:
    explicit SyntheticSource(const Config &c) : c(c) {}
    ~SyntheticSource() override { stop(); }
    bool start() override { running = true; thread = std::thread([this] { run(); }); return true; }
    void stop() override { running = false; if (thread.joinable()) thread.join(); }
private:
    /* A 1920x1200 picture through the same path as the game, the bands above and below included. */
    void run() {
        const int W = 1920, H = 1200; Shrinker s; Picture p; p.size(c.width, c.height); std::vector<uint32_t> px(W * H); ComPtr<ID3D11Texture2D> t; bool gpu = s.open(c.width, c.height);
        if (gpu) { D3D11_TEXTURE2D_DESC d = {}; d.Width = W; d.Height = H; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE; gpu = SUCCEEDED(s.dev->CreateTexture2D(&d, NULL, &t)); }
        logf("test pictures through %s", gpu ? "the graphics card" : "the processor");
        RECT part = visible_part(W, H, c.width, c.height); Pace pace(c.fps); int n = 0; double phase = 0; std::vector<float> a(2 * 800); uint32_t row[W]; Bytes small(c.width * c.height * 4);
        while (running) {
            if (!pace.due()) { Sleep(1); continue; }
            static const uint32_t bars[8] = {0xffffff, 0xffff00, 0x00ffff, 0x00ff00, 0xff00ff, 0xff0000, 0x0000ff, 0x202020};
            for (int x = 0; x < W; x++) row[x] = bars[(x + n * 8) / 240 % 8];
            if (gpu) {
                for (int y = 0; y < H; y++) if (y >= part.top && y < part.bottom) memcpy(&px[y * W], row, sizeof row);
                s.ctx->UpdateSubresource(t.Get(), 0, NULL, px.data(), W * 4, 0); s.shrink(t.Get(), part, p);
            } else { for (int y = 0; y < c.height; y++) for (int x = 0; x < c.width; x++) memcpy(&small[(y * c.width + x) * 4], &row[x * 2], 4); bgra_to_picture(small.data(), c.width * 4, p); }
            on_video(p, now_us());
            for (int i = 0; i < 48000 / c.fps; i++) { a[2 * i] = a[2 * i + 1] = 0.1f * (float)std::sin(phase); phase += 2 * 3.14159265358979 * 440 / 48000; }
            on_audio(a.data(), 48000 / c.fps); n++;
        }
    }
    Config c; std::thread thread; std::atomic<bool> running{false};
};

/* The game's window only, never the desktop. */
class WindowSource : public Source {
public:
    WindowSource(HWND w, const Config &c) : window(w), c(c) {}
    ~WindowSource() override { stop(); }
    bool start() override {
        DWORD pid = 0; GetWindowThreadProcessId(window, &pid);
        sound.on_audio = on_audio; sound.start(pid); running = true; thread = std::thread([this] { run(); }); return true;
    }
    void stop() override { running = false; if (thread.joinable()) thread.join(); sound.stop(); }
private:
    void run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); RoInitialize(RO_INIT_MULTITHREADED);
        if (!windows_capture()) { logf("window capture not available: copying the screen under the window"); screen_copy(); }
        RoUninitialize();
    }
    template <class T> static HRESULT factory(const wchar_t *name, ComPtr<T> &out) {
        HSTRING s; HRESULT h = WindowsCreateString(name, (UINT32)wcslen(name), &s); if (FAILED(h)) return h;
        h = RoGetActivationFactory(s, __uuidof(T), (void **)out.GetAddressOf()); WindowsDeleteString(s); return h;
    }
    /* The window without title bar and borders, inside the captured picture. */
    RECT inside(int W, int H) {
        RECT f, k; POINT o = {0, 0};
        if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &f, sizeof f)) || !GetClientRect(window, &k) || !ClientToScreen(window, &o)) return visible_part(W, H, c.width, c.height);
        int x = std::clamp((int)(o.x - f.left), 0, W - 1), y = std::clamp((int)(o.y - f.top), 0, H - 1), w = std::min((int)k.right, W - x), h = std::min((int)k.bottom, H - y);
        if (w < 16 || h < 16) return visible_part(W, H, c.width, c.height);
        RECT r = visible_part(w, h, c.width, c.height); OffsetRect(&r, x, y); return r;
    }
    bool windows_capture() {
        /* Declared here because mingw-w64 does not have windows.graphics.directx.direct3d11.interop.h. */
        struct Access : public IUnknown { virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID, void **) = 0; };
        static const GUID IID_Access = {0xa9b3d012, 0x3df2, 0x4ee3, {0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1}};
        typedef HRESULT(WINAPI * Wrap)(IDXGIDevice *, IInspectable **);
        Shrinker s; if (!s.open(c.width, c.height)) return false;
        Wrap wrap = (Wrap)(void *)GetProcAddress(GetModuleHandleW(L"d3d11.dll"), "CreateDirect3D11DeviceFromDXGIDevice"); if (!wrap) return false;
        ComPtr<IDXGIDevice> dxgi; ComPtr<IInspectable> i; ComPtr<WDX::Direct3D11::IDirect3DDevice> dev; ComPtr<IGraphicsCaptureItemInterop> interop; ComPtr<WGC::IGraphicsCaptureItem> item;
        ComPtr<WGC::IDirect3D11CaptureFramePoolStatics2> pools; ComPtr<WGC::IDirect3D11CaptureFramePool> pool; ComPtr<WGC::IGraphicsCaptureSession> session; ABI::Windows::Graphics::SizeInt32 size = {};
        const char *step = "device"; HRESULT h = s.dev.As(&dxgi);
        if (SUCCEEDED(h)) h = wrap(dxgi.Get(), &i);
        if (SUCCEEDED(h)) h = i.As(&dev);
        if (SUCCEEDED(h)) { step = "window"; h = factory(RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureItem, interop); }
        if (SUCCEEDED(h)) h = interop->CreateForWindow(window, __uuidof(WGC::IGraphicsCaptureItem), (void **)item.GetAddressOf());
        if (SUCCEEDED(h)) h = item->get_Size(&size);
        if (SUCCEEDED(h)) { step = "pool"; h = factory(RuntimeClass_Windows_Graphics_Capture_Direct3D11CaptureFramePool, pools); }
        if (SUCCEEDED(h)) h = pools->CreateFreeThreaded(dev.Get(), WDX::DirectXPixelFormat_B8G8R8A8UIntNormalized, 3, size, &pool);
        if (SUCCEEDED(h)) { step = "session"; h = pool->CreateCaptureSession(item.Get(), &session); }
        if (SUCCEEDED(h)) {
            ComPtr<WGC::IGraphicsCaptureSession2> s2; if (SUCCEEDED(session.As(&s2))) s2->put_IsCursorCaptureEnabled(false);
            ComPtr<WGC::IGraphicsCaptureSession3> s3; if (SUCCEEDED(session.As(&s3))) s3->put_IsBorderRequired(false); /* Windows 11: no yellow border */
            h = session->StartCapture();
        }
        if (FAILED(h)) { logf("window capture, %s: 0x%08lx", step, (unsigned long)h); return false; }
        logf("window capture of %d x %d", (int)size.Width, (int)size.Height);
        Pace pace(c.fps); Picture p; p.size(c.width, c.height); ComPtr<WGC::IDirect3D11CaptureFrame> last; int bad = 0;
        while (running && IsWindow(window)) {
            /* Keep only the newest picture, and send it when its time comes. */
            ComPtr<WGC::IDirect3D11CaptureFrame> f;
            while (SUCCEEDED(pool->TryGetNextFrame(&f)) && f) { last = f; f.Reset(); }
            if (!last || !pace.due()) { Sleep(1); continue; }
            ABI::Windows::Graphics::SizeInt32 now; ComPtr<WDX::Direct3D11::IDirect3DSurface> surface; ComPtr<IUnknown> u; ComPtr<ID3D11Texture2D> t;
            h = last->get_ContentSize(&now); if (SUCCEEDED(h)) h = last->get_Surface(&surface);
            if (SUCCEEDED(h)) h = surface.Get()->QueryInterface(IID_Access, (void **)u.GetAddressOf());
            if (SUCCEEDED(h)) h = static_cast<Access *>(u.Get())->GetInterface(__uuidof(ID3D11Texture2D), (void **)t.GetAddressOf());
            bool resized = SUCCEEDED(h) && (now.Width != size.Width || now.Height != size.Height) && now.Width > 0 && now.Height > 0;
            if (SUCCEEDED(h) && !resized && s.shrink(t.Get(), inside(size.Width, size.Height), p)) { bad = 0; on_video(p, now_us()); }
            else if (!resized && ++bad == 60) { logf("window capture stopped working: 0x%08lx, device 0x%08lx", (unsigned long)h, (unsigned long)s.dev->GetDeviceRemovedReason()); close(session.Get()); close(pool.Get()); return false; }
            t.Reset(); u.Reset(); surface.Reset(); close(last.Get()); last.Reset();
            if (resized) { size = now; logf("the game's window is now %d x %d", (int)size.Width, (int)size.Height); pool->Recreate(dev.Get(), WDX::DirectXPixelFormat_B8G8R8A8UIntNormalized, 3, size); }
        }
        close(session.Get()); close(pool.Get()); return true;
    }
    static void close(IUnknown *u) { ComPtr<ABI::Windows::Foundation::IClosable> k; if (u && SUCCEEDED(u->QueryInterface(__uuidof(ABI::Windows::Foundation::IClosable), (void **)k.GetAddressOf()))) k->Close(); }

    /* For PCs without the above. It copies what is on the screen where the game is, so only while the game is in front. */
    void screen_copy() {
        Pace pace(c.fps); Picture p; p.size(c.width, c.height);
        BITMAPINFO b = {}; b.bmiHeader.biSize = sizeof b.bmiHeader; b.bmiHeader.biWidth = c.width; b.bmiHeader.biHeight = -c.height; b.bmiHeader.biPlanes = 1; b.bmiHeader.biBitCount = 32;
        void *bits = NULL; HDC screen = GetDC(NULL), mem = CreateCompatibleDC(screen); HBITMAP bmp = CreateDIBSection(screen, &b, DIB_RGB_COLORS, &bits, NULL, 0); HGDIOBJ old = SelectObject(mem, bmp);
        SetStretchBltMode(mem, HALFTONE); SetBrushOrgEx(mem, 0, 0, NULL);
        while (running && IsWindow(window)) {
            if (!pace.due()) { Sleep(1); continue; }
            RECT k; POINT o = {0, 0}; HWND front = GetForegroundWindow();
            if (front != window || !GetClientRect(window, &k) || k.right < 16 || k.bottom < 16 || !ClientToScreen(window, &o)) continue;
            RECT r = visible_part(k.right, k.bottom, c.width, c.height);
            if (!StretchBlt(mem, 0, 0, c.width, c.height, screen, o.x + r.left, o.y + r.top, r.right - r.left, r.bottom - r.top, SRCCOPY)) continue;
            GdiFlush(); bgra_to_picture((const uint8_t *)bits, c.width * 4, p); on_video(p, now_us());
        }
        SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem); ReleaseDC(NULL, screen);
    }
    HWND window; Config c; std::thread thread; std::atomic<bool> running{false}; SoundCapture sound;
};
std::unique_ptr<Source> synthetic_source(const Config &c) { return std::unique_ptr<Source>(new SyntheticSource(c)); }
std::unique_ptr<Source> window_source(HWND w, const Config &c) { return std::unique_ptr<Source>(new WindowSource(w, c)); }
