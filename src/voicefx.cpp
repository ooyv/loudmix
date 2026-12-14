// Loudmix - the voice list. Real speaking pitches and throat sizes come from speech research:
// men ~85-155 Hz, women ~165-255 Hz, children ~250-400 Hz; a woman's vocal tract is ~15-20%
// shorter than a man's, a child's ~30% (formants rise by the same amount).
#include "voicefx.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace vfx {

static std::vector<VoiceDef> Build() {
    std::vector<VoiceDef> L;
    auto add = [&](const char* id, const char* name, const char* desc, const char* icon, int cat) -> VoiceDef& {
        VoiceDef v;
        v.id = id; v.name = name; v.desc = desc; v.icon = icon; v.cat = cat;
        L.push_back(v);
        return L.back();
    };
    VoiceDef* v;
    add("normal", "Normal", "Your own voice", "\xEE\x9C\xA0", -1);

    // ---------------------------------------------------------------- people: one girl, one man
    v = &add("girl", "Girl", "A natural young woman", "\xE2\x99\x80", VC_PEOPLE);
    v->hz = 215; v->tract = 1.17f; v->breath = 0.05f; v->highDb = 1.5f;
    v = &add("man", "Man", "A deep, grown man", "\xE2\x99\x82", VC_PEOPLE);
    v->hz = 98; v->tract = 0.94f; v->lowDb = 2;

    // ---------------------------------------------------------------- robots and radio
    v = &add("robot", "Robot", "Flat metal monotone", "\xEE\xA6\x9A", VC_ROBOTS);
    v->monoHz = 105; v->form = 0.97f; v->ringHz = 50; v->ringMix = 0.2f; v->flanger = 0.55f; v->peakHz = 1800; v->peakDb = 3; v->gainDb = 2.5f;
    v = &add("android", "Android", "Smooth synthetic voice", "\xE2\x9A\x99", VC_ROBOTS);
    v->tune = 1.0f; v->form = 1.04f; v->flanger = 0.4f; v->highDb = 2; v->gainDb = 1.2f;
    v = &add("cyborg", "Cyborg", "Half human, half machine", "\xE2\x9A\x9B", VC_ROBOTS);
    v->semis = -3; v->form = 0.94f; v->ringHz = 70; v->ringMix = 0.35f; v->crushBits = 11; v->crushHz = 24000; v->drive = 0.8f;
    v = &add("autotune", "Auto-Tune", "Every word lands on a note", "\xE2\x99\xAC", VC_ROBOTS);
    v->tune = 1.0f; v->reverb = 0.1f;
    v = &add("radio", "Radio", "Old walkie-talkie", "\xE2\x9A\x9F", VC_ROBOTS);
    v->hp = 450; v->lp = 2800; v->drive = 3; v->gainDb = -3.5f;
    v = &add("phone", "Phone Call", "Crackly phone line", "\xE2\x98\x8E", VC_ROBOTS);
    v->hp = 320; v->lp = 3400; v->drive = 1.2f; v->crushBits = 9; v->crushHz = 8000; v->gainDb = -1.3f;
    v = &add("8bit", "8-Bit", "Retro game console", "\xE2\x96\xA6", VC_ROBOTS);
    v->tune = 1.0f; v->crushBits = 5; v->crushHz = 11025; v->hp = 200; v->gainDb = 1.9f;

    // ---------------------------------------------------------------- creatures
    v = &add("demon", "Demon", "Low, rough and evil", "\xE2\x99\xA8", VC_CREATURES);
    v->semis = -8; v->form = 0.74f; v->growl = 0.55f; v->drive = 1.2f; v->reverb = 0.18f; v->roomSize = 0.85f; v->lowDb = 3; v->gainDb = -4.7f;
    v = &add("monster", "Monster", "Growling beast", "\xE2\x98\xA0", VC_CREATURES);
    v->semis = -11; v->form = 0.66f; v->growl = 0.75f; v->drive = 1.5f; v->lowDb = 4; v->reverb = 0.1f; v->gainDb = -5.3f;
    v = &add("dragon", "Dragon", "Ancient and enormous", "\xE2\x99\x86", VC_CREATURES);
    v->semis = -14; v->form = 0.6f; v->growl = 0.6f; v->reverb = 0.3f; v->roomSize = 0.95f; v->lowDb = 4; v->gainDb = -2.0f;
    v = &add("alien", "Alien", "From another planet", "\xE2\x98\x84", VC_CREATURES);
    v->semis = 4; v->form = 0.82f; v->ringHz = 190; v->ringMix = 0.35f; v->chorus = 0.4f; v->gainDb = 4.0f;
    v = &add("ghost", "Ghost", "Whispery spirit", "\xE2\x98\x81", VC_CREATURES);
    v->semis = 2; v->whisper = 0.7f; v->vibHz = 4; v->vibCents = 35; v->reverb = 0.3f; v->roomSize = 0.85f; v->gainDb = -1.0f;
    v = &add("goblin", "Goblin", "Small, nasal and sneaky", "\xE2\x99\xA3", VC_CREATURES);
    v->semis = 6; v->form = 1.12f; v->peakHz = 1300; v->peakDb = 7; v->peakQ = 2; v->drive = 0.6f; v->gainDb = -3.6f;
    v = &add("zombie", "Zombie", "Groaning undead", "\xE2\x98\xA3", VC_CREATURES);
    v->semis = -4; v->form = 0.86f; v->growl = 0.45f; v->breath = 0.22f; v->jitter = 35; v->lp = 5000; v->gainDb = 1.4f;

    // ---------------------------------------------------------------- fun and places
    v = &add("chipmunk", "Chipmunk", "Sped-up cartoon squeak", "\xE2\x8F\xA9", VC_FUN);
    v->semis = 9; v->form = 1.5f;
    v = &add("helium", "Helium", "Breathed a balloon", "\xE2\x97\x8B", VC_FUN);
    v->form = 1.62f;
    v = &add("whisper", "Whisper", "Pure whisper, no voice", "\xE2\x80\xA6", VC_FUN);
    v->whisper = 1.0f; v->hp = 150; v->gainDb = -1.4f;
    v = &add("underwater", "Underwater", "Talking in the deep end", "\xE2\x99\x92", VC_FUN);
    v->lp = 750; v->vibHz = 7; v->vibCents = 55; v->chorus = 0.5f; v->gainDb = 2.4f;
    v = &add("cave", "Cave", "Big echo in a cave", "\xE2\x97\xA0", VC_FUN);
    v->echoMs = 280; v->echoFb = 0.45f; v->echoMix = 0.35f; v->reverb = 0.3f; v->roomSize = 0.9f; v->gainDb = -2.3f;
    v = &add("announcer", "Announcer", "Stadium speaker", "\xE2\x9A\x91", VC_FUN);
    v->semis = -1; v->form = 0.96f; v->hp = 180; v->peakHz = 2200; v->peakDb = 3; v->reverb = 0.3f; v->roomSize = 0.95f; v->gainDb = -0.1f;
    v->echoMs = 140; v->echoFb = 0.2f; v->echoMix = 0.2f;
    return L;
}

