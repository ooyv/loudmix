// Loudmix - audio engine
// Threads:
//   audio thread  (MMCSS "Pro Audio"): waits on WASAPI events, captures mic + apps, mixes, renders.
//   house thread  (normal priority):   opens/reopens devices, attaches to app processes, syncs
//                                       Windows app volumes, decodes soundboard clips.
#include "engine.h"
#include <avrt.h>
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
}
Engine::~Engine() { Stop(); }

bool Engine::Start() {
    if (running_) return true;
    micF_.Init(32768, 1200);
    micM_.Init(32768, 1200);
    mix_.assign(kMaxBlock * 2, 0);
    tmp_.assign(kMaxBlock * 2, 0);
    mono_.assign(kMaxBlock, 0);
    comb_.assign(240, 0);
    test_.assign((size_t)kRate * 8, 0.0f);
    if (!rnn_) rnn_ = rnnoise_create(nullptr);
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    quit_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    running_ = true;
    houseThread_ = CreateThread(nullptr, 0, HouseThreadProc, this, 0, nullptr);
    audioThread_ = CreateThread(nullptr, 0, AudioThreadProc, this, 0, nullptr);
    return audioThread_ && houseThread_;
}

void Engine::Stop() {
    if (!running_) return;
    running_ = false;
    SetEvent(quit_);
    SetEvent(wake_);
    HANDLE th[2] = {audioThread_, houseThread_};
    WaitForMultipleObjects(2, th, TRUE, 5000);
    CloseHandle(audioThread_);
    CloseHandle(houseThread_);
    audioThread_ = houseThread_ = nullptr;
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

std::shared_ptr<Clip> Engine::AddClip(const std::wstring& path) {
    auto c = std::make_shared<Clip>();
    c->path = path;
    size_t s = path.find_last_of(L"\\/");
    c->name = s == std::wstring::npos ? path : path.substr(s + 1);
    size_t dot = c->name.find_last_of(L'.');
    if (dot != std::wstring::npos) c->name.resize(dot);
    LockX l(lock);
    clips.push_back(c);
    return c;
}

void Engine::RemoveClip(const std::shared_ptr<Clip>& c) {
    LockX l(lock);
    voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [&](const Voice& v) { return v.clip == c; }), voices_.end());
    clips.erase(std::remove(clips.begin(), clips.end(), c), clips.end());
}

void Engine::ToggleClip(const std::shared_ptr<Clip>& c) {
    LockX l(lock);
    size_t before = voices_.size();
    voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [&](const Voice& v) { return v.clip == c; }), voices_.end());
    if (voices_.size() == before && c->loaded && voices_.size() < 32) {
        Voice v;
        v.clip = c;
        v.doneF = !friends_;
        v.doneM = !monitor_;
        voices_.push_back(v);
        c->playing = true;
    } else {
        c->playing = false;
    }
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
            for (auto* v : a->vols) v->Release();
            a->vols.clear();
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
                a->meDirty = true;
                Log("app %s: attached pid %lu (%s)", ToUtf8(a->exe).c_str(), pid, a->state == 1 ? "ok" : "failed");
            }
        }
        if (!a->pid) continue;
        // Windows per-app volume = the "You" fader. Capture is post-volume, so the
        // friends path is compensated by 1/v in the mixer (see RenderFriends). Measured: a session
        // volume v set from another process scales the process-loopback capture by exactly v.
        if (full || a->vols.empty()) {
            for (auto* v : a->vols) v->Release();
            bool muted = false;
            a->vols = GetAppVolumes(houseEnum_, a->exe, a->pid, &muted);
        }
        if (a->vols.empty()) { a->sessVol = 1.0f; a->winMuted = false; continue; }
        if (a->meDirty.exchange(false)) {
            float v = std::max(a->me.load(), 0.01f);
            for (auto* sv : a->vols) sv->SetMasterVolume(v, nullptr);
            a->sessVol = v;
        } else {
            float v = 1.0f;
            BOOL m = FALSE;
            if (SUCCEEDED(a->vols[0]->GetMasterVolume(&v))) {
                a->sessVol = v;
                if (fabsf(v - a->me.load()) > 0.011f) a->me = v;  // changed in the Windows mixer
            }
            if (SUCCEEDED(a->vols[0]->GetMute(&m))) a->winMuted = m != FALSE;
        }
    }
}

