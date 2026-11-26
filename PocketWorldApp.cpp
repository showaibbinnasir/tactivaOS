#include "PocketWorldApp.h"
#include <math.h>
#include <string.h>
#include <time.h>

namespace {
constexpr int PW_W = 480;
constexpr int PW_H = 480;
constexpr int PW_DOCK_Y = 422;
constexpr uint32_t PW_FRAME_MS = 125; // 8fps cat animation; static scenery
constexpr int CAT_X = 82, CAT_Y = 218, CAT_W = 190, CAT_H = 168;
constexpr uint16_t PW_WHITE = 0xFFFF;
constexpr uint16_t PW_INK = 0x2948;
constexpr uint16_t PW_DIM = 0x8410;
constexpr uint16_t PW_YELLOW = 0xFF27;
constexpr uint16_t PW_SKYBLUE = 0x5DDC;
constexpr uint16_t PW_PURPLE = 0x9D39;
constexpr uint16_t PW_SOIL = 0x82E8;
constexpr uint16_t PW_SOIL_DEEP = 0x51C5;
constexpr uint16_t PW_GRASS = 0x654B;
constexpr uint16_t PW_GRASS_LIGHT = 0x9E6E;
constexpr uint16_t PW_LEAF = 0x3D69;
constexpr uint16_t PW_LEAF_LIGHT = 0x7ED0;
constexpr uint16_t PW_PET = 0xFED5;
constexpr uint16_t PW_PET_SHADOW = 0xDCCC;
constexpr uint16_t PW_PET_CHEEK = 0xF3CC;
constexpr uint16_t PW_PET_EYE = 0x3187;
constexpr uint16_t PW_RAIN = 0xA69F;
constexpr uint16_t PW_PINK = 0xFB55;
constexpr int kBtnX[5] = {12, 105, 198, 291, 384};
constexpr int kBtnW = 84;
const char *const kBtnLabels[] = {"WATER", "FEED", "PLAY", "SKY", "APPS"};

float limitFloat(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
uint32_t pseudo(uint32_t n) {
  n ^= n >> 16; n *= 0x7feb352dUL;
  n ^= n >> 15; n *= 0x846ca68bUL;
  return n ^ (n >> 16);
}
uint64_t currentEpoch() {
  time_t t = time(nullptr);
  return t > 1700000000 ? (uint64_t)t : 0;
}
void drawCloud(Arduino_GFX *g, int x, int y, uint16_t col, int s) {
  g->fillCircle(x - 17*s, y + 3*s, 12*s, col);
  g->fillCircle(x + 1*s, y - 6*s, 17*s, col);
  g->fillCircle(x + 18*s, y + 4*s, 12*s, col);
  g->fillRoundRect(x - 33*s, y, 67*s, 16*s, 7*s, col);
}
} // namespace

uint16_t PocketWorldApp::blend(uint16_t a, uint16_t b, uint8_t t) const {
  uint32_t ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
  uint32_t br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
  uint32_t r = (ar * (255 - t) + br * t) / 255;
  uint32_t g = (ag * (255 - t) + bg * t) / 255;
  uint32_t bl = (ab * (255 - t) + bb * t) / 255;
  return (r << 11) | (g << 5) | bl;
}

void PocketWorldApp::centerText(int x, int y, const char *text, uint8_t scale, uint16_t color) {
  gfx_->setTextSize(scale);
  gfx_->setTextColor(color);
  gfx_->setCursor(x - (int)strlen(text) * 3 * scale, y);
  gfx_->print(text);
}

bool PocketWorldApp::begin(Arduino_GFX *display, int statusBarHeight, uint16_t *framebuffer) {
  if (!display || display->width() != PW_W || display->height() != PW_H) return false;
  int requestedTop = constrain(statusBarHeight, 0, 70);
  if (ready_) return gfx_ == display && top_ == requestedTop;
  gfx_ = display;
  framebuffer_ = framebuffer;
  if (framebuffer_) catBackdrop_ = (uint16_t*)ps_malloc((size_t)CAT_W * CAT_H * sizeof(uint16_t));
  if (!catBackdrop_) Serial.println("[Tactiva World] No cat background cache; using low-FPS redraw fallback.");
  top_ = requestedTop;
  storageReady_ = prefs_.begin("pocketworld", false);
  if (storageReady_) load();
  ready_ = true;
  lastStepAt_ = millis();
  lastSaveAt_ = millis();
  gfx_->setTextWrap(false);
  return true;
}

void PocketWorldApp::load() {
  if (prefs_.getUInt("version", 0) != 1) return;
  petMood_ = limitFloat(prefs_.getFloat("mood", 76), 0, 100);
  petEnergy_ = limitFloat(prefs_.getFloat("energy", 84), 0, 100);
  petFood_ = limitFloat(prefs_.getFloat("food", 77), 0, 100);
  gardenWater_ = limitFloat(prefs_.getFloat("water", 45), 0, 100);
  growth_ = limitFloat(prefs_.getFloat("growth", 0), 0, 100);
  petInteractions_ = prefs_.getUInt("interact", 0);
  savedEpoch_ = prefs_.getULong64("epoch", 0);
  uint64_t now = currentEpoch();
  if (now && savedEpoch_ && now > savedEpoch_) {
    // Offline growth is capped, even after long periods powered off.
    float hours = limitFloat((float)(now - savedEpoch_) / 3600.0f, 0.0f, 24.0f * 7.0f);
    float wateredHours = gardenWater_ / (20.0f / 24.0f);
    float effective = fminf(hours, wateredHours);
    growth_ = limitFloat(growth_ + effective * (100.0f / 72.0f), 0, 100);
    gardenWater_ = limitFloat(gardenWater_ - hours * (20.0f / 24.0f), 0, 100);
    petMood_ = limitFloat(petMood_ - hours * 0.35f, 18, 100);
    petFood_ = limitFloat(petFood_ - hours * 0.42f, 15, 100);
    petEnergy_ = limitFloat(petEnergy_ + hours * 0.25f, 15, 100);
    stateDirty_ = true;
  }
}

bool PocketWorldApp::save() {
  if (!storageReady_) return false;
  bool ok = prefs_.putUInt("version", 1) == sizeof(uint32_t);
  ok &= prefs_.putFloat("mood", petMood_) == sizeof(float);
  ok &= prefs_.putFloat("energy", petEnergy_) == sizeof(float);
  ok &= prefs_.putFloat("food", petFood_) == sizeof(float);
  ok &= prefs_.putFloat("water", gardenWater_) == sizeof(float);
  ok &= prefs_.putFloat("growth", growth_) == sizeof(float);
  ok &= prefs_.putUInt("interact", petInteractions_) == sizeof(uint32_t);
  uint64_t epoch = currentEpoch();
  if (epoch) ok &= prefs_.putULong64("epoch", epoch) == sizeof(uint64_t);
  if (ok) { stateDirty_ = false; lastSaveAt_ = millis(); }
  return ok;
}

void PocketWorldApp::enter() {
  if (!ready_) return;
  active_ = true;
  exitRequested_ = false;
  pointerDown_ = false;
  lastFrameAt_ = 0;
  staticSceneDirty_ = true;
  lastStepAt_ = millis();
  updateDayNight(millis());
  render(millis());
}

void PocketWorldApp::leave() {
  // Do not do several flash writes in the same call stack as a UI transition.
  // Keep the pet state in RAM until a later idle-time save attempt.
  active_ = false;
  pointerDown_ = false;
  pressed_ = -1;
  lastLeaveAt_ = millis();
}

void PocketWorldApp::serviceDeferredSave() {
  if (active_ || !ready_ || !storageReady_ || !stateDirty_) return;
  const uint32_t now = millis();
  if ((uint32_t)(now - lastLeaveAt_) < 4000UL) return;
  if (lastIdleSaveAttemptAt_ != 0 &&
      (uint32_t)(now - lastIdleSaveAttemptAt_) < 30000UL) return;
  lastIdleSaveAttemptAt_ = now;
  if (!save()) Serial.println("[Tactiva World] deferred pet-state save failed");
}

void PocketWorldApp::markChanged() { stateDirty_ = true; staticSceneDirty_ = true; }
void PocketWorldApp::setWeather(Weather w) { if (w != weather_) {weather_ = w;staticSceneDirty_=true;} }
void PocketWorldApp::setWeatherCode(int code) {
  if (code == 0 || code == 1) setWeather(Weather::Clear);
  else if (code == 2 || code == 3 || code == 45 || code == 48) setWeather(Weather::Cloudy);
  else if (code >= 71 && code <= 77) setWeather(Weather::Snow);
  else if (code >= 85 && code <= 86) setWeather(Weather::Snow);
  else if (code >= 95) setWeather(Weather::Storm);
  else if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) setWeather(Weather::Rain);
  else setWeather(Weather::Cloudy);
}
void PocketWorldApp::setMusicPlaying(bool playing) { musicPlaying_ = playing; }
void PocketWorldApp::setClockMinutes(int minutes) { clockOverride_ = (minutes >= 0 && minutes < 1440) ? minutes : -1; }

