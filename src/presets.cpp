// Loudmix - built-in mic presets
#include "presets.h"
#include <cstdio>

static const float kDefFreq[kBands] = {32, 64, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

EqBandDef DefaultBand(int i) {
    EqBandDef d;
    d.freq = kDefFreq[i];
    d.gain = 0;
    d.on = true;
    d.type = i == 0 ? BT_LOWSHELF : (i == kBands - 1 ? BT_HIGHSHELF : BT_PEAK);
    d.q = (i == 0 || i == kBands - 1) ? 0.71f : 1.0f;
    return d;
}

namespace {
struct B { int idx, type; float f, g, q; };
MicPreset Make(const char* name, const char* desc, std::initializer_list<B> bands, bool comp = false, float thr = -22,
               float ratio = 3, float makeup = 4, float pitch = 0) {
    MicPreset p;
    p.name = name;
    p.desc = desc;
    p.builtin = true;
    for (int i = 0; i < kBands; i++) p.bands[i] = DefaultBand(i);
    for (const B& b : bands) {
        EqBandDef& d = p.bands[b.idx];
        d.type = b.type; d.freq = b.f; d.gain = b.g; d.q = b.q;
    }
    p.compOn = comp; p.compThr = thr; p.compRatio = ratio; p.compMakeup = makeup;
    p.pitch = pitch;
    return p;
}
std::vector<MicPreset> g_presets;
}  // namespace

std::vector<MicPreset>& Presets() { return g_presets; }

void PresetsInit() {
    if (!g_presets.empty()) return;
    const int P = BT_PEAK, LS = BT_LOWSHELF, HS = BT_HIGHSHELF, LC = BT_LOWCUT, HC = BT_HIGHCUT;
    g_presets = {
        Make("Flat", "No EQ, your natural voice", {}),
        Make("Deep Voice", "Warm, big low end, less boxy mids",
             {{0, LC, 28, 0, 0.7f}, {1, P, 60, 4, 0.9f}, {2, P, 115, 5.5f, 0.9f}, {3, P, 220, 2.5f, 1}, {4, P, 480, 0, 1}, {5, P, 950, -9, 1.3f}, {6, P, 2000, -1, 1}},
             true, -24, 2.5f, 3),
        Make("Villain", "Deep Voice plus a lower pitch",
             {{0, LC, 28, 0, 0.7f}, {1, P, 60, 4, 0.9f}, {2, P, 115, 6, 0.9f}, {3, P, 220, 2.5f, 1}, {5, P, 950, -8, 1.3f}, {7, P, 4000, 2, 1}},
             true, -24, 3, 4, -3),
        Make("Broadcast Low Pitch", "Radio polish for deeper voices",
             {{0, LC, 70, 0, 0.71f}, {2, P, 120, 3, 0.9f}, {4, P, 350, -2.5f, 1.2f}, {7, P, 3000, 3, 1}, {8, P, 6000, 2, 1}}, true, -20, 3, 4),
        Make("Broadcast High Pitch", "Radio polish for higher voices",
             {{0, LC, 90, 0, 0.71f}, {3, P, 220, -2, 1}, {7, P, 2500, 3, 1}, {8, P, 5000, 4, 1}, {9, HS, 10000, 2, 0.71f}}, true, -20, 3, 4),
        Make("Clarity Low Pitch", "Cuts mud, adds bite",
             {{0, LC, 80, 0, 0.71f}, {3, P, 250, -3, 1}, {7, P, 3200, 4, 1}, {8, P, 6000, 3, 1}}),
        Make("Clarity High Pitch", "Crisp and clear for higher voices",
             {{0, LC, 100, 0, 0.71f}, {4, P, 400, -3, 1}, {7, P, 4000, 4, 1}, {9, HS, 9000, 3, 0.71f}}),
        Make("Less Nasal", "Tames the honky 1 kHz range", {{0, LC, 70, 0, 0.71f}, {5, P, 1000, -6, 1.6f}, {6, P, 2000, -2, 1}}),
        Make("Balanced", "Gentle all-round cleanup", {{0, LC, 75, 0, 0.71f}, {3, P, 250, -1.5f, 1}, {7, P, 3000, 2, 1}}, true, -22, 2, 2),
        Make("Warm & Smooth", "Soft, round, no harsh highs", {{2, P, 150, 3, 0.9f}, {7, P, 3000, -1, 1}, {9, HS, 8000, -3, 0.71f}}, true, -24, 2, 2),
        Make("Radio Host", "Punchy, compressed, always in your face",
             {{0, LS, 100, 4, 0.71f}, {4, P, 400, -3, 1}, {7, P, 3500, 3, 1}}, true, -26, 6, 8),
        Make("Bass Monster", "Maximum rumble", {{0, LS, 120, 12, 0.71f}, {1, P, 60, 4, 1}}, true, -20, 3, 0),
        Make("Walkie Talkie", "Squad radio crackle", {{0, LC, 400, 0, 0.9f}, {5, P, 1500, 6, 1}, {9, HC, 3000, 0, 0.9f}}, true, -30, 8, 10),
        Make("Telephone", "Old phone line", {{0, LC, 500, 0, 0.71f}, {5, P, 1500, 4, 1}, {9, HC, 2800, 0, 0.71f}}),
        Make("Megaphone", "Loud, narrow and honky", {{0, LC, 700, 0, 0.71f}, {6, P, 2000, 9, 1.2f}, {9, HC, 4000, 0, 0.71f}}, true, -28, 6, 6),
        Make("ASMR Whisper", "Airy and close, lifts quiet sounds", {{0, LC, 60, 0, 0.71f}, {9, HS, 6000, 5, 0.71f}}, true, -35, 4, 12),
        Make("Chipmunk Studio", "High pitched and squeaky", {{0, LC, 150, 0, 0.71f}, {8, P, 6000, 2, 1}}, false, -22, 3, 4, 7),
        Make("Demon Lord", "Pitch way down, dark and huge", {{0, LS, 150, 6, 0.71f}, {5, P, 900, -6, 1.2f}}, true, -24, 3, 4, -7),
    };
}

MicPreset* FindPreset(const std::string& name) {
    for (auto& p : g_presets) if (p.name == name) return &p;
    return nullptr;
}

MicPreset CaptureCurrent(Engine& e, const std::string& name) {
    MicPreset p;
    p.name = name;
    p.desc = "Your preset";
    for (int i = 0; i < kBands; i++) p.bands[i] = e.p.eq[i].Get();
    p.eqOn = e.p.eqOn;
    p.compOn = e.p.compOn;
    p.compThr = e.p.compThr; p.compRatio = e.p.compRatio; p.compAtk = e.p.compAtk; p.compRel = e.p.compRel; p.compMakeup = e.p.compMakeup;
    p.pitch = e.p.pitchSemis;
    return p;
}

void ApplyPreset(Engine& e, const MicPreset& p) {
    for (int i = 0; i < kBands; i++) e.p.eq[i].Set(p.bands[i]);
    e.p.eqOn = p.eqOn;
    e.p.compOn = p.compOn;
    e.p.compThr = p.compThr; e.p.compRatio = p.compRatio; e.p.compAtk = p.compAtk; e.p.compRel = p.compRel; e.p.compMakeup = p.compMakeup;
    e.p.pitchSemis = p.pitch;
    e.p.eqVersion++;
}

void ResetEqFlat(Engine& e) {
    for (int i = 0; i < kBands; i++) e.p.eq[i].Set(DefaultBand(i));
    e.p.eqVersion++;
}

std::string SerializePreset(const MicPreset& p) {
    std::string name;
    for (char c : p.name) name += (c == '|' || c == ';' || c == '\n' || c == '\r') ? ' ' : c;
    char buf[256];
    snprintf(buf, sizeof(buf), "%s|%d|%d|%g|%g|%g|%g|%g|%g|", name.c_str(), p.eqOn, p.compOn, p.compThr, p.compRatio, p.compAtk,
             p.compRel, p.compMakeup, p.pitch);
    std::string s = buf;
    for (int i = 0; i < kBands; i++) {
        const EqBandDef& b = p.bands[i];
        snprintf(buf, sizeof(buf), "%d,%g,%g,%g,%d;", b.type, b.freq, b.gain, b.q, b.on);
        s += buf;
    }
    return s;
}

bool ParsePreset(const std::string& s, MicPreset& p) {
    std::vector<std::string> f;
    std::string cur;
    for (char c : s) { if (c == '|') { f.push_back(cur); cur.clear(); } else cur += c; }
    f.push_back(cur);
    if (f.size() < 10 || f[0].empty()) return false;
    p.name = f[0];
    p.desc = "Your preset";
    p.builtin = false;
    p.eqOn = atoi(f[1].c_str()) != 0;
    p.compOn = atoi(f[2].c_str()) != 0;
    p.compThr = (float)atof(f[3].c_str()); p.compRatio = (float)atof(f[4].c_str()); p.compAtk = (float)atof(f[5].c_str());
    p.compRel = (float)atof(f[6].c_str()); p.compMakeup = (float)atof(f[7].c_str()); p.pitch = (float)atof(f[8].c_str());
    int i = 0;
    size_t pos = 0;
    const std::string& bs = f[9];
    while (i < kBands && pos < bs.size()) {
        size_t end = bs.find(';', pos);
        if (end == std::string::npos) end = bs.size();
        EqBandDef d = DefaultBand(i);
        int on = 1;
        if (sscanf(bs.substr(pos, end - pos).c_str(), "%d,%f,%f,%f,%d", &d.type, &d.freq, &d.gain, &d.q, &on) >= 4) {
            d.on = on != 0;
            d.type = std::max(0, std::min(d.type, BT_COUNT - 1));
        }
        p.bands[i++] = d;
        pos = end + 1;
    }
    for (; i < kBands; i++) p.bands[i] = DefaultBand(i);
    return true;
}
