// Loudmix - finding applications that play audio
#include "engine.h"
#include <tlhelp32.h>
#include <unordered_map>

namespace {
struct ProcEntry { DWORD ppid; std::wstring exe; };
typedef std::unordered_map<DWORD, ProcEntry> ProcMap;

ProcMap SnapProcs() {
    ProcMap m;
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (h == INVALID_HANDLE_VALUE) return m;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(h, &pe)) {
        do { m[pe.th32ProcessID] = {pe.th32ParentProcessID, ToLowerW(pe.szExeFile)}; } while (Process32NextW(h, &pe));
    }
    CloseHandle(h);
    return m;
}

// Top-most ancestor that is the same executable (Brave/Chrome play audio from a child process).
DWORD RootOf(DWORD pid, const ProcMap& m) {
    auto it = m.find(pid);
    if (it == m.end()) return pid;
    const std::wstring& exe = it->second.exe;
    DWORD cur = pid;
    for (int i = 0; i < 32; i++) {
        auto c = m.find(cur);
        if (c == m.end()) break;
        auto par = m.find(c->second.ppid);
        if (par == m.end() || par->first == cur || par->second.exe != exe) break;
        cur = par->first;
    }
    return cur;
}

std::wstring FullPathOf(DWORD pid) {
    std::wstring out;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return out;
    wchar_t buf[MAX_PATH * 2];
    DWORD len = MAX_PATH * 2;
    if (QueryFullProcessImageNameW(h, 0, buf, &len)) out.assign(buf, len);
    CloseHandle(h);
    return out;
}

template <class F> void ForEachSession(IMMDeviceEnumerator* en, F fn) {
    IMMDeviceCollection* col = nullptr;
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) return;
    UINT n = 0;
    col->GetCount(&n);
    for (UINT i = 0; i < n; i++) {
        IMMDevice* d = nullptr;
        if (FAILED(col->Item(i, &d))) continue;
        IAudioSessionManager2* mgr = nullptr;
        if (SUCCEEDED(d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr))) {
            IAudioSessionEnumerator* se = nullptr;
            if (SUCCEEDED(mgr->GetSessionEnumerator(&se))) {
                int cnt = 0;
                se->GetCount(&cnt);
                for (int k = 0; k < cnt; k++) {
                    IAudioSessionControl* sc = nullptr;
                    if (FAILED(se->GetSession(k, &sc))) continue;
                    IAudioSessionControl2* sc2 = nullptr;
                    if (SUCCEEDED(sc->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&sc2))) {
                        DWORD pid = 0;
                        if (sc2->IsSystemSoundsSession() != S_OK) {
                            sc2->GetProcessId(&pid);
                            if (pid) fn(pid, sc2);
                        }
                        sc2->Release();
                    }
                    sc->Release();
                }
                se->Release();
            }
            mgr->Release();
        }
        d->Release();
    }
    col->Release();
}

const wchar_t* kSkipExe[] = {L"explorer.exe", L"textinputhost.exe", L"applicationframehost.exe", L"systemsettings.exe",
                             L"shellexperiencehost.exe", L"searchhost.exe", L"startmenuexperiencehost.exe",
                             L"lockapp.exe", L"audiodg.exe", L"svchost.exe"};
bool Skip(const std::wstring& exe, const std::wstring& self) {
    if (exe.empty() || exe == self) return true;
    for (auto* s : kSkipExe) if (exe == s) return true;
    return false;
}
std::wstring SelfExe() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p;
    size_t k = s.find_last_of(L"\\/");
    return ToLowerW(k == std::wstring::npos ? s : s.substr(k + 1));
}
}  // namespace

