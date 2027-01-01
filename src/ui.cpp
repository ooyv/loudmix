// Loudmix - user interface
#include "ui.h"
#include "widgets.h"
#include "eqgraph.h"
#include "presets.h"
#include "updater.h"
#include "install.h"
#include "imgui_internal.h"
#include <shellapi.h>
#include <shlobj.h>
#include <thread>
#include <commdlg.h>
#include <cstdio>

// Segoe MDL2 Assets / Segoe Fluent Icons (ship with Windows 10/11)
#define I_MIC      ""
#define I_MUTE     ""
#define I_VOLUME   ""
#define I_HEADPH   ""
#define I_PLAY     ""
#define I_STOP     ""
#define I_DELETE   ""
#define I_ADD      ""
#define I_GLOBE    ""
#define I_GAME     ""
#define I_MUSIC    ""
#define I_WARN     ""
#define I_BOLT     ""
#define I_PEOPLE   ""
#define I_REFRESH  ""
#define I_KEY      ""
#define I_SETTINGS ""
#define I_EMOJI    ""
#define I_GRID     ""
#define I_EQ       ""
#define I_STAR     ""
#define I_STARFILL ""
#define I_SEARCH   ""
#define I_SAVE     ""
#define I_RECORD   ""
#define I_DOWNLOAD ""
#define I_PALETTE  ""
#define I_ROBOT    ""
#define I_INFO     ""
#define I_CHECK    ""
#define I_LOCK     ""
#define I_SYNC     ""
#define I_EDIT     "\xEE\x9C\x8F"

namespace {
Engine* E = nullptr;
UiPrefs* U = nullptr;
HWND g_hwnd = nullptr;

enum Page { PG_MIXER, PG_STUDIO, PG_FX, PG_EARRAPE, PG_SOUNDBOARD, PG_CLIPS, PG_HOTKEYS, PG_SETTINGS, PG_COUNT };
int g_page = PG_MIXER;

int g_capture = -1;  // hotkey being recorded: 0..HK_COUNT-1, or 1000 for a clip
std::shared_ptr<Clip> g_captureClip;
bool g_captureArmed = false;
std::vector<AudioAppInfo> g_appList;
std::vector<DevInfo> g_micDevs, g_outDevs;
int g_devVersionSeen = -1;
std::string g_toast;
double g_toastUntil = 0;
int g_selBand = 4;
int g_browseTab = 0;
char g_search[64] = "";
char g_saveName[48] = "";
bool g_restart = false;
double g_autoCheckAt = 0;
char g_repoEdit[128] = "";

float S(float v) { return v * g_scale; }
bool g_erHeld = false;
// right edge of the current window's content, as an x offset usable with SameLine()
float RightX() { ImGuiWindow* w = ImGui::GetCurrentWindow(); return w->WorkRect.Max.x - w->Pos.x + w->Scroll.x; }
void Toast(const std::string& s) { g_toast = s; g_toastUntil = ImGui::GetTime() + 4.5; }
std::string Repo() { return U->updateRepo.empty() ? std::string(LOUDMIX_UPDATE_REPO) : U->updateRepo; }

const char* AppIcon(const std::wstring& exe) {
    static const wchar_t* browsers[] = {L"brave", L"chrome", L"firefox", L"msedge", L"opera", L"vivaldi", L"arc", L"zen"};
    static const wchar_t* music[] = {L"spotify", L"music", L"itunes", L"vlc", L"foobar", L"aimp", L"winamp", L"tidal", L"deezer", L"mpc", L"potplayer"};
    for (auto* b : browsers) if (exe.find(b) != std::wstring::npos) return I_GLOBE;
    for (auto* m : music) if (exe.find(m) != std::wstring::npos) return I_MUSIC;
    return I_GAME;
}
bool IsVoiceChatApp(const std::wstring& exe) {
    static const wchar_t* vc[] = {L"discord", L"teamspeak", L"ts3client", L"mumble", L"skype", L"zoom", L"teams", L"guilded", L"element", L"telegram", L"whatsapp"};
    for (auto* v : vc) if (exe.find(v) != std::wstring::npos) return true;
    return false;
}

static float g_presetBtnW[3] = {0, 0, 0};
static int g_presetBtnRows = 1;
static bool g_cableGuide = false;  // "Get the virtual mic" guide (builds without the bundled pack)

void InstallCable(const char* okMsg) {
    if (!VbCableBundled()) { g_cableGuide = true; return; }
    std::string err;
    if (LaunchVbCableSetup(g_hwnd, err)) Toast(okMsg);
    else Toast(err);
}

static void DrawCableGuide() {
    if (g_cableGuide) { ImGui::OpenPopup("Get the virtual mic"); g_cableGuide = false; }
    ImGui::SetNextWindowSize(ImVec2(S(560), 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Get the virtual mic", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) return;
    if (E->cableInstalled) {
        ImGui::TextColored(Col::green, I_CHECK "  VB-CABLE is installed. You're ready.");
        ImGui::Dummy(ImVec2(0, S(4)));
    }
    ImGui::TextWrapped("Loudmix sends your sound through VB-CABLE, a free virtual audio driver made by VB-Audio Software. "
                       "You install it once, from VB-Audio's own website:");
    ImGui::Dummy(ImVec2(0, S(4)));
    ImGui::TextWrapped("1. Click \"Open download page\" and download the VB-CABLE Driver Pack (a .zip file).");
    ImGui::TextWrapped("2. Unzip it, right-click VBCABLE_Setup_x64.exe and choose \"Run as administrator\", then click \"Install Driver\".");
    ImGui::TextWrapped("3. Restart your PC. Loudmix finds the virtual mic by itself.");
    ImGui::Dummy(ImVec2(0, S(4)));
    Dim("VB-CABLE is donationware by VB-Audio Software (www.vb-cable.com). All participations are welcome.");
    ImGui::Dummy(ImVec2(0, S(6)));
    if (AccentButton(I_PEOPLE "  Open download page", ImVec2(S(230), 0))) OpenVbCablePage();
    ImGui::SameLine();
    if (GhostButton("Close", ImVec2(S(120), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// ------------------------------------------------------------------ hotkey recording
void StartCapture(int which, std::shared_ptr<Clip> clip = nullptr) {
    g_capture = which;
    g_captureClip = clip;
    g_captureArmed = false;
}

void PollCapture() {
    if (g_capture < 0) return;
    bool anyDown = false;
    int got = 0;
    for (int vk = 1; vk < 255; vk++) {
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_LCONTROL ||
            vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU || vk == VK_LWIN || vk == VK_RWIN)
            continue;
        if (KeyDown(vk)) { anyDown = true; if (!got && vk != VK_LBUTTON && vk != VK_RBUTTON) got = vk; }
    }
    if (!g_captureArmed) { if (!anyDown) g_captureArmed = true; return; }
    if (!got) return;
    uint32_t h = 0;
    if (got == VK_ESCAPE) { g_capture = -1; return; }
    if (got != VK_BACK && got != VK_DELETE) h = HkPack(got, KeyDown(VK_CONTROL), KeyDown(VK_SHIFT), KeyDown(VK_MENU));
    if (g_capture == 1000 && g_captureClip) g_captureClip->hotkey = h;
    else if (g_capture < HK_COUNT) E->hk[g_capture] = h;
    g_capture = -1;
    g_captureClip.reset();
}

void HotkeyButton(const char* id, uint32_t value, int which, std::shared_ptr<Clip> clip = nullptr, float width = 0) {
    bool rec = (g_capture == which) && (which != 1000 || g_captureClip == clip);
    std::string label = rec ? std::string("Press a key...") : (std::string(I_KEY "  ") + HotkeyName(value));
    label += "##";
    label += id;
    ImVec4 a = Acc1();
    if (rec) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(a.x, a.y, a.z, 0.45f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(a.x, a.y, a.z, 0.55f));
    }
    if (ImGui::Button(label.c_str(), ImVec2(width, 0))) {
        if (rec) g_capture = -1;
        else StartCapture(which, clip);
    }
    if (rec) ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("Click, then press the key (you can hold Ctrl/Shift/Alt).\nEsc cancels, Backspace clears.");
}

// ------------------------------------------------------------------ shared bits
void PageHeader(const char* title, const char* subtitle) {
    ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.75f);
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    if (subtitle) Dim("%s", subtitle);
    ImGui::Dummy(ImVec2(0, S(4)));
}

void LabeledSlider(const char* label, const char* id, std::atomic<float>& v, float lo, float hi, const char* fmt, float mul,
                   float def, float meter = -1, bool* changed = nullptr) {
    ImGui::TextColored(Col::dim, "%s", label);
    if (CoolSliderA(id, v, lo, hi, fmt, mul, def, meter) && changed) *changed = true;
}

bool Segmented(const char* id, int* v, const char* const* labels, int n, float width = 0) {
    ImGui::PushID(id);
    float w = width > 0 ? width : ImGui::GetContentRegionAvail().x;
    float bw = (w - S(4) * (n - 1)) / n;
    bool changed = false;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p0.x - S(3), p0.y - S(3)), ImVec2(p0.x + w + S(3), p0.y + ImGui::GetFrameHeight() + S(3)),
                                              U32(Col::bg), S(10));
    for (int i = 0; i < n; i++) {
        if (i) ImGui::SameLine(0, S(4));
        ImGui::PushID(i);
        if (*v == i) {
            if (AccentButton(labels[i], ImVec2(bw, 0))) {}
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            if (ImGui::Button(labels[i], ImVec2(bw, 0))) { *v = i; changed = true; }
            ImGui::PopStyleColor();
        }
        ImGui::PopID();
    }
    ImGui::PopID();
    return changed;
}

bool BeginGrid(const char* id, int cols) {
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(S(6), S(6)));
    bool r = ImGui::BeginTable(id, cols, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoPadOuterX);
    if (!r) ImGui::PopStyleVar();
    return r;
}
void EndGrid() { ImGui::EndTable(); ImGui::PopStyleVar(); }

void MiniCurve(ImDrawList* dl, ImVec2 a, ImVec2 b, const EqBandDef* bands, ImVec4 col) {
    Biquad bq[kBands];
    bool act[kBands];
    for (int i = 0; i < kBands; i++) { act[i] = BandActive(bands[i]); if (act[i]) DesignBand(bq[i], bands[i]); }
    const int N = 48;
    ImVec2 pts[N];
    float h = b.y - a.y, mid = a.y + h * 0.5f;
    for (int i = 0; i < N; i++) {
        float t = (float)i / (N - 1);
        float f = 20.0f * powf(1000.0f, t), db = 0;
        for (int k = 0; k < kBands; k++) if (act[k]) db += bq[k].MagDb(f);
        pts[i] = ImVec2(a.x + (b.x - a.x) * t, mid - Clamp(db, -15.0f, 15.0f) / 15.0f * h * 0.5f);
    }
    dl->AddLine(ImVec2(a.x, mid), ImVec2(b.x, mid), IM_COL32(255, 255, 255, 18));
    dl->AddPolyline(pts, N, U32(col), S(1.8f));
}

void MarkPresetModified() { U->presetModified = true; }

void ApplyNamedPreset(const MicPreset& p) {
    ApplyPreset(*E, p);
    U->currentPreset = p.name;
    U->presetModified = false;
    Toast("Preset: " + p.name);
}

bool IsFav(const std::string& name) {
    for (auto& f : U->favs) if (f == name) return true;
    return false;
}
void ToggleFav(const std::string& name) {
    for (auto& f : U->favs) if (f == name) { f.clear(); return; }
    for (auto& f : U->favs) if (f.empty()) { f = name; return; }
    Toast("All 9 favorite slots are full. Remove one first.");
}
int FavCount() { int n = 0; for (auto& f : U->favs) if (!f.empty()) n++; return n; }

// ------------------------------------------------------------------ sidebar
bool NavItem(const char* icon, const char* label, bool active, const char* badge = nullptr) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    float wdt = ImGui::GetContentRegionAvail().x, h = S(40);
    ImVec2 p = w->DC.CursorPos;
    ImGui::PushID(label);
    bool clicked = ImGui::InvisibleButton("nav", ImVec2(wdt, h));
    bool hov = ImGui::IsItemHovered();
    ImGui::PopID();
    ImDrawList* dl = w->DrawList;
    ImVec4 a1 = Acc1();
    if (active) {
        int v0 = dl->VtxBuffer.Size;
        dl->AddRectFilled(p, ImVec2(p.x + wdt, p.y + h), IM_COL32_WHITE, S(10));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, p, ImVec2(p.x + wdt, p.y), U32(a1, 0.28f), U32(Acc2(), 0.06f));
        dl->AddRectFilled(ImVec2(p.x, p.y + S(10)), ImVec2(p.x + S(3), p.y + h - S(10)), U32(a1), S(2));
    } else if (hov) {
        dl->AddRectFilled(p, ImVec2(p.x + wdt, p.y + h), U32(Col::card), S(10));
    }
    float ty = p.y + (h - ImGui::GetFontSize()) * 0.5f;
    dl->AddText(ImVec2(p.x + S(16), ty), U32(active ? Lerp4(a1, ImVec4(1, 1, 1, 1), 0.3f) : Col::dim), icon);
    ImGui::PushFont(g_fontBold, 0.0f);
    dl->AddText(ImVec2(p.x + S(46), ty), U32(active ? Col::text : Lerp4(Col::dim, Col::text, 0.35f)), label);
    ImGui::PopFont();
    if (badge) {
        ImVec2 ts = ImGui::CalcTextSize(badge);
        ImVec2 b0(p.x + wdt - ts.x - S(22), p.y + (h - ts.y) / 2 - S(2)), b1(p.x + wdt - S(8), p.y + (h + ts.y) / 2 + S(2));
        dl->AddRectFilled(b0, b1, U32(Col::red), S(8));
        dl->AddText(ImVec2(b0.x + S(7), b0.y + S(2)), IM_COL32_WHITE, badge);
    }
    return clicked;
}

void DrawEarrapeButton(float width, float height) {
    Params& p = E->p;
    bool on = p.EarrapeOn();
    float t = (float)ImGui::GetTime();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImVec2 pos = w->DC.CursorPos;
    ImGui::InvisibleButton("##earrape", ImVec2(width, height));
    bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    if (act) g_erHeld = true;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) p.earrapeToggle = !p.earrapeToggle;
    ImDrawList* dl = w->DrawList;
    ImVec2 end(pos.x + width, pos.y + height);
    float r = S(12);
    if (on) {
        float pulse = 0.5f + 0.5f * sinf(t * 12.0f);
        dl->AddRectFilled(ImVec2(pos.x - S(4), pos.y - S(4)), ImVec2(end.x + S(4), end.y + S(4)), U32(Col::red, 0.15f + 0.25f * pulse), r + S(4));
    }
    int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(pos, end, IM_COL32_WHITE, r);
    ImVec4 c0 = on ? HexCol(0xFF2D55) : (hov ? HexCol(0x5A1E2E) : HexCol(0x3A1622));
    ImVec4 c1 = on ? HexCol(0xFF8A00) : (hov ? HexCol(0x4A1A40) : HexCol(0x2A1430));
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, pos, end, U32(c0), U32(c1));
    if (!on) dl->AddRect(pos, end, U32(Col::red, 0.45f), r, S(1.2f));
    ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.15f);
    const char* label = p.earrapeToggle ? I_BOLT " LOCKED" : I_BOLT " EARRAPE";
    ImVec2 ts = ImGui::CalcTextSize(label);
    float shake = on ? sinf(t * 70.0f) * S(1.2f) : 0.0f;
    dl->AddText(ImVec2(pos.x + (width - ts.x) / 2 + shake, pos.y + (height - ts.y) / 2), IM_COL32_WHITE, label);
    ImGui::PopFont();
    if (hov && !act)
        ImGui::SetTooltip("Hold to blast your mic. Right-click to lock it on/off.\nModes and power are on the EARRAPE page.");
}

void DrawSidebar(float width) {
    Params& p = E->p;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Col::side);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(16)));
    ImGui::BeginChild("##side", ImVec2(width, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 c = ImGui::GetCursorScreenPos();
    float logo = S(38);
    DrawLogoMark(dl, ImVec2(c.x + logo / 2 + S(4), c.y + logo / 2), logo);
    ImGui::SetCursorScreenPos(ImVec2(c.x + logo + S(14), c.y + S(1)));
    ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.35f);
    ImGui::TextColored(Acc1(), "LOUD");
    ImGui::SameLine(0, 0);
    ImGui::TextUnformatted("MIX");
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(c.x, c.y + logo + S(18)));

    UpdateStatus us = UpdaterGet();
    const char* upBadge = (us.state == UP_AVAILABLE || us.state == UP_READY) ? "NEW" : nullptr;
    struct { const char* icon; const char* label; } nav[PG_COUNT] = {
        {I_VOLUME, "Mixer"}, {I_EQ, "Mic Studio"}, {I_EMOJI, "Voice FX"}, {I_BOLT, "EARRAPE"}, {I_GRID, "Soundboard"}, {I_RECORD, "Clips"}, {I_KEY, "Hotkeys"}, {I_SETTINGS, "Settings"}};
    for (int i = 0; i < PG_COUNT; i++)
        if (NavItem(nav[i].icon, nav[i].label, g_page == i, i == PG_SETTINGS ? upBadge : nullptr)) g_page = i;

    // bottom: mic status, mute, earrape
    float bottomH = S(196);
    float avail = ImGui::GetContentRegionAvail().y;
    if (avail > bottomH) ImGui::Dummy(ImVec2(0, avail - bottomH));
    float wdt = ImGui::GetContentRegionAvail().x;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, Col::card);
    ImGui::BeginChild("##micstat", ImVec2(wdt, S(92)), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    const char* st;
    ImVec4 sc;
    if (p.micMute) { st = "Muted"; sc = Col::red; }
    else if (p.micMode == MM_PTT && !p.pttHeld) { st = "Push-to-talk"; sc = Col::dim; }
    else if (p.talking) { st = "Talking"; sc = Col::green; }
    else { st = "Mic on"; sc = Col::dim; }
    ImGui::TextColored(sc, I_MIC);
    ImGui::SameLine();
    ImGui::TextUnformatted(st);
    ImGui::SameLine(RightX() - ImGui::GetFrameHeight());
    if (IconButton(p.micMute ? I_MUTE : I_MIC, "sidemute", p.micMute ? "Unmute mic" : "Mute mic", p.micMute, Col::red)) p.micMute = !p.micMute;
    ImVec2 m0 = ImGui::GetCursorScreenPos();
    float mn = MeterNorm(&p.micLevel, p.micLevel);
    MeterBar(m0, ImVec2(m0.x + ImGui::GetContentRegionAvail().x, m0.y + S(5)), mn);
    ImGui::Dummy(ImVec2(0, S(9)));
    if (E->friendsOk) ImGui::TextColored(Col::green, I_PEOPLE "  Virtual mic live");
    else {
        ImGui::TextColored(Col::warn, I_WARN);
        ImGui::SameLine();
        if (ImGui::SmallButton(E->cableInstalled ? "Virtual mic off" : "Install virtual mic")) {
            if (E->cableInstalled) g_page = PG_SETTINGS;
            else InstallCable("In the VB-CABLE window click \"Install Driver\". Restart your PC if it asks.");
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, S(4)));
    DrawEarrapeButton(wdt, S(58));
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ------------------------------------------------------------------ update banner
void DrawUpdateBanner() {
    UpdateStatus us = UpdaterGet();
    if (us.state != UP_AVAILABLE && us.state != UP_DOWNLOADING && us.state != UP_READY) return;
    ImVec4 a = Acc1();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(a.x, a.y, a.z, 0.14f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16), S(10)));
    ImGui::BeginChild("##upd", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(a, I_DOWNLOAD);
    ImGui::SameLine();
    if (us.state == UP_AVAILABLE) {
        ImGui::Text("Loudmix %s is out. Update in place - your settings, apps and sounds are kept.", us.latest.c_str());
        ImGui::SameLine(RightX() - S(130));
        if (AccentButton("Update now", ImVec2(S(130), 0))) UpdaterInstall();
    } else if (us.state == UP_DOWNLOADING) {
        ImGui::Text("Downloading Loudmix %s...  %.0f%%", us.latest.c_str(), us.progress * 100);
    } else {
        ImGui::Text("Loudmix %s is installed. Restart to use it.", us.latest.c_str());
        ImGui::SameLine(RightX() - S(130));
        if (AccentButton("Restart now", ImVec2(S(130), 0))) g_restart = true;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ================================================================== MIXER
void SourceRow(const char* icon, ImVec4 iconCol, const char* name, const char* status, ImVec4 statusCol) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float r = S(19);
    ImVec2 c(p.x + r, p.y + r + S(2));
    dl->AddCircleFilled(c, r, U32(iconCol, 0.16f), 32);
    ImVec2 ts = ImGui::CalcTextSize(icon);
    dl->AddText(ImVec2(c.x - ts.x / 2, c.y - ts.y / 2 + S(1)), U32(iconCol), icon);
    ImGui::SetCursorScreenPos(ImVec2(p.x + r * 2 + S(12), p.y));
    ImGui::BeginGroup();
    ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::TextUnformatted(name);
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, statusCol);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + S(170));
    ImGui::TextUnformatted(status);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::EndGroup();
}

