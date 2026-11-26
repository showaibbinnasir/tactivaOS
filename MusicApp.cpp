#include "MusicApp.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {
constexpr uint16_t SW_BG = 0x1085, SW_PANEL = 0x2109, SW_CARD = 0x318E;
constexpr uint16_t SW_MAIN = 0xFFFF, SW_MUTED = 0xBDF7, SW_LILAC = 0xC49F;
constexpr uint16_t SW_PURPLE = 0x94BC, SW_PINK = 0xF51D, SW_BAR = 0x4A12;
constexpr uint16_t SW_DEEP = 0x18A8;
void copyText(char* dst, size_t n, const char* src) {
  if (!src) src = "";
  snprintf(dst, n, "%s", src);
}
int clampi(int value, int minv, int maxv) { return value < minv ? minv : (value > maxv ? maxv : value); }
} // namespace

bool MusicApp::begin(Arduino_GFX* display, int statusBarHeight) {
  if (!display || display->width() != 480 || display->height() != 480) return false;
  // All controls below the RainbowOS 48px bar, including bottom volume row.
  if (statusBarHeight < 40 || statusBarHeight > 55) return false;
  gfx_ = display;
  top_ = statusBarHeight;
  initialized_ = true;
  gfx_->setTextWrap(false);
  return true;
}
void MusicApp::enter() { if (!initialized_) return; active_ = true; exitRequested_ = false; drawBase(); }
void MusicApp::leave() { active_ = false; touching_ = false; pressed_ = -1; selected_ = -1; }
void MusicApp::setCommandHandler(CommandHandler fn, void* ctx) { command_ = fn; commandContext_ = ctx; }
void MusicApp::setLink(LinkState next) { if (link_ == next) return; link_ = next; if (active_) drawStatus(); }
void MusicApp::setPlayer(const char* s) { copyText(player_, sizeof(player_), s); if (active_) drawStatus(); }
void MusicApp::setTitle(const char* s) { copyText(title_, sizeof(title_), s); if (active_) drawMetadata(); }
void MusicApp::setArtist(const char* s) { copyText(artist_, sizeof(artist_), s); if (active_) drawMetadata(); }
void MusicApp::setAlbum(const char* s) { copyText(album_, sizeof(album_), s); if (active_) drawMetadata(); }
void MusicApp::setDuration(float sec) { duration_ = isfinite(sec) && sec > 0 ? sec : 0; if (active_) drawProgress(); }
void MusicApp::setPlayback(int state, float rate, float elapsedSec) {
  playback_ = state == 1 ? 1 : 0;
  rate_ = isfinite(rate) && rate > 0 && playback_ == 1 ? rate : 0;
  anchorElapsed_ = isfinite(elapsedSec) && elapsedSec >= 0 ? elapsedSec : 0;
  anchorMs_ = millis();
  if (active_) { drawButton(2); drawProgress(); }
}
void MusicApp::setVolume(float v) { volume_ = isfinite(v) ? fminf(1, fmaxf(0, v)) : -1; if (active_) drawVolume(); }
void MusicApp::setDemo(bool b) {
  demo_ = b;
  if (b) {
    setLink(READY); setPlayer("DEMO PLAYER"); setTitle("Purple Skyline");
    setArtist("Sample track - demo mode"); setDuration(198); setVolume(0.65);
    setPlayback(1, 1.0f, 67);
  } else {
    setLink(WAITING); setPlayer("iPhone"); setTitle("Nothing playing");
    setArtist("Open Spotify on iPhone"); setDuration(0); setVolume(-1);
    setPlayback(0, 0, 0);
  }
  if (active_) drawBase();
}
float MusicApp::elapsed() const {
  float s = anchorElapsed_ + ((millis() - anchorMs_) / 1000.0f) * rate_;
  if (s < 0) s = 0;
  if (duration_ > 0 && s > duration_) s = duration_;
  return s;
}
void MusicApp::text(int x, int y, const char* s, int scale, uint16_t color) {
  gfx_->setTextSize(scale); gfx_->setTextColor(color); gfx_->setCursor(x, y); gfx_->print(s);
}
void MusicApp::centered(int cx, int y, const char* value, int size, uint16_t color, int maxChars) {
  // Default Arduino font is 6px/char. Compact ASCII-friendly ellipsis.
  char clipped[65];
  int maxn = clampi(maxChars, 3, 60);
  size_t len = strlen(value);
  if (len > (size_t)maxn) {
    memcpy(clipped, value, maxn - 3);
    memcpy(clipped + maxn - 3, "...", 3);
    clipped[maxn] = '\0';
  } else copyText(clipped, sizeof(clipped), value);
  int w = (int)strlen(clipped) * 6 * size;
  text(cx - w / 2, y, clipped, size, color);
}
void MusicApp::drawBase() {
  if (!active_) return;
  // Strict invariant: no calls touch rows 0 .. top_-1.
  gfx_->fillRect(0, top_, 480, 480 - top_, SW_BG);
  gfx_->fillRoundRect(12, top_ + 12, 35, 32, 9, SW_PANEL);
  text(22, top_ + 18, "<", 2, SW_MAIN);
  text(60, top_ + 16, "SOUNDWAVE", 2, SW_MAIN);
  text(60, top_ + 41, "MUSIC REMOTE", 1, SW_MUTED);
  drawModeButton();
  drawStatus(); drawArtwork(); drawMetadata(); drawProgress(); drawControls(); drawVolume();
}
void MusicApp::drawModeButton() {
  if (!active_) return;
  gfx_->fillRoundRect(188,top_+12,91,32,9,demo_ ? SW_PINK : SW_PANEL);
  text(207,top_+22,demo_ ? "LIVE" : "DEMO",1,demo_ ? SW_DEEP : SW_MAIN);
}
void MusicApp::drawStatus() {
  if (!active_) return;
  gfx_->fillRoundRect(290, top_ + 8, 170, 49, 15, SW_PANEL);
  const char* msg = link_ == READY ? "AMS READY" : link_ == PAIRING ? "PAIRING" :
                    link_ == SEARCHING ? "FINDING AMS" : link_ == UNAVAILABLE ? "NO AMS" : "WAITING BLE";
  gfx_->fillCircle(310, top_ + 20, 5, link_ == READY ? 0x67F2 : SW_PINK);
  text(323, top_ + 14, msg, 1, SW_MAIN);
  char shortName[26];
  snprintf(shortName, sizeof(shortName), "%.21s", player_);
  text(302, top_ + 34, shortName, 1, SW_MUTED);
}
void MusicApp::drawArtwork() {
  if (!active_) return;
  gfx_->fillRoundRect(157, top_ + 64, 166, 166, 27, SW_CARD);
  gfx_->fillCircle(240, top_ + 147, 68, SW_PURPLE);
  gfx_->fillCircle(240, top_ + 147, 59, SW_DEEP);
  gfx_->drawCircle(240, top_ + 147, 48, SW_LILAC);
  gfx_->drawCircle(240, top_ + 147, 34, SW_BAR);
  gfx_->fillCircle(240, top_ + 147, 16, SW_PINK);
  gfx_->fillCircle(240, top_ + 147, 6, SW_MAIN);
}
void MusicApp::drawMetadata() {
  if (!active_) return;
  gfx_->fillRect(6, top_ + 237, 468, 63, SW_BG);
  centered(240, top_ + 240, title_, 3, SW_MAIN, 24);
  centered(240, top_ + 271, artist_, 1, SW_MUTED, 49);
  if (album_[0]) centered(240, top_ + 285, album_, 1, SW_LILAC, 43);
}
void MusicApp::drawProgress() {
  if (!active_) return;
  gfx_->fillRect(18, top_ + 304, 444, 38, SW_BG);
  gfx_->fillRoundRect(26, top_ + 308, 428, 7, 3, SW_BAR);
  float ratio = duration_ > 0 ? elapsed()/duration_ : 0;
  int w = clampi((int)roundf(428 * ratio), 0, 428);
  if (w) gfx_->fillRoundRect(26, top_ + 308, w, 7, 3, SW_PINK);
  char left[14], right[14];
  int s = (int)elapsed(), d = (int)duration_;
  snprintf(left, sizeof(left), "%d:%02d", s / 60, s % 60);
  if (duration_ > 0) snprintf(right, sizeof(right), "%d:%02d", d / 60, d % 60);
  else snprintf(right, sizeof(right), "--:--");
  text(27, top_ + 321, left, 1, SW_MUTED);
  text(425 - (int)strlen(right) * 6, top_ + 321, right, 1, SW_MUTED);
}
void MusicApp::drawButton(int i) {
  if (!active_ || i < 0 || i > 5) return;
  // Transport controls y=400 +/- ; all are physically below reserved bar.
  int cx = 240, cy = top_ + 347, r = 31;
  if (i == 0) cx = 116;
  if (i == 1) cx = 362;
  if (i == 2) r = 42;
  if (i == 3) { cx = 425; cy = top_ + 347; r = 23; }
  if (i == 4) { cx = 115; cy = top_ + 403; r = 23; }
  if (i == 5) { cx = 364; cy = top_ + 403; r = 23; }
  uint16_t fill = pressed_ == i ? SW_PINK : i == 2 ? SW_LILAC : SW_PANEL;
  uint16_t fg = i == 2 || pressed_ == i ? SW_DEEP : SW_MAIN;
  gfx_->fillCircle(cx, cy, r, fill);
  if (i == 2) {
    if (playback_ == 1) {
      gfx_->fillRoundRect(cx - 11, cy - 13, 8, 26, 2, fg);
      gfx_->fillRoundRect(cx + 3, cy - 13, 8, 26, 2, fg);
    } else gfx_->fillTriangle(cx - 8, cy - 16, cx - 8, cy + 16, cx + 17, cy, fg);
  } else if (i == 0 || i == 1) {
    int sign = i == 0 ? -1 : 1;
    gfx_->fillTriangle(cx + sign*12, cy, cx - sign*5, cy - 12, cx - sign*5, cy + 12, fg);
    gfx_->fillRect(cx + sign*13 - 2, cy - 12, 4, 24, fg);
  } else if (i == 3) {
    text(cx - 11, cy - 4, "SH", 1, fg);
  } else if (i == 4) {
    text(cx - 7, cy - 8, "-", 3, fg);
  } else {
    text(cx - 8, cy - 7, "+", 3, fg);
  }
}
void MusicApp::drawControls() {
  if (!active_) return;
  gfx_->fillRect(0, top_ + 335, 480, 66, SW_BG);
  for (int i = 0; i < 4; ++i) drawButton(i);
}
void MusicApp::drawVolume() {
  if (!active_) return;
  gfx_->fillRect(0, top_ + 401, 480, 31, SW_BG);
  gfx_->fillRoundRect(158, top_ + 407, 164, 7, 3, SW_BAR);
  if (volume_ >= 0) gfx_->fillRoundRect(158, top_ + 407, clampi((int)(volume_ * 164), 1, 164), 7, 3, SW_PURPLE);
  drawButton(4); drawButton(5);
}
int MusicApp::hit(int16_t x, int16_t y) const {
  if (y < top_ || y >= 480) return -1;
  const int centersX[6] = {116, 362, 240, 425, 115, 364};
  const int centersY[6] = {top_+347, top_+347, top_+347, top_+347, top_+403, top_+403};
  const int radius[6] = {35, 35, 44, 23, 26, 26};
  for (int i=0; i<6; ++i) {
    int dx=x-centersX[i], dy=y-centersY[i];
    if (dx*dx+dy*dy <= radius[i]*radius[i]) return i;
  }
  // Header actions are entirely BELOW the OS status area.
  if (y >= top_+12 && y <= top_+45 && x >= 12 && x < 47) return 6;
  if (y >= top_+12 && y <= top_+45 && x >= 188 && x < 279) return 7;
  return -1;
}
void MusicApp::touchDown(int16_t x, int16_t y) {
  if (!active_ || touching_ || y < top_) return;
  touching_ = true;
  selected_ = hit(x,y);
  pressed_ = selected_;
  pressAt_ = millis();
  if (pressed_ >= 0 && pressed_ < 6) drawButton(pressed_);
}
void MusicApp::touchMove(int16_t x, int16_t y) {
  if (!touching_ || !active_) return;
  int target = hit(x,y);
  if (target != selected_ && pressed_ >= 0) { int old=pressed_; pressed_=-1; if(old<6) drawButton(old); }
}
void MusicApp::activate(int i) {
  if (i == 6) { exitRequested_ = true; return; }
  if (i == 7) { setDemo(!demo_); return; }
  const uint8_t cmds[] = {4, 3, 2, 8, 6, 5}; // prev/next/toggle/shuffle/vol-/vol+
  if (i < 0 || i >= 6) return;
  if (demo_) {
    if (i == 2) setPlayback(playback_ == 1 ? 0:1, playback_ == 1 ? 0:1, elapsed());
    if (i == 0 || i == 1) setPlayback(1, 1, 0);
    if (i == 4 || i == 5) setVolume(fminf(1, fmaxf(0, volume_ + (i == 5 ? .08f:-.08f))));
  } else if (link_ == READY && command_) command_(cmds[i], commandContext_);
}
void MusicApp::touchUp(int16_t x, int16_t y) {
  if (!touching_ || !active_) return;
  touching_ = false;
  if (selected_ >= 0 && hit(x,y) == selected_) activate(selected_);
  selected_ = -1;
  // Keep pressed highlight for a short tap's release animation.
}
void MusicApp::tick() {
  if (!active_) return;
  uint32_t now = millis();
  if (!touching_ && pressed_ >= 0 && now - pressAt_ > 135) {
    int old = pressed_; pressed_ = -1; if (old < 6) drawButton(old);
  }
  if (now - lastProgressDraw_ >= 170) { lastProgressDraw_ = now; if (playback_ == 1) drawProgress(); }
  if (now - lastSpinDraw_ >= 125) {
    lastSpinDraw_ = now;
    // A small rotating indicator around the record's centre; never redraw the whole screen.
    int cx=240, cy=top_+147;
    gfx_->fillCircle(cx, cy, 17, SW_PINK);
    float a = (float)(now % 3200) / 3200.0f * 6.2831853f;
    gfx_->fillCircle(cx, cy, 6, SW_MAIN);
    if (playback_ == 1) gfx_->drawLine(cx+(int)(8*cosf(a)), cy+(int)(8*sinf(a)),
                                       cx+(int)(13*cosf(a)),cy+(int)(13*sinf(a)),SW_DEEP);
  }
}
