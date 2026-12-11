// Loudmix - VB-CABLE (VB-Audio, www.vb-cable.com) helpers.
// Public builds do NOT contain VB-CABLE: Loudmix sends the user to VB-Audio's official page instead.
// Builds made with BUNDLE_VBCABLE=1 (only with VB-Audio's agreement) launch the embedded, unmodified package.
// The original zip is stored as a resource. We unpack it with Windows' own tar.exe, check that the
// setup program carries a valid digital signature, then open VB-Audio's installer so the user can
// read its license and click Install (or Remove) themselves.
#include "common.h"
#include <shellapi.h>
#include <softpub.h>
#include <wintrust.h>

static bool SignatureValid(const std::wstring& file) {
    WINTRUST_FILE_INFO fi = {};
    fi.cbStruct = sizeof(fi);
    fi.pcwszFilePath = file.c_str();
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_DATA wd = {};
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    LONG r = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    return r == ERROR_SUCCESS;
}

bool VbCableBundled() {
    return FindResourceW(nullptr, MAKEINTRESOURCEW(200), MAKEINTRESOURCEW(10) /*RT_RCDATA*/) != nullptr;
}

void OpenVbCablePage() {
    ShellExecuteW(nullptr, L"open", L"https://vb-audio.com/Cable/", nullptr, nullptr, SW_SHOWNORMAL);
    Log("opened VB-CABLE download page");
}

bool LaunchVbCableSetup(HWND owner, std::string& err) {
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(200), MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    if (!res) { err = "This build does not contain the VB-CABLE package."; return false; }
    HGLOBAL hg = LoadResource(nullptr, res);
    const void* data = hg ? LockResource(hg) : nullptr;
    DWORD size = SizeofResource(nullptr, res);
    if (!data || !size) { err = "Could not read the embedded package."; return false; }

    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"Loudmix_VBCABLE";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring zip = dir + L"\\VBCABLE_Driver_Pack46.zip";
    HANDLE f = CreateFileW(zip.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { err = "Could not write to the temp folder."; return false; }
    DWORD wr = 0;
    WriteFile(f, data, size, &wr, nullptr);
    CloseHandle(f);
    if (wr != size) { err = "Could not write the package."; return false; }

    // unpack with %WINDIR%\System32\tar.exe (built into Windows 10 1803+)
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\tar.exe\" -xf \"" + zip + L"\" -C \"" + dir + L"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(0);
    if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) {
        err = "Could not unpack the package (tar.exe missing?).";
        return false;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    std::wstring setup = dir + L"\\VBCABLE_Setup_x64.exe";
    if (code != 0 || GetFileAttributesW(setup.c_str()) == INVALID_FILE_ATTRIBUTES) { err = "Unpacking failed."; return false; }
    if (!SignatureValid(setup)) { err = "The VB-CABLE setup failed its digital signature check, so it was not started."; return false; }

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.hwnd = owner;
    sei.lpVerb = L"runas";
    sei.lpFile = setup.c_str();
    sei.lpDirectory = dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        err = GetLastError() == ERROR_CANCELLED ? "Administrator permission was declined." : "Could not start the VB-CABLE setup.";
        return false;
    }
    Log("VB-CABLE setup launched");
    return true;
}
