// Loudmix - window, tray icon, Direct3D 11 and fonts. The UI itself lives in ui.cpp.
#include "engine.h"
#include "settings.h"
#include "ui.h"
#include "widgets.h"
#include "updater.h"
#include "install.h"
#include <d3d11.h>
#include <dxgi.h>
#include <dwmapi.h>
#include <shellapi.h>
#include "imgui.h"
#include "backends/imgui_impl_win32.h"
#include "backends/imgui_impl_dx11.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static const UINT WM_TRAY = WM_APP + 1;
static const UINT WM_SHOWME = WM_APP + 2;
static const wchar_t* kWndClass = L"LoudmixWnd";

static Engine g_eng;
static UiPrefs g_ui;
static HWND g_hwnd = nullptr;
static bool g_visible = true, g_trayHintShown = false, g_restartForUpdate = false;
static NOTIFYICONDATAW g_nid = {};
static UINT g_taskbarCreated = 0;

static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static IDXGISwapChain* g_sc = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static UINT g_resizeW = 0, g_resizeH = 0;

// ================================================================== tray
static void TrayAdd() {
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                    GetSystemMetrics(SM_CYSMICON), 0);
    if (!g_nid.hIcon) g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, L"Loudmix");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}
static void TrayBalloon(const wchar_t* title, const wchar_t* text) {
    NOTIFYICONDATAW n = g_nid;
    n.uFlags = NIF_INFO;
    wcscpy_s(n.szInfoTitle, title);
    wcscpy_s(n.szInfo, text);
    n.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

static void ReleaseGraphics();
static void ShowMain() {
    g_visible = true;
    ShowWindow(g_hwnd, IsIconic(g_hwnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(g_hwnd);
}
static void HideToTray() {
    ShowWindow(g_hwnd, SW_HIDE);
    g_visible = false;
    ReleaseGraphics();  // give the GPU memory back while hidden
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
    if (!g_trayHintShown) {
        g_trayHintShown = true;
        TrayBalloon(L"Loudmix is still running", L"Your mix keeps working. Click the tray icon to open it, right-click to quit.");
    }
}

static void TrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Open Loudmix");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_eng.p.micMute ? MF_CHECKED : 0), 2, L"Mute mic");
    AppendMenuW(m, MF_STRING | (g_eng.p.earrapeToggle ? MF_CHECKED : 0), 3, L"EARRAPE");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 9, L"Quit");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
        case 1: ShowMain(); break;
        case 2: g_eng.p.micMute = !g_eng.p.micMute; break;
        case 3: g_eng.p.earrapeToggle = !g_eng.p.earrapeToggle; break;
        case 9: DestroyWindow(g_hwnd); break;
        default: break;
    }
}

// ================================================================== D3D11
static void CreateRTV() {
    ID3D11Texture2D* bb = nullptr;
    if (SUCCEEDED(g_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb))) {
        g_dev->CreateRenderTargetView(bb, nullptr, &g_rtv);
        bb->Release();
    }
}

static bool CreateGraphics() {
    if (g_dev) return true;
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = g_hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd,
                                               &g_sc, &g_dev, &got, &g_ctx);
    if (FAILED(hr))
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, &g_sc,
                                           &g_dev, &got, &g_ctx);
    if (FAILED(hr)) { Log("D3D11 init failed 0x%08lx", hr); return false; }
    IDXGIFactory* f = nullptr;
    if (SUCCEEDED(g_sc->GetParent(__uuidof(IDXGIFactory), (void**)&f))) { f->MakeWindowAssociation(g_hwnd, DXGI_MWA_NO_ALT_ENTER); f->Release(); }
    CreateRTV();
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    return true;
}

static void ReleaseGraphics() {
    if (!g_dev) return;
    ImGui_ImplDX11_Shutdown();
    SafeRelease(g_rtv);
    if (g_ctx) { g_ctx->ClearState(); g_ctx->Flush(); }
    SafeRelease(g_sc);
    SafeRelease(g_ctx);
    SafeRelease(g_dev);
}

