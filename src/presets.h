// Loudmix - mic presets (EQ + compressor + pitch), like a voice-preset browser
#pragma once
#include "engine.h"

struct MicPreset {
    std::string name;
    std::string desc;
    bool builtin = false;
    EqBandDef bands[kBands];
    bool eqOn = true, compOn = false;
    float compThr = -22, compRatio = 3, compAtk = 4, compRel = 120, compMakeup = 4;
    float pitch = 0;
};

EqBandDef DefaultBand(int i);
std::vector<MicPreset>& Presets();  // built-ins first, then the user's own
void PresetsInit();
MicPreset CaptureCurrent(Engine& e, const std::string& name);
void ApplyPreset(Engine& e, const MicPreset& p);
void ResetEqFlat(Engine& e);
MicPreset* FindPreset(const std::string& name);
std::string SerializePreset(const MicPreset& p);
bool ParsePreset(const std::string& s, MicPreset& p);
