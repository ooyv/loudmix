// Loudmix - keeps itself in one folder with its settings, and puts only a shortcut on the Desktop.
//
// Loudmix.exe can be started from anywhere (Downloads, the Desktop...). When it is not
// already in %LOCALAPPDATA%\Programs\Loudmix it copies itself and its settings there,
// adds Desktop and Start menu shortcuts, starts the copy and quits. The copy removes the
// old exe, ini and log once the first process has exited.
// A file named "Loudmix.portable" next to the exe keeps it where it is (USB sticks).
#include "install.h"
#include "common.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <string>
#include <vector>

bool g_justMoved = false;

static std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) out = p;
    CoTaskMemFree(p);
    return out;
}

static std::wstring ThisExe() {
    std::vector<wchar_t> buf(32768);
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
    return std::wstring(buf.data(), n);
}

static std::wstring DirOf(const std::wstring& path) { return path.substr(0, path.find_last_of(L"\\/") + 1); }
static bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static bool SameDir(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

static unsigned long long FileVersion(const std::wstring& path) {
    DWORD dummy = 0, sz = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (!sz) return 0;
    std::vector<BYTE> data(sz);
    VS_FIXEDFILEINFO* fi = nullptr;
    UINT len = 0;
    if (!GetFileVersionInfoW(path.c_str(), 0, sz, data.data()) || !VerQueryValueW(data.data(), L"\\", (void**)&fi, &len) || !fi) return 0;
    return ((unsigned long long)fi->dwFileVersionMS << 32) | fi->dwFileVersionLS;
}

static std::wstring InstallDir() {
#ifdef LOUDMIX_TEST_INSTANCE
    if (const wchar_t* t = _wgetenv(L"LOUDMIX_TEST_INSTALL_DIR")) return std::wstring(t) + L"\\";
#endif
    return KnownFolder(FOLDERID_LocalAppData) + L"\\Programs\\Loudmix\\";
}

static void MakeShortcut(const std::wstring& lnk, const std::wstring& target) {
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) return;
    sl->SetPath(target.c_str());
    sl->SetWorkingDirectory(DirOf(target).c_str());
    sl->SetIconLocation(target.c_str(), 0);
    sl->SetDescription(L"Loudmix virtual audio mixer");
    IPersistFile* pf = nullptr;
    if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
        HRESULT hr = pf->Save(lnk.c_str(), TRUE);
        if (FAILED(hr)) Log("install: shortcut %s failed 0x%08lx", ToUtf8(lnk).c_str(), hr);
        pf->Release();
    }
    sl->Release();
}

static void MakeShortcuts(const std::wstring& target) {
#ifdef LOUDMIX_TEST_INSTANCE
    if (const wchar_t* t = _wgetenv(L"LOUDMIX_TEST_SHORTCUT_DIR")) { MakeShortcut(std::wstring(t) + L"\\Loudmix.lnk", target); return; }
#endif
    std::wstring desk = KnownFolder(FOLDERID_Desktop), progs = KnownFolder(FOLDERID_Programs);
    if (!desk.empty()) MakeShortcut(desk + L"\\Loudmix.lnk", target);
    if (!progs.empty()) MakeShortcut(progs + L"\\Loudmix.lnk", target);
}

static const wchar_t* kMutex =
#ifdef LOUDMIX_TEST_INSTANCE
    L"Loudmix.TestInstance";
#else
    L"Loudmix.SingleInstance";
#endif

static std::wstring ArgAfter(const wchar_t* cmd, const wchar_t* name) {
    const wchar_t* p = wcsstr(cmd, name);
    if (!p) return L"";
    p += wcslen(name);
    while (*p == L' ') p++;
    if (*p == L'"') { const wchar_t* e = wcschr(p + 1, L'"'); return e ? std::wstring(p + 1, e) : std::wstring(p + 1); }
    const wchar_t* e = p;
    while (*e && *e != L' ') e++;
    return std::wstring(p, e);
}

// Runs in the moved copy: wait for the old process, then remove the files it left behind.
static DWORD WINAPI CleanupOld(LPVOID param) {
    auto* args = (std::pair<std::wstring, DWORD>*)param;
    std::wstring oldExe = args->first;
    if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, args->second)) { WaitForSingleObject(h, 15000); CloseHandle(h); }
    delete args;
    std::wstring dir = DirOf(oldExe);
    if (SameDir(dir, InstallDir())) return 0;
    for (const wchar_t* f : {L"Loudmix.ini", L"Loudmix.log", L"Loudmix.exe.old", L"Loudmix.exe.download"}) DeleteFileW((dir + f).c_str());
    for (int i = 0; i < 40 && Exists(oldExe); i++) {
        if (DeleteFileW(oldExe.c_str())) break;
        Sleep(250);
    }
    Log("install: removed the old copy%s", Exists(oldExe) ? " (exe still in use, left it)" : "");
    return 0;
}

