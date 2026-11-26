#pragma once

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Preferences.h>

// Pocket World application UI. No display initialization or touch driver included.
// All drawing is clipped logically to y >= statusBarHeight (40 by default).
class PocketWorldApp {
public:
  enum class Weather : uint8_t { Clear, Cloudy, Rain, Snow, Storm };

  bool begin(Arduino_GFX *display, int statusBarHeight = 40, uint16_t *framebuffer = nullptr);
  void enter();
  void leave();
  void serviceDeferredSave(); // flash persistence only after idle World -> Apps transition
  bool tick(); // true when a full scene or small cat patch was updated
  bool lastFramePartial() const { return lastFramePartial_; }
  int catTop() const { return 218; }
  int catHeight() const { return 168; }
  void redraw(); // rebuild frame after an OS drawer/app transition
  void touchCancel(); // abandon a captured finger without an action

  // Forward *calibrated, physical-screen coordinates* from your existing OS.
  void touchDown(int16_t x, int16_t y);
  void touchMove(int16_t x, int16_t y);
  void touchUp(int16_t x, int16_t y);

  // Optional OS integrations: weather from SKYCAST; music state from SoundWave.
  void setWeatherCode(int wmoCode);
  void setWeather(Weather weather);
  void setMusicPlaying(bool playing);
  void setClockMinutes(int minutesSinceMidnight); // [0,1439], -1 restores RTC/NTP

  // Optional programmatic interactions (also useful for standalone Serial testing).
  void waterPlant();
  void feedPet();
  void playWithPet();
  void patPet();
  void boostGrowthForDemo(); // explicitly labelled demonstration shortcut
  void cycleSkyPreview();   // AUTO -> DAY -> NIGHT -> AUTO
  bool save();
  bool exitRequested() const { return exitRequested_; }
  void clearExitRequest() { exitRequested_ = false; }

private:
  void updateLife(uint32_t now);
  void updateDayNight(uint32_t now);
  void render(uint32_t now);
  void captureCatBackdrop();
  void restoreCatBackdrop();
  void renderSky(uint32_t now);
  void renderLandscape(uint32_t now);
  void renderTree(uint32_t now);
  void renderPet(uint32_t now);
  void renderWeather(uint32_t now);
  void renderParticles(uint32_t now);
  void renderHeader();
  void renderDock(uint32_t now);
  void addBurst(int16_t x, int16_t y, uint16_t color);
  void load();
  int hitButton(int16_t x, int16_t y) const;
  void pressButton(int button);
  void markChanged();
  uint16_t blend(uint16_t a, uint16_t b, uint8_t amount) const;
  void centerText(int x, int y, const char *text, uint8_t scale, uint16_t color);
  int clockMinutes(uint32_t now) const;

  Arduino_GFX *gfx_ = nullptr;
  uint16_t *framebuffer_ = nullptr; // supplied OS framebuffer; not owned
  uint16_t *catBackdrop_ = nullptr; // ~64 KiB PSRAM; no second full framebuffer
  bool lastFramePartial_ = false;
  bool staticSceneDirty_ = true;
  uint32_t lastFullSceneAt_ = 0;
  Preferences prefs_;
  bool ready_ = false, active_ = false, storageReady_ = false;
  bool exitRequested_ = false, pointerDown_ = false;
  bool musicPlaying_ = false, stateDirty_ = false;
  int top_ = 40;
  int pressed_ = -1;
  int pressedTouch_ = -1;
  int16_t downX_ = 0, downY_ = 0;
  uint32_t pressedAt_ = 0, lastFrameAt_ = 0, lastStepAt_ = 0, lastSaveAt_ = 0;
  uint32_t lastLeaveAt_ = 0, lastIdleSaveAttemptAt_ = 0;
  uint32_t burstAt_ = 0;
  int16_t burstX_ = 240, burstY_ = 290;
  uint16_t burstColor_ = 0;
  uint32_t statusUntil_ = 0;
  const char *statusText_ = nullptr;

  Weather weather_ = Weather::Clear;
  int clockOverride_ = -1;
  uint8_t skyPreview_ = 0; // 0=automatic, 1=day, 2=night
  int minutesOfDay_ = 720;
  bool day_ = true;
  float daylight_ = 1.0f;
  bool previewClock_ = true;

  float petMood_ = 76.0f;
  float petEnergy_ = 84.0f;
  float petFood_ = 77.0f;
  float gardenWater_ = 45.0f;
  float growth_ = 0.0f; // 0..100, growth takes days in real time
  uint32_t petInteractions_ = 0;
  uint64_t savedEpoch_ = 0;
};
