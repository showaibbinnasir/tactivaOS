#include "TouchStudyApp.h"
#include <time.h>
#include <esp_system.h>

namespace {
constexpr uint16_t BG=0x0843, SURFACE=0x214C, TEXT=0xFFFF;
constexpr uint16_t MUTED=0x9CF3, kStudyCyan=0x55FF, kStudyGreen=0x366B;
constexpr uint16_t AMBER=0xFE00, kStudyRed=0xF9C8, kStudyWhite=0xFFFF;
const char* categoryName(uint8_t k) {
  return k==TouchStudy::CORRECT?"correct":(k==TouchStudy::NEAR?"near":"missed");
}
void writeJson(const TouchStudy::Session& s) {
  // Stream each field to USB. Never allocate a huge JSON String on ESP32.
  Serial.printf("{\"schema\":\"tactiva.study.v1\",\"session_id\":\"TS-%08lX\",",
                (unsigned long)s.sessionId);
  Serial.printf("\"device\":\"Tactiva-480\",\"firmware\":\"v2.2.2\","
                "\"input\":\"raw_GT911_down\",\"touch_policy_mode\":%u,"
                "\"start_epoch_utc\":%lu,\"total_trials\":%u,",
                (unsigned)s.touchMode,(unsigned long)s.startEpoch,(unsigned)s.trialCount);
  Serial.printf("\"thresholds_px\":{\"correct_max\":%u,\"near_max\":%u},"
                "\"summary\":{\"correct\":%u,\"near\":%u,\"missed\":%u},\"trials\":[",
                (unsigned)TouchStudy::CORRECT_RADIUS,(unsigned)TouchStudy::NEAR_RADIUS,
                (unsigned)s.correct,(unsigned)s.near,(unsigned)s.missed);
  for(uint8_t i=0;i<s.trialCount;i++) {
    const TouchStudy::Trial& t=s.trials[i];
    if(i) Serial.print(',');
    Serial.printf("{\"trial\":%u,\"target\":{\"x\":%u,\"y\":%u},"
                  "\"touch\":{\"x\":%u,\"y\":%u},\"distance_px\":%u,",
                  (unsigned)(i+1),(unsigned)t.targetX,(unsigned)t.targetY,
                  (unsigned)t.touchX,(unsigned)t.touchY,(unsigned)t.distancePx);
    Serial.printf("\"category\":\"%s\",\"since_start_ms\":%lu,"
                  "\"reaction_ms\":%lu,\"finger_id\":%u}",
                  categoryName(t.category),(unsigned long)t.sinceStartMs,
                  (unsigned long)t.reactionMs,(unsigned)t.fingerId);
    delay(0);
  }
  Serial.print("],\"extra_contacts\":[");
  for(uint8_t i=0;i<s.extraCount;i++) {
    const TouchStudy::ExtraTouch& e=s.extras[i];
    if(i) Serial.print(',');
    Serial.printf("{\"x\":%u,\"y\":%u,\"since_start_ms\":%lu,"
                  "\"finger_id\":%u,\"trial_index\":%u,\"zone\":%u}",
                  (unsigned)e.x,(unsigned)e.y,(unsigned long)e.sinceStartMs,
                  (unsigned)e.fingerId,(unsigned)e.trialIndex,(unsigned)e.zone);
    delay(0);
  }
  Serial.printf("],\"extra_contacts_dropped\":%u,\"volatile_session\":true}\n",
                (unsigned)s.overflowCount);
}
}