void ApplyStartWithWindows(bool on) {
#ifdef LOUDMIX_UI_PREVIEW
    (void)on;
#else
    const wchar_t* runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#ifdef LOUDMIX_TEST_INSTANCE
    if (const wchar_t* t = _wgetenv(L"LOUDMIX_TEST_RUN_KEY")) runKey = t;
    else return;  // test copies never touch the real startup list
#endif
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, runKey, 0, nullptr, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    if (on) {
        std::wstring cmd = L"\"" + ThisExe() + L"\" --tray";
        wchar_t cur[2048];
        DWORD sz = sizeof(cur), type = 0;
        bool same = RegQueryValueExW(k, L"Loudmix", nullptr, &type, (BYTE*)cur, &sz) == ERROR_SUCCESS && type == REG_SZ && cmd == cur;
        if (!same) {
            RegSetValueExW(k, L"Loudmix", 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
            Log("startup: Loudmix starts with Windows (in the tray)");
        }
    } else if (RegDeleteValueW(k, L"Loudmix") == ERROR_SUCCESS) {
        Log("startup: removed from Windows startup");
    }
    RegCloseKey(k);
#endif
}

bool InstallIfNeeded() {
    const wchar_t* cmd = GetCommandLineW();
    std::wstring exe = ThisExe(), dir = DirOf(exe), inst = InstallDir(), target = inst + L"Loudmix.exe";

    if (SameDir(dir, inst)) {  // we are the installed copy
        std::wstring from = ArgAfter(cmd, L"--moved-from");
        if (!from.empty()) {
            g_justMoved = true;
            DWORD pid = (DWORD)_wtoi(ArgAfter(cmd, L"--wait-pid").c_str());
            HANDLE t = CreateThread(nullptr, 0, CleanupOld, new std::pair<std::wstring, DWORD>(from, pid), 0, nullptr);
            if (t) CloseHandle(t);
        }
        return false;
    }
    if (Exists(dir + L"Loudmix.portable")) return false;
    // The installed copy is already running: let the normal single-instance code bring it forward.
    if (HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, kMutex)) { CloseHandle(m); return false; }

    SHCreateDirectoryExW(nullptr, inst.c_str(), nullptr);
    // 1.10.0 to 1.10.2 were taken back: this version replaces them although its number is lower
    const unsigned long long have = FileVersion(target), v110 = (1ull << 48) | (10ull << 32);
    const bool takenBack = have >= v110 && have <= (v110 | (2ull << 16 | 0xFFFF));
    if (have <= FileVersion(exe) || takenBack) {
        if (!CopyFileW(exe.c_str(), target.c_str(), FALSE)) return false;  // can't install: just run from here
    }
    // settings: the ini next to this exe (or the roaming fallback) moves along
    std::wstring srcIni = dir + L"Loudmix.ini", dstIni = inst + L"Loudmix.ini";
    WIN32_FILE_ATTRIBUTE_DATA fa;
    bool srcHasData = GetFileAttributesExW(srcIni.c_str(), GetFileExInfoStandard, &fa) && (fa.nFileSizeLow || fa.nFileSizeHigh);
    if (srcHasData) CopyFileW(srcIni.c_str(), dstIni.c_str(), FALSE);
    else if (!Exists(dstIni)) {
        std::wstring roaming = KnownFolder(FOLDERID_RoamingAppData) + L"\\Loudmix\\Loudmix.ini";
        if (Exists(roaming)) CopyFileW(roaming.c_str(), dstIni.c_str(), TRUE);
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MakeShortcuts(target);
    CoUninitialize();

    std::wstring args = L"\"" + target + L"\" --moved-from \"" + exe + L"\" --wait-pid " + std::to_wstring(GetCurrentProcessId());
    if (wcsstr(cmd, L"--tray")) args += L" --tray";
    if (wcsstr(cmd, L"--updated")) args += L" --updated";
    std::vector<wchar_t> buf(args.begin(), args.end());
    buf.push_back(0);
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(target.c_str(), buf.data(), nullptr, nullptr, FALSE, 0, nullptr, inst.c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
