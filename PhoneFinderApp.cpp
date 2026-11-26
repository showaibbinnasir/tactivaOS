#include "PhoneFinderApp.h"
#include <stdio.h>

namespace {
constexpr uint16_t kBg=0x0843, kPanel=0x190C, kEdge=0x4A73;
constexpr uint16_t kWhite=0xFFFF, kMuted=0xAD55, kBlue=0x669F;
constexpr uint16_t kNear=0x366B, kWarn=0xFE29, kRed=0xF986;
}

bool PhoneFinderApp::begin(Arduino_GFX* display, int top) {
  if (!display) return false;
  d_ = display;
  top_ = top;
  return true;
}
void PhoneFinderApp::enter() {
  active_ = true;
  dirty_ = true;
  lastDraw_ = 0;
  redraw();
}
void PhoneFinderApp::leave() {
  active_ = false;
  alertStarted_ = 0;
}
void PhoneFinderApp::text(int x,int y,int scale,uint16_t colour,const char* value) {
  d_->setTextWrap(false);
  d_->setTextSize(scale);
  d_->setTextColor(colour);
  d_->setCursor(x,y);
  d_->print(value);
}
void PhoneFinderApp::connected(bool isConnected) {
  if (link_ == isConnected) return;
  link_ = isConnected;
  filter_.reset();
  lastReading_ = 0;
  latestRaw_ = 0;
  alertStarted_ = 0;
  alertDismissed_ = false;
  dirty_ = true;
}
void PhoneFinderApp::sample(int rssi, uint32_t now) {
  if (!link_) return;
  const bool enteredNear = filter_.push(rssi);
  if (rssi < -110 || rssi > -15) return;
  latestRaw_ = rssi;
  lastReading_ = now;
  if (enteredNear) {
    alertStarted_ = now ? now : 1;
    alertDismissed_ = false;
    Serial.printf("[PhoneFinder] Near signal detected; RSSI=%d dBm, threshold=%d\n",
                  rssi, filter_.threshold());
  }
  if (!filter_.nearby()) { alertStarted_ = 0; alertDismissed_ = false; }
  dirty_ = true;
}
void PhoneFinderApp::redraw() {
  if (active_ && d_) paint(millis());
}
void PhoneFinderApp::tick(uint32_t now) {
  if (!active_ || !d_) return;
  // No valid reading in four seconds => UNKNOWN, rather than showing a stale proximity.
  if (link_ && filter_.valid() && (uint32_t)(now - lastReading_) > 4000) {
    filter_.reset();
    alertStarted_ = 0;
    dirty_ = true;
  }
  bool pulse = false;
  if (filter_.nearby() && !alertDismissed_ && alertStarted_ &&
      (uint32_t)(now-alertStarted_) < 2400) {
    pulse = (((now-alertStarted_)/450) % 2) == 0;
  }
  if (pulse != lastPulse_) dirty_ = true;
  if (dirty_ && (uint32_t)(now-lastDraw_) >= 75) paint(now);
}
void PhoneFinderApp::tap(int x, int y) {
  if (!active_ || y < 409) return;
  if (x < 156) filter_.setThreshold(filter_.threshold()-5);
  else if (x >= 322) filter_.setThreshold(filter_.threshold()+5);
  else {
    alertDismissed_ = true;
    alertStarted_ = 0;
  }
  dirty_ = true;
  redraw();
}
void PhoneFinderApp::paint(uint32_t now) {
  if (!d_) return;
  dirty_ = false;
  lastDraw_ = now;
  bool pulse = filter_.nearby() && !alertDismissed_ && alertStarted_ &&
      (uint32_t)(now-alertStarted_) < 2400 &&
      (((now-alertStarted_)/450)%2)==0;
  lastPulse_ = pulse;
  // Draw under status bar only. Do not allocate a second 480x480 canvas.
  d_->fillRect(0, top_, 480, 480-top_, kBg);
  d_->fillRoundRect(14, 62, 452, 53, 12, kPanel);
  text(29,79,2,kWhite,"PHONE FINDER");
  text(29,126,1,kMuted,"Bluetooth proximity, not GPS/direction");
  const bool hasReading = link_ && filter_.valid();
  const bool near = hasReading && filter_.nearby();
  const char* status = !link_ ? "PAIR iPHONE VIA BLUETOOTH" :
                       !hasReading ? "WAITING FOR BLE SIGNAL" :
                       near ? "YOUR PHONE IS AROUND HERE!" : "FOLLOW THE STRONGER SIGNAL";
  d_->fillRoundRect(19,155,442,56,12,(pulse?kNear:kPanel));
  text(28,174,near?2:1,near?kWhite:kBlue,status);
  if (pulse) d_->drawRoundRect(20,156,440,54,12,kNear);
  // The dots move along a *symbolic* proximity axis, not x/y positions in a room.
  d_->drawFastHLine(84,265,318,kEdge);
  const int hereX=104;
  int phoneX=401;
  if (hasReading) {
    int level=filter_.smoothed();
    if (level < -95) level = -95;
    if (level > -45) level = -45;
    phoneX = 401-(level+95)*218/50;
  }
  d_->fillCircle(hereX,265,18,kBlue);
  d_->drawCircle(hereX,265,22,kWhite);
  d_->fillCircle(phoneX,265,16,near?kNear:kWarn);
  d_->drawCircle(phoneX,265,20,kWhite);
  text(54,300,1,kWhite,"TACTIVA");
  text(phoneX-22,300,1,kWhite,"PHONE");
  char label[90];
  if (hasReading) snprintf(label,sizeof(label),"Signal: %d dBm    Filtered: %d dBm",
                         latestRaw_,filter_.smoothed());
  else snprintf(label,sizeof(label),"Signal: unavailable");
  text(28,346,1,kWhite,label);
  snprintf(label,sizeof(label),"Nearby sensitivity: %d dBm",filter_.threshold());
  text(28,366,1,kMuted,label);
  text(28,390,1,kMuted,"Stronger signal = dots closer (approx.)");
  d_->fillRoundRect(18,418,135,51,10,kPanel);
  text(48,434,2,kWhite,"-5");
  d_->fillRoundRect(161,418,154,51,10,kPanel);
  text(196,434,2,kWhite,"ACK");
  d_->fillRoundRect(323,418,138,51,10,kPanel);
  text(353,434,2,kWhite,"+5");
  (void)kRed;
}
