// Loudmix - audio engine
#pragma once
#include "common.h"
#include "dsp.h"
#include "voicefx.h"
#include "earrape.h"

enum HotkeyId {
    HK_PTT, HK_PTM, HK_MUTE_TOGGLE, HK_EARRAPE_HOLD, HK_EARRAPE_TOGGLE, HK_VOICE_CYCLE,
    HK_APPS_UP, HK_APPS_DOWN, HK_APPS_MUTE, HK_SB_STOP, HK_CLIP_SAVE, HK_COUNT
};
static constexpr int kMaxVoices = 64;  // room in the per-voice tweak tables (vfx::VoiceCount() is 41)
enum MicMode { MM_ALWAYS, MM_PTT };
enum TestState { TS_IDLE, TS_RECORDING, TS_PLAYING };

struct EqBandParams {
    std::atomic<int> type{BT_PEAK};
    std::atomic<float> freq{1000}, gain{0}, q{1.0f};
    std::atomic<bool> on{true};
    EqBandDef Get() const { EqBandDef d; d.type = type; d.freq = freq; d.gain = gain; d.q = q; d.on = on; return d; }
    void Set(const EqBandDef& d) { type = d.type; freq = d.freq; gain = d.gain; q = d.q; on = d.on; }
};

// One open WASAPI stream (capture or render), 48 kHz float stereo.
struct Stream {
    IAudioClient* client = nullptr;
    IAudioCaptureClient* cap = nullptr;
    IAudioRenderClient* ren = nullptr;
    HANDLE ev = nullptr;
    UINT32 bufFrames = 0;
    bool dead = false;
    // exclusive-mode render: sample format the device takes (0 = shared, engine float stereo)
    int exFmt = 0, exCh = 2, exBytes = 4;
    ~Stream();
};

// An application whose audio is sent to the friends mix (process loopback).
struct AppSource {
    std::wstring exe;      // lowercase exe name, e.g. "brave.exe"
    std::wstring display;  // "Brave Browser"
    bool dedicated = false;  // browsers: only Loudmix's own window (separate profile), not the whole browser
    std::atomic<float> friends{1.0f};  // fader 0..2
    std::atomic<float> me{1.0f};       // = the app's Windows volume 0..1
    std::atomic<bool>  mute{false};    // mute for friends
    std::atomic<bool>  meDirty{true};  // UI moved "me" -> push to Windows
    std::atomic<float> sessVol{1.0f};  // the app's Windows volume, as Loudmix last set or saw it
    std::atomic<bool>  winMuted{false};
    std::atomic<int>   state{0};       // 0 not running, 1 live, 2 error
    std::atomic<float> level{0};
    std::atomic<bool>  removed{false};
    // owned by engine threads, guarded by Engine::lock
    DWORD pid = 0;
    HANDLE proc = nullptr;
    std::unique_ptr<Stream> st;
    Ring ring;
    float gainSm = 0;
    // Friends boost: undoes the app's Windows volume ("You"), applied when the audio is captured.
    // The volume thread queues one event per volume change; the audio thread applies them by the
    // capture timestamps so the boost is never too big (see Engine::CaptureApps).
    struct VolEvent { double tEnd; float boost; };  // tEnd: from then on the new volume has surely reached the capture
    std::vector<VolEvent> volEv;
    float boostBase = 1, boostNow = 1, guard = 1, outPk = 0;
    std::atomic<bool> guardOn{false};  // safety net engaged (capture sets it; the volume thread releases it)
    // volume thread only
    std::vector<ISimpleAudioVolume*> vols;
    DWORD volsPid = 0, volsAt = 0;
    float lastV = -1;
    double lastOwnSet = 0, lastPoll = 0, lastMutePoll = 0;
    ~AppSource();
};