void Engine::LoadClips() {
    std::vector<std::shared_ptr<Clip>> list;
    { LockS l(lock); list = clips; }
    for (auto& c : list) {
        if (c->loaded || c->failed) continue;
        std::vector<float> pcm;
        if (DecodeAudioFile(c->path, pcm, 120)) {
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
        RenderFriends();
        RenderMonitor();
        // finished soundboard voices
        voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [](const Voice& v) { return v.doneF && v.doneM; }), voices_.end());
        for (auto& c : clips) c->playing = false;
        for (auto& v : voices_) v.clip->playing = true;
    }
}

void Engine::PollHotkeys() {
    p.pttHeld = HotkeyHeld(hk[HK_PTT]);
    p.ptmHeld = HotkeyHeld(hk[HK_PTM]);
    p.earrapeKeyHeld = HotkeyHeld(hk[HK_EARRAPE_HOLD]);
    if (edges_[HK_MUTE_TOGGLE].Pressed(hk[HK_MUTE_TOGGLE])) p.micMute = !p.micMute;
    if (edges_[HK_EARRAPE_TOGGLE].Pressed(hk[HK_EARRAPE_TOGGLE])) p.earrapeToggle = !p.earrapeToggle;
    if (edges_[HK_VOICE_CYCLE].Pressed(hk[HK_VOICE_CYCLE])) p.voice = (p.voice + 1) % VP_COUNT;
    int step = 0;
    if (edges_[HK_APPS_UP].Pressed(hk[HK_APPS_UP])) step = 1;
    if (edges_[HK_APPS_DOWN].Pressed(hk[HK_APPS_DOWN])) step = -1;
    if (step) for (auto& a : apps) a->friends = Clamp(a->friends + 0.1f * step, 0.0f, 2.0f);
    if (edges_[HK_APPS_MUTE].Pressed(hk[HK_APPS_MUTE])) {
        bool anyOn = false;
        for (auto& a : apps) anyOn |= !a->mute;
        for (auto& a : apps) a->mute = anyOn;
    }
    if (edges_[HK_SB_STOP].Pressed(hk[HK_SB_STOP])) voices_.clear();
    for (auto& c : clips) {
        if (!c->edge.Pressed(c->hotkey)) continue;
        size_t before = voices_.size();
        voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [&](const Voice& v) { return v.clip == c; }), voices_.end());
        if (voices_.size() == before && c->loaded && voices_.size() < 32) {
            Voice v;
            v.clip = c;
            v.doneF = !friends_;
            v.doneM = !monitor_;
            voices_.push_back(v);
        }
    }
}

void Engine::CaptureMic() {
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
            ProcessMicBlock((const float*)d + 2 * off, chunk, (fl & AUDCLNT_BUFFERFLAGS_SILENT) != 0);
            off += chunk;
        }
        s->cap->ReleaseBuffer(fr);
    }
}

