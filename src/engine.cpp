// Loudmix - audio engine
// Threads:
//   audio thread  (MMCSS "Pro Audio"): waits on WASAPI events, captures mic + apps, mixes, renders.
//   house thread  (normal priority):   opens/reopens devices, attaches to app processes, syncs
//                                       Windows app volumes, decodes soundboard clips.
#include "engine.h"
#include <avrt.h>
#include <shlobj.h>
#include <shellapi.h>
#include <thread>
#include <propsys.h>
#include "rnnoise.h"

static const GUID kSubFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kSubPcm   = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const PROPERTYKEY kFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
static const GUID kIID_IAgileObject = {0x94ea2b94, 0xe9cc, 0x49e0, {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}};

// ------------------------------------------------------------------ Stream helpers
Stream::~Stream() {
    if (client) client->Stop();
    SafeRelease(cap);
    SafeRelease(ren);
    SafeRelease(client);
    if (ev) CloseHandle(ev);
}

AppSource::~AppSource() {
    for (auto* v : vols) v->Release();
    if (proc) CloseHandle(proc);
}

static WAVEFORMATEXTENSIBLE EngineFormat() {
    WAVEFORMATEXTENSIBLE wf = {};
    wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wf.Format.nChannels = 2;
    wf.Format.nSamplesPerSec = kRate;
    wf.Format.wBitsPerSample = 32;
    wf.Format.nBlockAlign = 8;
    wf.Format.nAvgBytesPerSec = kRate * 8;
    wf.Format.cbSize = 22;
    wf.Samples.wValidBitsPerSample = 32;
    wf.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    wf.SubFormat = kSubFloat;
    return wf;
}

static std::wstring DeviceName(IMMDevice* dev) {
    std::wstring name;
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR) name = v.pwszVal;
        PropVariantClear(&v);
        ps->Release();
    }
    return name;
}

// Takes ownership of `c`.
static std::unique_ptr<Stream> InitClient(IAudioClient* c, bool capture, bool loopback, REFERENCE_TIME dur, const char* what) {
    auto s = std::make_unique<Stream>();
    s->client = c;
    WAVEFORMATEXTENSIBLE wf = EngineFormat();
    DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (loopback) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
    HRESULT hr = c->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, dur, 0, (WAVEFORMATEX*)&wf, nullptr);
    if (FAILED(hr)) { Log("%s: Initialize failed 0x%08lx", what, hr); return nullptr; }
    s->ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (FAILED(hr = c->SetEventHandle(s->ev))) { Log("%s: SetEventHandle 0x%08lx", what, hr); return nullptr; }
    c->GetBufferSize(&s->bufFrames);
    if (capture) hr = c->GetService(__uuidof(IAudioCaptureClient), (void**)&s->cap);
    else hr = c->GetService(__uuidof(IAudioRenderClient), (void**)&s->ren);
    if (FAILED(hr)) { Log("%s: GetService 0x%08lx", what, hr); return nullptr; }
    if (!capture) {  // pre-roll silence
        BYTE* d;
        if (SUCCEEDED(s->ren->GetBuffer(s->bufFrames, &d))) s->ren->ReleaseBuffer(s->bufFrames, AUDCLNT_BUFFERFLAGS_SILENT);
    }
    if (FAILED(hr = c->Start())) { Log("%s: Start 0x%08lx", what, hr); return nullptr; }
    Log("%s: open, buffer %u frames", what, s->bufFrames);
    return s;
}

static std::unique_ptr<Stream> OpenEndpoint(IMMDeviceEnumerator* en, const std::wstring& id, EDataFlow flow,
                                            REFERENCE_TIME dur, std::wstring* name, const char* what) {
    IMMDevice* dev = nullptr;
    HRESULT hr = id.empty() ? en->GetDefaultAudioEndpoint(flow, eConsole, &dev) : en->GetDevice(id.c_str(), &dev);
    if (FAILED(hr) || !dev) { Log("%s: no device (0x%08lx)", what, hr); return nullptr; }
    *name = DeviceName(dev);
    DWORD state = 0;
    dev->GetState(&state);
    IAudioClient* c = nullptr;
    hr = (state == DEVICE_STATE_ACTIVE) ? dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&c) : E_FAIL;
    dev->Release();
    if (FAILED(hr)) { Log("%s: Activate 0x%08lx", what, hr); return nullptr; }
    return InitClient(c, flow == eCapture, false, dur, what);
}

// Exclusive mode skips the Windows mixer, so recorders that capture "all apps"
// (process loopback) can't record Loudmix's output a second time: they already
// get it through the virtual mic. Timer-driven, so GetCurrentPadding works as in shared mode.
enum { EX_F32 = 1, EX_I32, EX_I24IN32, EX_I24, EX_I16 };
static std::unique_ptr<Stream> OpenExclusiveRender(IMMDeviceEnumerator* en, const std::wstring& id, std::wstring* name, const char* what) {
    IMMDevice* dev = nullptr;
    if (FAILED(en->GetDevice(id.c_str(), &dev)) || !dev) return nullptr;
    *name = DeviceName(dev);
    auto activate = [&]() { IAudioClient* c = nullptr; dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&c); return c; };
    static const struct { int fmt, bits, valid; } kTry[] = {
        {EX_F32, 32, 32}, {EX_I32, 32, 32}, {EX_I24IN32, 32, 24}, {EX_I24, 24, 24}, {EX_I16, 16, 16}};
    std::unique_ptr<Stream> out;
    IAudioClient* c = activate();
    for (auto& t : kTry) {
        if (!c) break;
        WAVEFORMATEXTENSIBLE wf = EngineFormat();
        wf.Format.wBitsPerSample = (WORD)t.bits;
        wf.Format.nBlockAlign = (WORD)(2 * t.bits / 8);
        wf.Format.nAvgBytesPerSec = kRate * wf.Format.nBlockAlign;
        wf.Samples.wValidBitsPerSample = (WORD)t.valid;
        if (t.fmt != EX_F32) wf.SubFormat = kSubPcm;
        if (c->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, (WAVEFORMATEX*)&wf, nullptr) != S_OK) continue;
        REFERENCE_TIME dur = 300000;
        HRESULT hr = c->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, 0, dur, dur, (WAVEFORMATEX*)&wf, nullptr);
        if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
            UINT32 f = 0;
            c->GetBufferSize(&f);
            c->Release();
            c = activate();
            dur = (REFERENCE_TIME)(1e7 * f / kRate + 0.5);
            hr = c ? c->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, 0, dur, dur, (WAVEFORMATEX*)&wf, nullptr) : E_FAIL;
        }
        if (FAILED(hr)) { Log("%s: exclusive %d-bit failed 0x%08lx", what, t.valid, hr); break; }
        auto s = std::make_unique<Stream>();
        s->client = c;
        c = nullptr;
        s->exFmt = t.fmt;
        s->exBytes = t.bits / 8;
        s->client->GetBufferSize(&s->bufFrames);
        if (FAILED(s->client->GetService(__uuidof(IAudioRenderClient), (void**)&s->ren))) break;
        BYTE* d;
        if (SUCCEEDED(s->ren->GetBuffer(s->bufFrames, &d))) s->ren->ReleaseBuffer(s->bufFrames, AUDCLNT_BUFFERFLAGS_SILENT);
        if (FAILED(s->client->Start())) break;
        Log("%s: open exclusive (%d-bit%s), buffer %u frames", what, t.valid, t.fmt == EX_F32 ? " float" : "", s->bufFrames);
        out = std::move(s);
        break;
    }
    if (c) c->Release();
    dev->Release();
    return out;
}

// Engine float stereo -> the exclusive device format.
static void WriteExclusive(const Stream* s, BYTE* d, const float* mix, int n) {
    if (s->exFmt == EX_F32) { memcpy(d, mix, sizeof(float) * 2 * n); return; }
    for (int i = 0; i < 2 * n; i++) {
        float x = std::max(-1.0f, std::min(1.0f, mix[i]));
        switch (s->exFmt) {
            case EX_I32: case EX_I24IN32: ((int32_t*)d)[i] = (int32_t)lrintf(x * 2147483392.0f); break;
            case EX_I24: { int32_t v = (int32_t)lrintf(x * 8388607.0f); BYTE* p = d + 3 * i; p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16); break; }
            default: ((int16_t*)d)[i] = (int16_t)lrintf(x * 32767.0f); break;
        }
    }
}

static std::wstring FindCableRender(IMMDeviceEnumerator* en, std::wstring* name) {
    std::wstring found;
    IMMDeviceCollection* col = nullptr;
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) return found;
    UINT n = 0;
    col->GetCount(&n);
    for (UINT i = 0; i < n && found.empty(); i++) {
        IMMDevice* d = nullptr;
        if (FAILED(col->Item(i, &d))) continue;
        std::wstring nm = DeviceName(d);
        if (nm.find(L"VB-Audio Virtual Cable") != std::wstring::npos && nm.find(L"CABLE In") != std::wstring::npos) {
            LPWSTR id = nullptr;
            if (SUCCEEDED(d->GetId(&id))) { found = id; CoTaskMemFree(id); *name = nm; }
        }
        d->Release();
    }
    col->Release();
    return found;
}

