// Loudmix - the user interface (pages, sidebar, dialogs)
#pragma once
#include "engine.h"
#include "settings.h"

void UiInit(Engine* e, UiPrefs* ui, HWND hwnd, bool justUpdated);
void UiFrame();          // builds the whole ImGui frame
bool UiBusy();           // true while recording a hotkey (render faster)
bool UiWantsRestart();   // user pressed "Restart to update"
std::string UiUpdateRepo();