void DrawMixer() {
    Params& p = E->p;
    std::vector<std::shared_ptr<AppSource>> apps;
    std::wstring micName;
    {
        LockS l(E->lock);
        apps = E->apps;
        micName = E->micName;
    }
    PageHeader("Mixer", "Pick what your friends hear. FRIENDS = their volume, YOU = your own. They are independent.");

    CardBegin("##sources", nullptr);
    ImGuiTableFlags tf = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(S(10), S(12)));
    ImGui::PushStyleColor(ImGuiCol_TableBorderLight, Col::border);
    if (ImGui::BeginTable("src", 4, tf)) {
        ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthFixed, S(250));
        ImGui::TableSetupColumn("Friends", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("You", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, S(82));
        ImGui::TableNextRow();
        ImGui::TableNextColumn(); SmallCaps("SOURCE");
        ImGui::TableNextColumn(); SmallCaps(I_PEOPLE "  FRIENDS HEAR");
        ImGui::TableNextColumn(); SmallCaps(I_HEADPH "  YOU HEAR");
        ImGui::TableNextColumn();

        // microphone
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        std::string ms = E->micOk ? ToUtf8(micName) : std::string("no microphone found");
        SourceRow(I_MIC, Acc1(), "Microphone", ms.c_str(), Col::dim);
        float micMeter = MeterNorm(&p.micLevel, p.micLevel);
        ImGui::TableNextColumn();
        CoolSliderA("##micF", p.micFriends, 0, 2, "%.0f%%", 100, 1.0f, micMeter);
        ImGui::TableNextColumn();
        CoolSliderA("##micM", p.micMe, 0, 2, "%.0f%%", 100, 0.0f);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Hear yourself (sidetone). Keep at 0%% if you don't want it.");
        ImGui::TableNextColumn();
        if (IconButton(p.micMute ? I_MUTE : I_MIC, "micmute", p.micMute ? "Unmute mic" : "Mute mic", p.micMute, Col::red)) p.micMute = !p.micMute;

        for (auto& a : apps) {
            if (a->removed) continue;
            ImGui::PushID(a.get());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            int st = a->state;
            const char* status;
            ImVec4 sc;
            if (st == 1 && a->winMuted) { status = "Muted in Windows - friends hear nothing"; sc = Col::warn; }
            else if (st == 1) { status = "Live"; sc = Col::green; }
            else if (st == 2) { status = "Can't capture this app"; sc = Col::red; }
            else if (a->dedicated) { status = "Window closed"; sc = Col::dim; }
            else { status = "Not running - connects when it starts"; sc = Col::dim; }
            if (a->dedicated && st == 1 && !a->winMuted) status = "Live - only this window goes to friends";
            std::string nm = ToUtf8(a->display) + (a->dedicated ? " - own window" : "");
            SourceRow(AppIcon(a->exe), Acc2(), nm.c_str(), status, sc);
            if (a->dedicated) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(50));
                if (ImGui::SmallButton(st == 0 ? I_ADD " Open window" : I_ADD " New window")) {
                    if (!LaunchBrowserWindow(a->exe)) Toast("Couldn't start " + ToUtf8(a->display) + ". Is it installed?");
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                    ImGui::SetTooltip("Loudmix's own %s window. Only what plays here goes to your mic.\nIt has its own profile: sign in there once if a site needs it.", nm.c_str());
            }
            float m = MeterNorm(a.get(), a->level);
            ImGui::TableNextColumn();
            CoolSliderA("##f", a->friends, 0, 2, "%.0f%%", 100, 1.0f, a->mute ? 0.0f : m);
            ImGui::TableNextColumn();
            if (CoolSliderA("##m", a->me, 0, 1, "%.0f%%", 100, 1.0f)) a->meDirty = true;
            ImGui::TableNextColumn();
            if (IconButton(a->mute ? I_MUTE : I_VOLUME, "am", a->mute ? "Friends can't hear this app (click to unmute)" : "Mute this app for friends", a->mute, Col::red))
                a->mute = !a->mute;
            ImGui::SameLine(0, S(6));
            if (IconButton(I_DELETE, "rm", "Remove from mix")) E->RemoveApp(a);
            ImGui::PopID();
        }

        // soundboard
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        SourceRow(I_GRID, Col::warn, "Soundboard", "sounds from the Soundboard page", Col::dim);
        float sbm = MeterNorm(&p.sbLevel, p.sbLevel);
        ImGui::TableNextColumn();
        CoolSliderA("##sbF", p.sbFriends, 0, 2, "%.0f%%", 100, 1.0f, sbm);
        ImGui::TableNextColumn();
        CoolSliderA("##sbM", p.sbMe, 0, 2, "%.0f%%", 100, 1.0f);
        ImGui::TableNextColumn();
        ImGui::EndTable();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::Dummy(ImVec2(0, S(2)));
    if (AccentButton(I_ADD "  Add app (browser, Spotify, a game...)")) {
        g_appList = ListAudioApps(true);
        ImGui::OpenPopup("Add an app");
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Col::dim, "Its sound goes into your mic. You still hear it normally.");

#ifdef LOUDMIX_UI_PREVIEW
    static bool previewPicker = getenv("LOUDMIX_PREVIEW_PICKER") != nullptr;
    if (previewPicker) { previewPicker = false; g_appList = ListAudioApps(true); ImGui::OpenPopup("Add an app"); }
