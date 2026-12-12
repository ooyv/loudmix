// Loudmix - self-install into %LOCALAPPDATA%\Programs\Loudmix with Desktop / Start menu shortcuts
#pragma once

// Returns true when this process started the installed copy and should quit now.
bool InstallIfNeeded();
extern bool g_justMoved;
// Adds or removes Loudmix from Windows startup (HKCU Run, started hidden in the tray).
void ApplyStartWithWindows(bool on);  // this run is the first one after moving into the Loudmix folder
