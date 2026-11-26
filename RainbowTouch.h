#pragma once
#include "RainbowTouchCore.h"
namespace RainbowTouch {
// The singleton owns only preference state + small gesture policy counters.
// Main RainbowOS remains the sole display, I2C/touch and application owner.
extern Engine engine;
void begin();
void chooseMode(Mode mode); // saves mode to dedicated NVS namespace
void finishCalibration(int averageErrorPx); // saves bounded error estimate
void clearCalibration();
} // namespace RainbowTouch