int PocketWorldApp::clockMinutes(uint32_t now) const {
  if (clockOverride_ >= 0) return clockOverride_;
  uint64_t epoch = currentEpoch();
  if (epoch) {
    time_t stamp = (time_t)epoch;
    struct tm localTime;
    localtime_r(&stamp, &localTime);
    return localTime.tm_hour * 60 + localTime.tm_min;
  }
  // No RTC/NTP yet: clearly labelled accelerated DEMO cycle, not real time.
  return (720 + (int)((now / 1000UL) * 6UL % 1440UL)) % 1440;
}

void PocketWorldApp::updateDayNight(uint32_t now) {
  minutesOfDay_ = clockMinutes(now);
  previewClock_ = clockOverride_ < 0 && currentEpoch() == 0;
  if (skyPreview_ == 1) { day_ = true; daylight_ = 1.0f; return; }
  if (skyPreview_ == 2) { day_ = false; daylight_ = 0.0f; return; }
  float hour = minutesOfDay_ / 60.0f;
  // Smooth dawn 06:00..08:00, dusk 18:00..20:00.
  daylight_ = (hour < 6 || hour > 20) ? 0 :
              (hour < 8 ? (hour - 6) / 2.0f : (hour > 18 ? (20 - hour) / 2.0f : 1));
  daylight_ = limitFloat(daylight_, 0, 1);
  day_ = daylight_ >= 0.4f;
}

