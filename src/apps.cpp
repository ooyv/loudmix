// Loudmix - finding applications that play audio
#include "engine.h"
#include <tlhelp32.h>
#include <shlobj.h>
#include <shellapi.h>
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

// Loudmix's own browser window runs with its own profile under this folder, which shows in its command line.
const wchar_t kWindowMarker[] = L"\\loudmix\\browserwindow\\";

bool CmdLineHas(DWORD pid, const wchar_t* needleLower) {
    typedef LONG(NTAPI * PFN_NtQIP)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static PFN_NtQIP q = (PFN_NtQIP)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    if (!q) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    std::vector<BYTE> buf(8192);
    ULONG len = 0;
    LONG st = q(h, 60 /*ProcessCommandLineInformation*/, buf.data(), (ULONG)buf.size(), &len);
    if (st < 0 && len > buf.size()) { buf.resize(len); st = q(h, 60, buf.data(), len, &len); }
    CloseHandle(h);
    if (st < 0) return false;
    struct UStr { USHORT len, maxLen; PWSTR buf; }* us = (UStr*)buf.data();
    if (!us->buf || !us->len) return false;
    return ToLowerW(std::wstring(us->buf, us->len / 2)).find(needleLower) != std::wstring::npos;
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

bool IsBrowserExe(const std::wstring& exe) {
    static const wchar_t* b[] = {L"brave.exe", L"chrome.exe", L"msedge.exe", L"opera.exe", L"vivaldi.exe", L"chromium.exe",
                                 L"firefox.exe", L"librewolf.exe", L"waterfox.exe", L"floorp.exe", L"zen.exe"};
    for (auto* x : b) if (exe == x) return true;
    return false;
}
static bool IsFirefoxFamily(const std::wstring& exe) {
    return exe == L"firefox.exe" || exe == L"librewolf.exe" || exe == L"waterfox.exe" || exe == L"floorp.exe" || exe == L"zen.exe";
}

// dedicated: for a browser, the root of Loudmix's own window (true) or of the user's normal browser (false).
DWORD FindRootPid(const std::wstring& exeLower, bool dedicated) {
    ProcMap pm = SnapProcs();
    const bool browser = IsBrowserExe(exeLower);
    for (auto& kv : pm) {
        if (kv.second.exe != exeLower) continue;
        auto par = pm.find(kv.second.ppid);
        if (par != pm.end() && par->second.exe == exeLower) continue;
        if (browser && CmdLineHas(kv.first, kWindowMarker) != dedicated) continue;
        return kv.first;
    }
    return 0;
}

static std::wstring BrowserPath(const std::wstring& exe) {
    std::wstring key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + exe;
    wchar_t buf[MAX_PATH * 2];
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        DWORD sz = sizeof(buf);
        if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) {
            std::wstring p = buf;
            if (p.size() > 1 && p.front() == L'"') p = p.substr(1, p.find(L'"', 1) - 1);
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
        }
    }
    DWORD pid = FindRootPid(exe, false);  // not registered: use the running copy's path
    return pid ? FullPathOf(pid) : std::wstring();
}

// Started as a child of Explorer, not of Loudmix: recorders that capture Loudmix's process
// tree must not pick up this browser too.
static bool StartDetached(const std::wstring& path, const std::wstring& args) {
    std::wstring cmd = L"\"" + path + L"\" " + args;
    STARTUPINFOEXW si = {};
    si.StartupInfo.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    bool ok = false;
    DWORD shellPid = 0;
    if (HWND shell = GetShellWindow()) GetWindowThreadProcessId(shell, &shellPid);
    HANDLE parent = shellPid ? OpenProcess(PROCESS_CREATE_PROCESS, FALSE, shellPid) : nullptr;
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<BYTE> attr(attrSize);
    si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attr.data();
    if (parent && InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attrSize)) {
        if (UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PARENT_PROCESS, &parent, sizeof(parent), nullptr, nullptr))
            ok = CreateProcessW(path.c_str(), &cmd[0], nullptr, nullptr, FALSE, EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &si.StartupInfo, &pi) != FALSE;
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    if (parent) CloseHandle(parent);
    if (!ok) {
        Log("browser window: detached start failed (%lu), starting normally", GetLastError());
        ok = (INT_PTR)ShellExecuteW(nullptr, L"open", path.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL) > 32;
    } else {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return ok;
}

bool LaunchBrowserWindow(const std::wstring& exe) {
    std::wstring path = BrowserPath(exe);
    if (path.empty()) { Log("browser window: %s not found", ToUtf8(exe).c_str()); return false; }
    wchar_t la[MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) return false;
    std::wstring base = exe.substr(0, exe.size() - 4);
    std::wstring dir = std::wstring(la) + L"\\Loudmix\\BrowserWindow\\" + base;
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    std::wstring args;
    if (IsFirefoxFamily(exe))  // a second copy needs -new-instance; once it runs, ask it for a new window
        args = (FindRootPid(exe, true) ? L"-new-window -profile \"" : L"-new-instance -profile \"") + dir + L"\"";
    else
        args = L"--user-data-dir=\"" + dir + L"\" --no-first-run --no-default-browser-check --new-window";
#ifdef LOUDMIX_TEST_HEADLESS
    args += L" --headless=new";
#endif
    Log("browser window: starting %s", ToUtf8(exe).c_str());
    return StartDetached(path, args);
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
