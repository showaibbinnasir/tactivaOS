
// Tactiva OS 480 v2.2.2 -- NimBLE-Arduino 2.5.2 Phone Finder RSSI compilation fix.
// Nine apps and legacy system functions retained. Touch Study is RAM-only.
// Preserves the proven v1.2 GT911 reader and top-edge drawer gestures.
// Based on your WORKING Pixel Hopper PLUS and RainbowWatch_480_Smooth code.
// Board: Waveshare ESP32-S3-Touch-LCD-4B, ST7701 RGB, GT911 I2C.
// Target: Arduino-ESP32 3.2.0, Arduino_GFX 1.6.0; NimBLE-Arduino 2.x; PSRAM enabled.
// The display is RGB565, not alpha composited. Panels are rendered off-screen.
// Desktop tests passed; full ESP32-S3 cross-build and on-device validation pending.

#include <Arduino.h>
#include "Arduino_GFX_Library.h"
#include <Wire.h>
#include <math.h>
#include <string.h>
#include <Preferences.h>
#include <WiFi.h>
#include <time.h>
#include <sys/time.h>
#include <NimBLEDevice.h> // NimBLE-Arduino 2.x, replaces ESP32 BLE library
#include "emoji_assets.h"
#include "CalculatorApp.h"
#include "RainbowTouch.h" // Tactiva Sense: keep legacy NVS namespace for migration
#include "TouchStudyApp.h" // 50 raw GT911 samples in RAM; USB export; no flash writes
#include "PhoneFinderApp.h" // Proximity indicator: shared BLE link RSSI, not GPS
#include "InkPadApp.h"  // Reusable RGB565 finger-painting module; NO standalone serial driver
#include "MusicApp.h"
#include "PocketWorldApp.h"
#include <esp_system.h> // reset-reason telemetry for intermittent World -> Apps failures
#include "NokiaKeypadCore.h"
#include "LastWiFiCore.h" // one small versioned NVS blob for the last successful Wi-Fi network
#include "AMSConnector.h"
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h> // Install ArduinoJson v7 from Library Manager
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>
#include "pin_config.h"

// ===== USER SETTINGS =====
// Wi-Fi is selected on the device; no SSID/password is hardcoded.
// UK time: automatic GMT/BST changes. Change to match your time zone.
const char *TIME_ZONE = "GMT0BST,M3.5.0/1,M10.5.0/2";
// A free GPIO for an OPTIONAL piezo buzzer; -1 disables clock ticking.
#define BUZZER_PIN -1
#define ACTIVE_BUZZER 0
#define FRAME_INTERVAL_MS 25

// Screen routing. Add future apps here and in enterApp/render handlers.
enum AppId : uint8_t { APP_HOME = 0, APP_CLOCK = 1, APP_GAME = 2, APP_WEATHER = 3, APP_PHONE = 4, APP_CALC = 5, APP_INK = 6, APP_MUSIC = 7, APP_STUDY = 8, APP_FINDER = 9 };
AppId activeApp = APP_HOME;
CalculatorApp calculator; // Shared OS GT911 touch; no Serial Monitor input needed.
InkPadApp inkpad;        // Actual finger strokes from the same touch packets as the OS.
static bool inkReady = false; // Allocate PSRAM when first launched, not at boot.
static bool inkInitTried = false;
MusicApp music;       // UI only; uses RainbowOS touch + display
PocketWorldApp pocketWorld; // Living HOME theme: reuses system canvas and GT911
AMSConnector ams;    // Shares the OS iPhone BLE connection with ANCS
TouchStudyApp touchStudy; // 50-trial research recorder; does not own a touch driver
PhoneFinderApp phoneFinder; // BLE RSSI visualizer; no second radio/GT911 instance
static bool musicReady = false;
// The game must not react to touches while the system drawer is visible.
bool systemInputCaptured = false;


// Pixel Hopper PLUS - Waveshare ESP32-S3-Touch-LCD-4B, 480x480.
// Built around the exact display init that worked in 01_HelloWorld.
// ESP32 by Espressif 3.2.0; GFX Library for Arduino 1.6.0.

Arduino_XCA9554SWSPI *expander = new Arduino_XCA9554SWSPI(7, 0, 2, 1, &Wire, 0x20);
Arduino_ESP32RGBPanel *rgbpanel = new Arduino_ESP32RGBPanel(
    17, 3, 46, 9,
    10, 11, 12, 13, 14,
    21, 8, 18, 45, 38, 39,
    40, 41, 42, 2, 1,
    1, 10, 8, 50,
    1, 10, 8, 20);
Arduino_RGB_Display *lcd = new Arduino_RGB_Display(
    480, 480, rgbpanel, 0, true,
    expander, GFX_NOT_DEFINED,
    st7701_type1_init_operations, sizeof(st7701_type1_init_operations));

// Only redraw the moving playfield. The bottom 90-pixel touch bar is kept on
// the LCD itself and updated *only* when a button changes state.
const int W = 480, H = 480, PLAY_H = 390, FLOOR_Y = 385;
Arduino_Canvas *gfx = new Arduino_Canvas(W, PLAY_H, lcd);

const uint16_t SKY = 0x867D, GROUND = 0x6B44, DIRT = 0xA145;
const uint16_t REDC = 0xF800, BLUEC = 0x001F, YELLOWC = 0xFFE0;
const uint16_t WHITEC = 0xFFFF, BLACKC = 0x0000, GREENC = 0x07E0;
const uint16_t BROWNC = 0x9A60, BAR_BG = 0x18C3, BTN_BG = 0x4208;

// GT911 can report five fingers at a time. These are already correct for your
// working PixelHopper_SMOOTH version; don't change unless orientation differs.
const bool TOUCH_SWAP_XY = false;
const bool TOUCH_MIRROR_X = false;
const bool TOUCH_MIRROR_Y = false;
const uint16_t GT_STATUS = 0x814E;
const uint16_t GT_FIRST_POINT = 0x814F;
uint8_t touchAddress = 0;

// The GT911 reports up to five independent contact IDs. Each finger is
// associated with a button independently, so RIGHT + JUMP + FIRE is possible.
// Pressing JUMP while moving is also supported by the upward-swipe shortcut.
bool inputLeft = false, inputRight = false, inputJump = false, inputFire = false;
bool inputAny = false, inputPlay = false, inputRetry = false, inputHome = false;
bool previousJump = false, swipeJump = false;
uint32_t lastTouchPacketMs = 0;
static uint16_t lastHardwareTouchMask = 0;
static uint32_t lastTouchProbeMs = 0;
uint16_t trackedMask = 0;
int16_t startY[16] = {0};
bool usedSwipe[16] = {false};
uint8_t fingerAction[16] = {0}; // 1=left, 2=right, 3=fire, 4=jump
// OS layer reads this same GT911 packet. No second reader / I2C race.
bool rawDown[16] = {false};
int16_t rawX[16] = {0}, rawY[16] = {0};

const int PLAY_X = 126, PLAY_Y = 246, PLAY_W = 228, PLAY_HBTN = 70;
const int RETRY_X = 87, RETRY_Y = 270, RETRY_W = 145, RETRY_H = 55;
const int HOME_X = 250, HOME_Y = 270, HOME_W = 145, HOME_H = 55;

bool insideRect(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

bool gtWrite(uint16_t reg, uint8_t value) {
  if (!touchAddress) return false;
  Wire.beginTransmission(touchAddress);
  Wire.write(reg >> 8);
  Wire.write(reg & 0xFF);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool gtRead(uint16_t reg, uint8_t *buf, size_t len) {
  if (!touchAddress) return false;
  Wire.beginTransmission(touchAddress);
  Wire.write(reg >> 8);
  Wire.write(reg & 0xFF);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)touchAddress, (int)len) != (int)len) return false;
  for (size_t i = 0; i < len; ++i) buf[i] = Wire.read();
  return true;
}

uint8_t buttonAt(int x, int y) {
  if (y < 390 || y >= 480) return 0;
  if (x < 105) return 1;
  if (x < 208) return 2;
  if (x < 329) return 3;
  return 4;
}

void releaseAllTouches() {
  inputLeft = inputRight = inputJump = inputFire = false;
  inputAny = inputPlay = inputRetry = inputHome = false;
  trackedMask = 0;
  lastHardwareTouchMask = 0;
  for (int i = 0; i < 16; ++i) rawDown[i] = false;
}

void pollTouch() {
  swipeJump = false;
  if (!touchAddress) {
    // If GT911 was still booting when setup scanned I2C, try again.
    if (millis() - lastTouchProbeMs >= 2000) {
      lastTouchProbeMs = millis();
      for (uint8_t a : {(uint8_t)0x5D, (uint8_t)0x14}) {
        Wire.beginTransmission(a);
        if (Wire.endTransmission() == 0) {
          touchAddress = a;
          Serial.printf("[GT911] Reconnected at 0x%02X\n", touchAddress);
          break;
        }
      }
    }
    releaseAllTouches();
    return;
  }
  uint8_t status = 0;
  if (!gtRead(GT_STATUS, &status, 1)) return;
  if (!(status & 0x80)) {
    // Keep a recent GT911 packet while the next scan is pending.
    if (millis() - lastTouchPacketMs > 65) releaseAllTouches();
    return;
  }

  bool l = false, r = false, f = false, j = false;
  bool play = false, retry = false, home = false;
  uint16_t seen = 0;
  const uint8_t count = status & 0x0F;
  if (count > 0 && count <= 5) {
    uint8_t points[40];
    if (gtRead(GT_FIRST_POINT, points, count * 8)) {
      for (uint8_t i = 0; i < count; ++i) {
        const uint8_t *p = &points[i * 8];
        const uint8_t id = p[0] & 0x0F;
        int x = (int)p[1] | ((int)p[2] << 8);
        int y = (int)p[3] | ((int)p[4] << 8);
        if (TOUCH_SWAP_XY) { int t = x; x = y; y = t; }
        if (TOUCH_MIRROR_X) x = 479 - x;
        if (TOUCH_MIRROR_Y) y = 479 - y;
        if (x < 0 || x >= W || y < 0 || y >= H) continue;
        const uint16_t bit = (uint16_t)1 << id;
        seen |= bit;
        rawX[id] = x; rawY[id] = y;
        play |= insideRect(x, y, PLAY_X, PLAY_Y, PLAY_W, PLAY_HBTN);
        retry |= insideRect(x, y, RETRY_X, RETRY_Y, RETRY_W, RETRY_H);
        home |= insideRect(x, y, HOME_X, HOME_Y, HOME_W, HOME_H);
        uint8_t action = buttonAt(x, y);
        if (!(trackedMask & bit)) {
          fingerAction[id] = action;
          startY[id] = y;
          usedSwipe[id] = false;
        } else {
          if (action != 0) fingerAction[id] = action;
          if (fingerAction[id] == 1 || fingerAction[id] == 2) {
            if (!usedSwipe[id] && startY[id] - y >= 28) {
              swipeJump = true;
              usedSwipe[id] = true;
            }
            if (y >= startY[id] - 8) {
              startY[id] = y;
              usedSwipe[id] = false;
            }
          }
        }
        if (fingerAction[id] == 1) l = true;
        if (fingerAction[id] == 2) r = true;
        if (fingerAction[id] == 3) f = true;
        if (fingerAction[id] == 4) j = true;
      }
    }
  }
  gtWrite(GT_STATUS, 0);  // Acknowledge ready flag so next report arrives.
  // Debug on physical touch edges, not every frame: monitor at 115200 baud.
  uint16_t newlyPressed = seen & ~lastHardwareTouchMask;
  if (newlyPressed) {
    for (int id=0; id<16; ++id) if (newlyPressed & (1u << id))
      Serial.printf("[GT911] DOWN id=%d x=%d y=%d\n", id, rawX[id], rawY[id]);
  }
  lastHardwareTouchMask = seen;
  trackedMask = seen;
  for (int i = 0; i < 16; ++i) rawDown[i] = (seen & (1u << i)) != 0;
  if (systemInputCaptured || activeApp != APP_GAME) l = r = f = j = false;
  if (systemInputCaptured || activeApp != APP_GAME) play = retry = home = false;
  inputLeft = l; inputRight = r; inputFire = f; inputJump = j;
  inputAny = (seen != 0);
  inputPlay = play; inputRetry = retry; inputHome = home;
  lastTouchPacketMs = millis();
}

// ---------------------------- Physics ----------------------------
// All speeds are pixels/second. Physics runs at a fixed 60 Hz and does not
// become slower when rendering a frame takes longer.
const float PHYSICS_DT = 1.0f / 60.0f;
const float MAX_RUN = 244.0f;
const float GROUND_ACCEL = 2050.0f;
const float AIR_ACCEL = 1200.0f;
const float GROUND_BRAKE = 2300.0f;
const float AIR_BRAKE = 500.0f;
const float GRAVITY = 1240.0f;
const float JUMP_SPEED = -500.0f; // About 13% higher jump than FAST.
const float MAX_FALL = 690.0f;
const float COYOTE_SECONDS = 0.11f;  // Jump just after walking off a ledge.
const float JUMP_BUFFER_SECONDS = 0.13f; // Early jump triggers on landing.

const int WORLD_W = 1500, PW = 28, PH = 34;
struct Rect { int x, y, w, h; };
Rect platforms[] = {{190,315,110,16},{370,265,100,16},{550,325,120,16},
                    {760,275,110,16},{950,320,115,16},{1160,260,115,16}};
const int PLATFORM_COUNT = sizeof(platforms) / sizeof(platforms[0]);
struct Coin { int x, y; bool taken; };
Coin coins[] = {{230,278,false},{405,228,false},{600,288,false},
                {800,238,false},{1000,283,false},{1210,223,false},
                {330,350,false},{715,350,false},{1100,350,false}};
const int COIN_COUNT = sizeof(coins) / sizeof(coins[0]);
struct Enemy { float x; int base, range, dir; bool alive; };
Enemy enemies[] = {{490,490,65,1,true},{885,885,65,-1,true},{1310,1310,75,1,true}};
const int ENEMY_COUNT = sizeof(enemies) / sizeof(enemies[0]);

float px = 30, py = FLOOR_Y - PH, vx = 0, vy = 0, cameraX = 0;
float coyoteTime = 0, jumpBufferTime = 0, invulnerableTime = 0;
enum GameState { STATE_HOME, STATE_PLAYING, STATE_WIN, STATE_LOSE };
GameState state = STATE_HOME;
bool grounded = true;
Preferences highScoreStore;
uint32_t highScore = 0;
bool newRecordThisRun = false;
int facing = 1;
const int MAX_BULLETS = 8;
struct Bullet { float x, y, vx, ttl; bool active; };
Bullet bullets[MAX_BULLETS] = {};
float shootCooldown = 0.0f;

// Fireworks and hit sparks are lightweight screen-space particles.
const int MAX_PARTICLES = 60;
struct Particle { float x, y, vx, vy, life, maxLife; uint16_t color; bool active; };
Particle particles[MAX_PARTICLES] = {};
float finishTimer = 0.0f, burstTimer = 0.0f;
bool sceneDirty = true;
int score = 0, lives = 3;

float approach(float current, float target, float step) {
  if (current < target) return fminf(current + step, target);
  if (current > target) return fmaxf(current - step, target);
  return target;
}

bool overlap(float ax, float ay, float aw, float ah,
             float bx, float by, float bw, float bh) {
  return ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
}

void clearBullets() {
  for (int i = 0; i < MAX_BULLETS; ++i) bullets[i].active = false;
}

void clearParticles() {
  for (int i = 0; i < MAX_PARTICLES; ++i) particles[i].active = false;
}

void emitBurst(float x, float y, bool celebration, int amount) {
  static const uint16_t winColors[] = {YELLOWC, WHITEC, GREENC, 0xF81F, 0x07FF, REDC};
  static const uint16_t loseColors[] = {REDC, 0xFA20, 0xFBC0, 0xFD20, 0x8410};
  for (int n = 0; n < amount; ++n) {
    int slot = -1;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
      if (!particles[i].active) { slot = i; break; }
    }
    if (slot < 0) break;
    Particle &p = particles[slot];
    const float a = random(0, 6284) * 0.001f;
    const float speed = celebration ? random(55, 210) : random(25, 135);
    p.x = x; p.y = y;
    p.vx = cosf(a) * speed;
    p.vy = sinf(a) * speed - (celebration ? 30.0f : 0.0f);
    p.maxLife = (celebration ? random(75, 155) : random(45, 100)) * 0.01f;
    p.life = p.maxLife;
    p.color = celebration ? winColors[random(0, 6)] : loseColors[random(0, 5)];
    p.active = true;
  }
}

void updateParticles(float dt) {
  for (int i = 0; i < MAX_PARTICLES; ++i) {
    Particle &p = particles[i];
    if (!p.active) continue;
    p.life -= dt;
    if (p.life <= 0) { p.active = false; continue; }
    p.x += p.vx * dt;
    p.y += p.vy * dt;
    p.vy += (p.color == REDC ? 200.0f : 145.0f) * dt;
    p.vx *= 0.993f;
  }
}

void startGame() {
  state = STATE_PLAYING;
  px = 30; py = FLOOR_Y - PH; vx = vy = 0; cameraX = 0;
  grounded = true;
  coyoteTime = COYOTE_SECONDS;
  jumpBufferTime = invulnerableTime = shootCooldown = 0;
  previousJump = inputJump;
  score = 0; lives = 3; facing = 1; newRecordThisRun = false;
  clearBullets(); clearParticles();
  for (int i = 0; i < COIN_COUNT; ++i) coins[i].taken = false;
  for (int i = 0; i < ENEMY_COUNT; ++i) {
    enemies[i].alive = true;
    enemies[i].x = enemies[i].base;
    enemies[i].dir = (i & 1) ? -1 : 1;
  }
  sceneDirty = true;
}

void goHome() {
  state = STATE_HOME;
  clearBullets(); clearParticles();
  sceneDirty = true;
}

void finishRun(bool victory) {
  if (state != STATE_PLAYING) return;
  if (victory) score += 100;  // Finish-line bonus.
  newRecordThisRun = (score > (int)highScore);
  if (newRecordThisRun) {
    highScore = score;
    // Flash is written once at the end of a record-breaking run, not per frame.
    highScoreStore.putUInt("best", highScore);
  }
  state = victory ? STATE_WIN : STATE_LOSE;
  finishTimer = burstTimer = 0;
  clearBullets(); clearParticles();
  emitBurst(240, 100, victory, victory ? 45 : 36);
  sceneDirty = true;
}

void loseLife() {
  if (state != STATE_PLAYING || invulnerableTime > 0) return;
  --lives;
  if (lives <= 0) { finishRun(false); return; }
  px = 30; py = FLOOR_Y - PH; vx = vy = 0;
  grounded = true; coyoteTime = COYOTE_SECONDS;
  jumpBufferTime = 0; invulnerableTime = 1.1f;
  clearBullets();
}

void shoot() {
  if (state != STATE_PLAYING || shootCooldown > 0) return;
  for (int i = 0; i < MAX_BULLETS; ++i) {
    Bullet &b = bullets[i];
    if (b.active) continue;
    b.active = true;
    b.x = facing > 0 ? px + PW - 2 : px - 11;
    b.y = py + 17;
    b.vx = facing * 505.0f;
    b.ttl = 1.10f;
    shootCooldown = 0.24f; // Hold FIRE to shoot repeatedly.
    break;
  }
}

void stepFinishEffects(float dt) {
  updateParticles(dt);
  finishTimer += dt;
  burstTimer += dt;
  if (state == STATE_WIN && finishTimer < 8.0f && burstTimer >= 0.85f) {
    burstTimer -= 0.85f;
    emitBurst(random(70, 410), random(65, 200), true, 36);
  } else if (state == STATE_LOSE && finishTimer < 3.0f && burstTimer >= 1.05f) {
    burstTimer -= 1.05f;
    emitBurst(random(120, 370), random(95, 220), false, 24);
  }
}

void stepPhysics(float dt) {
  if (state != STATE_PLAYING) return;

  if (shootCooldown > 0) shootCooldown = fmaxf(0, shootCooldown - dt);
  if (inputFire && shootCooldown <= 0) shoot();
  updateParticles(dt);

  if (invulnerableTime > 0) invulnerableTime -= dt;
  if (jumpBufferTime > 0) jumpBufferTime = fmaxf(0, jumpBufferTime - dt);
  if (grounded) coyoteTime = COYOTE_SECONDS;
  else coyoteTime = fmaxf(0, coyoteTime - dt);

  float direction = (inputRight ? 1.0f : 0.0f) - (inputLeft ? 1.0f : 0.0f);
  if (direction > 0) facing = 1;
  else if (direction < 0) facing = -1;
  const float acceleration = grounded ? GROUND_ACCEL : AIR_ACCEL;
  const float braking = grounded ? GROUND_BRAKE : AIR_BRAKE;
  vx = approach(vx, direction * MAX_RUN, (direction != 0 ? acceleration : braking) * dt);

  if (jumpBufferTime > 0 && coyoteTime > 0) {
    vy = JUMP_SPEED;
    grounded = false;
    coyoteTime = 0;
    jumpBufferTime = 0;
  }

  px += vx * dt;
  if (px < 0) { px = 0; vx = 0; }
  if (px > WORLD_W - PW) { px = WORLD_W - PW; vx = 0; }

  float oldBottom = py + PH;
  float oldTop = py;
  vy = fminf(MAX_FALL, vy + GRAVITY * dt);
  py += vy * dt;
  grounded = false;

  // Solid ceiling collisions, one-way platform landings, solid ground.
  if (vy < 0) {
    for (int i = 0; i < PLATFORM_COUNT; ++i) {
      const Rect &p = platforms[i];
      if (px + PW > p.x + 2 && px < p.x + p.w - 2 &&
          oldTop >= p.y + p.h - 1 && py <= p.y + p.h) {
        py = p.y + p.h;
        vy = 0;
        break;
      }
    }
  }
  if (vy >= 0) {
    float landingY = FLOOR_Y;
    for (int i = 0; i < PLATFORM_COUNT; ++i) {
      const Rect &p = platforms[i];
      if (oldBottom <= p.y + 3 && py + PH >= p.y &&
          px + PW > p.x + 3 && px < p.x + p.w - 3 &&
          p.y < landingY) {
        landingY = p.y;
      }
    }
    if (py + PH >= landingY) {
      py = landingY - PH;
      vy = 0;
      grounded = true;
      coyoteTime = COYOTE_SECONDS;
    }
  }

  // If jump was pressed a fraction before landing, jump on contact.
  if (grounded && jumpBufferTime > 0) {
    vy = JUMP_SPEED;
    grounded = false;
    coyoteTime = jumpBufferTime = 0;
  }

  for (int i = 0; i < COIN_COUNT; ++i) {
    Coin &c = coins[i];
    if (!c.taken && overlap(px, py, PW, PH, c.x - 9, c.y - 9, 18, 18)) {
      c.taken = true;
      score += 10;
    }
  }

  for (int i = 0; i < ENEMY_COUNT; ++i) {
    Enemy &e = enemies[i];
    if (!e.alive) continue;
    e.x += e.dir * 76.0f * dt;
    if (e.x > e.base + e.range) { e.x = e.base + e.range; e.dir = -1; }
    if (e.x < e.base - e.range) { e.x = e.base - e.range; e.dir = 1; }
    if (overlap(px, py, PW, PH, e.x, FLOOR_Y - 25, 28, 25)) {
      if (vy > 0 && oldBottom <= FLOOR_Y - 17) {
        e.alive = false;
        emitBurst(e.x - cameraX + 14, FLOOR_Y - 12, true, 12);
        vy = -305.0f;
        score += 25;
      } else {
        loseLife();
        break;
      }
    }
  }

  // Advance bullets using actual elapsed physics time, not frame count.
  // Bullets collide with enemies and solid platforms.
  for (int i = 0; i < MAX_BULLETS; ++i) {
    Bullet &b = bullets[i];
    if (!b.active) continue;
    b.x += b.vx * dt;
    b.ttl -= dt;
    if (b.ttl <= 0 || b.x < 0 || b.x >= WORLD_W) { b.active = false; continue; }
    bool blocked = false;
    for (int p = 0; p < PLATFORM_COUNT; ++p) {
      const Rect &a = platforms[p];
      if (overlap(b.x, b.y - 3, 11, 6, a.x, a.y, a.w, a.h)) {
        blocked = true;
        break;
      }
    }
    if (blocked) { b.active = false; continue; }
    for (int e = 0; e < ENEMY_COUNT; ++e) {
      Enemy &enemy = enemies[e];
      if (!enemy.alive) continue;
      if (overlap(b.x, b.y - 3, 11, 6, enemy.x, FLOOR_Y - 25, 28, 25)) {
        enemy.alive = false;
        b.active = false;
        score += 35;
        emitBurst(enemy.x - cameraX + 14, FLOOR_Y - 12, true, 14);
        break;
      }
    }
  }

  if (px + PW >= WORLD_W - 55) {
    finishRun(true);
    return;
  }

  // Camera smoothly follows the player while staying inside the map.
  float targetCamera = px - 160.0f;
  targetCamera = fmaxf(0, fminf((float)(WORLD_W - W), targetCamera));
  cameraX = approach(cameraX, targetCamera, fmaxf(140.0f, fabsf(targetCamera - cameraX) * 9.0f) * dt);
}