#endif
    ImGui::SetNextWindowSize(ImVec2(S(500), S(460)), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Add an app", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        if (GhostButton(I_REFRESH "  Refresh")) g_appList = ListAudioApps(true);
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(Col::dim, "Apps playing sound are listed first.");
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(Col::dim, "Browser? Pick " I_ADD " Own window to send just one separate window to your mic. Your other browser windows and tabs stay private.");
        ImGui::PopTextWrapPos();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, Col::bg);
        ImGui::BeginChild("list", ImVec2(0, -(ImGui::GetFrameHeightWithSpacing() + S(4))), ImGuiChildFlags_AlwaysUseWindowPadding);
        bool header2 = false;
        if (!g_appList.empty() && g_appList[0].playing) SmallCaps("PLAYING SOUND NOW", Col::green);
        for (size_t i = 0; i < g_appList.size(); i++) {
            auto& info = g_appList[i];
            if (!info.playing && !header2) { header2 = true; SmallCaps("OTHER OPEN APPS"); }
            ImGui::PushID((int)i);
            std::string label = std::string(AppIcon(info.exe)) + "   " + ToUtf8(info.display);
            const bool browser = IsBrowserExe(info.exe);
            if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_AllowOverlap, ImVec2(0, S(26)))) {
                E->AddApp(info.exe, info.display);
                ImGui::CloseCurrentPopup();
            }
            if (browser && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Every %s window and tab goes to your mic.", ToUtf8(info.display).c_str());
            ImGui::SameLine();
            ImGui::TextColored(Col::dim, "%s", browser ? "whole browser" : ToUtf8(info.exe).c_str());
            if (browser) {
                const char* ow = I_ADD " Own window";
                float bw = ImGui::CalcTextSize(ow).x + ImGui::GetStyle().FramePadding.x * 2;
                ImGui::SameLine(RightX() - bw);
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + S(2));
                if (ImGui::SmallButton(ow)) {
                    E->AddApp(info.exe, info.display, true);
                    if (!LaunchBrowserWindow(info.exe)) Toast("Couldn't start " + ToUtf8(info.display) + ".");
                    ImGui::CloseCurrentPopup();
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                    ImGui::SetTooltip("Opens a separate %s window just for Loudmix.\nOnly what plays in it goes to your mic.", ToUtf8(info.display).c_str());
            }
            if (IsVoiceChatApp(info.exe)) { ImGui::SameLine(); ImGui::TextColored(Col::warn, I_WARN " friends would hear themselves"); }
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        if (GhostButton("Cancel", ImVec2(S(120), 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    CardEnd();

    ImGui::Dummy(ImVec2(0, S(4)));
    if (BeginGrid("masters", 2)) {
        ImGui::TableNextColumn();
        CardBegin("##fm", "Everything friends hear", nullptr, I_PEOPLE);
        CoolSliderA("##fmv", p.friendsMaster, 0, 2, "%.0f%%", 100, 1.0f, MeterNorm(&p.friendsLevel, p.friendsLevel));
        CardEnd();
        ImGui::TableNextColumn();
        CardBegin("##mm", "Everything Loudmix plays to you", nullptr, I_HEADPH);
        CoolSliderA("##mmv", p.meMaster, 0, 2, "%.0f%%", 100, 1.0f, MeterNorm(&p.meLevel, p.meLevel));
        CardEnd();
        EndGrid();
    }
}

// ================================================================== MIC STUDIO
void DrawSaveModal() {
    ImGui::SetNextWindowSize(ImVec2(S(380), 0), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Save preset", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(Col::dim, "Saves the current EQ, compressor and pitch.");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(S(340));
        bool enter = ImGui::InputTextWithHint("##pn", "Preset name", g_saveName, sizeof(g_saveName), ImGuiInputTextFlags_EnterReturnsTrue);
        std::string name = g_saveName;
        while (!name.empty() && name.back() == ' ') name.pop_back();
        MicPreset* existing = name.empty() ? nullptr : FindPreset(name);
        bool clash = existing && existing->builtin;
        if (clash) ImGui::TextColored(Col::warn, "That name belongs to a built-in preset.");
        else if (existing) ImGui::TextColored(Col::dim, "Overwrites your preset with this name.");
        ImGui::BeginDisabled(name.empty() || clash);
        if (AccentButton("Save", ImVec2(S(120), 0)) || (enter && !name.empty() && !clash)) {
            MicPreset pr = CaptureCurrent(*E, name);
            if (existing) *existing = pr;
            else Presets().push_back(pr);
            U->currentPreset = name;
            U->presetModified = false;
            Toast("Saved preset \"" + name + "\"");
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (GhostButton("Cancel", ImVec2(S(120), 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

bool PresetCard(MicPreset& pr, float w, float h) {
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    ImDrawList* dl = win->DrawList;
    ImVec2 p = win->DC.CursorPos;
    ImGui::PushID(pr.name.c_str());
    ImGui::SetNextItemAllowOverlap();
    bool clicked = ImGui::InvisibleButton("card", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered();
    bool current = pr.name == U->currentPreset;
    ImVec2 e(p.x + w, p.y + h);
    dl->AddRectFilled(p, e, U32(hov ? Col::card2 : Col::card), S(12));
    if (current) dl->AddRect(p, e, U32(Acc1()), S(12), S(2));
    MiniCurve(dl, ImVec2(p.x + S(14), p.y + h - S(48)), ImVec2(e.x - S(14), e.y - S(12)), pr.bands, current ? Acc1() : Lerp4(Acc2(), Col::dim, 0.3f));
    ImGui::PushFont(g_fontBold, 0.0f);
    dl->PushClipRect(p, ImVec2(e.x - S(40), e.y), true);
    dl->AddText(ImVec2(p.x + S(14), p.y + S(12)), U32(Col::text), pr.name.c_str());
    dl->PopClipRect();
    ImGui::PopFont();
    dl->PushClipRect(p, ImVec2(e.x - S(10), e.y), true);
    std::string sub = pr.desc;
    if (pr.pitch != 0) { char b[24]; snprintf(b, sizeof(b), "  (%+.0f st)", pr.pitch); sub += b; }
    dl->AddText(ImVec2(p.x + S(14), p.y + S(34)), U32(Col::dim), sub.c_str());
    dl->PopClipRect();
    if (!pr.builtin) {
        const char* tag = "MINE";
        ImVec2 ts = ImGui::CalcTextSize(tag);
        dl->AddRectFilled(ImVec2(p.x + S(14), p.y + S(56)), ImVec2(p.x + S(22) + ts.x, p.y + S(58) + ts.y), U32(Acc2(), 0.25f), S(5));
        dl->AddText(ImVec2(p.x + S(18), p.y + S(57)), U32(Acc2()), tag);
    }
    // star
    bool fav = IsFav(pr.name);
    float bs = S(28);
    ImGui::SetCursorScreenPos(ImVec2(e.x - bs - S(8), p.y + S(8)));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, fav ? Col::warn : Col::dim);
    if (ImGui::Button(fav ? I_STARFILL "##fav" : I_STAR "##fav", ImVec2(bs, bs))) ToggleFav(pr.name);
    ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(fav ? "Remove from favorites" : "Add to favorites");
    bool deleted = false;
    if (!pr.builtin) {
        ImGui::SetCursorScreenPos(ImVec2(e.x - bs - S(8), p.y + S(8) + bs));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, Col::dim);
        if (ImGui::Button(I_DELETE "##del", ImVec2(bs, bs))) deleted = true;
        ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Delete this preset");
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h));
    ImGui::PopID();
    if (deleted) {
        std::string n = pr.name;
        for (auto& f : U->favs) if (f == n) f.clear();
        auto& v = Presets();
        for (size_t i = 0; i < v.size(); i++) if (v[i].name == n && !v[i].builtin) { v.erase(v.begin() + i); break; }
        if (U->currentPreset == n) U->presetModified = true;
        Toast("Deleted \"" + n + "\"");
        return false;
    }
    if (clicked) ApplyNamedPreset(pr);
    return clicked;
}

void DrawBrowseModal() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x * 0.82f, vp->WorkSize.y * 0.84f), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, Col::bg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(22), S(18)));
    bool open = true;
    if (ImGui::BeginPopupModal("Browse presets", &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.5f);
        ImGui::TextUnformatted("Browse presets");
        ImGui::PopFont();
        ImGui::SameLine(RightX() - ImGui::GetFrameHeight());
        if (IconButton("", "close", "Close")) ImGui::CloseCurrentPopup();
        auto& all = Presets();
        int nBuilt = 0, nMine = 0;
        for (auto& p : all) (p.builtin ? nBuilt : nMine)++;
        if (Pill("All", g_browseTab == 0, (int)all.size())) g_browseTab = 0;
        ImGui::SameLine();
        if (Pill("Built-in", g_browseTab == 1, nBuilt)) g_browseTab = 1;
        ImGui::SameLine();
        if (Pill("Favorites", g_browseTab == 2, FavCount())) g_browseTab = 2;
        ImGui::SameLine();
        if (Pill("My presets", g_browseTab == 3, nMine)) g_browseTab = 3;
        ImGui::SameLine(0, S(20));
        ImGui::SetNextItemWidth(S(220));
        ImGui::InputTextWithHint("##search", I_SEARCH "  Search", g_search, sizeof(g_search));
        ImGui::SameLine(RightX() - S(170));
        if (AccentButton(I_ADD "  Save current", ImVec2(S(170), 0))) {
            snprintf(g_saveName, sizeof(g_saveName), "%s", U->presetModified || FindPreset(U->currentPreset) == nullptr ? "My preset" : U->currentPreset.c_str());
            ImGui::OpenPopup("Save preset");
        }
        DrawSaveModal();
        ImGui::Dummy(ImVec2(0, S(4)));
        ImGui::BeginChild("##grid", ImVec2(0, 0));
        std::string q = g_search;
        for (auto& ch : q) ch = (char)tolower((unsigned char)ch);
        float avail = ImGui::GetContentRegionAvail().x, sp = S(12);
        int cols = std::max(1, (int)((avail + sp) / (S(220) + sp)));
        float cw = (avail - sp * (cols - 1)) / cols, ch = S(130);
        int col = 0, shown = 0;
        std::vector<std::string> names;  // copy: a card may delete itself
        for (auto& p : all) names.push_back(p.name);
        for (auto& n : names) {
            MicPreset* p = FindPreset(n);
            if (!p) continue;
            if (g_browseTab == 1 && !p->builtin) continue;
            if (g_browseTab == 2 && !IsFav(p->name)) continue;
            if (g_browseTab == 3 && p->builtin) continue;
            if (!q.empty()) {
                std::string ln = p->name + " " + p->desc;
                for (auto& c : ln) c = (char)tolower((unsigned char)c);
                if (ln.find(q) == std::string::npos) continue;
            }
            if (col) ImGui::SameLine(0, sp);
            if (PresetCard(*p, cw, ch)) ImGui::CloseCurrentPopup();
            col = (col + 1) % cols;
            shown++;
        }
        if (!shown) {
            ImGui::Dummy(ImVec2(0, S(30)));
            Dim(g_browseTab == 2 ? "No favorites yet. Click the star on any preset." :
                g_browseTab == 3 ? "You haven't saved a preset yet. Tune the EQ, then press \"Save current\"." : "Nothing matches your search.");
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// Natural height of the current card so far, and padding so it ends exactly at `target` px tall.
static float CardNaturalH() { return ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y + ImGui::GetStyle().WindowPadding.y; }
static void PadCardTo(float target) {
    float h = target - CardNaturalH() - ImGui::GetStyle().ItemSpacing.y;
    if (h > 0.5f) ImGui::Dummy(ImVec2(0, h));
}

void DrawPresetCard(float padTo, float* naturalH) {
    Params& p = E->p;
    CardBegin("##preset", "Voice preset", nullptr, I_MIC);
    ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.45f);
    ImGui::TextUnformatted(U->currentPreset.c_str());
    ImGui::PopFont();
    if (U->presetModified) { ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextColored(Col::warn, "(edited)"); }
    if (MicPreset* cur = FindPreset(U->currentPreset)) Dim("%s", cur->desc.c_str());
    ImGui::Dummy(ImVec2(0, S(2)));
    {
        const char* lb[3] = {I_GRID "  Browse presets", I_SAVE "  Save", I_REFRESH "  Reset"};
        const float fp = ImGui::GetStyle().FramePadding.x * 2, gap = S(6), rowW = ImGui::GetContentRegionAvail().x;
        float nat[3], sum = gap * 2;
        for (int i = 0; i < 3; i++) { nat[i] = ImGui::CalcTextSize(lb[i]).x + fp + S(8); sum += nat[i]; }
        g_presetBtnW[0] = g_presetBtnW[1] = g_presetBtnW[2] = 0;
        if (sum <= rowW) {  // one row, stretched to the card width
            float extra = (rowW - sum) / 3;
            for (int i = 0; i < 3; i++) g_presetBtnW[i] = nat[i] + extra;
            g_presetBtnRows = 1;
        } else {            // Browse on its own row, Save + Reset share the next
            g_presetBtnW[0] = rowW;
            g_presetBtnW[1] = g_presetBtnW[2] = (rowW - gap) / 2;
            g_presetBtnRows = 2;
        }
    }
    if (AccentButton(I_GRID "  Browse presets", ImVec2(g_presetBtnW[0], 0))) ImGui::OpenPopup("Browse presets");
    if (g_presetBtnRows == 1) ImGui::SameLine(0, S(6));
    if (GhostButton(I_SAVE "  Save", ImVec2(g_presetBtnW[1], 0))) {
        snprintf(g_saveName, sizeof(g_saveName), "%s", (FindPreset(U->currentPreset) && FindPreset(U->currentPreset)->builtin) ? "My preset" : U->currentPreset.c_str());
        ImGui::OpenPopup("Save preset");
    }
    ImGui::SameLine(0, S(6));
    if (GhostButton(I_REFRESH "  Reset", ImVec2(g_presetBtnW[2], 0))) {
        if (MicPreset* cur = FindPreset(U->currentPreset)) ApplyNamedPreset(*cur);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Undo your edits and reload this preset");
    DrawBrowseModal();
    DrawSaveModal();

    ImGui::Dummy(ImVec2(0, S(4)));
    char favHdr[32];
    snprintf(favHdr, sizeof(favHdr), "FAVORITES (%d/9)", FavCount());
    SmallCaps(favHdr);
    float avail = ImGui::GetContentRegionAvail().x, sp = S(6);
    float fw = (avail - sp * 2) / 3;
    for (int i = 0; i < 9; i++) {
        if (i % 3) ImGui::SameLine(0, sp);
        ImGui::PushID(i);
        const std::string& f = U->favs[i];
        if (!f.empty() && FindPreset(f)) {
            bool cur = f == U->currentPreset;
            if (cur) {
                if (AccentButton(f.c_str(), ImVec2(fw, 0))) {}
            } else if (GhostButton(f.c_str(), ImVec2(fw, 0))) {
                ApplyNamedPreset(*FindPreset(f));
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) U->favs[i].clear();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Click to load. Right-click to remove.");
        } else {
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(fw, ImGui::GetFrameHeight()));
            ImGui::GetWindowDrawList()->AddRect(p0, ImVec2(p0.x + fw, p0.y + ImGui::GetFrameHeight()), U32(Col::border), S(8), S(1.2f));
        }
        ImGui::PopID();
    }

    // mic test
    ImGui::Dummy(ImVec2(0, S(6)));
    SmallCaps("TEST YOUR MIC");
    int ts = p.testState;
    float bw = (avail - sp) / 2;
    if (ts == TS_RECORDING) {
        ImGui::PushStyleColor(ImGuiCol_Button, Col::red);
        if (ImGui::Button(I_STOP "  Stop recording", ImVec2(bw, 0))) E->TestPlay();
        ImGui::PopStyleColor();
    } else if (GhostButton(I_RECORD "  Record 8 s", ImVec2(bw, 0))) {
        E->TestRecord();
    }
    ImGui::SameLine(0, sp);
    if (ts == TS_PLAYING) {
        if (GhostButton(I_STOP "  Stop", ImVec2(bw, 0))) E->TestStop();
    } else {
        ImGui::BeginDisabled(ts == TS_RECORDING);
        if (GhostButton(I_PLAY "  Play back", ImVec2(bw, 0))) E->TestPlay();
        ImGui::EndDisabled();
    }
    ImVec2 b0 = ImGui::GetCursorScreenPos();
    float prog = ts == TS_IDLE ? 0.0f : p.testProgress.load();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(b0, ImVec2(b0.x + avail, b0.y + S(5)), U32(Col::track), S(3));
    if (prog > 0) dl->AddRectFilled(b0, ImVec2(b0.x + avail * prog, b0.y + S(5)), U32(ts == TS_RECORDING ? Col::red : Acc1()), S(3));
    ImGui::Dummy(ImVec2(0, S(8)));
    Dim(ts == TS_RECORDING ? "Recording... talk now." : ts == TS_PLAYING ? "Playing in your headphones - this is what friends hear." :
        "Records your processed voice, then plays it to you.");
    if (naturalH) *naturalH = CardNaturalH();
    PadCardTo(padTo);
    CardEnd();
}

void DrawEqCard(float graphH, float padTo, float* naturalH) {
    Params& p = E->p;
    CardBegin("##eq", "Equalizer", &p.eqOn, nullptr);
    float gw = ImGui::GetContentRegionAvail().x;
    if (graphH <= 0) graphH = std::max(S(230), std::min(S(320), gw * 0.38f));
    graphH = std::min(graphH, std::max(S(230), gw * 0.55f));  // never taller than it is wide enough to read
    if (DrawEqGraph(*E, graphH, g_selBand)) MarkPresetModified();

    // selected band editor
    int b = std::max(0, std::min(g_selBand, kBands - 1));
    EqBandParams& bp = p.eq[b];
    ImGui::Dummy(ImVec2(0, S(2)));
    static const uint32_t cols[kBands] = {0x9B5CFF, 0x5B6CFF, 0xFF4FB8, 0xFF5B5B, 0xFF8A3D, 0xFFC23D, 0xB6F23D, 0x2EE6A0, 0x2ED6E6, 0x3DA8FF};
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(HexCol(cols[b]), "●");
    ImGui::SameLine();
    ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::Text("Band %d", b + 1);
    ImGui::PopFont();
    ImGui::SameLine(0, S(16));
    bool on = bp.on;
    if (ToggleSwitch("##bandon", &on)) { bp.on = on; p.eqVersion++; MarkPresetModified(); }
    ImGui::SameLine(0, S(16));
    ImGui::SetNextItemWidth(S(140));
    int type = bp.type;
    if (ImGui::Combo("##btype", &type, kBandTypeNames, BT_COUNT)) { bp.type = type; p.eqVersion++; MarkPresetModified(); }
    float chipsW = kBands * S(29) + S(16) + S(110) + S(10);
    if (RightX() - (ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x) > chipsW + S(16)) ImGui::SameLine(0, S(16));
    for (int i = 0; i < kBands; i++) {
        if (i) ImGui::SameLine(0, S(3));
        ImGui::PushID(i);
        ImVec4 c = HexCol(cols[i]);
        ImGui::PushStyleColor(ImGuiCol_Button, i == b ? c : ImVec4(c.x, c.y, c.z, 0.25f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(c.x, c.y, c.z, 0.6f));
        char lb[8];
        snprintf(lb, sizeof(lb), "%d", i + 1);
        if (ImGui::Button(lb, ImVec2(S(26), 0))) g_selBand = i;
        ImGui::PopStyleColor(2);
        ImGui::PopID();
    }
    ImGui::SameLine(RightX() - S(110));
    if (GhostButton("Flat EQ", ImVec2(S(110), 0))) { ResetEqFlat(*E); MarkPresetModified(); }

    if (BeginGrid("bandsl", 3)) {
        char txt[32];
        ImGui::TableNextColumn();
        ImGui::TextColored(Col::dim, "Frequency");
        float t = log10f(bp.freq / 20.0f) / 3.0f;
        float f = bp.freq;
        snprintf(txt, sizeof(txt), f >= 1000 ? "%.2f kHz" : "%.0f Hz", f >= 1000 ? f / 1000 : f);
        SetNextSliderText(txt);
        if (CoolSlider("##bf", &t, 0, 1, "%.2f", 1, NAN, -1, 0, true)) { bp.freq = 20.0f * powf(1000.0f, t); p.eqVersion++; MarkPresetModified(); }
        ImGui::TableNextColumn();
        ImGui::TextColored(Col::dim, "Gain");
        bool cut = bp.type == BT_LOWCUT || bp.type == BT_HIGHCUT;
        ImGui::BeginDisabled(cut);
        float g = bp.gain;
        if (CoolSlider("##bg", &g, -12, 12, "%+.1f dB", 1, 0.0f)) { bp.gain = roundf(g * 10) / 10; p.eqVersion++; MarkPresetModified(); }
        ImGui::EndDisabled();
        ImGui::TableNextColumn();
        ImGui::TextColored(Col::dim, "Width (Q)");
        float qt = log10f(bp.q / 0.1f) / log10f(120.0f);
        snprintf(txt, sizeof(txt), "%.2f", bp.q.load());
        SetNextSliderText(txt);
        if (CoolSlider("##bq", &qt, 0, 1, "%.2f", 1, NAN)) { bp.q = 0.1f * powf(120.0f, qt); p.eqVersion++; MarkPresetModified(); }
        EndGrid();
    }
    if (naturalH) *naturalH = CardNaturalH() - graphH;  // everything except the graph
    PadCardTo(padTo);
    CardEnd();
}

void DrawStudio() {
    Params& p = E->p;
    PageHeader("Mic Studio", "Shape how your voice sounds: presets, 10-band EQ, AI noise removal, compressor and pitch.");
    float avail = ImGui::GetContentRegionAvail().x;
    bool wide = avail > S(760);
    if (wide) {
        // Side by side, same height: the EQ graph grows to match the preset card (measured last frame).
        static float presetNat = 0, eqRest = 0;
        float leftW = std::max(S(300), std::min(S(430), avail * 0.34f));
        float graphH = presetNat > 0 && eqRest > 0 ? std::max(S(240), std::min(S(420), presetNat - eqRest)) : 0;
        float target = presetNat > 0 && eqRest > 0 ? std::max(presetNat, eqRest + graphH) : 0;
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(S(6), S(6)));
        if (ImGui::BeginTable("studio", 2, ImGuiTableFlags_NoPadOuterX)) {
            ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, leftW);
            ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextColumn();
            DrawPresetCard(target, &presetNat);
            ImGui::TableNextColumn();
            DrawEqCard(graphH, target, &eqRest);
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
    } else {
        DrawPresetCard(0, nullptr);
        ImGui::Dummy(ImVec2(0, S(4)));
        DrawEqCard(0, 0, nullptr);
    }

    ImGui::Dummy(ImVec2(0, S(4)));
    if (BeginGrid("studio2", avail > S(1000) ? 4 : 2)) {
        ImGui::TableNextColumn();
        CardBegin("##ai", "AI noise removal", &p.aiOn, I_ROBOT);
        ImGui::TextColored(Col::dim, "Strength");
        CoolSliderA("##aiamt", p.aiAmount, 0, 1, "%.0f%%", 100, 1.0f);
        float vad = p.aiOn ? p.aiVad.load() : 0.0f;
        ImVec2 v0 = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        ImGui::GetWindowDrawList()->AddRectFilled(v0, ImVec2(v0.x + w, v0.y + S(5)), U32(Col::track), S(3));
        ImGui::GetWindowDrawList()->AddRectFilled(v0, ImVec2(v0.x + w * vad, v0.y + S(5)), U32(Col::green), S(3));
        ImGui::Dummy(ImVec2(0, S(8)));
        Dim(p.aiOn ? (vad > 0.5f ? "Voice detected" : "Listening... removes keys, fans and background noise") :
                     "Removes keyboard, fan and room noise with a small neural network.");
        CardEnd();

        ImGui::TableNextColumn();
        CardBegin("##gate", "Noise gate", &p.gateOn, I_LOCK);
        ImGui::TextColored(Col::dim, "Threshold");
        float raw = MeterNorm(&p.micRaw, p.micRaw, -80.0f, -10.0f);
        CoolSliderA("##gthr", p.gateDb, -80, -10, "%.0f dB", 1, -45.0f, raw);
        ImGui::TextColored(p.talking ? Col::green : Col::dim, p.talking ? "●  open (talking)" : "○  closed (quiet)");
        Dim("Talk normally: the level bar should pass the knob. When quiet, stay below it.");
        CardEnd();

        ImGui::TableNextColumn();
        CardBegin("##comp", "Compressor", &p.compOn, I_VOLUME);
        bool ch = false;
        LabeledSlider("Threshold", "##cthr", p.compThr, -50, 0, "%.0f dB", 1, -22, -1, &ch);
        LabeledSlider("Ratio", "##crat", p.compRatio, 1, 20, "%.1f:1", 1, 3, -1, &ch);
        LabeledSlider("Make-up gain", "##cmk", p.compMakeup, 0, 24, "+%.0f dB", 1, 4, -1, &ch);
        if (ImGui::TreeNodeEx("Attack / release", ImGuiTreeNodeFlags_SpanAvailWidth)) {
            LabeledSlider("Attack", "##catk", p.compAtk, 0.5f, 50, "%.1f ms", 1, 4, -1, &ch);
            LabeledSlider("Release", "##crel", p.compRel, 20, 500, "%.0f ms", 1, 120, -1, &ch);
            ImGui::TreePop();
        }
        float gr = p.compOn ? p.compGr.load() : 0.0f;
        ImVec2 g0 = ImGui::GetCursorScreenPos();
        float gw = ImGui::GetContentRegionAvail().x;
        ImGui::GetWindowDrawList()->AddRectFilled(g0, ImVec2(g0.x + gw, g0.y + S(5)), U32(Col::track), S(3));
        ImGui::GetWindowDrawList()->AddRectFilled(g0, ImVec2(g0.x + gw * Clamp(gr / 20.0f, 0.0f, 1.0f), g0.y + S(5)), U32(Col::warn), S(3));
        ImGui::Dummy(ImVec2(0, S(8)));
        Dim("Squash: %.1f dB. Evens out loud and quiet words.", gr);
        if (ch) MarkPresetModified();
        CardEnd();

        ImGui::TableNextColumn();
        CardBegin("##pitch", "Voice pitch", nullptr, I_MUSIC);
        ImGui::TextColored(Col::dim, "Semitones");
        float st = p.pitchSemis;
        if (CoolSlider("##pst", &st, -12, 12, "%+.1f st", 1, 0.0f)) { p.pitchSemis = roundf(st * 2) / 2; MarkPresetModified(); }
        static const float quick[] = {-7, -4, 0, 4, 7};
        float qw = (ImGui::GetContentRegionAvail().x - S(4) * 4) / 5;
        for (int i = 0; i < 5; i++) {
            if (i) ImGui::SameLine(0, S(4));
            char lb[16];
            snprintf(lb, sizeof(lb), quick[i] == 0 ? "0" : "%+.0f", quick[i]);
            if (GhostButton(lb, ImVec2(qw, 0))) { p.pitchSemis = quick[i]; MarkPresetModified(); }
        }
        Dim("Lower = deeper, higher = squeakier. Combines with the Voice FX effects.");
        CardEnd();
        EndGrid();
    }
}

// ================================================================== VOICE FX
static int g_voiceCat = -1;  // -1 all, -2 favorites, else a vfx::VoiceCat
static char g_voiceSearch[64] = "";

static ImVec4 CatCol(int cat) {
    static const uint32_t c[vfx::VC_COUNT] = {0x2EE6A0, 0xFF5FA2, 0x22C7E0, 0xFF5B4F, 0xFFB020};
    return cat >= 0 && cat < vfx::VC_COUNT ? HexCol(c[cat]) : Acc1();
}
static ImVec4 VoiceCol(int i) {  // the man gets blue, everyone else their category's color
    const vfx::VoiceDef& v = vfx::Voices()[i];
    if (i == 0) return Acc1();
    return strcmp(v.id, "man") == 0 ? HexCol(0x4F8BFF) : CatCol(v.cat);
}
static int NumVoices() { return std::min(vfx::VoiceCount(), kMaxVoices); }
static int CurVoice() { return std::max(0, std::min(E->p.voice.load(), NumVoices() - 1)); }
static bool VoiceFav(int i) { return i > 0 && ((E->p.voiceFavs.load() >> i) & 1); }
static void ToggleVoiceFav(int i) { if (i > 0) E->p.voiceFavs = E->p.voiceFavs.load() ^ (1ull << i); }
static bool VoiceShown(int i) { return i > 0 && i < NumVoices() && !vfx::IsEmpty(i); }
static int VoiceFavCount() { int n = 0; for (int i = 1; i < NumVoices(); i++) n += VoiceShown(i) && VoiceFav(i); return n; }

// ---------------------------------------------------------------- voice builder state
static struct VoiceBuilder {
    bool openReq = false, isNew = false, confirmDelete = false;
    int idx = -1, prevVoice = 0, icon = 0, origIcon = 0;
    vfx::VoiceDef cur, orig;
    char name[40] = "", origName[40] = "";
    std::string msg;
    double msgAt = -100;
} g_vb;
static std::string g_voiceListMsg;
static double g_voiceListMsgAt = -100;

static void OpenVoiceBuilder(int idx) {  // idx < 0: make a new one
    Params& p = E->p;
    g_vb.prevVoice = p.voice;
    g_vb.isNew = idx < 0;
    if (idx < 0) {
        int n = vfx::CustomCount() + 1;
        char nm[40];
        snprintf(nm, sizeof(nm), "My voice %d", n);
        vfx::VoiceDef start = vfx::CopyVoice(0);
        idx = vfx::CreateCustom(start, nm, (n - 1) % vfx::CustomIconCount());
        if (idx < 0) {
            g_voiceListMsg = "You have 16 voices of your own. Delete one to make another.";
            g_voiceListMsgAt = ImGui::GetTime();
            return;
        }
        if (idx < kMaxVoices) { p.vStrength[idx] = 1; p.vPitch[idx] = 0; p.vThroat[idx] = 0; }
        p.voiceFavs = p.voiceFavs.load() & ~(1ull << idx);
    }
    g_vb.idx = idx;
    g_vb.cur = g_vb.orig = vfx::CopyVoice(idx);
    snprintf(g_vb.name, sizeof(g_vb.name), "%s", vfx::Voices()[idx].name);
    snprintf(g_vb.origName, sizeof(g_vb.origName), "%s", g_vb.name);
    g_vb.icon = g_vb.origIcon = vfx::CustomIconOf(idx);
    g_vb.confirmDelete = false;
    g_vb.msg.clear();
    p.voice = idx;  // hear it while you build it
    g_vb.openReq = true;
}
static void DeleteVoice(int idx) {
    Params& p = E->p;
    vfx::DeleteCustom(idx);
    p.voiceFavs = p.voiceFavs.load() & ~(1ull << idx);
    if (idx < kMaxVoices) { p.vStrength[idx] = 1; p.vPitch[idx] = 0; p.vThroat[idx] = 0; }
    if (p.voice == idx) p.voice = 0;
}

// draws text cut to maxW with "..." (true if it had to be cut)
static bool TextFit(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* s, float maxW) {
    if (ImGui::CalcTextSize(s).x <= maxW) { dl->AddText(pos, col, s); return false; }
    float dots = ImGui::CalcTextSize("...").x;
    const char* end = s + strlen(s);
    while (end > s && ImGui::CalcTextSize(s, end).x + dots > maxW) end--;
    while (end > s && end[-1] == ' ') end--;
    std::string t(s, end);
    t += "...";
    dl->AddText(pos, col, t.c_str());
    return true;
}

// a pill that moves to the next line when the row is full
static bool WrapPill(const char* label, bool active, int count, bool first) {
    char buf[128];
    snprintf(buf, sizeof(buf), "%s   %d", label, count);
    ImGui::PushFont(g_fontBold, 0.0f);
    float w = ImGui::CalcTextSize(buf).x + S(28);
    ImGui::PopFont();
    if (!first) {
        ImGui::SameLine(0, S(6));
        if (ImGui::GetCursorPosX() + w > RightX()) ImGui::NewLine();
    }
    return Pill(label, active, count);
}

// log-scale pitch ruler: where your voice is and where the voice takes it
void DrawVoiceHero() {
    Params& p = E->p;
    const int cur = CurVoice();
    const vfx::VoiceDef& v = vfx::Voices()[cur];
    const ImVec4 cc = VoiceCol(cur);
    const float base = ImGui::GetStyle().FontSizeBase;
    CardBegin("##vhero", nullptr);
    float avail = ImGui::GetContentRegionAvail().x;
    bool wide = avail > S(720);
    float gap = S(24), leftW = wide ? Clamp(avail * 0.42f, S(300), S(470)) : avail;

    // ---- left: who you sound like
    ImGui::BeginGroup();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 q = ImGui::GetCursorScreenPos();
    static float rightH = 0;  // last frame's height of the right column: the card grows to match it
    float hh = wide ? Clamp(rightH - ImGui::GetFrameHeight() * 2 - ImGui::GetStyle().ItemSpacing.y * 3, S(176), S(320)) : S(176);
    ImVec2 e(q.x + leftW, q.y + hh);
    int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(q, e, IM_COL32_WHITE, S(18));
    ImVec4 g1 = cur == 0 ? Col::card2 : Lerp4(cc, ImVec4(0, 0, 0, 1), 0.08f), g2 = cur == 0 ? Col::bg : Lerp4(cc, Acc2(), 0.55f);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, q, e, U32(g1), U32(Lerp4(g2, ImVec4(0, 0, 0, 1), 0.25f)));
    dl->PushClipRect(q, e, true);
    ImGui::PushFont(g_fontBold, base * 6.0f);
    ImVec2 bs = ImGui::CalcTextSize(v.icon);
    dl->AddText(ImVec2(e.x - bs.x - S(14), q.y + (hh - bs.y) * 0.5f + S(6)), IM_COL32(255, 255, 255, cur == 0 ? 22 : 70), v.icon);
    ImGui::PopFont();
    ImGui::PushFont(g_fontBold, base * 0.82f);
    dl->AddText(ImVec2(q.x + S(22), q.y + S(18)), IM_COL32(255, 255, 255, 190), cur == 0 ? "VOICE CHANGER IS OFF" : "YOU SOUND LIKE");
    ImGui::PopFont();
    ImGui::PushFont(g_fontBig, base * 2.1f);
    dl->AddText(ImVec2(q.x + S(20), q.y + S(36)), IM_COL32_WHITE, cur == 0 ? "Your own voice" : v.name);
    ImGui::PopFont();
    dl->AddText(nullptr, 0.0f, ImVec2(q.x + S(22), q.y + S(94)), IM_COL32(255, 255, 255, 215),
                cur == 0 ? "Pick any voice below - it starts instantly. Click it again to turn it off." : v.desc, nullptr, leftW * 0.62f);
    if (cur > 0) {
        const char* cn = vfx::CategoryName(v.cat);
        ImGui::PushFont(g_fontBold, base * 0.85f);
        ImVec2 ts = ImGui::CalcTextSize(cn);
        ImVec2 c0(q.x + S(22), e.y - S(22) - ts.y - S(8));
        dl->AddRectFilled(c0, ImVec2(c0.x + ts.x + S(20), c0.y + ts.y + S(8)), IM_COL32(0, 0, 0, 70), S(20));
        dl->AddText(ImVec2(c0.x + S(10), c0.y + S(4)), IM_COL32_WHITE, cn);
        ImGui::PopFont();
        // live level bars next to the chip
        static float lv[7] = {};
        float lvl = Clamp(sqrtf(std::max(0.0f, E->p.micLevel.load())) * 1.6f, 0.0f, 1.0f);
        float t = (float)ImGui::GetTime(), bx = c0.x + ts.x + S(34), by = c0.y + (ts.y + S(8)) * 0.5f;
        for (int k = 0; k < 7; k++) {
            float target = lvl * (0.45f + 0.55f * fabsf(sinf(t * (5.0f + k * 1.7f) + k * 1.3f)));
            lv[k] += (target - lv[k]) * 0.35f;
            float bhh = S(3) + lv[k] * S(26);
            dl->AddRectFilled(ImVec2(bx + k * S(7), by - bhh * 0.5f), ImVec2(bx + k * S(7) + S(4), by + bhh * 0.5f), IM_COL32(255, 255, 255, 170), S(2));
        }
    }
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(leftW, hh));
    // actions under the card
    const bool mine = vfx::IsCustom(cur);
    float bw = (leftW - S(8) * (mine ? 2 : 1)) / (mine ? 3 : 2);
    ImGui::BeginDisabled(cur == 0);
    bool fav = VoiceFav(cur);
    if (fav ? AccentButton(I_STARFILL "  Favorite", ImVec2(bw, 0)) : GhostButton(mine ? I_STAR "  Favorite" : I_STAR "  Add to favorites", ImVec2(bw, 0))) ToggleVoiceFav(cur);
    if (mine) {
        ImGui::SameLine(0, S(8));
        if (GhostButton(I_EDIT "  Edit", ImVec2(bw, 0))) OpenVoiceBuilder(cur);
    }
    ImGui::SameLine(0, S(8));
    if (GhostButton(I_MIC "  Turn off", ImVec2(bw, 0))) p.voice = 0;
    ImGui::EndDisabled();
    ImGui::AlignTextToFramePadding();
    bool hear = p.micMe > 0.001f;
    if (ToggleSwitch("##hearme", &hear)) p.micMe = hear ? 1.0f : 0.0f;
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Hear myself");
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Col::dim, "(in your headphones)");
    ImGui::EndGroup();

    // ---- right: tune it, test it
    if (wide) ImGui::SameLine(0, gap);
    else ImGui::Dummy(ImVec2(0, S(6)));
    ImGui::BeginGroup();
    float rw = wide ? avail - leftW - gap : avail;
    ImGui::PushItemWidth(rw);
    SmallCaps("TUNE THIS VOICE");
    ImGui::BeginDisabled(cur == 0);
    ImGui::PushID(cur);
    ImGui::TextColored(Col::dim, "Strength");
    CoolSliderA("##vs", p.vStrength[cur], 0, 1.5f, "%.0f%%", 100, 1.0f, -1, rw);
    ImGui::TextColored(Col::dim, "Pitch");
    CoolSliderA("##vp", p.vPitch[cur], -12, 12, "%+.1f st", 1, 0.0f, -1, rw);
    ImGui::TextColored(Col::dim, "Throat size");
    SetNextSliderText(p.vThroat[cur] > 0.02f ? "smaller" : p.vThroat[cur] < -0.02f ? "bigger" : "normal");
    CoolSliderA("##vt", p.vThroat[cur], -1, 1, "%+.0f%%", 100, 0.0f, -1, rw);
    ImGui::PopID();
    ImGui::EndDisabled();
    ImGui::Dummy(ImVec2(0, S(4)));
    SmallCaps("TEST IT");
    // record what friends hear and play it back
    int ts = p.testState;
    float tb = (rw - S(8)) / 2;
    if (ts == TS_RECORDING) {
        ImGui::PushStyleColor(ImGuiCol_Button, Col::red);
        if (ImGui::Button(I_STOP "  Stop recording", ImVec2(tb, 0))) E->TestPlay();
        ImGui::PopStyleColor();
    } else if (GhostButton(I_RECORD "  Record 8 s", ImVec2(tb, 0))) {
        E->TestRecord();
    }
    ImGui::SameLine(0, S(8));
    if (ts == TS_PLAYING) {
        if (GhostButton(I_STOP "  Stop", ImVec2(tb, 0))) E->TestStop();
    } else {
        ImGui::BeginDisabled(ts == TS_RECORDING);
        if (GhostButton(I_PLAY "  Play back", ImVec2(tb, 0))) E->TestPlay();
        ImGui::EndDisabled();
    }
    ImGui::PopItemWidth();
    ImGui::EndGroup();
    rightH = ImGui::GetItemRectSize().y;
    CardEnd();
}

static void CreateTile(float w, float h) {
    ImGui::PushID("create");
    ImVec2 q = ImGui::GetCursorScreenPos(), e(q.x + w, q.y + h);
    bool clicked = ImGui::InvisibleButton("c", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec4 cc = CatCol(vfx::VC_MINE);
    dl->AddRectFilled(q, e, U32(hov ? Col::card2 : Col::bg), S(14));
    // dashed outline
    const float dash = S(7), gap = S(5), in = S(1);
    for (float x = q.x + S(14); x < e.x - S(14); x += dash + gap) {
        float x2 = std::min(x + dash, e.x - S(14));
        dl->AddLine(ImVec2(x, q.y + in), ImVec2(x2, q.y + in), U32(cc, hov ? 0.9f : 0.5f), S(1.5f));
        dl->AddLine(ImVec2(x, e.y - in), ImVec2(x2, e.y - in), U32(cc, hov ? 0.9f : 0.5f), S(1.5f));
    }
    for (float y = q.y + S(14); y < e.y - S(14); y += dash + gap) {
        float y2 = std::min(y + dash, e.y - S(14));
        dl->AddLine(ImVec2(q.x + in, y), ImVec2(q.x + in, y2), U32(cc, hov ? 0.9f : 0.5f), S(1.5f));
        dl->AddLine(ImVec2(e.x - in, y), ImVec2(e.x - in, y2), U32(cc, hov ? 0.9f : 0.5f), S(1.5f));
    }
    float r = S(20);
    ImVec2 c(q.x + S(12) + r, q.y + h * 0.5f);
    dl->AddCircleFilled(c, r, U32(cc, hov ? 0.3f : 0.18f));
    ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 1.1f);
    ImVec2 is = ImGui::CalcTextSize(I_ADD);
    dl->AddText(ImVec2(c.x - is.x * 0.5f, c.y - is.y * 0.5f), U32(cc), I_ADD);
    ImGui::PopFont();
    float tx = c.x + r + S(12);
    ImGui::PushFont(g_fontBold, 0.0f);
    float lh = ImGui::GetTextLineHeight();
    dl->AddText(ImVec2(tx, c.y - lh - S(1)), U32(Col::text), "Create voice");
    ImGui::PopFont();
    TextFit(dl, ImVec2(tx, c.y + S(2)), U32(Col::dim), "Build your own sound", e.x - S(10) - tx);
    if (clicked) OpenVoiceBuilder(-1);
    ImGui::PopID();
}

static void VoiceTile(int i, float w, float h) {
    if (i < 0) { CreateTile(w, h); return; }
    Params& p = E->p;
    const vfx::VoiceDef& v = vfx::Voices()[i];
    ImGui::PushID(i);
    ImVec2 q = ImGui::GetCursorScreenPos(), e(q.x + w, q.y + h);
    bool clicked = ImGui::InvisibleButton("t", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered(), sel = CurVoice() == i;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec4 cc = VoiceCol(i);
    if (sel) {
        int v0 = dl->VtxBuffer.Size;
        dl->AddRectFilled(q, e, IM_COL32_WHITE, S(14));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, q, e, U32(cc), U32(Lerp4(cc, Acc2(), 0.6f)));
    } else {
        dl->AddRectFilled(q, e, U32(hov ? Col::card2 : Col::bg), S(14));
        if (hov) dl->AddRect(q, e, U32(cc, 0.6f), S(14), S(1.5f));
    }
    float r = S(20);
    ImVec2 c(q.x + S(12) + r, q.y + h * 0.5f);
    dl->AddCircleFilled(c, r, sel ? IM_COL32(255, 255, 255, 60) : U32(cc, hov ? 0.26f : 0.16f));
    ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 1.25f);
    ImVec2 is = ImGui::CalcTextSize(v.icon);
    dl->AddText(ImVec2(c.x - is.x * 0.5f, c.y - is.y * 0.5f), sel ? IM_COL32_WHITE : U32(cc), v.icon);
    ImGui::PopFont();
    float tx = c.x + r + S(12), tw = e.x - S(26) - tx;
    ImGui::PushFont(g_fontBold, 0.0f);
    float lh = ImGui::GetTextLineHeight();
    TextFit(dl, ImVec2(tx, c.y - lh - S(1)), sel ? IM_COL32_WHITE : U32(Col::text), v.name, tw);
    ImGui::PopFont();
    bool cut = TextFit(dl, ImVec2(tx, c.y + S(2)), sel ? IM_COL32(255, 255, 255, 215) : U32(Col::dim), v.desc, tw);
    // favorite star (top right): click it to toggle, click anywhere else to pick the voice
    bool fav = VoiceFav(i);
    ImVec2 s0(e.x - S(30), q.y + S(4)), s1(e.x - S(4), q.y + S(30));
    bool overStar = i > 0 && ImGui::IsMouseHoveringRect(s0, s1);
    if (i > 0 && (fav || hov)) {
        ImU32 col = fav ? (sel ? IM_COL32_WHITE : U32(Col::warn)) : (overStar ? U32(Col::text) : U32(Col::dim, 0.7f));
        dl->AddText(ImVec2(s0.x + S(5), s0.y + S(2)), col, fav ? I_STARFILL : I_STAR);
    }
    // your own voices: a pencil under the star opens the builder (so does a double-click)
    const bool mine = vfx::IsCustom(i);
    ImVec2 p0(e.x - S(30), e.y - S(30)), p1(e.x - S(4), e.y - S(4));
    bool overEdit = mine && ImGui::IsMouseHoveringRect(p0, p1);
    if (mine && hov) dl->AddText(ImVec2(p0.x + S(6), p0.y + S(5)), overEdit ? (sel ? IM_COL32_WHITE : U32(Col::text)) : U32(Col::dim, 0.8f), I_EDIT);
    if (overStar && hov) ImGui::SetTooltip(fav ? "Remove from favorites" : "Add to favorites (the voice hotkey cycles them)");
    else if (overEdit && hov) ImGui::SetTooltip("Edit this voice");
    else if (hov && cut) ImGui::SetTooltip("%s", v.desc);
    if (mine && hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) OpenVoiceBuilder(i);
    else if (clicked) {
        if (overStar) ToggleVoiceFav(i);
        else if (overEdit) OpenVoiceBuilder(i);
        else p.voice = (sel && i > 0) ? 0 : i;  // clicking the active voice again turns it off
    }
    ImGui::PopID();
}

static void VoiceGrid(const std::vector<int>& ids) {
    float avail = ImGui::GetContentRegionAvail().x, sp = S(10);
    int cols = std::max(1, (int)((avail + sp) / (S(205) + sp)));
    float tw = (avail - sp * (cols - 1)) / cols, th = S(66);
    for (size_t k = 0; k < ids.size(); k++) {
        if (k % cols) ImGui::SameLine(0, sp);
        VoiceTile(ids[k], tw, th);
    }
}

void DrawVoiceList() {
    const int n = NumVoices();
    CardBegin("##vlist", nullptr);
    int counts[vfx::VC_COUNT] = {};
    int shown = 0;
    for (int i = 1; i < n; i++) if (VoiceShown(i)) { counts[vfx::Voices()[i].cat]++; shown++; }
    if (WrapPill("All voices", g_voiceCat == -1, shown, true)) g_voiceCat = -1;
    if (WrapPill(I_STARFILL " Favorites", g_voiceCat == -2, VoiceFavCount(), false)) g_voiceCat = -2;
    for (int c = 0; c < vfx::VC_COUNT; c++)
        if (WrapPill(vfx::CategoryName(c), g_voiceCat == c, counts[c], false)) g_voiceCat = c;
    float sw = S(210);
    ImGui::SameLine(0, S(12));
    if (ImGui::GetCursorPosX() + sw > RightX()) ImGui::NewLine();
    else ImGui::SameLine(RightX() - sw);
    ImGui::SetNextItemWidth(sw);
    ImGui::InputTextWithHint("##vsearch", I_SEARCH "  Search voices", g_voiceSearch, sizeof(g_voiceSearch));
    ImGui::Dummy(ImVec2(0, S(2)));

    std::string q = g_voiceSearch;
    for (auto& ch : q) ch = (char)tolower((unsigned char)ch);
    auto match = [&](int i) {
        if (q.empty()) return true;
        const vfx::VoiceDef& v = vfx::Voices()[i];
        std::string s = std::string(v.name) + " " + v.desc + " " + vfx::CategoryName(v.cat);
        for (auto& ch : s) ch = (char)tolower((unsigned char)ch);
        return s.find(q) != std::string::npos;
    };
    if (!q.empty() || g_voiceCat != -1) {  // one flat grid
        std::vector<int> ids;
        if (q.empty() && g_voiceCat == vfx::VC_MINE) ids.push_back(-1);  // "Create voice"
        for (int i = 1; i < n; i++) {
            if (!VoiceShown(i)) continue;
            const vfx::VoiceDef& v = vfx::Voices()[i];
            if (g_voiceCat == -2 && !VoiceFav(i)) continue;
            if (g_voiceCat >= 0 && v.cat != g_voiceCat) continue;
            if (match(i)) ids.push_back(i);
        }
        ImGui::Dummy(ImVec2(0, S(4)));
        if (ids.empty()) {
            ImGui::Dummy(ImVec2(0, S(12)));
            Dim(g_voiceCat == -2 && q.empty() ? "No favorites yet. Hover a voice and click its star - the voice hotkey (%s) then cycles your favorites."
                                              : "No voice matches \"%s\".", g_voiceCat == -2 && q.empty() ? HotkeyName(E->hk[HK_VOICE_CYCLE]).c_str() : g_voiceSearch);
            ImGui::Dummy(ImVec2(0, S(12)));
        } else {
            VoiceGrid(ids);
        }
    } else {  // every category with its own header
        for (int c = 0; c < vfx::VC_COUNT; c++) {
            std::vector<int> ids;
            if (c == vfx::VC_MINE) ids.push_back(-1);  // "Create voice" comes first
            for (int i = 1; i < n; i++) if (VoiceShown(i) && vfx::Voices()[i].cat == c) ids.push_back(i);
            ImGui::Dummy(ImVec2(0, S(c ? 8 : 4)));
            ImVec2 hp = ImGui::GetCursorScreenPos();
            float lh = ImGui::GetTextLineHeight();
            ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(hp.x + S(5), hp.y + lh * 0.5f), S(4.5f), U32(CatCol(c)));
            ImGui::SetCursorScreenPos(ImVec2(hp.x + S(16), hp.y));
            ImGui::PushFont(g_fontBold, 0.0f);
            ImGui::TextUnformatted(vfx::CategoryName(c));
            ImGui::PopFont();
            ImGui::SameLine(0, S(8));
            ImGui::TextColored(Col::dim, "%d", c == vfx::VC_MINE ? (int)ids.size() - 1 : (int)ids.size());
            VoiceGrid(ids);
        }
    }
    ImGui::Dummy(ImVec2(0, S(6)));
    if (ImGui::GetTime() - g_voiceListMsgAt < 6) ImGui::TextColored(Col::warn, "%s", g_voiceListMsg.c_str());
    Dim("Voices adapt to your own voice, so Girl sounds right from a deep voice too. Hotkey %s cycles your favorites.",
        HotkeyName(E->hk[HK_VOICE_CYCLE]).c_str());
    CardEnd();
}