// ------------------------------------------------------------------ table: built-ins, then custom slots
static constexpr int kMaxAll = 64;
static const char* kIcons[] = {"\xE2\x98\x85", "\xE2\x99\xA5", "\xE2\x99\xAB", "\xE2\x9A\xA1", "\xE2\x98\xA0", "\xE2\x98\x81",
                               "\xE2\x9C\xA6", "\xE2\x9C\xBF", "\xE2\x98\xBA", "\xE2\x99\x9B", "\xE2\x9A\x99", "\xE2\x98\xA2",
                               "\xE2\x98\x84", "\xE2\x99\xA8", "\xE2\x99\x82", "\xE2\x99\x80", "\xE2\x97\x86", "\xE2\x98\xAF",
                               "\xE2\x9C\x88", "\xE2\x9A\x94", "\xE2\x98\x82", "\xEE\xA6\x9A"};
static constexpr int kIconN = (int)(sizeof(kIcons) / sizeof(kIcons[0]));
struct Slot { char id[24]; char name[40]; int icon; bool used; };
static VoiceDef g_v[kMaxAll];
static Slot g_slot[kMaxCustom];
static int g_builtin = 0;
static std::atomic_flag g_lock = ATOMIC_FLAG_INIT;
static std::atomic<uint32_t> g_ver{1};
struct Lock {
    Lock() { while (g_lock.test_and_set(std::memory_order_acquire)) {} }
    ~Lock() { g_lock.clear(std::memory_order_release); }
};