// ---------------------------- Graphics ----------------------------
// lcd = actual RGB framebuffer; gfx = offscreen 480x390 game playfield.
void drawWorld() {
  gfx->fillScreen(SKY);
  int cam = (int)cameraX;
  // Small parallax clouds, culled when outside the view.
  for (int i = 0; i < 8; ++i) {
    int x = i * 238 + 48 - (int)(cameraX * 0.35f);
    if (x < -90 || x > W + 50) continue;
    gfx->fillRoundRect(x, 70, 74, 23, 10, WHITEC);
    gfx->fillRoundRect(x + 17, 59, 36, 22, 10, WHITEC);
  }
  // Low-cost background hills instead of full 80-pixel filled circles.
  for (int i = 0; i < 9; ++i) {
    int x = i * 190 - (int)(cameraX * 0.55f);
    if (x < -180 || x > W) continue;
    gfx->fillTriangle(x, FLOOR_Y, x + 84, 307, x + 170, FLOOR_Y, 0x5E6B);
  }
  gfx->fillRect(0, FLOOR_Y, W, PLAY_H - FLOOR_Y, GREENC);

  for (int i = 0; i < PLATFORM_COUNT; ++i) {
    Rect p = platforms[i];
    int sx = p.x - cam;
    if (sx + p.w < 0 || sx >= W) continue;
    gfx->fillRect(sx, p.y, p.w, p.h, BROWNC);
    gfx->fillRect(sx, p.y, p.w, 5, GREENC);
    gfx->drawRect(sx, p.y, p.w, p.h, BLACKC);
  }
  for (int i = 0; i < COIN_COUNT; ++i) {
    Coin &c = coins[i];
    if (c.taken) continue;
    int sx = c.x - cam;
    if (sx < -12 || sx > W + 12) continue;
    gfx->fillCircle(sx, c.y, 9, YELLOWC);
    gfx->drawCircle(sx, c.y, 9, BROWNC);
    gfx->drawFastVLine(sx - 2, c.y - 4, 8, WHITEC);
  }
  for (int i = 0; i < ENEMY_COUNT; ++i) {
    Enemy &e = enemies[i];
    if (!e.alive) continue;
    int sx = (int)e.x - cam;
    if (sx < -30 || sx > W + 30) continue;
    gfx->fillRoundRect(sx, FLOOR_Y - 25, 28, 25, 6, 0xB104);
    gfx->fillRect(sx + 6, FLOOR_Y - 16, 6, 6, WHITEC);
    gfx->fillRect(sx + 17, FLOOR_Y - 16, 6, 6, WHITEC);
    gfx->fillRect(sx + 9, FLOOR_Y - 14, 2, 3, BLACKC);
    gfx->fillRect(sx + 20, FLOOR_Y - 14, 2, 3, BLACKC);
  }
  int flagX = WORLD_W - 55 - cam;
  if (flagX > -50 && flagX < W + 50) {
    gfx->drawFastVLine(flagX, FLOOR_Y - 105, 105, BLACKC);
    gfx->fillTriangle(flagX, FLOOR_Y - 105,
                      flagX + 47, FLOOR_Y - 87,
                      flagX, FLOOR_Y - 70, GREENC);
  }

  for (int i = 0; i < MAX_BULLETS; ++i) {
    const Bullet &b = bullets[i];
    if (!b.active) continue;
    int sx = (int)(b.x - cameraX);
    if (sx < -15 || sx > W + 15) continue;
    gfx->fillRoundRect(sx, (int)b.y - 4, 12, 8, 3, 0xFD20);
    gfx->fillRect(sx + (b.vx > 0 ? 3 : 0), (int)b.y - 2, 7, 4, YELLOWC);
  }

  // Brief translucent-style invulnerability effect by flashing the sprite.
  if (invulnerableTime <= 0 || ((int)(invulnerableTime * 12) % 2 == 0)) {
    int sx = (int)px - cam, sy = (int)py;
    gfx->fillRect(sx + 5, sy + 1, 19, 8, REDC);
    gfx->fillRect(sx + 1, sy + 8, 26, 5, REDC);
    gfx->fillRect(sx + 6, sy + 13, 17, 10, 0xFD20);
    gfx->fillRect(sx + 3, sy + 23, 22, 8, BLUEC);
    gfx->fillRect(sx + 4, sy + 30, 9, 4, BLACKC);
    gfx->fillRect(sx + 16, sy + 30, 9, 4, BLACKC);
    gfx->fillRect(sx + 18, sy + 15, 3, 4, BLACKC);
  }
  gfx->fillRoundRect(7, 7, 466, 38, 7, BLACKC);
  gfx->setTextColor(WHITEC);
  gfx->setTextSize(2);
  gfx->setCursor(14, 19);
  gfx->print("S "); gfx->print(score);
  gfx->setCursor(143, 19);
  gfx->print("BEST "); gfx->print(highScore);
  gfx->setCursor(329, 19);
  gfx->print("HP "); gfx->print(lives);
  if (score > (int)highScore) {
    gfx->fillRoundRect(348, 50, 124, 22, 4, YELLOWC);
    gfx->setTextColor(BLACKC);
    gfx->setTextSize(1);
    gfx->setCursor(362, 57);
    gfx->print("NEW RECORD!");
  }
}

void drawParticles() {
  for (int i = 0; i < MAX_PARTICLES; ++i) {
    const Particle &p = particles[i];
    if (!p.active || p.x < 2 || p.x > W - 3 || p.y < 3 || p.y >= PLAY_H - 3) continue;
    int size = p.life > p.maxLife * 0.42f ? 3 : 2;
    gfx->fillRect((int)p.x - size / 2, (int)p.y - size / 2, size, size, p.color);
  }
}

void drawControlButton(uint8_t id, bool held) {
  int x, w;
  const int y = 406, h = 66;
  if (id == 1) { x = 10; w = 91; }
  else if (id == 2) { x = 112; w = 91; }
  else if (id == 3) { x = 214; w = 110; }
  else { x = 335; w = 135; }
  lcd->fillRoundRect(x, y, w, h, 12, held ? YELLOWC : BTN_BG);
  lcd->drawRoundRect(x, y, w, h, 12, held ? WHITEC : 0x8410);
  lcd->setTextColor(held ? BLACKC : WHITEC);
  lcd->setTextSize(id < 3 ? 3 : 2);
  if (id == 1) { lcd->setCursor(43, y + 18); lcd->print("<"); }
  if (id == 2) { lcd->setCursor(144, y + 18); lcd->print(">"); }
  if (id == 3) { lcd->setCursor(244, y + 25); lcd->print("FIRE"); }
  if (id == 4) { lcd->setCursor(378, y + 25); lcd->print("JUMP"); }
}

void drawControls(bool force = false) {
  static GameState lastState = STATE_LOSE;
  static bool lastLeft = false, lastRight = false, lastFire = false, lastJump = false;
  const bool changedState = force || lastState != state;
  if (changedState) {
    lcd->fillRect(0, PLAY_H, W, H - PLAY_H, BAR_BG);
    lcd->drawFastHLine(0, PLAY_H, W, WHITEC);
  }
  if (state == STATE_PLAYING) {
    if (changedState || lastLeft != inputLeft) drawControlButton(1, inputLeft);
    if (changedState || lastRight != inputRight) drawControlButton(2, inputRight);
    if (changedState || lastFire != inputFire) drawControlButton(3, inputFire);
    if (changedState || lastJump != inputJump) drawControlButton(4, inputJump);
  } else if (changedState) {
    lcd->setTextColor(WHITEC);
    lcd->setTextSize(2);
    lcd->setCursor(64, 422);
    lcd->print(state == STATE_HOME ? "READY FOR ADVENTURE?" : "TAP A BUTTON ABOVE");
  }
  lastLeft = inputLeft; lastRight = inputRight;
  lastFire = inputFire; lastJump = inputJump; lastState = state;
}

void drawHome() {
  gfx->fillScreen(SKY);
  gfx->fillCircle(394, 77, 42, YELLOWC);
  gfx->fillTriangle(-20, 385, 116, 304, 262, 385, 0x5E6B);
  gfx->fillTriangle(220, 385, 365, 284, 520, 385, 0x5E6B);
  gfx->fillRect(0, 368, W, 22, GREENC);
  gfx->fillRoundRect(45, 34, 390, 318, 18, BLACKC);
  gfx->drawRoundRect(45, 34, 390, 318, 18, YELLOWC);
  gfx->setTextColor(YELLOWC);
  gfx->setTextSize(3);
  gfx->setCursor(131, 75);
  gfx->print("PIXEL HOPPER");
  gfx->setTextColor(WHITEC);
  gfx->setTextSize(2);
  gfx->setCursor(174, 144);
  gfx->print("HIGH SCORE");
  gfx->setTextColor(YELLOWC);
  gfx->setTextSize(3);
  char digits[20];
  snprintf(digits, sizeof(digits), "%lu", (unsigned long)highScore);
  int dx = (W - (int)strlen(digits) * 18) / 2;
  gfx->setCursor(dx, 177);
  gfx->print(digits);
  gfx->fillRoundRect(PLAY_X, PLAY_Y, PLAY_W, PLAY_HBTN, 14, GREENC);
  gfx->drawRoundRect(PLAY_X, PLAY_Y, PLAY_W, PLAY_HBTN, 14, WHITEC);
  gfx->setTextColor(BLACKC);
  gfx->setTextSize(3);
  gfx->setCursor(202, 269);
  gfx->print("PLAY");
  gfx->setTextColor(WHITEC);
  gfx->setTextSize(1);
  gfx->setCursor(149, 330);
  gfx->print("RUN  JUMP  FIRE  WIN!");
}

void drawEndOverlay() {
  gfx->fillRoundRect(45, 91, 390, 251, 14, BLACKC);
  gfx->drawRoundRect(45, 91, 390, 251, 14, state == STATE_WIN ? YELLOWC : REDC);
  gfx->setTextColor(state == STATE_WIN ? YELLOWC : REDC);
  gfx->setTextSize(state == STATE_WIN ? 2 : 3);
  gfx->setCursor(state == STATE_WIN ? 150 : 155, 116);
  gfx->print(state == STATE_WIN ? "LEVEL COMPLETE!" : "GAME OVER");
  gfx->setTextColor(WHITEC);
  gfx->setTextSize(2);
  gfx->setCursor(139, 171);
  gfx->print("SCORE "); gfx->print(score);
  gfx->setCursor(139, 201);
  gfx->print("BEST  "); gfx->print(highScore);
  if (newRecordThisRun) {
    gfx->setTextColor(YELLOWC);
    gfx->setTextSize(1);
    gfx->setCursor(190, 238);
    gfx->print("NEW HIGH SCORE!");
  }
  gfx->fillRoundRect(RETRY_X, RETRY_Y, RETRY_W, RETRY_H, 10, GREENC);
  gfx->fillRoundRect(HOME_X, HOME_Y, HOME_W, HOME_H, 10, BLUEC);
  gfx->setTextSize(2);
  gfx->setTextColor(BLACKC);
  gfx->setCursor(126, 288);
  gfx->print("RETRY");
  gfx->setTextColor(WHITEC);
  gfx->setCursor(295, 288);
  gfx->print("HOME");
}

void presentScene() {
  // Same fast RGB565 memcpy from the working FAST version.
  uint16_t *front = lcd->getFramebuffer();
  uint16_t *back = gfx->getFramebuffer();
  if (front && back) {
    memcpy(front, back, (size_t)W * PLAY_H * sizeof(uint16_t));
    lcd->flush(true);
  } else {
    gfx->flush();
  }
}

void renderScene() {
  if (state == STATE_HOME) {
    drawHome();
  } else {
    drawWorld();
    drawParticles();
    if (state == STATE_WIN || state == STATE_LOSE) drawEndOverlay();
  }
  presentScene();
  sceneDirty = false;
}

// ===== App 1: smoothly rendered rainbow analog clock =====
namespace Watch {
// =================== WATCH DESIGN ===================
static const int W = 480;
static const int H = 480;
static const int CX = 240;
static const int CY = 240;
static const size_t FRAME_BYTES = (size_t)W * H * sizeof(uint16_t);
static const float TAU = 6.2831853071795864769f;

// Both drawing buffers live in PSRAM. The panel's DMA reads gfx's own framebuffer;
// the off-screen canvas is never scanned by the display.
static Arduino_Canvas *canvas = nullptr;
static Arduino_GFX *face = nullptr;  // painting target: off-screen canvas
static uint16_t *staticDial = nullptr;
static uint16_t *patchBuffer = nullptr;
static constexpr int PATCH_ROWS = 32; // ~30 KiB temporary patch (480 * 32 * 2)
static uint32_t lastFrame = 0;

struct Rect { int x, y, w, h; };
struct Angles { float hour, minute, second; };
static Angles prevAngles = {0, 0, 0};
static bool previousFrameValid = false;
static time_t lastDigitalEpoch = (time_t)-1;
static int lastDateYear = -1;
static int lastDateDay = -1;

// The digits and date occupy fixed regions on the face.
static const Rect DIGITAL_RECT = {164, 154, 152, 35};
static const Rect DATE_RECT = {199, 272, 82, 82};
static int lastTickSecond = -1;

#if BUZZER_PIN >= 0
static bool buzzerReady = false;
static bool buzzPlaying = false;
static uint32_t buzzStopAt = 0;
static const uint8_t BUZZER_CHANNEL = 0; // used only with ESP32 core 2.x
#endif

static inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)((r & 0xF8) << 8) | (uint16_t)((g & 0xFC) << 3) | (b >> 3);
}

static uint16_t hsv(uint16_t hue, uint8_t saturation = 255, uint8_t value = 255) {
  float h = (hue % 360) / 60.0f;
  int sector = (int)h;
  float fraction = h - sector;
  float v = value;
  float p = v * (255 - saturation) / 255.0f;
  float q = v * (1.0f - (saturation / 255.0f) * fraction);
  float t = v * (1.0f - (saturation / 255.0f) * (1.0f - fraction));
  float r, g, b;
  switch (sector) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
  }
  return rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

// 12 o'clock is magenta, 3 is golden, 6 is teal, 9 is blue.
static uint16_t dialColor(float hour, uint8_t saturation = 200, uint8_t value = 250) {
  float normalized = fmodf(hour, 12.0f);
  if (normalized < 0) normalized += 12.0f;
  return hsv((uint16_t)(315.0f + 30.0f * normalized), saturation, value);
}

static inline int roundToInt(float x) { return (int)lroundf(x); }

static void dialPoint(float angle, float radius, int &x, int &y) {
  x = roundToInt(CX + sinf(angle) * radius);
  y = roundToInt(CY - cosf(angle) * radius);
}

static void centredText(const char *text, int centreX, int topY,
                        uint8_t fontSize, uint16_t colour) {
  // The built-in Arduino_GFX font is 6x8 per character, including spacing.
  int textWidth = (int)strlen(text) * 6 * fontSize;
  face->setTextWrap(false);
  face->setTextSize(fontSize);
  face->setTextColor(colour);
  face->setCursor(centreX - textWidth / 2, topY);
  face->print(text);
}

static void tickMark(int index) {
  const bool major = (index % 5 == 0);
  float angle = TAU * index / 60.0f;
  float inner = major ? 202.0f : 213.0f;
  float outer = 222.0f;
  uint16_t colour = dialColor(index / 5.0f,
                              major ? 195 : 215,
                              major ? 255 : 150);
  int x1, y1, x2, y2;
  dialPoint(angle, inner, x1, y1);
  dialPoint(angle, outer, x2, y2);
  face->drawLine(x1, y1, x2, y2, colour);
  if (major) {
    // Add width along the tangent for the prominent hour marks.
    float tx = cosf(angle);
    float ty = sinf(angle);
    for (int d = -1; d <= 1; d += 2) {
      face->drawLine(x1 + roundToInt(tx * d), y1 + roundToInt(ty * d),
                    x2 + roundToInt(tx * d), y2 + roundToInt(ty * d), colour);
    }
  }
}

static void drawStaticDial() {
  face->fillScreen(rgb(0, 0, 3));
  face->drawRoundRect(7, 7, 466, 466, 43, rgb(38, 43, 58));
  face->drawRoundRect(11, 11, 458, 458, 40, rgb(16, 19, 31));

  // The rainbow minute and hour divisions.
  for (int i = 0; i < 60; ++i) tickMark(i);

  // Some large numerals/markers from the reference photo.
  centredText("XI", 167, 67, 5, dialColor(11));
  centredText("I", 335, 76, 5, dialColor(1));
  centredText("X", 101, 156, 5, dialColor(10));
  centredText("II", 386, 153, 4, dialColor(2));
  centredText("8", 104, 315, 5, dialColor(8));
  centredText("7", 161, 382, 4, dialColor(7));
  centredText("4", 377, 311, 5, dialColor(4));
  centredText("5", 326, 384, 4, dialColor(5));

  // Bright, rounded horizontal dashes at 9, 3, and 6.
  face->fillRoundRect(58, 237, 35, 9, 4, dialColor(9, 215, 255));
  face->fillRoundRect(385, 237, 35, 9, 4, dialColor(3, 110, 250));
  face->fillRoundRect(221, 405, 38, 9, 4, dialColor(6, 160, 255));

  // Pink pointer and dot at 12 o'clock.
  uint16_t pink = rgb(255, 51, 144);
  face->fillCircle(CX, 45, 5, pink);
  face->fillTriangle(CX - 18, 91, CX + 18, 91, CX, 128, pink);
  face->drawLine(CX - 18, 91, CX, 128, rgb(255, 110, 180));
  face->drawLine(CX + 18, 91, CX, 128, rgb(255, 110, 180));
}

// Draws a wide hand with a luminous coloured border and dark interior.
static void solidHand(float angle, int length, int tail, float halfWidth,
                      uint16_t colour) {
  float dx = sinf(angle), dy = -cosf(angle);
  float px = -dy, py = dx; // perpendicular to hand direction
  float ax = CX - dx * tail, ay = CY - dy * tail;
  float bx = CX + dx * length, by = CY + dy * length;
  int x0 = roundToInt(ax + px * halfWidth), y0 = roundToInt(ay + py * halfWidth);
  int x1 = roundToInt(ax - px * halfWidth), y1 = roundToInt(ay - py * halfWidth);
  int x2 = roundToInt(bx - px * halfWidth), y2 = roundToInt(by - py * halfWidth);
  int x3 = roundToInt(bx + px * halfWidth), y3 = roundToInt(by + py * halfWidth);
  face->fillTriangle(x0, y0, x1, y1, x2, y2, colour);
  face->fillTriangle(x0, y0, x2, y2, x3, y3, colour);
  face->fillCircle(roundToInt(ax), roundToInt(ay), (int)ceilf(halfWidth), colour);
  face->fillCircle(roundToInt(bx), roundToInt(by), (int)ceilf(halfWidth), colour);
}

static void outlinedHand(float angle, int length, int tail, int width,
                         uint16_t edgeColour) {
  solidHand(angle, length, tail, width, edgeColour);
  // Shorter dark inset leaves a light outline all the way around the tip.
  solidHand(angle, length - 4, tail - 2, width - 3, rgb(5, 12, 25));
}