// ---------------------------------------------------------------- voice builder window
static const char* TractWord(float t) {
    return t < 0.72f ? "giant" : t < 0.88f ? "big man" : t < 1.06f ? "man" : t < 1.22f ? "woman" : t < 1.4f ? "child" : "tiny";
}
// one labelled slider in a 2-column grid cell
static bool BSlider(const char* label, float* v, float lo, float hi, const char* fmt, float mul, float def, const char* offText = "off",
                    const char* tip = nullptr) {
    ImGui::TableNextColumn();
    ImGui::PushID(label);
    ImGui::TextColored(Col::dim, "%s", label);
    if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    if (offText && *v == def) SetNextSliderText(offText);
    bool ch = CoolSlider("##s", v, lo, hi, fmt, mul, def, -1, ImGui::GetContentRegionAvail().x);
    ImGui::PopID();
    return ch;
}
static void BSection(const char* title, const char* sub) {
    ImGui::Dummy(ImVec2(0, S(6)));
    SmallCaps(title);
    if (sub) { ImGui::SameLine(0, S(10)); ImGui::TextColored(Col::dim, "%s", sub); }
}

static void DrawVoiceBuilder() {
    Params& p = E->p;
#ifdef LOUDMIX_UI_PREVIEW
    static bool previewOpen = getenv("LOUDMIX_PREVIEW_BUILDER") != nullptr;
    if (previewOpen) {
        previewOpen = false;
        int first = -1;
        for (int i = vfx::CustomFirst(); i < vfx::VoiceCount(); i++) if (!vfx::IsEmpty(i)) { first = i; break; }
        OpenVoiceBuilder(first);
    }
#endif
    if (g_vb.openReq) { g_vb.openReq = false; ImGui::OpenPopup("Voice builder"); }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(std::min(vp->WorkSize.x * 0.9f, S(1040)), vp->WorkSize.y * 0.88f), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, Col::bg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(22), S(18)));
    if (!ImGui::BeginPopupModal("Voice builder", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        return;
    }
    const int idx = g_vb.idx;
    if (!vfx::IsCustom(idx) || vfx::IsEmpty(idx)) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); ImGui::PopStyleVar(); ImGui::PopStyleColor(); return; }
    vfx::VoiceDef& v = g_vb.cur;
    bool changed = false, close = false;
    auto cancel = [&] {
        if (g_vb.isNew) { DeleteVoice(idx); p.voice = g_vb.prevVoice; }
        else vfx::SetCustom(idx, g_vb.orig, g_vb.origName, g_vb.origIcon);
        close = true;
    };

    // ---- header
    ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.5f);
    ImGui::TextUnformatted(g_vb.isNew ? "Create a voice" : "Edit voice");
    ImGui::PopFont();
    ImGui::SameLine(0, S(14));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Col::dim, "Every change plays live. Turn on Hear myself and talk.");
    ImGui::SameLine(RightX() - ImGui::GetFrameHeight());
    if (IconButton("\xEE\x9C\x91", "close", "Close without saving")) cancel();

    const float footH = ImGui::GetFrameHeight() + S(16);
    const float bodyH = ImGui::GetContentRegionAvail().y - footH;
    const float leftW = S(300);

    // ---- left: who it is
    ImGui::BeginChild("##vbl", ImVec2(leftW, bodyH), ImGuiChildFlags_None);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 q = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x, h = S(104);
        ImVec2 e(q.x + w, q.y + h);
        ImVec4 cc = CatCol(vfx::VC_MINE);
        int v0 = dl->VtxBuffer.Size;
        dl->AddRectFilled(q, e, IM_COL32_WHITE, S(16));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, q, e, U32(Lerp4(cc, ImVec4(0, 0, 0, 1), 0.25f)), U32(Lerp4(cc, Acc2(), 0.6f)));
        const char* ic = vfx::CustomIconGlyph(g_vb.icon);
        ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 3.2f);
        ImVec2 is = ImGui::CalcTextSize(ic);
        dl->AddText(ImVec2(e.x - is.x - S(16), q.y + (h - is.y) * 0.5f), IM_COL32(255, 255, 255, 90), ic);
        ImGui::PopFont();
        ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 0.8f);
        dl->AddText(ImVec2(q.x + S(16), q.y + S(14)), IM_COL32(255, 255, 255, 190), "MY VOICE");
        ImGui::PopFont();
        ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.6f);
        dl->PushClipRect(q, ImVec2(e.x - S(70), e.y), true);
        dl->AddText(ImVec2(q.x + S(15), q.y + S(32)), IM_COL32_WHITE, g_vb.name[0] ? g_vb.name : "My voice");
        dl->PopClipRect();
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(w, h));
    }
    ImGui::Dummy(ImVec2(0, S(4)));
    SmallCaps("NAME");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##name", "My voice", g_vb.name, sizeof(g_vb.name))) changed = true;
    ImGui::Dummy(ImVec2(0, S(4)));
    SmallCaps("ICON");
    {
        float w = ImGui::GetContentRegionAvail().x, sz = ImGui::GetFrameHeight() + S(4);
        int per = std::max(1, (int)((w + S(6)) / (sz + S(6))));
        for (int k = 0; k < vfx::CustomIconCount(); k++) {
            if (k % per) ImGui::SameLine(0, S(6));
            char id[16];
            snprintf(id, sizeof(id), "ic%d", k);
            if (IconButton(vfx::CustomIconGlyph(k), id, nullptr, g_vb.icon == k, CatCol(vfx::VC_MINE), sz)) { g_vb.icon = k; changed = true; }
        }
    }
    ImGui::Dummy(ImVec2(0, S(4)));
    SmallCaps("START FROM");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##from", "Copy a voice's settings...", ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("Blank (your own voice)")) { v = vfx::CopyVoice(0); changed = true; }
        for (int i = 1; i < NumVoices(); i++) {
            if (!VoiceShown(i) || i == idx) continue;
            char lab[96];
            snprintf(lab, sizeof(lab), "%s  %s##%d", vfx::Voices()[i].icon, vfx::Voices()[i].name, i);
            if (ImGui::Selectable(lab)) { v = vfx::CopyVoice(i); changed = true; }
        }
        ImGui::EndCombo();
    }
    ImGui::Dummy(ImVec2(0, S(4)));
    SmallCaps("LISTEN");
    bool hear = p.micMe > 0.001f;
    if (ToggleSwitch("##hearme", &hear)) p.micMe = hear ? 1.0f : 0.0f;
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Hear myself");
    {
        int ts = p.testState;
        float bw = (ImGui::GetContentRegionAvail().x - S(8)) / 2;
        if (ts == TS_RECORDING) {
            ImGui::PushStyleColor(ImGuiCol_Button, Col::red);
            if (ImGui::Button(I_STOP "  Stop", ImVec2(bw, 0))) E->TestPlay();
            ImGui::PopStyleColor();
        } else if (GhostButton(I_RECORD "  Record 8 s", ImVec2(bw, 0))) {
            E->TestRecord();
        }
        ImGui::SameLine(0, S(8));
        if (ts == TS_PLAYING) {
            if (GhostButton(I_STOP "  Stop", ImVec2(bw, 0))) E->TestStop();
        } else {
            ImGui::BeginDisabled(ts == TS_RECORDING);
            if (GhostButton(I_PLAY "  Play back", ImVec2(bw, 0))) E->TestPlay();
            ImGui::EndDisabled();
        }
    }
    ImGui::Dummy(ImVec2(0, S(4)));
    SmallCaps("SHARE");
    {
        float bw = (ImGui::GetContentRegionAvail().x - S(8)) / 2;
        if (GhostButton(I_SAVE "  Copy code", ImVec2(bw, 0))) {
            vfx::SetCustom(idx, v, g_vb.name, g_vb.icon);
            ImGui::SetClipboardText(vfx::ShareCode(idx).c_str());
            g_vb.msg = "Code copied. Send it to a friend: they press Paste code in their Loudmix.";
            g_vb.msgAt = ImGui::GetTime();
        }
        ImGui::SameLine(0, S(8));
        if (GhostButton(I_DOWNLOAD "  Paste code", ImVec2(bw, 0))) {
            const char* clip = ImGui::GetClipboardText();
            vfx::VoiceDef nv;
            std::string nm;
            int ic = 0;
            if (clip && vfx::ParseShareCode(clip, nv, nm, ic)) {
                v = nv;
                snprintf(g_vb.name, sizeof(g_vb.name), "%s", nm.c_str());
                g_vb.icon = ic;
                changed = true;
                g_vb.msg = "Loaded \"" + nm + "\".";
            } else {
                g_vb.msg = "No voice code found. Copy a code that starts with LMV1- first.";
            }
            g_vb.msgAt = ImGui::GetTime();
        }
        if (ImGui::GetTime() - g_vb.msgAt < 8) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(Col::dim, "%s", g_vb.msg.c_str());
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::EndChild();

    // ---- right: how it sounds
    ImGui::SameLine(0, S(22));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Col::card);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(18), S(10)));
    ImGui::BeginChild("##vbr", ImVec2(0, bodyH), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(S(10), S(5)));
    const int cols = ImGui::GetContentRegionAvail().x > S(460) ? 2 : 1;

    BSection("PITCH", nullptr);
    {
        int mode = v.monoHz > 0 ? 3 : v.hz > 0 ? 2 : v.semis != 0 ? 1 : 0;
        static const char* modes[] = {"Keep mine", "Shift", "Set pitch", "Robot"};
        int m = mode;
        if (Segmented("pitchmode", &m, modes, 4)) {
            float hz = v.hz, se = v.semis, mo = v.monoHz;
            v.hz = v.semis = v.monoHz = 0;
            if (m == 1) v.semis = se != 0 ? se : 5;
            if (m == 2) v.hz = hz > 0 ? hz : 220;
            if (m == 3) v.monoHz = mo > 0 ? mo : 110;
            changed = true;
        }
        if (ImGui::BeginTable("##pt", 1, ImGuiTableFlags_SizingStretchSame)) {
            if (m == 0) { ImGui::TableNextColumn(); ImGui::TextColored(Col::dim, "Your pitch stays as it is."); }
            if (m == 1) changed |= BSlider("Shift (semitones)", &v.semis, -24, 24, "%+.1f", 1, 0, "none", "Moves your pitch up or down by the same amount for everyone");
            if (m == 2) {
                changed |= BSlider("Lands on", &v.hz, 60, 450, "%.0f Hz", 1, 220, nullptr,
                                   "Anyone who uses this voice speaks at about this pitch: men ~85-155 Hz, women ~165-255 Hz, kids 250+");
            }
            if (m == 3) changed |= BSlider("Robot note", &v.monoHz, 50, 300, "%.0f Hz", 1, 110, nullptr, "Every word on one flat note");
            ImGui::EndTable();
        }
    }
    BSection("THROAT SIZE", "changes who you sound like, not just how high");
    {
        int tm = (v.tract > 0 || v.form != 1.0f) ? 1 : 0;
        static const char* tmodes[] = {"Keep mine", "Change"};
        int t2 = tm;
        if (Segmented("throatmode", &t2, tmodes, 2)) {
            if (t2 == 0) { v.tract = 0; v.form = 1; }
            else { v.tract = 1.17f; v.form = 1; }
            changed = true;
        }
        if (t2 == 1 && ImGui::BeginTable("##th", 1, ImGuiTableFlags_SizingStretchSame)) {
            if (v.tract > 0) {
                SetNextSliderText(TractWord(v.tract));
                changed |= BSlider("Throat", &v.tract, 0.6f, 1.6f, "%.2f", 1, 1.17f, nullptr, "Bigger = deeper and fuller, smaller = brighter and younger");
            } else {
                changed |= BSlider("Throat (fixed)", &v.form, 0.5f, 1.9f, "%.2fx", 1, 1.0f, nullptr, "Below 1 = bigger, above 1 = smaller");
            }
            ImGui::EndTable();
        }
    }
    BSection("CHARACTER", nullptr);
    if (ImGui::BeginTable("##ch", cols, ImGuiTableFlags_SizingStretchSame)) {
        changed |= BSlider("Auto-tune", &v.tune, 0, 1, "%.0f%%", 100, 0);
        changed |= BSlider("Growl", &v.growl, 0, 1, "%.0f%%", 100, 0, "off", "A rough, monster-like rasp");
        changed |= BSlider("Vibrato", &v.vibCents, 0, 80, "%.0f cents", 1, 0);
        if (v.vibCents > 0 && v.vibHz <= 0) v.vibHz = 5.5f;
        if (v.vibCents > 0) changed |= BSlider("Vibrato speed", &v.vibHz, 1, 10, "%.1f Hz", 1, 5.5f, nullptr);
        changed |= BSlider("Shaky", &v.jitter, 0, 40, "%.0f", 1, 0, "off", "Old, nervous or scared");
        changed |= BSlider("Breath", &v.breath, 0, 0.5f, "%.0f%%", 200, 0);
        changed |= BSlider("Whisper", &v.whisper, 0, 1, "%.0f%%", 100, 0, "off", "100% = no voice, only whisper");
        ImGui::EndTable();
    }
    BSection("TONE", nullptr);
    if (ImGui::BeginTable("##tn", cols, ImGuiTableFlags_SizingStretchSame)) {
        changed |= BSlider("Bass", &v.lowDb, -12, 12, "%+.0f dB", 1, 0, "0 dB");
        changed |= BSlider("Treble", &v.highDb, -12, 12, "%+.0f dB", 1, 0, "0 dB");
        if (BSlider("Presence", &v.peakDb, -12, 12, "%+.0f dB", 1, 0, "0 dB", "Cuts through the game (around 2.8 kHz)")) {
            if (v.peakHz <= 0) { v.peakHz = 2800; v.peakQ = 0.9f; }
            changed = true;
        }
        changed |= BSlider("Low cut", &v.hp, 0, 800, "%.0f Hz", 1, 0, "off", "Thinner: radios and phones cut the lows");
        float lpUi = v.lp > 0 ? v.lp : 16000.0f;
        if (lpUi >= 15900) SetNextSliderText("off");
        ImGui::TableNextColumn();
        ImGui::TextColored(Col::dim, "High cut");
        if (CoolSlider("##lp", &lpUi, 800, 16000, "%.0f Hz", 1, 16000, -1, ImGui::GetContentRegionAvail().x)) {
            v.lp = lpUi >= 15900 ? 0 : lpUi;
            changed = true;
        }
        ImGui::EndTable();
    }
    BSection("EFFECTS", nullptr);
    if (ImGui::BeginTable("##fx", cols, ImGuiTableFlags_SizingStretchSame)) {
        changed |= BSlider("Distortion", &v.drive, 0, 3, "%.0f%%", 33.34f, 0);
        if (BSlider("Metal", &v.ringMix, 0, 1, "%.0f%%", 100, 0, "off", "Ring modulator: robots and aliens")) {
            if (v.ringHz <= 0) v.ringHz = 70;
            changed = true;
        }
        if (v.ringMix > 0) changed |= BSlider("Metal pitch", &v.ringHz, 20, 400, "%.0f Hz", 1, 70, nullptr);
        {
            float lofi = v.crushBits > 0 ? (16.0f - v.crushBits) / 13.0f : 0.0f;
            if (BSlider("Lo-fi", &lofi, 0, 1, "%.0f%%", 100, 0, "off", "Old console / bad connection")) {
                if (lofi < 0.01f) { v.crushBits = 0; v.crushHz = 0; }
                else { v.crushBits = 16.0f - 13.0f * lofi; v.crushHz = 48000.0f - 40000.0f * lofi; }
                changed = true;
            }
        }
        changed |= BSlider("Chorus", &v.chorus, 0, 1, "%.0f%%", 100, 0, "off", "Sounds like more than one of you");
        changed |= BSlider("Flanger", &v.flanger, 0, 1, "%.0f%%", 100, 0, "off", "Swooshing jet sound");
        if (BSlider("Echo", &v.echoMix, 0, 0.8f, "%.0f%%", 125, 0)) {
            if (v.echoMs < 20) { v.echoMs = 250; v.echoFb = 0.35f; }
            changed = true;
        }
        if (v.echoMix > 0) {
            changed |= BSlider("Echo time", &v.echoMs, 40, 800, "%.0f ms", 1, 250, nullptr);
            changed |= BSlider("Echo repeats", &v.echoFb, 0, 0.85f, "%.0f%%", 117.6f, 0.35f, nullptr);
        }
        changed |= BSlider("Reverb", &v.reverb, 0, 0.8f, "%.0f%%", 125, 0, "off", "Room sound");
        if (v.reverb > 0) changed |= BSlider("Room size", &v.roomSize, 0.3f, 0.98f, "%.0f%%", 100, 0.8f, nullptr);
        ImGui::EndTable();
    }
    BSection("OUTPUT", nullptr);
    if (ImGui::BeginTable("##out", cols, ImGuiTableFlags_SizingStretchSame)) {
        changed |= BSlider("Volume", &v.gainDb, -12, 12, "%+.1f dB", 1, 0, "0 dB", "Match the level of your normal voice");
        ImGui::EndTable();
    }
    ImGui::Dummy(ImVec2(0, S(8)));
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    if (changed) vfx::SetCustom(idx, v, g_vb.name, g_vb.icon);

    // ---- footer
    ImGui::Dummy(ImVec2(0, S(4)));
    if (!g_vb.isNew) {
        if (g_vb.confirmDelete) {
            ImGui::PushStyleColor(ImGuiCol_Button, Col::red);
            if (ImGui::Button(I_DELETE "  Click again to delete")) { DeleteVoice(idx); close = true; }
            ImGui::PopStyleColor();
        } else if (GhostButton(I_DELETE "  Delete voice")) {
            g_vb.confirmDelete = true;
        }
    }
    float bw = S(130);
    ImGui::SameLine(RightX() - bw * 2 - S(8));
    if (GhostButton("Cancel", ImVec2(bw, 0))) cancel();
    ImGui::SameLine(0, S(8));
    if (AccentButton(I_CHECK "  Save", ImVec2(bw, 0))) {
        vfx::SetCustom(idx, v, g_vb.name, g_vb.icon);
        p.voice = idx;
        close = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) cancel();
    if (close) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void DrawFx() {
    Params& p = E->p;
    PageHeader("Voice FX", "Voices that adapt to your own voice, and how your mic opens. EARRAPE has its own page now.");

    DrawVoiceHero();
    ImGui::Dummy(ImVec2(0, S(4)));
    DrawVoiceList();
    DrawVoiceBuilder();

    ImGui::Dummy(ImVec2(0, S(4)));
    if (BeginGrid("fx2", 2)) {
        ImGui::TableNextColumn();
        CardBegin("##mode", "Mic mode", nullptr, I_MIC);
        static const char* modes[2] = {"Always on", "Push-to-talk"};
        int mode = p.micMode;
        if (Segmented("micmode", &mode, modes, 2)) p.micMode = mode;
        if (p.micMode == MM_PTT) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(Col::dim, "Talk key");
            ImGui::SameLine();
            HotkeyButton("pttfx", E->hk[HK_PTT], HK_PTT, nullptr, -FLT_MIN);
            if (!HkVk(E->hk[HK_PTT])) ImGui::TextColored(Col::warn, "Set a key, otherwise your mic stays closed.");
        }
        CardEnd();
        ImGui::Dummy(ImVec2(0, S(4)));
        CardBegin("##duck", "Auto-duck", &p.duckOn, nullptr);
        ImGui::TextColored(Col::dim, "Lower app audio for friends while you talk");
        CoolSliderA("##duckdb", p.duckDb, -30, 0, "%.0f dB", 1, -10.0f);
        CardEnd();
        EndGrid();
    }
}

