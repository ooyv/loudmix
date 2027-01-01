// Loudmix - shared helpers
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <atomic>
#include <memory>
#include <vector>
#include <string>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>

#define APP_NAME     "Loudmix"
#define APP_NAME_W   L"Loudmix"
#define APP_VERSION  "1.9.2"
// The release tag this build is published under. Normally the same as APP_VERSION. 1.9.2 takes back 1.10.0 to
// 1.10.2, so its tag is v1.10.3: that way those versions update to it. The next release must be 1.10.4 or higher.
#define APP_RELEASE  "1.10.3"

static constexpr int   kRate     = 48000;   // engine sample rate
static constexpr int   kMaxBlock = 16384;   // max frames processed per render call

inline float DbToLin(float db) { return powf(10.0f, db / 20.0f); }
inline float LinToDb(float l)  { return l > 1e-9f ? 20.0f * log10f(l) : -180.0f; }
// Fader position (0..2, 1 = unity) -> amplitude. Squared curve feels natural: 50% = -12 dB, 200% = +12 dB.
inline float FaderGain(float pos) { return pos * pos; }
inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

template <class T> inline void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

struct LockX {  // exclusive SRW guard
    SRWLOCK& l;
    explicit LockX(SRWLOCK& lk) : l(lk) { AcquireSRWLockExclusive(&l); }
    ~LockX() { ReleaseSRWLockExclusive(&l); }
};
struct LockS {  // shared SRW guard
    SRWLOCK& l;
    explicit LockS(SRWLOCK& lk) : l(lk) { AcquireSRWLockShared(&l); }
    ~LockS() { ReleaseSRWLockShared(&l); }
};

void         Log(const char* fmt, ...);
void         LogInit(const std::wstring& path);
std::string  ToUtf8(const std::wstring& w);
std::wstring FromUtf8(const std::string& s);
std::wstring ToLowerW(std::wstring s);
std::wstring AppDataDir();   // folder for Loudmix.ini / log (next to exe if writable)

// ---------------------------------------------------------------- hotkeys
// Packed: low 16 bits = virtual key, bit16 ctrl, bit17 shift, bit18 alt.
inline uint32_t HkPack(int vk, bool c, bool s, bool a) { return (uint32_t)vk | (c ? 1u << 16 : 0) | (s ? 1u << 17 : 0) | (a ? 1u << 18 : 0); }
inline int  HkVk(uint32_t h)    { return (int)(h & 0xFFFF); }
inline bool HkCtrl(uint32_t h)  { return (h >> 16) & 1; }
inline bool HkShift(uint32_t h) { return (h >> 17) & 1; }
inline bool HkAlt(uint32_t h)   { return (h >> 18) & 1; }
inline bool KeyDown(int vk)     { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

// "Hold" style: the key plus at least the required modifiers.
inline bool HotkeyHeld(uint32_t h) {
    int vk = HkVk(h);
    if (!vk || !KeyDown(vk)) return false;
    if (HkCtrl(h) && !KeyDown(VK_CONTROL)) return false;
    if (HkShift(h) && !KeyDown(VK_SHIFT)) return false;
    if (HkAlt(h) && !KeyDown(VK_MENU)) return false;
    return true;
}
// "Press" style: rising edge with exact modifiers.
struct HotkeyEdge {
    bool was = false;
    bool Pressed(uint32_t h) {
        int vk = HkVk(h);
        bool down = vk && KeyDown(vk);
        bool fire = down && !was && KeyDown(VK_CONTROL) == HkCtrl(h) && KeyDown(VK_SHIFT) == HkShift(h) && KeyDown(VK_MENU) == HkAlt(h);
        was = down;
        return fire;
    }
};
std::string HotkeyName(uint32_t h);