void PocketWorldApp::updateLife(uint32_t now) {
  uint32_t delta = now - lastStepAt_;
  if (delta < 1000) return;
  lastStepAt_ = now;
  float secs = fminf((float)delta / 1000.0f, 15);
  // The plant takes around 3 days to reach 100%, and requires water.
  if (gardenWater_ > 0.1f && growth_ < 100) {
    growth_ = limitFloat(growth_ + secs * (100.0f / (72.0f * 3600.0f)), 0, 100);
    stateDirty_ = true;
  }
  gardenWater_ = limitFloat(gardenWater_ - secs * (20.0f / 86400.0f), 0, 100);
  petFood_ = limitFloat(petFood_ - secs * (12.0f / 86400.0f), 0, 100);
  petMood_ = limitFloat(petMood_ - secs * (7.0f / 86400.0f), 0, 100);
  if (!day_) petEnergy_ = limitFloat(petEnergy_ + secs * (30.0f / 86400.0f), 0, 100);
  else petEnergy_ = limitFloat(petEnergy_ - secs * (16.0f / 86400.0f), 0, 100);
}

bool PocketWorldApp::tick() {
  if (!active_) return false;
  uint32_t now = millis();
  updateDayNight(now);
  updateLife(now);
  bool painted=false;
  // The sky, landscape, clouds, plant and dock are never animated per frame.
  // Repaint the full scenery only on user changes and infrequent time updates.
  if (staticSceneDirty_ || (uint32_t)(now-lastFullSceneAt_)>=60000UL ||
      (statusText_ && (int32_t)(now-statusUntil_)>=0)) {
    if (statusText_ && (int32_t)(now-statusUntil_)>=0) statusText_ = nullptr;
    render(now);
    lastFrameAt_ = now;
    lastFramePartial_ = false;
    painted=true;
  } else if ((uint32_t)(now-lastFrameAt_)>= (catBackdrop_ ? PW_FRAME_MS : 500u)) {
    lastFrameAt_ = now;
    if (catBackdrop_ && framebuffer_) {
      restoreCatBackdrop();
      renderPet(now);
      lastFramePartial_ = true;
    } else {
      render(now); // PSRAM allocation failed: slow but visible fallback.
      lastFramePartial_ = false;
    }
    painted=true;
  }
  // NVS writes are limited; explicit actions and app exit are also saved.
  if (stateDirty_ && (uint32_t)(now - lastSaveAt_) > 120000UL) save();
  return painted;
}

void PocketWorldApp::redraw() {
  if (active_) render(millis());
}

void PocketWorldApp::touchCancel() {
  pointerDown_=false;
  pressedTouch_=-1;
  pressed_=-1;
}

