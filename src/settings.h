#pragma once
#include "engine.h"

struct UiPrefs {
    bool closeToTray = true;
    bool startWithWindows = true;  // starts hidden in the tray when you sign in (replaces 1.4's startInTray)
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