static bool Init() {
    std::vector<VoiceDef> b = Build();
    g_builtin = std::min((int)b.size(), kMaxAll - kMaxCustom);
    for (int i = 0; i < g_builtin; i++) g_v[i] = b[i];
    for (int k = 0; k < kMaxCustom; k++) {
        Slot& sl = g_slot[k];
        sl.id[0] = sl.name[0] = 0; sl.icon = 0; sl.used = false;
        VoiceDef& v = g_v[g_builtin + k];
        v = VoiceDef();
        v.id = sl.id; v.name = sl.name; v.desc = "Made by you"; v.icon = kIcons[0]; v.cat = VC_MINE;
    }
    return true;
}
static void EnsureInit() { static bool done = Init(); (void)done; }

const VoiceDef* Voices() { EnsureInit(); return g_v; }
int VoiceCount() { EnsureInit(); return g_builtin + kMaxCustom; }
int CustomFirst() { EnsureInit(); return g_builtin; }
bool IsEmpty(int idx) { return IsCustom(idx) && !g_slot[idx - CustomFirst()].used; }
int CustomCount() { int n = 0; for (int k = 0; k < kMaxCustom; k++) n += g_slot[k].used; return n; }
int CustomIconCount() { return kIconN; }
const char* CustomIconGlyph(int i) { return kIcons[std::max(0, std::min(i, kIconN - 1))]; }
int CustomIconOf(int idx) { return IsCustom(idx) ? g_slot[idx - CustomFirst()].icon : 0; }
uint32_t CustomVersion() { return g_ver.load(std::memory_order_acquire); }
int VoiceIndex(const char* id) {
    if (!id || !*id) return -1;
    for (int i = 0; i < VoiceCount(); i++) if (!IsEmpty(i) && !strcmp(Voices()[i].id, id)) return i;
    return -1;
}

// copies the sound settings only (the slot keeps its own id / name / icon / category)
static void CopyParams(VoiceDef& dst, const VoiceDef& src) {
    const char *id = dst.id, *name = dst.name, *desc = dst.desc, *icon = dst.icon;
    int cat = dst.cat;
    dst = src;
    dst.id = id; dst.name = name; dst.desc = desc; dst.icon = icon; dst.cat = cat;
}
static void CleanName(char* out, size_t cap, const char* in) {
    size_t n = 0;
    for (const char* p = in ? in : ""; *p && n + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 32 || c == '|' || c == ';' || c == '=') continue;
        out[n++] = (char)c;
    }
    while (n > 0 && ((unsigned char)out[n - 1] & 0xC0) == 0x80) n--;              // never end inside a UTF-8 letter
    if (n > 0 && ((unsigned char)out[n - 1] & 0xC0) == 0xC0) n--;
    out[n] = 0;
    if (!n) snprintf(out, cap, "My voice");
}
static void ClampParams(VoiceDef& v);