// ================================================================== SOUNDBOARD
// ================================================================== EARRAPE
struct ErMode { const char* name; const char* desc; const char* icon; uint32_t col; };
static const ErMode kErModes[ER_COUNT] = {
    {"Clear", "Insanely loud, but every word stays understandable", I_MIC, 0x22C7E0},
    {"Crunchy", "Loud and distorted, still readable. More grit and bass", I_VOLUME, 0xFFB020},
    {"Destroyed", "Pure noise: hard clipping and max bass (the Loudmix 1.0 sound)", "\xE2\x98\xA0", 0xFF5B4F},
    {"Nuke", "Opens with a giant explosion, then your voice at max", "\xE2\x98\xA2", 0xFF3B1F},
    {"Air horn", "BWAA BWA BWAAAA, then a loud, clear voice", "\xEE\x9E\x89", 0xFF5FA2},
    {"Bass drop", "An 808 drop, then a sub bass an octave under your voice", "\xEE\x9F\xB5", 0x8F6BFF},
    {"Deep fried", "Crushed to 4 bits: the worst webcam mic ever made", "\xE2\x99\xA8", 0xFF8A00},
    {"Glitch", "Random stutters, chipmunk bursts, slow-mo and reverse", "\xE2\x96\x9A", 0x2EE6A0},
    {"Doom echo", "An echo that piles up into a wall of noise", "\xE2\x97\x8E", 0x4F8BFF},
    {"System error", "Error dings pile up until the PC freezes. More pop in while you talk", "\xEE\x9E\x83", 0x3A8DFF},
    {"Siren", "Wailing sirens and a piercing whistle, then you an octave up", "\xEE\x9E\x81", 0xFF2D55},
    {"Fart", "Your voice turns into a real fart, and people still understand you", "\xEE\x9D\x93", 0xA4C639},
};
static int CurErStyle() { return std::max(0, std::min(E->p.earrapeStyle.load(), ER_COUNT - 1)); }

