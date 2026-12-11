#pragma once
#include "engine.h"

extern const char* const kBandTypeNames[BT_COUNT];
// Draws the EQ graph at the cursor. Returns true when the user changed a band.
bool DrawEqGraph(Engine& e, float height, int& selectedBand);