// ------------------------------------------------------------------ process loopback activation
struct ActivateHandler final : public IActivateAudioInterfaceCompletionHandler {
    std::atomic<ULONG> ref{1};
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~ActivateHandler() { CloseHandle(done); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** p) override {
        if (r == IID_IUnknown || r == __uuidof(IActivateAudioInterfaceCompletionHandler) || r == kIID_IAgileObject) {
            *p = this; AddRef(); return S_OK;
        }
        *p = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --ref; if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override { SetEvent(done); return S_OK; }
};

typedef HRESULT(WINAPI* PFN_ActivateAsync)(LPCWSTR, REFIID, PROPVARIANT*, IActivateAudioInterfaceCompletionHandler*, IActivateAudioInterfaceAsyncOperation**);

static IAudioClient* ActivateProcessLoopback(DWORD pid) {
    static PFN_ActivateAsync act = (PFN_ActivateAsync)(void*)GetProcAddress(LoadLibraryW(L"mmdevapi.dll"), "ActivateAudioInterfaceAsync");
    if (!act) return nullptr;
    struct { DWORD type; DWORD pid; DWORD mode; } params = {1 /*PROCESS_LOOPBACK*/, pid, 0 /*INCLUDE_TARGET_PROCESS_TREE*/};
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(params);
    pv.blob.pBlobData = (BYTE*)&params;
    auto* h = new ActivateHandler();
    IActivateAudioInterfaceAsyncOperation* op = nullptr;
    HRESULT hr = act(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &pv, h, &op);
    IAudioClient* client = nullptr;
    if (SUCCEEDED(hr) && WaitForSingleObject(h->done, 4000) == WAIT_OBJECT_0) {
        HRESULT ahr = E_FAIL;
        IUnknown* unk = nullptr;
        if (SUCCEEDED(op->GetActivateResult(&ahr, &unk)) && SUCCEEDED(ahr) && unk) {
            unk->QueryInterface(__uuidof(IAudioClient), (void**)&client);
        }
        if (unk) unk->Release();
        if (!client) Log("process loopback pid %lu: activate result 0x%08lx", pid, ahr);
    } else {
        Log("process loopback pid %lu: ActivateAudioInterfaceAsync 0x%08lx", pid, hr);
    }
    if (op) op->Release();
    h->Release();
    return client;
}

// ------------------------------------------------------------------ device notifications
struct NotifyClient final : public IMMNotificationClient {
    Engine* e;
    std::atomic<bool>* defCapture;
    std::atomic<bool>* defRender;
    std::atomic<bool>* changed;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** p) override {
        if (r == IID_IUnknown || r == __uuidof(IMMNotificationClient)) { *p = this; return S_OK; }
        *p = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { *changed = true; return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { *changed = true; return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { *changed = true; return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow f, ERole role, LPCWSTR) override {
        if (role == eConsole) { if (f == eCapture) *defCapture = true; else if (f == eRender) *defRender = true; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};
static std::atomic<bool> g_defCapture{false}, g_defRender{false}, g_devChanged{false};

// ------------------------------------------------------------------ Engine
Engine::Engine() {
    for (auto& h : hk) h = 0;
    hk[HK_MUTE_TOGGLE] = HkPack('M', true, true, false);
    hk[HK_EARRAPE_TOGGLE] = HkPack('E', true, true, false);
    hk[HK_VOICE_CYCLE] = HkPack('V', true, true, false);
    hk[HK_APPS_UP] = HkPack(VK_UP, true, true, false);
    hk[HK_APPS_DOWN] = HkPack(VK_DOWN, true, true, false);
    hk[HK_SB_STOP] = HkPack(VK_END, true, true, false);
    hk[HK_CLIP_SAVE] = HkPack(VK_F10, true, true, false);
}
Engine::~Engine() { Stop(); }

bool Engine::Start() {
    if (running_) return true;
    micF_.Init(32768, 1200);
    micM_.Init(32768, 1200);
    mix_.assign(kMaxBlock * 2, 0);
    tmp_.assign(kMaxBlock * 2, 0);
    mono_.assign(kMaxBlock, 0);
    test_.assign((size_t)kRate * 8, 0.0f);
    HRSRC fr = FindResourceW(nullptr, MAKEINTRESOURCEW(202), MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    HGLOBAL fg = fr ? LoadResource(nullptr, fr) : nullptr;
    chaos_.Init(fg ? (const uint8_t*)LockResource(fg) : nullptr, fr ? SizeofResource(nullptr, fr) : 0);  // makes the EARRAPE intro sounds (explosion, air horn, bass drop, ...)
    if (!cue_) {
        cue_ = std::make_shared<Clip>();
        const int n = (int)(0.2f * kRate);
        cue_->pcm.assign((size_t)n * 2, 0.0f);
        for (int i = 0; i < n; i++) {
            float t = i / (float)kRate, f = t < 0.08f ? 1320.0f : 1760.0f, tt = t < 0.08f ? t : t - 0.08f;
            float x = sinf(2 * kPi * f * t) * 0.25f * expf(-tt / 0.05f) * std::min(1.0f, tt / 0.003f);
            cue_->pcm[2 * i] = cue_->pcm[2 * i + 1] = x;
        }
        cue_->loaded = true;
    }
    if (!rnn_) rnn_ = rnnoise_create(nullptr);
    if (p.myVoiceHz > 0) { vfx_.sh.learnedHz = p.myVoiceHz; vfx_.sh.learnedFrames = 400; }  // learned last time
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    quit_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    running_ = true;
    houseThread_ = CreateThread(nullptr, 0, HouseThreadProc, this, 0, nullptr);
    volThread_ = CreateThread(nullptr, 0, VolThreadProc, this, 0, nullptr);
    audioThread_ = CreateThread(nullptr, 0, AudioThreadProc, this, 0, nullptr);
    return audioThread_ && houseThread_ && volThread_;
}

void Engine::Stop() {
    if (!running_) return;
    running_ = false;
    SetEvent(quit_);
    SetEvent(wake_);
    HANDLE th[3] = {audioThread_, houseThread_, volThread_};
    WaitForMultipleObjects(3, th, TRUE, 5000);
    CloseHandle(audioThread_);
    CloseHandle(houseThread_);
    CloseHandle(volThread_);
    audioThread_ = houseThread_ = volThread_ = nullptr;
    LockX l(lock);
    mic_.reset(); friends_.reset(); monitor_.reset();
    for (auto& a : apps) a->st.reset();
    graveyard_.clear();
    voices_.clear();
    if (rnn_) { rnnoise_destroy(rnn_); rnn_ = nullptr; }
}

void Engine::TestRecord() {
    LockX l(lock);
    testLen_ = 0;
    testPos_ = 0;
    p.testProgress = 0;
    p.testState = TS_RECORDING;
}
void Engine::TestPlay() {
    LockX l(lock);
    testPos_ = 0;
    p.testState = testLen_ ? TS_PLAYING : TS_IDLE;
}

void Engine::RequestReopen(bool mic, bool fr, bool mon) {
    if (mic) reopenMic_ = true;
    if (fr) reopenFriends_ = true;
    if (mon) reopenMonitor_ = true;
}

std::shared_ptr<AppSource> Engine::AddApp(const std::wstring& exe, const std::wstring& display, bool dedicated) {
    std::wstring lower = ToLowerW(exe);
    dedicated = dedicated && IsBrowserExe(lower);
    LockX l(lock);
    for (auto& a : apps) if (!a->removed && a->exe == lower && a->dedicated == dedicated) return a;
    auto a = std::make_shared<AppSource>();
    a->exe = lower;
    a->dedicated = dedicated;
    a->display = display.empty() ? lower : display;
    a->ring.Init(32768, 1440);
    apps.push_back(a);
    rescanNow_ = true;
    return a;
}

void Engine::RemoveApp(const std::shared_ptr<AppSource>& a) {
    a->removed = true;  // the audio thread unlinks it and frees its stream
    SetEvent(wake_);
}

// Soundboard sounds live in Loudmix's own Sounds folder: adding a sound copies it there, so it keeps
// working after the original file is moved or deleted. Only Remove in the app deletes that copy.
std::wstring SoundsDir() { return AppDataDir() + L"Sounds\\"; }

static bool IsKeptSound(const std::wstring& p) {
    const std::wstring d = SoundsDir();
    return p.size() > d.size() && _wcsnicmp(p.c_str(), d.c_str(), d.size()) == 0;
}

static std::wstring FileNameOf(const std::wstring& p) {
    size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? p : p.substr(s + 1);
}

std::wstring Engine::DefaultClipName(const std::wstring& path) {
    std::wstring n = FileNameOf(path);
    size_t dot = n.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) n.resize(dot);
    return n;
}

// a free path in the Sounds folder for "name.ext" (adds " (2)", " (3)"... when taken)
static std::wstring FreeSoundPath(const std::wstring& stem, const std::wstring& ext) {
    std::wstring d = SoundsDir();
    CreateDirectoryW(d.c_str(), nullptr);
    std::wstring p = d + stem + ext;
    for (int k = 2; GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES && k < 10000; k++)
        p = d + stem + L" (" + std::to_wstring(k) + L")" + ext;
    return p;
}

std::shared_ptr<Clip> Engine::AddClip(const std::wstring& path) {
    auto c = std::make_shared<Clip>();
    c->path = path;
    c->name = DefaultClipName(path);
    LockX l(lock);
    clips.push_back(c);
    return c;
}

void Engine::RemoveClip(const std::shared_ptr<Clip>& c) {
    std::wstring path;
    {
        LockX l(lock);
        voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [&](const Voice& v) { return v.clip == c; }), voices_.end());
        clips.erase(std::remove(clips.begin(), clips.end(), c), clips.end());
        path = c->path;
        for (auto& o : clips) if (_wcsicmp(o->path.c_str(), path.c_str()) == 0) path.clear();  // still used
    }
    if (!path.empty() && IsKeptSound(path)) {  // our own copy: to the Recycle Bin, never the user's original
        std::wstring from = path;
        from.push_back(L'\0');
        SHFILEOPSTRUCTW op = {};
        op.wFunc = FO_DELETE;
        op.pFrom = from.c_str();
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
        SHFileOperationW(&op);
    }
}

// A playing copy of a clip, limited to its trimmed part. Call with the lock held.
Engine::Voice Engine::MakeVoice(const std::shared_ptr<Clip>& c, bool preview, float fromSec) {
    Voice v;
    v.clip = c;
    const size_t total = c->pcm.size() / 2;
    size_t a = (size_t)std::max(0.0, (double)c->trimStart * kRate), b = total;
    if (c->trimEnd > 0) b = std::min(total, (size_t)((double)c->trimEnd * kRate));
    a = std::min(a, total);
    if (b < a + 480) { a = 0; b = total; }  // a broken trim plays the whole sound
    v.start = a;
    v.end = b;
    v.fin = (size_t)(std::max(0.0f, c->fadeIn.load()) * kRate);
    v.fout = (size_t)(std::max(0.0f, c->fadeOut.load()) * kRate);
    size_t from = a;
    if (fromSec >= 0) from = Clamp((size_t)((double)fromSec * kRate), a, b > 480 ? b - 480 : a);
    v.pf = v.pm = from;
    v.preview = preview;
    v.doneF = preview || !friends_;
    v.doneM = !monitor_;
    return v;
}

void Engine::ToggleClip(const std::shared_ptr<Clip>& c) {
    LockX l(lock);
    size_t before = voices_.size();
    voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [&](const Voice& v) { return v.clip == c && !v.preview; }), voices_.end());
    if (voices_.size() == before && c->loaded && voices_.size() < 32) {
        voices_.push_back(MakeVoice(c, false));
        c->playing = true;
    } else {
        c->playing = false;
    }
}

void Engine::PreviewClip(const std::shared_ptr<Clip>& c, float fromSec) {
    LockX l(lock);
    voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [](const Voice& v) { return v.preview; }), voices_.end());
    if (!c->loaded || !monitor_) return;
    voices_.push_back(MakeVoice(c, true, fromSec));
    c->previewPos = (float)(voices_.back().pm / (double)kRate);
}

