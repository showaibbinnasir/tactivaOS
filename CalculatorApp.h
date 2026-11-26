#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>

// Does not own the display, touch controller or status bar.
class CalculatorApp {
public:
  void begin(Arduino_GFX *display, int statusBarHeight = 40);
  void enter();
  void leave();
  void tick();
  // Feed touch events from the OS's own touch driver.
  void touchDown(int x, int y);
  void touchUp(int x, int y);
  void touchCancel();
  void setDark(bool enabled);
  bool isDark() const { return dark; }
  void toggleTheme();
  void setLargeTargets(bool enabled, bool redraw = true);
  bool compatibleRelease(int startX, int startY, int endX, int endY) const;
  // Useful for USB Serial testing with no touch driver.
  void press(const char *key);
private:
  Arduino_GFX *gfx = nullptr;
  int top = 40;
  bool dark = false, active = false, error = false, fresh = false;
  bool largeTargets = false;
  String entry = "0", expression = "";
  double accumulator = 0;
  char pending = 0;
  int pressedIndex = -1, flashIndex = -1;
  uint32_t pressAt = 0, inputAt = 0, flashAt = 0;
  bool inputAnimating = false;
  void render();
  void drawHeader();
  void drawPad();
  void drawKey(int index, bool pressed);
  void drawDisplay(bool animated);
  void apply(const String &key);
  String format(double value);
  int keyAt(int x, int y) const;
  int keypadTop() const;
  uint16_t bg() const, text() const, accent() const, pad() const;
};