void PocketWorldApp::renderSky(uint32_t /*now*/) {
  uint16_t nightTop = 0x10A7, nightBottom = 0x3A10;
  uint16_t dayTop = 0x5E3D, dayBottom = 0xB75D;
  uint8_t light = (uint8_t)(daylight_ * 255);
  uint16_t topSky = blend(nightTop, dayTop, light);
  uint16_t bottomSky = blend(nightBottom, dayBottom, light);
  const int bottom = PW_DOCK_Y;
  for (int y = top_; y < bottom; y += 12) {
    uint8_t shade = (uint8_t)(((long)(y - top_) * 255L) / (bottom - top_));
    gfx_->fillRect(0, y, PW_W, min(12, bottom - y), blend(topSky, bottomSky, shade));
  }
  // Distant background hills and star field.
  if (daylight_ < 0.75f) {
    uint16_t starColor = blend(0xC638, PW_WHITE, (uint8_t)((1.0f - daylight_) * 255));
    for (int i = 0; i < 23; ++i) {
      int x = 13 + (int)(pseudo(i * 97 + 1) % 450);
      int y = top_ + 64 + (int)(pseudo(i * 131 + 4) % 182);
      int twinkle = ((i * 7) % 5) == 0 ? 2 : 1;
      gfx_->fillCircle(x, y, twinkle, starColor);
    }
  }
  int sunY = 139; // frozen backdrop; only the cat animates
  if (day_) {
    gfx_->fillCircle(392, sunY, 41, blend(PW_SKYBLUE, PW_YELLOW, 50));
    gfx_->fillCircle(392, sunY, 28, PW_YELLOW);
    gfx_->fillCircle(383, sunY - 9, 8, 0xFFB6);
  } else {
    gfx_->fillCircle(392, sunY, 31, 0xEEDF);
    gfx_->fillCircle(405, sunY - 13, 27, blend(nightTop, nightBottom, 42));
  }
  int drift = 0; // stationary clouds
  drawCloud(gfx_, -65 + drift, top_ + 112, day_ ? 0xEFFF : 0x7397, 1);
  drawCloud(gfx_, 515 - (drift * 2 / 3), top_ + 174, day_ ? 0xD73C : 0x6336, 1);
  // Layered soft distant hills.
  uint16_t farCol = day_ ? 0x8DB5 : 0x322C;
  gfx_->fillCircle(40, 424, 124, farCol);
  gfx_->fillCircle(410, 427, 145, farCol);
  gfx_->fillRect(0, 397, PW_W, 25, farCol);
}

void PocketWorldApp::renderLandscape(uint32_t now) {
  // Floating island underside and meadow. All primitives lie below top_.
  gfx_->fillTriangle(95, 355, 385, 355, 239, 414, PW_SOIL_DEEP);
  gfx_->fillTriangle(129, 366, 349, 366, 240, 410, PW_SOIL);
  gfx_->fillTriangle(174, 370, 300, 370, 241, 404, 0xA3A9);
  gfx_->fillRoundRect(72, 335, 338, 50, 25, PW_SOIL);
  gfx_->fillRoundRect(76, 328, 328, 43, 22, PW_GRASS);
  gfx_->fillRoundRect(83, 327, 314, 17, 8, PW_GRASS_LIGHT);
  for (int i = 0; i < 10; ++i) {
    int gx = 95 + i * 31;
    gfx_->drawLine(gx, 330, gx - 3, 323 - (i % 3) * 2, PW_GRASS_LIGHT);
    gfx_->drawLine(gx, 330, gx + 3, 325 - (i % 2) * 3, PW_GRASS_LIGHT);
  }
  for (int i = 0; i < 6; ++i) {
    int x = 135 + i * 42;
    int y = 381 + (i % 3) * 5;
    gfx_->fillCircle(x, y, 2 + i % 2, 0xCC0C);
  }
  // Tiny mushrooms and pebbles add a sense of scale.
  gfx_->fillRoundRect(101, 320, 5, 13, 2, PW_WHITE);
  gfx_->fillCircle(103, 318, 9, PW_PINK);
  gfx_->fillCircle(103, 315, 2, PW_WHITE);
  gfx_->fillCircle(389, 340, 5, PW_WHITE);
  gfx_->fillCircle(397, 342, 3, 0xBDF7);
  if (musicPlaying_) {
    int bx = 235 + (int)(12 * sinf(now * 0.002f));
    int by = 260 - (int)((now / 40) % 60);
    gfx_->fillCircle(bx, by, 5, PW_WHITE);
    gfx_->drawLine(bx + 4, by, bx + 4, by - 14, PW_WHITE);
    gfx_->drawLine(bx + 4, by - 14, bx + 12, by - 17, PW_WHITE);
  }
}

