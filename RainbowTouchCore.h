#pragma once
#include <stdint.h>
// RainbowTouch input policy. Independent of Arduino and graphics so it can
// be unit tested on a desktop. No ownership of GT911, display, BLE or apps.
namespace RainbowTouch {
enum Mode : uint8_t { NORMAL = 0, STEADY = 1, LARGE = 2, PRECISION = 3 };

class Engine {
public:
  void restore(Mode m, int meanCalibrationError) {
    mode_ = m <= PRECISION ? m : NORMAL;
    calibrationError_ = clamp(meanCalibrationError, 0, 40);
    touchJitter_ = 0;
    samples_ = 0;
  }
  Mode mode() const { return mode_; }
  void setMode(Mode m) { mode_ = m <= PRECISION ? m : NORMAL; }
  int calibrationError() const { return calibrationError_; }
  void setCalibrationError(int px) { calibrationError_ = clamp(px, 0, 40); }
  void resetCalibration() { calibrationError_ = 0; touchJitter_ = 0; samples_ = 0; }

  // Optional, bounded adjustment learned from *accepted* taps only.
  // It never changes GT911 coordinates or stores behavioural traces.
  void observeStableTap(int peakTravel) {
    if (mode_ != STEADY || peakTravel < 0 || peakTravel > 32) return;
    if (samples_ == 0) touchJitter_ = peakTravel;
    else touchJitter_ = (7 * touchJitter_ + peakTravel + 4) / 8;
    if (samples_ < 255) ++samples_;
  }

  int tapAllowance() const {
    switch (mode_) {
      case STEADY: return clamp(26 + calibrationError_ / 4 + touchJitter_ / 3, 26, 38);
      case LARGE: return 30;
      case PRECISION: return 12;
      default: return 25;
    }
  }
  int calcMaxTravel() const {
    switch (mode_) {
      case STEADY: return clamp(22 + calibrationError_ / 5 + touchJitter_ / 4, 22, 32);
      case LARGE: return 25;
      case PRECISION: return 13;
      default: return 20;
    }
  }
  int swipeThreshold() const {
    switch (mode_) {
      case STEADY: return clamp(29 + calibrationError_ / 4 + touchJitter_ / 3, 29, 43);
      case LARGE: return 26;
      case PRECISION: return 25;
      default: return 17;
    }
  }
  int cardMargin() const { return mode_ == LARGE ? 8 : (mode_ == STEADY ? 5 : 0); }
  uint32_t launcherHoldMs() const {
    switch (mode_) {
      case STEADY: return 235;
      case LARGE: return 185;
      case PRECISION: return 420;
      default: return 210;
    }
  }
  uint32_t calcHoldMs() const {
    switch (mode_) {
      case STEADY: return 155;
      case LARGE: return 100;
      case PRECISION: return 340;
      default: return 105;
    }
  }
  uint32_t generalHoldMs() const {
    return mode_ == PRECISION ? 340 : 65;
  }
  uint32_t minimumReleaseMs() const {
    return mode_ == PRECISION ? 340 : (mode_ == STEADY ? 45 : 0);
  }
  bool validRelease(uint32_t heldMs, int peakTravel) const {
    return heldMs >= minimumReleaseMs() && heldMs < 1800 && peakTravel <= tapAllowance();
  }
  bool isNormal() const { return mode_ == NORMAL; }
  const char* modeName() const {
    switch (mode_) {
      case STEADY: return "STEADY";
      case LARGE: return "LARGE TARGETS";
      case PRECISION: return "PRECISION";
      default: return "NORMAL";
    }
  }
private:
  static int clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
  Mode mode_ = NORMAL;
  int calibrationError_ = 0;
  int touchJitter_ = 0;
  uint8_t samples_ = 0;
};
} // namespace RainbowTouch
