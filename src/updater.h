// Loudmix - self-updater (GitHub Releases, SHA-256 verified)
#pragma once
#include "common.h"

#ifndef LOUDMIX_UPDATE_REPO
#define LOUDMIX_UPDATE_REPO ""   // "owner/repo" - set in build.sh (UPDATE_REPO=...)
#endif

enum UpdState { UP_IDLE, UP_CHECKING, UP_LATEST, UP_AVAILABLE, UP_DOWNLOADING, UP_READY, UP_ERROR, UP_NOREPO };

struct UpdateStatus {
    int state = UP_IDLE;
    std::string latest, notes, error;
    float progress = 0;
};

void UpdaterCleanup();                       // removes the previous exe left from the last update
void UpdaterCheck(const std::string& repo);  // async
void UpdaterInstall();                       // async; state becomes UP_READY when the new exe is in place
UpdateStatus UpdaterGet();
bool UpdaterRelaunch();                      // starts the new exe (call after shutting down)
int CompareVersions(const std::string& a, const std::string& b);
