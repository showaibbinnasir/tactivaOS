#include "InkPadApp.h"
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// All colours are prefixed to avoid Arduino_GFX RGB macro name collisions.
namespace {
constexpr uint16_t INK_BLACK = 0x20A4;
constexpr uint16_t INK_RED = 0xF32C;
constexpr uint16_t INK_VIOLET = 0x955F;
constexpr uint16_t INK_BLUE = 0x3CD9;
constexpr uint16_t INK_CYAN = 0x4E9D;
constexpr uint16_t INK_GREEN = 0x55CE;
constexpr uint16_t INK_YELLOW = 0xFE08;
constexpr uint16_t INK_ORANGE = 0xFC44;
constexpr uint16_t INK_WHITE = 0xFFFF;
constexpr uint16_t INK_MUTED = 0xA555;
constexpr uint16_t INK_DARK_PANEL = 0x2948;
constexpr uint16_t INK_PASTEL = 0xF4BD;
constexpr uint16_t INK_DARK_BG = 0x18C6;
constexpr uint16_t INK_ACCENT = 0x9CBF;
constexpr uint16_t kColors[8] = {
  INK_BLACK, INK_RED, INK_VIOLET, INK_BLUE,
  INK_CYAN, INK_GREEN, INK_YELLOW, INK_ORANGE
};
constexpr uint8_t kBrushRadii[5] = {2, 4, 7, 11, 17};
constexpr int kActionX[5] = {176, 233, 290, 347, 404};
const char *const kActionLabel[5] = {"UNDO", "SAVE", "LOAD", "NEW", "EXIT"};
constexpr int kColorCenters[8] = {36, 82, 128, 174, 220, 266, 312, 358};
constexpr const char *kFileName = "/inkpad.rgb565";
constexpr const char *kTempFile = "/inkpad.tmp";
constexpr uint32_t kFnvStart = 2166136261UL;

struct InkFileHeader {
  char magic[4];
  uint16_t width;
  uint16_t height;
  uint32_t hash;
};
static_assert(sizeof(InkFileHeader) == 12, "Unexpected file header size");

uint16_t *allocCanvas(size_t size) {
  uint16_t *p = static_cast<uint16_t *>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!p) p = static_cast<uint16_t *>(malloc(size));
  return p;
}

void centerText(Arduino_GFX *g, int cx, int y, const char *s,
                int scale, uint16_t color) {
  g->setTextSize(scale);
  g->setTextColor(color);
  g->setCursor(cx - (int)strlen(s) * 3 * scale, y);
  g->print(s);
}
}  // namespace