int CreateCustom(const VoiceDef& params, const char* name, int icon, const char* id) {
    EnsureInit();
    for (int k = 0; k < kMaxCustom; k++) {
        if (g_slot[k].used) continue;
        Slot& sl = g_slot[k];
        int idx = g_builtin + k;
        {
            Lock l;
            if (id && *id && VoiceIndex(id) < 0) snprintf(sl.id, sizeof(sl.id), "%.23s", id);
            else for (unsigned n = 1;; n++) {
                char t[24];
                snprintf(t, sizeof(t), "my-%u", n);
                if (VoiceIndex(t) < 0) { snprintf(sl.id, sizeof(sl.id), "%s", t); break; }
            }
            CleanName(sl.name, sizeof(sl.name), name);
            sl.icon = std::max(0, std::min(icon, kIconN - 1));
            g_v[idx].icon = kIcons[sl.icon];
            CopyParams(g_v[idx], params);
            ClampParams(g_v[idx]);
            sl.used = true;
        }
        g_ver.fetch_add(1, std::memory_order_release);
        return idx;
    }
    return -1;
}
void SetCustom(int idx, const VoiceDef& params, const char* name, int icon) {
    if (!IsCustom(idx) || IsEmpty(idx)) return;
    Slot& sl = g_slot[idx - CustomFirst()];
    {
        Lock l;
        CleanName(sl.name, sizeof(sl.name), name);
        sl.icon = std::max(0, std::min(icon, kIconN - 1));
        g_v[idx].icon = kIcons[sl.icon];
        CopyParams(g_v[idx], params);
        ClampParams(g_v[idx]);
    }
    g_ver.fetch_add(1, std::memory_order_release);
}
void DeleteCustom(int idx) {
    if (!IsCustom(idx)) return;
    Slot& sl = g_slot[idx - CustomFirst()];
    {
        Lock l;
        sl.used = false;
        sl.id[0] = 0;
        sl.name[0] = 0;
        CopyParams(g_v[idx], VoiceDef());
    }
    g_ver.fetch_add(1, std::memory_order_release);
}
VoiceDef CopyVoice(int idx) {
    EnsureInit();
    if (idx < 0 || idx >= VoiceCount()) idx = 0;
    if (!IsCustom(idx)) return g_v[idx];
    Lock l;
    return g_slot[idx - g_builtin].used ? g_v[idx] : g_v[0];
}