void PocketWorldApp::renderTree(uint32_t /*now*/) {
  int stage = (int)(growth_ / 20.0f);
  if (stage > 5) stage = 5;
  int x = 338, ground = 334;
  if (stage == 0) {
    gfx_->fillCircle(x, ground - 1, 5, 0xA368);
    gfx_->drawLine(x, ground - 1, x + 4, ground - 5, 0xC4AB);
    return;
  }
  int h = 13 + stage * 12;
  gfx_->drawLine(x, ground, x, ground - h, 0x72C5);
  gfx_->drawLine(x + 1, ground, x + 1, ground - h, 0xA3A7);
  gfx_->fillCircle(x - 8 - stage, ground - h / 2, 4 + stage * 2, PW_LEAF);
  gfx_->fillCircle(x + 8 + stage, ground - h / 2 + 4, 4 + stage * 2, PW_LEAF_LIGHT);
  if (stage >= 3) {
    int sway = 0; // stationary leaves
    gfx_->fillCircle(x - 13 + sway, ground - h + 10, 10 + stage * 3, PW_LEAF);
    gfx_->fillCircle(x + 12 + sway, ground - h + 10, 11 + stage * 3, PW_LEAF_LIGHT);
    gfx_->fillCircle(x + sway, ground - h, 14 + stage * 3, PW_LEAF);
    gfx_->fillCircle(x - 5 + sway, ground - h - 5, 8 + stage * 2, PW_LEAF_LIGHT);
    if (stage >= 4) {
      gfx_->fillCircle(x - 10 + sway, ground - h + 7, 4, PW_PINK);
      gfx_->fillCircle(x + 15 + sway, ground - h + 2, 4, PW_PINK);
      gfx_->fillCircle(x + sway, ground - h - 8, 3, PW_YELLOW);
    }
  }
}

void PocketWorldApp::renderPet(uint32_t now) {
  // Animated orange cat: independent tail swish, blink, ear twitch, bouncing
  // paws and an occasional friendly wave. Only this small patch is refreshed.
  const float t=now*0.001f;
  const int x=173 + (int)(4*sinf(t*0.7f));
  const int bob=(int)(3*sinf(t*(musicPlaying_?7.0f:2.7f)));
  const int y=306+bob;
  const int tailSwish=(int)(10*sinf(t*2.4f));
  const uint16_t fur=0xFD08, lightFur=0xFE12, darkFur=0xBC04;
  const uint16_t eye=0x1A07, nose=0xFA8C;
  // Tail curves behind the left of the body; tip slowly swings.
  gfx_->drawLine(x-26,y+23,x-45,y+25,darkFur);
  gfx_->drawLine(x-27,y+22,x-46,y+23,darkFur);
  gfx_->fillCircle(x-45,y+22,8,darkFur);
  gfx_->drawLine(x-45,y+22,x-54+tailSwish,y-8,darkFur);
  gfx_->drawLine(x-46,y+22,x-55+tailSwish,y-8,darkFur);
  gfx_->fillCircle(x-55+tailSwish,y-8,7,fur);
  // Tiny feet and rounded seated body.
  gfx_->fillRoundRect(x-30,y+26,23,15,7,darkFur);
  gfx_->fillRoundRect(x+7,y+26,23,15,7,darkFur);
  gfx_->fillRoundRect(x-31,y-18,62,55,26,fur);
  gfx_->fillCircle(x,y+13,17,lightFur);
  // Pointed cat ears, ear twitch independent from head bob.
  const int twitch=(int)(3*sinf(t*2.1f));
  gfx_->fillTriangle(x-30,y-25,x-28,y-65+twitch,x-5,y-47,fur);
  gfx_->fillTriangle(x+6,y-47,x+29,y-65-twitch,x+30,y-25,fur);
  gfx_->fillTriangle(x-24,y-42,x-25,y-58+twitch,x-12,y-46,nose);
  gfx_->fillTriangle(x+13,y-46,x+25,y-58-twitch,x+24,y-42,nose);
  // Head and three short tabby stripes.
  gfx_->fillRoundRect(x-35,y-51,70,67,28,fur);
  gfx_->drawLine(x-10,y-46,x-7,y-37,darkFur);
  gfx_->drawLine(x,y-48,x,y-37,darkFur);
  gfx_->drawLine(x+10,y-46,x+7,y-37,darkFur);
  bool blink=((now/130)%47==0)||(!day_ && ((now/180)%17==0));
  if(blink) {
    gfx_->drawFastHLine(x-24,y-20,15,eye);
    gfx_->drawFastHLine(x+9,y-20,15,eye);
  } else {
    gfx_->fillCircle(x-16,y-21,5,eye);
    gfx_->fillCircle(x+16,y-21,5,eye);
    gfx_->fillCircle(x-17,y-23,2,PW_WHITE);
    gfx_->fillCircle(x+15,y-23,2,PW_WHITE);
  }
  gfx_->fillTriangle(x-5,y-6,x+5,y-6,x,y-1,nose);
  gfx_->drawLine(x,y,x-6,y+4,eye);
  gfx_->drawLine(x,y,x+6,y+4,eye);
  // Whiskers.
  gfx_->drawLine(x-8,y-4,x-29,y-11,eye);
  gfx_->drawLine(x-8,y+1,x-31,y+2,eye);
  gfx_->drawLine(x+8,y-4,x+29,y-11,eye);
  gfx_->drawLine(x+8,y+1,x+31,y+2,eye);
  gfx_->fillCircle(x-22,y-1,5,0xFBCF);
  gfx_->fillCircle(x+22,y-1,5,0xFBCF);
  // The cat waves while playing; otherwise paws gently move with breathing.
  const bool wave=musicPlaying_ || ((now/4000)%5==1);
  const int pawLift=wave?(int)(9+7*sinf(t*8.0f)):(int)(2*sinf(t*2.0f));
  gfx_->fillRoundRect(x-30,y+11-pawLift,16,20,8,lightFur);
  gfx_->fillRoundRect(x+14,y+11,16,20,8,lightFur);
  gfx_->fillCircle(x-22,y+19-pawLift,2,nose);
  gfx_->fillCircle(x+22,y+19,2,nose);
}