static void ErTile(int i, float w, float h) {
    Params& p = E->p;
    const ErMode& m = kErModes[i];
    ImGui::PushID(i);
    ImVec2 q = ImGui::GetCursorScreenPos(), e(q.x + w, q.y + h);
    bool clicked = ImGui::InvisibleButton("t", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered(), sel = CurErStyle() == i;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec4 cc = HexCol(m.col);
    if (sel) {
        int v0 = dl->VtxBuffer.Size;
        dl->AddRectFilled(q, e, IM_COL32_WHITE, S(14));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, q, e, U32(cc), U32(Lerp4(cc, HexCol(0xFF2D55), 0.55f)));
    } else {
        dl->AddRectFilled(q, e, U32(hov ? Col::card2 : Col::bg), S(14));
        if (hov) dl->AddRect(q, e, U32(cc, 0.6f), S(14), S(1.5f));
    }
    float r = S(21);
    ImVec2 c(q.x + S(12) + r, q.y + h * 0.5f);
    dl->AddCircleFilled(c, r, sel ? IM_COL32(255, 255, 255, 60) : U32(cc, hov ? 0.26f : 0.16f));
    ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 1.25f);
    ImVec2 is = ImGui::CalcTextSize(m.icon);
    dl->AddText(ImVec2(c.x - is.x * 0.5f, c.y - is.y * 0.5f), sel ? IM_COL32_WHITE : U32(cc), m.icon);
    ImGui::PopFont();
    float tx = c.x + r + S(12), tw = e.x - S(12) - tx;
    ImGui::PushFont(g_fontBold, 0.0f);
    float lh = ImGui::GetTextLineHeight();
    dl->AddText(ImVec2(tx, c.y - lh - S(1)), sel ? IM_COL32_WHITE : U32(Col::text), m.name);
    float nameW = ImGui::CalcTextSize(m.name).x;
    ImGui::PopFont();
    if (er::HasIntro(i) && p.earrapeIntro) {  // a small badge: this one opens with a blast
        const char* b = "INTRO BLAST";
        ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 0.68f);
        ImVec2 bs = ImGui::CalcTextSize(b);
        ImVec2 b0(tx + nameW + S(8), c.y - lh * 0.5f - bs.y * 0.5f - S(3)), b1(b0.x + bs.x + S(10), b0.y + bs.y + S(4));
        if (b1.x < e.x - S(8)) {
            dl->AddRectFilled(b0, b1, sel ? IM_COL32(255, 255, 255, 55) : U32(cc, 0.2f), S(6));
            dl->AddText(ImVec2(b0.x + S(5), b0.y + S(2)), sel ? IM_COL32_WHITE : U32(cc), b);
        }
        ImGui::PopFont();
    }
    bool cut = TextFit(dl, ImVec2(tx, c.y + S(2)), sel ? IM_COL32(255, 255, 255, 215) : U32(Col::dim), m.desc, tw);
    if (hov && cut) ImGui::SetTooltip("%s", m.desc);
    if (clicked) p.earrapeStyle = i;
    ImGui::PopID();
}

static void ErGrid(int from, int to) {
    float avail = ImGui::GetContentRegionAvail().x, sp = S(10);
    int cols = std::max(1, std::min(3, (int)((avail + sp) / (S(260) + sp))));
    float tw = (avail - sp * (cols - 1)) / cols, th = S(70);
    for (int k = from; k < to; k++) {
        if ((k - from) % cols) ImGui::SameLine(0, sp);
        ErTile(k, tw, th);
    }
}

void DrawEarrape() {
    Params& p = E->p;
    PageHeader("EARRAPE", "Blast your mic for your friends. Pick a mode, then hold the button or your hotkey.");
    const int style = CurErStyle();
    const ErMode& m = kErModes[style];
    if (BeginGrid("erhero", 2)) {
        ImGui::TableNextColumn();
        CardBegin("##erbtn", nullptr);
        SmallCaps("MODE");
        ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.45f);
        ImGui::TextColored(HexCol(m.col), "%s  %s", m.icon, m.name);
        ImGui::PopFont();
        Dim("%s", m.desc);
        ImGui::Dummy(ImVec2(0, S(6)));
        DrawEarrapeButton(ImGui::GetContentRegionAvail().x, S(92));
        ImGui::Dummy(ImVec2(0, S(2)));
        {
            auto key = [](uint32_t k) { return HkVk(k) ? HotkeyName(k) : std::string("not set"); };
            Dim("Hold to blast, right-click to lock. Hotkeys: hold %s, toggle %s (change them in Hotkeys).",
                key(E->hk[HK_EARRAPE_HOLD]).c_str(), key(E->hk[HK_EARRAPE_TOGGLE]).c_str());
        }
        CardEnd();

        ImGui::TableNextColumn();
        CardBegin("##erset", "Settings", nullptr, I_SETTINGS);
        ImGui::TextColored(Col::dim, "Power");
        CoolSliderA("##erpow", p.earrapePowerDb, 10, 40, "+%.0f dB", 1, 30.0f);
        ImGui::Dummy(ImVec2(0, S(2)));
        ImGui::AlignTextToFramePadding();
        ToggleSwitchA("##erapps", p.earrapeApps);
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Also blast app audio (music / game)");
        ToggleSwitchA("##erintro", p.earrapeIntro);
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Intro blast");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The loud opening of Nuke, Air horn, Bass drop, System error, Siren and Fart.\nOff: they go straight to your voice.");
        bool lock = p.earrapeToggle;
        ToggleSwitch("##erlock", &lock);
        p.earrapeToggle = lock;
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Lock on");
        ImGui::Dummy(ImVec2(0, S(4)));
        if (er::HasIntro(style) && !p.earrapeIntro) Dim("Intro blast is off: %s goes straight to your voice.", m.name);
        else if (er::HasIntro(style)) Dim("%s plays its intro blast once every time you press. Power above +30 dB keeps it at full blast.", m.name);
        else Dim("Only your friends hear it, unless your own mic is turned up for you in the Mixer.");
        CardEnd();
        EndGrid();
    }
    ImGui::Dummy(ImVec2(0, S(4)));
    CardBegin("##ermodes", nullptr);
    SmallCaps("CHAOS");
    ImGui::SameLine(0, S(8));
    ImGui::TextColored(Col::dim, p.earrapeIntro ? "the new ones. Six of them open with a blast" : "the new ones. Intro blasts are off");
    ErGrid(kFirstChaos, ER_COUNT);
    ImGui::Dummy(ImVec2(0, S(8)));
    SmallCaps("CLASSIC");
    ErGrid(0, kFirstChaos);
    CardEnd();

    ImGui::Dummy(ImVec2(0, S(4)));
    CardBegin("##loud", "Always-on loudness", nullptr, I_VOLUME);
    if (BeginGrid("loudg", 3)) {
        ImGui::TableNextColumn();
        LabeledSlider("Mic boost", "##boost", p.boostDb, 0, 40, "+%.0f dB", 1, 0);
        ImGui::TableNextColumn();
        LabeledSlider("Bass boost", "##bass", p.bassDb, 0, 24, "+%.0f dB", 1, 0);
        ImGui::TableNextColumn();
        LabeledSlider("Distortion", "##dist", p.distortion, 0, 1, "%.0f%%", 100, 0);
        EndGrid();
    }
    if (p.boostDb > 18) ImGui::TextColored(Col::red, I_WARN "  Earrape territory");
    else Dim("These stay on all the time, not only while you hold EARRAPE.");
    CardEnd();
}

// ================================================================== sound trimmer
#define I_CUT "\xEE\xA3\x86"
static struct {
    std::shared_ptr<Clip> c;
    bool openReq = false;
    float s0 = 0, s1 = 0, fi = 0, fo = 0;      // what it was when opened (Cancel restores it)
    float a = 0, b = 0;                          // the selection, seconds
    float v0 = 0, v1 = 0;                        // visible range, seconds
    bool ready = false;
    int drag = 0;                                // 1 = start handle, 2 = end handle
    std::vector<ImVec2> peaks;                   // min/max per pixel column of the visible range
    float pv0 = -1, pv1 = -1;
    int pw = 0;
} g_tr;

static void OpenTrimmer(const std::shared_ptr<Clip>& c) {
    g_tr.c = c;
    g_tr.openReq = true;
    g_tr.ready = false;
    g_tr.drag = 0;
    g_tr.s0 = c->trimStart; g_tr.s1 = c->trimEnd; g_tr.fi = c->fadeIn; g_tr.fo = c->fadeOut;
}

static std::string TimeStr(float t) {
    t = std::max(0.0f, t);
    int m = (int)(t / 60);
    char b[32];
    snprintf(b, sizeof(b), "%d:%06.3f", m, t - m * 60);
    return b;
}

static void TrimApply() {
    Clip* c = g_tr.c.get();
    const float len = c->Seconds();
    c->trimStart = g_tr.a < 0.0005f ? 0.0f : g_tr.a;
    c->trimEnd = g_tr.b > len - 0.0005f ? 0.0f : g_tr.b;
}

static void TrimPeaks(int w) {
    const Clip* c = g_tr.c.get();
    if (g_tr.pw == w && g_tr.pv0 == g_tr.v0 && g_tr.pv1 == g_tr.v1) return;
    g_tr.pw = w; g_tr.pv0 = g_tr.v0; g_tr.pv1 = g_tr.v1;
    g_tr.peaks.assign(w, ImVec2(0, 0));
    const size_t total = c->pcm.size() / 2;
    const float* d = c->pcm.data();
    for (int x = 0; x < w; x++) {
        size_t i0 = (size_t)std::max(0.0, (g_tr.v0 + (g_tr.v1 - g_tr.v0) * x / (double)w) * kRate);
        size_t i1 = (size_t)std::max(0.0, (g_tr.v0 + (g_tr.v1 - g_tr.v0) * (x + 1) / (double)w) * kRate);
        i0 = std::min(i0, total); i1 = std::min(std::max(i1, i0 + 1), total);
        size_t step = std::max<size_t>(1, (i1 - i0) / 2000);  // long views: sample the column
        float lo = 0, hi = 0;
        for (size_t i = i0; i < i1; i += step) {
            float v = 0.5f * (d[2 * i] + d[2 * i + 1]);
            lo = std::min(lo, v); hi = std::max(hi, v);
        }
        g_tr.peaks[x] = ImVec2(lo, hi);
    }
}

// finds where the sound really starts and ends (cuts leading and trailing silence)
static void TrimSilence() {
    const Clip* c = g_tr.c.get();
    const size_t total = c->pcm.size() / 2;
    const float* d = c->pcm.data();
    float pk = 0;
    for (size_t i = 0; i < 2 * total; i++) pk = std::max(pk, fabsf(d[i]));
    float thr = std::max(pk * 0.03f, 0.002f);
    size_t first = 0, last = total;
    for (size_t i = 0; i < total; i++) if (std::max(fabsf(d[2 * i]), fabsf(d[2 * i + 1])) > thr) { first = i; break; }
    for (size_t i = total; i-- > 0;) if (std::max(fabsf(d[2 * i]), fabsf(d[2 * i + 1])) > thr) { last = i + 1; break; }
    if (last <= first) return;
    g_tr.a = std::max(0.0f, first / (float)kRate - 0.01f);
    g_tr.b = std::min(c->Seconds(), last / (float)kRate + 0.04f);
}