void Engine::StopPreview() {
    LockX l(lock);
    voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [](const Voice& v) { return v.preview; }), voices_.end());
    for (auto& c : clips) c->previewPos = -1;
}

void Engine::StopAllClips() {
    LockX l(lock);
    voices_.clear();
    for (auto& c : clips) c->playing = false;
}

std::vector<DevInfo> Engine::ListDevices(EDataFlow flow) {
    std::vector<DevInfo> out;
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en))) return out;
    std::wstring defId;
    IMMDevice* def = nullptr;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(flow, eConsole, &def))) {
        LPWSTR id = nullptr;
        if (SUCCEEDED(def->GetId(&id))) { defId = id; CoTaskMemFree(id); }
        def->Release();
    }
    IMMDeviceCollection* col = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col))) {
        UINT n = 0;
        col->GetCount(&n);
        for (UINT i = 0; i < n; i++) {
            IMMDevice* d = nullptr;
            if (FAILED(col->Item(i, &d))) continue;
            LPWSTR id = nullptr;
            if (SUCCEEDED(d->GetId(&id))) {
                DevInfo di;
                di.id = id;
                di.name = DeviceName(d);
                di.isDefault = (di.id == defId);
                out.push_back(di);
                CoTaskMemFree(id);
            }
            d->Release();
        }
        col->Release();
    }
    en->Release();
    return out;
}

// ================================================================== house thread
DWORD WINAPI Engine::HouseThreadProc(LPVOID self) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ((Engine*)self)->HouseLoop();
    CoUninitialize();
    return 0;
}

void Engine::HouseLoop() {
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&houseEnum_);
    if (!houseEnum_) { Log("house: no device enumerator"); return; }
    notify_ = new NotifyClient();
    notify_->e = this;
    notify_->defCapture = &g_defCapture;
    notify_->defRender = &g_defRender;
    notify_->changed = &g_devChanged;
    houseEnum_->RegisterEndpointNotificationCallback(notify_);

    DWORD lastScan = 0, lastDeadCheck = 0, lastRetry = GetTickCount();
    while (running_) {
        DWORD now = GetTickCount();
        // react to Windows device changes
        if (g_defCapture.exchange(false)) { LockS l(lock); if (micId.empty()) reopenMic_ = true; }
        if (g_defRender.exchange(false)) { LockS l(lock); if (monitorId.empty()) reopenMonitor_ = true; }
        if (g_devChanged.exchange(false)) {
            devicesVersion++;
            if (!micOk) reopenMic_ = true;
            if (!friendsOk) reopenFriends_ = true;
            if (!monitorOk) reopenMonitor_ = true;
        }
        if (now - lastDeadCheck >= 1000) {
            lastDeadCheck = now;
            LockS l(lock);
            if (mic_ && mic_->dead) reopenMic_ = true;
            if (friends_ && friends_->dead) reopenFriends_ = true;
            if (monitor_ && monitor_->dead) reopenMonitor_ = true;
        }
        if (now - lastRetry >= 5000) {  // devices that were missing: try again now and then
            lastRetry = now;
            if (!micOk) reopenMic_ = true;
            if (!monitorOk) reopenMonitor_ = true;
            if (!friendsOk) reopenFriends_ = true;
        }
        OpenDevices();
        bool full = rescanNow_.exchange(false) || now - lastScan >= 2000;
        if (full) lastScan = now;
        UpdateApps(full);
        ReplayHouse();
        LoadClips();
        WaitForSingleObject(quit_, 100);
    }
    houseEnum_->UnregisterEndpointNotificationCallback(notify_);
    delete notify_;
    notify_ = nullptr;
    SafeRelease(houseEnum_);
}

void Engine::OpenDevices() {
    if (reopenMic_.exchange(false)) {
        std::wstring id, name;
        { LockS l(lock); id = micId; }
        auto s = OpenEndpoint(houseEnum_, id, eCapture, 500000, &name, "mic");
        if (!s && !id.empty()) Log("mic: chosen device unavailable");
        LockX l(lock);
        Bury(mic_);
        mic_ = std::move(s);
        micName = name;
        micOk = mic_ != nullptr;
        micF_.Reset();
        micM_.Reset();
    }
    if (reopenFriends_.exchange(false)) {
        std::wstring id, name, cableName;
        { LockS l(lock); id = friendsId; }
        std::wstring cable = FindCableRender(houseEnum_, &cableName);
        cableInstalled = !cable.empty();
        std::unique_ptr<Stream> s;
        if (id.empty()) id = cable;
        bool hidden = false;
        if (!id.empty() && p.hideFromRecorders) {
            s = OpenExclusiveRender(houseEnum_, id, &name, "friends");
            hidden = s != nullptr;
            if (!hidden) Log("friends: exclusive mode unavailable, using shared mode (recorders may capture Loudmix twice)");
        }
        if (!id.empty() && !s) s = OpenEndpoint(houseEnum_, id, eRender, 200000, &name, "friends");
        friendsHidden = hidden;
        LockX l(lock);
        Bury(friends_);
        friends_ = std::move(s);
        friendsName = friends_ ? name : L"";
        friendsOk = friends_ != nullptr;
        for (auto& v : voices_) if (!friends_) v.doneF = true;
    }
    if (reopenMonitor_.exchange(false)) {
        std::wstring id, name;
        { LockS l(lock); id = monitorId; }
        auto s = OpenEndpoint(houseEnum_, id, eRender, 300000, &name, "monitor");
        LockX l(lock);
        Bury(monitor_);
        monitor_ = std::move(s);
        monitorName = name;
        monitorOk = monitor_ != nullptr;
        for (auto& v : voices_) if (!monitor_) v.doneM = true;
    }
}

// ================================================================== volume thread
// The "You" fader is the app's own Windows volume. Windows applies it before process loopback, so
// what Loudmix captures is the app's sound times v (measured: exactly v, a step 23-34 ms after the
// change). The friends copy is boosted by 1/v. Rules that keep it from ever being too loud:
//  - "0%" is a floor of 0.001% (-100 dB): you can't hear it, but friends still get a clean copy.
//  - Volume up: the boost drops BEFORE Windows is told, so louder audio never meets the old boost.
//  - Volume down: the bigger boost starts only kBoostWait (60 ms) after the change; it lands within ~35 ms.
//  - Changes made elsewhere (Windows mixer) are seen within ~10 ms, well before they reach the capture.
static constexpr float kVolFloor = 1e-5f;
static constexpr double kBoostWait = 60 * 1e4;  // 60 ms in 100 ns units (measured landing: 23-34 ms)
static const GUID kLoudmixVolCtx = {0x6c0d1b7e, 0x4f2a, 0x4a51, {0x9b, 0x3e, 0x1d, 0x77, 0x2a, 0x40, 0x5c, 0x11}};

static double Now100ns() {
    static double f = 0;
    LARGE_INTEGER c;
    if (!f) { LARGE_INTEGER q; QueryPerformanceFrequency(&q); f = (double)q.QuadPart; }
    QueryPerformanceCounter(&c);
    return c.QuadPart * 1e7 / f;  // same clock and units as the capture timestamps
}

DWORD WINAPI Engine::VolThreadProc(LPVOID self) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ((Engine*)self)->VolLoop();
    CoUninitialize();
    return 0;
}

void Engine::PushVolEvent(AppSource* a, float boost) {
    LockX l(lock);
    if (a->volEv.size() >= 64) {  // merge the two oldest: smaller boost, later end = still safe
        a->volEv[1].boost = std::min(a->volEv[0].boost, a->volEv[1].boost);
        a->volEv.erase(a->volEv.begin());
    }
    a->volEv.push_back({Now100ns() + kBoostWait, boost});  // the safety net is released when it settles
}

// Windows tells us when any app opens a new audio session (it starts at its own volume, often 100%):
// the volume thread then evens it out right away, usually before it plays anything.
namespace {
struct NewSessionWatch final : public IAudioSessionNotification {
    std::atomic<ULONG> ref{1};
    HANDLE wake;
    explicit NewSessionWatch(HANDLE w) : wake(w) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** p) override {
        if (r == IID_IUnknown || r == __uuidof(IAudioSessionNotification)) { *p = this; AddRef(); return S_OK; }
        *p = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --ref; if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE OnSessionCreated(IAudioSessionControl*) override { SetEvent(wake); return S_OK; }
};
}