bool TouchStudyApp::begin(Arduino_GFX* display,int top) {
  if(!display) return false;
  d_=display;top_=top;
  return true;
}
void TouchStudyApp::txt(int x,int y,int size,uint16_t color,const char* str) {
  d_->setTextWrap(false);d_->setTextSize(size);d_->setTextColor(color);
  d_->setCursor(x,y);d_->print(str);
}
void TouchStudyApp::base(const char* title) {
  d_->fillRect(0,top_,480,480-top_,BG);
  d_->fillRoundRect(14,58,452,58,14,SURFACE);
  txt(30,75,2,TEXT,title);
  d_->drawFastHLine(0,121,480,0x3A52);
}
void TouchStudyApp::drawIntro() {
  base("TACTIVA  /  TOUCH STUDY");
  txt(28,145,2,kStudyCyan,"50 TARGET TAPS");
  txt(28,184,1,TEXT,"Tap each target with one finger.");
  txt(28,210,1,TEXT,"Raw GT911 coordinates; 50 trials.");
  txt(28,238,1,MUTED,"Consent required before a research session.");
  txt(28,266,1,AMBER,"TEMPORARY: RAM ONLY, NO FLASH SAVING.");
  txt(28,288,1,MUTED,"Reboot/new session discards old samples.");
  d_->fillRoundRect(38,327,404,76,17,kStudyGreen);
  txt(107,355,2,kStudyWhite,"START SESSION");
  txt(43,429,1,MUTED,"Completed sessions: USB export from RESULTS.");
}
void TouchStudyApp::drawTrial() {
  base("TACTIVA  /  RAW TOUCH");
  char b[70];snprintf(b,sizeof(b),"TARGET %u OF %u",
    (unsigned)(recorder_.count()+1),(unsigned)TouchStudy::TRIALS);
  txt(30,131,2,TEXT,b);
  int x=recorder_.targetX(),y=recorder_.targetY();
  d_->drawCircle(x,y,TouchStudy::NEAR_RADIUS,0x4A4D);
  d_->drawCircle(x,y,TouchStudy::CORRECT_RADIUS,kStudyCyan);
  d_->drawCircle(x,y,TouchStudy::CORRECT_RADIUS-1,kStudyCyan);
  d_->drawFastHLine(x-8,y,16,kStudyWhite);
  d_->drawFastVLine(x,y-8,16,kStudyWhite);
  d_->fillCircle(x,y,3,kStudyCyan);
  d_->fillRoundRect(30,418,420,17,8,SURFACE);
  if(recorder_.count())d_->fillRoundRect(30,418,
    (420*recorder_.count())/TouchStudy::TRIALS,17,8,kStudyGreen);
  snprintf(b,sizeof(b),"%u / 50 recorded",(unsigned)recorder_.count());
  txt(33,445,2,MUTED,b);
  targetShown_=millis();
}
void TouchStudyApp::drawReview() {
  base("50 TRIALS COMPLETE");
  txt(30,156,2,kStudyCyan,"SESSION COMPLETE");
  txt(30,198,1,TEXT,"Submit displays a line graph of results.");
  txt(30,228,1,AMBER,"NOT SAVED. Data is kept only in RAM.");
  txt(30,251,1,MUTED,"Use USB EXPORT before leaving the app.");
  char b[78];snprintf(b,sizeof(b),"Correct %u  |  Near %u  |  Missed %u",
    (unsigned)recorder_.data().correct,(unsigned)recorder_.data().near,
    (unsigned)recorder_.data().missed);
  txt(30,283,1,TEXT,b);
  d_->fillRoundRect(38,307,404,63,14,SURFACE);
  txt(109,330,2,kStudyWhite,"USB EXPORT");
  d_->fillRoundRect(38,387,404,75,17,kStudyGreen);
  txt(88,414,2,kStudyWhite,"SUBMIT / GRAPH");
}
void TouchStudyApp::drawResults() {
  base("TOUCH STUDY  /  RESULTS");
  const TouchStudy::Session& s=recorder_.data();
  char b[80];snprintf(b,sizeof(b),"Session TS-%08lX    50 trials",
    (unsigned long)s.sessionId);
  txt(26,128,1,MUTED,b);
  txt(26,146,1,TEXT,"CUMULATIVE COUNT BY TRIAL");
  // Three series showing the number of correct/near/missed touches
  // accumulated at every sample, not an unrelated 3-point line.
  const int x0=45,x1=451,y0=354,y1=182;
  for(int k=0;k<=5;k++) {
    int yy=y0-(k*(y0-y1))/5;
    d_->drawFastHLine(x0,yy,x1-x0,0x29AD);
    snprintf(b,sizeof(b),"%d",k*10);
    txt(k==0?24:18,yy-4,1,MUTED,b);
  }
  d_->drawFastVLine(x0,y1,y0-y1,0x7BCF);
  for(int i=0;i<=5;i++) {
    int xx=x0+i*(x1-x0)/5;
    d_->drawFastVLine(xx,y1,y0-y1,0x21AB);
    snprintf(b,sizeof(b),"%d",i*10);
    txt(xx-5,360,1,MUTED,b);
  }
  int count[3]={0,0,0},oldY[3]={y0,y0,y0};
  const uint16_t colors[3]={kStudyGreen,AMBER,kStudyRed};
  for(int i=0;i<TouchStudy::TRIALS;i++) {
    const int cat=s.trials[i].category;
    if(cat>=0 && cat<3)count[cat]++;
    const int xx=x0+((i+1)*(x1-x0))/TouchStudy::TRIALS;
    const int prevX=x0+(i*(x1-x0))/TouchStudy::TRIALS;
    for(int k=0;k<3;k++) {
      const int yy=y0-(count[k]*(y0-y1))/TouchStudy::TRIALS;
      d_->drawLine(prevX,oldY[k],xx,yy,colors[k]);
      d_->drawLine(prevX,oldY[k]+1,xx,yy+1,colors[k]);
      oldY[k]=yy;
    }
  }
  snprintf(b,sizeof(b),"CORRECT %u",(unsigned)s.correct);
  txt(26,384,1,kStudyGreen,b);
  snprintf(b,sizeof(b),"NEAR %u",(unsigned)s.near);
  txt(198,384,1,AMBER,b);
  snprintf(b,sizeof(b),"MISSED %u",(unsigned)s.missed);
  txt(330,384,1,kStudyRed,b);
  d_->fillRoundRect(20,410,212,60,13,kStudyGreen);
  txt(67,430,2,kStudyWhite,"NEW TEST");
  d_->fillRoundRect(244,410,216,60,13,SURFACE);
  txt(260,430,2,kStudyWhite,"USB EXPORT");
}
void TouchStudyApp::redraw() {
  if(!d_)return;
  if(screen_==INTRO)drawIntro();
  else if(screen_==RUNNING) {
    if(waitingForRelease_) {
      base("TOUCH STUDY  /  RAW");
      char b[64];snprintf(b,sizeof(b),"RECORDED %u / 50",(unsigned)recorder_.count());
      txt(30,155,2,kStudyCyan,b);
      txt(30,211,2,TEXT,"LIFT FINGER");
      txt(30,252,1,MUTED,"Next target appears after all fingers lift.");
      d_->fillCircle(lastX_,lastY_,5,
        lastCategory_==0?kStudyGreen:(lastCategory_==1?AMBER:kStudyRed));
    } else drawTrial();
  } else if(screen_==REVIEW)drawReview();
  else drawResults();
}
void TouchStudyApp::enter(uint8_t mode) {currentMode_=mode;redraw();}
void TouchStudyApp::leave() {previousMask_=0;}
void TouchStudyApp::startSession(uint32_t now) {
  time_t t=time(nullptr);
  const uint32_t epoch=t>1600000000?(uint32_t)t:0;
  const uint32_t id=esp_random();
  recorder_.start(id,epoch,currentMode_,id^now);
  sessionStart_=now;waitingForRelease_=false;releasedAt_=0;
  screen_=RUNNING;drawTrial();
}
void TouchStudyApp::accept(uint8_t id,uint16_t x,uint16_t y,uint32_t now) {
  if(screen_!=RUNNING)return;
  const uint32_t since=now-sessionStart_;
  if(waitingForRelease_) {recorder_.extra(x,y,id,since,2);return;}
  if(y<130||y>=407) {recorder_.extra(x,y,id,since,1);return;}
  const uint16_t tx=recorder_.targetX(),ty=recorder_.targetY();
  recorder_.record(x,y,id,since,now-targetShown_);
  lastX_=x;lastY_=y;
  const uint16_t delta=TouchStudy::distance(x,y,tx,ty);
  lastCategory_=(uint8_t)TouchStudy::classify(delta);
  waitingForRelease_=true;releasedAt_=0;
  d_->fillCircle(x,y,5,lastCategory_==0?kStudyGreen:(lastCategory_==1?AMBER:kStudyRed));
  d_->fillRect(0,383,480,22,BG);
  char b[72];snprintf(b,sizeof(b),"Recorded %u/50  |  Error: %u px",
    (unsigned)recorder_.count(),(unsigned)delta);
  txt(28,387,1,TEXT,b);
}
void TouchStudyApp::button(uint16_t x,uint16_t y,uint32_t now) {
  if(screen_==INTRO) {
    if(x>=38&&x<=442&&y>=327&&y<407)startSession(now);
  } else if(screen_==REVIEW) {
    if(x>=38&&x<=442&&y>=307&&y<374)exportCurrent();
    else if(x>=38&&x<=442&&y>=387&&y<470) {
      recorder_.seal(); // checksum in RAM only; no flash storage or HTTP.
      screen_=RESULTS;drawResults();
    }
  } else if(screen_==RESULTS) {
    if(y>=409&&x<240) {screen_=INTRO;drawIntro();}
    else if(y>=409)exportCurrent();
  }
}
void TouchStudyApp::poll(const bool down[16],const int16_t x[16],
                         const int16_t y[16],uint32_t now,bool enabled) {
  if(!d_)return;
  uint16_t mask=0;
  for(int id=0;id<16;id++)if(down[id])mask|=(uint16_t)(1u<<id);
  const uint16_t fresh=(uint16_t)(mask&~previousMask_);
  previousMask_=mask;
  if(!enabled)return;
  for(int id=0;id<16;id++) {
    if(!(fresh&(1u<<id)))continue;
    if(x[id]<0||x[id]>479||y[id]<top_||y[id]>479)continue;
    if(screen_==RUNNING)accept((uint8_t)id,(uint16_t)x[id],(uint16_t)y[id],now);
    else if(y[id]>=130)button((uint16_t)x[id],(uint16_t)y[id],now);
  }
  if(screen_==RUNNING&&waitingForRelease_) {
    if(mask==0&&releasedAt_==0)releasedAt_=now;
    if(mask&&releasedAt_)releasedAt_=0;
  }
}
void TouchStudyApp::tick() {
  if(!d_)return;
  uint32_t now=millis();
  if(screen_==RUNNING&&waitingForRelease_&&releasedAt_&&now-releasedAt_>=160) {
    waitingForRelease_=false;releasedAt_=0;
    if(recorder_.finished()){screen_=REVIEW;drawReview();}
    else drawTrial();
  }
}
void TouchStudyApp::exportCurrent() {
  if(!recorder_.finished())return;
  recorder_.seal();
  Serial.println("\n===== TACTIVA STUDY: BEGIN VOLATILE SESSION =====");
  writeJson(recorder_.data());
  Serial.println("===== TACTIVA STUDY: END VOLATILE SESSION =====");
  Serial.println("[TouchStudy] USB export complete. NOT stored on flash or server.");
}
