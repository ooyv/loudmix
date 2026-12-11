// Loudmix - small utilities
#include "common.h"
#include <cstdio>
#include <cstdarg>
#include <shlobj.h>

static FILE* g_log = nullptr;
static SRWLOCK g_logLock = SRWLOCK_INIT;

void LogInit(const std::wstring& path) {
    g_log = _wfopen(path.c_str(), L"w");
    Log("%s %s started", APP_NAME, APP_VERSION);
}

void Log(const char* fmt, ...) {
    if (!g_log) return;
    LockX l(g_logLock);
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::wstring ToLowerW(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

std::wstring AppDataDir() {
    static std::wstring dir;
    if (!dir.empty()) return dir;
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring exeDir = p;
    exeDir.resize(exeDir.find_last_of(L"\\/") + 1);
    // portable mode: keep settings next to the exe when that folder is writable
    std::wstring probe = exeDir + L"Loudmix.ini";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        dir = exeDir;
        return dir;
    }
    PWSTR roaming = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) {
        dir = std::wstring(roaming) + L"\\Loudmix\\";
        CoTaskMemFree(roaming);
        CreateDirectoryW(dir.c_str(), nullptr);
    } else {
        dir = exeDir;
    }
    return dir;
}

std::string HotkeyName(uint32_t h) {
    int vk = HkVk(h);
    if (!vk) return "None";
    std::string s;
    if (HkCtrl(h)) s += "Ctrl+";
    if (HkShift(h)) s += "Shift+";
    if (HkAlt(h)) s += "Alt+";
    switch (vk) {
        case VK_LBUTTON: return s + "Mouse Left";
        case VK_RBUTTON: return s + "Mouse Right";
        case VK_MBUTTON: return s + "Mouse Middle";
        case VK_XBUTTON1: return s + "Mouse 4";
        case VK_XBUTTON2: return s + "Mouse 5";
        default: break;
    }
    UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    switch (vk) {  // extended keys
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: case VK_END: case VK_HOME:
        case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK: case VK_RCONTROL: case VK_RMENU:
            sc |= 0x100;
            break;
        default: break;
    }
    wchar_t name[64] = {};
    if (sc && GetKeyNameTextW((LONG)(sc << 16), name, 64) > 0) return s + ToUtf8(name);
    char buf[32];
    snprintf(buf, sizeof(buf), "Key 0x%02X", vk);
    return s + buf;
}