void Engine::VolLoop() {
    IMMDeviceEnumerator* en = nullptr;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en);
    if (!en) { Log("volume: no device enumerator"); return; }
    HANDLE newSession = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    NewSessionWatch* watch = new NewSessionWatch(newSession);
    std::vector<IAudioSessionManager2*> watched;
    DWORD watchedAt = 0;
    auto unwatch = [&] {
        for (auto* m : watched) { m->UnregisterSessionNotification(watch); m->Release(); }
        watched.clear();
    };
    auto rewatch = [&] {  // every render device; again now and then for devices plugged in later
        unwatch();
        IMMDeviceCollection* col = nullptr;
        if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) return;
        UINT n = 0;
        col->GetCount(&n);
        for (UINT i = 0; i < n; i++) {
            IMMDevice* d = nullptr;
            if (FAILED(col->Item(i, &d))) continue;
            IAudioSessionManager2* m = nullptr;
            if (SUCCEEDED(d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&m))) {
                IAudioSessionEnumerator* se = nullptr;
                if (SUCCEEDED(m->GetSessionEnumerator(&se))) se->Release();  // Windows only sends news after this
                if (SUCCEEDED(m->RegisterSessionNotification(watch))) watched.push_back(m);
                else m->Release();
            }
            d->Release();
        }
        col->Release();
        watchedAt = GetTickCount();
    };
    rewatch();
    // 10 ms ticks without raising the whole system's timer resolution
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /*CREATE_WAITABLE_TIMER_HIGH_RESOLUTION*/, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
#ifdef LOUDMIX_TEST_INSTANCE
    // test copies only: LOUDMIX_TEST_ME_SCRIPT="ms=volume;ms=volume;..." moves the first app's "You" fader
    std::vector<std::pair<double, float>> script;
    if (const char* sc = getenv("LOUDMIX_TEST_ME_SCRIPT"))
        for (const char* p = sc; *p;) {
            double ms = atof(p); const char* eq = strchr(p, '='); if (!eq) break;
            script.push_back({ms, (float)atof(eq + 1)});
            const char* semi = strchr(eq, ';'); if (!semi) break; p = semi + 1;
        }
    size_t scriptAt = 0;
    double scriptT0 = 0;
#endif
    while (running_) {
        std::vector<std::shared_ptr<AppSource>> list;
        { LockS l(lock); list = apps; }
#ifdef LOUDMIX_TEST_INSTANCE
        if (!list.empty() && list[0]->state == 1 && scriptAt < script.size()) {
            if (!scriptT0) scriptT0 = Now100ns();
            while (scriptAt < script.size() && Now100ns() - scriptT0 >= script[scriptAt].first * 1e4) {
                list[0]->me = script[scriptAt++].second;
                list[0]->meDirty = true;
            }
        }
#endif
        for (auto& a : list) VolTick(a.get(), en);
        if (GetTickCount() - watchedAt > 10000) rewatch();
        LARGE_INTEGER due;
        due.QuadPart = -100000;
        HANDLE hs[3] = {quit_, newSession, timer};
        DWORD w;
        if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) w = WaitForMultipleObjects(3, hs, FALSE, 50);
        else w = WaitForMultipleObjects(2, hs, FALSE, 10);
        if (w == WAIT_OBJECT_0 + 1)  // a new audio session somewhere: look at every app's sessions now
            for (auto& a : list) a->volsAt = GetTickCount() - 100000;
    }
    unwatch();
    watch->Release();
    CloseHandle(newSession);
    if (timer) CloseHandle(timer);
    LockS l(lock);
    for (auto& a : apps) { for (auto* v : a->vols) v->Release(); a->vols.clear(); }
    en->Release();
}

void Engine::VolTick(AppSource* a, IMMDeviceEnumerator* en) {
    DWORD pid;
    { LockS l(lock); pid = a->pid; }
    if (a->removed || !pid) {
        for (auto* v : a->vols) v->Release();
        a->vols.clear();
        a->volsPid = 0;
        a->lastV = -1;
        return;
    }
    DWORD now = GetTickCount();
    if (a->volsPid != pid || now - a->volsAt >= 1000u) {  // new sessions also wake us at once (NewSessionWatch)
        for (auto* v : a->vols) v->Release();
        bool muted = false;
        a->vols = GetAppVolumes(en, a->exe, pid, &muted);
        a->volsPid = pid;
        a->volsAt = now;
        // process loopback adds up all of the app's sessions: keep them at one volume
        // (a new session starts at its own volume; the capture guard covers it until this point)
        bool fixed = false;
        if (a->lastV > 0)
            for (auto* sv : a->vols) {
                float x = 1;
                if (SUCCEEDED(sv->GetMasterVolume(&x)) && fabsf(x - a->lastV) > a->lastV * 1e-3f + 1e-7f) {
                    sv->SetMasterVolume(a->lastV, &kLoudmixVolCtx);
                    fixed = true;
                }
            }
        if (fixed) Log("app %s: evened out its audio sessions", ToUtf8(a->exe).c_str());
        else if (a->guardOn && a->lastV > 0) Log("app %s: sessions match, releasing the boost guard", ToUtf8(a->exe).c_str());
        if ((fixed || a->guardOn) && a->lastV > 0) {
            a->guardOn = false;
            PushVolEvent(a, 1.0f / a->lastV);  // releases the guard once the fix has surely reached the capture
        }
    }
    if (a->vols.empty()) { a->winMuted = false; return; }  // no audio session yet: keep meDirty for later
    double t = Now100ns();
    if (t - a->lastMutePoll >= 1000000) {
        BOOL m = FALSE;
        if (SUCCEEDED(a->vols[0]->GetMute(&m))) a->winMuted = m != FALSE;
        a->lastMutePoll = t;
    }
    // outside changes are read every tick (~10 ms): they reach the capture 23+ ms after they're made
    float vNow = a->lastV;
    if (!a->meDirty && t - a->lastPoll >= 80000) {
        a->lastPoll = t;
        if (FAILED(a->vols[0]->GetMasterVolume(&vNow))) return;
    }
    if (a->meDirty && t - a->lastOwnSet > 150000) {  // our fader (at most every 15 ms while dragging)
        a->meDirty = false;
        float v = std::max(a->me.load(), kVolFloor);
        PushVolEvent(a, 1.0f / v);  // first: louder audio can never arrive before the boost has dropped
        for (auto* sv : a->vols) sv->SetMasterVolume(v, &kLoudmixVolCtx);
        a->lastV = v;
        a->sessVol = v;
        a->lastOwnSet = t;
    } else if (!a->meDirty && a->lastV > 0 && fabsf(vNow - a->lastV) > a->lastV * 1e-3f + 1e-7f) {
        // changed outside Loudmix (Windows volume mixer): 0 there becomes the floor here
        float v = std::max(vNow, kVolFloor);
        PushVolEvent(a, 1.0f / v);
        for (auto* sv : a->vols) sv->SetMasterVolume(v, &kLoudmixVolCtx);
        a->lastV = v;
        a->sessVol = v;
        a->me = v <= kVolFloor * 1.5f ? 0.0f : v;
    }
}

void Engine::UpdateApps(bool full) {
    std::vector<std::shared_ptr<AppSource>> list;
    { LockS l(lock); list = apps; }
    for (auto& a : list) {
        if (a->removed) continue;
        // process gone or stream broken -> detach
        bool detach = false;
        {
            LockS l(lock);
            if (a->pid && ((a->proc && WaitForSingleObject(a->proc, 0) == WAIT_OBJECT_0) || (a->st && a->st->dead))) detach = true;
        }
        if (detach) {
            Log("app %s: detached", ToUtf8(a->exe).c_str());
            LockX l(lock);
            Bury(a->st);
            if (a->proc) CloseHandle(a->proc);
            a->proc = nullptr;
            a->pid = 0;
            a->state = 0;
        }
        // attach when the app is running
        if (!a->pid && full) {
            DWORD pid = FindRootPid(a->exe, a->dedicated);
            if (pid) {
                std::unique_ptr<Stream> s;
                if (IAudioClient* c = ActivateProcessLoopback(pid)) s = InitClient(c, true, true, 500000, "app capture");
                HANDLE proc = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                LockX l(lock);
                a->state = s ? 1 : 2;
                a->st = std::move(s);
                a->pid = pid;
                a->proc = proc;
                a->ring.Reset();
                a->volEv.clear();
                a->boostBase = a->boostNow = a->guard = 1;  // 1 = the smallest boost there is: always safe
                a->outPk = 0;
                a->meDirty = true;
                Log("app %s: attached pid %lu (%s)", ToUtf8(a->exe).c_str(), pid, a->state == 1 ? "ok" : "failed");
            }
        }
    }
}

void Engine::LoadClips() {
    std::vector<std::shared_ptr<Clip>> list;
    { LockS l(lock); list = clips; }
    for (auto& c : list) {
        if (c->loaded || c->failed) continue;
        std::wstring src;
        { LockS l(lock); src = c->path; }
        // keep our own copy (also moves sounds added by older versions in, while their file still exists)
        WIN32_FILE_ATTRIBUTE_DATA fa;
        const bool kept = IsKeptSound(src);
        if (!kept && GetFileAttributesExW(src.c_str(), GetFileExInfoStandard, &fa) && !(fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            fa.nFileSizeHigh == 0 && fa.nFileSizeLow <= 64u * 1024 * 1024) {
            std::wstring fn = FileNameOf(src), ext;
            size_t dot = fn.find_last_of(L'.');
            if (dot != std::wstring::npos && dot > 0) { ext = fn.substr(dot); fn.resize(dot); }
            std::wstring dst = FreeSoundPath(fn, ext);
            if (CopyFileW(src.c_str(), dst.c_str(), TRUE)) {
                LockX l(lock);
                c->path = dst;
                Log("sound: kept a copy of %s", ToUtf8(src).c_str());
            }
        }
        std::wstring path;
        { LockS l(lock); path = c->path; }
        std::vector<float> pcm;
        if (DecodeAudioFile(path, pcm, 120)) {
            if (!IsKeptSound(path)) {  // too big to copy as is: keep what Loudmix plays (up to 2 minutes) instead
                std::wstring stem = DefaultClipName(path), written;
                std::wstring base = FreeSoundPath(stem, L".m4a");
                base.resize(base.size() - 4);
                if (EncodeAudioFile(base, pcm.data(), pcm.size() / 2, written)) {
                    LockX l(lock);
                    c->path = written;
                    Log("sound: kept an encoded copy of %s", ToUtf8(path).c_str());
                }
            }
            LockX l(lock);
            c->pcm.swap(pcm);
            c->loaded = true;
        } else {
            c->failed = true;
            Log("clip: could not decode %s", ToUtf8(c->path).c_str());
        }
    }
}

// ================================================================== audio thread
DWORD WINAPI Engine::AudioThreadProc(LPVOID self) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    DWORD idx = 0;
    HANDLE mm = AvSetMmThreadCharacteristicsW(L"Pro Audio", &idx);
    ((Engine*)self)->AudioLoop();
    if (mm) AvRevertMmThreadCharacteristics(mm);
    CoUninitialize();
    return 0;
}