void PocketWorldApp::renderWeather(uint32_t now) {
  if (weather_ == Weather::Clear || weather_ == Weather::Cloudy) return;
  bool snow = weather_ == Weather::Snow;
  int count = weather_ == Weather::Storm ? 42 : (snow ? 26 : 32);
  for (int i = 0; i < count; ++i) {
    uint32_t h = pseudo((uint32_t)i * 2347 + 113);
    int x = (int)((h + now / (snow ? 90 : 24)) % 480);
    int y = top_ + 55 + (int)(((h >> 10) + now / (snow ? 45 : 13)) % (PW_DOCK_Y - top_ - 65));
    if (snow) {
      gfx_->fillCircle(x, y, (i & 3) == 0 ? 3 : 2, PW_WHITE);
    } else {
      gfx_->drawLine(x, y, x - 3, y + 9, PW_RAIN);
    }
  }
  if (weather_ == Weather::Storm && (now / 1850) % 9 == 0) {
    gfx_->drawLine(278, 177, 261, 211, PW_YELLOW);
    gfx_->drawLine(261, 211, 276, 211, PW_YELLOW);
    gfx_->drawLine(276, 211, 256, 249, PW_YELLOW);
  }
}

void PocketWorldApp::renderParticles(uint32_t now) {
  uint32_t age = now - burstAt_;
  if (age > 560) return;
  int d = (int)(age / 20);
  uint16_t col = burstColor_;
  for (int i = 0; i < 8; ++i) {
    float angle = i * 6.2831853f / 8;
    int x = burstX_ + (int)(cosf(angle) * d);
    int y = burstY_ + (int)(sinf(angle) * d);
    if (x > 2 && x < PW_W - 2 && y >= top_ + 2 && y < PW_DOCK_Y - 2)
      gfx_->fillCircle(x, y, age > 340 ? 2 : 4, col);
  }
}