// Instant replay (clipping): one rolling buffer per source, so a saved clip keeps every source on
// its own track (you, the soundboard, and every app: Discord, the game, music...).
enum ReplayKind { RK_MIC, RK_SOUNDBOARD, RK_APP };
struct ReplayTrack {
    int kind = RK_APP;
    std::wstring key, name;  // key: the exe for apps
    int ch = 2;              // samples per frame in buf
    std::vector<int16_t> buf;
    size_t cap = 0;          // frames
    uint64_t w = 0;          // absolute frame (48 kHz since boot) of the next write; 0 = nothing yet
    uint64_t lastSound = 0;  // absolute frame of the last write that wasn't silence
    std::atomic<float> level{0};
    // app capture (house thread opens/closes; audio thread reads)
    DWORD pid = 0;
    HANDLE proc = nullptr;
    std::unique_ptr<Stream> st;
    // n frames of src (srcCh 1 or 2, nullptr = silence) that end at absolute frame endFrame
    void Write(const float* src, int n, int srcCh, uint64_t endFrame);
    // stereo float frames [from, from + n) as of write position ws (unknown frames are silence)
    void Read(uint64_t from, size_t n, uint64_t ws, float* out) const;
    ~ReplayTrack();
};

struct Clip {
    std::wstring path, name;
    std::vector<float> pcm;  // 48 kHz stereo
    std::atomic<bool> loaded{false}, failed{false};
    std::atomic<float> vol{1.0f};
    std::atomic<uint32_t> hotkey{0};
    std::atomic<bool> playing{false};
    // trim (seconds into the file; trimEnd 0 = to the end) and fades, set in the trimmer
    std::atomic<float> trimStart{0}, trimEnd{0}, fadeIn{0}, fadeOut{0};
    std::atomic<float> previewPos{-1};  // seconds, while the trimmer's preview plays (-1 = not playing)
    HotkeyEdge edge;  // audio thread only
    float Seconds() const { return loaded ? (float)(pcm.size() / 2) / (float)kRate : 0.0f; }
};

struct DevInfo { std::wstring id, name; bool isDefault = false; };

struct Params {
    Params() { for (int i = 0; i < kMaxVoices; i++) { vStrength[i] = 1.0f; vPitch[i] = 0; vThroat[i] = 0; } }
    std::atomic<float> micFriends{1.0f}, micMe{0.0f};
    std::atomic<bool>  micMute{false};
    std::atomic<int>   micMode{MM_ALWAYS};
    std::atomic<bool>  pttHeld{false}, ptmHeld{false};
    std::atomic<int>   voice{0};          // index into vfx::Voices(), 0 = Normal
    std::atomic<float> vStrength[kMaxVoices], vPitch[kMaxVoices], vThroat[kMaxVoices];  // per-voice tweaks
    std::atomic<uint64_t> voiceFavs{0};   // bit i = voice i is a favorite (the cycle hotkey walks these)
    std::atomic<float> myVoiceHz{0};      // learned speaking pitch (0 = not learned yet)
    std::atomic<float> voiceInHz{0}, voiceOutHz{0};  // live readout while talking (0 = not voiced)
    std::atomic<float> boostDb{0}, bassDb{0}, distortion{0};
    std::atomic<bool>  earrapeToggle{false}, earrapeKeyHeld{false}, earrapeUiHeld{false};
    std::atomic<float> earrapePowerDb{30};
    std::atomic<bool>  earrapeApps{false};
    std::atomic<bool>  earrapeIntro{true};  // modes like Nuke open with their intro blast
    std::atomic<bool>  gateOn{true};
    std::atomic<float> gateDb{-45};
    std::atomic<bool>  duckOn{true};
    std::atomic<float> duckDb{-10};
    std::atomic<float> sbFriends{1.0f}, sbMe{1.0f};
    std::atomic<float> friendsMaster{1.0f}, meMaster{1.0f};
    std::atomic<bool>  friendsLimiter{true}, protectEars{true};
    std::atomic<bool>  hideFromRecorders{true};  // open the virtual cable in exclusive mode
    // Mic Studio
    std::atomic<bool>  eqOn{true};
    EqBandParams       eq[kBands];
    std::atomic<int>   eqVersion{0};  // bump after editing eq[]
    std::atomic<bool>  compOn{false};
    std::atomic<float> compThr{-22}, compRatio{3}, compAtk{4}, compRel{120}, compMakeup{4};
    std::atomic<bool>  aiOn{false};
    std::atomic<float> aiAmount{1.0f};
    std::atomic<float> pitchSemis{0};
    std::atomic<int>   earrapeStyle{ER_CLEAR};
    // clipping (instant replay); off by default: nothing is kept in memory until it's turned on
    std::atomic<bool>  clipOn{false}, clipMic{true}, clipApps{true}, clipSb{true};
    std::atomic<int>   clipSeconds{30};
    std::atomic<int>   testState{TS_IDLE};
    std::atomic<float> testProgress{0};
    std::atomic<float> compGr{0}, aiVad{0};
    // meters / status written by the engine
    std::atomic<float> micLevel{0}, micRaw{0}, friendsLevel{0}, meLevel{0}, sbLevel{0};
    std::atomic<bool>  talking{false};
    bool EarrapeOn() const { return earrapeToggle || earrapeKeyHeld || earrapeUiHeld; }
};