void Engine::AudioLoop() {
    HANDLE hs[MAXIMUM_WAIT_OBJECTS];
    while (running_) {
        int nh = 0;
        hs[nh++] = wake_;
        {
            LockS l(lock);
            auto add = [&](Stream* s) { if (s && s->ev && !s->dead && nh < MAXIMUM_WAIT_OBJECTS) hs[nh++] = s->ev; };
            add(mic_.get());
            for (auto& a : apps) add(a->st.get());
            add(friends_.get());
            add(monitor_.get());
        }
        WaitForMultipleObjects(nh, hs, FALSE, nh > 1 ? 20 : 15);
        for (int i = 1; i < nh; i++) WaitForSingleObject(hs[i], 0);  // reset the other auto-reset events

        LockX l(lock);
        graveyard_.clear();  // safe: nobody is waiting on these handles any more
        for (auto it = apps.begin(); it != apps.end();) {
            if ((*it)->removed) { Bury((*it)->st); it = apps.erase(it); }
            else ++it;
        }
        DWORD now = GetTickCount();
        if (now - lastHotkeyPoll_ >= 10) { lastHotkeyPoll_ = now; PollHotkeys(); }
        CaptureMic();
        CaptureApps();
        ReplayCapture();
        RenderFriends();
        RenderMonitor();
        // finished soundboard voices
        voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [](const Voice& v) { return v.doneF && v.doneM; }), voices_.end());
        for (auto& c : clips) {
            bool pl = false;
            float pp = -1;
            for (auto& v : voices_)
                if (v.clip == c) { if (v.preview) pp = (float)(v.pm / (double)kRate); else pl = true; }
            c->playing = pl;
            c->previewPos = pp;
        }
    }
}

void Engine::PollHotkeys() {
    p.pttHeld = HotkeyHeld(hk[HK_PTT]);
    p.ptmHeld = HotkeyHeld(hk[HK_PTM]);
    p.earrapeKeyHeld = HotkeyHeld(hk[HK_EARRAPE_HOLD]);
    if (edges_[HK_MUTE_TOGGLE].Pressed(hk[HK_MUTE_TOGGLE])) p.micMute = !p.micMute;
    if (edges_[HK_EARRAPE_TOGGLE].Pressed(hk[HK_EARRAPE_TOGGLE])) p.earrapeToggle = !p.earrapeToggle;
    if (edges_[HK_VOICE_CYCLE].Pressed(hk[HK_VOICE_CYCLE])) {  // Normal -> each favorite -> Normal (all voices if no favorites)
        const int n = vfx::VoiceCount();
        uint64_t favs = p.voiceFavs;
        int v = p.voice;
        for (int k = 0; k < n; k++) {
            v = (v + 1) % n;
            if (v == 0 || (!vfx::IsEmpty(v) && (!favs || (favs >> v & 1)))) break;
        }
        p.voice = v;
    }
    int step = 0;
    if (edges_[HK_APPS_UP].Pressed(hk[HK_APPS_UP])) step = 1;
    if (edges_[HK_APPS_DOWN].Pressed(hk[HK_APPS_DOWN])) step = -1;
    if (step) for (auto& a : apps) a->friends = Clamp(a->friends + 0.1f * step, 0.0f, 2.0f);
    if (edges_[HK_APPS_MUTE].Pressed(hk[HK_APPS_MUTE])) {
        bool anyOn = false;
        for (auto& a : apps) anyOn |= !a->mute;
        for (auto& a : apps) a->mute = anyOn;
    }
    if (edges_[HK_CLIP_SAVE].Pressed(hk[HK_CLIP_SAVE]) && p.clipOn) SaveClipNow();
    if (edges_[HK_SB_STOP].Pressed(hk[HK_SB_STOP]))
        voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [](const Voice& v) { return !v.preview; }), voices_.end());
    for (auto& c : clips) {
        if (!c->edge.Pressed(c->hotkey)) continue;
        size_t before = voices_.size();
        voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [&](const Voice& v) { return v.clip == c && !v.preview; }), voices_.end());
        if (voices_.size() == before && c->loaded && voices_.size() < 32) voices_.push_back(MakeVoice(c, false));
    }
}

#ifdef LOUDMIX_TEST_INSTANCE
// Test copies only. LOUDMIX_TEST_MIC_WAV = a 48 kHz 16-bit mono WAV played in place of the mic (looped),
// LOUDMIX_TEST_MIC_OUT = file that gets the processed mic as raw float32, LOUDMIX_TEST_VOICE_SCRIPT = "ms=voiceId;...".
// Script ids "er:N" pick EARRAPE mode N and lock it on, "er:off" unlocks, "sb:N" plays soundboard clip N,
// "clip" saves a clip. LOUDMIX_TEST_CLIP_APP = the only exe that clipping may capture.
// LOUDMIX_TEST_FRIENDS_OUT = file that gets the final friends mix as raw float32 stereo.
static struct TestMic {
    std::vector<float> wav, buf;
    size_t pos = 0;
    FILE* out = nullptr, *fout = nullptr;
    std::vector<std::pair<double, int>> script;
    size_t at = 0;
    double t0 = 0, busy = 0, worst = 0, lastLog = 0;
    int blocks = 0;
    bool init = false;
} g_tm;
static void TestMicInit() {
    g_tm.init = true;
    if (const char* f = getenv("LOUDMIX_TEST_MIC_WAV")) {
        if (FILE* fp = fopen(f, "rb")) {
            fseek(fp, 44, SEEK_SET);
            int16_t b[4096];
            size_t k;
            while ((k = fread(b, 2, 4096, fp)) > 0) for (size_t i = 0; i < k; i++) g_tm.wav.push_back(b[i] / 32768.0f);
            fclose(fp);
        }
        Log("test mic: %zu samples", g_tm.wav.size());
    }
    if (const char* f = getenv("LOUDMIX_TEST_MIC_OUT")) g_tm.out = fopen(f, "wb");
    if (const char* f = getenv("LOUDMIX_TEST_FRIENDS_OUT")) g_tm.fout = fopen(f, "wb");
    if (const char* sc = getenv("LOUDMIX_TEST_VOICE_SCRIPT"))
        for (const char* p = sc; *p;) {
            const char* eq = strchr(p, '='); if (!eq) break;
            const char* semi = strchr(eq, ';');
            std::string id(eq + 1, semi ? semi : eq + 1 + strlen(eq + 1));
            int code = id == "clip" ? -400 : id == "er:off" ? -200 : id.rfind("er:", 0) == 0 ? -100 - atoi(id.c_str() + 3)
                     : id.rfind("sb:", 0) == 0 ? -300 - atoi(id.c_str() + 3) : vfx::VoiceIndex(id.c_str());
            g_tm.script.push_back({atof(p), code});
            if (!semi) break;
            p = semi + 1;
        }
}
#endif

void Engine::CaptureMic() {
#ifdef LOUDMIX_TEST_INSTANCE
    if (!g_tm.init) TestMicInit();
#endif
    Stream* s = mic_.get();
    if (!s || s->dead) return;
    for (int guard = 0; guard < 64; guard++) {
        UINT32 n = 0;
        if (FAILED(s->cap->GetNextPacketSize(&n))) { s->dead = true; return; }
        if (!n) break;
        BYTE* d = nullptr;
        UINT32 fr = 0;
        DWORD fl = 0;
        if (FAILED(s->cap->GetBuffer(&d, &fr, &fl, nullptr, nullptr))) { s->dead = true; return; }
        for (UINT32 off = 0; off < fr;) {
            int chunk = (int)std::min<UINT32>(fr - off, kMaxBlock);
#ifdef LOUDMIX_TEST_INSTANCE
            if (!g_tm.wav.empty()) {
                if (!g_tm.t0) g_tm.t0 = Now100ns();
                double ms = (Now100ns() - g_tm.t0) / 1e4;
                while (g_tm.at < g_tm.script.size() && ms >= g_tm.script[g_tm.at].first) {
                    int v = g_tm.script[g_tm.at++].second;
                    if (v >= 0) p.voice = v;
                    else if (v == -400) SaveClipNow();
                    else if (v == -200) p.earrapeToggle = false;
                    else if (v <= -300) { size_t k = (size_t)(-300 - v); if (k < clips.size() && clips[k]->loaded) voices_.push_back(MakeVoice(clips[k], false)); }
                    else if (v <= -100) { p.earrapeStyle = -100 - v; p.earrapeToggle = true; }
                }
                g_tm.buf.resize(2 * chunk);
                for (int i = 0; i < chunk; i++) {
                    g_tm.buf[2 * i] = g_tm.buf[2 * i + 1] = g_tm.wav[g_tm.pos];
                    g_tm.pos = (g_tm.pos + 1) % g_tm.wav.size();
                }
                double a = Now100ns();
                ProcessMicBlock(g_tm.buf.data(), chunk, false);
                double us = (Now100ns() - a) / 10.0;
                g_tm.busy += us; g_tm.worst = std::max(g_tm.worst, us); g_tm.blocks++;
                if (g_tm.out) fwrite(mono_.data(), 4, chunk, g_tm.out);
                if (ms - g_tm.lastLog > 5000) {
                    Log("test mic: dsp %.1f%% of real time, worst block %.0f us, voice %d, in %.0f Hz out %.0f Hz, learned %.0f Hz",
                        g_tm.busy / (g_tm.blocks ? g_tm.blocks : 1) / (chunk / 48.0) / 10.0, g_tm.worst, p.voice.load(),
                        p.voiceInHz.load(), p.voiceOutHz.load(), vfx_.sh.learnedHz);
                    g_tm.lastLog = ms; g_tm.busy = 0; g_tm.worst = 0; g_tm.blocks = 0;
                    if (g_tm.out) fflush(g_tm.out);
                }
                off += chunk;
                continue;
            }
#endif
            ProcessMicBlock((const float*)d + 2 * off, chunk, (fl & AUDCLNT_BUFFERFLAGS_SILENT) != 0);
            off += chunk;
        }
        s->cap->ReleaseBuffer(fr);
    }
}

