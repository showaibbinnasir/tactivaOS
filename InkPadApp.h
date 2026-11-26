#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <FS.h>  // fs::File for LittleFS save/load (ESP32 Core 3.x)

// Reusable OS app: NO display init and NO touch-driver dependency.
// Touch coordinates must already be transformed into 480x480 screen coordinates.
class InkPadApp {
public:
  bool begin(Arduino_GFX *display, int statusBarHeight = 40);
  void enter();
  void leave();
  void tick();
  void touchDown(int16_t x, int16_t y);
  void touchMove(int16_t x, int16_t y);
  void touchUp(int16_t x, int16_t y);
  bool exitRequested() const { return exitRequested_; }
  void clearExitRequest() { exitRequested_ = false; }
  bool isDirty() const { return dirty_; }

  // Also callable from OS shortcuts or the Serial test harness.
  void undo();
  void clearCanvas();
  bool save();
  bool load();
  // Optional, explicit flash setup; true may format an unmountable partition.
  bool initializeStorage(bool formatIfNeeded = false);
  void toggleTheme();
  void setColor(uint8_t index);   // 0..7
  void setBrush(uint8_t index);   // 0..4
  void setEraser(bool enabled);

private:
  static constexpr int kScreenW = 480;
  static constexpr int kScreenH = 480;
  static constexpr int kCanvasX = 16;
  static constexpr int kCanvasW = 448;
  static constexpr int kMaxUndo = 4;
  static constexpr int kPaletteY = 407;
  static constexpr int kBrushY = 455;
  static constexpr uint16_t kPaper = 0xFFFF;

  Arduino_GFX *gfx_ = nullptr;
  uint16_t *pixels_ = nullptr;
  uint16_t *history_[kMaxUndo] = {nullptr, nullptr, nullptr, nullptr};
  uint8_t historyCapacity_ = 0;
  uint8_t historyDepth_ = 0;
  int top_ = 40;
  int canvasY_ = 110;
  int canvasH_ = 270;
  size_t bufferBytes_ = 0;
  bool ready_ = false;
  bool active_ = false;
  bool dark_ = false;
  bool dirty_ = false;
  bool exitRequested_ = false;
  bool pointerDown_ = false;
  bool drawing_ = false;
  bool canvasGesture_ = false;
  bool eraser_ = false;
  uint8_t colorIndex_ = 0;
  uint8_t brushIndex_ = 2;
  int16_t lastX_ = 0, lastY_ = 0;
  int8_t pressedAction_ = -1;
  uint32_t pressStart_ = 0;
  uint32_t lastAnimFrame_ = 0;
  uint32_t palettePulseAt_ = 0;
  uint32_t brushPulseAt_ = 0;
  bool palettePulsing_ = false;
  bool brushPulsing_ = false;
  uint32_t toastEndsAt_ = 0;
  char toast_[22] = {0};
  bool filesystemOK_ = false;

  bool inCanvas(int x, int y) const;
  uint16_t inkColor() const;
  uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) const;
  void snapshot();
  void stamp(int x, int y);
  void segment(int x1, int y1, int x2, int y2);
  void paintFullCanvas();
  void renderAll();
  void renderHeader();
  void renderAction(int index);
  void renderPalette();
  void renderBrushes();
  void notify(const char *text);
  int actionAt(int x, int y) const;
  void performAction(int index);
  uint32_t checksum() const;
  uint32_t checksumStream(fs::File &file, size_t bytes) const;
  uint16_t uiBg() const;
  uint16_t uiPanel() const;
  uint16_t uiText() const;
};