void PocketWorldApp::renderHeader() {
  uint16_t primary = day_ ? PW_INK : PW_WHITE;
  uint16_t secondary = day_ ? 0x528A : 0xC65A;
  gfx_->fillRoundRect(14, top_ + 8, 257, 49, 17, day_ ? 0xEFFF : 0x294B);
  gfx_->setTextColor(primary);
  gfx_->setTextSize(2);
  gfx_->setCursor(28, top_ + 18);
  gfx_->print("Hello from Tactiva");
  gfx_->setTextSize(1);
  gfx_->setTextColor(secondary);
  gfx_->setCursor(29, top_ + 42);
  gfx_->print("Tactiva World  /  cat companion");

  const char *sky = day_ ? "DAY" : "NIGHT";
  const char *weatherName = weather_ == Weather::Clear ? "CLEAR" :
    weather_ == Weather::Cloudy ? "CLOUDY" : weather_ == Weather::Rain ? "RAIN" :
    weather_ == Weather::Snow ? "SNOW" : "STORM";
  gfx_->fillRoundRect(282, top_ + 8, 182, 49, 16, day_ ? 0xEFFF : 0x294B);
  gfx_->setTextColor(primary);
  gfx_->setTextSize(1);
  gfx_->setCursor(296, top_ + 17);
  gfx_->print(sky); gfx_->print("  "); gfx_->print(weatherName);
  gfx_->setCursor(296, top_ + 36);
  if (skyPreview_) gfx_->print("SKY PREVIEW");
  else if (previewClock_) gfx_->print("DEMO CLOCK");
  else {
    int hour = minutesOfDay_ / 60, minute = minutesOfDay_ % 60;
    char stamp[24]; snprintf(stamp, sizeof(stamp), "%02d:%02d", hour, minute);
    gfx_->print(stamp);
  }
  // Compact status bands above scenery rather than obscuring the pet.
  int panelY = top_ + 68;
  gfx_->fillRoundRect(14, panelY, 146, 31, 14, day_ ? 0xEFFF : 0x294B);
  gfx_->fillRoundRect(167, panelY, 146, 31, 14, day_ ? 0xEFFF : 0x294B);
  gfx_->fillRoundRect(320, panelY, 144, 31, 14, day_ ? 0xEFFF : 0x294B);
  gfx_->setTextSize(1);
  gfx_->setTextColor(primary);
  gfx_->setCursor(25, panelY + 12); gfx_->printf("PET %d%%", (int)petMood_);
  gfx_->setCursor(178, panelY + 12); gfx_->printf("PLANT %d%%", (int)growth_);
  gfx_->setCursor(331, panelY + 12); gfx_->printf("WATER %d%%", (int)gardenWater_);
  if (statusText_ && (int32_t)(millis() - statusUntil_) < 0) {
    gfx_->fillRoundRect(140, 205, 200, 28, 14, day_ ? PW_WHITE : 0x296B);
    centerText(240, 213, statusText_, 1, day_ ? PW_INK : PW_WHITE);
  }
}

void PocketWorldApp::renderDock(uint32_t now) {
  gfx_->fillRect(0, PW_DOCK_Y, 480, PW_H - PW_DOCK_Y, day_ ? 0xE73D : 0x292B);
  for (int i = 0; i < 5; ++i) {
    bool activePress = pressed_ == i && (uint32_t)(now - pressedAt_) < 160;
    int y = activePress ? 432 : 429;
    int height = activePress ? 33 : 39;
    uint16_t fill = i == 4 ? 0xF36D : (activePress ? 0xDEDE : (day_ ? PW_WHITE : 0x424E));
    gfx_->fillRoundRect(kBtnX[i], y, kBtnW, height, 14, fill);
    centerText(kBtnX[i] + kBtnW / 2, y + 13, kBtnLabels[i], 1,
               i == 4 ? PW_WHITE : PW_INK);
  }
}

void PocketWorldApp::captureCatBackdrop() {
  if(!catBackdrop_ || !framebuffer_)return;
  for(int row=0;row<CAT_H;row++)
    memcpy(catBackdrop_+(size_t)row*CAT_W,
           framebuffer_+(size_t)(CAT_Y+row)*PW_W+CAT_X,
           CAT_W*sizeof(uint16_t));
}
void PocketWorldApp::restoreCatBackdrop() {
  if(!catBackdrop_ || !framebuffer_)return;
  for(int row=0;row<CAT_H;row++)
    memcpy(framebuffer_+(size_t)(CAT_Y+row)*PW_W+CAT_X,
           catBackdrop_+(size_t)row*CAT_W,
           CAT_W*sizeof(uint16_t));
}

void PocketWorldApp::render(uint32_t now) {
  if (!active_) return;
  renderSky(now);
  renderLandscape(now);
  renderTree(0);
  renderWeather(0); // static weather representation; no moving rain/snow
  // Particle animation disabled to save cycles.
  renderHeader();
  renderDock(0);
  captureCatBackdrop();
  renderPet(now);
  staticSceneDirty_ = false;
  lastFullSceneAt_ = now;
  lastFramePartial_ = false;
}