void Engine::ProcessMicBlock(const float* in, int n, bool silent) {
    const bool er = p.EarrapeOn();
    const bool open = !p.micMute && !(p.micMode == MM_PTT && !p.pttHeld) && !p.ptmHeld;
    const int voice = std::max(0, std::min(p.voice.load(), std::min(vfx::VoiceCount(), kMaxVoices) - 1));
    vfx_.Select(voice);
    vfx_.strength = p.vStrength[voice];
    vfx_.pitchAdj = p.vPitch[voice];
    vfx_.throatAdj = p.vThroat[voice];
    vfx_.extraSemis = p.pitchSemis;  // Mic Studio's pitch slider rides on the same engine
    // parametric EQ: recompute coefficients only when the UI changed something
    const int ev = p.eqVersion;
    if (ev != eqVer_) {
        eqVer_ = ev;
        for (int b = 0; b < kBands; b++) {
            EqBandDef d = p.eq[b].Get();
            eqAct_[b] = BandActive(d);
            if (eqAct_[b]) DesignBand(eqF_[b], d);
        }
    }
    const bool eqOn = p.eqOn;
    const bool compOn = p.compOn;
    const float cThr = p.compThr, cRatio = std::max(1.0f, p.compRatio.load());
    const float cAtk = Compressor::Coef(p.compAtk), cRel = Compressor::Coef(p.compRel), cMk = DbToLin(p.compMakeup);

    // earrape: "clear" and "crunchy" level the voice first (AGC), add presence so consonants
    // survive, then saturate softly into a limiter. "destroyed" is the old hard-clip sound.
    const int style = p.earrapeStyle;
    if (style != erStyle_) {
        erStyle_ = style;
        erHp_ = Biquad(); erPres_ = Biquad(); erBass_ = Biquad();
        erHp_.HighPass(95.0f, 0.707f);
        erPres_.Peak(2800.0f, style == ER_CLEAR ? 6.0f : 4.0f, 0.9f);
        erBass_.LowShelfQ(130.0f, style == ER_CLEAR ? 5.0f : 10.0f, 0.7f);
    }
    const float power = p.earrapePowerDb;
    const bool erSmart = er && (style == ER_CLEAR || style == ER_CRUNCHY);
    const bool chaos = style >= kFirstChaos && style < ER_COUNT;
    const bool introOk = !p.micMute, wantIntro = p.earrapeIntro;
    const float erDrive = DbToLin(power * (style == ER_CLEAR ? 0.35f : 0.7f));
    const float agcAtk = Compressor::Coef(2.0f), agcRel = Compressor::Coef(150.0f), agcMk = DbToLin(22.0f);

    float bassDb = p.bassDb + ((er && style == ER_DESTROYED) ? 18.0f : 0.0f);
    if (bassDb != lastBass_) { lastBass_ = bassDb; bass_.LowShelf(110.0f, bassDb); }
    const float boost = DbToLin(p.boostDb + ((er && style == ER_DESTROYED) ? power : 0.0f));
    const float dist = (er && style == ER_DESTROYED) ? std::max(p.distortion.load(), 0.85f) : p.distortion.load();
    const bool hardClip = er && style == ER_DESTROYED;
    const float drive = 1.0f + dist * dist * (hardClip ? 40.0f : 12.0f);
    const float thr = DbToLin(p.gateDb);
    const bool gateOn = p.gateOn;
    const float openT = open ? 1.0f : 0.0f;

    const bool ai = p.aiOn && rnn_;
    const float aiAmt = p.aiAmount;
    if (ai != aiWas_) {
        aiWas_ = ai;
        rnPos_ = 0;
        memset(rnOut_, 0, sizeof(rnOut_));
    }
    const int ts = p.testState;
    uint32_t sw = specW.load(std::memory_order_relaxed);

    float rawPk = 0, pk = 0;
    float* m = mono_.data();
    for (int i = 0; i < n; i++) {
        float x = silent ? 0.0f : 0.5f * (in[2 * i] + in[2 * i + 1]);
        rawPk = std::max(rawPk, fabsf(x));
        if (ai) {  // RNNoise works on 10 ms frames: one frame of latency
            rnIn_[rnPos_] = x;
            x = rnOut_[rnPos_];
            if (++rnPos_ == 480) {
                for (int k = 0; k < 480; k++) rnTmp_[k] = rnIn_[k] * 32768.0f;
                p.aiVad = rnnoise_process_frame(rnn_, rnTmp_, rnTmp_);
                for (int k = 0; k < 480; k++) rnOut_[k] = aiAmt * (rnTmp_[k] / 32768.0f) + (1.0f - aiAmt) * rnIn_[k];
                rnPos_ = 0;
            }
        }
        x = gate_.Run(x, gateOn, thr);
        micOpen_ += (openT - micOpen_) * 0.004f;
        x *= micOpen_;
        x = vfx_.Run(x);
        if (eqOn)
            for (int b = 0; b < kBands; b++)
                if (eqAct_[b]) x = eqF_[b].Run(x);
        if (compOn) x = comp_.Run(x, cThr, cRatio, cAtk, cRel, cMk);
        if (bassDb != 0) x = bass_.Run(x);
        x *= boost;
        if (dist > 0.001f) x = hardClip ? Clamp(x * drive, -1.0f, 1.0f) : tanhf(x * drive);
        if (erSmart) {
            x = erAgc_.Run(x, -34.0f, 8.0f, agcAtk, agcRel, agcMk);
            x = erPres_.Run(erBass_.Run(erHp_.Run(x)));
            x = tanhf(x * erDrive);
            x = erLim_.Run(x * 1.05f, 0.98f);
        }
        if (chaos) x = chaos_.Run(x, style, power, er, introOk, wantIntro);
        m[i] = x;
        pk = std::max(pk, fabsf(x));
        spec[sw++ & (kSpecN - 1)] = x;
        if (ts == TS_RECORDING) {
            if (testLen_ < test_.size()) test_[testLen_++] = x;
            else { p.testState = TS_PLAYING; testPos_ = 0; }
        }
    }
    specW.store(sw, std::memory_order_relaxed);
    const bool voiced = vfx_.sh.voicedNow && open;
    p.voiceInHz = voiced ? vfx_.sh.inHz : 0.0f;
    p.voiceOutHz = voiced && vfx_.Active() ? vfx_.sh.outHz : 0.0f;
    if (vfx_.sh.learnedFrames >= 400) p.myVoiceHz = vfx_.sh.learnedHz;
    if (ts == TS_RECORDING) p.testProgress = (float)testLen_ / (float)test_.size();
    p.compGr = compOn ? comp_.gr : 0.0f;
    p.talking = gate_.voice && open;
    micF_.PushMono(m, n);
    if (monitor_) micM_.PushMono(m, n);
    if (ReplayTrack* rt = RTrack(RK_MIC)) rt->Write(m, n, 1, NowFrames());
    if (pk > p.micLevel) p.micLevel = pk;
    if (rawPk > p.micRaw) p.micRaw = rawPk;
}

void Engine::CaptureApps() {
    for (auto& a : apps) {
        Stream* s = a->st.get();
        if (!s || s->dead || a->removed) continue;
        for (int guard = 0; guard < 64; guard++) {
            UINT32 n = 0;
            if (FAILED(s->cap->GetNextPacketSize(&n))) { s->dead = true; break; }
            if (!n) break;
            BYTE* d = nullptr;
            UINT32 fr = 0;
            DWORD fl = 0;
            UINT64 qpc = 0;
            if (FAILED(s->cap->GetBuffer(&d, &fr, &fl, nullptr, &qpc))) { s->dead = true; break; }
            const double T = qpc ? (double)qpc : Now100ns();  // when this audio was captured
            // events whose wait is over are settled; the rest may or may not be in this audio yet,
            // so take the smallest boost among them (too quiet for a moment, never too loud)
            size_t k = 0;
            while (k < a->volEv.size() && a->volEv[k].tEnd <= T) { a->boostBase = a->volEv[k++].boost; a->guard = 1; }
            if (k) a->volEv.erase(a->volEv.begin(), a->volEv.begin() + k);
            float target = a->boostBase;
            for (auto& ev : a->volEv) target = std::min(target, ev.boost);
            if (fl & AUDCLNT_BUFFERFLAGS_SILENT) {
                a->boostNow = target * a->guard;
                a->ring.PushSilence((int)fr);
            } else {
                const float* src = (const float*)d;
                if (capTmp_.size() < 2 * (size_t)fr) capTmp_.resize(2 * (size_t)fr);
                float* o = capTmp_.data();
                float pk = PeakOf(src, (int)fr);
                // safety net: boosted audio far over full scale means the boost doesn't match (e.g. a new
                // audio session at another volume): hold this app at its recent level until that is fixed
                if (pk * target * a->guard > 2.0f) {
                    float g = std::clamp(a->outPk, 0.05f, 0.5f) / (pk * target);
                    if (g < a->guard * 0.9f) Log("app %s: boost guard %.1f dB", ToUtf8(a->exe).c_str(), 20 * log10f(g));
                    a->guard = g;
                    a->guardOn = true;
                }
                float goal = target * a->guard;
                if (goal < a->boostNow && pk * a->boostNow > 2.0f) a->boostNow = goal;  // no ramp through a spike
                int rampN = goal == a->boostNow ? 0 : std::min<int>((int)fr, 240);  // 5 ms glide, in dB
                double l0 = log(a->boostNow), l1 = log(goal);
                for (UINT32 i = 0; i < fr; i++) {
                    float g = (int)i < rampN ? (float)exp(l0 + (l1 - l0) * (i + 1) / rampN) : goal;
                    o[2 * i] = src[2 * i] * g;
                    o[2 * i + 1] = src[2 * i + 1] * g;
                }
                a->boostNow = goal;
                a->outPk = std::max(pk * goal, a->outPk * 0.98f);  // recent level (for the safety net)
                a->ring.Push(o, (int)fr);
            }
            s->cap->ReleaseBuffer(fr);
        }
    }
}

