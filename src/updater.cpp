// Loudmix - self-updater
// 1. GET https://api.github.com/repos/<repo>/releases/latest
// 2. If tag_name is newer than APP_VERSION, offer the "Loudmix.exe" asset.
// 3. Download it, check its SHA-256 against the release's published digest (GitHub's asset
//    "digest" field, or a Loudmix.exe.sha256 asset). No digest or a mismatch = no install.
// 4. Rename the running exe to Loudmix.exe.old, put the new one in its place, restart.
#include "updater.h"
#include <winhttp.h>
#include <bcrypt.h>
#include <cstdio>

namespace {
SRWLOCK g_lock = SRWLOCK_INIT;
UpdateStatus g_st;
std::string g_url, g_sha;  // asset url + expected sha256 (hex)

void SetState(int s, const std::string& err = "") {
    LockX l(g_lock);
    g_st.state = s;
    if (!err.empty()) g_st.error = err;
}

std::wstring ExePath() {
    wchar_t p[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, p, MAX_PATH * 2);
    return std::wstring(p, n);
}

// ---------------------------------------------------------------- tiny JSON reader
struct J {
    enum T { NUL, BOOL, NUM, STR, ARR, OBJ } t = NUL;
    std::string s;
    double n = 0;
    std::vector<J> a;
    std::vector<std::pair<std::string, J>> o;
    const J* Get(const char* k) const {
        for (auto& kv : o) if (kv.first == k) return &kv.second;
        return nullptr;
    }
    std::string Str(const char* k) const { const J* v = Get(k); return v && v->t == STR ? v->s : std::string(); }
};
struct Parser {
    const char* p;
    const char* e;
    int depth = 0;
    void Ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
    bool Str(std::string& out) {
        if (p >= e || *p != '"') return false;
        p++;
        while (p < e && *p != '"') {
            char c = *p++;
            if (c != '\\') { out += c; continue; }
            if (p >= e) return false;
            char x = *p++;
            switch (x) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': break;
                case 'b': case 'f': break;
                case 'u': {
                    if (e - p < 4) return false;
                    unsigned cp = (unsigned)strtoul(std::string(p, 4).c_str(), nullptr, 16);
                    p += 4;
                    if (cp < 0x80) out += (char)cp;
                    else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 63)); }
                    else { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
                    break;
                }
                default: out += x; break;
            }
        }
        if (p >= e) return false;
        p++;
        return true;
    }
    bool Val(J& v) {
        if (++depth > 64) return false;
        Ws();
        if (p >= e) return false;
        bool ok = true;
        if (*p == '{') {
            v.t = J::OBJ; p++; Ws();
            if (p < e && *p == '}') { p++; }
            else for (;;) {
                Ws();
                std::string k;
                if (!Str(k)) { ok = false; break; }
                Ws();
                if (p >= e || *p != ':') { ok = false; break; }
                p++;
                J child;
                if (!Val(child)) { ok = false; break; }
                v.o.emplace_back(std::move(k), std::move(child));
                Ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == '}') { p++; break; }
                ok = false; break;
            }
        } else if (*p == '[') {
            v.t = J::ARR; p++; Ws();
            if (p < e && *p == ']') { p++; }
            else for (;;) {
                J child;
                if (!Val(child)) { ok = false; break; }
                v.a.push_back(std::move(child));
                Ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == ']') { p++; break; }
                ok = false; break;
            }
        } else if (*p == '"') {
            v.t = J::STR; ok = Str(v.s);
        } else if (!strncmp(p, "true", std::min<size_t>(4, e - p))) { v.t = J::BOOL; v.n = 1; p += 4; }
        else if (!strncmp(p, "false", std::min<size_t>(5, e - p))) { v.t = J::BOOL; p += 5; }
        else if (!strncmp(p, "null", std::min<size_t>(4, e - p))) { v.t = J::NUL; p += 4; }
        else {
            char* end = nullptr;
            v.t = J::NUM;
            v.n = strtod(p, &end);
            if (!end || end == p) ok = false; else p = end;
        }
        depth--;
        return ok;
    }
};