static void DrawTrimmer() {
    if (g_tr.openReq) { g_tr.openReq = false; ImGui::OpenPopup("Trim sound"); }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(std::min(vp->WorkSize.x * 0.9f, S(980)), 0), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, Col::bg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(22), S(18)));
    if (!ImGui::BeginPopupModal("Trim sound", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        if (g_tr.c && !g_tr.openReq) { E->StopPreview(); g_tr.c.reset(); }
        return;
    }
    Clip* c = g_tr.c.get();
    bool close = false;
    auto cancel = [&] {
        if (c) { c->trimStart = g_tr.s0; c->trimEnd = g_tr.s1; c->fadeIn = g_tr.fi; c->fadeOut = g_tr.fo; }
        close = true;
    };
    const float W = std::min(vp->WorkSize.x * 0.9f, S(980)) - S(44);

    // ---- header
    ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.5f);
    ImGui::TextUnformatted("Trim sound");
    ImGui::PopFont();
    ImGui::SameLine(0, S(14));
    ImGui::AlignTextToFramePadding();
    std::string nm = c ? ToUtf8(c->name) : "";
    ImGui::TextColored(Col::dim, "%s", nm.c_str());
    ImGui::SameLine(W + S(22) - ImGui::GetFrameHeight());
    if (IconButton("\xEE\x9C\x91", "close", "Close without saving")) cancel();
    ImGui::Dummy(ImVec2(W, S(2)));

    if (!c || c->failed) {
        Dim("Loudmix can't read this file.");
        if (GhostButton("Close", ImVec2(S(120), 0))) close = true;
    } else if (!c->loaded) {
        Dim("Loading the sound...");
    } else {
        const float len = c->Seconds();
        if (!g_tr.ready) {
            g_tr.ready = true;
            g_tr.a = std::min(c->trimStart.load(), len);
            g_tr.b = c->trimEnd > 0 ? std::min(c->trimEnd.load(), len) : len;
            if (g_tr.b <= g_tr.a + 0.01f) { g_tr.a = 0; g_tr.b = len; }
            g_tr.v0 = 0; g_tr.v1 = len; g_tr.pw = 0;
        }
        const float minLen = 0.05f;

        // ---- waveform
        const float wh = S(180), rulerH = S(20);
        ImVec2 q = ImGui::GetCursorScreenPos(), e(q.x + W, q.y + wh);
        ImGui::InvisibleButton("wave", ImVec2(W, wh));
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float span = std::max(g_tr.v1 - g_tr.v0, 1e-4f);
        auto toX = [&](float t) { return q.x + (t - g_tr.v0) / span * W; };
        auto toT = [&](float x) { return Clamp(g_tr.v0 + (x - q.x) / W * span, 0.0f, len); };
        const float mx = ImGui::GetIO().MousePos.x;
        // zoom with the wheel, around the mouse
        if (hov && ImGui::GetIO().MouseWheel != 0) {
            float at = toT(mx), k = ImGui::GetIO().MouseWheel > 0 ? 0.8f : 1.25f;
            float ns = Clamp(span * k, 0.05f, len);
            float f = (mx - q.x) / W;
            g_tr.v0 = Clamp(at - ns * f, 0.0f, std::max(0.0f, len - ns));
            g_tr.v1 = g_tr.v0 + ns;
        }
        const float xa = toX(g_tr.a), xb = toX(g_tr.b), grab = S(10);
        if (ImGui::IsItemActivated()) {
            if (fabsf(mx - xa) < grab && fabsf(mx - xa) <= fabsf(mx - xb)) g_tr.drag = 1;
            else if (fabsf(mx - xb) < grab) g_tr.drag = 2;
            else if (mx < xa) g_tr.drag = 1;
            else if (mx > xb) g_tr.drag = 2;
            else { g_tr.drag = 0; E->PreviewClip(g_tr.c, toT(mx)); }  // click inside: listen from there
        }
        const bool mouseOk = ImGui::IsMousePosValid();
        if (act && mouseOk && g_tr.drag == 1) g_tr.a = Clamp(toT(mx), 0.0f, g_tr.b - minLen);
        if (act && mouseOk && g_tr.drag == 2) g_tr.b = Clamp(toT(mx), g_tr.a + minLen, len);
        if (ImGui::IsItemDeactivated() && g_tr.drag) {  // let go of a handle: hear the new cut
            TrimApply();
            E->PreviewClip(g_tr.c, g_tr.drag == 1 ? g_tr.a : std::max(g_tr.a, g_tr.b - 1.5f));
            g_tr.drag = 0;
        }
        if (act && g_tr.drag) TrimApply();

        TrimPeaks((int)W);
        dl->AddRectFilled(q, ImVec2(e.x, e.y + rulerH), U32(Col::card), S(12));
        const float mid = q.y + wh * 0.5f, amp = wh * 0.44f;
        ImU32 inCol = U32(Acc1()), outCol = U32(Col::dim, 0.45f);
        for (int x = 0; x < (int)g_tr.peaks.size(); x++) {
            float t = g_tr.v0 + span * (x + 0.5f) / W;
            ImVec2 pk = g_tr.peaks[x];
            float y0 = mid - pk.y * amp, y1 = mid - pk.x * amp;
            if (y1 - y0 < 1) { y0 -= 0.5f; y1 += 0.5f; }
            dl->AddLine(ImVec2(q.x + x + 0.5f, y0), ImVec2(q.x + x + 0.5f, y1), (t >= g_tr.a && t <= g_tr.b) ? inCol : outCol);
        }
        dl->AddLine(ImVec2(q.x, mid), ImVec2(e.x, mid), IM_COL32(255, 255, 255, 20));
        // shade what gets cut
        dl->PushClipRect(q, ImVec2(e.x, e.y + rulerH), true);
        if (xa > q.x) dl->AddRectFilled(q, ImVec2(xa, e.y), IM_COL32(0, 0, 0, 110), S(12), ImDrawFlags_RoundLeft);
        if (xb < e.x) dl->AddRectFilled(ImVec2(xb, q.y), e, IM_COL32(0, 0, 0, 110), S(12), ImDrawFlags_RoundRight);
        // fades
        if (c->fadeIn > 0) dl->AddLine(ImVec2(xa, e.y - S(6)), ImVec2(toX(g_tr.a + c->fadeIn), q.y + S(6)), U32(Col::text, 0.5f), S(1.5f));
        if (c->fadeOut > 0) dl->AddLine(ImVec2(toX(g_tr.b - c->fadeOut), q.y + S(6)), ImVec2(xb, e.y - S(6)), U32(Col::text, 0.5f), S(1.5f));
        // handles
        for (int h = 0; h < 2; h++) {
            float x = h ? xb : xa;
            bool hot = g_tr.drag == h + 1 || (hov && !act && fabsf(mx - x) < grab);
            ImU32 col = hot ? IM_COL32_WHITE : U32(Acc2());
            dl->AddLine(ImVec2(x, q.y), ImVec2(x, e.y), col, S(2.5f));
            ImVec2 t0(h ? x - S(14) : x, q.y), t1(h ? x : x + S(14), q.y + S(24));
            dl->AddRectFilled(t0, t1, col, S(4), h ? ImDrawFlags_RoundLeft : ImDrawFlags_RoundRight);
        }
        // playhead
        float pp = c->previewPos;
        if (pp >= 0) {
            float x = toX(pp);
            if (x >= q.x && x <= e.x) dl->AddLine(ImVec2(x, q.y), ImVec2(x, e.y), IM_COL32_WHITE, S(1.5f));
        }
        // ruler
        float stepT = 0.01f;
        for (float s : {0.01f, 0.02f, 0.05f, 0.1f, 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 15.0f, 30.0f, 60.0f})
            if (W / (span / s) >= S(80)) { stepT = s; break; } else stepT = s;
        for (float t = ceilf(g_tr.v0 / stepT) * stepT; t <= g_tr.v1 + 1e-4f; t += stepT) {
            float x = toX(t);
            dl->AddLine(ImVec2(x, e.y), ImVec2(x, e.y + S(4)), U32(Col::dim, 0.6f));
            char lb[24];
            if (stepT >= 1) snprintf(lb, sizeof(lb), "%d:%02d", (int)(t + 0.5f) / 60, (int)(t + 0.5f) % 60);
            else snprintf(lb, sizeof(lb), "%.*fs", stepT >= 0.1f ? 1 : 2, t);
            dl->AddText(ImVec2(x + S(3), e.y + S(2)), U32(Col::dim, 0.8f), lb);
        }
        dl->PopClipRect();
        if (hov && !act) {
            bool nearH = fabsf(mx - xa) < grab || fabsf(mx - xb) < grab;
            if (nearH) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        }
        ImGui::Dummy(ImVec2(W, rulerH));
        Dim("Drag the edges to cut. Click inside to listen from there. Scroll to zoom.");
        ImGui::Dummy(ImVec2(0, S(4)));

        // ---- start / end / length with fine nudges
        // ---- start / end / length, with 10 ms nudges (hold to repeat)
        auto nudger = [&](const char* id, float& v, float lo, float hi) {
            ImGui::PushID(id);
            ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
            bool ch = false;
            if (IconButton("\xEE\x9D\xAB", "l", "10 ms earlier")) { v = Clamp(v - 0.01f, lo, hi); ch = true; }
            ImGui::SameLine(0, S(6));
            ImGui::AlignTextToFramePadding();
            ImGui::PushFont(g_fontBold, 0.0f);
            ImGui::TextUnformatted(TimeStr(v).c_str());
            ImGui::PopFont();
            ImGui::SameLine(0, S(6));
            if (IconButton("\xEE\x9D\xAC", "r", "10 ms later")) { v = Clamp(v + 0.01f, lo, hi); ch = true; }
            ImGui::PopItemFlag();
            ImGui::PopID();
            if (ch) TrimApply();
        };
        const float x0 = ImGui::GetCursorPosX(), colW = S(200);
        SmallCaps("START");
        ImGui::SameLine(x0 + colW);
        SmallCaps("END");
        ImGui::SameLine(x0 + colW * 2);
        SmallCaps("LENGTH");
        nudger("st", g_tr.a, 0.0f, g_tr.b - minLen);
        ImGui::SameLine(x0 + colW);
        nudger("en", g_tr.b, g_tr.a + minLen, len);
        ImGui::SameLine(x0 + colW * 2);
        ImGui::AlignTextToFramePadding();
        ImGui::PushFont(g_fontBold, 0.0f);
        ImGui::Text("%.2f s", g_tr.b - g_tr.a);
        ImGui::PopFont();
        ImGui::SameLine(0, S(6));
        ImGui::TextColored(Col::dim, "of %.2f s", len);

        ImGui::Dummy(ImVec2(0, S(8)));
        // ---- tools
        const bool previewing = c->previewPos >= 0;
        if (previewing) { if (AccentButton(I_STOP "  Stop", ImVec2(S(150), 0))) E->StopPreview(); }
        else if (AccentButton(I_PLAY "  Play trimmed", ImVec2(S(150), 0))) E->PreviewClip(g_tr.c, g_tr.a);
        ImGui::SameLine(0, S(8));
        if (GhostButton(I_CUT "  Cut silence")) { TrimSilence(); TrimApply(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cuts the quiet part at the start and the end");
        ImGui::SameLine(0, S(8));
        if (GhostButton(I_REFRESH "  Reset")) { g_tr.a = 0; g_tr.b = len; c->fadeIn = 0; c->fadeOut = 0; TrimApply(); g_tr.v0 = 0; g_tr.v1 = len; }
        ImGui::SameLine(0, S(8));
        if (GhostButton(I_SEARCH "  Zoom to cut")) {
            float pad = (g_tr.b - g_tr.a) * 0.08f + 0.02f;
            g_tr.v0 = std::max(0.0f, g_tr.a - pad); g_tr.v1 = std::min(len, g_tr.b + pad);
        }
        ImGui::SameLine(0, S(8));
        ImGui::BeginDisabled(g_tr.v0 <= 0 && g_tr.v1 >= len);
        if (GhostButton("Show all")) { g_tr.v0 = 0; g_tr.v1 = len; }
        ImGui::EndDisabled();
        if (!E->CanPreview()) ImGui::TextColored(Col::warn, I_HEADPH "  Pick your headphones in Settings to hear previews.");
        else Dim("Previews play only in your headphones, never to friends.");

        ImGui::Dummy(ImVec2(0, S(6)));
        // ---- fades
        if (BeginGrid("fades", 2)) {
            float maxF = std::max(0.0f, std::min(5.0f, (g_tr.b - g_tr.a) * 0.5f));
            ImGui::TableNextColumn();
            ImGui::TextColored(Col::dim, "Fade in");
            float fi = c->fadeIn;
            if (fi == 0) SetNextSliderText("off");
            if (CoolSlider("##fi", &fi, 0, std::max(maxF, 0.01f), "%.2f s", 1, 0.0f)) c->fadeIn = fi;
            ImGui::TableNextColumn();
            ImGui::TextColored(Col::dim, "Fade out");
            float fo = c->fadeOut;
            if (fo == 0) SetNextSliderText("off");
            if (CoolSlider("##fo", &fo, 0, std::max(maxF, 0.01f), "%.2f s", 1, 0.0f)) c->fadeOut = fo;
            EndGrid();
        }
    }

    // ---- footer
    ImGui::Dummy(ImVec2(0, S(10)));
    float bw = S(130);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + W - bw * 2 - S(10));
    if (GhostButton("Cancel", ImVec2(bw, 0))) cancel();
    ImGui::SameLine(0, S(10));
    ImGui::BeginDisabled(!c || !c->loaded);
    if (AccentButton(I_CHECK "  Save", ImVec2(bw, 0))) { TrimApply(); close = true; }
    ImGui::EndDisabled();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) cancel();
    if (close) {
        E->StopPreview();
        g_tr.c.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void AddSounds() {
    std::vector<wchar_t> buf(32768, 0);
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"Audio files\0*.mp3;*.wav;*.m4a;*.aac;*.wma;*.flac\0All files\0*.*\0";
    ofn.lpstrFile = buf.data();
    ofn.nMaxFile = (DWORD)buf.size();
    ofn.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        std::wstring first = buf.data();
        const wchar_t* q = buf.data() + first.size() + 1;
        if (!*q) OpenTrimmer(E->AddClip(first));  // one sound: open the trimmer right away
        else for (; *q; q += wcslen(q) + 1) E->AddClip(first + L"\\" + q);
    }
}

// ---- rename a soundboard sound
static struct {
    std::shared_ptr<Clip> clip;
    char name[96] = "";
    bool openReq = false, focus = false;
} g_rn;

static void OpenRename(const std::shared_ptr<Clip>& c) {
    g_rn.clip = c;
    snprintf(g_rn.name, sizeof(g_rn.name), "%s", ToUtf8(c->name).c_str());
    g_rn.openReq = true;
    g_rn.focus = true;
}