// ================================================================== fonts
static void LoadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    std::string fonts = ToUtf8(win) + "\\Fonts\\";
    auto exists = [](const std::string& p) { return GetFileAttributesW(FromUtf8(p).c_str()) != INVALID_FILE_ATTRIBUTES; };
    std::string icons = exists(fonts + "SegoeIcons.ttf") ? fonts + "SegoeIcons.ttf" : fonts + "segmdl2.ttf";
    std::string sym = fonts + "seguisym.ttf";
    auto addWithIcons = [&](const std::string& file) -> ImFont* {
        if (!exists(file)) return nullptr;
        ImFont* f = io.Fonts->AddFontFromFileTTF(file.c_str(), 17.0f);
        if (!f) return nullptr;
        ImFontConfig cfg;
        cfg.MergeMode = true;
        if (exists(icons)) {
            cfg.GlyphOffset = ImVec2(0, 2.5f);
            io.Fonts->AddFontFromFileTTF(icons.c_str(), 15.0f, &cfg);
        }
        if (exists(sym)) {
            ImFontConfig c2;
            c2.MergeMode = true;
            io.Fonts->AddFontFromFileTTF(sym.c_str(), 17.0f, &c2);
        }
        return f;
    };
    g_font = addWithIcons(fonts + "segoeui.ttf");
    if (!g_font) g_font = io.Fonts->AddFontDefault();
    g_fontBold = addWithIcons(fonts + "seguisb.ttf");
    if (!g_fontBold) g_fontBold = g_font;
    g_fontBig = addWithIcons(fonts + "seguibl.ttf");
    if (!g_fontBig) g_fontBig = g_fontBold;
}

