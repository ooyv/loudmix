// Loudmix - theme and custom widgets
#include "widgets.h"
#include "imgui_internal.h"
#include <cstdio>
#include <cstdarg>
#include <unordered_map>

float g_scale = 1.0f;
static char g_nextText[64];
void SetNextSliderText(const char* t) { snprintf(g_nextText, sizeof(g_nextText), "%s", t); }
ImFont* g_font = nullptr;
ImFont* g_fontBold = nullptr;
ImFont* g_fontBig = nullptr;

ImVec4 HexCol(uint32_t rgb, float a) {
    return ImVec4(((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f, a);
}

namespace Col {
ImVec4 bg = HexCol(0x15171C), side = HexCol(0x0F1115), card = HexCol(0x1D2027), card2 = HexCol(0x262A33),
       border = HexCol(0x2B2F39), text = HexCol(0xE9EBF1), dim = HexCol(0x8A91A1), track = HexCol(0x363B47),
       green = HexCol(0x2EE6A0), warn = HexCol(0xFBBF24), red = HexCol(0xFF4D6A);
}

struct ThemeDef { const char* name; uint32_t a1, a2; };
static const ThemeDef kThemes[] = {
    {"Ember", 0xFF6A3D, 0xFF2E88},
    {"Sonar", 0x4F7CFF, 0x2EE6C5},
    {"Blurple", 0x5865F2, 0x9B6BFF},
    {"Toxic", 0x2EDC7A, 0xC6FF3D},
    {"Ice", 0x38BDF8, 0xA78BFA},
};
static int g_theme = 0;

int ThemeCount() { return (int)(sizeof(kThemes) / sizeof(kThemes[0])); }
const char* ThemeName(int i) { return kThemes[std::max(0, std::min(i, ThemeCount() - 1))].name; }
ImVec4 ThemeAcc(int i, int which) {
    i = std::max(0, std::min(i, ThemeCount() - 1));
    return HexCol(which ? kThemes[i].a2 : kThemes[i].a1);
}
ImVec4 Acc1() { return HexCol(kThemes[g_theme].a1); }
ImVec4 Acc2() { return HexCol(kThemes[g_theme].a2); }
ImU32 U32(const ImVec4& c, float am) { return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * am)); }
ImVec4 Lerp4(const ImVec4& a, const ImVec4& b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

void SetTheme(int i) {
    g_theme = std::max(0, std::min(i, ThemeCount() - 1));
    ApplyStyle(g_scale);
}

void ApplyStyle(float scale) {
    g_scale = scale;
    ImGuiStyle s;
    ImGui::StyleColorsDark(&s);
    s.WindowPadding = ImVec2(18, 16);
    s.FramePadding = ImVec2(10, 7);
    s.ItemSpacing = ImVec2(10, 9);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.CellPadding = ImVec2(8, 6);
    s.ScrollbarSize = 10;
    s.GrabMinSize = 12;
    s.WindowRounding = 0;
    s.ChildRounding = 12;
    s.FrameRounding = 8;
    s.PopupRounding = 10;
    s.GrabRounding = 8;
    s.TabRounding = 8;
    s.ScrollbarRounding = 8;
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 0;
    s.PopupBorderSize = 1;
    s.FrameBorderSize = 0;
    s.SeparatorTextBorderSize = 1;
    ImVec4* c = s.Colors;
    ImVec4 a1 = Acc1();
    c[ImGuiCol_WindowBg] = Col::bg;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = HexCol(0x20232B);
    c[ImGuiCol_Border] = Col::border;
    c[ImGuiCol_FrameBg] = Col::card2;
    c[ImGuiCol_FrameBgHovered] = HexCol(0x2E333D);
    c[ImGuiCol_FrameBgActive] = HexCol(0x353A46);
    c[ImGuiCol_SliderGrab] = a1;
    c[ImGuiCol_SliderGrabActive] = Acc2();
    c[ImGuiCol_CheckMark] = a1;
    c[ImGuiCol_Button] = Col::card2;
    c[ImGuiCol_ButtonHovered] = HexCol(0x2E333D);
    c[ImGuiCol_ButtonActive] = HexCol(0x383D49);
    c[ImGuiCol_Header] = Col::card2;
    c[ImGuiCol_HeaderHovered] = HexCol(0x2E333D);
    c[ImGuiCol_HeaderActive] = HexCol(0x383D49);
    c[ImGuiCol_Separator] = Col::border;
    c[ImGuiCol_Text] = Col::text;
    c[ImGuiCol_TextDisabled] = Col::dim;
    c[ImGuiCol_TextSelectedBg] = ImVec4(a1.x, a1.y, a1.z, 0.35f);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = HexCol(0x2E333D);
    c[ImGuiCol_ScrollbarGrabHovered] = HexCol(0x3A404C);
    c[ImGuiCol_ScrollbarGrabActive] = HexCol(0x464C5A);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.65f);
    c[ImGuiCol_NavCursor] = a1;
    s.ScaleAllSizes(scale);
    s.FontScaleDpi = scale;
    ImGui::GetStyle() = s;
}