// Mixes the playing soundboard voices (previews = only the trimmer's preview voices).
// Each voice plays its trimmed part; trimmed edges get a 5 ms ramp so they never click.
void Engine::MixClips(float* out, int n, bool fr, bool previews) {
    static constexpr size_t kEdge = 240;
    for (auto& v : voices_) {
        if (v.preview != previews) continue;
        bool& done = fr ? v.doneF : v.doneM;
        if (done) continue;
        size_t& pos = fr ? v.pf : v.pm;
        const Clip* c = v.clip.get();
        const size_t total = c->pcm.size() / 2, end = std::min(v.end, total);
        float g = FaderGain(c->vol);
        size_t m = std::min<size_t>((size_t)n, end > pos ? end - pos : 0);
        const float* src = c->pcm.data() + 2 * pos;
        const size_t fin = std::max(v.fin, v.start > 0 ? kEdge : (size_t)0);
        const size_t fout = std::max(v.fout, end < total ? kEdge : (size_t)0);
        const bool edges = (fin && pos < v.start + fin) || (fout && pos + m + fout > end);
        if (!edges) {
            for (size_t i = 0; i < 2 * m; i++) out[i] += src[i] * g;
        } else {
            for (size_t i = 0; i < m; i++) {
                size_t at = pos + i;
                float k = 1.0f;
                if (fin && at < v.start + fin) k = (float)(at - v.start) / (float)fin;
                if (fout && at + fout > end) k = std::min(k, (float)(end - at) / (float)fout);
                k = Clamp(k, 0.0f, 1.0f) * g;
                out[2 * i] += src[2 * i] * k;
                out[2 * i + 1] += src[2 * i + 1] * k;
            }
        }
        pos += m;
        if (pos >= end) done = true;
    }
}

void Engine::RenderFriends() {
    Stream* s = friends_.get();
    if (!s || s->dead) { for (auto& v : voices_) v.doneF = true; return; }
    UINT32 pad = 0;
    if (FAILED(s->client->GetCurrentPadding(&pad))) { s->dead = true; return; }
    int n = (int)std::min<UINT32>(s->bufFrames - pad, kMaxBlock);
    if (n <= 0) return;
    float* mix = mix_.data();
    float* tmp = tmp_.data();
    memset(mix, 0, sizeof(float) * 2 * n);
    const bool er = p.EarrapeOn();

    micF_.Read(tmp, n);
    MixRamp(mix, tmp, n, gMicF_, FaderGain(p.micFriends));

    float duckT = (p.duckOn && p.talking) ? DbToLin(p.duckDb) : 1.0f;
    duck_ += (duckT - duck_) * (duckT < duck_ ? 0.5f : 0.08f);
    const float erApps = (er && p.earrapeApps) ? DbToLin(p.earrapePowerDb * 0.5f) : 1.0f;
    for (auto& a : apps) {
        if (a->removed) continue;
        if (!a->st || a->st->dead) { a->gainSm = 0; continue; }
        a->ring.Read(tmp, n);
        float t = a->mute ? 0.0f : FaderGain(a->friends) * duck_ * erApps;  // already boosted at capture
        float pk = PeakOf(tmp, n) * t;
        if (pk > a->level) a->level = pk;
        MixRamp(mix, tmp, n, a->gainSm, t);
    }

    memset(tmp, 0, sizeof(float) * 2 * n);
    MixClips(tmp, n, true);
    if (ReplayTrack* rt = RTrack(RK_SOUNDBOARD)) rt->Write(tmp, n, 2, NowFrames() + (uint64_t)pad);
    float sbPk = PeakOf(tmp, n);
    if (sbPk > p.sbLevel) p.sbLevel = sbPk;
    MixRamp(mix, tmp, n, gSbF_, FaderGain(p.sbFriends));

    GainRamp(mix, n, gMasF_, FaderGain(p.friendsMaster));
    if (er || !p.friendsLimiter) HardClip(mix, n, 1.0f);
    else limF_.Run(mix, n, 0.97f);
#ifdef LOUDMIX_TEST_INSTANCE
    if (g_tm.fout) fwrite(mix, sizeof(float), 2 * (size_t)n, g_tm.fout);
#endif
    float pk = PeakOf(mix, n);
    if (pk > p.friendsLevel) p.friendsLevel = pk;

    BYTE* d = nullptr;
    if (FAILED(s->ren->GetBuffer((UINT32)n, &d))) { s->dead = true; return; }
    if (s->exFmt) WriteExclusive(s, d, mix, n);
    else memcpy(d, mix, sizeof(float) * 2 * n);
    s->ren->ReleaseBuffer((UINT32)n, 0);
}

void Engine::RenderMonitor() {
    Stream* s = monitor_.get();
    if (!s || s->dead) {
        for (auto& v : voices_) v.doneM = true;
        if (p.testState == TS_PLAYING) p.testState = TS_IDLE;
        return;
    }
    UINT32 pad = 0;
    if (FAILED(s->client->GetCurrentPadding(&pad))) { s->dead = true; return; }
    int n = (int)std::min<UINT32>(s->bufFrames - pad, kMaxBlock);
    if (n <= 0) return;
    float* mix = mix_.data();
    float* tmp = tmp_.data();
    memset(mix, 0, sizeof(float) * 2 * n);

    micM_.Read(tmp, n);
    MixRamp(mix, tmp, n, gMicM_, FaderGain(p.micMe));
    memset(tmp, 0, sizeof(float) * 2 * n);
    MixClips(tmp, n, false);
    MixRamp(mix, tmp, n, gSbM_, FaderGain(p.sbMe));
    if (p.testState == TS_PLAYING) {  // mic test playback
        size_t m = std::min<size_t>((size_t)n, testLen_ > testPos_ ? testLen_ - testPos_ : 0);
        for (size_t i = 0; i < m; i++) { mix[2 * i] += test_[testPos_ + i]; mix[2 * i + 1] += test_[testPos_ + i]; }
        testPos_ += m;
        p.testProgress = testLen_ ? (float)testPos_ / (float)testLen_ : 1.0f;
        if (testPos_ >= testLen_) p.testState = TS_IDLE;
    }
    GainRamp(mix, n, gMasM_, FaderGain(p.meMaster));
    MixClips(mix, n, false, true);  // the trimmer's preview: always audible, whatever the faders say
    if (p.protectEars) limM_.Run(mix, n, 0.5f);  // -6 dBFS ceiling for your own ears
    else HardClip(mix, n, 1.0f);
    float pk = PeakOf(mix, n);
    if (pk > p.meLevel) p.meLevel = pk;

    BYTE* d = nullptr;
    if (FAILED(s->ren->GetBuffer((UINT32)n, &d))) { s->dead = true; return; }
    memcpy(d, mix, sizeof(float) * 2 * n);
    s->ren->ReleaseBuffer((UINT32)n, 0);
}

// ================================================================== clipping (instant replay)
// Each source keeps the last N seconds (+8 s of slack) as 16-bit audio. Tracks line up by wall
// clock: every write says when its audio ended, gaps become silence. Saving copies the window out
// on the house thread and encodes one file per track on a worker thread.
uint64_t Engine::NowFrames() { return (uint64_t)(Now100ns() * (kRate / 1e7)); }

void ReplayTrack::Write(const float* src, int n, int srcCh, uint64_t endFrame) {
    if (n <= 0 || cap == 0) return;
    uint64_t start = endFrame >= (uint64_t)n ? endFrame - n : 0;
    if (w == 0 || start > w + 2400 || start + 9600 < w) {  // first write, a gap over 50 ms, or 200 ms ahead
        if (w && start > w) {
            uint64_t z = std::min<uint64_t>(start - w, cap);
            for (uint64_t f = start - z; f < start; f++) for (int c = 0; c < ch; c++) buf[(f % cap) * ch + c] = 0;
        }
        w = start;
    }
    float pk = 0;
    for (int i = 0; i < n; i++) {
        size_t at = (size_t)((w + i) % cap) * ch;
        float l = 0, r = 0;
        if (src) { l = src[i * srcCh]; r = srcCh > 1 ? src[i * srcCh + 1] : l; }
        pk = std::max(pk, std::max(fabsf(l), fabsf(r)));
        if (ch == 1) buf[at] = (int16_t)lrintf(Clamp(0.5f * (l + r), -1.0f, 1.0f) * 32767.0f);
        else {
            buf[at] = (int16_t)lrintf(Clamp(l, -1.0f, 1.0f) * 32767.0f);
            buf[at + 1] = (int16_t)lrintf(Clamp(r, -1.0f, 1.0f) * 32767.0f);
        }
    }
    w += n;
    if (pk > 0.0005f) lastSound = w;
    if (pk > level) level = pk;
}