static void DrawRename() {
    if (g_rn.openReq) { g_rn.openReq = false; ImGui::OpenPopup("Rename sound"); }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(440), 0), ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, Col::bg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(22), S(18)));
    if (ImGui::BeginPopupModal("Rename sound", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.35f);
        ImGui::TextUnformatted("Rename sound");
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, S(4)));
        if (g_rn.focus) { ImGui::SetKeyboardFocusHere(); g_rn.focus = false; }
        ImGui::SetNextItemWidth(-1);
        bool enter = ImGui::InputTextWithHint("##rn", "Sound name", g_rn.name, sizeof(g_rn.name),
                                              ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        Dim("Only changes the name in Loudmix. Leave it empty to use the file's name.");
        ImGui::Dummy(ImVec2(0, S(8)));
        const float bw = S(120), W = ImGui::GetContentRegionAvail().x;
        bool close = false;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + W - bw * 2 - S(10));
        if (GhostButton("Cancel", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) close = true;
        ImGui::SameLine(0, S(10));
        if (AccentButton(I_CHECK "  Save", ImVec2(bw, 0)) || enter) {
            std::string n = g_rn.name;
            for (auto& ch : n) if (ch == '|' || ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
            while (!n.empty() && n.back() == ' ') n.pop_back();
            while (!n.empty() && n.front() == ' ') n.erase(n.begin());
            if (g_rn.clip) {
                LockX l(E->lock);
                g_rn.clip->name = n.empty() ? Engine::DefaultClipName(g_rn.clip->path) : FromUtf8(n);
            }
            close = true;
        }
        if (close) { g_rn.clip.reset(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void DrawSoundboard() {
    std::vector<std::shared_ptr<Clip>> clips;
    { LockS l(E->lock); clips = E->clips; }
    PageHeader("Soundboard", "Friends and you both hear these. Press a sound's key again to stop it.");
#ifdef LOUDMIX_UI_PREVIEW
    static bool pvLoad = true;  // no engine in the preview: decode here, and open the trimmer when asked
    if (pvLoad) {
        pvLoad = false;
        for (auto& c : clips) {
            std::vector<float> pcm;
            if (DecodeAudioFile(c->path, pcm, 120)) { c->pcm.swap(pcm); c->loaded = true; } else c->failed = true;
        }
        if (getenv("LOUDMIX_PREVIEW_TRIM") && !clips.empty()) {
            OpenTrimmer(clips[0]);
            float ts = (float)atof(getenv("LOUDMIX_PREVIEW_TRIM"));
            if (ts > 0) clips[0]->trimStart = ts;
        }
    }
#endif
    DrawTrimmer();
    DrawRename();
    if (AccentButton(I_ADD "  Add sounds")) AddSounds();
    ImGui::SameLine();
    if (GhostButton(I_STOP "  Stop all")) E->StopAllClips();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Col::dim, "Stop-all key: %s", HotkeyName(E->hk[HK_SB_STOP]).c_str());
    ImGui::Dummy(ImVec2(0, S(4)));
    if (clips.empty()) {
        CardBegin("##empty", nullptr);
        ImGui::Dummy(ImVec2(0, S(20)));
        Dim("No sounds yet. Add MP3 or WAV files (up to 2 minutes each), give each one a hotkey, and spam away.");
        ImGui::Dummy(ImVec2(0, S(20)));
        CardEnd();
        return;
    }
    float avail = ImGui::GetContentRegionAvail().x, sp = S(12);
    int cols = std::max(1, (int)((avail + sp) / (S(250) + sp)));
    float pw = (avail - sp * (cols - 1)) / cols;
    if (BeginGrid("pads", cols)) {
        for (auto& c : clips) {
            ImGui::TableNextColumn();
            ImGui::PushID(c.get());
            bool playing = c->playing;
            CardBegin("##pad", nullptr);
            float w = ImGui::GetContentRegionAvail().x;
            ImVec2 q = ImGui::GetCursorScreenPos();
            float bh = S(64);
            ImGui::BeginDisabled(!c->loaded);
            bool clicked = ImGui::InvisibleButton("play", ImVec2(w, bh));
            ImGui::EndDisabled();
            bool hov = ImGui::IsItemHovered();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 e(q.x + w, q.y + bh);
            if (playing) {
                int v0 = dl->VtxBuffer.Size;
                dl->AddRectFilled(q, e, IM_COL32_WHITE, S(10));
                ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, q, e, U32(Acc1()), U32(Acc2()));
            } else {
                dl->AddRectFilled(q, e, U32(hov ? Col::card2 : Col::bg), S(10));
            }
            ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 1.4f);
            const char* ic = playing ? I_STOP : I_PLAY;
            ImVec2 is = ImGui::CalcTextSize(ic);
            dl->AddText(ImVec2(q.x + S(16), q.y + (bh - is.y) / 2), playing ? IM_COL32_WHITE : U32(Acc1()), ic);
            ImGui::PopFont();
            std::string nm = ToUtf8(c->name);
            ImGui::PushFont(g_fontBold, 0.0f);
            dl->PushClipRect(q, ImVec2(e.x - S(8), e.y), true);
            dl->AddText(ImVec2(q.x + S(52), q.y + S(14)), playing ? IM_COL32_WHITE : U32(Col::text), nm.c_str());
            dl->PopClipRect();
            ImGui::PopFont();
            char stb[64];
            const bool trimmed = c->trimStart > 0 || c->trimEnd > 0;
            if (c->loaded) {
                float a = c->trimStart, b = c->trimEnd > 0 ? std::min(c->trimEnd.load(), c->Seconds()) : c->Seconds();
                snprintf(stb, sizeof(stb), "%s  \xC2\xB7  %.1f s%s", playing ? "playing" : "click to play", std::max(0.0f, b - a), trimmed ? " (trimmed)" : "");
            }
            const char* st = !c->failed ? (!c->loaded ? "loading..." : stb)
                             : (GetFileAttributesW(c->path.c_str()) == INVALID_FILE_ATTRIBUTES ? "file is gone: add it again" : "can't read this file");
            dl->AddText(ImVec2(q.x + S(52), q.y + S(36)), c->failed ? U32(Col::red) : (playing ? IM_COL32(255, 255, 255, 210) : U32(Col::dim)), st);
            if (clicked) E->ToggleClip(c);
            HotkeyButton("hk", c->hotkey, 1000, c, w - 3 * (ImGui::GetFrameHeight() + S(6)));
            ImGui::SameLine(0, S(6));
            if (IconButton(I_EDIT, "rn", "Rename")) OpenRename(c);
            ImGui::SameLine(0, S(6));
            ImGui::BeginDisabled(!c->loaded);
            if (IconButton(I_CUT, "t", "Trim this sound")) OpenTrimmer(c);
            ImGui::EndDisabled();
            ImGui::SameLine(0, S(6));
            if (IconButton(I_DELETE, "d", "Remove sound (Loudmix keeps its own copy until you do this)")) E->RemoveClip(c);
            CoolSliderA("##v", c->vol, 0, 2, "%.0f%%", 100, 1.0f);
            CardEnd();
            ImGui::PopID();
        }
        EndGrid();
    }
    (void)pw;
}

// ================================================================== HOTKEYS
void DrawHotkeys() {
    PageHeader("Hotkeys", "Work everywhere, also inside games, and never block the key for other apps.");
    static const char* labels[HK_COUNT] = {
        "Push-to-talk (hold)", "Push-to-mute (hold)", "Mute / unmute mic", "EARRAPE while held", "EARRAPE on / off",
        "Next voice effect", "Apps louder for friends (+10%)", "Apps quieter for friends (-10%)", "Mute / unmute apps for friends",
        "Stop all soundboard sounds", "Save a clip (instant replay)"};
    CardBegin("##hk", nullptr);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(S(8), S(8)));
    if (ImGui::BeginTable("hk", 2, ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, S(260));
        for (int i = 0; i < HK_COUNT; i++) {
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(labels[i]);
            ImGui::TableNextColumn();
            HotkeyButton("k", E->hk[i], i, nullptr, -FLT_MIN);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
    CardEnd();
    ImGui::Dummy(ImVec2(0, S(4)));
    Dim("Soundboard keys are set on each sound pad. If a game runs as administrator, Windows hides its key presses from normal apps - "
        "then start Loudmix as administrator too.");
}

// ================================================================== SETTINGS
int DeviceCombo(const char* label, const std::vector<DevInfo>& devs, std::wstring& current, const char* autoLabel) {
    std::string preview = autoLabel;
    for (auto& d : devs) if (d.id == current) preview = ToUtf8(d.name);
    if (!current.empty() && preview == autoLabel) preview = "(device not connected)";
    int changed = 0;
    ImGui::TextColored(Col::dim, "%s", label);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::PushID(label);
    if (ImGui::BeginCombo("##c", preview.c_str())) {
        if (ImGui::Selectable(autoLabel, current.empty())) { current.clear(); changed = 1; }
        for (auto& d : devs) {
            std::string n = ToUtf8(d.name) + (d.isDefault ? "  (Windows default)" : "");
            if (ImGui::Selectable(n.c_str(), d.id == current)) { current = d.id; changed = 1; }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changed;
}

void SwitchRow(const char* label, bool* v) {
    ToggleSwitch(label, v);
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
}
void SwitchRowA(const char* label, std::atomic<bool>& v) {
    bool b = v;
    SwitchRow(label, &b);
    v = b;
}

static void DrawLicenses();
#include "ui_clips.inc"

void DrawSettings() {
    Params& p = E->p;
    if (g_devVersionSeen != E->devicesVersion) {
        g_devVersionSeen = E->devicesVersion;
        g_micDevs = Engine::ListDevices(eCapture);
        g_outDevs = Engine::ListDevices(eRender);
    }
    std::wstring micId, frId, monId;
    { LockS l(E->lock); micId = E->micId; frId = E->friendsId; monId = E->monitorId; }
    PageHeader("Settings", nullptr);
    if (!BeginGrid("set", 2)) return;
    ImGui::TableNextColumn();
    CardBegin("##dev", "Devices", nullptr, I_HEADPH);
    if (DeviceCombo("Your microphone", g_micDevs, micId, "Windows default microphone")) {
        { LockX l(E->lock); E->micId = micId; }
        E->RequestReopen(true, false, false);
    }
    if (DeviceCombo("Friends output (virtual mic)", g_outDevs, frId, "Automatic: VB-CABLE")) {
        { LockX l(E->lock); E->friendsId = frId; }
        E->RequestReopen(false, true, false);
    }
    if (DeviceCombo("Your headphones", g_outDevs, monId, "Windows default output")) {
        { LockX l(E->lock); E->monitorId = monId; }
        E->RequestReopen(false, false, true);
    }
    ImGui::Dummy(ImVec2(0, S(2)));
    if (GhostButton(I_REFRESH "  Reconnect devices")) { g_devVersionSeen = -1; E->RequestReopen(true, true, true); }
    ImGui::SameLine();
    if (GhostButton("Windows sound settings")) ShellExecuteW(nullptr, L"open", L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
    CardEnd();

    ImGui::Dummy(ImVec2(0, S(4)));
    CardBegin("##vm", "Virtual mic (VB-CABLE)", nullptr, I_PEOPLE);
    ImGui::TextColored(E->cableInstalled ? Col::green : Col::warn, E->cableInstalled ? I_CHECK "  Installed" : I_WARN "  Not installed");
    ImGui::SameLine();
    const bool bundled = VbCableBundled();
    if (GhostButton(E->cableInstalled ? (bundled ? "Open setup (repair / remove)" : "VB-CABLE website") : "Install virtual mic")) {
        if (E->cableInstalled && !bundled) OpenVbCablePage();
        else InstallCable("VB-CABLE setup opened. Click Install Driver (or Remove Driver).");
    }
    Dim("%s", bundled ? "1. Install the virtual mic once (needs admin, works offline)."
                      : "1. Install the free VB-CABLE virtual mic once (Loudmix shows you how).");
    Dim(
        "2. In Discord (or your game): Settings > Voice > Input Device = \"CABLE Output (VB-Audio Virtual Cable)\".\n"
        "3. In Discord turn OFF Noise Suppression (Krisp), Echo Cancellation and Automatic Gain Control, and set Input Sensitivity "
        "by hand - otherwise Discord filters out music and squashes earrape. Use Loudmix's AI noise removal instead.");
    ImGui::Dummy(ImVec2(0, S(2)));
    bool hide = p.hideFromRecorders;
    SwitchRow("Hide Loudmix from screen recorders", &hide);
    if (hide != p.hideFromRecorders) { p.hideFromRecorders = hide; E->RequestReopen(false, true, false); }
    if (!hide)
        Dim("Recorders that capture \"all apps\" (OBS, Medal, Retake...) may record your voice twice: once from the virtual mic and once from Loudmix.");
    else if (E->friendsOk && !E->friendsHidden)
        ImGui::TextColored(Col::warn, I_WARN "  Couldn't hide: another app is using CABLE Input, or exclusive mode is off for it in Windows Sound settings.");
    else
        Dim("Recorders get your voice once, from the virtual mic, instead of twice.");
    CardEnd();

    ImGui::TableNextColumn();
    CardBegin("##look", "Appearance", nullptr, I_PALETTE);
    ImGui::TextColored(Col::dim, "Accent color");
    for (int i = 0; i < ThemeCount(); i++) {
        if (i) ImGui::SameLine(0, S(10));
        ImGui::PushID(i);
        ImVec2 q = ImGui::GetCursorScreenPos();
        float d = S(44);
        if (ImGui::InvisibleButton("th", ImVec2(d, d + S(18)))) { U->theme = i; SetTheme(i); }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec4 c1 = ThemeAcc(i, 0), c2 = ThemeAcc(i, 1);
        int v0 = dl->VtxBuffer.Size;
        dl->AddRectFilled(q, ImVec2(q.x + d, q.y + d), IM_COL32_WHITE, S(12));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, q, ImVec2(q.x + d, q.y + d), U32(c1), U32(c2));
        if (U->theme == i) dl->AddRect(ImVec2(q.x - S(3), q.y - S(3)), ImVec2(q.x + d + S(3), q.y + d + S(3)), IM_COL32_WHITE, S(14), S(2));
        ImVec2 ts = ImGui::CalcTextSize(ThemeName(i));
        dl->AddText(ImVec2(q.x + (d - ts.x) / 2, q.y + d + S(3)), U32(Col::dim), ThemeName(i));
        ImGui::PopID();
    }
    CardEnd();

    ImGui::Dummy(ImVec2(0, S(4)));
    CardBegin("##up", "Updates", nullptr, I_SYNC);
    UpdateStatus us = UpdaterGet();
    ImGui::Text("You have Loudmix %s", APP_VERSION);
    switch (us.state) {
        case UP_CHECKING: ImGui::TextColored(Col::dim, "Checking for updates..."); break;
        case UP_LATEST: ImGui::TextColored(Col::green, I_CHECK "  You're on the latest version"); break;
        case UP_AVAILABLE: ImGui::TextColored(Acc1(), "Version %s is available", us.latest.c_str()); break;
        case UP_DOWNLOADING: ImGui::TextColored(Col::dim, "Downloading... %.0f%%", us.progress * 100); break;
        case UP_READY: ImGui::TextColored(Col::green, "Installed %s - restart to finish", us.latest.c_str()); break;
        case UP_ERROR: ImGui::PushStyleColor(ImGuiCol_Text, Col::warn); ImGui::TextWrapped("%s", us.error.c_str()); ImGui::PopStyleColor(); break;
        case UP_NOREPO: Dim("Update checks aren't set up in this build yet."); break;
        default: break;
    }
    if (us.state == UP_AVAILABLE) {
        if (AccentButton("Update now")) UpdaterInstall();
        ImGui::SameLine();
    } else if (us.state == UP_READY) {
        if (AccentButton("Restart now")) g_restart = true;
        ImGui::SameLine();
    }
    ImGui::BeginDisabled(us.state == UP_CHECKING || us.state == UP_DOWNLOADING);
    if (GhostButton(I_REFRESH "  Check now")) UpdaterCheck(Repo());
    ImGui::EndDisabled();
    SwitchRow("Check for updates when Loudmix starts", &U->autoUpdate);
    if (!us.notes.empty() && us.state == UP_AVAILABLE && ImGui::TreeNode("What's new")) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted(us.notes.c_str());
        ImGui::PopTextWrapPos();
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("Update source (advanced)")) {
        if (ImGui::IsItemToggledOpen() || !g_repoEdit[0]) snprintf(g_repoEdit, sizeof(g_repoEdit), "%s", Repo().c_str());
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputTextWithHint("##repo", "github-user/repo", g_repoEdit, sizeof(g_repoEdit))) {
            std::string r = g_repoEdit;
            U->updateRepo = (r == LOUDMIX_UPDATE_REPO) ? std::string() : r;
        }
        Dim("GitHub repository whose Releases hold Loudmix.exe. Updates are only installed when their SHA-256 fingerprint matches.");
        ImGui::TreePop();
    }
    CardEnd();

    ImGui::Dummy(ImVec2(0, S(4)));
    CardBegin("##beh", "Safety and behaviour", nullptr, I_SETTINGS);
    SwitchRowA("Protect my ears (limit what I hear to -6 dB)", p.protectEars);
    SwitchRowA("Friends limiter (stops harsh clipping)", p.friendsLimiter);
    SwitchRow("Close button hides Loudmix to the tray", &U->closeToTray);
    bool sww = U->startWithWindows;
    SwitchRow("Start with Windows (hidden in the tray)", &sww);
    if (sww != U->startWithWindows) { U->startWithWindows = sww; ApplyStartWithWindows(sww); }
    if (GhostButton("Open Loudmix folder")) ShellExecuteW(nullptr, L"open", AppDataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    CardEnd();

    ImGui::Dummy(ImVec2(0, S(4)));
    CardBegin("##about", "About", nullptr, I_INFO);
    ImGui::Text("Loudmix %s - virtual mixer for Windows 10 (2004+) and 11", APP_VERSION);
    Dim("Made by ooyv. Designed and coded together with Claude, an AI model by Anthropic.");
    ImGui::Dummy(ImVec2(0, S(2)));
    Dim("Built with Dear ImGui (MIT, Omar Cornut), RNNoise (BSD-3-Clause, Xiph.Org / Jean-Marc Valin / Mozilla / Amazon, "
        "includes KISS FFT by Mark Borgerding), LLVM libc++ (Apache-2.0 with LLVM exception), the mingw-w64 runtime (ZPL-2.1) "
        "and the Zig toolchain (MIT).");
    Dim("%s", VbCableBundled() ? "The virtual mic is VB-CABLE by VB-Audio Software (www.vb-cable.com), included unmodified. "
                           "VB-CABLE is donationware, all participations are welcome."
                         : "The virtual mic is VB-CABLE, a free driver by VB-Audio Software (www.vb-cable.com), installed "
                           "separately from VB-Audio's website. VB-CABLE is donationware, all participations are welcome.");
    ImGui::Dummy(ImVec2(0, S(2)));
    if (GhostButton("Open-source licenses")) ImGui::OpenPopup("Open-source licenses");
    DrawLicenses();
    CardEnd();
    EndGrid();
}

// ================================================================== open-source licenses
static void DrawLicenses() {
    ImGui::SetNextWindowSize(ImVec2(S(720), S(520)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Open-source licenses", nullptr, ImGuiWindowFlags_NoSavedSettings)) return;
    static const char* text = nullptr;
    static size_t len = 0;
    if (!text) {
        HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(201), MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
        HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
        text = g ? (const char*)LockResource(g) : "";
        len = r && text ? SizeofResource(nullptr, r) : 0;
    }
    const float btnH = ImGui::GetFrameHeight() + S(8);
    ImGui::BeginChild("##lic", ImVec2(0, -btnH), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    if (len) ImGui::TextUnformatted(text, text + len);
    else ImGui::TextUnformatted("License text not found in this build.");
    ImGui::EndChild();
    if (AccentButton("Close", ImVec2(S(120), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// ================================================================== welcome + toast
void DrawWelcome() {
    if (!U->seenWelcome) { ImGui::OpenPopup("Welcome to Loudmix"); U->seenWelcome = true; }
    ImGui::SetNextWindowSize(ImVec2(S(540), 0), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Welcome to Loudmix", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Loudmix mixes your mic with any app - any browser (Chrome, Edge, Firefox, Opera, Brave...), Spotify, a game... - into a virtual mic your friends hear.");
        ImGui::Dummy(ImVec2(0, S(4)));
        ImGui::TextWrapped(VbCableBundled() ? "1. Install the virtual mic (one click, needs admin once)."
                                            : "1. Install the free VB-CABLE virtual mic (Loudmix shows you how, it takes a minute).");
        ImGui::TextWrapped("2. In Discord, choose \"CABLE Output (VB-Audio Virtual Cable)\" as your input device, and turn off Discord's "
                           "noise suppression / echo cancellation / auto gain.");
        ImGui::TextWrapped("3. In Mixer click \"Add app\". In Mic Studio pick a voice preset like Deep Voice.");
        ImGui::Dummy(ImVec2(0, S(6)));
        if (!E->cableInstalled) {
            if (AccentButton(VbCableBundled() ? I_PEOPLE "  Install virtual mic now" : I_PEOPLE "  Get the virtual mic", ImVec2(S(250), 0))) {
                InstallCable("In the VB-CABLE window click \"Install Driver\".");
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
        }
        if (GhostButton("Got it", ImVec2(S(120), 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void DrawToast() {
    if (g_toast.empty() || ImGui::GetTime() >= g_toastUntil) return;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 sz = ImGui::CalcTextSize(g_toast.c_str(), nullptr, false, S(460));
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f + S(110), vp->WorkPos.y + vp->WorkSize.y - sz.y - S(40)), 0, ImVec2(0.5f, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, HexCol(0x2A2E38));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(10));
    ImGui::Begin("##toast", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing |
                                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);
    ImGui::PushTextWrapPos(S(460));
    ImGui::TextUnformatted(g_toast.c_str());
    ImGui::PopTextWrapPos();
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}
}  // namespace

// ================================================================== public
void UiInit(Engine* e, UiPrefs* ui, HWND hwnd, bool justUpdated) {
    E = e;
    U = ui;
    g_hwnd = hwnd;
    PresetsInit();
    SetTheme(ui->theme);
    g_autoCheckAt = 5.0;
#ifdef LOUDMIX_UI_PREVIEW
    if (const char* pg = getenv("LOUDMIX_PREVIEW_PAGE")) g_page = atoi(pg);
    else g_page = PG_STUDIO;
    if (const char* d = getenv("LOUDMIX_PREVIEW_CLIPDIR")) E->clipDir = FromUtf8(d);
    if (getenv("LOUDMIX_PREVIEW_CLIPON")) E->p.clipOn = true;
    U->seenWelcome = true;
    g_autoCheckAt = -1;
#endif
    if (justUpdated && g_justMoved)
        Toast(std::string("Updated to Loudmix ") + APP_VERSION + ". It now lives in its own folder: start it from the Desktop shortcut.");
    else if (justUpdated) Toast(std::string("Updated to Loudmix ") + APP_VERSION + ". Your settings were kept.");
    else if (g_justMoved) Toast("Loudmix now lives in its own folder. Start it from the Desktop shortcut.");
}

bool UiBusy() { return g_capture >= 0; }
bool UiWantsRestart() { return g_restart; }
std::string UiUpdateRepo() { return Repo(); }

void UiFrame() {
    PollCapture();
    g_erHeld = false;
    if (g_autoCheckAt > 0 && ImGui::GetTime() > g_autoCheckAt) {
        g_autoCheckAt = 0;
        if (U->autoUpdate && Repo().find('/') != std::string::npos) UpdaterCheck(Repo());
    }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("Loudmix", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    float sideW = S(224);
    DrawSidebar(sideW);
    ImGui::SameLine(0, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(26), S(20)));
    ImGui::BeginChild("##page", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    const float pageW = ImGui::GetContentRegionAvail().x, maxPageW = S(1400);
    const bool capped = pageW > maxPageW + S(2);
    if (capped) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (pageW - maxPageW) * 0.5f);
        ImGui::BeginChild("##pagebody", ImVec2(maxPageW, 0), ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    }
    DrawUpdateBanner();
    ClipWatch();
    switch (g_page) {
        case PG_MIXER: DrawMixer(); break;
        case PG_STUDIO: DrawStudio(); break;
        case PG_FX: DrawFx(); break;
        case PG_EARRAPE: DrawEarrape(); break;
        case PG_SOUNDBOARD: DrawSoundboard(); break;
        case PG_CLIPS: DrawClips(); break;
        case PG_HOTKEYS: DrawHotkeys(); break;
        case PG_SETTINGS: DrawSettings(); break;
        default: break;
    }
    if (capped) ImGui::EndChild();
    ImGui::Dummy(ImVec2(0, S(10)));
    ImGui::EndChild();
    ImGui::PopStyleVar();
    DrawWelcome();
    DrawCableGuide();
    DrawToast();
    ImGui::End();
    E->p.earrapeUiHeld = g_erHeld;
}