class Engine {
public:
    Params p;
    std::atomic<uint32_t> hk[HK_COUNT];
    SRWLOCK lock = SRWLOCK_INIT;
    std::vector<std::shared_ptr<AppSource>> apps;  // guarded by lock
    std::vector<std::shared_ptr<Clip>> clips;      // guarded by lock

    // device choice ("" = automatic) - guarded by lock
    std::wstring micId, friendsId, monitorId;
    // status for the UI - guarded by lock
    std::wstring micName, friendsName, monitorName;
    std::atomic<bool> micOk{false}, friendsOk{false}, monitorOk{false}, cableInstalled{false};
    std::atomic<bool> friendsHidden{false};  // friends stream is exclusive: screen recorders can't capture it twice
    std::atomic<int>  devicesVersion{0};  // bumps when Windows devices change

    Engine();
    ~Engine();
    bool Start();
    void Stop();
    void RequestReopen(bool mic, bool friends, bool monitor);

    std::shared_ptr<AppSource> AddApp(const std::wstring& exe, const std::wstring& display, bool dedicated = false);
    void RemoveApp(const std::shared_ptr<AppSource>& a);
    std::shared_ptr<Clip> AddClip(const std::wstring& path);
    void RemoveClip(const std::shared_ptr<Clip>& c);  // also deletes Loudmix's own copy of the file
    static std::wstring DefaultClipName(const std::wstring& path);
    void ToggleClip(const std::shared_ptr<Clip>& c);
    void StopAllClips();
    void PreviewClip(const std::shared_ptr<Clip>& c, float fromSec);  // plays the trimmed part, from fromSec, to your headphones only
    void StopPreview();
    bool CanPreview() const { return monitorOk; }
    void TestRecord();
    void TestPlay();
    void TestStop() { p.testState = TS_IDLE; }

    // clipping
    void SaveClipNow() { clipAt_ = NowFrames(); clipReq_ = true; }
    static uint64_t NowFrames();
    std::wstring ClipFolder();            // where clips go (Documents\Loudmix Clips unless changed)
    std::wstring clipDir;                 // guarded by lock; "" = default
    std::atomic<int> clipSaves{0};        // bumps when a clip has been written
    std::atomic<int> clipFails{0};
    std::atomic<bool> clipSaving{false};
    std::wstring lastClip;                // guarded by lock: folder of the newest clip
    struct ReplayInfo { std::wstring name; int kind; float level; bool live; };
    std::vector<ReplayInfo> ReplayStatus();  // the tracks being kept right now (for the UI)

    static std::vector<DevInfo> ListDevices(EDataFlow flow);
    // last ~85 ms of the processed mic, for the spectrum analyzer (lock-free, may tear: fine for a display)
    static constexpr int kSpecN = 4096;
    float spec[kSpecN] = {};
    std::atomic<uint32_t> specW{0};

private:
    struct Voice {
        std::shared_ptr<Clip> clip;
        size_t pf = 0, pm = 0, start = 0, end = 0, fin = 0, fout = 0;  // frames
        bool doneF = false, doneM = false, preview = false;
    };
    Voice MakeVoice(const std::shared_ptr<Clip>& c, bool preview, float fromSec = -1);

    HANDLE audioThread_ = nullptr, houseThread_ = nullptr, volThread_ = nullptr, wake_ = nullptr, quit_ = nullptr;
    std::atomic<bool> running_{false};
    std::atomic<bool> reopenMic_{true}, reopenFriends_{true}, reopenMonitor_{true};
    std::atomic<bool> rescanNow_{true};
    IMMDeviceEnumerator* houseEnum_ = nullptr;
    struct NotifyClient* notify_ = nullptr;

    // guarded by lock
    std::unique_ptr<Stream> mic_, friends_, monitor_;
    std::vector<std::unique_ptr<Stream>> graveyard_;
    std::vector<Voice> voices_;