uint16_t InkPadApp::rgb(uint8_t r, uint8_t g, uint8_t b) const {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
uint16_t InkPadApp::uiBg() const { return dark_ ? INK_DARK_BG : INK_PASTEL; }
uint16_t InkPadApp::uiPanel() const { return dark_ ? INK_DARK_PANEL : INK_WHITE; }
uint16_t InkPadApp::uiText() const { return dark_ ? INK_WHITE : INK_BLACK; }
uint16_t InkPadApp::inkColor() const { return eraser_ ? kPaper : kColors[colorIndex_]; }

bool InkPadApp::begin(Arduino_GFX *display, int statusBarHeight) {
  if (!display || display->width() != 480 || display->height() != 480) return false;
  int requestedTop = constrain(statusBarHeight, 0, 70);
  if (ready_) return display == gfx_ && requestedTop == top_;
  gfx_ = display;
  top_ = requestedTop;
  canvasY_ = top_ + 70;
  canvasH_ = 380 - canvasY_; // Always finishes at physical y=379.
  bufferBytes_ = (size_t)kCanvasW * (size_t)canvasH_ * sizeof(uint16_t);

  // May be called again during OS app switching; don't allocate twice.
  if (!pixels_) {
    pixels_ = allocCanvas(bufferBytes_);
    if (!pixels_) {
      Serial.println("InkPad: can't allocate RGB565 canvas");
      return false;
    }
    for (size_t i = 0; i < bufferBytes_ / 2; ++i) pixels_[i] = kPaper;
    for (int i = 0; i < kMaxUndo; ++i) {
      history_[i] = allocCanvas(bufferBytes_);
      if (!history_[i]) break;  // Drawing still works without undo buffers.
      ++historyCapacity_;
    }
    // Never auto-format shared OS flash storage. See README for first-time setup.
    filesystemOK_ = LittleFS.begin(false);
    if (filesystemOK_) {
      load();  // Restores the last explicitly saved drawing, if present.
      historyDepth_ = 0;
      dirty_ = false;
    } else {
      Serial.println("InkPad: LittleFS not mounted; SAVE disabled. See README.");
    }
  }
  ready_ = true;
  gfx_->setTextWrap(false);
  return true;
}

void InkPadApp::enter() {
  if (!ready_) return;
  active_ = true;
  exitRequested_ = false;
  pointerDown_ = false;
  drawing_ = false;
  canvasGesture_ = false;
  renderAll();
}
void InkPadApp::leave() {
  active_ = false;
  pointerDown_ = false;
  drawing_ = false;
  canvasGesture_ = false;
  pressedAction_ = -1;
}

bool InkPadApp::inCanvas(int x, int y) const {
  return x >= kCanvasX && x < kCanvasX + kCanvasW &&
         y >= canvasY_ && y < canvasY_ + canvasH_;
}
void InkPadApp::snapshot() {
  if (!pixels_ || historyCapacity_ == 0) return;
  uint16_t *slot;
  if (historyDepth_ < historyCapacity_) {
    slot = history_[historyDepth_++];
  } else {
    slot = history_[0];
    for (int i = 1; i < historyCapacity_; ++i) history_[i - 1] = history_[i];
    history_[historyCapacity_ - 1] = slot;
  }
  memcpy(slot, pixels_, bufferBytes_);
}

// Writes only affected scanlines to the RGB display; no full-screen redraw per move.
// All stamp coordinates are clipped to the white drawing rectangle.
void InkPadApp::stamp(int px, int py) {
  if (!active_ || !pixels_ || !inCanvas(px, py)) return;
  int r = kBrushRadii[brushIndex_];
  uint16_t ink = inkColor();
  int localX = px - kCanvasX;
  int localY = py - canvasY_;
  for (int oy = -r; oy <= r; ++oy) {
    int row = localY + oy;
    if (row < 0 || row >= canvasH_) continue;
    int span = (int)sqrtf((float)(r * r - oy * oy));
    int left = max(0, localX - span);
    int right = min(kCanvasW - 1, localX + span);
    if (left > right) continue;
    uint16_t *dst = pixels_ + (size_t)row * kCanvasW + left;
    int count = right - left + 1;
    for (int i = 0; i < count; ++i) dst[i] = ink;
    gfx_->drawFastHLine(kCanvasX + left, canvasY_ + row, count, ink);
  }
  dirty_ = true;
}
void InkPadApp::segment(int x1, int y1, int x2, int y2) {
  float dx = (float)x2 - x1, dy = (float)y2 - y1;
  float length = sqrtf(dx * dx + dy * dy);
  float spacing = max(1.0f, kBrushRadii[brushIndex_] * 0.42f);
  int steps = max(1, (int)ceilf(length / spacing));
  for (int i = 1; i <= steps; ++i) {
    float t = (float)i / (float)steps;
    stamp((int)lroundf(x1 + t * dx), (int)lroundf(y1 + t * dy));
  }
}

void InkPadApp::paintFullCanvas() {
  if (!active_ || !pixels_) return;
  gfx_->draw16bitRGBBitmap(kCanvasX, canvasY_, pixels_, kCanvasW, canvasH_);
}

void InkPadApp::renderAction(int i) {
  if (!active_ || i < 0 || i > 4) return;
  int x = kActionX[i], y = top_ + 12;
  bool lit = pressedAction_ == i;
  uint16_t fill = lit ? INK_ACCENT : uiPanel();
  uint16_t fg = lit ? INK_BLACK : uiText();
  gfx_->fillRoundRect(x, y, 52, 37, 10, fill);
  centerText(gfx_, x + 26, y + 15, kActionLabel[i], 1, fg);
}

void InkPadApp::renderHeader() {
  if (!active_) return;
  gfx_->fillRect(0, top_, kScreenW, 65, uiBg());
  gfx_->setTextColor(uiText());
  gfx_->setTextSize(3);
  gfx_->setCursor(17, top_ + 14);
  gfx_->print("INKPAD");
  gfx_->setTextSize(1);
  gfx_->setCursor(19, top_ + 47);
  if (toast_[0] && (int32_t)(millis() - toastEndsAt_) < 0) {
    gfx_->setTextColor(dark_ ? INK_CYAN : INK_VIOLET);
    gfx_->print(toast_);
  } else {
    gfx_->setTextColor(dark_ ? INK_MUTED : INK_BLACK);
    gfx_->print(dirty_ ? "UNSAVED  *" : "SKETCH STUDIO");
  }
  for (int i = 0; i < 5; ++i) renderAction(i);
}

void InkPadApp::renderPalette() {
  if (!active_) return;
  gfx_->fillRoundRect(16, 386, 448, 43, 13, uiPanel());
  for (int i = 0; i < 8; ++i) {
    int cx = kColorCenters[i];
    if (!eraser_ && colorIndex_ == i) {
      gfx_->drawCircle(cx, kPaletteY, 19, dark_ ? INK_WHITE : INK_BLACK);
      gfx_->drawCircle(cx, kPaletteY, 20, dark_ ? INK_WHITE : INK_BLACK);
      if (palettePulsing_) {
        unsigned age = (unsigned)(millis() - palettePulseAt_);
        if (age < 220) {
          int pulseRadius = 16 + (int)(age * 4 / 220);
          gfx_->drawCircle(cx, kPaletteY, pulseRadius, INK_ACCENT);
        }
      }
    }
    gfx_->fillCircle(cx, kPaletteY, 14, kColors[i]);
    if (i == 0) gfx_->drawCircle(cx, kPaletteY, 14, INK_MUTED);
  }
  gfx_->fillRoundRect(411, 389, 46, 37, 9,
                       eraser_ ? INK_ACCENT : (dark_ ? INK_DARK_BG : 0xEF5D));
  gfx_->setTextColor(eraser_ ? INK_BLACK : uiText());
  gfx_->setTextSize(1);
  gfx_->setCursor(424, 399); gfx_->print("E");
  gfx_->setCursor(417, 413); gfx_->print("RUB");
  if (eraser_ && palettePulsing_ && (unsigned)(millis() - palettePulseAt_) < 220)
    gfx_->drawRoundRect(413, 391, 42, 33, 7, INK_VIOLET);
}

void InkPadApp::renderBrushes() {
  if (!active_) return;
  gfx_->fillRoundRect(16, 435, 448, 42, 13, uiPanel());
  for (int i = 0; i < 5; ++i) {
    int x = 42 + 59 * i;
    bool selected = brushIndex_ == i;
    if (selected) gfx_->fillRoundRect(x - 24, 438, 48, 36, 12,
                                      dark_ ? 0x42AE : 0xE6BD);
    if (selected && brushPulsing_ &&
        (unsigned)(millis() - brushPulseAt_) < 220) {
      int inset = (int)((millis() - brushPulseAt_) * 4 / 220);
      gfx_->drawRoundRect(x - 24 + inset, 438 + inset,
                          48 - inset * 2, 36 - inset * 2, 10, INK_VIOLET);
    }
    gfx_->fillCircle(x, kBrushY,
                     3 + i * 3, selected ? INK_VIOLET : uiText());
  }
  gfx_->fillRoundRect(365, 440, 91, 31, 10,
                       dark_ ? INK_DARK_BG : 0xE6BD);
  centerText(gfx_, 410, 451, dark_ ? "LIGHT UI" : "DARK UI", 1, uiText());
}

void InkPadApp::renderAll() {
  if (!active_) return;
  // Everything this app paints starts at or below top_, preserving y=0..top_-1.
  gfx_->fillRect(0, top_, 480, 480 - top_, uiBg());
  renderHeader();
  gfx_->fillRoundRect(12, canvasY_ - 4, 456, canvasH_ + 8, 16,
                      dark_ ? 0x1083 : 0xD5B8);
  gfx_->fillRect(kCanvasX, canvasY_, kCanvasW, canvasH_, kPaper);
  paintFullCanvas();
  renderPalette();
  renderBrushes();
}

void InkPadApp::notify(const char *msg) {
  strncpy(toast_, msg, sizeof(toast_) - 1);
  toast_[sizeof(toast_) - 1] = 0;
  toastEndsAt_ = millis() + 1400;
  renderHeader();
}

int InkPadApp::actionAt(int x, int y) const {
  if (y < top_ + 12 || y >= top_ + 49) return -1;
  for (int i = 0; i < 5; ++i)
    if (x >= kActionX[i] && x < kActionX[i] + 52) return i;
  return -1;
}

void InkPadApp::touchDown(int16_t x, int16_t y) {
  if (!active_ || pointerDown_ || y < top_) return;
  pointerDown_ = true;
  canvasGesture_ = inCanvas(x, y);
  pressedAction_ = actionAt(x, y);
  pressStart_ = millis();
  if (pressedAction_ >= 0) {
    renderAction(pressedAction_);  // Instant tactile visual feedback.
    return;
  }
  if (canvasGesture_) {
    snapshot();
    drawing_ = true;
    lastX_ = x;
    lastY_ = y;
    stamp(x, y);
  }
}

void InkPadApp::touchMove(int16_t x, int16_t y) {
  if (!active_ || !pointerDown_) return;
  if (drawing_) {
    if (inCanvas(x, y)) {
      segment(lastX_, lastY_, x, y);
      lastX_ = x;
      lastY_ = y;
    } else {
      // Break a stroke that leaves the canvas; never paint the tool rows.
      drawing_ = false;
    }
  }
}

void InkPadApp::touchUp(int16_t x, int16_t y) {
  if (!active_ || !pointerDown_) return;
  pointerDown_ = false;
  if (drawing_) {
    if (inCanvas(x, y)) segment(lastX_, lastY_, x, y);
    drawing_ = false;
    renderHeader();  // Updates UNSAVED indicator.
    canvasGesture_ = false;
    return;
  }
  if (canvasGesture_) {
    canvasGesture_ = false;
    renderHeader();
    return;  // A brush stroke leaving the canvas must not select UI controls.
  }
  int action = actionAt(x, y);
  if (pressedAction_ >= 0) {
    if (action == pressedAction_) performAction(action);
    // Highlight is removed by tick() after a short minimum hold.
    return;
  }
  if (y >= 386 && y <= 431) {
    for (int i = 0; i < 8; ++i) {
      if (abs(x - kColorCenters[i]) <= 21) { setColor(i); return; }
    }
    if (x >= 408 && x <= 460) { setEraser(true); return; }
  }
  if (y >= 434 && y <= 478) {
    for (int i = 0; i < 5; ++i) {
      if (abs(x - (42 + 59 * i)) <= 25) { setBrush(i); return; }
    }
    if (x >= 364 && x <= 463) toggleTheme();
  }
}

void InkPadApp::setColor(uint8_t index) {
  if (index >= 8) return;
  colorIndex_ = index;
  eraser_ = false;
  palettePulseAt_ = millis();
  palettePulsing_ = true;
  renderPalette();
}
void InkPadApp::setBrush(uint8_t index) {
  if (index >= 5) return;
  brushIndex_ = index;
  brushPulseAt_ = millis();
  brushPulsing_ = true;
  renderBrushes();
}
void InkPadApp::setEraser(bool enabled) {
  eraser_ = enabled;
  palettePulseAt_ = millis();
  palettePulsing_ = true;
  renderPalette();
}
void InkPadApp::toggleTheme() {
  dark_ = !dark_;
  renderAll();  // A deliberate UI change; stored drawing stays unchanged.
}
void InkPadApp::undo() {
  if (!pixels_ || historyDepth_ == 0) { notify("NOTHING TO UNDO"); return; }
  memcpy(pixels_, history_[--historyDepth_], bufferBytes_);
  dirty_ = true;
  paintFullCanvas();
  notify("UNDO COMPLETE");
}
void InkPadApp::clearCanvas() {
  if (!pixels_) return;
  snapshot();
  for (size_t i = 0; i < bufferBytes_ / 2; ++i) pixels_[i] = kPaper;
  dirty_ = true;
  paintFullCanvas();
  notify("NEW CANVAS");
}
uint32_t InkPadApp::checksum() const {
  uint32_t h = kFnvStart;
  const uint8_t *p = reinterpret_cast<const uint8_t *>(pixels_);
  for (size_t i = 0; i < bufferBytes_; ++i) { h ^= p[i]; h *= 16777619UL; }
  return h;
}
uint32_t InkPadApp::checksumStream(fs::File &f, size_t bytes) const {
  uint32_t h = kFnvStart;
  uint8_t chunk[512];
  while (bytes) {
    size_t wanted = min(bytes, sizeof(chunk));
    int got = f.read(chunk, wanted);
    if (got != (int)wanted) return 0;
    for (int i = 0; i < got; ++i) { h ^= chunk[i]; h *= 16777619UL; }
    bytes -= wanted;
  }
  return h;
}
bool InkPadApp::initializeStorage(bool formatIfNeeded) {
  filesystemOK_ = LittleFS.begin(formatIfNeeded);
  if (!filesystemOK_) return false;
  // Mounting does not change the current drawing. LOAD is a separate action.
  return true;
}

bool InkPadApp::save() {
  if (!pixels_ || !filesystemOK_) { notify("STORAGE NOT READY"); return false; }
  fs::File f = LittleFS.open(kTempFile, "w");
  if (!f) { notify("SAVE FAILED"); return false; }
  InkFileHeader head = {{'I','N','K','1'}, (uint16_t)kCanvasW,
                        (uint16_t)canvasH_, checksum()};
  bool ok = f.write((const uint8_t *)&head, sizeof(head)) == sizeof(head) &&
            f.write((const uint8_t *)pixels_, bufferBytes_) == bufferBytes_;
  f.close();
  if (ok) {
    // LittleFS rename generally replaces the destination atomically.
    ok = LittleFS.rename(kTempFile, kFileName);
  }
  if (!ok) LittleFS.remove(kTempFile);
  if (ok) { dirty_ = false; notify("DRAWING SAVED"); }
  else notify("SAVE FAILED");
  return ok;
}
bool InkPadApp::load() {
  if (!pixels_ || !filesystemOK_) { if (active_) notify("STORAGE NOT READY"); return false; }
  fs::File f = LittleFS.open(kFileName, "r");
  if (!f) { if (active_) notify("NO SAVED DRAWING"); return false; }
  InkFileHeader head;
  bool ok = f.size() == (size_t)sizeof(head) + bufferBytes_ &&
            f.read((uint8_t *)&head, sizeof(head)) == sizeof(head) &&
            memcmp(head.magic, "INK1", 4) == 0 &&
            head.width == kCanvasW && head.height == canvasH_;
  if (ok) ok = checksumStream(f, bufferBytes_) == head.hash;
  if (ok) {
    f.seek(sizeof(head));
    // The file was already validated in full before overwriting the live canvas.
    if (active_) snapshot();
    ok = f.read((uint8_t *)pixels_, bufferBytes_) == (int)bufferBytes_;
  }
  f.close();
  if (ok) {
    dirty_ = false;
    paintFullCanvas();
    if (active_) notify("DRAWING LOADED");
  } else if (active_) notify("INVALID SAVE FILE");
  return ok;
}
void InkPadApp::performAction(int index) {
  switch (index) {
    case 0: undo(); break;
    case 1: save(); break;
    case 2: load(); break;
    case 3: clearCanvas(); break;
    case 4: exitRequested_ = true; notify("RETURN TO OS"); break;
  }
}
void InkPadApp::tick() {
  if (!active_) return;
  uint32_t now = millis();
  // Hold pressed action highlighting for 125ms after a fast tap.
  if (!pointerDown_ && pressedAction_ >= 0 && (uint32_t)(now - pressStart_) > 125) {
    int prev = pressedAction_;
    pressedAction_ = -1;
    renderAction(prev);
  }
  if (toast_[0] && (int32_t)(now - toastEndsAt_) >= 0) {
    toast_[0] = 0;
    renderHeader();
  }
  if ((palettePulsing_ || brushPulsing_) &&
      (uint32_t)(now - lastAnimFrame_) >= 32) {
    lastAnimFrame_ = now;
    if (palettePulsing_) {
      if ((uint32_t)(now - palettePulseAt_) >= 220) palettePulsing_ = false;
      renderPalette();
    }
    if (brushPulsing_) {
      if ((uint32_t)(now - brushPulseAt_) >= 220) brushPulsing_ = false;
      renderBrushes();
    }
  }
}