// ------------------------------------------------------------------ text form (settings + share codes)
struct Field { const char* key; float VoiceDef::*m; float lo, hi; };
static const Field kFields[] = {
    {"hz", &VoiceDef::hz, 0, 500}, {"semis", &VoiceDef::semis, -24, 24}, {"tract", &VoiceDef::tract, 0, 1.8f},
    {"form", &VoiceDef::form, 0.45f, 2.2f}, {"mono", &VoiceDef::monoHz, 0, 400}, {"tune", &VoiceDef::tune, 0, 1},
    {"vibHz", &VoiceDef::vibHz, 0, 12}, {"vib", &VoiceDef::vibCents, 0, 100}, {"jitter", &VoiceDef::jitter, 0, 60},
    {"growl", &VoiceDef::growl, 0, 1}, {"breath", &VoiceDef::breath, 0, 1}, {"whisper", &VoiceDef::whisper, 0, 1},
    {"hp", &VoiceDef::hp, 0, 2000}, {"lp", &VoiceDef::lp, 0, 20000}, {"peakHz", &VoiceDef::peakHz, 0, 10000},
    {"peakDb", &VoiceDef::peakDb, -18, 18}, {"peakQ", &VoiceDef::peakQ, 0.2f, 5}, {"low", &VoiceDef::lowDb, -18, 18},
    {"high", &VoiceDef::highDb, -18, 18}, {"drive", &VoiceDef::drive, 0, 4}, {"ringHz", &VoiceDef::ringHz, 0, 2000},
    {"ring", &VoiceDef::ringMix, 0, 1}, {"bits", &VoiceDef::crushBits, 0, 16}, {"crushHz", &VoiceDef::crushHz, 0, 48000},
    {"chorus", &VoiceDef::chorus, 0, 1}, {"flanger", &VoiceDef::flanger, 0, 1}, {"echoMs", &VoiceDef::echoMs, 0, 1200},
    {"echoFb", &VoiceDef::echoFb, 0, 0.9f}, {"echo", &VoiceDef::echoMix, 0, 1}, {"reverb", &VoiceDef::reverb, 0, 1},
    {"room", &VoiceDef::roomSize, 0, 0.98f}, {"gain", &VoiceDef::gainDb, -24, 18},
};
static void ClampParams(VoiceDef& v) {
    for (const Field& f : kFields) {
        float& x = v.*f.m;
        if (!(x == x)) x = VoiceDef().*f.m;  // NaN
        x = Clamp(x, f.lo, f.hi);
    }
    if (v.tract > 0 && v.tract < 0.5f) v.tract = 0.5f;
    if (v.peakDb != 0 && v.peakHz < 100) v.peakHz = 2800;
    if (v.lp > 0 && v.lp < 200) v.lp = 200;
    if (v.crushBits > 0 && v.crushBits < 2) v.crushBits = 2;
    if (v.crushBits > 0 && v.crushHz < 1000) v.crushHz = 48000;
    if (v.ringMix > 0 && v.ringHz < 1) v.ringHz = 60;
    if (v.echoMix > 0 && v.echoMs < 20) v.echoMs = 20;
    if (v.vibCents > 0 && v.vibHz < 0.5f) v.vibHz = 5;
}
std::string VoiceParams(const VoiceDef& v) {
    std::string s;
    VoiceDef d;
    for (const Field& f : kFields) {
        if (v.*f.m == d.*f.m) continue;
        char b[48];
        snprintf(b, sizeof(b), "%s%s=%g", s.empty() ? "" : ";", f.key, v.*f.m);
        s += b;
    }
    return s;
}
void ParseVoiceParams(const std::string& s, VoiceDef& v) {
    size_t a = 0;
    while (a < s.size()) {
        size_t e = s.find(';', a);
        if (e == std::string::npos) e = s.size();
        std::string kv = s.substr(a, e - a);
        size_t q = kv.find('=');
        if (q != std::string::npos) {
            std::string k = kv.substr(0, q);
            char* end = nullptr;
            float x = strtof(kv.c_str() + q + 1, &end);
            if (end != kv.c_str() + q + 1)
                for (const Field& f : kFields) if (k == f.key) { v.*f.m = x; break; }
        }
        a = e + 1;
    }
    ClampParams(v);
}

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
std::string ShareCode(int idx) {
    if (!IsCustom(idx) || IsEmpty(idx)) return "";
    VoiceDef v = CopyVoice(idx);
    std::string raw = std::string(g_slot[idx - CustomFirst()].name) + "|" + std::to_string(CustomIconOf(idx)) + "|" + VoiceParams(v);
    std::string out = "LMV1-";
    unsigned bits = 0; int nb = 0;
    for (unsigned char c : raw) {
        bits = (bits << 8) | c; nb += 8;
        while (nb >= 6) { out += kB64[(bits >> (nb - 6)) & 63]; nb -= 6; }
    }
    if (nb) out += kB64[(bits << (6 - nb)) & 63];
    return out;
}
bool ParseShareCode(const std::string& code, VoiceDef& v, std::string& name, int& icon) {
    size_t p = code.find("LMV1-");
    if (p == std::string::npos) return false;
    std::string raw;
    unsigned bits = 0; int nb = 0;
    for (size_t i = p + 5; i < code.size() && raw.size() < 2048; i++) {
        const char* f = strchr(kB64, code[i]);
        if (!f || !code[i]) break;  // the code ends at the first other character
        bits = (bits << 6) | (unsigned)(f - kB64); nb += 6;
        if (nb >= 8) { raw += (char)((bits >> (nb - 8)) & 255); nb -= 8; }
    }
    size_t b1 = raw.find('|'), b2 = b1 == std::string::npos ? b1 : raw.find('|', b1 + 1);
    if (b2 == std::string::npos) return false;
    char nm[40];
    CleanName(nm, sizeof(nm), raw.substr(0, b1).c_str());
    name = nm;
    icon = std::max(0, std::min(atoi(raw.substr(b1 + 1, b2 - b1 - 1).c_str()), kIconN - 1));
    v = VoiceDef();
    ParseVoiceParams(raw.substr(b2 + 1), v);
    return true;
}

int SavedVoiceIndex(const char* id) {
    int i = VoiceIndex(id);
    if (i >= 0 || !id) return i;
    // 1.6.0 had more girl and guy voices: they now map to the one Girl and the one Man
    static const char* girls[] = {"teen-girl", "soft-girl", "cute-girl", "woman", "little-girl", "diva", "anime-girl",
                                  "kawaii", "magical-girl", "chibi", "idol"};
    static const char* guys[] = {"deep", "narrator", "giant", "old-man", "anime-boy", "kid", "baby"};
    for (const char* g : girls) if (!strcmp(g, id)) return VoiceIndex("girl");
    for (const char* g : guys) if (!strcmp(g, id)) return VoiceIndex("man");
    return -1;
}
const char* CategoryName(int cat) {
    static const char* n[VC_COUNT] = {"My voices", "Girl & man", "Robots & radio", "Creatures", "Fun & places"};
    return cat >= 0 && cat < VC_COUNT ? n[cat] : "";
}

}  // namespace vfx
