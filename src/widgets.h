// Loudmix - theme and custom widgets (Discord/GG-style sliders, switches, cards)
#pragma once
#include "common.h"
#include "imgui.h"

extern float g_scale;
extern ImFont* g_font;
extern ImFont* g_fontBold;
extern ImFont* g_fontBig;

namespace Col {
extern ImVec4 bg, side, card, card2, border, text, dim, track, green, warn, red;
}

int ThemeCount();
const char* ThemeName(int i);
void SetTheme(int i);      // also rebuilds the ImGui style
ImVec4 ThemeAcc(int theme, int which);  // which: 0 or 1
ImVec4 Acc1();
ImVec4 Acc2();
ImU32 U32(const ImVec4& c, float alphaMul = 1.0f);
ImVec4 Lerp4(const ImVec4& a, const ImVec4& b, float t);
ImVec4 HexCol(uint32_t rgb, float a = 1.0f);
void ApplyStyle(float scale);

// value sliders: fmt is printf-style, applied to (*v * dispMul). Right-click resets to def, wheel nudges.
bool CoolSlider(const char* id, float* v, float vmin, float vmax, const char* fmt, float dispMul = 1.0f, float def = NAN,
                float meter = -1.0f, float width = 0.0f, bool showValue = true);
bool CoolSliderA(const char* id, std::atomic<float>& a, float vmin, float vmax, const char* fmt, float dispMul = 1.0f,
                 float def = NAN, float meter = -1.0f, float width = 0.0f, bool showValue = true);
bool ToggleSwitch(const char* id, bool* v);
bool ToggleSwitchA(const char* id, std::atomic<bool>& v);
bool Pill(const char* label, bool active, int count = -1);
bool IconButton(const char* icon, const char* id, const char* tip, bool active = false, ImVec4 activeCol = ImVec4(0, 0, 0, 0), float size = 0);
bool AccentButton(const char* label, ImVec2 size = ImVec2(0, 0));
bool GhostButton(const char* label, ImVec2 size = ImVec2(0, 0));
void SmallCaps(const char* text, ImVec4 col = ImVec4(0, 0, 0, 0));
void Dim(const char* fmt, ...);
void MeterBar(ImVec2 a, ImVec2 b, float n, bool vertical = false);
float MeterNorm(const void* key, std::atomic<float>& level, float loDb = -60.0f, float hiDb = 0.0f);
void SetNextSliderText(const char* text);  // replaces the printed value of the next CoolSlider

// Rounded card with an optional on/off switch in its header (like "● EQUALIZER").
void CardBegin(const char* id, const char* title, std::atomic<bool>* toggle = nullptr, const char* icon = nullptr);
void CardEnd();

// The Loudmix bolt mark, drawn as vectors (scales with DPI).
void DrawLogoMark(ImDrawList* dl, ImVec2 center, float size);
