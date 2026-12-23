#include "media.h"
#include <initguid.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;

/* From audioclientactivationparams.h, which mingw-w64 does not have. */
struct LoopbackParams { DWORD type /* 1: process loopback */, pid, mode /* 0: this program and those it started */; };

class Done : public IActivateAudioInterfaceCompletionHandler, public IAgileObject {
public:
    HANDLE event = CreateEventW(NULL, TRUE, FALSE, NULL);
    STDMETHODIMP QueryInterface(REFIID r, void **o) override {
        if (r == __uuidof(IUnknown) || r == __uuidof(IActivateAudioInterfaceCompletionHandler)) *o = static_cast<IActivateAudioInterfaceCompletionHandler *>(this);
        else if (r == __uuidof(IAgileObject)) *o = static_cast<IAgileObject *>(this);
        else { *o = NULL; return E_NOINTERFACE; }
        AddRef(); return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs; }
    STDMETHODIMP_(ULONG) Release() override { ULONG n = --refs; if (!n) delete this; return n; }
    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation *) override { SetEvent(event); return S_OK; }
private:
    std::atomic<ULONG> refs{1};
    virtual ~Done() { CloseHandle(event); }
};

static HRESULT program_client(DWORD pid, ComPtr<IAudioClient> &out) {
    typedef HRESULT(WINAPI * Activate)(LPCWSTR, REFIID, PROPVARIANT *, IActivateAudioInterfaceCompletionHandler *, IActivateAudioInterfaceAsyncOperation **);
    HMODULE m = LoadLibraryExW(L"mmdevapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32); Activate f = m ? (Activate)(void *)GetProcAddress(m, "ActivateAudioInterfaceAsync") : NULL;
    if (!f) return E_NOTIMPL;
    LoopbackParams p = {1, pid, 0}; PROPVARIANT v; PropVariantInit(&v); v.vt = VT_BLOB; v.blob.cbSize = sizeof p; v.blob.pBlobData = (BYTE *)&p;
    ComPtr<IActivateAudioInterfaceAsyncOperation> op; Done *done = new Done;
    HRESULT h = f(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &v, done, &op), result = E_FAIL;
    if (SUCCEEDED(h)) {
        h = WaitForSingleObject(done->event, 3000) == WAIT_OBJECT_0 ? S_OK : E_FAIL;
        ComPtr<IUnknown> u; if (SUCCEEDED(h)) h = op->GetActivateResult(&result, &u);
        if (SUCCEEDED(h)) h = result;
        if (SUCCEEDED(h)) h = u.As(&out);
    }
    done->Release(); return h;
}
static HRESULT device_client(ComPtr<IAudioClient> &out) {
    ComPtr<IMMDeviceEnumerator> e; ComPtr<IMMDevice> d;
    HRESULT h = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void **)e.GetAddressOf());
    if (SUCCEEDED(h)) h = e->GetDefaultAudioEndpoint(eRender, eConsole, &d);
    if (SUCCEEDED(h)) h = d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void **)out.GetAddressOf());
    return h;
}

void SoundCapture::start(DWORD pid) { stop(); running = true; thread = std::thread(&SoundCapture::run, this, pid); }
void SoundCapture::stop() { running = false; if (thread.joinable()) thread.join(); }
void SoundCapture::run(DWORD pid) {
    CoInitializeEx(NULL, COINIT_MULTITHREADED); SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    WAVEFORMATEX f = {WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 48000 * 8, 8, 32, 0};
    const DWORD base = AUDCLNT_STREAMFLAGS_LOOPBACK, convert = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    static const float silence[960] = {};
    bool one = true, told = false; int failed = 0;
    while (running) {
        ComPtr<IAudioClient> c; ComPtr<IAudioCaptureClient> cap; HRESULT h = E_FAIL;
        for (int way = one ? 0 : 1; way < 2; way++) {
            c.Reset(); cap.Reset();
            h = way == 0 ? program_client(pid, c) : device_client(c);
            if (SUCCEEDED(h)) h = c->Initialize(AUDCLNT_SHAREMODE_SHARED, base | convert, 400000, 0, &f, NULL);
            if (SUCCEEDED(h)) h = c->GetService(__uuidof(IAudioCaptureClient), (void **)cap.GetAddressOf());
            if (SUCCEEDED(h)) h = c->Start();
            if (!told || SUCCEEDED(h)) logf("sound of %s: 0x%08lx", way == 0 ? "the game only" : "the whole PC", (unsigned long)h);
            if (SUCCEEDED(h)) break;
            one = false;
        }
        told = true;
        /* Windows gives nothing while nobody plays: the missing time is filled with silence, so the Vita's sound never restarts. */
        uint64_t start = now_us(), sent = 0;
        while (running && SUCCEEDED(h)) {
            UINT32 n = 0; h = cap->GetNextPacketSize(&n);
            while (SUCCEEDED(h) && n) {
                BYTE *d; UINT32 frames; DWORD flags;
                if (FAILED(h = cap->GetBuffer(&d, &frames, &flags, NULL, NULL))) break;
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) { for (UINT32 i = 0; i < frames; i += 480) on_audio(silence, std::min(480u, frames - i)); } else on_audio((const float *)d, frames);
                cap->ReleaseBuffer(frames); sent += frames; h = cap->GetNextPacketSize(&n);
            }
            uint64_t due = (now_us() - start) * 48 / 1000;
            if (sent > due) { start = now_us(); sent = 0; }
            while (due > sent + 4800) { on_audio(silence, 480); sent += 480; }
            Sleep(3);
        }
        /* It stops, for example, when headphones are plugged in. No device at all: silence, and a new try every five seconds. */
        bool worked = now_us() - start > 1000000; failed = worked ? 0 : failed + 1; if (worked) one = true;
        if (running && failed < 3) logf("sound stopped 0x%08lx, starting again", (unsigned long)h);
        for (int i = 0; i < (failed < 3 ? 50 : 500) && running; i++) { on_audio(silence, 480); Sleep(10); }
    }
    CoUninitialize();
}