std::wstring ExeDisplayName(const std::wstring& fullPath, const std::wstring& exe) {
    std::wstring base = exe;
    if (base.size() > 4 && base.compare(base.size() - 4, 4, L".exe") == 0) base.resize(base.size() - 4);
    if (!base.empty()) base[0] = (wchar_t)towupper(base[0]);
    if (fullPath.empty()) return base;
    DWORD dummy = 0, sz = GetFileVersionInfoSizeW(fullPath.c_str(), &dummy);
    if (!sz) return base;
    std::vector<BYTE> data(sz);
    if (!GetFileVersionInfoW(fullPath.c_str(), 0, sz, data.data())) return base;
    struct LangCp { WORD lang, cp; }* tr = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &len) || len < sizeof(LangCp)) return base;
    wchar_t q[128];
    swprintf(q, 128, L"\\StringFileInfo\\%04x%04x\\FileDescription", tr[0].lang, tr[0].cp);
    wchar_t* desc = nullptr;
    if (VerQueryValueW(data.data(), q, (void**)&desc, &len) && desc && len > 1 && len < 64) {
        std::wstring d(desc);
        while (!d.empty() && d.back() == L' ') d.pop_back();
        if (!d.empty()) return d;
    }
    return base;
}

std::vector<AudioAppInfo> ListAudioApps(bool includeWindowApps) {
    std::vector<AudioAppInfo> out;
    ProcMap pm = SnapProcs();
    std::wstring self = SelfExe();
    auto addPid = [&](DWORD pid, bool playing) {
        auto it = pm.find(pid);
        if (it == pm.end() || Skip(it->second.exe, self)) return;
        for (auto& o : out) if (o.exe == it->second.exe) { o.playing |= playing; return; }
        AudioAppInfo info;
        info.exe = it->second.exe;
        info.pid = RootOf(pid, pm);
        info.playing = playing;
        out.push_back(info);
    };
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en))) {
        ForEachSession(en, [&](DWORD pid, IAudioSessionControl2* sc) {
            AudioSessionState st = AudioSessionStateInactive;
            sc->GetState(&st);
            if (st != AudioSessionStateExpired) addPid(pid, st == AudioSessionStateActive);
        });
        en->Release();
    }
    if (includeWindowApps) {
        struct Ctx { std::vector<DWORD> pids; } ctx;
        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) || GetWindowTextLengthW(h) == 0) return TRUE;
            if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            ((Ctx*)lp)->pids.push_back(pid);
            return TRUE;
        }, (LPARAM)&ctx);
        for (DWORD pid : ctx.pids) addPid(pid, false);
    }
    for (auto& o : out) o.display = ExeDisplayName(FullPathOf(o.pid), o.exe);
    std::sort(out.begin(), out.end(), [](const AudioAppInfo& a, const AudioAppInfo& b) {
        if (a.playing != b.playing) return a.playing;
        return _wcsicmp(a.display.c_str(), b.display.c_str()) < 0;
    });
    return out;
}

DWORD FindRootPid(const std::wstring& exeLower) {
    ProcMap pm = SnapProcs();
    for (auto& kv : pm) {
        if (kv.second.exe != exeLower) continue;
        auto par = pm.find(kv.second.ppid);
        if (par == pm.end() || par->second.exe != exeLower) return kv.first;
    }
    return 0;
}

std::vector<ISimpleAudioVolume*> GetAppVolumes(IMMDeviceEnumerator* en, const std::wstring& exeLower, DWORD rootPid, bool* anyMuted) {
    std::vector<ISimpleAudioVolume*> out;
    ProcMap pm = SnapProcs();
    ForEachSession(en, [&](DWORD pid, IAudioSessionControl2* sc) {
        auto it = pm.find(pid);
        if (it == pm.end() || it->second.exe != exeLower || RootOf(pid, pm) != rootPid) return;
        ISimpleAudioVolume* v = nullptr;
        if (SUCCEEDED(sc->QueryInterface(__uuidof(ISimpleAudioVolume), (void**)&v))) {
            BOOL m = FALSE;
            if (SUCCEEDED(v->GetMute(&m)) && m && anyMuted) *anyMuted = true;
            out.push_back(v);
        }
    });
    return out;
}