// ------------------------------------------------------------------ slider
bool CoolSlider(const char* id, float* v, float vmin, float vmax, const char* fmt, float dispMul, float def, float meter,
                float width, bool showValue) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;
    ImGuiIO& io = ImGui::GetIO();
    const float s = g_scale;
    const ImGuiID gid = w->GetID(id);
    const float W = width > 0 ? width : ImGui::GetContentRegionAvail().x;
    const float H = (meter >= 0 ? 30.0f : 26.0f) * s;
    const float valW = showValue ? 58.0f * s : 0.0f;
    ImVec2 pos = w->DC.CursorPos;
    ImRect bb(pos, ImVec2(pos.x + W, pos.y + H));
    ImGui::ItemSize(bb);
    if (!ImGui::ItemAdd(bb, gid)) return false;

    const float L = bb.Min.x + 9 * s, R = bb.Max.x - valW - 9 * s, cy = bb.Min.y + 13 * s;
    bool hovered = false, held = false;
    ImGui::ButtonBehavior(ImRect(ImVec2(L - 9 * s, bb.Min.y), ImVec2(R + 9 * s, bb.Max.y)), gid, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
    bool changed = false;
    float old = *v;
    if (held && R > L) *v = vmin + Clamp((io.MousePos.x - L) / (R - L), 0.0f, 1.0f) * (vmax - vmin);
    if (hovered && io.MouseWheel != 0.0f) {  // wheel nudges, but never hijacks page scrolling
        bool scrollable = false;
        for (ImGuiWindow* pw = w; pw; pw = pw->ParentWindow) if (pw->ScrollMax.y > 0.0f) { scrollable = true; break; }
        if (!scrollable) *v = Clamp(*v + io.MouseWheel * (vmax - vmin) * 0.02f, vmin, vmax);
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !std::isnan(def)) *v = def;
    if (*v != old) { changed = true; ImGui::MarkItemEdited(gid); }

    ImDrawList* dl = w->DrawList;
    const float th = 6 * s, t = Clamp((*v - vmin) / (vmax - vmin), 0.0f, 1.0f), kx = L + t * (R - L);
    const ImVec4 a1 = Acc1(), a2 = Acc2();
    dl->AddRectFilled(ImVec2(L, cy - th / 2), ImVec2(R, cy + th / 2), U32(Col::track), th / 2);
    if (kx > L + th / 2) {
        ImU32 c0 = U32(a1), c1 = U32(Lerp4(a1, a2, t));
        dl->AddRectFilledMultiColor(ImVec2(L + th / 2, cy - th / 2), ImVec2(kx, cy + th / 2), c0, c1, c1, c0);
        dl->AddCircleFilled(ImVec2(L + th / 2, cy), th / 2, c0, 16);
    }
    if (meter >= 0.0f) {  // live level under the track
        float my = cy + th / 2 + 5 * s;
        MeterBar(ImVec2(L, my), ImVec2(R, my + 3 * s), meter);
    }
    float r = (held ? 9.5f : (hovered ? 9.0f : 8.0f)) * s;
    if (held || hovered) dl->AddCircleFilled(ImVec2(kx, cy), r + 6 * s, U32(Lerp4(a1, a2, t), held ? 0.28f : 0.16f), 24);
    dl->AddCircleFilled(ImVec2(kx, cy + 1.5f * s), r + 1.0f * s, IM_COL32(0, 0, 0, 110), 24);
    dl->AddCircleFilled(ImVec2(kx, cy), r, IM_COL32(255, 255, 255, 255), 24);

    char buf[64];
    if (g_nextText[0]) { snprintf(buf, sizeof(buf), "%s", g_nextText); g_nextText[0] = 0; }
    else snprintf(buf, sizeof(buf), fmt, *v * dispMul);
    if (showValue) {
        ImVec2 ts = ImGui::CalcTextSize(buf);
        dl->AddText(ImVec2(bb.Max.x - ts.x, cy - ts.y * 0.5f), U32(held ? Col::text : Col::dim), buf);
    }
    if (held || (hovered && !showValue)) {  // value bubble above the knob
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        ImVec2 ts = ImGui::CalcTextSize(buf);
        ImVec2 b0(kx - ts.x / 2 - 8 * s, cy - r - ts.y - 14 * s), b1(kx + ts.x / 2 + 8 * s, cy - r - 6 * s);
        fg->AddRectFilled(b0, b1, IM_COL32(12, 13, 16, 235), 6 * s);
        fg->AddText(ImVec2(b0.x + 8 * s, b0.y + 4 * s), IM_COL32(255, 255, 255, 255), buf);
    }
    return changed;
}