    // audio-thread state
    Ring micF_, micM_;
    Gate gate_;
    vfx::Engine vfx_;
    Biquad bass_;
    Biquad eqF_[kBands];
    bool eqAct_[kBands] = {};
    int eqVer_ = -1;
    Compressor comp_, erAgc_;
    Biquad erHp_, erPres_, erBass_;
    MonoLimiter erLim_;
    int erStyle_ = -1;
    er::Chaos chaos_;
    // clipping: tracks are guarded by lock (the audio thread writes them, the house thread owns them)
    std::vector<std::unique_ptr<ReplayTrack>> rt_;
    std::atomic<bool> clipReq_{false};
    std::atomic<uint64_t> clipAt_{0};
    int rtSecs_ = 0;
    bool rtOn_ = false;
    DWORD rtScan_ = 0;
    std::shared_ptr<Clip> cue_;  // the little "saved" chime, in your headphones only
    void ReplayHouse();
    void ReplayCapture();
    void SaveReplay(uint64_t at);
    ReplayTrack* RTrack(int kind) { for (auto& t : rt_) if (t->kind == kind) return t.get(); return nullptr; }
    struct DenoiseState* rnn_ = nullptr;
    float rnIn_[480] = {}, rnOut_[480] = {}, rnTmp_[480] = {};
    int rnPos_ = 0;
    bool aiWas_ = false;
    std::vector<float> test_;
    size_t testLen_ = 0, testPos_ = 0;
    float micOpen_ = 1;
    float lastBass_ = -999;
    Limiter limF_, limM_;
    float gMicF_ = 0, gMicM_ = 0, gSbF_ = 0, gSbM_ = 0, gMasF_ = 1, gMasM_ = 1, duck_ = 1;
    std::vector<float> mix_, tmp_, mono_;
    HotkeyEdge edges_[HK_COUNT];
    DWORD lastHotkeyPoll_ = 0;

    static DWORD WINAPI AudioThreadProc(LPVOID self);
    static DWORD WINAPI HouseThreadProc(LPVOID self);
    static DWORD WINAPI VolThreadProc(LPVOID self);
    void AudioLoop();
    void HouseLoop();
    void VolLoop();
    void VolTick(AppSource* a, IMMDeviceEnumerator* en);
    void PushVolEvent(AppSource* a, float boost);
    std::vector<float> capTmp_;
    void PollHotkeys();
    void CaptureMic();
    void CaptureApps();
    void ProcessMicBlock(const float* in, int n, bool silent);
    void RenderFriends();
    void RenderMonitor();
    void MixClips(float* out, int n, bool friends, bool previews = false);
    void OpenDevices();
    void UpdateApps(bool fullScan);
    void LoadClips();
    void Bury(std::unique_ptr<Stream>& s) { if (s) graveyard_.push_back(std::move(s)); }
};

// helpers implemented in apps.cpp
struct AudioAppInfo { std::wstring exe, display; DWORD pid = 0; bool playing = false; };
std::vector<AudioAppInfo> ListAudioApps(bool includeWindowApps);
DWORD FindRootPid(const std::wstring& exeLower, bool dedicated = false);
bool IsBrowserExe(const std::wstring& exeLower);
bool LaunchBrowserWindow(const std::wstring& exeLower);  // opens (or adds a window to) Loudmix's own browser window
std::wstring ExeDisplayName(const std::wstring& fullPath, const std::wstring& exe);
std::vector<ISimpleAudioVolume*> GetAppVolumes(IMMDeviceEnumerator* en, const std::wstring& exeLower, DWORD rootPid, bool* anyMuted);
// decode.cpp
std::wstring SoundsDir();  // where Loudmix keeps its copies of soundboard sounds
bool DecodeAudioFile(const std::wstring& path, std::vector<float>& out, int maxSeconds);
// writes 48 kHz stereo float as AAC (.m4a), or .wav if Windows has no AAC encoder; base has no extension
bool EncodeAudioFile(const std::wstring& base, const float* stereo, size_t frames, std::wstring& written);
// vbcable.cpp
bool LaunchVbCableSetup(HWND owner, std::string& err);  // only in builds made with BUNDLE_VBCABLE=1
bool VbCableBundled();                                  // true when the VB-CABLE pack is inside this exe
void OpenVbCablePage();                                 // VB-Audio's official VB-CABLE page in the browser