// ---------------------------------------------------------------- HTTPS GET
bool HttpGet(const std::wstring& url, std::string& out, std::string& err, bool trackProgress) {
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    wchar_t extra[2048] = {};
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) { err = "Bad update URL"; return false; }
    HINTERNET s = WinHttpOpen(L"Loudmix-Updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(L"Loudmix-Updater", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) { err = "Network unavailable"; return false; }
    WinHttpSetTimeouts(s, 10000, 10000, 15000, 30000);
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    std::wstring full = std::wstring(path) + extra;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", full.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    bool ok = false;
    if (r) {
        const wchar_t* hdr = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
        if (WinHttpSendRequest(r, hdr, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
            DWORD code = 0, sz = sizeof(code);
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
            DWORD total = 0;
            sz = sizeof(total);
            WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &total, &sz, WINHTTP_NO_HEADER_INDEX);
            if (code == 200) {
                ok = true;
                for (;;) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(r, &avail)) { ok = false; break; }
                    if (!avail) break;
                    size_t old = out.size();
                    out.resize(old + avail);
                    DWORD got = 0;
                    if (!WinHttpReadData(r, &out[old], avail, &got)) { ok = false; break; }
                    out.resize(old + got);
                    if (out.size() > 64u * 1024 * 1024) { ok = false; err = "Download too large"; break; }
                    if (trackProgress && total) { LockX l(g_lock); g_st.progress = (float)out.size() / total; }
                }
                if (!ok && err.empty()) err = "Download interrupted";
            } else if (code == 404) {
                err = "No release found on the update page yet";
            } else {
                char b[64];
                snprintf(b, sizeof(b), "Update server answered %lu", code);
                err = b;
            }
        } else {
            err = "Could not reach the update server";
        }
        WinHttpCloseHandle(r);
    } else {
        err = "Could not reach the update server";
    }
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}

std::string Sha256Hex(const std::string& data) {
    unsigned char h[32] = {};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)data.data(), (ULONG)data.size(), h, 32) != 0) return {};
    static const char* hex = "0123456789abcdef";
    std::string s;
    for (unsigned char c : h) { s += hex[c >> 4]; s += hex[c & 15]; }
    return s;
}

std::string LowerHex(std::string s) {
    std::string out;
    for (char c : s) {
        c = (char)tolower((unsigned char)c);
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) out += c;
        else if (!out.empty()) break;
    }
    return out;
}

DWORD WINAPI CheckThread(LPVOID arg) {
    std::string repo = *(std::string*)arg;
    delete (std::string*)arg;
    std::string body, err;
    std::wstring url = L"https://api.github.com/repos/" + FromUtf8(repo) + L"/releases/latest";
    if (!HttpGet(url, body, err, false)) { SetState(UP_ERROR, err); return 0; }
    J root;
    Parser ps{body.data(), body.data() + body.size()};
    if (!ps.Val(root) || root.t != J::OBJ) { SetState(UP_ERROR, "Unexpected answer from the update server"); return 0; }
    std::string tag = root.Str("tag_name"), notes = root.Str("body");
    std::string assetUrl, digest, shaUrl;
    if (const J* assets = root.Get("assets"))
        for (const J& a : assets->a) {
            std::string name = a.Str("name");
            if (_stricmp(name.c_str(), "Loudmix.exe") == 0) {
                assetUrl = a.Str("browser_download_url");
                digest = a.Str("digest");
            } else if (_stricmp(name.c_str(), "Loudmix.exe.sha256") == 0) {
                shaUrl = a.Str("browser_download_url");
            }
        }
    if (tag.empty()) { SetState(UP_ERROR, "The latest release has no version tag"); return 0; }
    if (CompareVersions(tag, APP_VERSION) <= 0) {
        LockX l(g_lock);
        g_st.state = UP_LATEST;
        g_st.latest = tag;
        return 0;
    }
    if (assetUrl.empty()) { SetState(UP_ERROR, "Release " + tag + " has no Loudmix.exe attached"); return 0; }
    std::string sha;
    if (digest.compare(0, 7, "sha256:") == 0) sha = LowerHex(digest.substr(7));
    if (sha.size() != 64 && !shaUrl.empty()) {
        std::string txt, e2;
        if (HttpGet(FromUtf8(shaUrl), txt, e2, false)) sha = LowerHex(txt);
    }
    LockX l(g_lock);
    g_url = assetUrl;
    g_sha = sha;
    g_st.latest = tag;
    g_st.notes = notes;
    g_st.state = UP_AVAILABLE;
    Log("update available: %s", tag.c_str());
    return 0;
}

