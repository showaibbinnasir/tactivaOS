#pragma once
#include <stdint.h>

// No Arduino dependency. This is a proximity indicator, NOT a range finder.
namespace PhoneFinder {
class Filter {
 public:
  void reset() {
    valid_ = false; near_ = false; ema_ = -100.0f;
    strong_ = weak_ = 0;
  }
  void setThreshold(int dBm) {
    if (dBm < -75) dBm = -75;
    if (dBm > -45) dBm = -45;
    threshold_ = dBm;
    strong_ = weak_ = 0;
    near_ = false;  // Requalify after changing sensitivity.
  }
  int threshold() const { return threshold_; }
  bool valid() const { return valid_; }
  bool nearby() const { return near_; }
  int smoothed() const { return valid_ ? (int)(ema_ + (ema_ >= 0 ? 0.5f : -0.5f)) : 0; }
  // True once when a sequence of consistently strong RSSI readings crosses into NEARBY.
  bool push(int rssi) {
    if (rssi < -110 || rssi > -15) return false;
    if (!valid_) { ema_ = (float)rssi; valid_ = true; }
    else ema_ = 0.6f * ema_ + 0.4f * (float)rssi;
    if (!near_) {
      if (ema_ >= (float)threshold_) { if (strong_ < 3) ++strong_; }
      else strong_ = 0;
      if (strong_ >= 3) { near_ = true; weak_ = 0; return true; }
    } else {
      if (ema_ <= (float)(threshold_ - 8)) { if (weak_ < 3) ++weak_; }
      else weak_ = 0;
      if (weak_ >= 3) { near_ = false; strong_ = 0; }
    }
    return false;
  }
 private:
  bool valid_ = false, near_ = false;
  float ema_ = -100.0f;
  int threshold_ = -60;
  uint8_t strong_ = 0, weak_ = 0;
};
}
