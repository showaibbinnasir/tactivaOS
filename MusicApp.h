#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>

// UI-only: never initializes display, touch or BLE. Physical coordinates (480x480).
class MusicApp {
 public:
  enum LinkState : uint8_t { WAITING, PAIRING, SEARCHING, READY, UNAVAILABLE };
  using CommandHandler = void (*)(uint8_t command, void* ctx);

  bool begin(Arduino_GFX* display, int statusBarHeight = 40);
  void enter();
  void leave();
  void tick();
  void touchDown(int16_t x, int16_t y);
  void touchMove(int16_t x, int16_t y);
  void touchUp(int16_t x, int16_t y);
  void setCommandHandler(CommandHandler fn, void* ctx = nullptr);
  void setLink(LinkState link);
  void setPlayer(const char* name);
  void setTitle(const char* text);
  void setArtist(const char* text);
  void setAlbum(const char* text);
  void setDuration(float seconds);
  void setPlayback(int state, float rate, float elapsedSec); // 0 paused, 1 playing
  void setVolume(float fraction); // 0..1
  void setDemo(bool enabled);
  bool wantsExit() const { return exitRequested_; }
  void clearExit() { exitRequested_ = false; }
  bool isActive() const { return active_; }
  bool isDemo() const { return demo_; }
  bool isPlaying() const { return playback_ == 1; } // State only; no BLE ownership

 private:
  Arduino_GFX* gfx_ = nullptr;
  int top_ = 40;
  bool active_ = false, initialized_ = false, demo_ = false, exitRequested_ = false;
  LinkState link_ = WAITING;
  char player_[44] = "iPhone", title_[100] = "Nothing playing";
  char artist_[90] = "Open Spotify on iPhone", album_[90] = "";
  float duration_ = 0, anchorElapsed_ = 0, rate_ = 0, volume_ = -1;
  int playback_ = 0;
  uint32_t anchorMs_ = 0, lastProgressDraw_ = 0, lastSpinDraw_ = 0;
  bool touching_ = false;
  int selected_ = -1, pressed_ = -1;
  uint32_t pressAt_ = 0;
  CommandHandler command_ = nullptr;
  void* commandContext_ = nullptr;

  void text(int x, int y, const char* content, int scale, uint16_t color);
  void centered(int cx, int y, const char* content, int scale, uint16_t color, int maxChars);
  void drawModeButton();
  void drawBase();
  void drawArtwork();
  void drawMetadata();
  void drawStatus();
  void drawControls();
  void drawButton(int index);
  void drawProgress();
  void drawVolume();
  int hit(int16_t x, int16_t y) const;
  float elapsed() const;
  void activate(int index);
};