DWORD WINAPI InstallThread(LPVOID) {
    std::string url, sha;
    { LockX l(g_lock); url = g_url; sha = g_sha; g_st.progress = 0; g_st.state = UP_DOWNLOADING; }
    if (sha.size() != 64) { SetState(UP_ERROR, "The release has no SHA-256 fingerprint, so it was not installed (safety check)"); return 0; }
    std::string data, err;
    if (!HttpGet(FromUtf8(url), data, err, true)) { SetState(UP_ERROR, err); return 0; }
    if (data.size() < 100 * 1024 || data[0] != 'M' || data[1] != 'Z') { SetState(UP_ERROR, "The downloaded file is not a valid program"); return 0; }
    if (Sha256Hex(data) != sha) { SetState(UP_ERROR, "Fingerprint mismatch: the download was corrupted or tampered with, so it was not installed"); return 0; }
    std::wstring exe = ExePath(), tmp = exe + L".download", old = exe + L".old";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        SetState(UP_ERROR, "Can't write next to Loudmix.exe. Move Loudmix to a folder you own (e.g. Desktop) and try again.");
        return 0;
    }
    DWORD wr = 0;
    BOOL okw = WriteFile(f, data.data(), (DWORD)data.size(), &wr, nullptr);
    CloseHandle(f);
    if (!okw || wr != data.size()) { DeleteFileW(tmp.c_str()); SetState(UP_ERROR, "Could not save the update"); return 0; }
    DeleteFileW(old.c_str());
    if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(tmp.c_str()); SetState(UP_ERROR, "Could not replace the running program"); return 0; }
    if (!MoveFileExW(tmp.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);
        SetState(UP_ERROR, "Could not put the new version in place");
        return 0;
    }
    Log("update installed, restart pending");
    SetState(UP_READY);
    return 0;
}
}  // namespace

int CompareVersions(const std::string& a, const std::string& b) {
    auto parse = [](const std::string& s) {
        std::vector<int> v;
        int cur = -1;
        for (char c : s) {
            if (c >= '0' && c <= '9') cur = (cur < 0 ? 0 : cur * 10) + (c - '0');
            else if (cur >= 0) { v.push_back(cur); cur = -1; if (c != '.') break; }
        }
        if (cur >= 0) v.push_back(cur);
        while (v.size() < 3) v.push_back(0);
        return v;
    };
    auto x = parse(a), y = parse(b);
    for (size_t i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

void UpdaterCleanup() {
    std::wstring old = ExePath() + L".old";
    for (int i = 0; i < 20 && GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES; i++) {
        if (DeleteFileW(old.c_str())) break;
        Sleep(150);
    }
}

void UpdaterCheck(const std::string& repo) {
    {
        LockX l(g_lock);
        if (g_st.state == UP_CHECKING || g_st.state == UP_DOWNLOADING || g_st.state == UP_READY) return;
        if (repo.find('/') == std::string::npos) { g_st.state = UP_NOREPO; return; }
        g_st.state = UP_CHECKING;
        g_st.error.clear();
    }
    HANDLE h = CreateThread(nullptr, 0, CheckThread, new std::string(repo), 0, nullptr);
    if (h) CloseHandle(h);
}

void UpdaterInstall() {
    { LockX l(g_lock); if (g_st.state != UP_AVAILABLE && g_st.state != UP_ERROR) return; if (g_url.empty()) return; }
    HANDLE h = CreateThread(nullptr, 0, InstallThread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}

UpdateStatus UpdaterGet() {
    LockX l(g_lock);
    return g_st;
}

bool UpdaterRelaunch() {
    std::wstring exe = ExePath();
    std::wstring cmd = L"\"" + exe + L"\" --updated";
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe.c_str(), buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