void PocketWorldApp::addBurst(int16_t x, int16_t y, uint16_t color) {
  burstX_ = constrain(x, 8, 472);
  burstY_ = constrain(y, top_ + 10, PW_DOCK_Y - 10);
  burstAt_ = millis();
  burstColor_ = color;
}

void PocketWorldApp::waterPlant() {
  gardenWater_ = limitFloat(gardenWater_ + 26, 0, 100);
  petMood_ = limitFloat(petMood_ + 1, 0, 100);
  statusText_ = "Garden watered!"; statusUntil_ = millis() + 900;
  addBurst(338, 293, PW_SKYBLUE); markChanged();
}
void PocketWorldApp::feedPet() {
  petFood_ = limitFloat(petFood_ + 30, 0, 100);
  petMood_ = limitFloat(petMood_ + 7, 0, 100);
  statusText_ = "Yummy!"; statusUntil_ = millis() + 900;
  addBurst(172, 280, PW_PINK); markChanged();
}
void PocketWorldApp::playWithPet() {
  petEnergy_ = limitFloat(petEnergy_ - 8, 0, 100);
  petMood_ = limitFloat(petMood_ + 15, 0, 100);
  statusText_ = "Play time!"; statusUntil_ = millis() + 900;
  addBurst(173, 274, PW_YELLOW); markChanged();
}
void PocketWorldApp::patPet() {
  petMood_ = limitFloat(petMood_ + 5, 0, 100);
  ++petInteractions_;
  statusText_ = "Pet loves you!"; statusUntil_ = millis() + 900;
  addBurst(170, 270, PW_PINK); markChanged();
}
void PocketWorldApp::boostGrowthForDemo() {
  growth_ = limitFloat(growth_ + 22.0f, 0, 100);
  statusText_ = "DEMO: quick growth"; statusUntil_ = millis() + 1300;
  addBurst(338, 269, PW_LEAF_LIGHT); markChanged();
}
void PocketWorldApp::cycleSkyPreview() {
  skyPreview_ = (skyPreview_ + 1) % 3;
  statusText_ = skyPreview_ == 0 ? "Live sky" : (skyPreview_ == 1 ? "Day preview" : "Night preview");
  statusUntil_ = millis() + 850;
  staticSceneDirty_ = true;
}

int PocketWorldApp::hitButton(int16_t x, int16_t y) const {
  if (y < 425 || y >= 477) return -1;
  for (int i = 0; i < 5; ++i) {
    if (x >= kBtnX[i] && x < kBtnX[i] + kBtnW) return i;
  }
  return -1;
}
void PocketWorldApp::pressButton(int button) {
  switch (button) {
    case 0: waterPlant(); break;
    case 1: feedPet(); break;
    case 2: playWithPet(); break;
    case 3: cycleSkyPreview(); break;
    case 4: exitRequested_ = true; statusText_ = "Opening apps"; statusUntil_ = millis() + 900; break;
  }
}
void PocketWorldApp::touchDown(int16_t x, int16_t y) {
  if (!active_ || pointerDown_ || y < top_) return;
  pointerDown_ = true;
  downX_ = x; downY_ = y;
  pressedTouch_ = hitButton(x, y);
  pressed_ = pressedTouch_;
  pressedAt_ = millis();
}
void PocketWorldApp::touchMove(int16_t x, int16_t y) {
  if (!active_ || !pointerDown_) return;
  if (pressedTouch_ >= 0 && hitButton(x, y) != pressedTouch_) pressed_ = -1;
}
void PocketWorldApp::touchUp(int16_t x, int16_t y) {
  if (!active_ || !pointerDown_) return;
  pointerDown_ = false;
  int button = hitButton(x, y);
  if (pressedTouch_ >= 0) {
    if (button == pressedTouch_) pressButton(button);
    pressedTouch_ = -1;
    return;
  }
  if (abs(x - downX_) > 30 || abs(y - downY_) > 30 || y < top_) return;
  if (x >= 116 && x <= 224 && y >= 239 && y <= 351) patPet();
  else if (x >= 288 && x <= 385 && y >= 225 && y <= 365) waterPlant();
  else if (y < PW_DOCK_Y) {
    addBurst(x, y, PW_YELLOW);
    statusText_ = "A little magic!"; statusUntil_ = millis() + 750;
    staticSceneDirty_ = true;
  }
}
