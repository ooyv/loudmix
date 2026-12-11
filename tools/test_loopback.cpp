// Experiment: is process-loopback capture taken before or after the app's session volume?
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <cstdio>
#include <cmath>

struct LoopParams { DWORD pid; DWORD mode; };
struct ActParams { DWORD type; LoopParams p; };

struct Handler : IActivateAudioInterfaceCompletionHandler {
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** p) override {
        if (r == IID_IUnknown || r == __uuidof(IActivateAudioInterfaceCompletionHandler)) { *p = this; return S_OK; }
        static const GUID IID_Agile = {0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};
        if (r == IID_Agile) { *p = this; return S_OK; }
        *p = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override { SetEvent(ev); return S_OK; }
};

typedef HRESULT (WINAPI *PFN_Act)(LPCWSTR, REFIID, PROPVARIANT*, IActivateAudioInterfaceCompletionHandler*, IActivateAudioInterfaceAsyncOperation**);

static IAudioClient* rc; static IAudioRenderClient* rr; static UINT32 rbuf; static double ph;
static void feed() {
    UINT32 pad; rc->GetCurrentPadding(&pad); UINT32 n = rbuf - pad; if (!n) return;
    BYTE* d; if (FAILED(rr->GetBuffer(n, &d))) return; float* f = (float*)d;
    for (UINT32 i = 0; i < n; i++) { float s = 0.03f * (float)sin(ph); ph += 2 * 3.14159265 * 440 / 48000; f[2*i] = f[2*i+1] = s; }
    rr->ReleaseBuffer(n, 0);
}

int main() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en; CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en);
    IMMDevice* dev; en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
    WAVEFORMATEXTENSIBLE wf = {}; wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE; wf.Format.nChannels = 2; wf.Format.nSamplesPerSec = 48000;
    wf.Format.wBitsPerSample = 32; wf.Format.nBlockAlign = 8; wf.Format.nAvgBytesPerSec = 48000 * 8; wf.Format.cbSize = 22;
    wf.Samples.wValidBitsPerSample = 32; wf.dwChannelMask = 3; wf.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&rc);
    HRESULT hr = rc->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 1000000, 0, (WAVEFORMATEX*)&wf, nullptr);
    printf("render init %08lx\n", hr);
    rc->GetBufferSize(&rbuf); rc->GetService(__uuidof(IAudioRenderClient), (void**)&rr);
    ISimpleAudioVolume* vol; rc->GetService(__uuidof(ISimpleAudioVolume), (void**)&vol);
    feed(); rc->Start();

    auto act = (PFN_Act)GetProcAddress(LoadLibraryW(L"mmdevapi.dll"), "ActivateAudioInterfaceAsync");
    ActParams ap = {1, {GetCurrentProcessId(), 0}};
    PROPVARIANT pv = {}; pv.vt = VT_BLOB; pv.blob.cbSize = sizeof(ap); pv.blob.pBlobData = (BYTE*)&ap;
    Handler h; IActivateAudioInterfaceAsyncOperation* op;
    hr = act(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &pv, &h, &op);
    printf("activate %08lx\n", hr);
    WaitForSingleObject(h.ev, 5000);
    HRESULT ahr; IUnknown* unk; op->GetActivateResult(&ahr, &unk); printf("activate result %08lx\n", ahr);
    IAudioClient* cc; unk->QueryInterface(__uuidof(IAudioClient), (void**)&cc);
    hr = cc->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, 1000000, 0, (WAVEFORMATEX*)&wf, nullptr);
    printf("capture init float %08lx\n", hr);
    IAudioCaptureClient* cap; cc->GetService(__uuidof(IAudioCaptureClient), (void**)&cap); cc->Start();

    auto measure = [&](const char* label) {
        double sum = 0; long cnt = 0; DWORD t0 = GetTickCount();
        while (GetTickCount() - t0 < 700) {
            feed(); Sleep(5);
            UINT32 n; while (SUCCEEDED(cap->GetNextPacketSize(&n)) && n) {
                BYTE* d; UINT32 fr; DWORD fl; cap->GetBuffer(&d, &fr, &fl, nullptr, nullptr);
                if (GetTickCount() - t0 > 250 && !(fl & AUDCLNT_BUFFERFLAGS_SILENT)) { float* f = (float*)d; for (UINT32 i = 0; i < fr * 2; i++) sum += f[i] * f[i]; }
                if (GetTickCount() - t0 > 250) cnt += fr * 2;
                cap->ReleaseBuffer(fr);
            }
        }
        printf("%-12s rms=%.5f (samples %ld)\n", label, cnt ? sqrt(sum / cnt) : 0.0, cnt);
    };
    IAudioEndpointVolume* ev; dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&ev);
    float ms; ev->GetMasterVolumeLevelScalar(&ms); printf("endpoint scalar=%.3f\n", ms);
    measure("vol=1.0");
    float pts[] = {0.75f, 0.5f, 0.25f, 0.1f, 0.05f};
    for (float p : pts) { vol->SetMasterVolume(p, nullptr); char b[32]; sprintf(b, "vol=%.2f", p); measure(b); }
    vol->SetMasterVolume(1.0f, nullptr);
    ev->SetMasterVolumeLevelScalar(ms * 0.5f, nullptr); measure("endpoint/2");
    ev->SetMasterVolumeLevelScalar(ms, nullptr);
    rc->Stop(); cc->Stop();
    return 0;
}