void ReplayTrack::Read(uint64_t from, size_t n, uint64_t ws, float* out) const {
    for (size_t i = 0; i < n; i++) {
        uint64_t f = from + i;
        float l = 0, r = 0;
        if (cap && ws && f < ws && f + cap > ws) {
            size_t at = (size_t)(f % cap) * ch;
            l = buf[at] / 32768.0f;
            r = ch > 1 ? buf[at + 1] / 32768.0f : l;
        }
        out[2 * i] = l;
        out[2 * i + 1] = r;
    }
}

ReplayTrack::~ReplayTrack() {
    st.reset();
    if (proc) CloseHandle(proc);
}

std::wstring Engine::ClipFolder() {
    { LockS l(lock); if (!clipDir.empty()) return clipDir; }
    PWSTR docs = nullptr;
    std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs)) && docs) d = docs;
    CoTaskMemFree(docs);
    if (d.empty()) d = L".";
    return d + L"\\Loudmix Clips";
}

std::vector<Engine::ReplayInfo> Engine::ReplayStatus() {
    std::vector<ReplayInfo> out;
    LockS l(lock);
    for (auto& t : rt_) {
        float lv = t->level.exchange(0.0f);
        out.push_back({t->name, t->kind, lv, t->kind != RK_APP || (t->st && !t->st->dead)});
    }
    return out;
}

// audio thread: pull the app captures that feed replay tracks
void Engine::ReplayCapture() {
    for (auto& t : rt_) {
        Stream* s = t->st.get();
        if (!s || s->dead) continue;
        for (int guard = 0; guard < 64; guard++) {
            UINT32 n = 0;
            if (FAILED(s->cap->GetNextPacketSize(&n))) { s->dead = true; break; }
            if (!n) break;
            BYTE* d = nullptr;
            UINT32 fr = 0;
            DWORD fl = 0;
            UINT64 qpc = 0;
            if (FAILED(s->cap->GetBuffer(&d, &fr, &fl, nullptr, &qpc))) { s->dead = true; break; }
            uint64_t end = (uint64_t)((qpc ? (double)qpc : Now100ns()) * (kRate / 1e7)) + fr;
            t->Write((fl & AUDCLNT_BUFFERFLAGS_SILENT) ? nullptr : (const float*)d, (int)fr, 2, end);
            s->cap->ReleaseBuffer(fr);
        }
    }
}

// house thread: keep the set of tracks in line with the settings and the running apps
void Engine::ReplayHouse() {
    std::vector<std::unique_ptr<ReplayTrack>> drop;  // freed outside the lock
    const bool on = p.clipOn;
    const int secs = Clamp(p.clipSeconds.load(), 5, 300);
    if (!on || secs != rtSecs_) {
        if (!rt_.empty()) { LockX l(lock); for (auto& t : rt_) drop.push_back(std::move(t)); rt_.clear(); }
        rtOn_ = false;
        rtSecs_ = secs;
        if (!on) { clipReq_ = false; return; }
    }
    rtOn_ = true;
    const size_t cap = (size_t)(secs + 8) * kRate;
    auto make = [&](int kind, const std::wstring& key, const std::wstring& name, int ch) {
        auto t = std::make_unique<ReplayTrack>();
        t->kind = kind; t->key = key; t->name = name; t->ch = ch; t->cap = cap;
        t->buf.assign(cap * ch, 0);
        return t;
    };
    auto ensure = [&](int kind, bool want, const wchar_t* name, int ch) {
        bool have = false;
        { LockS l(lock); have = RTrack(kind) != nullptr; }
        if (want && !have) { auto t = make(kind, L"", name, ch); LockX l(lock); rt_.push_back(std::move(t)); }
        if (!want && have) {
            LockX l(lock);
            for (auto it = rt_.begin(); it != rt_.end(); ++it) if ((*it)->kind == kind) { drop.push_back(std::move(*it)); rt_.erase(it); break; }
        }
    };
    ensure(RK_MIC, p.clipMic, L"You", 1);
    ensure(RK_SOUNDBOARD, p.clipSb, L"Soundboard", 2);

    const uint64_t nowF = NowFrames();
    const DWORD now = GetTickCount();
    if (now - rtScan_ >= 2000) {
        rtScan_ = now;
        // apps that closed: stop capturing; tracks with nothing left in the window go away
        {
            LockX l(lock);
            for (auto it = rt_.begin(); it != rt_.end();) {
                ReplayTrack* t = it->get();
                if (t->kind != RK_APP) { ++it; continue; }
                bool gone = (t->proc && WaitForSingleObject(t->proc, 0) == WAIT_OBJECT_0) || (t->st && t->st->dead);
                if (gone || !p.clipApps) {
                    Bury(t->st);
                    if (t->proc) CloseHandle(t->proc);
                    t->proc = nullptr;
                    t->pid = 0;
                }
                bool stale = !t->st && (t->lastSound + cap < nowF);
                if (!p.clipApps || stale) { drop.push_back(std::move(*it)); it = rt_.erase(it); }
                else ++it;
            }
        }
        if (p.clipApps) {
            int count = 0;
            { LockS l(lock); for (auto& t : rt_) count += t->kind == RK_APP; }
            for (auto& a : ListAudioApps(false)) {
                if (!a.playing || !a.pid) continue;
#ifdef LOUDMIX_TEST_INSTANCE
                if (const char* only = getenv("LOUDMIX_TEST_CLIP_APP"))
                    if (_wcsicmp(a.exe.c_str(), FromUtf8(only).c_str())) continue;
#endif
                ReplayTrack* have = nullptr;
                { LockS l(lock); for (auto& t : rt_) if (t->kind == RK_APP && t->key == a.exe) have = t.get(); }
                if (have && have->st) continue;
                if (!have && count >= 8) continue;  // at most 8 apps
                std::unique_ptr<Stream> s;
                if (IAudioClient* c = ActivateProcessLoopback(a.pid)) s = InitClient(c, true, true, 500000, "clip capture");
                if (!s) continue;
                HANDLE proc = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, a.pid);
                std::wstring name = a.display.empty() ? a.exe : a.display;
                if (have) {  // the app came back: same track, new capture
                    LockX l(lock);
                    have->st = std::move(s); have->pid = a.pid; have->proc = proc;
                } else {
                    auto t = make(RK_APP, a.exe, name, 2);
                    t->st = std::move(s); t->pid = a.pid; t->proc = proc;
                    LockX l(lock);
                    rt_.push_back(std::move(t));
                    count++;
                }
                Log("clip: capturing %s (pid %lu)", ToUtf8(a.exe).c_str(), a.pid);
            }
        }
    }
    if (clipReq_.exchange(false)) SaveReplay(clipAt_);
}

static std::wstring SafeFileName(std::wstring s) {
    for (auto& c : s) if (wcschr(L"\\/:*?\"<>|", c) || c < 32) c = L'_';
    while (!s.empty() && (s.back() == L'.' || s.back() == L' ')) s.pop_back();
    return s.empty() ? L"Track" : s;
}

// house thread: copy the window out, then encode on a worker thread so nothing else waits
void Engine::SaveReplay(uint64_t at) {
    if (clipSaving) { Log("clip: still saving the last one"); return; }
    const size_t len = (size_t)rtSecs_ * kRate;
    const uint64_t from = at > len ? at - len : 0;
    struct Out { std::wstring name; int kind; std::vector<float> pcm; };
    auto outs = std::make_shared<std::vector<Out>>();
    std::vector<std::pair<ReplayTrack*, uint64_t>> snap;
    {
        LockS l(lock);
        for (auto& t : rt_) if (t->w && t->lastSound > from) snap.push_back({t.get(), t->w});
    }
    // the house thread owns the tracks, so they can't go away while we copy (the audio thread only
    // writes newer frames than the window we read)
    for (auto& sn : snap) {
        Out o;
        o.name = sn.first->name;
        o.kind = sn.first->kind;
        o.pcm.resize(len * 2);
        sn.first->Read(from, len, sn.second, o.pcm.data());  // past the write position = silence
        outs->push_back(std::move(o));
    }
    if (outs->empty()) { Log("clip: nothing was playing"); clipFails++; return; }
    // the "saved" chime, in your headphones only
    if (cue_) { LockX l(lock); if (voices_.size() < 32) voices_.push_back(MakeVoice(cue_, true)); }
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t nm[64];
    swprintf(nm, 64, L"Clip %04d-%02d-%02d %02d-%02d-%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::wstring dir = ClipFolder() + L"\\" + nm;
    const int secs = rtSecs_;
    clipSaving = true;
    std::thread([this, outs, dir, secs, nm = std::wstring(nm)] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
        std::string ini = "name=" + ToUtf8(nm) + "\nseconds=" + std::to_string(secs) + "\n";
        int ok = 0, k = 1;
        for (auto& o : *outs) {
            std::wstring base = dir + L"\\" + std::to_wstring(k++) + L" " + SafeFileName(o.name);
            std::wstring file;
            if (EncodeAudioFile(base, o.pcm.data(), o.pcm.size() / 2, file)) {
                ok++;
                size_t sl = file.find_last_of(L'\\');
                ini += "track=" + ToUtf8(file.substr(sl + 1)) + "|" + ToUtf8(o.name) + "|" + std::to_string(o.kind) + "\n";
            }
        }
        if (ok) {
            FILE* f = _wfopen((dir + L"\\clip.ini").c_str(), L"wb");
            if (f) { fwrite(ini.data(), 1, ini.size(), f); fclose(f); }
            { LockX l(lock); lastClip = dir; }
            Log("clip: saved %d track(s) to %s", ok, ToUtf8(dir).c_str());
            clipSaves++;
        } else {
            Log("clip: could not write %s", ToUtf8(dir).c_str());
            clipFails++;
        }
        clipSaving = false;
        CoUninitialize();
    }).detach();
}