bool CoolSliderA(const char* id, std::atomic<float>& a, float vmin, float vmax, const char* fmt, float dispMul, float def,
                 float meter, float width, bool showValue) {
    float v = a;
    if (CoolSlider(id, &v, vmin, vmax, fmt, dispMul, def, meter, width, showValue)) { a = v; return true; }
    return false;
}

// ------------------------------------------------------------------ switch
bool ToggleSwitch(const char* id, bool* v) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;
    const float s = g_scale, W = 40 * s, H = 22 * s;
    const ImGuiID gid = w->GetID(id);
    ImVec2 pos = w->DC.CursorPos;
    float lineH = ImGui::GetFrameHeight();
    pos.y += (lineH - H) * 0.5f;
    ImRect bb(pos, ImVec2(pos.x + W, pos.y + H));
    ImGui::ItemSize(ImVec2(W, lineH));
    if (!ImGui::ItemAdd(bb, gid)) return false;
    bool hov, held;
    bool pressed = ImGui::ButtonBehavior(bb, gid, &hov, &held);
    if (pressed) { *v = !*v; ImGui::MarkItemEdited(gid); }
    float* anim = ImGui::GetStateStorage()->GetFloatRef(gid, *v ? 1.0f : 0.0f);
    float target = *v ? 1.0f : 0.0f;
    *anim += (target - *anim) * std::min(1.0f, ImGui::GetIO().DeltaTime * 16.0f);
    ImDrawList* dl = w->DrawList;
    ImVec4 bgc = Lerp4(Col::track, Acc1(), *anim);
    if (hov) bgc = Lerp4(bgc, ImVec4(1, 1, 1, 1), 0.06f);
    dl->AddRectFilled(bb.Min, bb.Max, U32(bgc), H / 2);
    float kr = H / 2 - 3 * s;
    float kx = bb.Min.x + H / 2 + (W - H) * *anim;
    dl->AddCircleFilled(ImVec2(kx, bb.Min.y + H / 2 + 1 * s), kr, IM_COL32(0, 0, 0, 80), 20);
    dl->AddCircleFilled(ImVec2(kx, bb.Min.y + H / 2), kr, IM_COL32(255, 255, 255, 255), 20);
    return pressed;
}

bool ToggleSwitchA(const char* id, std::atomic<bool>& v) {
    bool b = v;
    if (ToggleSwitch(id, &b)) { v = b; return true; }
    return false;
}

// ------------------------------------------------------------------ buttons
bool Pill(const char* label, bool active, int count) {
    char buf[128];
    if (count >= 0) snprintf(buf, sizeof(buf), "%s   %d", label, count);
    else snprintf(buf, sizeof(buf), "%s", label);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 20 * g_scale);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14 * g_scale, 6 * g_scale));
    ImVec4 a = Acc1();
    ImGui::PushStyleColor(ImGuiCol_Button, active ? ImVec4(a.x, a.y, a.z, 0.22f) : ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? ImVec4(a.x, a.y, a.z, 0.30f) : Col::card2);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(a.x, a.y, a.z, 0.4f));
    ImGui::PushStyleColor(ImGuiCol_Text, active ? Lerp4(a, ImVec4(1, 1, 1, 1), 0.35f) : Col::text);
    ImGui::PushFont(g_fontBold, 0.0f);
    bool r = ImGui::Button(buf);
    ImGui::PopFont();
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar(2);
    return r;
}

bool IconButton(const char* icon, const char* id, const char* tip, bool active, ImVec4 activeCol, float size) {
    float sz = size > 0 ? size : ImGui::GetFrameHeight();
    char buf[96];
    snprintf(buf, sizeof(buf), "%s##%s", icon, id);
    if (activeCol.w == 0) activeCol = Acc1();
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, activeCol);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Lerp4(activeCol, ImVec4(1, 1, 1, 1), 0.1f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, activeCol);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    }
    bool r = ImGui::Button(buf, ImVec2(sz, sz));
    if (active) ImGui::PopStyleColor(4);
    if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip);
    return r;
}

