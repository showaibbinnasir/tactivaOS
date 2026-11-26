#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include "PhoneFinderCore.h"

// Draws only y >= top (the Shell retains status bar/control centre ownership).
// Does not create a second BLE client, a scanner, a touch driver, or a framebuffer.
class PhoneFinderApp {
 public:
  bool begin(Arduino_GFX* display, int top=48);
  void enter();
  void leave();
  void redraw();
  void connected(bool isConnected);
  void sample(int rssi, uint32_t now);
  void tick(uint32_t now);
  void tap(int x, int y);
  bool isActive() const { return active_; }
  int threshold() const { return filter_.threshold(); }
 private:
  Arduino_GFX* d_ = nullptr;
  PhoneFinder::Filter filter_;
  bool active_ = false;
  bool link_ = false;
  bool dirty_ = true;
  bool alertDismissed_ = false;
  bool lastPulse_ = false;
  uint32_t alertStarted_ = 0;
  uint32_t lastDraw_ = 0;
  uint32_t lastReading_ = 0;
  int latestRaw_ = 0;
  int top_ = 48;
  void paint(uint32_t now);
  void text(int x,int y,int scale,uint16_t colour,const char* value);
};