void Engine::ProcessMicBlock(const float* in, int n, bool silent) {
    const bool er = p.EarrapeOn();
    const bool open = !p.micMute && !(p.micMode == MM_PTT && !p.pttHeld) && !p.ptmHeld;
    const int voice = p.voice;
    if (voice != lastVoice_) {
        lastVoice_ = voice;
        radioHp_ = Biquad(); radioLp_ = Biquad();
        radioHp_.HighPass(450.0f);
        radioLp_.LowPass(2800.0f);
        std::fill(comb_.begin(), comb_.end(), 0.0f);
    }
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

    float ratio = powf(2.0f, p.pitchSemis / 12.0f);
    if (voice == VP_CHIPMUNK) ratio *= 1.6f;
    else if (voice == VP_DEMON) ratio *= 0.66f;
    if (fabsf(ratio - 1.0f) < 0.002f) ratio = 1.0f;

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
    const bool erSmart = er && style != ER_DESTROYED;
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
        if (ratio != 1.0f) x = pitch_.Run(x, ratio);
        switch (voice) {
            case VP_DEMON: x *= 1.4f; break;
            case VP_ROBOT: {
                x *= sinf(robotPh_) * 1.6f;
                robotPh_ += 2 * kPi * 60.0f / kRate;
                if (robotPh_ > 2 * kPi) robotPh_ -= 2 * kPi;
                float y = x + 0.55f * comb_[combW_];
                comb_[combW_] = y;
                combW_ = (combW_ + 1) % (int)comb_.size();
                x = y * 0.6f;
                break;
            }
            case VP_RADIO: x = tanhf(radioLp_.Run(radioHp_.Run(x)) * 4.0f) * 0.5f; break;
            default: break;
        }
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
        m[i] = x;
        pk = std::max(pk, fabsf(x));
        spec[sw++ & (kSpecN - 1)] = x;
        if (ts == TS_RECORDING) {
            if (testLen_ < test_.size()) test_[testLen_++] = x;
            else { p.testState = TS_PLAYING; testPos_ = 0; }
        }
    }
    specW.store(sw, std::memory_order_relaxed);
    if (ts == TS_RECORDING) p.testProgress = (float)testLen_ / (float)test_.size();
    p.compGr = compOn ? comp_.gr : 0.0f;
    p.talking = gate_.voice && open;
    micF_.PushMono(m, n);
    if (monitor_) micM_.PushMono(m, n);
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
            if (FAILED(s->cap->GetBuffer(&d, &fr, &fl, nullptr, nullptr))) { s->dead = true; break; }
            if (fl & AUDCLNT_BUFFERFLAGS_SILENT) a->ring.PushSilence((int)fr);
            else a->ring.Push((const float*)d, (int)fr);
            s->cap->ReleaseBuffer(fr);
        }
    }
}

void Engine::MixClips(float* out, int n, bool fr) {
    for (auto& v : voices_) {
        bool& done = fr ? v.doneF : v.doneM;
        if (done) continue;
        size_t& pos = fr ? v.pf : v.pm;
        const Clip* c = v.clip.get();
        size_t total = c->pcm.size() / 2;
        float g = FaderGain(c->vol);
        size_t m = std::min<size_t>((size_t)n, total > pos ? total - pos : 0);
        const float* src = c->pcm.data() + 2 * pos;
        for (size_t i = 0; i < 2 * m; i++) out[i] += src[i] * g;
        pos += m;
        if (pos >= total) done = true;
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
        float sv = std::max(a->sessVol.load(), 0.01f);
        float comp = std::min(1.0f / sv, 100.0f);  // undo the app's Windows volume (capture is post-volume, linear)
        a->compSm += (comp - a->compSm) * 0.35f;
        float t = a->mute ? 0.0f : FaderGain(a->friends) * a->compSm * duck_ * erApps;
        float pk = PeakOf(tmp, n) * t;
        if (pk > a->level) a->level = pk;
        MixRamp(mix, tmp, n, a->gainSm, t);
    }

    memset(tmp, 0, sizeof(float) * 2 * n);
    MixClips(tmp, n, true);
    float sbPk = PeakOf(tmp, n);
    if (sbPk > p.sbLevel) p.sbLevel = sbPk;
    MixRamp(mix, tmp, n, gSbF_, FaderGain(p.sbFriends));

    GainRamp(mix, n, gMasF_, FaderGain(p.friendsMaster));
    if (er || !p.friendsLimiter) HardClip(mix, n, 1.0f);
    else limF_.Run(mix, n, 0.97f);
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
    if (p.protectEars) limM_.Run(mix, n, 0.5f);  // -6 dBFS ceiling for your own ears
    else HardClip(mix, n, 1.0f);
    float pk = PeakOf(mix, n);
    if (pk > p.meLevel) p.meLevel = pk;

    BYTE* d = nullptr;
    if (FAILED(s->ren->GetBuffer((UINT32)n, &d))) { s->dead = true; return; }
    memcpy(d, mix, sizeof(float) * 2 * n);
    s->ren->ReleaseBuffer((UINT32)n, 0);
}