static void RenderFrame() {
    if (g_resizeW && g_resizeH && g_sc) {
        SafeRelease(g_rtv);
        g_sc->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, 0);
        g_resizeW = g_resizeH = 0;
        CreateRTV();
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    UiFrame();
    if (UiWantsRestart() && !g_restartForUpdate) { g_restartForUpdate = true; PostMessageW(g_hwnd, WM_APP + 3, 0, 0); }
    ImGui::Render();
    const float clear[4] = {Col::bg.x, Col::bg.y, Col::bg.z, 1.0f};
    g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
    g_ctx->ClearRenderTargetView(g_rtv, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_sc->Present(0, 0);
}

// ================================================================== window procedure
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(h, msg, wp, lp)) return 1;
    if (msg == g_taskbarCreated && g_taskbarCreated) { TrayAdd(); return 0; }
    switch (msg) {
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                g_resizeW = LOWORD(lp);
                g_resizeH = HIWORD(lp);
                RECT rc;
                if (wp == SIZE_RESTORED && GetWindowRect(h, &rc)) { g_ui.winW = rc.right - rc.left; g_ui.winH = rc.bottom - rc.top; }
            }
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = (MINMAXINFO*)lp;
            mmi->ptMinTrackSize.x = (LONG)(900 * g_scale);
            mmi->ptMinTrackSize.y = (LONG)(600 * g_scale);
            return 0;
        }
        case WM_DPICHANGED: {
            ApplyStyle(HIWORD(wp) / 96.0f);
            RECT* r = (RECT*)lp;
            SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_TRAY:
            if (LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == WM_LBUTTONDBLCLK) {
                if (g_visible && !IsIconic(h)) HideToTray(); else ShowMain();
            } else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) {
                TrayMenu();
            }
            return 0;
        case WM_SHOWME: ShowMain(); return 0;
        case WM_APP + 3: DestroyWindow(h); return 0;  // quit to finish an update
        case WM_TIMER: SaveSettingsIfChanged(g_eng, g_ui); return 0;
        case WM_SYSCOMMAND:
            if ((wp & 0xfff0) == SC_KEYMENU) return 0;  // no ALT menu beep
            break;
        case WM_CLOSE:
            if (g_ui.closeToTray) { HideToTray(); return 0; }
            DestroyWindow(h);
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ================================================================== entry point
int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int) {
#ifndef LOUDMIX_UI_PREVIEW
    if (InstallIfNeeded()) return 0;  // moved into its own folder; that copy takes over
#endif
#ifdef LOUDMIX_UI_PREVIEW
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Loudmix.UiPreview");
    if (false) {
#elif defined(LOUDMIX_TEST_INSTANCE)
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Loudmix.TestInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
#else
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Loudmix.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
#endif
        HWND other = FindWindowW(kWndClass, nullptr);
        if (other) PostMessageW(other, WM_SHOWME, 0, 0);
        return 0;
    }
    bool startTray = wcsstr(GetCommandLineW(), L"--tray") != nullptr;
    bool justUpdated = wcsstr(GetCommandLineW(), L"--updated") != nullptr;
    LogInit(AppDataDir() + L"Loudmix.log");
    Log("Loudmix %s starting%s", APP_VERSION, justUpdated ? " (just updated)" : "");
    HANDLE cl = CreateThread(nullptr, 0, [](LPVOID) -> DWORD { UpdaterCleanup(); return 0; }, nullptr, 0, nullptr);
    if (cl) CloseHandle(cl);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    LoadSettings(g_eng, g_ui);
    ApplyStartWithWindows(g_ui.startWithWindows);  // also keeps the path current after a move
#ifndef LOUDMIX_UI_PREVIEW
    g_eng.Start();
#endif

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWndClass;
    RegisterClassExW(&wc);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    POINT pt = {0, 0};
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    UINT dpiX = 96, dpiY = 96;
    typedef HRESULT(WINAPI * PFN_GetDpiForMonitor)(HMONITOR, int, UINT*, UINT*);
    if (auto fn = (PFN_GetDpiForMonitor)(void*)GetProcAddress(LoadLibraryW(L"shcore.dll"), "GetDpiForMonitor")) fn(mon, 0, &dpiX, &dpiY);
    g_scale = dpiX / 96.0f;
    RECT work = {0, 0, 1920, 1080};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int w = g_ui.winW > 0 ? g_ui.winW : (int)(1220 * g_scale), hgt = g_ui.winH > 0 ? g_ui.winH : (int)(800 * g_scale);
    w = std::max(w, (int)(1100 * g_scale));  // 1.1's layout needs more room than 1.0's window
    hgt = std::max(hgt, (int)(700 * g_scale));
    w = std::min(w, (int)(work.right - work.left));
    hgt = std::min(hgt, (int)(work.bottom - work.top));
#ifdef LOUDMIX_UI_PREVIEW
    if (const char* pw = getenv("LOUDMIX_PREVIEW_W")) w = atoi(pw);
    if (const char* ph = getenv("LOUDMIX_PREVIEW_H")) hgt = atoi(ph);
#endif
    g_hwnd = CreateWindowExW(0, kWndClass, L"Loudmix", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, w, hgt, nullptr, nullptr, inst, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    COLORREF cap = RGB(0x0F, 0x11, 0x15), capText = RGB(0xE9, 0xEB, 0xF1);  // Windows 11: caption matches the sidebar
    DwmSetWindowAttribute(g_hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &cap, sizeof(cap));
    DwmSetWindowAttribute(g_hwnd, 36 /*DWMWA_TEXT_COLOR*/, &capText, sizeof(capText));
    g_scale = GetDpiForWindow(g_hwnd) / 96.0f;
    TrayAdd();
    SetTimer(g_hwnd, 1, 3000, nullptr);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ApplyStyle(g_scale);
    LoadFonts();
    ImGui_ImplWin32_Init(g_hwnd);
    UiInit(&g_eng, &g_ui, g_hwnd, justUpdated);

    if (startTray) {  // started with Windows
        g_visible = false;
        g_trayHintShown = true;
    } else {
#if defined(LOUDMIX_TEST_INSTANCE)
        ShowWindow(g_hwnd, SW_SHOWMINNOACTIVE);
#elif defined(LOUDMIX_UI_PREVIEW)
        ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
#else
        ShowWindow(g_hwnd, SW_SHOWDEFAULT);
#endif
        UpdateWindow(g_hwnd);
    }

    MSG msg;
    bool quit = false;
    while (!quit) {
        bool canDraw = g_visible && !IsIconic(g_hwnd);
        if (!canDraw) {  // hidden/minimized: sleep until a message arrives (0% CPU for the UI)
            if (GetMessageW(&msg, nullptr, 0, 0) <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            continue;
        }
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { quit = true; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quit || !g_visible || IsIconic(g_hwnd)) continue;
        if (!g_dev && !CreateGraphics()) break;
        RenderFrame();
        // ~60 fps while you interact, ~25 fps for the meters otherwise
        bool busy = UiBusy() || ImGui::IsAnyItemActive() || (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
        bool focused = GetForegroundWindow() == g_hwnd;
        MsgWaitForMultipleObjectsEx(0, nullptr, busy ? 15 : (focused ? 33 : 50), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }

    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    SaveSettingsIfChanged(g_eng, g_ui, true);
    g_eng.Stop();
    ReleaseGraphics();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    if (g_restartForUpdate && !UpdaterRelaunch()) Log("relaunch after update failed (%lu)", GetLastError());
    return 0;
}