static void drawDateAndDigital(const struct tm &t) {
  // Blue digital time as seen near the top of the reference watch face.
  char text[16];
  snprintf(text, sizeof(text), "%02d:%02d:%02d", t.tm_hour, t.tm_min, t.tm_sec);
  centredText(text, CX, 159, 3, rgb(84, 191, 255));

  // Date disc tucked behind the moving hands.
  face->fillCircle(CX, 313, 38, rgb(7, 20, 46));
  face->drawCircle(CX, 313, 38, rgb(11, 34, 69));
  static const char *days[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  centredText(days[t.tm_wday], CX, 290, 2, rgb(100, 215, 255));
  char dayNumber[4];
  snprintf(dayNumber, sizeof(dayNumber), "%d", t.tm_mday);
  centredText(dayNumber, CX, 310, 4, rgb(205, 241, 255));
}

static Angles clockAngles(const struct tm &t, float fraction) {
  const float seconds = t.tm_sec + fraction;
  const float minutes = t.tm_min + seconds / 60.0f;
  const float hours = (t.tm_hour % 12) + minutes / 60.0f;
  return {TAU * hours / 12.0f,
          TAU * minutes / 60.0f,
          TAU * seconds / 60.0f};
}

static void drawHands(const Angles &a) {
  outlinedHand(a.hour, 109, 12, 9, rgb(98, 215, 255));
  outlinedHand(a.minute, 171, 16, 7, rgb(168, 237, 255));

  int sx, sy, ex, ey;
  dialPoint(a.second, -25.0f, sx, sy);
  dialPoint(a.second, 189.0f, ex, ey);
  face->drawLine(sx, sy, ex, ey, rgb(255, 77, 114));
  face->fillCircle(ex, ey, 2, rgb(255, 120, 150));

  // Centre jewel is always on top of the other hands.
  face->fillCircle(CX, CY, 9, rgb(48, 114, 170));
  face->fillCircle(CX, CY, 6, rgb(255, 94, 148));
  face->fillCircle(CX, CY, 3, rgb(247, 244, 255));
}

// Rectangle math uses inclusive-looking dimensions but exclusive right/bottom.
static Rect clipRect(Rect r) {
  int x0 = max(0, r.x), y0 = max(0, r.y);
  int x1 = min(W, r.x + r.w), y1 = min(H, r.y + r.h);
  if (x1 <= x0 || y1 <= y0) return {0, 0, 0, 0};
  return {x0, y0, x1 - x0, y1 - y0};
}

static Rect unionRect(Rect a, Rect b) {
  if (a.w <= 0 || a.h <= 0) return b;
  if (b.w <= 0 || b.h <= 0) return a;
  int x0 = min(a.x, b.x), y0 = min(a.y, b.y);
  int x1 = max(a.x + a.w, b.x + b.w);
  int y1 = max(a.y + a.h, b.y + b.h);
  return clipRect({x0, y0, x1 - x0, y1 - y0});
}

// Covers the full width of the hand, its rounded ends and its central cap.
static Rect handBounds(float angle, int length, int tail, int padding) {
  float s = sinf(angle), c = cosf(angle);
  float x0 = CX - s * tail, y0 = CY + c * tail;
  float x1 = CX + s * length, y1 = CY - c * length;
  int left = (int)floorf(fminf(x0, x1)) - padding;
  int top = (int)floorf(fminf(y0, y1)) - padding;
  int right = (int)ceilf(fmaxf(x0, x1)) + padding + 1;
  int bottom = (int)ceilf(fmaxf(y0, y1)) + padding + 1;
  return clipRect({left, top, right - left, bottom - top});
}

// Restore a small piece of the dial IN THE OFF-SCREEN CANVAS ONLY.
// This does not blank any visible pixels on the RGB panel.
static void restoreCanvasRect(Rect r) {
  r = clipRect(r);
  if (!r.w || !r.h) return;
  uint16_t *dst = canvas->getFramebuffer();
  for (int y = r.y; y < r.y + r.h; ++y) {
    const size_t pos = (size_t)y * W + r.x;
    memcpy(dst + pos, staticDial + pos, (size_t)r.w * 2);
  }
}

// The RGB panel scans its own framebuffer continuously. Copy only patches
// that changed, in short bands, through Arduino_GFX's cache-aware bitmap path.
// Every patch is COMPLETELY COMPOSED before the first visible pixel is touched.
static void presentRect(Rect r) {
  r = clipRect(r);
  if (!r.w || !r.h) return;
  const uint16_t *src = canvas->getFramebuffer();
  for (int top = r.y; top < r.y + r.h; top += PATCH_ROWS) {
    int rows = min(PATCH_ROWS, r.y + r.h - top);
    for (int row = 0; row < rows; ++row) {
      memcpy(patchBuffer + (size_t)row * r.w,
             src + (size_t)(top + row) * W + r.x,
             (size_t)r.w * 2);
    }
    lcd->draw16bitRGBBitmap(r.x, top, patchBuffer, r.w, rows);
  }
}

// Only changed portions are sent to the real display on each frame.
static void updateVisibleHands(const Angles &current, bool digitalChanged,
                               bool dateChanged) {
  Rect regions[5] = {
    unionRect(handBounds(prevAngles.hour, 109, 12, 15),
              handBounds(current.hour, 109, 12, 15)),
    unionRect(handBounds(prevAngles.minute, 171, 16, 13),
              handBounds(current.minute, 171, 16, 13)),
    unionRect(handBounds(prevAngles.second, 189, 25, 12),
              handBounds(current.second, 189, 25, 12)),
    digitalChanged ? DIGITAL_RECT : Rect{0, 0, 0, 0},
    dateChanged ? DATE_RECT : Rect{0, 0, 0, 0}
  };
  for (const Rect &r : regions) presentRect(r);
}

static void setClockToBuildTime() {
  // A useful offline fallback. Reboots without NTP/RTC will restart from
  // compilation time; this is NOT a substitute for a real RTC.
  const char *monthNames[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  char month[4] = {0};
  int day = 1, year = 2026, hh = 8, mm = 27, ss = 12;
  sscanf(__DATE__, "%3s %d %d", month, &day, &year);
  sscanf(__TIME__, "%d:%d:%d", &hh, &mm, &ss);
  int monthIndex = 0;
  for (int i = 0; i < 12; ++i) {
    if (strcmp(month, monthNames[i]) == 0) { monthIndex = i; break; }
  }
  struct tm local = {};
  local.tm_year = year - 1900;
  local.tm_mon = monthIndex;
  local.tm_mday = day;
  local.tm_hour = hh;
  local.tm_min = mm;
  local.tm_sec = ss;
  local.tm_isdst = -1;
  time_t epoch = mktime(&local);
  struct timeval timeValue = {epoch, 0};
  settimeofday(&timeValue, nullptr);
}

static void initializeClock() {
  setenv("TZ", TIME_ZONE, 1);
  tzset();
  setClockToBuildTime();
  // System layer connects Wi-Fi and starts SNTP in its setup.
}

static void initializeBuzzer() {
#if BUZZER_PIN >= 0
#if ACTIVE_BUZZER
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  buzzerReady = true;
#else
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  buzzerReady = ledcAttach(BUZZER_PIN, 1300, 8);
#else
  ledcSetup(BUZZER_CHANNEL, 1300, 8);
  ledcAttachPin(BUZZER_PIN, BUZZER_CHANNEL);
  buzzerReady = true;
#endif
#endif
  if (!buzzerReady) Serial.println("Buzzer setup failed: check BUZZER_PIN.");
#endif
}

static void startTick(int second) {
#if BUZZER_PIN >= 0
  if (!buzzerReady) return;
#if ACTIVE_BUZZER
  digitalWrite(BUZZER_PIN, HIGH);
#else
  // Alternating pitches create a subtle tick / tock effect.
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWriteTone(BUZZER_PIN, (second & 1) ? 1100 : 1450);
#else
  ledcWriteTone(BUZZER_CHANNEL, (second & 1) ? 1100 : 1450);
#endif
#endif
  buzzPlaying = true;
  buzzStopAt = millis() + 16; // short, non-blocking 16 ms click
#endif
}

static void serviceBuzzer() {
#if BUZZER_PIN >= 0
  if (buzzPlaying && (int32_t)(millis() - buzzStopAt) >= 0) {
#if ACTIVE_BUZZER
    digitalWrite(BUZZER_PIN, LOW);
#else
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWriteTone(BUZZER_PIN, 0);
#else
    ledcWriteTone(BUZZER_CHANNEL, 0);
#endif
#endif
    buzzPlaying = false;
  }
#endif
}

static bool ready = false;

bool begin() {
  initializeClock();
  initializeBuzzer();
  canvas = new Arduino_Canvas(W, H, nullptr);
  bool canvasOK = canvas && canvas->begin();
  staticDial = (uint16_t *)ps_malloc(FRAME_BYTES);
  patchBuffer = (uint16_t *)ps_malloc((size_t)W * PATCH_ROWS * sizeof(uint16_t));
  if (!canvasOK || !staticDial || !patchBuffer) {
    Serial.println("Clock buffers need PSRAM (about 950 KiB).");
    return false;
  }
  face = canvas;
  drawStaticDial();
  memcpy(staticDial, canvas->getFramebuffer(), FRAME_BYTES);
  ready = true;
  return true;
}

void activate() {
  if (!ready) return;
  memcpy(canvas->getFramebuffer(), staticDial, FRAME_BYTES);
  struct timeval tv; gettimeofday(&tv, nullptr);
  struct tm local; localtime_r(&tv.tv_sec, &local);
  Angles first = clockAngles(local, tv.tv_usec / 1000000.0f);
  drawDateAndDigital(local);
  drawHands(first);
  lcd->draw16bitRGBBitmap(0, 0, canvas->getFramebuffer(), W, H);
  prevAngles = first;
  previousFrameValid = true;
  lastDigitalEpoch = tv.tv_sec;
  lastDateYear = local.tm_year;
  lastDateDay = local.tm_yday;
  lastTickSecond = local.tm_sec;
  lastFrame = millis();
}

void tick(bool visible) {
  serviceBuzzer();
  if (!ready || !visible) return;
  const uint32_t now = millis();
  if ((uint32_t)(now - lastFrame) < FRAME_INTERVAL_MS) return;
  lastFrame = now;
  struct timeval currentTime; gettimeofday(&currentTime, nullptr);
  struct tm localTime; localtime_r(&currentTime.tv_sec, &localTime);
  if (localTime.tm_sec != lastTickSecond) {
    if (lastTickSecond >= 0) startTick(localTime.tm_sec);
    lastTickSecond = localTime.tm_sec;
  }
  const bool digitalChanged = (currentTime.tv_sec != lastDigitalEpoch);
  const bool dateChanged = (localTime.tm_year != lastDateYear ||
                            localTime.tm_yday != lastDateDay);
  const Angles next = clockAngles(localTime, currentTime.tv_usec / 1000000.0f);
  restoreCanvasRect(handBounds(prevAngles.hour, 109, 12, 15));
  restoreCanvasRect(handBounds(prevAngles.minute, 171, 16, 13));
  restoreCanvasRect(handBounds(prevAngles.second, 189, 25, 12));
  restoreCanvasRect(DIGITAL_RECT);
  restoreCanvasRect(DATE_RECT);
  drawDateAndDigital(localTime);
  drawHands(next);
  if (previousFrameValid) updateVisibleHands(next, digitalChanged, dateChanged);
  else lcd->draw16bitRGBBitmap(0, 0, canvas->getFramebuffer(), W, H);
  prevAngles = next;
  previousFrameValid = true;
  lastDigitalEpoch = currentTime.tv_sec;
  lastDateYear = localTime.tm_year;
  lastDateDay = localTime.tm_yday;
}

} // namespace Watch


// ===== App 3: Skycast weather (the provided Open-Meteo app adapted for RainbowOS) =====
// Network/JSON parsing is isolated on a FreeRTOS worker. It NEVER touches GFX.
// The foreground UI renders only cached forecasts, keeping GT911 responsive.
namespace Skycast {
static const char *CITY = "London";
static constexpr float LAT = 51.5074f;
static constexpr float LON = -0.1278f;
static constexpr uint32_t REFRESH_MS = 15UL * 60UL * 1000UL;
static constexpr uint32_t RETRY_MS = 60UL * 1000UL;
static constexpr uint16_t BG = 0x08E3, PANEL = 0x192A, TILE = 0x214B;
static constexpr uint16_t LINE = 0x324D, WHITE_UI = 0xFFFF, MUTED = 0xA514;
static constexpr uint16_t ACCENT = 0x6D9F, YELLOW_UI = 0xFE8A, CLOUD = 0xE75E;
static constexpr uint16_t RAIN = 0x655F;

struct HourForecast { char time[6]; float temp; int rain; };
struct DayForecast { char day[7]; float high, low; int rain, code; };
struct WeatherForecast {
  bool valid;
  float temperature, feelsLike, windSpeed;
  int humidity, code;
  bool isDay;
  char updatedAt[6];
  HourForecast hours[5];
  DayForecast days[4];
};

static Arduino_Canvas *canvas = nullptr;
static SemaphoreHandle_t mutex = nullptr;
static TaskHandle_t workerHandle = nullptr;
static WeatherForecast forecast = {};
static bool lastFetchFailed = false;
static bool fetchInProgress = false;
static bool wantRefresh = true;
static uint32_t nextFetchAt = 0;
static bool isVisible = false;
static bool worldCacheWanted = false; // shares the existing Skycast network worker
static bool uiDirty = true;
static bool lastWifi = false;
static bool lastShownBusy = false;
static bool lastShownError = false;
static uint32_t lastRenderMs = 0;

static void text(int x,int y,const String &s,int size,uint16_t c) {
  canvas->setTextSize(size); canvas->setTextColor(c);
  canvas->setCursor(x,y); canvas->print(s);
}
static void centered(int cx,int y,const String &s,int size,uint16_t c) {
  text(cx-(int)s.length()*6*size/2,y,s,size,c);
}
static String integer(float v) { return String((int)lroundf(v)); }
static const char *condition(int c) {
  if(c==0) return "Clear sky";
  if(c==1) return "Mostly clear";
  if(c==2) return "Partly cloudy";
  if(c==3) return "Cloudy";
  if(c==45 || c==48) return "Foggy";
  if(c>=51 && c<=57) return "Drizzle";
  if(c>=61 && c<=67) return "Rainy";
  if(c>=71 && c<=77) return "Snowy";
  if(c>=80 && c<=82) return "Showers";
  if(c>=85 && c<=86) return "Snow showers";
  if(c>=95) return "Thunderstorm";
  return "Mixed weather";
}
static const char *shortCondition(int c) {
  if(c<=1) return "Clear";
  if(c==2) return "Part cloud";
  if(c==3) return "Cloudy";
  if(c==45 || c==48) return "Fog";
  if(c>=51 && c<=57) return "Drizzle";
  if(c>=61 && c<=67) return "Rain";
  if(c>=71 && c<=77) return "Snow";
  if(c>=80 && c<=82) return "Showers";
  if(c>=85 && c<=86) return "Snow";
  if(c>=95) return "Storm";
  return "Mixed";
}
static int weekdayFromISO(const char *s) {
  int y=0,m=0,d=0;
  if(!s || sscanf(s,"%4d-%2d-%2d",&y,&m,&d)!=3 || m<1 || m>12 || d<1 || d>31) return -1;
  const int offsets[]={0,3,2,5,0,3,5,1,4,6,2,4};
  if(m<3) --y;
  return (y+y/4-y/100+y/400+offsets[m-1]+d)%7;
}
static void isoHour(char out[6], const char *s) {
  if(s && strlen(s)>=16) { memcpy(out,s+11,5); out[5]=0; }
  else strcpy(out,"--:--");
}
static void sun(int x,int y,int r) {
  canvas->fillCircle(x,y,r,YELLOW_UI);
  for(int i=0;i<8;i++) {
    float a=i*3.14159265f/4;
    canvas->drawLine(x+(int)((r+4)*cosf(a)),y+(int)((r+4)*sinf(a)),
                     x+(int)((r+11)*cosf(a)),y+(int)((r+11)*sinf(a)),YELLOW_UI);
  }
}
static void cloud(int x,int y) {
  canvas->fillCircle(x-14,y+3,11,CLOUD);
  canvas->fillCircle(x,y-4,15,CLOUD);
  canvas->fillCircle(x+16,y+3,12,CLOUD);
  canvas->fillRoundRect(x-26,y,54,14,7,CLOUD);
}
static void weatherIcon(int x,int y,int code,bool daytime) {
  if(code<=2) {
    if(daytime) sun(x-10,y-11,15);
    else { canvas->fillCircle(x-10,y-12,16,YELLOW_UI);
           canvas->fillCircle(x-3,y-20,15,PANEL); }
  }
  if(code==0 || code==1) return;
  cloud(x,y);
  bool rain=(code>=51&&code<=67)||(code>=80&&code<=82)||code>=95;
  bool snow=(code>=71&&code<=77)||(code>=85&&code<=86);
  if(rain) for(int i=-1;i<=1;i++)
    canvas->drawLine(x+i*13+2,y+20,x+i*13-3,y+31,RAIN);
  else if(snow) for(int i=-1;i<=1;i++) {
    int sx=x+i*14; canvas->drawFastHLine(sx-3,y+25,7,WHITE_UI);
    canvas->drawFastVLine(sx,y+22,7,WHITE_UI);
  }
}

static bool readForecast(WeatherForecast &out) {
  if(WiFi.status()!=WL_CONNECTED) return false;
  String url = "https://api.open-meteo.com/v1/forecast?latitude="+String(LAT,4)+
      "&longitude="+String(LON,4)+
      "&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,wind_speed_10m,is_day"
      "&hourly=temperature_2m,precipitation_probability"
      "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
      "&forecast_hours=5&forecast_days=4&timezone=auto";
  WiFiClientSecure tls;
  tls.setInsecure();  // Prototype only: TLS server authentication is disabled.
  HTTPClient http;
  http.useHTTP10(true);
  http.setTimeout(9000);
  if(!http.begin(tls,url)) return false;
  int result=http.GET();
  if(result!=HTTP_CODE_OK) { Serial.printf("[Skycast] HTTP %d\n",result); http.end();return false; }
  JsonDocument json;
  DeserializationError err=deserializeJson(json,http.getStream());
  http.end();
  if(err) { Serial.printf("[Skycast] JSON: %s\n",err.c_str()); return false; }
  JsonObjectConst cur=json["current"].as<JsonObjectConst>();
  JsonObjectConst hourly=json["hourly"].as<JsonObjectConst>();
  JsonObjectConst daily=json["daily"].as<JsonObjectConst>();
  if(cur.isNull()||hourly.isNull()||daily.isNull()||
     cur["temperature_2m"].isNull()||
     hourly["time"].as<JsonArrayConst>().size()<5||
     daily["time"].as<JsonArrayConst>().size()<4) return false;
  WeatherForecast incoming={};
  incoming.valid=true;
  incoming.temperature=cur["temperature_2m"].as<float>();
  incoming.feelsLike=cur["apparent_temperature"].as<float>();
  incoming.windSpeed=cur["wind_speed_10m"].as<float>();
  incoming.humidity=cur["relative_humidity_2m"].as<int>();
  incoming.code=cur["weather_code"].as<int>();
  incoming.isDay=cur["is_day"].as<int>()!=0;
  isoHour(incoming.updatedAt,cur["time"]|"");
  for(int i=0;i<5;i++) {
    isoHour(incoming.hours[i].time,hourly["time"][i]|"");
    incoming.hours[i].temp=hourly["temperature_2m"][i].as<float>();
    incoming.hours[i].rain=hourly["precipitation_probability"][i].as<int>();
  }
  static const char* WEEKDAYS[]={"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
  for(int i=0;i<4;i++) {
    const char* date=daily["time"][i]|"";
    int weekday=weekdayFromISO(date);
    const char *day=i==0?"Today":(weekday>=0?WEEKDAYS[weekday]:"---");
    snprintf(incoming.days[i].day,sizeof(incoming.days[i].day),"%s",day);
    incoming.days[i].high=daily["temperature_2m_max"][i].as<float>();
    incoming.days[i].low=daily["temperature_2m_min"][i].as<float>();
    incoming.days[i].rain=daily["precipitation_probability_max"][i].as<int>();
    incoming.days[i].code=daily["weather_code"][i].as<int>();
  }
  out=incoming;
  return true;
}

// The home theme reuses Skycast's EXISTING FreeRTOS weather worker.
// No second Wi-Fi manager, HTTP client or weather task is created.
void setWorldCacheWanted(bool enabled) {
  if (!mutex) return;
  if (xSemaphoreTake(mutex,portMAX_DELAY)==pdTRUE) {
    worldCacheWanted=enabled;
    if (enabled && !forecast.valid) wantRefresh=true;
    xSemaphoreGive(mutex);
  }
}

// Passive cached value only. Pocket World must NOT start another HTTP client.
int cachedWeatherCode() {
  if (!mutex || xSemaphoreTake(mutex,0)!=pdTRUE) return -1;
  const int result=forecast.valid ? forecast.code : -1;
  xSemaphoreGive(mutex);
  return result;
}

static void fetchWorker(void*) {
  for(;;) {
    bool due=false;
    if(mutex && xSemaphoreTake(mutex,pdMS_TO_TICKS(200))==pdTRUE) {
      if((isVisible || worldCacheWanted) && WiFi.status()==WL_CONNECTED &&
         (wantRefresh || (int32_t)(millis()-nextFetchAt)>=0)) {
        wantRefresh=false;
        fetchInProgress=true;
        uiDirty=true;
        due=true;
      }
      xSemaphoreGive(mutex);
    }
    if(due) {
      WeatherForecast incoming={};
      bool success=readForecast(incoming);
      if(xSemaphoreTake(mutex,portMAX_DELAY)==pdTRUE) {
        if(success) forecast=incoming; // preserve last good data on failure
        lastFetchFailed=!success;
        fetchInProgress=false;
        nextFetchAt=millis()+(success?REFRESH_MS:RETRY_MS);
        uiDirty=true;
        xSemaphoreGive(mutex);
      }
      Serial.printf("[Skycast] %s\n",success?"forecast refreshed":"fetch failed; retry scheduled");
    }
    vTaskDelay(pdMS_TO_TICKS(350));
  }
}

static void draw(const WeatherForecast &f,bool failed,bool busy,bool wifi) {
  canvas->fillScreen(BG);
  canvas->setTextWrap(false);
  text(21,57,"SKYCAST",2,WHITE_UI);
  text(23,79,CITY,2,ACCENT);
  text(368,59,wifi?(busy?"UPDATING":(failed?"RETRYING":"ONLINE")):"OFFLINE",1,
       wifi?(failed?YELLOW_UI:ACCENT):YELLOW_UI);
  text(385,79,f.valid?String(f.updatedAt):"--:--",1,WHITE_UI);
  canvas->drawFastHLine(16,100,448,LINE);
  if(!f.valid) {
    canvas->fillRoundRect(16,116,448,302,17,PANEL);
    weatherIcon(238,192,2,true);
    centered(240,267,"Waiting for weather",2,WHITE_UI);
    centered(240,303,!wifi?"Enable Wi-Fi from Control Center":
                      busy?"Downloading forecast...":
                      failed?"Weather unavailable - retrying":
                      "Connecting to forecast service",1,MUTED);
    centered(240,453,"Data by Open-Meteo",1,MUTED);
    return;
  }
  // Current conditions
  canvas->fillRoundRect(16,108,448,126,16,PANEL);
  text(31,118,"CURRENT WEATHER",1,MUTED);
  String temp=integer(f.temperature);
  text(29,139,temp,6,WHITE_UI);
  int degreeX=29+(int)temp.length()*36+6;
  canvas->drawCircle(degreeX,150,5,WHITE_UI);
  text(degreeX+11,151,"C",2,WHITE_UI);
  text(32,202,condition(f.code),2,WHITE_UI);
  text(33,221,"Feels like "+integer(f.feelsLike)+" C",1,MUTED);
  weatherIcon(381,174,f.code,f.isDay);
  // Two metrics
  canvas->fillRoundRect(16,242,218,54,11,TILE);
  canvas->fillRoundRect(244,242,220,54,11,TILE);
  text(29,250,"HUMIDITY",1,MUTED);
  text(29,266,String(f.humidity)+"%",2,WHITE_UI);
  text(257,250,"WIND",1,MUTED);
  text(257,266,integer(f.windSpeed)+" km/h",2,WHITE_UI);
  // Next five hours
  text(20,305,"NEXT 5 HOURS",1,MUTED);
  for(int i=0;i<5;i++) {
    int x=16+i*91;
    canvas->fillRoundRect(x,321,84,64,8,PANEL);
    centered(x+42,328,f.hours[i].time,1,MUTED);
    centered(x+42,342,integer(f.hours[i].temp)+"C",2,WHITE_UI);
    centered(x+42,366,String(f.hours[i].rain)+"% rain",1,ACCENT);
  }
  // Four day forecast, compact to fit below the fixed system status bar
  text(20,393,"4-DAY FORECAST",1,MUTED);
  for(int i=0;i<4;i++) {
    int y=407+i*18;
    text(22,y,f.days[i].day,1,WHITE_UI);
    text(109,y,shortCondition(f.days[i].code),1,MUTED);
    text(255,y,String(f.days[i].rain)+"%",1,ACCENT);
    text(339,y,integer(f.days[i].high)+"/"+integer(f.days[i].low)+"C",1,WHITE_UI);
    if(i<3) canvas->drawFastHLine(22,y+15,436,LINE);
  }
  if(failed) text(20,477,"Showing last successful forecast",1,YELLOW_UI);
}

bool begin() {
  canvas=new Arduino_Canvas(480,480,nullptr);
  if(!canvas || !canvas->begin()) { Serial.println("[Skycast] PSRAM canvas failed"); return false; }
  mutex=xSemaphoreCreateMutex();
  if(!mutex) { Serial.println("[Skycast] mutex failed"); return false; }
  if(xTaskCreatePinnedToCore(fetchWorker,"skycast_net",12288,nullptr,1,
                              &workerHandle,0)!=pdPASS) {
    Serial.println("[Skycast] network task failed"); return false;
  }
  return true;
}
void activate() {
  if(xSemaphoreTake(mutex,portMAX_DELAY)==pdTRUE) {
    isVisible=true;
    wantRefresh = !forecast.valid;
    uiDirty=true;
    xSemaphoreGive(mutex);
  }
  lastRenderMs=0;
}
void deactivate() {
  if(xSemaphoreTake(mutex,portMAX_DELAY)==pdTRUE) {
    isVisible=false;
    xSemaphoreGive(mutex);
  }
}
void tick(bool visible) {
  if(!visible || !canvas || !mutex) return;
  const bool wifi=WiFi.status()==WL_CONNECTED;
  if(wifi!=lastWifi) {
    lastWifi=wifi;
    if(xSemaphoreTake(mutex,portMAX_DELAY)==pdTRUE) {
      uiDirty=true;
      if(wifi) wantRefresh=true;
      xSemaphoreGive(mutex);
    }
  }
  WeatherForecast snapshot={};
  bool failed=false,busy=false,redraw=false;
  if(xSemaphoreTake(mutex,portMAX_DELAY)==pdTRUE) {
    redraw=uiDirty;
    if(redraw) {
      snapshot=forecast;
      failed=lastFetchFailed;
      busy=fetchInProgress;
      uiDirty=false;
    }
    xSemaphoreGive(mutex);
  }
  if(redraw) {
    draw(snapshot,failed,busy,wifi);
    lcd->draw16bitRGBBitmap(0,0,canvas->getFramebuffer(),480,480);
    // Restored by the shell immediately after first render and every refresh.
    lastRenderMs=millis();
  }
}
void forcePaint() {
  if(!canvas) return;
  lcd->draw16bitRGBBitmap(0,0,canvas->getFramebuffer(),480,480);
}
bool needsStatusRefresh() {
  if(!isVisible) return false;
  // Used only when a weather render has just changed the status-bar region.
  static uint32_t lastSeenRender=0;
  if(lastSeenRender!=lastRenderMs) { lastSeenRender=lastRenderMs; return true; }
  return false;
}
} // namespace Skycast

// ===== App 4: iPhone ANCS Notification Dashboard =====
// iPhone owns ANCS. NimBLE-Arduino is the ONLY BLE stack in RainbowOS.
// The bundled emoji_assets.h must live in the sketch folder.
namespace Phone {
static Arduino_Canvas *gfx = nullptr;
static NimBLEServer *bleServer = nullptr;
static bool bleEnabled = false;
static bool painted = false;
static uint32_t lastPaintMs = 0;
static const char* BLE_NAME = "ESP32 iPhone Dashboard";
// ============================== ANCS UUIDs =================================
static NimBLEUUID ancsUUID("7905F431-B5CE-4E99-A40F-4B1E122D00D0");
static NimBLEUUID sourceUUID("9FBF120D-6301-42D9-8C58-25E699A21DBD");
static NimBLEUUID controlUUID("69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9");
static NimBLEUUID dataUUID("22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB");

static NimBLEClient* phoneClient = nullptr;
static volatile uint16_t osPhoneHandle = 0xFFFF;
static bool amsClientBound = false;
static NimBLERemoteCharacteristic* controlPoint = nullptr;
static NimBLERemoteCharacteristic* batteryLevel = nullptr;
static volatile bool bleConnected = false;
static bool ancsReady = false;
static bool needsRedraw = true;
static int phoneBattery = -1;
static uint32_t nextDiscovery = 0;
static uint32_t lastBatteryRead = 0;

// Bluetooth callbacks run on the BLE task. They ONLY queue fixed-size events.
// All parsing, Strings and display drawing happen in the Arduino loop.
static const uint8_t EV_SOURCE = 1;
static const uint8_t EV_DATA = 2;
static const size_t EVENT_PAYLOAD_SIZE = 200;
struct BleEvent {
  uint8_t type;
  uint8_t action;
  uint8_t category;
  uint32_t uid;
  uint16_t length;
  uint8_t bytes[EVENT_PAYLOAD_SIZE];
};
static QueueHandle_t bleQueue = nullptr;

struct Notification {
  uint32_t uid;
  uint8_t category;
  String app;
  String title;
  String message;
  uint32_t arrivalMs;
};
static const int HISTORY_SIZE = 8;
static Notification history[HISTORY_SIZE];
static int historyCount = 0;

struct Pending {
  uint32_t uid;
  uint8_t category;
};
static Pending pending[12];
static int pendingCount = 0;

static bool requestActive = false;
static uint32_t currentUID = 0;
static uint8_t currentCategory = 0;
static uint32_t requestedAt = 0;
static uint8_t response[1024];
static size_t responseLen = 0;


static uint32_t readUID(const uint8_t* p) {
  return ((uint32_t)p[0]) | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void onNotificationSource(NimBLERemoteCharacteristic*, uint8_t* data,
                          size_t length, bool) {
  if (!bleQueue || length < 8) return;
  BleEvent e = {};
  e.type = EV_SOURCE;
  e.action = data[0];     // 0 added, 1 modified, 2 removed
  e.category = data[2];
  e.uid = readUID(data + 4);
  xQueueSend(bleQueue, &e, 0);
}

void onDataSource(NimBLERemoteCharacteristic*, uint8_t* data,
                  size_t length, bool) {
  if (!bleQueue) return;
  // Split large BLE packets so the queue item has a fixed, bounded size.
  while (length) {
    BleEvent e = {};
    e.type = EV_DATA;
    e.length = (uint16_t)min(length, EVENT_PAYLOAD_SIZE);
    memcpy(e.bytes, data, e.length);
    if (xQueueSend(bleQueue, &e, 0) != pdTRUE) {
      Serial.println("BLE queue full; a message may be lost");
      break;
    }
    data += e.length;
    length -= e.length;
  }
}

class PhoneCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* server, NimBLEConnInfo& info) override {
    Serial.printf("iPhone BLE connected: %s\n", info.getAddress().toString().c_str());
    phoneClient = server->getClient(info); // Reuse the ONE reverse-GATT client for ANCS + AMS
    osPhoneHandle = info.getConnHandle();
    amsClientBound = false;
    ams.onConnected(info.getConnHandle()); // state-only, safe from BLE callback
    bleConnected = true;
    needsRedraw = true;
    nextDiscovery = 0;
  }

  void onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int reason) override {
    Serial.printf("iPhone BLE disconnected, reason=%d\n", reason);
    ams.onDisconnected(info.getConnHandle());
    bleConnected = false;
    osPhoneHandle = 0xFFFF;
    amsClientBound = false;
    needsRedraw = true;
    phoneClient = nullptr;
  }

  void onAuthenticationComplete(NimBLEConnInfo& info) override {
    Serial.printf("BLE pairing: encrypted=%d bonded=%d\n",
                  info.isEncrypted(), info.isBonded());
    ams.onAuthenticated(info.getConnHandle(), info.isEncrypted());
  }
};
static PhoneCallbacks phoneCallbacks;

static String clipText(String s, size_t maxChars) {
  s.replace("\n", " ");
  s.replace("\r", " ");
  if (s.length() > maxChars) return s.substring(0, maxChars - 3) + "...";
  return s;
}

static String appName(const String& id, uint8_t cat) {
  String s = id;
  s.toLowerCase();
  if (s.indexOf("whatsapp") >= 0) return "WhatsApp";
  if (s.indexOf("mobilesms") >= 0) return "Messages";
  if (s.indexOf("instagram") >= 0) return "Instagram";
  if (s.indexOf("telegram") >= 0) return "Telegram";
  if (s.indexOf("gmail") >= 0) return "Gmail";
  if (s.indexOf("mobilemail") >= 0) return "Mail";
  if (s.indexOf("facetime") >= 0) return "FaceTime";
  if (s.indexOf("mobilephone") >= 0) return "Phone";
  if (id.length()) {
    int pos = id.lastIndexOf('.');
    return clipText(id.substring(pos + 1), 31);
  }
  switch (cat) {
    case 1: return "Incoming call";
    case 2: return "Missed call";
    case 4: return "Social";
    case 6: return "Email";
    default: return "Notification";
  }
}

void removeFromHistory(uint32_t uid) {
  for (int i = 0; i < historyCount; ++i) {
    if (history[i].uid == uid) {
      for (int j = i; j < historyCount - 1; ++j) history[j] = history[j + 1];
      --historyCount;
      needsRedraw = true;
      break;
    }
  }
}

void storeNotification(uint32_t uid, uint8_t cat, const String& app,
                       const String& title, const String& message) {
  // Move an updated notification to the top, avoiding duplicates.
  removeFromHistory(uid);
  int count = min(historyCount, HISTORY_SIZE - 1);
  for (int i = count; i > 0; --i) history[i] = history[i - 1];
  Notification& n = history[0];
  n.uid = uid;
  n.category = cat;
  n.app = appName(app, cat);
  n.title = title;
  n.message = message;
  n.arrivalMs = millis();
  historyCount = min(historyCount + 1, HISTORY_SIZE);
  Serial.printf("Notification: %s | %s | %s\n",
                n.app.c_str(), n.title.c_str(), n.message.c_str());
  needsRedraw = true;
}

void removePending(uint32_t uid) {
  for (int i = 0; i < pendingCount; ) {
    if (pending[i].uid == uid) {
      for (int j = i; j < pendingCount - 1; ++j) pending[j] = pending[j + 1];
      --pendingCount;
    } else ++i;
  }
}

void enqueueUID(uint32_t uid, uint8_t category) {
  for (int i = 0; i < pendingCount; ++i) {
    if (pending[i].uid == uid) {
      pending[i].category = category;
      return;
    }
  }
  if (pendingCount == 12) { // Drop oldest unrequested item if burst arrives
    for (int i = 1; i < pendingCount; ++i) pending[i - 1] = pending[i];
    --pendingCount;
  }
  pending[pendingCount++] = {uid, category};
}

static String readUTF8(const uint8_t* p, size_t len) {
  String result;
  result.reserve(len + 1);
  for (size_t i = 0; i < len; ++i) result += (char)p[i];
  return result;
}

// ANCS Data Source wire format:
// [command=0][uid:4][attrId][lengthLE:2][value] ...
// A complete response may span MANY BLE notifications.
void tryParseResponse() {
  if (!requestActive || responseLen < 5) return;
  if (response[0] != 0 || readUID(response + 1) != currentUID) {
    responseLen = 0; // stale or unexpected response
    return;
  }

  size_t pos = 5;
  String app, title, message;
  bool gotApp = false, gotTitle = false, gotMessage = false;
  while (pos + 3 <= responseLen) {
    uint8_t attr = response[pos];
    uint16_t len = (uint16_t)response[pos + 1] | ((uint16_t)response[pos + 2] << 8);
    pos += 3;
    if (pos + len > responseLen) return; // Wait for more fragments
    if (attr == 0) { app = readUTF8(response + pos, len); gotApp = true; }
    if (attr == 1) { title = readUTF8(response + pos, len); gotTitle = true; }
    if (attr == 3) { message = readUTF8(response + pos, len); gotMessage = true; }
    pos += len;
  }

  if (gotApp && gotTitle && gotMessage) {
    storeNotification(currentUID, currentCategory, app, title, message);
    requestActive = false;
    responseLen = 0;
  }
}

void processBleEvents() {
  BleEvent e;
  int processed = 0;
  while (processed++ < 10 && xQueueReceive(bleQueue, &e, 0) == pdTRUE) {
    if (!bleConnected) continue;
    if (e.type == EV_SOURCE) {
      if (e.action == 2) {
        removePending(e.uid);
        removeFromHistory(e.uid);
        if (requestActive && currentUID == e.uid) {
          requestActive = false;
          responseLen = 0;
        }
      } else if (e.action <= 1) {
        enqueueUID(e.uid, e.category);
      }
    } else if (e.type == EV_DATA && requestActive) {
      if (responseLen + e.length <= sizeof(response)) {
        memcpy(response + responseLen, e.bytes, e.length);
        responseLen += e.length;
        tryParseResponse();
      } else {
        Serial.println("ANCS response too large; skipped");
        requestActive = false;
        responseLen = 0;
      }
    }
  }
}

void startNextRequest() {
  if (!ancsReady || !bleConnected || requestActive || !pendingCount || !controlPoint)
    return;

  Pending p = pending[0];
  for (int i = 1; i < pendingCount; ++i) pending[i - 1] = pending[i];
  --pendingCount;

  currentUID = p.uid;
  currentCategory = p.category;
  responseLen = 0;
  requestedAt = millis();
  requestActive = true;

  // One request for AppIdentifier (0), Title (1, max 96 bytes),
  // and Message (3, max 220 bytes). UID is LITTLE ENDIAN.
  uint8_t command[] = {
    0x00,
    (uint8_t)(p.uid), (uint8_t)(p.uid >> 8),
    (uint8_t)(p.uid >> 16), (uint8_t)(p.uid >> 24),
    0x00,
    0x01, 96, 0,
    0x03, 220, 0
  };
  if (!controlPoint->writeValue(command, sizeof(command), true)) {
    Serial.println("ANCS Control Point write failed");
    requestActive = false;
  }
}

// Service discovery happens in loop(), not inside BLE callbacks.
void discoverServices() {
  if (!bleConnected || !phoneClient) return;
  if ((int32_t)(millis() - nextDiscovery) < 0) return;
  nextDiscovery = millis() + 4000;

  Serial.println("Looking for iPhone ANCS service...");
  if (!phoneClient->secureConnection()) {
    Serial.println("Not encrypted yet; confirm iPhone pairing if requested");
    return;
  }
  auto* service = phoneClient->getService(ancsUUID);
  if (!service) {
    Serial.println("ANCS not exposed yet. Check iPhone Bluetooth notification sharing.");
    return;
  }
  auto* ds = service->getCharacteristic(dataUUID);
  auto* ns = service->getCharacteristic(sourceUUID);
  auto* cp = service->getCharacteristic(controlUUID);
  if (!ds || !ns || !cp) {
    Serial.println("ANCS service exists but its characteristics are missing");
    return;
  }
  // Subscribe to Data Source first so attribute responses aren't lost.
  if (!ds->subscribe(true, onDataSource) || !ns->subscribe(true, onNotificationSource)) {
    Serial.println("ANCS subscriptions failed; retrying");
    return;
  }
  controlPoint = cp;
  ancsReady = true;
  needsRedraw = true;
  Serial.println("ANCS READY. Send an iPhone notification!");

  // iPhone sometimes offers the standard Battery Service; not guaranteed.
  auto* battService = phoneClient->getService(NimBLEUUID((uint16_t)0x180F));
  if (battService) batteryLevel = battService->getCharacteristic(NimBLEUUID((uint16_t)0x2A19));
}

void updateBattery() {
  if (!bleConnected || !ancsReady || !batteryLevel) return;
  if (lastBatteryRead && millis() - lastBatteryRead < 60000) return;
  lastBatteryRead = millis();
  if (!batteryLevel->canRead()) return;
  NimBLEAttValue val = batteryLevel->readValue();
  if (val.size() > 0 && val.data()[0] <= 100) {
    int level = val.data()[0];
    if (level != phoneBattery) { phoneBattery = level; needsRedraw = true; }
  }
}

// ============================== DISPLAY ====================================
static const uint16_t PANEL_BG = 0x0861;
static const uint16_t CARD_BG = 0x18E3;
static const uint16_t MUTED = 0xAD55;

// Decode one UTF-8 codepoint. This prevents splitting emoji in the middle.
static uint32_t nextCodepoint(const String& s, size_t& pos) {
  if (pos >= s.length()) return 0;
  uint8_t b0 = (uint8_t)s[pos++];
  if (b0 < 0x80) return b0;

  uint8_t continuation = 0;
  uint32_t code = 0;
  uint32_t minimum = 0;
  if ((b0 & 0xE0) == 0xC0) { continuation = 1; code = b0 & 0x1F; minimum = 0x80; }
  else if ((b0 & 0xF0) == 0xE0) { continuation = 2; code = b0 & 0x0F; minimum = 0x800; }
  else if ((b0 & 0xF8) == 0xF0) { continuation = 3; code = b0 & 0x07; minimum = 0x10000; }
  else return 0xFFFD;

  if (pos + continuation > s.length()) { pos = s.length(); return 0xFFFD; }
  for (uint8_t i = 0; i < continuation; ++i) {
    uint8_t b = (uint8_t)s[pos];
    if ((b & 0xC0) != 0x80) return 0xFFFD;
    ++pos;
    code = (code << 6) | (b & 0x3F);
  }
  if (code < minimum || code > 0x10FFFF ||
      (code >= 0xD800 && code <= 0xDFFF)) return 0xFFFD;
  return code;
}

static const uint16_t* findEmoji(uint32_t cp) {
  for (size_t i = 0; i < EMOJI_COUNT; ++i) {
    if (emojiSprites[i].cp == cp) return emojiSprites[i].img;
  }
  return nullptr;
}

// Render one or two 20px-high lines. 12px/character for gfx text size 2,
// 20px/emoji; line-wrapping is by decoded codepoint, not UTF-8 bytes.
void drawTextWithEmoji(const String& value, int16_t x, int16_t y,
                       int16_t maxWidth, uint8_t maxLines,
                       uint16_t textColour) {
  gfx->setTextSize(2);
  gfx->setTextColor(textColour);
  gfx->setTextWrap(false);
  int16_t startX = x;
  int16_t endX = x + maxWidth;
  uint8_t line = 0;
  size_t index = 0;
  while (index < value.length() && line < maxLines) {
    uint32_t cp = nextCodepoint(value, index);
    // Variation selectors, ZWJs, and skin-tone modifiers are ignored;
    // the underlying base emoji remains visible.
    if (cp == 0xFE0F || cp == 0xFE0E || cp == 0x200D ||
        (cp >= 0x1F3FB && cp <= 0x1F3FF)) continue;
    if (cp == '\n' || cp == '\r' || cp == '\t') cp = ' ';
    if (cp == 0x00A0) cp = ' ';
    if (cp == 0x2018 || cp == 0x2019) cp = 39;
    if (cp == 0x201C || cp == 0x201D) cp = 34;
    if (cp == 0x2013 || cp == 0x2014) cp = '-';

    const uint16_t* sprite = findEmoji(cp);
    int16_t step = sprite ? EMOJI_W : 12;
    if (x + step > endX) {
      ++line;
      if (line >= maxLines) break;
      x = startX;
      y += 20;
      if (cp == ' ') continue;
    }
    if (sprite) {
      // Pre-composited to CARD_BG. Safe to draw on the notification cards.
      gfx->draw16bitRGBBitmap(
      x, y,
      const_cast<uint16_t*>(sprite),
      EMOJI_W, EMOJI_H
      );
    } else {
      char c = (cp >= 0x20 && cp <= 0x7E) ? (char)cp : '?';
      gfx->setCursor(x, y + 2);
      gfx->write((uint8_t)c);
    }
    x += step;
  }
}

void drawCard(int y, const Notification& n) {
  // Three 100px cards fit below the fixed 48px RainbowOS status bar.
  gfx->fillRoundRect(12, y, 456, 100, 13, CARD_BG);
  drawTextWithEmoji(n.app, 27, y + 7, 422, 1, CYAN);
  String title = n.title.length() ? n.title : "New notification";
  drawTextWithEmoji(title, 27, y + 30, 422, 1, WHITE);
  String msg = n.message.length() ? n.message : "(No preview available)";
  drawTextWithEmoji(msg, 27, y + 54, 422, 2, MUTED);
}

void drawDashboard() {
  gfx->fillScreen(PANEL_BG);
  gfx->setTextWrap(false);
  // No content is drawn in y=0..47: RainbowOS owns those pixels.
  gfx->setTextColor(WHITE);
  gfx->setTextSize(2);
  gfx->setCursor(15, 59);
  gfx->print("iPHONE MONITOR");
  gfx->setTextColor(CYAN);
  gfx->setTextSize(2);
  struct tm clockInfo;
  if (getLocalTime(&clockInfo, 0) && clockInfo.tm_year >= 120) {
    char clockLabel[6];
    strftime(clockLabel, sizeof(clockLabel), "%H:%M", &clockInfo);
    gfx->setCursor(399, 59);
    gfx->print(clockLabel);
  }
  gfx->setTextSize(2);
  gfx->setCursor(15, 95);
  gfx->setTextColor(ancsReady ? GREEN : YELLOW);
  if (!bleEnabled) gfx->print("BLUETOOTH IS OFF");
  else if (!bleConnected) gfx->print("PAIR IN BLUETOOTH");
  else if (!ancsReady) gfx->print("BLE CONNECTED...");
  else gfx->print("NOTIFICATIONS ON");
  gfx->setTextColor(WHITE);
  gfx->setCursor(363, 95);
  if (phoneBattery >= 0) gfx->print(String(phoneBattery) + "%");
  else gfx->print("BAT --");
  gfx->drawFastHLine(12, 127, 456, MUTED);

  if (historyCount == 0) {
    gfx->setTextSize(2);
    gfx->setTextColor(WHITE);
    gfx->setCursor(27, 186);
    gfx->println("No notifications yet");
    gfx->setTextColor(MUTED);
    gfx->setCursor(27, 230);
    gfx->println("iPhone > Settings > Bluetooth");
    gfx->setCursor(27, 261);
    gfx->println("Pair: ANCS-ESP");
    gfx->setCursor(27, 292);
    gfx->println("Enable Share Notifications");
    gfx->setCursor(27, 341);
    gfx->println("Swipe down for BLE settings");
  } else {
    for (int i = 0; i < min(3, historyCount); ++i)
      drawCard(140 + i * 104, history[i]); // Last card ends at y=448.
  }
  gfx->setTextSize(1);
  gfx->setTextColor(MUTED);
  gfx->setCursor(15, 462);
  gfx->print("Saved: ");
  gfx->print(historyCount);
  gfx->print("   BLE: ");
  gfx->print(bleConnected ? "connected" : "disconnected");
  gfx->print("   WiFi: ");
  gfx->print(WiFi.status() == WL_CONNECTED ? "online" : "off");
  needsRedraw = false;
}


bool isEnabled() { return bleEnabled; }
bool isConnected() { return bleEnabled && bleConnected; }
bool isReady() { return bleEnabled && ancsReady; }
// Read RSSI via NimBLE-Arduino's public C++ API, without private host headers.
// phoneClient is the existing reverse-GATT client obtained in onConnect().
// No new connection, scan or BLE stack is started. getRssi() returns 0 on error.
bool readLinkRssi(int& rssiOut) {
  const uint16_t handle = osPhoneHandle;
  if (!bleEnabled || !bleConnected || handle == 0xFFFF) return false;
  NimBLEClient* const client = phoneClient;
  if (!client || !client->isConnected() || client->getConnHandle() != handle) return false;
  const int sample = client->getRssi();
  if (sample > -15 || sample < -110) return false;
  rssiOut = sample;
  return true;
}

void setEnabled(bool on) {
  if (bleEnabled == on) return;
  if (!on) {
    // Single radio for ANCS and AMS; invalidate AMS GATT pointers before BLE teardown.
    if (osPhoneHandle != 0xFFFF) ams.onDisconnected(osPhoneHandle);
    osPhoneHandle = 0xFFFF;
    amsClientBound = false;
    bleEnabled = false;
    bleConnected = false;
    ancsReady = false;
    if (bleServer) bleServer->getAdvertising()->stop();
    NimBLEDevice::deinit(true);
    bleServer = nullptr;
    phoneClient = nullptr;
    controlPoint = nullptr;
    batteryLevel = nullptr;
    requestActive = false;
    responseLen = 0;
    pendingCount = 0;
    phoneBattery = -1;
    lastBatteryRead = 0;
    if (bleQueue) xQueueReset(bleQueue);
    ams.attach(nullptr, &music);
    needsRedraw = true;
    return;
  }

  if (!bleQueue) {
    bleQueue = xQueueCreate(20, sizeof(BleEvent));
    if (!bleQueue) { Serial.println("ANCS queue allocation failed"); return; }
  }
  NimBLEDevice::init(BLE_NAME);
  // Bonded, encrypted Just Works: no MITM authentication.
  NimBLEDevice::setSecurityAuth(true, false, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  NimBLEDevice::setPower(9);
  bleServer = NimBLEDevice::createServer();
  if (!bleServer) { Serial.println("NimBLE server init failed"); NimBLEDevice::deinit(true); return; }
  bleServer->setCallbacks(&phoneCallbacks, false);
  bleServer->advertiseOnDisconnect(true);
  // Never launch SoundWave's standalone BLE server: share the OS server.
  ams.attach(bleServer, &music);
  amsClientBound = false;
  NimBLEAdvertising* advertising = bleServer->getAdvertising();
  // iPhone hosts ANCS; this advertises a *solicitation*, not a service.
  const uint8_t ancsSolicitation[] = {
    0x11, 0x15, 0xD0, 0x00, 0x2D, 0x12, 0x1E, 0x4B, 0x0F, 0xA4,
    0x99, 0x4E, 0xCE, 0xB5, 0x31, 0xF4, 0x05, 0x79
  };
  NimBLEAdvertisementData adv;
  adv.setFlags(0x06);
  adv.addData(ancsSolicitation, sizeof(ancsSolicitation));
  adv.setName("ANCS-ESP");
  advertising->setAdvertisementData(adv);
  NimBLEAdvertisementData scanResponse;
  scanResponse.setName(BLE_NAME);
  advertising->enableScanResponse(true);
  advertising->setScanResponseData(scanResponse);
  bleEnabled = advertising->start();
  Serial.printf("[ANCS] Advertising: %s\n", bleEnabled ? "started" : "failed");
  needsRedraw = true;
}

bool begin() {
  gfx = new Arduino_Canvas(480, 480, nullptr);
  if (!gfx || !gfx->begin()) {
    Serial.println("ANCS canvas allocation failed");
    return false;
  }
  gfx->setTextWrap(false);
  // Start advertising at boot so notifications can arrive while clock/game/weather run.
  setEnabled(true);
  return true;
}

void activate() { needsRedraw = true; }

void tick(bool visible) {
  painted = false;
  if (bleEnabled) {
    // Bind the shared iPhone GATT client from the Arduino thread, not BLE callbacks.
    if (bleConnected && phoneClient && !amsClientBound) {
      ams.attachExistingClient(bleServer, phoneClient, &music);
      amsClientBound = true;
      Serial.println("[SoundWave] AMS shares ANCS iPhone client");
    }
    if (!bleConnected && (ancsReady || controlPoint || batteryLevel || requestActive)) {
      ancsReady = false;
      controlPoint = nullptr;
      batteryLevel = nullptr;
      requestActive = false;
      responseLen = 0;
      pendingCount = 0;
      phoneBattery = -1;
      lastBatteryRead = 0;
      if (bleQueue) xQueueReset(bleQueue);
      needsRedraw = true;
    }
    if (bleConnected && !ancsReady) discoverServices();
    if (bleConnected && ancsReady) {
      processBleEvents();
      if (requestActive && millis() - requestedAt > 6000) {
        Serial.println("ANCS attribute request timed out");
        requestActive = false;
        responseLen = 0;
      }
      startNextRequest();
      updateBattery();
    }
  }
  if (visible && needsRedraw && gfx) {
    drawDashboard();
    lcd->draw16bitRGBBitmap(0, 48, gfx->getFramebuffer() + (size_t)48 * 480, 480, 432);
    painted = true;
    lastPaintMs = millis();
  }
}

bool wasPainted() { return painted; }
} // namespace Phone


// ===== System shell: launcher + pull-down control center + app manager =====
namespace Shell {

static constexpr uint16_t BG = 0x0843, PANEL = 0x1067;
static constexpr uint16_t GLASS = 0x190B, EDGE = 0x426F;
static constexpr uint16_t TEXT = 0xFFFF, MUTED = 0xAD55;
static constexpr uint16_t ACCENT = 0x665F, PINK = 0xF2FC;
static constexpr uint16_t MINT = 0x36D8, GOLD = 0xFEA9;
static const int PANEL_H = 480;
static Arduino_Canvas *panelCanvas = nullptr;
static uint16_t *underPanel = nullptr;
static bool drawerCreated = false;
static bool panelDirty = true;
static int panelH = 0;     // Exposed height (0 to 480)
static int panelTarget = 0;
static int panelLastPaintH = 0;
static uint32_t lastPanelFrame = 0;
static uint32_t lastStatusPoll = 0;
static int lastClockMinute = -1;
static bool lastWiFiConnected = false;
static bool lastBleConnection = false;
static bool lastWiFiEnabled = false;
static bool lastBleEnabled = false;
static bool wifiEnabled = false;
static bool bleEnabled = false;
static bool wifiAutoConnecting = false;
static bool wifiManualConnecting = false;
static uint32_t wifiAutoStarted = 0;
static void wifiAbortPending(); // also wipes plaintext password from RAM

// The new theme is a HOME view, not a competing eighth application.
// One app scheduler, one GT911 reader, one BLE manager, one display owner.
static bool homeWorld = true;
static bool worldReady = false;
static bool worldEntered = false;
// Never execute the expensive World -> Apps redraw inside GT911 gesture handling.
// A touch requests the change; the main loop applies it after finger release.
static bool homeTransitionPending = false;
static bool homeTransitionToWorld = true;
static int lastWorldWeather = -999;
static bool lastWorldMusic = false;
// Declare this before renderHome() / setHomeWorld(), which reset its momentum.
static float launcherVelocity = 0.0f; // pixels per 25ms frame
// RainbowTouch settings are a page inside the existing OS Control Center.
// They do not register an extra app, screen driver or touch reader.
static bool touchSettingsOpen = false;
static bool touchCalibrating = false;
static uint8_t touchCalStep = 0;
static int touchCalSumError = 0;
static bool touchCalTryAgain = false;
static constexpr int TOUCH_CAL_POINTS[5][2] = {
  {110, 157}, {370, 157}, {240, 266}, {110, 371}, {370, 371}
};

// Wi-Fi passwords are entered on-device. Only the last SUCCESSFULLY joined
// network is stored (one explicit Preferences record); none is hardcoded.
// Turning Wi-Fi off is temporary and does not erase that saved network.
static void disableWiFi() {
  wifiAutoConnecting=false;
  wifiManualConnecting=false;
  wifiAbortPending();
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(true,false);
  WiFi.mode(WIFI_OFF);
  wifiEnabled=false;
  panelDirty=true;
}

static void enableBLE(bool on) {
  Phone::setEnabled(on);
  bleEnabled = Phone::isEnabled();
  panelDirty = true;
}

static bool hasWiFi() { return wifiEnabled && WiFi.status() == WL_CONNECTED; }

static uint16_t mix565(uint16_t a, uint16_t b, float t) {
  const int ar=(a>>11)&31, ag=(a>>5)&63, ab=a&31;
  const int br=(b>>11)&31, bg=(b>>5)&63, bb=b&31;
  int r=ar+(int)((br-ar)*t), g=ag+(int)((bg-ag)*t), bl=ab+(int)((bb-ab)*t);
  return (uint16_t)((r<<11)|(g<<5)|bl);
}

static void gradient(Arduino_GFX *d, int y, int h, uint16_t start, uint16_t end) {
  for (int i=0; i<h; ++i)
    d->drawFastHLine(0, y+i, 480, mix565(start,end,(float)i/(h ? h : 1)));
}

static void textAt(Arduino_GFX *d, int x, int y, int scale,
                   uint16_t color, const char *s) {
  d->setTextWrap(false);
  d->setCursor(x, y);
  d->setTextSize(scale);
  d->setTextColor(color);
  d->print(s);
}

static void nowStrings(char *smallTime, size_t smallLen,
                       char *dateStr, size_t dateLen,
                       char *fullTime, size_t fullLen) {
  struct timeval tv; gettimeofday(&tv, nullptr);
  struct tm t; localtime_r(&tv.tv_sec, &t);
  strftime(smallTime, smallLen, "%H:%M", &t);
  strftime(fullTime, fullLen, "%H:%M:%S", &t);
  strftime(dateStr, dateLen, "%a %d %b %Y", &t);
}

static void drawWiFiIcon(Arduino_GFX *d, int cx, int cy, uint16_t color) {
  d->drawCircle(cx, cy+2, 3, color);
  for (int off=-2; off<=2; off+=2) {
    d->drawLine(cx-10, cy-1+off, cx, cy-7+off, color);
    d->drawLine(cx, cy-7+off, cx+10, cy-1+off, color);
  }
  d->fillCircle(cx, cy+5, 2, color);
}

static void drawBLEIcon(Arduino_GFX *d, int cx, int cy, uint16_t color) {
  d->drawFastVLine(cx,cy-15,30,color);
  d->drawLine(cx-8,cy-9,cx+8,cy+6,color);
  d->drawLine(cx+8,cy+6,cx,cy+15,color);
  d->drawLine(cx-8,cy+9,cx+8,cy-6,color);
  d->drawLine(cx+8,cy-6,cx,cy-15,color);
}

static void drawHomeIcon(Arduino_GFX *d, int x, int y) {
  d->fillRoundRect(x,y,42,34,10,0x294D);
  d->drawLine(x+10,y+17,x+21,y+8,TEXT);
  d->drawLine(x+21,y+8,x+32,y+17,TEXT);
  d->drawRect(x+13,y+17,16,12,TEXT);
  d->fillRect(x+19,y+21,5,8,TEXT);
}

static void drawStatus(bool showHome, Arduino_GFX *d=nullptr) {
  if (!d) d=lcd;
  d->fillRect(0,0,480,48,0x0844);
  d->drawFastHLine(0,47,480,0x212A);
  char t[12],date[32],full[16]; nowStrings(t,sizeof(t),date,sizeof(date),full,sizeof(full));
  textAt(d,18,14,2,TEXT,t);
  textAt(d,100,19,1,MUTED,date);
  drawWiFiIcon(d,326,24,hasWiFi()?MINT:MUTED);
  drawBLEIcon(d,365,24,Phone::isConnected()?MINT:(bleEnabled?ACCENT:MUTED));
  if (RainbowTouch::engine.mode()!=RainbowTouch::NORMAL)
    textAt(d,290,21,1,MINT,"SENSE");
  if (showHome) drawHomeIcon(d,431,7);
  else {
    d->fillRoundRect(397,8,79,32,10,0x294D);
    d->drawRoundRect(397,8,79,32,10,0x5297);
    textAt(d,410,20,1,TEXT,!worldReady ? "APPS" : (homeWorld ? "APPS >" : "WORLD >"));
  }
}

// App registration: add another row/ID to launch a future app.
struct AppInfo { AppId id; const char *name; const char *tag; uint16_t accent; };
static const AppInfo APPS[] = {
  {APP_CLOCK,  "TACTIVA", "ANALOG CLOCK", ACCENT},
  {APP_GAME,   "PIXEL",   "HOPPER PLUS", MINT},
  {APP_WEATHER,"SKYCAST", "LONDON WEATHER", GOLD},
  {APP_PHONE,  "iPHONE",  "NOTIFICATIONS", PINK},
  {APP_CALC,   "PULSE",   "CALCULATOR", 0xF53F},
  {APP_INK,    "INKPAD",  "DRAWING STUDIO", 0x5E9F},
  {APP_MUSIC,  "SOUNDWAVE", "MUSIC REMOTE", 0xC49F},
  {APP_STUDY,  "STUDY", "50-POINT TOUCH TEST", 0x55FF},
  {APP_FINDER, "FINDER", "PHONE PROXIMITY", 0x5D9F}
};
static constexpr int APP_COUNT = sizeof(APPS)/sizeof(APPS[0]);
// Cards scroll in a 440px viewport; scroll maximum grows with app count.
static constexpr int CARD_X = 28, CARD_Y = 175;
static constexpr int CARD_W = 198, CARD_H = 219, CARD_STEP = 216;
static constexpr int CARD_VIEW_LEFT = 20, CARD_VIEW_RIGHT = 460;
static constexpr int CARD_VIEW_TOP = 170, CARD_VIEW_BOTTOM = 412;
static constexpr int SCROLL_MAX = CARD_X + (APP_COUNT-1)*CARD_STEP + CARD_W + 28 - 480;
static int launcherScroll = 0;
static bool launcherNeedsPaint = false;
static uint32_t launcherPaintAt = 0;

static void drawCard(Arduino_GFX *d, int x, int y, AppInfo a) {
  d->fillRoundRect(x+3,y+7,198,225,21,0x0021);
  d->fillRoundRect(x,y,198,225,20,0x214C);
  d->drawRoundRect(x,y,198,225,20,0x4B55);
  d->fillRoundRect(x+15,y+14,168,132,20,0x0844);
  if (a.id==APP_CLOCK) {
    d->drawCircle(x+99,y+79,50,a.accent);
    d->drawCircle(x+99,y+79,46,0xAD5B);
    for(int i=0;i<12;i++) {
      float v=i*6.2831853f/12;
      int x1=x+99+(int)(sinf(v)*39),y1=y+79-(int)(cosf(v)*39);
      int x2=x+99+(int)(sinf(v)*45),y2=y+79-(int)(cosf(v)*45);
      d->drawLine(x1,y1,x2,y2,Watch::dialColor(i));
    }
    d->drawLine(x+99,y+79,x+76,y+56,0xBF7F);
    d->drawLine(x+99,y+79,x+123,y+101,0xBF7F);
    d->drawLine(x+99,y+79,x+137,y+64,PINK);
    d->fillCircle(x+99,y+79,5,TEXT);
  } else if (a.id == APP_GAME) {
    d->fillRoundRect(x+38,y+53,122,74,13,0x5EAB);
    d->fillRect(x+48,y+112,106,15,0x354D);
    d->fillRect(x+75,y+72,47,15,0xF800);
    d->fillRect(x+68,y+87,57,17,0xFD20);
    d->fillRect(x+78,y+104,17,13,0x001F);
    d->fillRect(x+107,y+104,17,13,0x001F);
    d->fillCircle(x+150,y+63,12,GOLD);
    d->drawCircle(x+150,y+63,12,TEXT);
  } else if (a.id == APP_WEATHER) {
    d->fillRoundRect(x+16,y+17,166,124,18,0x112B);
    d->fillCircle(x+73,y+67,31,GOLD);
    for(int n=0;n<8;n++) {
      float r=n*6.283185f/8;
      d->drawLine(x+73+(int)(sinf(r)*35),y+67-(int)(cosf(r)*35),
                  x+73+(int)(sinf(r)*43),y+67-(int)(cosf(r)*43),GOLD);
    }
    d->fillCircle(x+113,y+93,24,0xCF7D);
    d->fillCircle(x+91,y+104,18,0xCF7D);
    d->fillCircle(x+137,y+105,19,0xCF7D);
    d->fillRoundRect(x+78,y+100,78,20,10,0xCF7D);
    for(int n=0;n<3;n++)
      d->drawLine(x+92+n*24,y+123,x+85+n*24,y+134,0x66FF);
  } else if (a.id == APP_CALC) {
    // PulseCalc icon: miniature calculator with four columns of keys.
    d->fillRoundRect(x+43,y+19,112,121,15,0xF53F);
    d->fillRoundRect(x+52,y+28,94,36,9,0xFFF1);
    d->setTextColor(0x600C);
    d->setTextSize(2);
    d->setCursor(x+107,y+38); d->print("24");
    for (int r=0;r<3;++r) for(int c=0;c<4;++c) {
      uint16_t kc=(c==3)?0x800F:0xFFFF;
      d->fillRoundRect(x+53+c*24,y+70+r*21,20,17,5,kc);
    }
    d->fillCircle(x+138,y+119,4,0xF53F);
  } else if (a.id == APP_INK) {
    // Paint palette and a pencil drawn using GFX only; no bitmap memory needed.
    d->fillRoundRect(x+22,y+25,154,111,18,0xFFFF);
    d->drawRoundRect(x+22,y+25,154,111,18,0x4B55);
    d->drawLine(x+56,y+101,x+132,y+43,0xF34E);
    d->drawLine(x+57,y+105,x+136,y+49,0x7DDF);
    d->drawLine(x+54,y+98,x+91,y+54,0x063F);
    d->fillCircle(x+54,y+96,12,0xFBA0);
    d->fillCircle(x+105,y+101,10,0x4E9D);
    d->fillCircle(x+138,y+88,11,0xFE08);
    d->fillRoundRect(x+114,y+61,37,9,4,0xFC44);
    d->fillTriangle(x+114,y+61,x+103,y+70,x+114,y+70,0x62A3);
  } else if (a.id == APP_MUSIC) {
    // Spinning record with two music notes: pure GFX primitives.
    d->fillRoundRect(x+22,y+18,154,122,18,0x2129);
    d->fillCircle(x+95,y+79,53,0x8C5B);
    d->fillCircle(x+95,y+79,45,0x214C);
    d->drawCircle(x+95,y+79,34,0xC49F);
    d->drawCircle(x+95,y+79,25,0x6B36);
    d->fillCircle(x+95,y+79,12,0xF51D);
    d->fillCircle(x+95,y+79,4,0xFFFF);
    d->drawFastVLine(x+148,y+46,46,0xC49F);
    d->fillCircle(x+142,y+93,8,0xF51D);
  } else if (a.id == APP_FINDER) {
    // Two symbolic BLE proximity dots and a signal trail.
    d->fillRoundRect(x+20,y+20,157,118,18,0x112B);
    d->drawFastHLine(x+38,y+82,121,0x63BB);
    d->fillCircle(x+53,y+82,17,0x669F);
    d->drawCircle(x+53,y+82,21,0xFFFF);
    d->fillCircle(x+139,y+82,17,0x366B);
    d->drawCircle(x+139,y+82,21,0xFFFF);
    for(int r=32;r<61;r+=12) d->drawCircle(x+53,y+82,r,0x396C);
    d->fillRoundRect(x+85,y+117,34,7,3,0x5D9F);
  } else if (a.id == APP_STUDY) {
    // Simple research target and miniature result bars (no image asset).
    d->fillRoundRect(x+19,y+15,160,126,18,0x112B);
    d->drawCircle(x+99,y+70,43,0x55FF);
    d->drawCircle(x+99,y+70,21,0x55FF);
    d->drawFastHLine(x+80,y+70,38,0xFFFF);
    d->drawFastVLine(x+99,y+51,38,0xFFFF);
    d->fillCircle(x+99,y+70,4,0x55FF);
    d->fillRoundRect(x+39,y+120,40,7,3,0x366B);
    d->fillRoundRect(x+83,y+120,28,7,3,0xFE00);
    d->fillRoundRect(x+115,y+120,18,7,3,0xF9C8);
  } else if (a.id == APP_PHONE) {
    // A message bubble and a notification counter icon.
    d->fillRoundRect(x+23,y+33,150,92,22,0x3331);
    d->fillRoundRect(x+34,y+44,128,63,15,0xFFFF);
    d->fillTriangle(x+53,y+101,x+53,y+119,x+81,y+104,0xFFFF);
    d->fillCircle(x+140,y+51,14,a.accent);
    d->fillCircle(x+72,y+66,5,0x3331);
    d->fillCircle(x+94,y+66,5,0x3331);
    d->fillCircle(x+116,y+66,5,0x3331);
  }
  textAt(d,x+20,y+164,3,TEXT,a.name);
  textAt(d,x+20,y+201,1,MUTED,a.tag);
  d->fillRoundRect(x+160,y+193,21,19,8,a.accent);
  textAt(d,x+167,y+198,1,BG,">");
}

// Rebuild only the launcher rows when scrolling; keep status and greeting
// untouched on the LCD to avoid full-frame flashes.
static void drawLauncherRows(Arduino_GFX *d) {
  for(int y=CARD_VIEW_TOP;y<CARD_VIEW_BOTTOM;y++) {
    d->drawFastHLine(0,y,480,mix565(0x0843,0x210B,(float)y/480.0f));
    if ((y & 31) == 0) yield();  // let RTOS/watchdog run during full launcher paint
  }
  for(int i=0;i<APP_COUNT;i++) {
    int x=CARD_X+i*CARD_STEP-launcherScroll;
    if(x+CARD_W>=CARD_VIEW_LEFT && x<=CARD_VIEW_RIGHT) {
      drawCard(d,x,CARD_Y,APPS[i]);
      yield(); // card shapes can be expensive on a PSRAM-backed canvas
    }
  }
  // Clip the edges of the horizontal carousel.
  for(int y=CARD_VIEW_TOP;y<CARD_VIEW_BOTTOM;y++) {
    const uint16_t bg=mix565(0x0843,0x210B,(float)y/480.0f);
    d->drawFastHLine(0,y,CARD_VIEW_LEFT,bg);
    d->drawFastHLine(CARD_VIEW_RIGHT,y,480-CARD_VIEW_RIGHT,bg);
    if ((y & 63) == 0) yield();
  }
}

static int scrollFromTrackX(int x) {
  const int content = CARD_X + (APP_COUNT-1)*CARD_STEP + CARD_W + 28;
  const int thumb = max(74, 320*440/content);
  return constrain((x - 80 - thumb/2)*SCROLL_MAX/(320-thumb), 0, SCROLL_MAX);
}
static void drawScrollIndicator(Arduino_GFX *d);

static void paintLauncherStrip() {
  if(activeApp!=APP_HOME || drawerCreated) return;
  drawLauncherRows(panelCanvas);
  drawScrollIndicator(panelCanvas);
  uint16_t *buff=panelCanvas->getFramebuffer();
  lcd->draw16bitRGBBitmap(0,CARD_VIEW_TOP,
      buff+(size_t)CARD_VIEW_TOP*480,480,265);
  launcherNeedsPaint=false;
  launcherPaintAt=millis();
}

static void drawScrollIndicator(Arduino_GFX *d) {
  const int y=418;
  // Undo previous indicator and draw the real scrollbar (not decoration).
  for(int r=y-2;r<y+13;r++)
    d->drawFastHLine(0,r,480,mix565(0x0843,0x210B,(float)r/480.0f));
  d->fillRoundRect(80,y,320,7,3,0x2A4D);
  const int track=320, thumb=max(74, (320*440)/(CARD_X+(APP_COUNT-1)*CARD_STEP+CARD_W+28));
  const int pos=SCROLL_MAX>0?launcherScroll*(track-thumb)/SCROLL_MAX:0;
  d->fillRoundRect(80+pos,y,thumb,7,3,0x869F);
}

// Small self-drawn animated tiger: no PNG/GIF/font or extra library needed.
// The patch never reaches the top 48-pixel OS status bar or the app cards.
static constexpr int TIGER_X=340, TIGER_Y=49, TIGER_W=140, TIGER_H=120;
static uint16_t *tigerPatch = nullptr; // ~33 KiB PSRAM, tightly packed for blit
static uint32_t tigerLastFrame=0;
static void drawTiger(Arduino_GFX *d, uint32_t tick) {
  // Restore the *exact* launcher gradient behind the animation.
  for (int y=TIGER_Y; y<TIGER_Y+TIGER_H; ++y)
    d->drawFastHLine(TIGER_X,y,TIGER_W,mix565(0x0843,0x210B,(float)y/480.0f));
  d->drawCircle(416,107,55,0x3A31);
  float phase=(tick%2100)*6.2831853f/2100.0f;
  int bob=(int)lroundf(2.0f*sinf(phase));
  int pawX=458+(int)lroundf(5*sinf(phase));
  int pawY=84+(int)lroundf(13*sinf(phase));
  // Curled tail and orange body.
  d->drawLine(380,145,370,136,0xFC42);
  d->drawLine(379,146,369,137,0xFC42);
  d->fillCircle(369,134,6,0xFC42);
  d->fillRoundRect(392,120+bob,54,42,18,0xFC42);
  d->fillRoundRect(403,138+bob,29,20,10,0xFFE4);
  // Waving right arm, animated about the shoulder.
  for(int offset=-3;offset<=3;++offset)
    d->drawLine(440+offset,126+bob,pawX+offset,pawY,0xFC42);
  d->fillCircle(pawX,pawY,9,0xFC42);
  d->fillCircle(pawX-3,pawY-1,2,0xFFE4);
  d->fillCircle(pawX+3,pawY-2,2,0xFFE4);
  // Tiger ears, face and cheek fluff.
  d->fillTriangle(389,80+bob,397,59+bob,409,78+bob,0xFC42);
  d->fillTriangle(427,77+bob,441,57+bob,447,86+bob,0xFC42);
  d->fillTriangle(394,77+bob,398,67+bob,404,77+bob,0xF2BB);
  d->fillTriangle(435,76+bob,440,66+bob,442,80+bob,0xF2BB);
  d->fillCircle(418,100+bob,31,0xFD23);
  // Stripes.
  d->fillTriangle(412,70+bob,417,85+bob,420,70+bob,0x5A44);
  d->fillTriangle(397,88+bob,407,92+bob,396,95+bob,0x5A44);
  d->fillTriangle(438,87+bob,430,93+bob,440,96+bob,0x5A44);
  d->fillTriangle(390,105+bob,401,105+bob,397,111+bob,0x5A44);
  d->fillTriangle(445,105+bob,434,105+bob,439,111+bob,0x5A44);
  // Nose, smiling muzzle, eyes that blink every ~4.5 seconds.
  d->fillCircle(408,116+bob,10,0xFFE5);
  d->fillCircle(427,116+bob,10,0xFFE5);
  bool blinking=(tick%4500)>=4330;
  if(blinking) {
    d->drawFastHLine(401,99+bob,9,0x2124);
    d->drawFastHLine(426,99+bob,9,0x2124);
  } else {
    d->fillCircle(405,99+bob,3,0x2124);
    d->fillCircle(430,99+bob,3,0x2124);
    d->drawPixel(406,98+bob,0xFFFF);
    d->drawPixel(431,98+bob,0xFFFF);
  }
  d->fillTriangle(413,113+bob,422,113+bob,418,119+bob,0xF211);
  d->drawLine(418,119+bob,418,123+bob,0x4A25);
  d->drawLine(418,123+bob,413,125+bob,0x4A25);
  d->drawLine(418,123+bob,423,125+bob,0x4A25);
  d->drawLine(400,119+bob,386,116+bob,0x5A44);
  d->drawLine(401,124+bob,389,125+bob,0x5A44);
  d->drawLine(435,119+bob,450,116+bob,0x5A44);
  d->drawLine(435,124+bob,448,126+bob,0x5A44);
  // Little non-waving arm.
  d->fillCircle(394,143+bob,9,0xFC42);
}

static void tickTiger() {
  if(activeApp!=APP_HOME || (homeWorld && worldReady) || drawerCreated || panelH>0 || panelTarget>0 ||
     !tigerPatch || !panelCanvas) return;
  const uint32_t now=millis();
  if ((uint32_t)(now-tigerLastFrame)<55) return; // ~18 FPS small rectangle
  tigerLastFrame=now;
  drawTiger(panelCanvas,now);
  uint16_t *src=panelCanvas->getFramebuffer();
  if(!src) return;
  for(int row=0;row<TIGER_H;++row)
    memcpy(tigerPatch+(size_t)row*TIGER_W,
           src+(size_t)(TIGER_Y+row)*480+TIGER_X,
           TIGER_W*sizeof(uint16_t));
  lcd->draw16bitRGBBitmap(TIGER_X,TIGER_Y,tigerPatch,TIGER_W,TIGER_H);
}

static void renderHome() {
  if (!panelCanvas) return;
  Skycast::setWorldCacheWanted(homeWorld && worldReady);
  // WORLD is the default PocketWorld theme. It owns only the shared HOME canvas.
  // Draw below y=48; shell status and top navigation are redrawn afterwards.
  if (homeWorld && worldReady) {
    if (!worldEntered) { pocketWorld.enter(); worldEntered=true; }
    else pocketWorld.redraw();
    drawStatus(false,panelCanvas);
    lcd->draw16bitRGBBitmap(0,0,panelCanvas->getFramebuffer(),480,480);
    launcherNeedsPaint=false;
    launcherVelocity=0.0f;
    return;
  }
  if (worldEntered) { pocketWorld.leave(); worldEntered=false; }
  Arduino_GFX *d=panelCanvas;
  gradient(d,0,480,0x0843,0x210B);
  yield(); // one full 480x480 canvas clear on PSRAM can take time
  drawTiger(d,millis());
  textAt(d,25,77,3,TEXT,"TACTIVA OS");
  textAt(d,26,116,1,MUTED,"YOUR APPS  /  SWIPE LEFT OR RIGHT");
  drawLauncherRows(d);
  yield();
  drawScrollIndicator(d);
  textAt(d,88,448,1,0xB59C,"SWIPE DOWN FROM TOP FOR CONTROLS");
  d->fillRoundRect(201,468,78,5,2,0x7B9F);
  drawStatus(false,d);
  lcd->draw16bitRGBBitmap(0,0,panelCanvas->getFramebuffer(),480,480);
  launcherNeedsPaint=false;
  launcherPaintAt=millis();
}

// Called by the top-bar button and the World EXIT button. Only REQUESTS
// navigation: no flash I/O, massive redraw, or driver transfer in a touch event.
static void setHomeWorld(bool on) {
  if (activeApp != APP_HOME) return;
  homeTransitionToWorld = on && worldReady;
  homeTransitionPending = true;
  launcherVelocity=0.0f;
  launcherNeedsPaint=false;
}

static bool noHomeFingerActive();  // implementation below shared gesture state
static void processHomeTransition() {
  if (!homeTransitionPending || activeApp != APP_HOME || !noHomeFingerActive() ||
      drawerCreated || panelH != 0 || panelTarget != 0) return;
  homeTransitionPending = false;
  if (homeWorld == homeTransitionToWorld) return;
  const uint32_t start = millis();
  Serial.printf("[HOME] transition %s -> %s; heap=%u PSRAM=%u\n",
                homeWorld ? "World" : "Apps",
                homeTransitionToWorld ? "World" : "Apps",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  // World keeps its latest state in RAM. NVS writes are deferred to an idle
  // tick, never performed together with the launcher redraw.
  if (worldEntered && !homeTransitionToWorld) {
    pocketWorld.touchCancel();
    pocketWorld.leave();
    worldEntered = false;
  }
  homeWorld = homeTransitionToWorld;
  renderHome();
  Serial.printf("[HOME] transition complete in %lu ms; heap=%u PSRAM=%u\n",
                (unsigned long)(millis()-start),
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
}

static void drawTouchPanel() {
  Arduino_GFX *p = panelCanvas;
  gradient(p,0,480,0x0844,0x210B);
  p->fillRoundRect(195,9,90,5,2,0x8C51);
  textAt(p,24,34,2,TEXT,"TACTIVA SENSE");
  p->fillRoundRect(382,18,78,45,12,0x294D);
  p->drawRoundRect(382,18,78,45,12,EDGE);
  textAt(p,399,37,1,TEXT,"BACK <");

  if (touchCalibrating) {
    textAt(p,30,85,2,TEXT,"TOUCH CALIBRATION");
    textAt(p,30,117,1,MUTED,"TAP THE CENTER OF EACH CROSS");
    textAt(p,30,132,1,MUTED,"5 TARGETS  /  NO NETWORK REQUIRED");
    const int x=TOUCH_CAL_POINTS[touchCalStep][0];
    const int y=TOUCH_CAL_POINTS[touchCalStep][1];
    p->drawCircle(x,y,28,0x6E9F);
    p->drawCircle(x,y,17,MINT);
    p->drawFastHLine(x-25,y,50,TEXT);
    p->drawFastVLine(x,y-25,50,TEXT);
    p->fillCircle(x,y,4,GOLD);
    char msg[40];
    snprintf(msg,sizeof(msg),"TARGET %u / 5",(unsigned)(touchCalStep+1));
    textAt(p,153,435,2,TEXT,msg);
    if(touchCalTryAgain) textAt(p,147,145,1,GOLD,"TRY CLOSER TO THE CROSS");
    p->fillRoundRect(25,449,430,29,9,0x298F);
    textAt(p,192,459,1,TEXT,"CANCEL");
    return;
  }

  textAt(p,28,76,1,MUTED,"CHOOSE AN INPUT PROFILE");
  const char *labels[4] = {"NORMAL","STEADY","LARGE TARGETS","PRECISION"};
  const char *descs[4] = {"Original Tactiva touch behaviour",
    "Fewer accidental swipes and tap drift",
    "Taller PulseCalc keys, bigger app targets",
    "Deliberate holds; fewer accidental taps"};
  for(int i=0;i<4;++i) {
    int y=94+i*58;
    bool chosen=(int)RainbowTouch::engine.mode()==i;
    p->fillRoundRect(25,y,430,53,12,chosen?0x2BAE:0x212A);
    p->drawRoundRect(25,y,430,53,12,chosen?MINT:EDGE);
    textAt(p,44,y+7,2,TEXT,labels[i]);
    textAt(p,44,y+34,1,MUTED,descs[i]);
    if(chosen) textAt(p,408,y+17,2,MINT,"*");
  }
  char msg[60];
  snprintf(msg,sizeof(msg),"CALIBRATION: %d px average offset",
           RainbowTouch::engine.calibrationError());
  textAt(p,29,333,1,MUTED,msg);
  p->fillRoundRect(25,350,205,56,14,0x294D);
  p->drawRoundRect(25,350,205,56,14,0x52D5);
  textAt(p,65,369,2,TEXT,"CALIBRATE");
  p->fillRoundRect(248,350,207,56,14,0x294D);
  p->drawRoundRect(248,350,207,56,14,EDGE);
  textAt(p,294,370,2,TEXT,"RESET");
  p->fillRoundRect(44,416,392,59,17,0x298F);
  p->drawRoundRect(44,416,392,59,17,0x52D5);
  textAt(p,119,437,2,TEXT,"BACK TO CONTROLS");
}

// ===== Wi-Fi picker and classic Nokia multi-tap password keyboard =====
enum WifiPage:uint8_t { NETPAGE_NONE, NETPAGE_LIST, NETPAGE_PASSWORD, NETPAGE_CONNECTING, NETPAGE_CONNECTED };
// Reuse the WiFi library scan buffer; don't allocate a second SSID list.
static WifiPage wifiPage=NETPAGE_NONE;
static int16_t wifiNetworkCount=0,wifiListOffset=0;
static bool wifiScanning=false;
static uint32_t wifiScanStarted=0,wifiConnectStarted=0;
static String wifiSelection,wifiError;
static NokiaKeypad wifiKeypad;
static bool wifiNtpStarted=false;
static bool wifiPasswordVisible=false;  // closed-eye by default
static bool wifiSelectionSecured=false;
static LastWiFi::Record wifiPendingRecord={};
static bool wifiPendingValid=false;

static void wifiAbortPending() {
  LastWiFi::wipe(wifiPendingRecord);
  wifiPendingValid=false;
  wifiKeypad.clear();
  wifiPasswordVisible=false;
}

static bool wifiLoadLast(LastWiFi::Record &out) {
  LastWiFi::wipe(out);
  Preferences prefs;
  if (!prefs.begin("tactiva_wifi",true)) return false;
  const bool sizeOk=prefs.getBytesLength("last")==sizeof(out);
  const size_t got=sizeOk?prefs.getBytes("last",&out,sizeof(out)):0;
  prefs.end();
  if (got!=sizeof(out) || !LastWiFi::valid(out)) {
    LastWiFi::wipe(out);
    return false;
  }
  return true;
}

static bool wifiRememberLast(const LastWiFi::Record &candidate) {
  if (!LastWiFi::valid(candidate)) return false;
  Preferences prefs;
  if (!prefs.begin("tactiva_wifi",false)) return false;
  // Avoid flash wear if the same network is already saved.
  LastWiFi::Record previous={};
  const bool havePrevious=prefs.getBytesLength("last")==sizeof(previous) &&
       prefs.getBytes("last",&previous,sizeof(previous))==sizeof(previous);
  const bool unchanged=havePrevious && LastWiFi::equal(previous,candidate);
  LastWiFi::wipe(previous);
  const bool ok=unchanged || prefs.putBytes("last",&candidate,sizeof(candidate))==sizeof(candidate);
  prefs.end();
  return ok;
}

static void wifiConnectSavedAtBoot() {
  LastWiFi::Record saved={};
  if (!wifiLoadLast(saved)) return;
  WiFi.setAutoReconnect(false); // avoid reconnect attempts racing our startup status check
  WiFi.mode(WIFI_STA);
  if (saved.secured) WiFi.begin(saved.ssid,saved.password);
  else WiFi.begin(saved.ssid);
  wifiEnabled=true;
  wifiAutoConnecting=true;
  wifiAutoStarted=millis();
  Serial.println("[Wi-Fi] Trying last saved network (password hidden)");
  LastWiFi::wipe(saved);
}

static void refreshWiFiList() {
  // The user chose manual network selection: cancel any boot auto-join first.
  if (wifiAutoConnecting || wifiManualConnecting) {
    wifiAutoConnecting=false;
    wifiManualConnecting=false;
    WiFi.disconnect(false,false);
    wifiAbortPending();
  }
  wifiNetworkCount=0;
  wifiListOffset=0;
  wifiError="";
  wifiPage=NETPAGE_LIST;
  wifiEnabled=true;
  // WPA station scanning is asynchronous: no blocking delays in the UI loop.
  WiFi.mode(WIFI_STA);
  WiFi.scanDelete();
  const int16_t started=WiFi.scanNetworks(true,false,false,180);
  wifiScanning=(started==WIFI_SCAN_RUNNING);
  wifiScanStarted=millis();
  if(!wifiScanning) wifiError="Cannot start scan. Tap RESCAN.";
  panelDirty=true;
}
static void wifiStartConnection() {
  if(wifiSelection.isEmpty()) {wifiError="Select a network first";return;}
  LastWiFi::wipe(wifiPendingRecord);
  wifiPendingValid=false;
  // Keep the submitted passphrase only in RAM until connection succeeds or fails.
  if (!LastWiFi::make(wifiPendingRecord,wifiSelection.c_str(),
                      wifiKeypad.value(),wifiSelectionSecured)) {
    wifiError="Invalid Wi-Fi password or network";
    return;
  }
  wifiPendingValid=true;
  wifiAutoConnecting=false;
  wifiManualConnecting=true;
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false,false);
  WiFi.mode(WIFI_STA);
  // The SSID is already copied; release scan memory before joining.
  WiFi.scanDelete();
  if (wifiPendingRecord.secured) WiFi.begin(wifiPendingRecord.ssid,wifiPendingRecord.password);
  else WiFi.begin(wifiPendingRecord.ssid);
  wifiKeypad.clear(); // wipe entry immediately; candidate stays in RAM until success/failure
  wifiPasswordVisible=false;
  wifiEnabled=true;
  wifiPage=NETPAGE_CONNECTING;
  wifiError="";
  wifiConnectStarted=millis();
  wifiNtpStarted=false;
  panelDirty=true;
}
static void wifiSelectNetwork(int index) {
  if(index<0||index>=wifiNetworkCount)return;
  wifiSelection=WiFi.SSID(index);
  const wifi_auth_mode_t auth=WiFi.encryptionType(index);
  const bool secured=auth!=WIFI_AUTH_OPEN;
  if(wifiSelection.isEmpty()) {wifiError="Hidden network cannot be selected";return;}
  if(auth==WIFI_AUTH_WEP || auth==WIFI_AUTH_WPA2_ENTERPRISE) {
    wifiError="WEP/Enterprise login not supported";
    return;
  }
  wifiAbortPending();
  wifiSelectionSecured=secured;
  wifiError="";
  if(secured)wifiPage=NETPAGE_PASSWORD;
  else wifiStartConnection();
  panelDirty=true;
}
static void wifiTick() {
  if(wifiScanning) {
    const int16_t n=WiFi.scanComplete();
    if(n>=0) {
      wifiScanning=false;
      wifiNetworkCount=n; // All visible scan results, paginated in groups of five.
      // Retain WiFi's scan buffer for the list; free it on connect/rescan.
      if(!wifiNetworkCount)wifiError="No networks found. Tap RESCAN.";
      panelDirty=true;
    } else if(n==WIFI_SCAN_FAILED || millis()-wifiScanStarted>17000u) {
      wifiScanning=false;
      WiFi.scanDelete();
      wifiError="Scan failed. Tap RESCAN.";
      panelDirty=true;
    }
  }
  if(wifiAutoConnecting) {
    if(WiFi.status()==WL_CONNECTED) {
      wifiAutoConnecting=false;
      WiFi.setAutoReconnect(true);
      Serial.println("[Wi-Fi] Reconnected to saved network");
      panelDirty=true;
    } else if((uint32_t)(millis()-wifiAutoStarted)>20000u) {
      wifiAutoConnecting=false;
      WiFi.disconnect(false,false);
      Serial.println("[Wi-Fi] Saved network unavailable; choose Wi-Fi from Control Center");
      panelDirty=true;
    }
  }
  if(wifiManualConnecting) {
    // Do not save a new SSID based on a transient 'connected' status from the old AP.
    if(WiFi.status()==WL_CONNECTED && wifiPendingValid &&
       WiFi.SSID()==wifiPendingRecord.ssid) {
      wifiManualConnecting=false;
      // Continue to save even if the user closed Control Center while connecting.
      if (wifiPage==NETPAGE_CONNECTING) wifiPage=NETPAGE_CONNECTED;
      wifiError="";
      if (wifiPendingValid && !wifiRememberLast(wifiPendingRecord))
        wifiError="Connected, but Wi-Fi memory failed";
      wifiAbortPending();
      WiFi.setAutoReconnect(true);
      panelDirty=true;
    } else if((uint32_t)(millis()-wifiConnectStarted)>18000u) {
      wifiManualConnecting=false;
      WiFi.disconnect(false,false);
      wifiAbortPending();  // failed password is NEVER saved
      if (wifiPage==NETPAGE_CONNECTING) refreshWiFiList();
      wifiError="Connection failed. Check password.";
      panelDirty=true;
    }
  }
  if(wifiEnabled && WiFi.status()==WL_CONNECTED && !wifiNtpStarted) {
    wifiNtpStarted=true;
    configTzTime(TIME_ZONE,"pool.ntp.org","time.google.com","time.cloudflare.com");
  }
  if(WiFi.status()!=WL_CONNECTED) wifiNtpStarted=false;
}
static void wifiTitle(Arduino_GFX *p,const char *label) {
  gradient(p,0,480,0x0844,0x210B);
  p->fillRoundRect(14,16,452,67,17,0x214E);
  textAt(p,28,33,2,TEXT,"Wi-Fi  /  TACTIVA");
  textAt(p,28,64,1,MUTED,label);
  p->fillRoundRect(386,28,66,38,9,0x3A31);
  textAt(p,399,42,1,TEXT,"BACK");
}
static void drawWiFiPanel() {
  Arduino_GFX *p=panelCanvas;
  if(wifiPage==NETPAGE_LIST) {
    wifiTitle(p,"AVAILABLE 2.4 GHz NETWORKS");
    if(wifiScanning) {
      textAt(p,44,133,2,ACCENT,"SCANNING...");
      textAt(p,44,169,1,MUTED,"Please keep the drawer open.");
    } else if(wifiNetworkCount==0) {
      textAt(p,36,138,2,GOLD,"NO NETWORKS");
      textAt(p,36,180,1,MUTED,wifiError.c_str());
    } else {
      char msg[62];
      snprintf(msg,sizeof(msg),"%u visible  /  page %u",(unsigned)wifiNetworkCount,
               (unsigned)(wifiListOffset/5+1));
      textAt(p,29,103,1,MUTED,msg);
      for(int row=0;row<5;row++) {
        int i=wifiListOffset+row;
        if(i>=wifiNetworkCount)break;
        int y=125+row*52;
        p->fillRoundRect(25,y,430,46,10,0x294D);
        const String ssid=WiFi.SSID(i);
        const String label=ssid.length()>24?ssid.substring(0,21)+"...":ssid;
        textAt(p,39,y+7,2,TEXT,label.c_str());
        snprintf(msg,sizeof(msg),"%s  %d dBm",
                 WiFi.encryptionType(i)!=WIFI_AUTH_OPEN?"LOCK":"OPEN",
                 (int)WiFi.RSSI(i));
        textAt(p,40,y+30,1,MUTED,msg);
      }
      if(wifiError.length())textAt(p,28,393,1,GOLD,wifiError.c_str());
    }
    p->fillRoundRect(24,421,135,51,12,0x298F);
    textAt(p,50,440,2,TEXT,"RESCAN");
    p->fillRoundRect(174,421,132,51,12,0x294D);
    textAt(p,195,440,2,TEXT,"PREV");
    p->fillRoundRect(320,421,136,51,12,0x294D);
    textAt(p,347,440,2,TEXT,"NEXT");
    return;
  }
  if(wifiPage==NETPAGE_PASSWORD) {
    wifiTitle(p,"NOKIA MULTI-TAP PASSWORD ENTRY");
    String label=wifiSelection.length()>25?wifiSelection.substring(0,22)+"...":wifiSelection;
    textAt(p,26,99,2,TEXT,label.c_str());
    const size_t len=wifiKeypad.length();
    char preview[28]={0};
    if (len) {
      // Show the most recently typed characters when a long password scrolls.
      const size_t shown=min(len,(size_t)24);
      if (wifiPasswordVisible) {
        const char *pw=wifiKeypad.value();
        if (len>shown) {
          memcpy(preview,"...",3);
          memcpy(preview+3,pw+len-21,21);
          preview[24]=0;
        } else memcpy(preview,pw,shown);
      } else {
        for (size_t i=0;i<shown;++i) preview[i]='*';
      }
    }
    p->fillRoundRect(25,129,430,44,10,0x294D);
    textAt(p,38,146,2,TEXT,len?preview:"(enter password)");
    // Eye button; tap to reveal/hide the whole entered password's visible tail.
    p->fillRoundRect(365,135,83,32,8,wifiPasswordVisible?0x298F:0x3A31);
    p->drawLine(374,151,382,146,TEXT);
    p->drawLine(382,146,390,151,TEXT);
    p->drawLine(374,151,382,156,TEXT);
    p->drawLine(382,156,390,151,TEXT);
    p->fillCircle(382,151,2,TEXT);
    if (!wifiPasswordVisible) p->drawLine(374,158,392,143,GOLD);
    textAt(p,397,146,1,TEXT,wifiPasswordVisible?"HIDE":"SHOW");
    char countLabel[18];snprintf(countLabel,sizeof(countLabel),"%u/63",(unsigned)len);
    textAt(p,400,181,1,MUTED,countLabel);
    const char *modes[]={"abc","ABC","123","SYMBOL"};
    textAt(p,25,181,1,MINT,modes[(uint8_t)wifiKeypad.mode()]);
    textAt(p,114,181,1,MUTED,"* MODE   # DELETE   tap key repeatedly");
    const char* keys[12]={"1  .!?","2  ABC","3  DEF",
                          "4  GHI","5  JKL","6  MNO",
                          "7 PQRS","8  TUV","9 WXYZ",
                          "* MODE","0 SPACE","# DEL"};
    for(int i=0;i<12;i++) {
      const int col=i%3,row=i/3;
      const int x=25+col*146,y=198+row*53;
      p->fillRoundRect(x,y,138,48,11,0x294D);
      p->drawRoundRect(x,y,138,48,11,0x426F);
      textAt(p,x+10,y+16,2,TEXT,keys[i]);
    }
    p->fillRoundRect(25,421,209,53,12,0x3A31);
    textAt(p,73,440,2,TEXT,"CANCEL");
    p->fillRoundRect(245,421,210,53,12,0x298F);
    textAt(p,278,440,2,TEXT,"CONNECT");
    if(!wifiError.isEmpty())textAt(p,25,403,1,GOLD,wifiError.c_str());
    return;
  }
  wifiTitle(p,"CONNECTION STATUS");
  String ssid=wifiSelection.length()>25?wifiSelection.substring(0,22)+"...":wifiSelection;
  textAt(p,28,126,2,TEXT,ssid.c_str());
  if(wifiPage==NETPAGE_CONNECTING) {
    textAt(p,34,198,2,GOLD,"CONNECTING...");
    textAt(p,34,236,1,MUTED,"This may take several seconds.");
  } else {
    textAt(p,34,190,2,MINT,"CONNECTED");
    textAt(p,34,233,1,MUTED,WiFi.localIP().toString().c_str());
    if (wifiError.length()) textAt(p,34,279,1,GOLD,wifiError.c_str());
    else textAt(p,34,279,1,MUTED,"Remembered for automatic reconnect");
  }
  p->fillRoundRect(25,334,430,53,12,0x294D);
  textAt(p,93,351,2,TEXT,"CHOOSE ANOTHER");
  p->fillRoundRect(25,412,430,55,12,0x7A48);
  textAt(p,164,431,2,TEXT,"WI-FI OFF");
}
static void wifiTap(int x,int y) {
  if(x>=382 && y>=12 && y<84) {
    // From keypad go back to scan; otherwise back to Control Center.
    if(wifiPage==NETPAGE_PASSWORD) {
      wifiAbortPending();
      wifiPage=NETPAGE_LIST;
    } else {
      wifiPage=NETPAGE_NONE;
      if (!wifiManualConnecting) wifiAbortPending();
      WiFi.scanDelete();
      wifiScanning=false;
      // Keep an active connection attempt alive after closing this screen.
      if(!hasWiFi() && !wifiManualConnecting) disableWiFi();
    }
    panelDirty=true;return;
  }
  if(wifiPage==NETPAGE_LIST) {
    if(y>=125&&y<385 && x>=25&&x<455 && !wifiScanning) {
      int row=(y-125)/52;
      if((y-125)%52<46) wifiSelectNetwork(wifiListOffset+row);
    } else if(y>=421) {
      if(x<165)refreshWiFiList();
      else if(x<315) {if(wifiListOffset>=5)wifiListOffset-=5;}
      else if(wifiListOffset+5<wifiNetworkCount)wifiListOffset+=5;
    }
  } else if(wifiPage==NETPAGE_PASSWORD) {
    if (x>=365 && x<449 && y>=129 && y<173) {
      wifiPasswordVisible=!wifiPasswordVisible;
    } else if(y>=198&&y<405&&x>=25&&x<455) {
      int row=(y-198)/53,col=(x-25)/146;
      if((y-198)%53<48 && (x-25)%146<138) {
        const uint8_t keys[12]={1,2,3,4,5,6,7,8,9,10,0,11};
        wifiKeypad.press(keys[row*3+col],millis());
        wifiError="";
      }
    } else if(y>=421) {
      if(x<239) {wifiAbortPending();wifiPage=NETPAGE_LIST;}
      else if(wifiKeypad.length()>=8 && wifiKeypad.length()<=63)wifiStartConnection();
      else wifiError="Password must contain 8 to 63 characters";
    }
  } else if(wifiPage==NETPAGE_CONNECTING||wifiPage==NETPAGE_CONNECTED) {
    if(y>=330 && y<397)refreshWiFiList();
    else if(y>=408) {disableWiFi();wifiPage=NETPAGE_NONE;wifiKeypad.clear();}
  }
  panelDirty=true;
}

static void drawPanel() {
  if(!panelCanvas) return;
  if(wifiPage!=NETPAGE_NONE) {drawWiFiPanel();return;}
  if(touchSettingsOpen) { drawTouchPanel(); return; }
  Arduino_GFX *p = panelCanvas;
  gradient(p,0,480,0x0844,0x210B);
  p->fillRoundRect(195,9,90,5,2,0x8C51);
  textAt(p,26,31,2,TEXT,"CONTROL CENTER");
  // Always-visible dismiss button: no gesture required to escape the drawer.
  p->fillRoundRect(384,20,77,45,13,0x29AE);
  p->drawRoundRect(384,20,77,45,13,EDGE);
  textAt(p,393,36,1,TEXT,"CLOSE X");
  textAt(p,27,60,1,MUTED,"SWIPE UP OR TAP CLOSE TO DISMISS");
  char t[12],dt[40],ft[16]; nowStrings(t,sizeof(t),dt,sizeof(dt),ft,sizeof(ft));
  textAt(p,28,98,5,TEXT,t);
  textAt(p,31,148,2,0xBDDE,dt);
  p->drawFastHLine(25,183,430,0x326D);
  p->fillRoundRect(25,204,208,159,20,0x29AE);
  p->fillRoundRect(247,204,208,159,20,0x29AE);
  p->drawRoundRect(25,204,208,159,20,wifiEnabled?MINT:EDGE);
  p->drawRoundRect(247,204,208,159,20,bleEnabled?ACCENT:EDGE);
  p->fillCircle(69,250,27,hasWiFi()?0x258E:(wifiEnabled?0x42B4:0x314B));
  drawWiFiIcon(p,69,250,hasWiFi()?MINT:TEXT);
  p->fillCircle(291,250,27,bleEnabled?0x4B39:0x314B);
  drawBLEIcon(p,291,250,Phone::isConnected()?MINT:TEXT);
  textAt(p,44,290,2,TEXT,"Wi-Fi");
  textAt(p,263,290,2,TEXT,"Bluetooth");
  if (hasWiFi()) {
    textAt(p,43,326,1,MINT,"CONNECTED");
  } else if (wifiEnabled) {
    textAt(p,43,326,1,GOLD,"TAP TO SELECT NETWORK");
  } else { textAt(p,43,326,1,MUTED,"TAP TO SELECT NETWORK"); }
  textAt(p,264,326,1,Phone::isConnected()?MINT:MUTED,
         Phone::isConnected()?"CONNECTED":(bleEnabled?"ADVERTISING":"DISCONNECTED"));
  textAt(p,35,382,1,0x8C53,"TAP Wi-Fi TO SCAN  /  BLE TO TOGGLE");
  p->fillRoundRect(25,407,205,60,15,0x294D);
  p->drawRoundRect(25,407,205,60,15,0x52D5);
  textAt(p,56,430,2,TEXT,"TOUCH SETUP");
  p->fillRoundRect(247,407,208,60,15,0x298F);
  p->drawRoundRect(247,407,208,60,15,0x52D5);
  textAt(p,298,430,2,TEXT,"HOME");
}

// UI touch recognizer: each GT911 contact is handled at most once while held.
// This deliberately does NOT depend on a one-frame rising edge, which could
// be missed when the GT911 and the renderer run at different rates.
static int touchID = -1;
static bool noHomeFingerActive() { return touchID < 0; }
static uint16_t handledMask = 0;
static bool sliding = false;
static bool tapHandled = false;
static bool beganWithDrawer = false;
static bool beganAtTop = false;
static bool beganInLauncher = false;
static bool scrollingApps = false;
static bool beganOnScrollbar = false;
static int scrollAtTouchStart = 0;
static int lastLauncherX = 0;
static uint32_t lastLauncherMs = 0;
static int initialX = 0, initialY = 0;
static int lastX = 0, lastY = 0;
static int peakTravel = 0;
static uint32_t touchStartMs = 0;
static bool goHomeWhenClosed = false;
// One-finger calculator touch capture, independent of game multitouch.
static bool calcTouchPending = false;
static bool calcTouchApplied = false;
// InkPad owns one active drawing/contact gesture while opened.
// Use exactly the same GT911 packet and screen coordinates as the launcher.
static bool inkTouchPending = false;
static bool inkTouchApplied = false;
static int inkLastX = -1, inkLastY = -1;
// Finger capture for SoundWave transport, volume, back and Demo/Live buttons.
static bool musicTouchPending = false;
static bool musicTouchApplied = false;
static int musicLastX = -1, musicLastY = -1;
// Pocket World receives a single captured contact only on the WORLD home tab.
// The OS owns y=0..47 and any top-edge swipe, so app gestures never conflict.
static bool worldTouchPending = false;
static bool worldTouchApplied = false;
static int worldLastX = -1, worldLastY = -1;

static constexpr int EDGE_START_MAX_Y = 46;
static constexpr int OPEN_SWIPE_MIN_Y = 48;
static constexpr int CLOSE_SWIPE_MIN_Y = 45;
static constexpr int TAP_MOVE_ALLOWANCE = 25;

static bool beginDrawer() {
  if (!panelCanvas || !underPanel) return false;
  // Capture the last unobstructed app frame before revealing panel pixels.
  memcpy(underPanel, lcd->getFramebuffer(), 480u*480u*2u);
  if (activeApp == APP_MUSIC) music.leave();  // AMS can update metadata, not the overlay
  panelDirty = true;
  drawerCreated = true;
  panelLastPaintH = 0;
  return true;
}

static void paintDrawer() {
  if (!drawerCreated) return;
  const bool contentChanged = panelDirty;
  if (contentChanged) { drawPanel(); panelDirty = false; }
  const int height = panelH;
  uint16_t *pixels = panelCanvas->getFramebuffer();
  if (height > 0 && (contentChanged || panelLastPaintH == 0)) {
    lcd->draw16bitRGBBitmap(0, 0, pixels, 480, height);
  } else if (height > panelLastPaintH) {
    lcd->draw16bitRGBBitmap(0, panelLastPaintH,
      pixels + (size_t)panelLastPaintH * 480, 480, height - panelLastPaintH);
  }
  if (height < panelLastPaintH) {
    lcd->draw16bitRGBBitmap(0, height,
      underPanel + (size_t)height * 480, 480, panelLastPaintH - height);
  }
  panelLastPaintH = height;
}

static void restoreApp();

static void openInkPad() {
  // The existing shell owns the display and calibrated 0..479 GT911 coordinates.
  // Do not call InkPad480's standalone setup() or Serial keyboard parser.
  if (!inkInitTried) {
    inkInitTried = true;
    inkReady = inkpad.begin(lcd,48);  // y=0..47 is the OS status bar.
    Serial.printf("[InkPad] init=%d, PSRAM free=%u\n",(int)inkReady,(unsigned)ESP.getFreePsram());
  }
  if (inkReady) inkpad.enter();
  else {
    lcd->fillRect(0,48,480,432,0x18C6);
    lcd->setTextWrap(false);
    lcd->setTextColor(0xFFFF);
    lcd->setTextSize(2);
    lcd->setCursor(24,125); lcd->println("InkPad memory error");
    lcd->setTextSize(1);
    lcd->setCursor(24,165); lcd->println("Try restarting with OPI PSRAM enabled.");
    lcd->setCursor(24,187); lcd->println("Use HOME to return to Tactiva OS.");
  }
}

static void switchApp(AppId next) {
  if (next == activeApp) return;
  homeTransitionPending = false; // a real app change supersedes a queued tab switch
  // Close the world cleanly before another app takes ownership of the LCD.
  if (activeApp == APP_HOME) Skycast::setWorldCacheWanted(false);
  if (activeApp == APP_HOME && worldEntered) {
    pocketWorld.touchCancel();
    pocketWorld.leave();
    worldEntered=false;
  }
  worldTouchPending=false;
  worldTouchApplied=false;
  if (activeApp == APP_WEATHER) Skycast::deactivate();
  if (activeApp == APP_CALC) calculator.leave();
  if (activeApp == APP_INK) inkpad.leave();
  if (activeApp == APP_MUSIC) music.leave();
  if (activeApp == APP_STUDY) touchStudy.leave();
  if (activeApp == APP_FINDER) phoneFinder.leave();
  activeApp = next;
  launcherVelocity = 0;
  // The gesture recognizer keeps the initiating finger captured until release.
  if (next == APP_GAME) {
    sceneDirty = true;
    drawControls(true);
    renderScene();
    drawHomeIcon(lcd, 431, 7);
  } else if (next == APP_CLOCK) {
    Watch::activate();
    drawStatus(true);
  } else if (next == APP_WEATHER) {
    Skycast::activate();
    Skycast::tick(true);
    drawStatus(true);
  } else if (next == APP_PHONE) {
    Phone::activate();
    Phone::tick(true);
    drawStatus(true);
  } else if (next == APP_CALC) {
    calculator.enter();
    drawStatus(true);
  } else if (next == APP_INK) {
    openInkPad();
    drawStatus(true);
  } else if (next == APP_STUDY) {
    touchStudy.enter((uint8_t)RainbowTouch::engine.mode());
    drawStatus(true);
  } else if (next == APP_FINDER) {
    phoneFinder.enter();
    drawStatus(true);
  } else if (next == APP_MUSIC) {
    if (musicReady) music.enter();
    else {
      lcd->fillRect(0, 48, 480, 432, 0x1085);
      lcd->setTextColor(0xFFFF);
      lcd->setTextSize(2);
      lcd->setCursor(24, 140);
      lcd->print("SoundWave initialization failed");
    }
    drawStatus(true);
  } else renderHome();
  lastClockMinute = -1;
}

static void restoreApp() {
  if (activeApp == APP_CLOCK) { Watch::activate(); drawStatus(true); }
  else if (activeApp == APP_GAME) {
    drawControls(true); sceneDirty = true; renderScene(); drawHomeIcon(lcd,431,7);
  } else if (activeApp == APP_WEATHER) {
    // First tick fills the weather canvas; repaint its latest cached scene.
    Skycast::tick(true);
    // Mark for a re-render even if the cached forecast is unchanged.
    Skycast::forcePaint();
    drawStatus(true);
  } else if (activeApp == APP_PHONE) {
    Phone::activate();
    Phone::tick(true);
    drawStatus(true);
  } else if (activeApp == APP_CALC) {
    calculator.enter();
    drawStatus(true);
  } else if (activeApp == APP_INK) {
    openInkPad(); // Redraw after the drawer restored its framebuffer.
    drawStatus(true);
  } else if (activeApp == APP_MUSIC) {
    if (musicReady) music.enter();
    drawStatus(true);
  } else if (activeApp == APP_STUDY) {
    touchStudy.enter((uint8_t)RainbowTouch::engine.mode());
    drawStatus(true);
  } else if (activeApp == APP_FINDER) {
    phoneFinder.redraw();
    drawStatus(true);
  } else renderHome();
}

static void tapAt(int x, int y) {
  Serial.printf("[UI] TAP x=%d y=%d drawer=%d app=%d\n", x, y, panelH, (int)activeApp);
  if (panelH > 0 || panelTarget > 0) {
    // Buttons work when the drawer has nearly finished opening.
    if (panelH < 450) return;
    if (wifiPage!=NETPAGE_NONE) {
      wifiTap(x,y);
      panelDirty=true;
      paintDrawer();
      return;
    }
    if (touchSettingsOpen) {
      if (insideRect(x,y,370,0,110,81) ||
          (!touchCalibrating && insideRect(x,y,44,416,392,64))) {
        touchCalibrating=false;
        touchSettingsOpen=false;
      } else if (touchCalibrating) {
        if (insideRect(x,y,25,449,430,31)) {
          touchCalibrating=false;
        } else {
          const int dx=x-TOUCH_CAL_POINTS[touchCalStep][0];
          const int dy=y-TOUCH_CAL_POINTS[touchCalStep][1];
          const int distance=(int)lroundf(sqrtf((float)(dx*dx+dy*dy)));
          if (distance<=70) {
            touchCalSumError+=distance;
            ++touchCalStep;
            touchCalTryAgain=false;
            if(touchCalStep>=5) {
              RainbowTouch::finishCalibration(touchCalSumError/5);
              touchCalibrating=false;
              touchCalStep=0;
            }
          } else touchCalTryAgain=true;
        }
      } else if (y>=94 && y<321 && x>=25 && x<455) {
        const int index=(y-94)/58;
        if(index>=0 && index<4 && (y-94)%58<53) {
          RainbowTouch::chooseMode(static_cast<RainbowTouch::Mode>(index));
          calculator.setLargeTargets(index==RainbowTouch::LARGE,false);
        }
      } else if(insideRect(x,y,25,350,205,56)) {
        touchCalibrating=true;
        touchCalStep=0;
        touchCalSumError=0;
        touchCalTryAgain=false;
      } else if(insideRect(x,y,248,350,207,56)) {
        RainbowTouch::clearCalibration();
      }
      panelDirty=true;
      paintDrawer();
      return;
    }
    if (insideRect(x,y,370,0,110,86)) {
      goHomeWhenClosed = false;
      panelTarget = 0;
    } else if (insideRect(x,y,25,204,208,159)) {
      refreshWiFiList();
      panelDirty = true;
    } else if (insideRect(x,y,247,204,208,159)) {
      enableBLE(!bleEnabled);
      panelDirty = true;
    } else if (insideRect(x,y,25,407,205,73)) {
      touchSettingsOpen=true;
      touchCalibrating=false;
      panelDirty=true;
      paintDrawer();
    } else if (insideRect(x,y,247,407,208,73)) {
      goHomeWhenClosed = true;
      panelTarget = 0;
    } else if (y < 94) {
      // A second convenient close area at the top of the panel.
      panelTarget = 0;
    }
    return;
  }

  if (y < 51) {
    if (activeApp != APP_HOME && x >= 420) switchApp(APP_HOME);
    else if (activeApp == APP_HOME && worldReady && x >= 395 && y < 48) {
      setHomeWorld(!(homeTransitionPending ? homeTransitionToWorld : homeWorld));
    }
    return;   // A top-bar tap must never open the drawer.
  }
  if (activeApp == APP_FINDER) {
    phoneFinder.tap(x,y);
    return;
  }
  if (activeApp == APP_HOME && !(homeWorld && worldReady) && x>=CARD_VIEW_LEFT && x<CARD_VIEW_RIGHT) {
    for(int i=0;i<APP_COUNT;i++) {
      const int pad = RainbowTouch::engine.cardMargin();
      if(insideRect(x,y,CARD_X+i*CARD_STEP-launcherScroll-pad,CARD_Y-pad,
                    CARD_W+2*pad,CARD_H+2*pad)) {
        RainbowTouch::engine.observeStableTap(peakTravel);
        switchApp(APPS[i].id);
        break;
      }
    }
  }
}

static void gestures() {
  uint16_t downMask = 0;
  for (int i=0; i<16; ++i) if (rawDown[i]) downMask |= (uint16_t)(1u << i);
  // Re-arm a contact only when GT911 stops reporting it. This is immune to
  // missed "fresh finger" frames and prevents repeated card activations.
  handledMask &= downMask;

  // Finish the previous UI gesture before trying to select another finger.
  if (touchID >= 0 && !(downMask & ((uint16_t)1u << touchID))) {
    int dy = lastY - initialY;
    if (calcTouchPending) {
      const uint32_t held=millis()-touchStartMs;
      const bool ok=!calcTouchApplied && activeApp==APP_CALC && !sliding &&
          panelH==0 && panelTarget==0 &&
          peakTravel<=RainbowTouch::engine.calcMaxTravel() &&
          held>=RainbowTouch::engine.minimumReleaseMs() &&
          (RainbowTouch::engine.isNormal() ||
           calculator.compatibleRelease(initialX,initialY,lastX,lastY));
      if(ok) {
        calculator.touchUp(RainbowTouch::engine.isNormal()?lastX:initialX,
                           RainbowTouch::engine.isNormal()?lastY:initialY);
        RainbowTouch::engine.observeStableTap(peakTravel);
        tapHandled=true;
      } else calculator.touchCancel();
    }
    calcTouchPending = false;
    calcTouchApplied = false;
    if (inkTouchPending) {
      // Every stroke/button ends once, on this finger's release.
      // The module itself determines whether this was paint or a toolbar tap.
      if (activeApp == APP_INK && inkReady) {
        if (!inkTouchApplied) inkpad.touchUp(lastX,lastY);
      }
      inkTouchPending = false;
      inkTouchApplied = false;
    }
    if (worldTouchPending) {
      if (!worldTouchApplied && activeApp == APP_HOME && homeWorld &&
          worldReady && worldEntered && !sliding &&
          panelH == 0 && panelTarget == 0) {
        pocketWorld.touchUp(lastX,lastY);
        tapHandled=true; // never forward this contact to the launcher
      } else if (!worldTouchApplied) pocketWorld.touchCancel();
      worldTouchPending=false;
      worldTouchApplied=false;
    }
    if (musicTouchPending) {
      if (!musicTouchApplied && activeApp == APP_MUSIC && musicReady &&
          !sliding && panelH == 0 && panelTarget == 0) music.touchUp(lastX,lastY);
      musicTouchPending = false;
      musicTouchApplied = false;
    }
    if (scrollingApps) {
      // Continue with a small decaying fling; never treat a swipe as an app tap.
      launcherNeedsPaint=true;
    } else if (sliding) {
      if (beganWithDrawer) {
        panelTarget = (dy <= -CLOSE_SWIPE_MIN_Y || panelH < 300) ? 0 : PANEL_H;
      } else {
        panelTarget = (dy >= OPEN_SWIPE_MIN_Y && panelH >= 48) ? PANEL_H : 0;
      }
    } else if (!tapHandled &&
               ((beganWithDrawer || beganAtTop)
                 ? (peakTravel <= (touchCalibrating ? 55 : TAP_MOVE_ALLOWANCE) &&
                    (uint32_t)(millis()-touchStartMs)<1800)
                 : RainbowTouch::engine.validRelease(millis()-touchStartMs,peakTravel))) {
      tapAt(initialX, initialY);
    }
    Serial.printf("[UI] UP dy=%d panelTarget=%d\n", dy, panelTarget);
    touchID = -1;
    sliding = false;
    tapHandled = false;
    beganWithDrawer = false;
    beganAtTop = false;
    beganInLauncher = false;
    beganOnScrollbar = false;
    scrollingApps = false;
    peakTravel = 0;
  }

  // Choose an unhandled contact. Ignore normal game-playfield contacts; only
  // a finger starting at the upper edge may become a system gesture in-game.
  if (touchID < 0) {
    uint16_t available = downMask & ~handledMask;
    int id = -1;
    if (panelH == 0 && panelTarget == 0) {
      for (int i=0; i<16; ++i)
        if ((available & ((uint16_t)1u << i)) && rawY[i] <= EDGE_START_MAX_Y) {
          id = i; break;
        }
    }
    if (id < 0 && (activeApp == APP_HOME || activeApp == APP_CALC ||
                   activeApp == APP_INK || activeApp == APP_MUSIC ||
                   activeApp == APP_FINDER || panelH > 0 || panelTarget > 0)) {
      for (int i=0; i<16; ++i)
        if (available & ((uint16_t)1u << i)) { id = i; break; }
    }
    if (id >= 0) {
      touchID = id;
      handledMask |= (uint16_t)(1u << id);
      initialX = lastX = rawX[id];
      initialY = lastY = rawY[id];
      beganWithDrawer = (panelH > 0 || panelTarget > 0);
      beganAtTop = initialY <= EDGE_START_MAX_Y;
      beganOnScrollbar = (activeApp==APP_HOME && !(homeWorld && worldReady) && !beganWithDrawer &&
           initialX>=75 && initialX<=405 && initialY>=412 && initialY<=436);
      beganInLauncher = (activeApp==APP_HOME && !(homeWorld && worldReady) && !beganWithDrawer &&
           initialX>=CARD_VIEW_LEFT && initialX<CARD_VIEW_RIGHT &&
           initialY>=CARD_VIEW_TOP && initialY<CARD_VIEW_BOTTOM);
      scrollingApps=beganOnScrollbar;
      if(beganOnScrollbar) {
        // Track can also be tapped or dragged like a real horizontal scrollbar.
        launcherScroll=scrollFromTrackX(initialX);
        launcherNeedsPaint=true;
      }
      scrollAtTouchStart=launcherScroll;
      lastLauncherX=initialX;
      lastLauncherMs=millis();
      launcherVelocity=0;
      tapHandled = beganOnScrollbar;
      sliding = false;
      peakTravel = 0;
      touchStartMs = millis();
      calcTouchPending = (activeApp==APP_CALC && !beganWithDrawer && !beganAtTop &&
                          initialY >= 48);
      calcTouchApplied = false;
      if(calcTouchPending) calculator.touchDown(initialX,initialY);
      inkTouchPending = (activeApp==APP_INK && inkReady &&
                         !beganWithDrawer && !beganAtTop && initialY>=48);
      inkTouchApplied = false;
      inkLastX = initialX;
      inkLastY = initialY;
      if (inkTouchPending) inkpad.touchDown(initialX,initialY);
      musicTouchPending = (activeApp == APP_MUSIC && musicReady &&
                           !beganWithDrawer && !beganAtTop && initialY >= 48);
      musicTouchApplied = false;
      musicLastX = initialX; musicLastY = initialY;
      if (musicTouchPending) music.touchDown(initialX,initialY);
      worldTouchPending=(activeApp==APP_HOME && homeWorld && worldReady &&
                         worldEntered && !beganWithDrawer && !beganAtTop &&
                         initialY>=48);
      worldTouchApplied=false;
      worldLastX=initialX;
      worldLastY=initialY;
      if (worldTouchPending) pocketWorld.touchDown(initialX,initialY);
      Serial.printf("[UI] DOWN id=%d x=%d y=%d\n", id, initialX, initialY);
    }
  }

  if (touchID >= 0 && (downMask & ((uint16_t)1u << touchID))) {
    const int x=rawX[touchID], y=rawY[touchID];
    lastX = x; lastY = y;
    const int dx = x - initialX, dy = y - initialY;
    peakTravel = max(peakTravel, max(abs(dx),abs(dy)));
    if (worldTouchPending && !worldTouchApplied && activeApp==APP_HOME &&
        homeWorld && worldEntered && panelH==0 && panelTarget==0) {
      if (x!=worldLastX || y!=worldLastY) {
        pocketWorld.touchMove(x,y);
        worldLastX=x; worldLastY=y;
      }
      // A stable dock tap fires once even when GT911 delays finger-up.
      // Never synthesize release for world scenery/petting drags.
      if (initialY>=425 && initialY<477 && peakTravel<=10 &&
          (uint32_t)(millis()-touchStartMs)>=160) {
        pocketWorld.touchUp(x,y);
        worldTouchApplied=true;
        tapHandled=true;
      }
    }
    if (inkTouchPending && !inkTouchApplied && activeApp==APP_INK &&
        panelH==0 && panelTarget==0) {
      if (x!=inkLastX || y!=inkLastY) {
        inkpad.touchMove(x,y);
        inkLastX=x; inkLastY=y;
      }
      // Fallback for GT911 implementations that delay finger-up reports:
      // a stationary press on the app toolbar / palettes counts as a tap.
      // NEVER synthesize a release inside the drawing canvas -- strokes
      // need to remain active for long drags, not stop at 105 ms.
      const bool inPaper=(initialX>=16 && initialX<464 &&
                          initialY>=118 && initialY<380);
      if (!inPaper && peakTravel<=9 &&
          (uint32_t)(millis()-touchStartMs)>=145) {
        inkpad.touchUp(x,y);
        inkTouchApplied=true;
        tapHandled=true;
      }
    }
    if (musicTouchPending && !musicTouchApplied && activeApp == APP_MUSIC &&
        panelH == 0 && panelTarget == 0) {
      if (x != musicLastX || y != musicLastY) {
        music.touchMove(x,y);
        musicLastX = x; musicLastY = y;
      }
      // GT911 may deliver a delayed finger-up. Fire one stable tap only.
      if (peakTravel <= 11 && (uint32_t)(millis()-touchStartMs) >= 135) {
        music.touchUp(x,y);
        musicTouchApplied = true;
        tapHandled = true;
      }
    }
    // Ignore dragging across calculator keys, and don't generate two presses.
    if(calcTouchPending && !calcTouchApplied) {
      if(peakTravel>RainbowTouch::engine.calcMaxTravel() || panelH>0 || panelTarget>0) {
        calculator.touchCancel();
        calcTouchPending=false;
      } else if((uint32_t)(millis()-touchStartMs)>=
                RainbowTouch::engine.calcHoldMs() &&
                (RainbowTouch::engine.isNormal() ||
                 calculator.compatibleRelease(initialX,initialY,x,y))) {
        // GT911 release reports can be delayed; a stable held tap still works.
        calculator.touchUp(RainbowTouch::engine.isNormal()?x:initialX,
                           RainbowTouch::engine.isNormal()?y:initialY);
        RainbowTouch::engine.observeStableTap(peakTravel);
        calcTouchApplied=true;
        tapHandled=true;
      }
    }
    if ((beganInLauncher || beganOnScrollbar) && !sliding &&
        (beganOnScrollbar || scrollingApps ||
         (abs(dx)>=RainbowTouch::engine.swipeThreshold() &&
          abs(dx)>abs(dy)*1.25f))) {
      scrollingApps=true;
      tapHandled=true;   // prevents launching an app while swiping
      int nextScroll=beganOnScrollbar
         ? scrollFromTrackX(x)
         : constrain(scrollAtTouchStart-dx,0,SCROLL_MAX);
      if(nextScroll!=launcherScroll) {
        launcherScroll=nextScroll;
        launcherNeedsPaint=true;
      }
      uint32_t ms=millis();
      uint32_t elapsed=ms-lastLauncherMs;
      if(elapsed>=8 && elapsed<200) {
        launcherVelocity=beganOnScrollbar ? 0.0f :
           constrain((float)(lastLauncherX-x)*25.0f/elapsed,-19.0f,19.0f);
        lastLauncherX=x;
        lastLauncherMs=ms;
      }
    }
    if (beganWithDrawer) {
      // RainbowTouch settings own the full drawer while visible: calibration
      // cannot accidentally dismiss it when a finger shakes or drags.
      if (!touchSettingsOpen && wifiPage==NETPAGE_NONE && (sliding || (dy <= -20 && abs(dy) > abs(dx)))) {
        sliding = true;
        panelH = constrain(PANEL_H + dy, 0, PANEL_H);
        panelTarget = panelH;
        paintDrawer();
      }
    } else if (beganAtTop && !tapHandled &&
               (sliding || (dy >= OPEN_SWIPE_MIN_Y && dy > abs(dx)))) {
      if (!sliding) {
        if (!drawerCreated && !beginDrawer()) {
          beganAtTop = false;
        } else {
          sliding = true;
          goHomeWhenClosed = false;
        }
      }
      if (sliding) {
        panelH = constrain(dy,0,PANEL_H);
        panelTarget = panelH;
        paintDrawer();
      }
    }

    // Activating a *stationary* button while it remains pressed is a fallback
    // for GT911 installations with unreliable "finger-up" events. In
    // particular, the launcher never depends solely on seeing a release.
    // Do not treat the top-edge as a tap until release, to allow a pull-down.
    if (!sliding && !scrollingApps && !tapHandled && !beganAtTop &&
        !worldTouchPending &&
        peakTravel <= (beganInLauncher ? (RainbowTouch::engine.isNormal()?8:RainbowTouch::engine.tapAllowance()) :
                       (touchCalibrating ? 55 : (wifiPage!=NETPAGE_NONE ? 40 : RainbowTouch::engine.tapAllowance()))) &&
        (uint32_t)(millis() - touchStartMs) >=
          (beganInLauncher ? RainbowTouch::engine.launcherHoldMs() :
           (beganWithDrawer ? 65u : RainbowTouch::engine.generalHoldMs()))) {
      tapHandled = true;
      tapAt(initialX, initialY);
    }
  }
  systemInputCaptured = (panelH > 0 || panelTarget > 0 ||
       (touchID >= 0 && (beganWithDrawer || beganAtTop || tapHandled)));
}

static bool begin() {
  panelCanvas = new Arduino_Canvas(480,480,nullptr);
  bool ok = panelCanvas && panelCanvas->begin();
  underPanel = (uint16_t*)ps_malloc(480u*480u*2u);
  tigerPatch = (uint16_t*)ps_malloc((size_t)TIGER_W*TIGER_H*sizeof(uint16_t));
  if (!tigerPatch) Serial.println("[Tiger] PSRAM unavailable; character stays static.");
  if (!ok || !underPanel) {
    Serial.println("Need PSRAM: system drawer requires ~900 KiB.");
    return false;
  }
  // PocketWorld renders to the existing 480x480 OS canvas; no new display,
  // touchscreen driver, BLE peripheral or second framebuffer is allocated.
  worldReady = pocketWorld.begin(panelCanvas,48,panelCanvas->getFramebuffer());
  if (!worldReady) {
    homeWorld=false; // safe fallback: always let user reach the 7 apps
    Serial.println("[PocketWorld] Cannot start; showing original APPS launcher.");
  }
  // ANCS uses one NimBLE stack. The tile controls the same radio.
  bleEnabled = Phone::isEnabled();
  WiFi.persistent(false); // ESP32 Wi-Fi stack itself never writes its own history.
  WiFi.mode(WIFI_OFF);
  wifiEnabled=false;
  wifiConnectSavedAtBoot(); // One explicit, last-successful-network NVS record only.
  renderHome();
  return true;
}

static void update() {
  // Async Wi-Fi scan/connection status, never blocking touch/render loop.
  wifiTick();
  // Draw the newly selected home tab outside the gesture handler, and only
  // when the initiating finger is released (including World EXIT actions).
  processHomeTransition();
  // Re-entered sessions retain World pet state in RAM; after leaving World,
  // a compact idle-time persistence attempt preserves it without blocking
  // the touch callback or the expensive launcher repaint.
  if (activeApp==APP_HOME && !homeWorld && !drawerCreated)
    pocketWorld.serviceDeferredSave();
  // animate drawer without blocking the game or clock renderer
  uint32_t now=millis();
  if (activeApp==APP_HOME && homeWorld && worldReady && worldEntered &&
      !drawerCreated && panelH==0 && panelTarget==0) {
    // Query cached OS service state at a low rate, never start network/BLE work
    // from the animation loop. The forecast is guarded by Skycast's mutex.
    static uint32_t lastWorldServicesAt=0;
    if ((uint32_t)(now-lastWorldServicesAt)>=1500) {
      lastWorldServicesAt=now;
      const int code=Skycast::cachedWeatherCode();
      if (code>=0 && code!=lastWorldWeather) {
        lastWorldWeather=code;
        pocketWorld.setWeatherCode(code);
      }
      const bool playing=music.isPlaying();
      if (playing!=lastWorldMusic) {
        lastWorldMusic=playing;
        pocketWorld.setMusicPlaying(playing);
      }
    }
    // The screen transfer touches only y=48..479; shell status stays intact.
    // Animation is throttled in PocketWorldApp and never runs in other apps.
    if (pocketWorld.tick()) {
      uint16_t* frame=panelCanvas->getFramebuffer();
      if(frame) {
        if(pocketWorld.lastFramePartial()) {
          const int y=pocketWorld.catTop(),h=pocketWorld.catHeight();
          lcd->draw16bitRGBBitmap(0,y,frame+(size_t)y*480u,480,h);
        } else lcd->draw16bitRGBBitmap(0,48,frame+48u*480u,480,432);
      }
    }
    if (pocketWorld.exitRequested()) {
      pocketWorld.clearExitRequest();
      setHomeWorld(false);  // EXIT navigation is committed on a later idle tick
    }
  }
  if(activeApp==APP_HOME && !(homeWorld && worldReady) && !drawerCreated &&
      (uint32_t)(now-launcherPaintAt)>=25) {
    if(touchID<0 && fabsf(launcherVelocity)>=0.45f) {
      int offset=constrain(launcherScroll+(int)lroundf(launcherVelocity),0,SCROLL_MAX);
      if(offset!=launcherScroll) {
        launcherScroll=offset;
        launcherNeedsPaint=true;
      } else launcherVelocity=0;
      launcherVelocity*=0.82f;
    }
    if(launcherNeedsPaint) paintLauncherStrip();
  }
  tickTiger(); // tiny self-contained redraw; never covers the status bar.
  if((uint32_t)(now-lastPanelFrame)>=24) {
    lastPanelFrame=now;
    if(touchID<0 || !sliding) {
      if(panelH!=panelTarget) {
        int step=max(4,abs(panelTarget-panelH)/4);
        if(panelH<panelTarget) panelH=min(panelTarget,panelH+step);
        else panelH=max(panelTarget,panelH-step);
        paintDrawer();
      } else if(drawerCreated && panelDirty && panelH>0) paintDrawer();

      // This also handles a swipe that reaches exactly zero before release:
      // without this state reset, the next gesture could use the OLD snapshot.
      if (drawerCreated && panelH==0 && panelTarget==0 && touchID<0) {
        drawerCreated=false;
        panelLastPaintH=0;
        touchSettingsOpen=false;
        touchCalibrating=false;
        wifiPage=NETPAGE_NONE;
        if (!wifiManualConnecting) wifiAbortPending();
        else { wifiKeypad.clear(); wifiPasswordVisible=false; }
        if (goHomeWhenClosed && activeApp!=APP_HOME) {
          // Route through the normal app lifecycle (leave, clear touch,
          // activate Home). A direct APP_HOME assignment leaks app state.
          goHomeWhenClosed=false;
          switchApp(APP_HOME);
        } else {
          goHomeWhenClosed=false;
          restoreApp();
        }
        systemInputCaptured=false;
      }
    }
  }
  if((uint32_t)(now-lastStatusPoll)>=1000) {
    lastStatusPoll=now;
    struct timeval tv; gettimeofday(&tv,nullptr);
    struct tm t; localtime_r(&tv.tv_sec,&t);
    bool wc=hasWiFi(),bc=Phone::isConnected();
    bool change=(wc!=lastWiFiConnected || bc!=lastBleConnection ||
                 wifiEnabled!=lastWiFiEnabled || bleEnabled!=lastBleEnabled);
    lastWiFiConnected=wc; lastBleConnection=bc;
    lastWiFiEnabled=wifiEnabled; lastBleEnabled=bleEnabled;
    if(panelH>0) { panelDirty=true; if(!sliding) paintDrawer(); }
    else if(t.tm_min!=lastClockMinute || change) {
      lastClockMinute=t.tm_min;
      if(activeApp==APP_HOME || activeApp==APP_CLOCK || activeApp==APP_WEATHER ||
         activeApp==APP_PHONE || activeApp==APP_CALC || activeApp==APP_INK ||
         activeApp==APP_MUSIC || activeApp==APP_STUDY ||
         activeApp==APP_FINDER)
        drawStatus(activeApp!=APP_HOME);
    }
  }
}

static bool drawerActive() { return panelH>0 || panelTarget>0; }
} // namespace Shell


// ===== Shared board initialization =====
void setup() {
  Serial.begin(115200);
  delay(50); // give USB Serial a chance to display reset telemetry
  Serial.printf("[BOOT] Tactiva OS v2.2.2 reset_reason=%d free_heap=%u free_psram=%u\n",
                (int)esp_reset_reason(), (unsigned)ESP.getFreeHeap(),
                (unsigned)ESP.getFreePsram());
  Wire.begin(47,48);
#ifdef GFX_EXTRA_PRE_INIT
  GFX_EXTRA_PRE_INIT();
#endif
  expander->pinMode(5, OUTPUT);
  expander->pinMode(6, OUTPUT);
  expander->digitalWrite(6, LOW); delay(200);
  expander->digitalWrite(5, LOW); delay(200);
  expander->digitalWrite(5, HIGH); delay(200);

  if(!gfx->begin()) {
    Serial.println("Game canvas/display failed. Enable OPI PSRAM.");
    while(true) delay(1000);
  }
  gfx->setTextWrap(false);
  lcd->setTextWrap(false);
  RainbowTouch::begin(); // Optional accessibility policy; loads NVS once.
  calculator.begin(lcd,48); // PulseCalc draws only y>=48; OS owns top bar.
  calculator.setLargeTargets(RainbowTouch::engine.mode()==RainbowTouch::LARGE);
  if(!touchStudy.begin(lcd,48))
    Serial.println("[TouchStudy] Initialization failed");
  if(!phoneFinder.begin(lcd,48))
    Serial.println("[PhoneFinder] Initialization failed");
  musicReady = music.begin(lcd,48); // SoundWave owns y=48..479 only.
  if (!musicReady) Serial.println("[SoundWave] Music UI initialization failed");
  Wire.setClock(400000);
  for(uint8_t a : {(uint8_t)0x5D,(uint8_t)0x14}) {
    Wire.beginTransmission(a);
    if(Wire.endTransmission()==0) {touchAddress=a;break;}
  }
  Serial.print("GT911 I2C: 0x"); Serial.println(touchAddress,HEX);
  if (!touchAddress) Serial.println("[GT911] Not found at boot; retrying every 2 seconds.");
  if(highScoreStore.begin("pixelhopper",false))
    highScore=highScoreStore.getUInt("best",0);
  else Serial.println("High score storage unavailable.");

  state=STATE_HOME;
  if(!Watch::begin()) {
    lcd->fillScreen(0xF800);
    lcd->setCursor(20,50); lcd->setTextSize(2); lcd->setTextColor(0xFFFF);
    lcd->print("Clock memory failed");
    while(true) delay(1000);
  }
  if(!Skycast::begin()) {
    lcd->fillScreen(0xF800);
    lcd->setCursor(20,50); lcd->setTextSize(2); lcd->setTextColor(0xFFFF);
    lcd->print("Skycast memory failed");
    while(true) delay(1000);
  }
  if(!Phone::begin()) {
    lcd->fillScreen(0xF800);
    lcd->setCursor(20,50); lcd->setTextSize(2); lcd->setTextColor(0xFFFF);
    lcd->print("Phone canvas failed");
    while(true) delay(1000);
  }
  if(!Shell::begin()) {
    lcd->fillScreen(0xF800);
    lcd->setCursor(20,50); lcd->setTextSize(2); lcd->setTextColor(0xFFFF);
    lcd->print("Drawer memory failed");
    while(true) delay(1000);
  }
  Serial.printf("Tactiva OS v2.2 ready; free PSRAM: %u bytes\n", (unsigned)ESP.getFreePsram());
}

void loop() {
  static uint32_t lastPhysicsUs=micros(), lastRenderUs=micros(), lastTouchUs=0;
  static float accumulated=0;
  static bool previousPlay=false, previousRetry=false, previousHome=false;
  const uint32_t now=micros();
  float elapsed=(uint32_t)(now-lastPhysicsUs)*0.000001f;
  lastPhysicsUs=now;
  if(elapsed>0.12f) elapsed=0.12f;

  if((uint32_t)(now-lastTouchUs)>=10000) {
    lastTouchUs=now;
    pollTouch();
    // One shared GT911 read. Study consumes raw DOWN events from every finger,
    // while Shell retains exclusive ownership of the top-edge system gestures.
    touchStudy.poll(rawDown,rawX,rawY,millis(),
                    activeApp==APP_STUDY && !Shell::drawerActive());
    Shell::gestures();
    bool gameOn=(activeApp==APP_GAME && !Shell::drawerActive() && !systemInputCaptured);
    const bool tappedPlay=gameOn && inputPlay && !previousPlay;
    const bool tappedRetry=gameOn && inputRetry && !previousRetry;
    const bool tappedHome=gameOn && inputHome && !previousHome;
    previousPlay=gameOn && inputPlay;
    previousRetry=gameOn && inputRetry;
    previousHome=gameOn && inputHome;
    if(gameOn) {
      if(state==STATE_HOME) {
        if(tappedPlay) startGame();
      } else if(state==STATE_WIN || state==STATE_LOSE) {
        if(tappedRetry) startGame();
        else if(tappedHome) goHome();
      } else {
        if((inputJump && !previousJump) || swipeJump)
          jumpBufferTime=JUMP_BUFFER_SECONDS;
        if(previousJump && !inputJump && vy<-40.0f) vy*=0.48f;
      }
      previousJump=inputJump;
      drawControls();
    } else {
      previousJump=false;
      inputLeft=inputRight=inputJump=inputFire=false;
    }
  }

  Shell::update();
  const bool gameRunning=(activeApp==APP_GAME && !Shell::drawerActive());
  if(gameRunning) {
    accumulated += elapsed;
    int steps=0;
    while(accumulated>=PHYSICS_DT && steps<6) {
      if(state==STATE_PLAYING) stepPhysics(PHYSICS_DT);
      else if(state==STATE_WIN || state==STATE_LOSE) stepFinishEffects(PHYSICS_DT);
      accumulated-=PHYSICS_DT;
      ++steps;
    }
    if(steps==6 && accumulated>PHYSICS_DT) accumulated=PHYSICS_DT;
    if(sceneDirty || (state!=STATE_HOME &&
       (uint32_t)(now-lastRenderUs)>=25000)) {
      lastRenderUs=now;
      renderScene();
      Shell::drawHomeIcon(lcd,431,7);
    }
  } else accumulated=0;

  Watch::tick(activeApp==APP_CLOCK && !Shell::drawerActive());
  Skycast::tick(activeApp==APP_WEATHER && !Shell::drawerActive());
  Phone::tick(activeApp==APP_PHONE && !Shell::drawerActive());
  // The finder reads *the existing connected phone* RSSI at most once/second.
  // No independent BLE scan, GATT client, Wi-Fi request or new task.
  if(activeApp==APP_FINDER && !Shell::drawerActive()) {
    static uint32_t lastRssiPollMs=0;
    const uint32_t rssiNow=millis();
    phoneFinder.connected(Phone::isConnected());
    if((uint32_t)(rssiNow-lastRssiPollMs)>=1000) {
      lastRssiPollMs=rssiNow;
      int rssi=0;
      if(Phone::readLinkRssi(rssi)) phoneFinder.sample(rssi,rssiNow);
    }
    phoneFinder.tick(rssiNow);
  }
  // Metadata/transport can update on any screen, without an extra BLE stack.
  if (Phone::isEnabled() && !music.isDemo()) ams.tick();
  if (activeApp==APP_MUSIC && musicReady && !Shell::drawerActive()) {
    music.tick();
    if (music.wantsExit()) {
      music.clearExit();
      Shell::switchApp(APP_HOME);
    }
  }
  if(activeApp==APP_STUDY && !Shell::drawerActive()) touchStudy.tick();
  if(activeApp==APP_CALC && !Shell::drawerActive()) calculator.tick();
  if(activeApp==APP_INK && inkReady && !Shell::drawerActive()) {
    inkpad.tick();
    if(inkpad.exitRequested()) {
      inkpad.clearExitRequest();
      Shell::switchApp(APP_HOME);
    }
  }
  if(activeApp==APP_PHONE && !Shell::drawerActive() && Phone::wasPainted())
    Shell::drawStatus(true);
  if(activeApp==APP_WEATHER && !Shell::drawerActive() && Skycast::needsStatusRefresh())
    Shell::drawStatus(true);
  delay(1);
}