bool AccentButton(const char* label, ImVec2 size) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
    ImVec2 pad = ImGui::GetStyle().FramePadding;
    if (size.x <= 0) size.x = ts.x + pad.x * 2.4f;
    if (size.y <= 0) size.y = ImGui::GetFrameHeight();
    ImVec2 p = w->DC.CursorPos;
    bool r = ImGui::InvisibleButton(label, size);
    bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    float k = act ? 0.85f : (hov ? 1.1f : 1.0f);
    ImVec4 a1 = Acc1(), a2 = Acc2();
    a1 = ImVec4(std::min(1.0f, a1.x * k), std::min(1.0f, a1.y * k), std::min(1.0f, a1.z * k), 1);
    a2 = ImVec4(std::min(1.0f, a2.x * k), std::min(1.0f, a2.y * k), std::min(1.0f, a2.z * k), 1);
    ImDrawList* dl = w->DrawList;
    int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), IM_COL32_WHITE, ImGui::GetStyle().FrameRounding);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, p, ImVec2(p.x + size.x, p.y + size.y), U32(a1), U32(a2));
    const char* end = ImGui::FindRenderedTextEnd(label);
    ImVec2 tsz = ImGui::CalcTextSize(label, end);
    dl->AddText(ImVec2(p.x + (size.x - tsz.x) / 2, p.y + (size.y - tsz.y) / 2), IM_COL32_WHITE, label, end);
    return r;
}

bool GhostButton(const char* label, ImVec2 size) {
    ImGui::PushStyleColor(ImGuiCol_Button, Col::card2);
    bool r = ImGui::Button(label, size);
    ImGui::PopStyleColor();
    return r;
}

void SmallCaps(const char* text, ImVec4 col) {
    ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 0.82f);
    ImGui::TextColored(col.w > 0 ? col : Col::dim, "%s", text);
    ImGui::PopFont();
}

void Dim(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    ImGui::PushStyleColor(ImGuiCol_Text, Col::dim);
    ImGui::TextWrappedV(fmt, ap);
    ImGui::PopStyleColor();
    va_end(ap);
}

void MeterBar(ImVec2 a, ImVec2 b, float n, bool vertical) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float rr = vertical ? (b.x - a.x) * 0.5f : (b.y - a.y) * 0.5f;
    dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 90), rr);
    if (n <= 0.001f) return;
    ImVec4 c = n > 0.93f ? Col::red : (n > 0.78f ? Col::warn : Col::green);
    if (vertical) dl->AddRectFilled(ImVec2(a.x, b.y - (b.y - a.y) * n), b, U32(c), rr);
    else dl->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * n, b.y), U32(c), rr);
}

float MeterNorm(const void* key, std::atomic<float>& level, float loDb, float hiDb) {
    static std::unordered_map<const void*, float> disp;
    float v = level.exchange(0.0f);
    float n = Clamp((LinToDb(v) - loDb) / (hiDb - loDb), 0.0f, 1.0f);
    float& d = disp[key];
    d = std::max(n, d - ImGui::GetIO().DeltaTime * 1.3f);
    return d;
}

// ------------------------------------------------------------------ cards
void CardBegin(const char* id, const char* title, std::atomic<bool>* toggle, const char* icon) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Col::card);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18 * g_scale, 14 * g_scale));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    if (title) {
        if (toggle) {
            ToggleSwitchA("##tg", *toggle);
            ImGui::SameLine(0, 12 * g_scale);
        }
        if (icon) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(Acc1(), "%s", icon);
            ImGui::SameLine();
        }
        ImGui::AlignTextToFramePadding();
        ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 1.05f);
        ImGui::TextUnformatted(title);
        ImGui::PopFont();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float wdt = ImGui::GetContentRegionAvail().x;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x - 18 * g_scale, p.y + 2 * g_scale), ImVec2(p.x + wdt + 18 * g_scale, p.y + 2 * g_scale),
                                            U32(Col::border));
        ImGui::Dummy(ImVec2(0, 6 * g_scale));
    }
}

void CardEnd() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ------------------------------------------------------------------ logo
void DrawLogoMark(ImDrawList* dl, ImVec2 c, float size) {
    float h = size * 0.5f;
    ImVec2 a(c.x - h, c.y - h), b(c.x + h, c.y + h);
    int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, IM_COL32_WHITE, size * 0.28f);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, a, b, U32(HexCol(0x2A1050)), U32(HexCol(0x0C0A14)));
    auto P = [&](float x, float y) { return ImVec2(a.x + x * size, a.y + y * size); };
    ImVec2 up[4] = {P(0.60f, 0.08f), P(0.25f, 0.56f), P(0.47f, 0.56f), P(0.555f, 0.42f)};
    ImVec2 lo[4] = {P(0.555f, 0.42f), P(0.47f, 0.56f), P(0.39f, 0.94f), P(0.77f, 0.42f)};
    int v1 = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(up, 4, IM_COL32_WHITE);
    dl->AddConvexPolyFilled(lo, 4, IM_COL32_WHITE);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v1, dl->VtxBuffer.Size, P(0.5f, 0.08f), P(0.5f, 0.94f), U32(HexCol(0xFFEC5C)),
                                                  U32(Acc2()));
}
