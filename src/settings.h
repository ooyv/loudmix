#pragma once
#include "engine.h"

struct UiPrefs {
    bool closeToTray = true;
    bool startInTray = false;
    bool seenWelcome = false;
    int winW = 0, winH = 0;
    int theme = 0;
    std::string currentPreset = "Flat";
    bool presetModified = false;
    std::string favs[9];
    bool autoUpdate = true;
    std::string updateRepo;  // empty = the repo built into the exe
};

void LoadSettings(Engine& e, UiPrefs& ui);
void SaveSettingsIfChanged(Engine& e, const UiPrefs& ui, bool force = false);
